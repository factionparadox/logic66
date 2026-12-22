/*
 * l66 - the stage 1 LOGIC 66 compiler.
 *
 * This is the small compiler that LOGIC 66 starts from. It is written in C so
 * that it can be built on any Linux machine. Once LOGIC 66 can compile itself,
 * this file is frozen and kept as the way back.
 *
 * How a program goes through it:
 *
 *     source text -> tokens -> tree -> x86-64 assembly -> as + ld -> program
 *
 *     read_source    loads the file and checks that it is UTF-8
 *     lex            cuts it into tokens (words, numbers, text, signs)
 *     parse_*        builds a tree of nodes from the tokens
 *     gen_*          checks the kinds of value and writes the assembly
 *     RUNTIME        the few helpers every program carries with it
 *
 * The programs it makes use no C library. They talk to the kernel directly.
 *
 * The compiler stops at the first mistake it finds. It never frees memory: it
 * runs for a moment and then exits.
 */
#define _POSIX_C_SOURCE 200809L
#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

/* ------------------------------------------------------------------------ */
/* Memory and reports                                                       */
/* ------------------------------------------------------------------------ */

static const char *file_name = "";      /* the file, as the user typed it    */
static char *source;                    /* its whole contents, NUL at end    */
static size_t source_len;

/* Memory that is never freed; running out ends the compiler. */
static void *need(size_t n)
{
    void *p = calloc(1, n ? n : 1);
    if (!p) {
        fputs("l66: out of memory\n", stderr);
        exit(2);
    }
    return p;
}

/* Trouble that is not a mistake in the program: missing files and so on. */
static void trouble(const char *fmt, ...)
{
    va_list ap;
    fputs("l66: ", stderr);
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
    exit(2);
}

/* Reject the program: say where, show the line, and say what is wrong. */
static void reject(int line, const char *fmt, ...)
{
    const char *p = source, *e;
    va_list ap;
    int n;

    for (n = 1; n < line && *p; p++)            /* find the line */
        if (*p == '\n')
            n++;
    while (*p == ' ' || *p == '\t')
        p++;
    e = p + strcspn(p, "\r\n");

    fprintf(stderr, "\n REJECTED\n --------            %s\n\n", file_name);
    fprintf(stderr, "    Line.      %d\n    Found.     %.*s\n    Analysis.\n"
                    "               ", line, (int)(e - p), p);
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputs("\n\n", stderr);
    exit(1);
}

/* ------------------------------------------------------------------------ */
/* Tokens                                                                   */
/* ------------------------------------------------------------------------ */

enum { T_END, T_KEY, T_NAME, T_NUMBER, T_TEXT, T_SIGN };

typedef struct {
    int kind, line;
    size_t from, to;            /* where it sits in the source, for tidy     */
    char *s;                    /* word, sign or decoded text                */
    size_t len;                 /* length of s: text may hold any byte but 0 */
    int64_t num;
} Token;

static Token *tok;              /* every token, ending with T_END            */
static int ntok, at;            /* how many, and the parser's place          */

/* The words the language keeps for itself. The number is the stage that
   brings the word in: anything above 1 is recognised but not built yet. */
static const struct { const char *word; int stage; } keywords[] = {
    {"PROGRAM",1},{"PROCEDURE",1},{"FUNCTION",1},{"BEGIN",1},{"END",1},
    {"LET",1},{"IF",1},{"THEN",1},{"ELSE",1},{"WHILE",1},{"DO",1},{"FOR",1},
    {"TO",1},{"ANSWER",1},{"REFUSE",1},{"ATTEMPT",1},{"REFUSED",1},
    {"NOT",1},{"AND",1},{"OR",1},{"MOD",1},{"TRUE",1},{"FALSE",1},
    {"TRUTH",1},{"NUMBER",1},{"TEXT",1},
    /* still stage 1 of the plan, but not written yet */
    {"BYTES",0},{"LIST",0},{"OF",0},{"RECORD",0},{"EACH",0},{"IN",0},
    {"USE",0},{"EXTERNAL",0},{"AS",0},
    {"FACT",2},{"RULE",2},{"WHEN",2},{"CHANGED",2},
    {"PACKAGE",3},{"VERSION",3},{"SOURCE",3},{"CHECKSUM",3},{"NEEDS",3},
    {"BUILD",3},{"ASSIMILATE",3},{"FROM",3},{"SYSTEM",3},{"CONTAINS",3},
    {"SERVICE",3},{"RUN",3},
};
#define NKEY ((int)(sizeof keywords / sizeof *keywords))

static int find_keyword(const char *w)
{
    for (int i = 0; i < NKEY; i++)
        if (!strcmp(keywords[i].word, w))
            return i;
    return -1;
}

/* Load the file. Refuse anything that is not plain UTF-8 text. */
static void read_source(const char *path)
{
    FILE *f = fopen(path, "rb");
    struct stat st;
    size_t cap = 65536, n;

    file_name = path;
    if (!f)
        trouble("%s: %s", path, strerror(errno));
    if (fstat(fileno(f), &st) == 0 && S_ISDIR(st.st_mode))
        trouble("%s: is a directory", path);
    source = need(cap);
    while ((n = fread(source + source_len, 1, cap - source_len - 1, f)) > 0) {
        source_len += n;
        if (cap - source_len < 2) {
            if (cap > 32u << 20)
                trouble("%s: too large", path);
            source = realloc(source, cap *= 2);
            if (!source)
                trouble("out of memory");
        }
    }
    if (ferror(f))
        trouble("%s: %s", path, strerror(errno));
    fclose(f);
    source[source_len] = 0;

    /* Walk the bytes, checking each UTF-8 sequence. */
    int line = 1;
    for (size_t i = 0; i < source_len; ) {
        unsigned char c = source[i];
        int more = c < 0x80 ? 0 : c >= 0xC2 && c <= 0xDF ? 1 :
                   (c & 0xF0) == 0xE0 ? 2 : c >= 0xF0 && c <= 0xF4 ? 3 : -1;
        if (c == 0 || more < 0)
            reject(line, "This byte is not UTF-8 text");
        for (int k = 1; k <= more; k++) {
            unsigned char d = source[i + k];    /* the final NUL stops this */
            if ((d & 0xC0) != 0x80 ||
                (k == 1 && ((c == 0xE0 && d < 0xA0) || (c == 0xED && d > 0x9F) ||
                            (c == 0xF0 && d < 0x90) || (c == 0xF4 && d > 0x8F))))
                reject(line, "This byte is not UTF-8 text");
        }
        if (c == '\n')
            line++;
        i += 1 + more;
    }
}

static int word_start(int c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'); }
static int digit(int c)      { return c >= '0' && c <= '9'; }
static int word_char(int c)  { return word_start(c) || digit(c) || c == '_'; }

/* Copy a word out of the source in capitals. */
static char *capitals(size_t from, size_t to)
{
    char *w = need(to - from + 1);
    for (size_t i = from; i < to; i++)
        w[i - from] = source[i] >= 'a' && source[i] <= 'z' ? source[i] - 32 : source[i];
    return w;
}

static Token *add_token(int kind, int line, size_t from, size_t to)
{
    static int cap;
    if (ntok == cap) {
        cap = cap ? cap * 2 : 256;
        tok = realloc(tok, cap * sizeof *tok);
        if (!tok)
            trouble("out of memory");
    }
    Token *t = &tok[ntok++];
    memset(t, 0, sizeof *t);
    t->kind = kind; t->line = line; t->from = from; t->to = to;
    return t;
}

static void lex(void)
{
    size_t i = 0;
    int line = 1;

    for (;;) {
        size_t from;
        Token *t;
        char c = source[i];

        if (c == '\n') { line++; i++; continue; }
        if (c == ' ' || c == '\t' || c == '\r') { i++; continue; }
        if (c == '-' && source[i + 1] == '-') {         /* comment */
            while (source[i] && source[i] != '\n')
                i++;
            continue;
        }
        from = i;
        if (!c) {
            add_token(T_END, line, i, i)->s = "the end of the file";
            return;
        }

        if (c == '\'') {                                /* 'KEYWORD' */
            size_t w = ++i;
            while (word_char(source[i]))
                i++;
            if (i == w || source[i] != '\'')
                reject(line, "A keyword needs a quote on both sides, like 'IF'");
            char *s = capitals(w, i++);
            if (find_keyword(s) < 0)
                reject(line, "'%s' is not a LOGIC 66 keyword", s);
            t = add_token(T_KEY, line, from, i);
            t->s = s;
        } else if (word_start(c)) {     /* a name, or a keyword without quotes */
            while (word_char(source[i]))
                i++;
            char *s = capitals(from, i);
            t = add_token(find_keyword(s) >= 0 ? T_KEY : T_NAME, line, from, i);
            t->s = s;
        } else if (digit(c)) {
            uint64_t v = 0;
            while (digit(source[i]) || source[i] == '_') {
                if (source[i] != '_') {
                    unsigned d = source[i] - '0';
                    if (v > ((uint64_t)INT64_MAX - d) / 10)
                        reject(line, "This number is too large");
                    v = v * 10 + d;
                }
                i++;
            }
            if (source[i - 1] == '_' || word_start(source[i]))
                reject(line, "This is neither a number nor a name");
            t = add_token(T_NUMBER, line, from, i);
            t->num = (int64_t)v;
            t->s = "a number";
        } else if (c == '"') {
            size_t cap = strcspn(source + i + 1, "\n") + 1, n = 0;
            char *s = need(cap);
            for (i++; source[i] != '"'; i++) {
                if (!source[i] || source[i] == '\n')
                    reject(line, "This text has no closing \"");
                if (source[i] != '\\') { s[n++] = source[i]; continue; }
                switch (source[++i]) {
                case 'n':  s[n++] = '\n'; break;
                case '"':  s[n++] = '"';  break;
                case '\\': s[n++] = '\\'; break;
                default:   reject(line, "Only \\n, \\\" and \\\\ may follow a backslash");
                }
            }
            t = add_token(T_TEXT, line, from, ++i);
            t->s = s;
            t->len = n;
        } else {                                        /* signs */
            static const char *two[] = {":=", "<>", "<=", ">="};
            int n = 0;
            for (int k = 0; k < 4; k++)
                if (!strncmp(source + i, two[k], 2))
                    n = 2;
            if (!n && strchr("+-*/=<>():;,", c))
                n = 1;
            if (!n)
                reject(line, "This sign has no meaning in LOGIC 66");
            i += n;
            t = add_token(T_SIGN, line, from, i);
            t->s = capitals(from, i);
        }
    }
}

/* ------------------------------------------------------------------------ */
/* The tree                                                                 */
/* ------------------------------------------------------------------------ */

enum { K_NONE, K_TRUTH, K_NUMBER, K_TEXT };             /* kinds of value */
static const char *kind_name[] = {"nothing", "a truth", "a number", "text"};

enum {
    N_TRUTH, N_NUMBER, N_TEXT, N_NAME, N_CALL,          /* values      */
    N_NOT, N_NEGATE, N_AND, N_OR, N_BINARY, N_CHOICE,
    N_BLOCK, N_LET, N_SET, N_DO, N_IF, N_WHILE, N_FOR,  /* statements  */
    N_ANSWER, N_REFUSE, N_ATTEMPT,
};

typedef struct Node Node;
struct Node {
    int what, line;
    char *s;                    /* a name, a sign or text                    */
    size_t len;
    int64_t num;
    Node *a, *b, *c;            /* the parts, in the order they are written  */
    Node **list;                /* statements of a block, values of a call   */
    int n;
};

typedef struct {                /* a program, procedure or function          */
    char *name;
    int line, answers;          /* answers: kind given back, K_NONE if none  */
    int is_program;
    char **arg;
    int *arg_kind, nargs;
    Node *body;
} Routine;

static Routine *routine;
static int nroutine;

static Node *node(int what, int line)
{
    Node *n = need(sizeof *n);
    n->what = what;
    n->line = line;
    return n;
}

static void add_to(Node *n, Node *child)
{
    n->list = realloc(n->list, (n->n + 1) * sizeof *n->list);
    if (!n->list)
        trouble("out of memory");
    n->list[n->n++] = child;
}

/* ------------------------------------------------------------------------ */
/* The parser                                                               */
/* ------------------------------------------------------------------------ */

static int depth;               /* how far nested, so it can't run away      */

static void deeper(void)
{
    if (++depth > 500)
        reject(tok[at].line, "This is nested too deeply");
}

/* How a token is named in a report. */
static const char *say(const Token *t)
{
    char *b = need(strlen(t->s) + 32);
    if (t->kind == T_KEY)       sprintf(b, "'%s'", t->s);
    else if (t->kind == T_TEXT) strcpy(b, "text");
    else if (t->kind == T_SIGN) sprintf(b, "%s", t->s);
    else                        sprintf(b, "%s", t->s);
    return b;
}

static int is_key(const char *w)  { return tok[at].kind == T_KEY  && !strcmp(tok[at].s, w); }
static int is_sign(const char *w) { return tok[at].kind == T_SIGN && !strcmp(tok[at].s, w); }
static int take_key(const char *w)  { return is_key(w)  ? ++at : 0; }
static int take_sign(const char *w) { return is_sign(w) ? ++at : 0; }

/* A missing sign is reported on the line it should have ended. */
static int blame(void)
{
    return at && tok[at - 1].line < tok[at].line ? tok[at - 1].line : tok[at].line;
}

static void expect_key(const char *w)
{
    if (!take_key(w))
        reject(blame(), "Expected '%s' but found %s", w, say(&tok[at]));
}

static void expect_sign(const char *w)
{
    if (!take_sign(w))
        reject(blame(), "Expected %s but found %s", w, say(&tok[at]));
}

/* If this is a word whose stage hasn't been built, say so plainly. */
static void check_built(void)
{
    if (tok[at].kind != T_KEY)
        return;
    int k = find_keyword(tok[at].s);
    if (keywords[k].stage == 0)
        reject(tok[at].line, "'%s' is planned but not built yet", tok[at].s);
    if (keywords[k].stage > 1)
        reject(tok[at].line, "'%s' arrives in stage %d", tok[at].s, keywords[k].stage);
}

static char *expect_name(const char *what)
{
    if (tok[at].kind == T_KEY)
        reject(tok[at].line, "'%s' is a keyword, so it can't be %s", tok[at].s, what);
    if (tok[at].kind != T_NAME)
        reject(blame(), "Expected %s but found %s", what, say(&tok[at]));
    return tok[at++].s;
}

static int expect_kind(void)
{
    check_built();
    if (take_key("TRUTH"))  return K_TRUTH;
    if (take_key("NUMBER")) return K_NUMBER;
    if (take_key("TEXT"))   return K_TEXT;
    reject(blame(), "Expected 'TRUTH', 'NUMBER' or 'TEXT' but found %s", say(&tok[at]));
    return 0;
}

static Node *parse_value(void);

/* NAME(value, value, ...): the name has been read already. */
static Node *parse_call(char *name, int line)
{
    Node *n = node(N_CALL, line);
    n->s = name;
    expect_sign("(");
    if (!is_sign(")"))
        do
            add_to(n, parse_value());
        while (take_sign(","));
    expect_sign(")");
    return n;
}

/* The smallest parts of a value. */
static Node *parse_part(void)
{
    Token *t = &tok[at];
    Node *n;

    deeper();
    if (take_sign("(")) {
        n = parse_value();
        expect_sign(")");
    } else if (take_sign("-")) {
        n = node(N_NEGATE, t->line);
        n->a = parse_part();
    } else if (t->kind == T_NUMBER) {
        n = node(N_NUMBER, t->line);
        n->num = t->num;
        at++;
    } else if (t->kind == T_TEXT) {
        n = node(N_TEXT, t->line);
        n->s = t->s;
        n->len = t->len;
        at++;
    } else if (is_key("TRUE") || is_key("FALSE")) {
        n = node(N_TRUTH, t->line);
        n->num = is_key("TRUE");
        at++;
    } else if (t->kind == T_NAME) {
        at++;
        if (is_sign("(")) {
            n = parse_call(t->s, t->line);
        } else {
            n = node(N_NAME, t->line);
            n->s = t->s;
        }
    } else {
        check_built();
        reject(blame(), "Expected a value but found %s", say(t));
        return NULL;
    }
    depth--;
    return n;
}

/* a <sign> b, where the sign is the token just read. */
static Node *pair(Node *a, Token *t, Node *b)
{
    Node *n = node(N_BINARY, t->line);
    n->s = t->s;
    n->a = a;
    n->b = b;
    return n;
}

static Node *parse_product(void)
{
    Node *n = parse_part();
    while (is_sign("*") || is_sign("/") || is_key("MOD")) {
        Token *t = &tok[at++];
        n = pair(n, t, parse_part());
    }
    return n;
}

static Node *parse_sum(void)
{
    Node *n = parse_product();
    while (is_sign("+") || is_sign("-")) {
        Token *t = &tok[at++];
        n = pair(n, t, parse_product());
    }
    return n;
}

static int is_comparison(void)
{
    return is_sign("=") || is_sign("<>") || is_sign("<") ||
           is_sign(">") || is_sign("<=") || is_sign(">=");
}

static Node *parse_comparison(void)
{
    if (is_key("NOT")) {
        Node *n = node(N_NOT, tok[at++].line);
        deeper();
        n->a = parse_comparison();
        depth--;
        return n;
    }
    Node *n = parse_sum();
    if (is_comparison()) {
        Token *t = &tok[at++];
        n = pair(n, t, parse_sum());
        if (is_comparison())
            reject(tok[at].line, "Compare two values at a time, and join them with 'AND'");
    }
    return n;
}

/* 'AND' and 'OR' may not be mixed without brackets. */
static Node *parse_logic(void)
{
    Node *n = parse_comparison();
    int what = is_key("AND") ? N_AND : N_OR;

    while (is_key("AND") || is_key("OR")) {
        if ((is_key("AND") ? N_AND : N_OR) != what)
            reject(tok[at].line, "'AND' and 'OR' need brackets when they are mixed");
        Node *m = node(what, tok[at++].line);
        m->a = n;
        m->b = parse_comparison();
        n = m;
    }
    return n;
}

static Node *parse_value(void)
{
    Node *n;
    deeper();
    if (is_key("IF")) {                         /* a choice of two values */
        n = node(N_CHOICE, tok[at++].line);
        n->a = parse_value();
        expect_key("THEN");
        n->b = parse_value();
        expect_key("ELSE");
        n->c = parse_value();
    } else {
        n = parse_logic();
    }
    depth--;
    return n;
}

static Node *parse_block(void);

/*
 * One statement, without its semicolon. *semi is set if one must follow:
 * a statement that ends in a 'BEGIN' ... 'END' block doesn't need one.
 */
static Node *parse_statement(int *semi)
{
    Token *t = &tok[at];
    Node *n;

    deeper();
    *semi = 1;
    if (is_key("BEGIN")) {
        n = parse_block();
        *semi = 0;
    } else if (take_key("LET")) {
        n = node(N_LET, t->line);
        n->s = expect_name("a name");
        expect_sign(":=");
        n->a = parse_value();
    } else if (take_key("IF")) {
        n = node(N_IF, t->line);
        n->a = parse_value();
        expect_key("THEN");
        n->b = parse_statement(semi);
        if (is_sign(";") && tok[at + 1].kind == T_KEY && !strcmp(tok[at + 1].s, "ELSE"))
            reject(tok[at].line, "There must be no semicolon before 'ELSE'");
        if (take_key("ELSE"))
            n->c = parse_statement(semi);
    } else if (take_key("WHILE")) {
        n = node(N_WHILE, t->line);
        n->a = parse_value();
        expect_key("DO");
        n->b = parse_statement(semi);
    } else if (take_key("FOR")) {
        n = node(N_FOR, t->line);
        check_built();                          /* 'EACH' isn't built yet */
        n->s = expect_name("a name");
        expect_sign(":=");
        n->a = parse_value();
        expect_key("TO");
        n->b = parse_value();
        expect_key("DO");
        n->c = parse_statement(semi);
    } else if (take_key("ANSWER")) {
        n = node(N_ANSWER, t->line);
        n->a = parse_value();
    } else if (take_key("REFUSE")) {
        n = node(N_REFUSE, t->line);
        n->a = parse_value();
    } else if (take_key("ATTEMPT")) {
        n = node(N_ATTEMPT, t->line);
        n->a = parse_statement(semi);
        expect_key("REFUSED");
        n->s = expect_name("a name for the reason");
        expect_key("DO");
        n->b = parse_statement(semi);
    } else if (t->kind == T_NAME) {
        at++;
        if (is_sign("(")) {
            n = node(N_DO, t->line);
            n->a = parse_call(t->s, t->line);
        } else {
            n = node(N_SET, t->line);
            n->s = t->s;
            if (is_sign("="))
                reject(t->line, "Use := to set a name; = only compares");
            expect_sign(":=");
            n->a = parse_value();
        }
    } else {
        check_built();
        reject(blame(), "Expected a statement but found %s", say(t));
        return NULL;
    }
    depth--;
    return n;
}

static Node *parse_block(void)
{
    Node *n = node(N_BLOCK, tok[at].line);
    int semi, opened = tok[at].line;

    expect_key("BEGIN");
    while (!take_key("END")) {
        if (tok[at].kind == T_END)
            reject(opened, "This 'BEGIN' has no 'END'");
        Node *s = parse_statement(&semi);
        add_to(n, s);
        if (semi)
            expect_sign(";");
        else
            take_sign(";");
    }
    return n;
}

static Routine *find_routine(const char *name)
{
    for (int i = 0; i < nroutine; i++)
        if (!strcmp(routine[i].name, name))
            return &routine[i];
    return NULL;
}

static int is_builtin(const char *name)
{
    return !strcmp(name, "PRINT") || !strcmp(name, "TEXT_OF");
}

/* The whole file: programs, procedures and functions, in any order. */
static void parse_file(void)
{
    while (tok[at].kind != T_END) {
        Routine r = {0};
        r.line = tok[at].line;
        check_built();
        int function = is_key("FUNCTION");
        r.is_program = is_key("PROGRAM");
        if (!function && !r.is_program && !is_key("PROCEDURE"))
            reject(tok[at].line, "Expected 'PROGRAM', 'PROCEDURE' or 'FUNCTION' but found %s",
                   say(&tok[at]));
        at++;
        r.name = expect_name("a name");
        if (find_routine(r.name) || is_builtin(r.name))
            reject(r.line, "%s is already defined", r.name);
        for (int i = 0; r.is_program && i < nroutine; i++)
            if (routine[i].is_program)
                reject(r.line, "A file can hold only one 'PROGRAM'");

        if (!r.is_program && take_sign("(")) {
            do {
                r.arg = realloc(r.arg, (r.nargs + 1) * sizeof *r.arg);
                r.arg_kind = realloc(r.arg_kind, (r.nargs + 1) * sizeof *r.arg_kind);
                if (!r.arg || !r.arg_kind)
                    trouble("out of memory");
                r.arg[r.nargs] = expect_name("a name");
                expect_sign(":");
                r.arg_kind[r.nargs++] = expect_kind();
            } while (take_sign(","));
            expect_sign(")");
        }
        if (function) {
            expect_sign(":");
            r.answers = expect_kind();
        }
        expect_sign(";");
        r.body = parse_block();
        take_sign(";");

        routine = realloc(routine, (nroutine + 1) * sizeof *routine);
        if (!routine)
            trouble("out of memory");
        routine[nroutine++] = r;
    }
}

/* ------------------------------------------------------------------------ */
/* Checking and code                                                        */
/*                                                                          */
/* Every value ends up in %rax. A truth is 0 or 1, a number is itself, and  */
/* text is the address of an 8-byte length followed by the bytes.           */
/* Names live in 8-byte slots below %rbp.                                   */
/* ------------------------------------------------------------------------ */

static char *code;              /* the assembly so far                       */
static size_t code_len, code_cap;

static void emit(const char *fmt, ...)
{
    va_list ap;
    for (;;) {
        va_start(ap, fmt);
        int n = vsnprintf(code ? code + code_len : NULL, code_cap - code_len, fmt, ap);
        va_end(ap);
        if (n < 0)
            trouble("could not write the assembly");
        if (code && code_len + n + 1 <= code_cap) {
            code_len += n;
            return;
        }
        code_cap = (code_cap + n + 1) * 2;
        code = realloc(code, code_cap);
        if (!code)
            trouble("out of memory");
    }
}

typedef struct { char *name; int kind, slot, fixed; } Local;
static Local *local;            /* the names that can be seen right now      */
static int nlocal, caplocal, nslot;
static Routine *here;           /* the routine being written                 */
static int nlabel;

static int guard[512], nguard;  /* open 'ATTEMPT's: where each record sits   */

static int slot_at(int slot) { return -8 * (slot + 1); }

static Local *find_local(const char *name)
{
    for (int i = nlocal - 1; i >= 0; i--)
        if (!strcmp(local[i].name, name))
            return &local[i];
    return NULL;
}

/* Bring in a new name. One name means one thing: hiding is not allowed. */
static int new_local(char *name, int kind, int fixed, int line)
{
    if (find_local(name) || find_routine(name) || is_builtin(name))
        reject(line, "%s is already defined", name);
    if (nlocal == caplocal) {
        caplocal = caplocal ? caplocal * 2 : 32;
        local = realloc(local, caplocal * sizeof *local);
        if (!local)
            trouble("out of memory");
    }
    local[nlocal++] = (Local){name, kind, nslot, fixed};
    return nslot++;
}

/* Put some text in the read-only part of the program; gives its label. */
static int text_literal(const char *s, size_t len)
{
    int l = nlabel++;
    emit("\t.section .rodata\n\t.balign 8\nT%d:\t.quad %zu\n", l, len);
    for (size_t i = 0; i < len; i++)
        emit("%s%u%s", i % 16 ? "," : "\t.byte ", (unsigned char)s[i],
             i % 16 == 15 || i + 1 == len ? "\n" : "");
    emit("\t.text\n");
    return l;
}

static void want(int line, int got, int wanted, const char *where)
{
    if (got != wanted)
        reject(line, "%s must be %s, but this is %s", where, kind_name[wanted], kind_name[got]);
}

/* Refuse with one of the runtime's own reasons unless the flag jump is taken. */
static void refuse_unless(const char *jump, const char *reason, int line)
{
    emit("\t%s 1f\n\tleaq %s(%%rip), %%rax\n\tmovl $%d, %%edi\n\tjmp rt_refuse\n1:\n",
         jump, reason, line);
}

static int gen_value(Node *n);

/* A call. Gives the kind answered, K_NONE for a procedure. */
static int gen_call(Node *n)
{
    if (!strcmp(n->s, "PRINT")) {
        if (n->n != 1)
            reject(n->line, "PRINT takes one piece of text");
        int k = gen_value(n->list[0]);
        if (k == K_NUMBER || k == K_TRUTH)
            reject(n->line, "PRINT needs text; use TEXT_OF to turn %s into text", kind_name[k]);
        want(n->line, k, K_TEXT, "What is printed");
        emit("\tmovl $%d, %%edi\n\tcall rt_print\n", n->line);
        return K_NONE;
    }
    if (!strcmp(n->s, "TEXT_OF")) {
        if (n->n != 1)
            reject(n->line, "TEXT_OF takes one number or truth");
        int k = gen_value(n->list[0]);
        if (k == K_NUMBER)
            emit("\tmovl $%d, %%edi\n\tcall rt_number_text\n", n->line);
        else if (k == K_TRUTH)
            emit("\ttestq %%rax, %%rax\n\tleaq rt_false(%%rip), %%rax\n"
                 "\tleaq rt_true(%%rip), %%rcx\n\tcmovneq %%rcx, %%rax\n");
        else
            reject(n->line, "TEXT_OF takes a number or a truth, but this is %s", kind_name[k]);
        return K_TEXT;
    }

    Routine *r = find_routine(n->s);
    if (!r)
        reject(n->line, find_local(n->s) ? "%s is not a procedure or function"
                                         : "Nothing is called %s", n->s);
    if (r->is_program)
        reject(n->line, "%s is the program itself, so it can't be called", n->s);
    if (n->n != r->nargs)
        reject(n->line, "%s takes %d value%s, but %d %s given", n->s, r->nargs,
               r->nargs == 1 ? "" : "s", n->n, n->n == 1 ? "was" : "were");
    for (int i = 0; i < n->n; i++) {
        want(n->list[i]->line, gen_value(n->list[i]), r->arg_kind[i], r->arg[i]);
        emit("\tpushq %%rax\n");
    }
    emit("\tcall u_%s\n", r->name);
    if (n->n)
        emit("\taddq $%d, %%rsp\n", 8 * n->n);
    return r->answers;
}

/* a <sign> b */
static int gen_binary(Node *n)
{
    char *s = n->s;
    int ka = gen_value(n->a);
    emit("\tpushq %%rax\n");
    int kb = gen_value(n->b);
    emit("\tmovq %%rax, %%rcx\n\tpopq %%rax\n");        /* a in %rax, b in %rcx */

    if (ka != kb)
        reject(n->line, "%s can't join %s and %s", s, kind_name[ka], kind_name[kb]);

    if (!strcmp(s, "=") || !strcmp(s, "<>")) {
        if (ka == K_TEXT)
            emit("\tcall rt_same\n\tcmpq $1, %%rax\n");
        else
            emit("\tcmpq %%rcx, %%rax\n");
        emit("\t%s %%al\n\tmovzbl %%al, %%eax\n", *s == '=' ? "sete" : "setne");
        return K_TRUTH;
    }
    if (!strcmp(s, "+") && ka == K_TEXT) {
        emit("\tmovl $%d, %%edi\n\tcall rt_join\n", n->line);
        return K_TEXT;
    }
    if (ka != K_NUMBER)
        reject(n->line, "%s works on numbers, but this is %s", s, kind_name[ka]);

    if (strchr("<>", *s)) {
        const char *set = !strcmp(s, "<") ? "setl" : !strcmp(s, ">") ? "setg" :
                          !strcmp(s, "<=") ? "setle" : "setge";
        emit("\tcmpq %%rcx, %%rax\n\t%s %%al\n\tmovzbl %%al, %%eax\n", set);
        return K_TRUTH;
    }
    if (strchr("+-*", *s)) {
        emit("\t%s %%rcx, %%rax\n", *s == '+' ? "addq" : *s == '-' ? "subq" : "imulq");
        refuse_unless("jno", "rt_overflow", n->line);
        return K_NUMBER;
    }

    /* Division. The processor faults on x/0 and on lowest/-1, so both are
       dealt with before it is asked. */
    int mod = !strcmp(s, "MOD");
    emit("\ttestq %%rcx, %%rcx\n");
    refuse_unless("jne", "rt_zero", n->line);
    emit("\tcmpq $-1, %%rcx\n\tjne 2f\n");
    if (mod) {
        emit("\txorl %%eax, %%eax\n\tjmp 3f\n");
    } else {
        emit("\tnegq %%rax\n");
        refuse_unless("jno", "rt_overflow", n->line);
        emit("\tjmp 3f\n");
    }
    emit("2:\tcqto\n\tidivq %%rcx\n%s3:\n", mod ? "\tmovq %rdx, %rax\n" : "");
    return K_NUMBER;
}

/* Write the code for a value and give its kind. */
static int gen_value(Node *n)
{
    int k, l;
    Local *v;

    switch (n->what) {
    case N_TRUTH:
    case N_NUMBER:
        emit("\tmovq $%lld, %%rax\n", (long long)n->num);
        return n->what == N_TRUTH ? K_TRUTH : K_NUMBER;
    case N_TEXT:
        l = text_literal(n->s, n->len);
        emit("\tleaq T%d(%%rip), %%rax\n", l);
        return K_TEXT;
    case N_NAME:
        if (!(v = find_local(n->s)))
            reject(n->line, find_routine(n->s) || is_builtin(n->s)
                   ? "%s needs brackets after it to be used" : "Nothing is called %s", n->s);
        emit("\tmovq %d(%%rbp), %%rax\n", slot_at(v->slot));
        return v->kind;
    case N_CALL:
        if (!(k = gen_call(n)))
            reject(n->line, "%s is a procedure, so it gives no answer", n->s);
        return k;
    case N_NOT:
        want(n->line, gen_value(n->a), K_TRUTH, "What follows 'NOT'");
        emit("\txorq $1, %%rax\n");
        return K_TRUTH;
    case N_NEGATE:
        want(n->line, gen_value(n->a), K_NUMBER, "What follows -");
        emit("\tnegq %%rax\n");
        refuse_unless("jno", "rt_overflow", n->line);
        return K_NUMBER;
    case N_AND:
    case N_OR:                          /* stop as soon as the answer is known */
        l = nlabel++;
        want(n->line, gen_value(n->a), K_TRUTH, "What is joined by 'AND' or 'OR'");
        emit("\ttestq %%rax, %%rax\n\t%s L%d\n", n->what == N_AND ? "je" : "jne", l);
        want(n->line, gen_value(n->b), K_TRUTH, "What is joined by 'AND' or 'OR'");
        emit("L%d:\n", l);
        return K_TRUTH;
    case N_BINARY:
        return gen_binary(n);
    case N_CHOICE:
        l = nlabel;
        nlabel += 2;
        want(n->line, gen_value(n->a), K_TRUTH, "What follows 'IF'");
        emit("\ttestq %%rax, %%rax\n\tje L%d\n", l);
        k = gen_value(n->b);
        emit("\tjmp L%d\nL%d:\n", l + 1, l);
        if (gen_value(n->c) != k)
            reject(n->line, "Both sides of a choice must be the same kind");
        emit("L%d:\n", l + 1);
        return k;
    }
    trouble("internal: value %d", n->what);
    return 0;
}

/* Write a statement. Gives 1 if nothing after it can be reached. */
static int gen_statement(Node *n)
{
    int l, k, slot, a, b, seen = nlocal;
    Local *v;

    switch (n->what) {
    case N_BLOCK:
        for (int i = 0; i < n->n; i++)
            if (gen_statement(n->list[i])) {
                if (i + 1 < n->n)
                    reject(n->list[i + 1]->line, "This can never be reached");
                nlocal = seen;
                return 1;
            }
        nlocal = seen;                  /* the block's names end with it */
        return 0;

    case N_LET:
        k = gen_value(n->a);            /* first, so it can't mention itself */
        slot = new_local(n->s, k, 0, n->line);
        emit("\tmovq %%rax, %d(%%rbp)\n", slot_at(slot));
        return 0;

    case N_SET:
        if (!(v = find_local(n->s)))
            reject(n->line, "Nothing is called %s; use 'LET' to make it", n->s);
        if (v->fixed)
            reject(n->line, "%s can't be changed here", n->s);
        k = v->kind;
        slot = v->slot;
        want(n->line, gen_value(n->a), k, n->s);
        emit("\tmovq %%rax, %d(%%rbp)\n", slot_at(slot));
        return 0;

    case N_DO:
        if (gen_call(n->a))
            reject(n->line, "The answer from %s is not used", n->a->s);
        return 0;

    case N_IF:
        l = nlabel;
        nlabel += 2;
        want(n->line, gen_value(n->a), K_TRUTH, "What follows 'IF'");
        emit("\ttestq %%rax, %%rax\n\tje L%d\n", l);
        a = gen_statement(n->b);
        nlocal = seen;
        emit("\tjmp L%d\nL%d:\n", l + 1, l);
        b = n->c ? gen_statement(n->c) : 0;
        nlocal = seen;
        emit("L%d:\n", l + 1);
        return a && b;

    case N_WHILE:
        l = nlabel;
        nlabel += 2;
        emit("L%d:\n", l);
        want(n->line, gen_value(n->a), K_TRUTH, "What follows 'WHILE'");
        emit("\ttestq %%rax, %%rax\n\tje L%d\n", l + 1);
        gen_statement(n->b);
        nlocal = seen;
        emit("\tjmp L%d\nL%d:\n", l, l + 1);
        return 0;

    case N_FOR:                         /* both ends are worked out once */
        l = nlabel;
        nlabel += 2;
        want(n->line, gen_value(n->a), K_NUMBER, "Where 'FOR' starts");
        emit("\tpushq %%rax\n");
        want(n->line, gen_value(n->b), K_NUMBER, "Where 'FOR' stops");
        emit("\tpopq %%rcx\n");
        slot = new_local(n->s, K_NUMBER, 1, n->line);
        k = nslot++;                    /* a nameless slot for the far end */
        emit("\tmovq %%rcx, %d(%%rbp)\n\tmovq %%rax, %d(%%rbp)\n"
             "\tcmpq %%rax, %%rcx\n\tjg L%d\nL%d:\n", slot_at(slot), slot_at(k), l + 1, l);
        gen_statement(n->c);
        nlocal = seen;
        /* Test before adding, so the largest number can't overflow. */
        emit("\tmovq %d(%%rbp), %%rax\n\tcmpq %d(%%rbp), %%rax\n\tjge L%d\n"
             "\tincq %d(%%rbp)\n\tjmp L%d\nL%d:\n",
             slot_at(slot), slot_at(k), l + 1, slot_at(slot), l, l + 1);
        return 0;

    case N_ANSWER:
        if (!here->answers)
            reject(n->line, "Only a 'FUNCTION' gives an answer");
        want(n->line, gen_value(n->a), here->answers, "The answer");
        if (nguard)                     /* leave every open 'ATTEMPT' */
            emit("\tmovq %d(%%rbp), %%rcx\n\tmovq %%rcx, rt_guard(%%rip)\n", guard[0]);
        emit("\tleave\n\tret\n");
        return 1;

    case N_REFUSE:
        want(n->line, gen_value(n->a), K_TEXT, "The reason");
        emit("\tmovl $%d, %%edi\n\tjmp rt_refuse\n", n->line);
        return 1;

    case N_ATTEMPT: {
        /* A record of where to go if something refuses: the record before it,
           this routine's frame, and the address to jump to. */
        l = nlabel;
        nlabel += 2;
        nslot += 3;
        int rec = slot_at(nslot - 1);   /* the lowest of the three slots */
        if (nguard == 512)
            reject(n->line, "This is nested too deeply");
        emit("\tmovq rt_guard(%%rip), %%rax\n\tmovq %%rax, %d(%%rbp)\n"
             "\tmovq %%rbp, %d(%%rbp)\n\tleaq L%d(%%rip), %%rax\n\tmovq %%rax, %d(%%rbp)\n"
             "\tleaq %d(%%rbp), %%rax\n\tmovq %%rax, rt_guard(%%rip)\n",
             rec, rec + 8, l, rec + 16, rec);
        guard[nguard++] = rec;
        a = gen_statement(n->a);
        nlocal = seen;
        nguard--;
        emit("\tmovq %d(%%rbp), %%rax\n\tmovq %%rax, rt_guard(%%rip)\n\tjmp L%d\n", rec, l + 1);
        slot = new_local(n->s, K_TEXT, 1, n->line);
        /* rt_refuse has already put the earlier record back. */
        emit("L%d:\n\tleaq -frame_%s(%%rbp), %%rsp\n\tmovq rt_reason(%%rip), %%rax\n"
             "\tmovq %%rax, %d(%%rbp)\n", l, here->name, slot_at(slot));
        b = gen_statement(n->b);
        nlocal = seen;
        emit("L%d:\n", l + 1);
        return a && b;
    }
    }
    trouble("internal: statement %d", n->what);
    return 0;
}

/* A program, procedure or function. */
static void gen_routine(Routine *r)
{
    here = r;
    nlocal = nslot = nguard = 0;

    /* The frame's size is only known at the end, so it goes in as a name. */
    emit("\nu_%s:\n\tpushq %%rbp\n\tmovq %%rsp, %%rbp\n\tsubq $frame_%s, %%rsp\n",
         r->name, r->name);
    emit("\tcmpq rt_floor(%%rip), %%rsp\n");
    refuse_unless("ja", "rt_deep", r->line);

    for (int i = 0; i < r->nargs; i++) {        /* copy the values given */
        int slot = new_local(r->arg[i], r->arg_kind[i], 0, r->line);
        emit("\tmovq %d(%%rbp), %%rax\n\tmovq %%rax, %d(%%rbp)\n",
             16 + 8 * (r->nargs - 1 - i), slot_at(slot));
    }
    int ended = gen_statement(r->body);
    if (r->answers && !ended)
        reject(r->line, "%s can reach its end without an 'ANSWER'", r->name);
    if (!ended)
        emit("\tleave\n\tret\n");
    emit("\t.set frame_%s, %d\n", r->name, 8 * nslot);
}

/*
 * What every program carries with it. Text goes in and out in %rax, and the
 * line number for a refusal comes in %edi.
 */
static const char RUNTIME[] =
"# ---- the LOGIC 66 runtime ----\n"
"\t.macro TEXT name, words\n"
"\t.balign 8\n"
"\\name:\t.quad 9f - 8f\n"
"8:\t.ascii \"\\words\"\n"
"9:\n"
"\t.endm\n"
"\t.section .rodata\n"
"\tTEXT rt_true, \"True\"\n"
"\tTEXT rt_false, \"False\"\n"
"\tTEXT rt_overflow, \"Number. Too large\"\n"
"\tTEXT rt_zero, \"Division. By zero\"\n"
"\tTEXT rt_deep, \"Calls. Too deep\"\n"
"\tTEXT rt_memory, \"Memory. Exhausted\"\n"
"\tTEXT rt_output, \"Output. Failed\"\n"
"\tTEXT rt_newline, \"\\n\"\n"
"\tTEXT rt_head, \"\\n REFUSED\\n -------             \"\n"
"\tTEXT rt_line_is, \"\\n\\n    Line.      \"\n"
"\tTEXT rt_reason_is, \"\\n    Reason.    \"\n"
"\tTEXT rt_tail, \"\\n\\n\"\n"
"\t.bss\n"
"\t.balign 8\n"
"rt_guard:\t.skip 8\t# the innermost open 'ATTEMPT', or 0\n"
"rt_reason:\t.skip 8\t# why the last refusal happened\n"
"rt_floor:\t.skip 8\t# the stack may not go below this\n"
"rt_free:\t.skip 8\t# the next unused byte of memory\n"
"rt_limit:\t.skip 8\t# the end of that memory\n"
"rt_digits:\t.skip 40\t# room for one number, used by the last report\n"
"\t.text\n"
"\n"
"\t.globl _start\n"
"_start:\n"
"\tleaq -7340032(%rsp), %rax\t# 7 MiB: inside Linux's usual 8 MiB stack\n"
"\tmovq %rax, rt_floor(%rip)\n"
"\tcall rt_main\n"
"\tmovl $60, %eax\t\t# exit(0)\n"
"\txorl %edi, %edi\n"
"\tsyscall\n"
"\n"
"# Write the text in %rax to the file in %edi. Gives 0 in %rax if it worked.\n"
"rt_write:\n"
"\tmovq (%rax), %rdx\n"
"\tleaq 8(%rax), %rsi\n"
"1:\ttestq %rdx, %rdx\n"
"\tje 3f\n"
"\tmovl $1, %eax\n"
"\tsyscall\n"
"\tcmpq $-4, %rax\t\t# interrupted: ask again\n"
"\tje 1b\n"
"\ttestq %rax, %rax\n"
"\tjle 4f\n"
"\taddq %rax, %rsi\t\t# the kernel may take only part of it\n"
"\tsubq %rax, %rdx\n"
"\tjmp 1b\n"
"3:\txorl %eax, %eax\n"
"\tret\n"
"4:\tmovl $1, %eax\n"
"\tret\n"
"\n"
"# Print the text in %rax and end the line.\n"
"rt_print:\n"
"\tpushq %rdi\n"
"\tmovl $1, %edi\n"
"\tcall rt_write\n"
"\ttestl %eax, %eax\n"
"\tjne 1f\n"
"\tleaq rt_newline(%rip), %rax\n"
"\tcall rt_write\n"
"\ttestl %eax, %eax\n"
"\tjne 1f\n"
"\tpopq %rdi\n"
"\tret\n"
"1:\tpopq %rdi\n"
"\tleaq rt_output(%rip), %rax\n"
"\tjmp rt_refuse\n"
"\n"
"# Refuse: the reason is in %rax, the line in %edi. Goes to the innermost\n"
"# 'ATTEMPT', or ends the program with a report if there is none.\n"
"rt_refuse:\n"
"\tmovq rt_guard(%rip), %rcx\n"
"\ttestq %rcx, %rcx\n"
"\tje 1f\n"
"\tmovq %rax, rt_reason(%rip)\n"
"\tmovq (%rcx), %rdx\n"
"\tmovq %rdx, rt_guard(%rip)\n"
"\tmovq 8(%rcx), %rbp\n"
"\tjmp *16(%rcx)\n"
"1:\tpushq %rax\n"
"\tpushq %rdi\n"
"\tmovl $2, %edi\n"
"\tleaq rt_head(%rip), %rax\n"
"\tcall rt_write\n"
"\tleaq rt_file(%rip), %rax\n"
"\tcall rt_write\n"
"\tleaq rt_line_is(%rip), %rax\n"
"\tcall rt_write\n"
"\tpopq %rax\n"
"\tleaq rt_digits(%rip), %rdi\n"
"\tcall rt_format\n"
"\tleaq rt_digits(%rip), %rax\n"
"\tmovl $2, %edi\n"
"\tcall rt_write\n"
"\tleaq rt_reason_is(%rip), %rax\n"
"\tcall rt_write\n"
"\tpopq %rax\n"
"\tcall rt_write\n"
"\tleaq rt_tail(%rip), %rax\n"
"\tcall rt_write\n"
"\tmovl $60, %eax\t\t# exit(1)\n"
"\tmovl $1, %edi\n"
"\tsyscall\n"
"\n"
"# Find %rax bytes of memory; gives the address. Memory is not handed back\n"
"# until the program ends: counting who still uses it comes later.\n"
"rt_alloc:\n"
"\taddq $7, %rax\n"
"\tandq $-8, %rax\n"
"\tmovq rt_free(%rip), %rcx\n"
"\tmovq rt_limit(%rip), %rdx\n"
"\tsubq %rcx, %rdx\n"
"\tcmpq %rdx, %rax\n"
"\tja 1f\n"
"\taddq %rcx, %rax\n"
"\tmovq %rax, rt_free(%rip)\n"
"\tmovq %rcx, %rax\n"
"\tret\n"
"1:\tpushq %rdi\t\t# ask the kernel for at least another megabyte\n"
"\tpushq %rax\n"
"\tleaq 1048576(%rax), %rsi\n"
"\txorl %edi, %edi\n"
"\tmovl $3, %edx\t\t# read and write\n"
"\tmovl $0x22, %r10d\t# private, not from a file\n"
"\tmovq $-1, %r8\n"
"\txorl %r9d, %r9d\n"
"\tmovl $9, %eax\t\t# mmap\n"
"\tpushq %rsi\n"
"\tsyscall\n"
"\tpopq %rsi\n"
"\tcmpq $-4096, %rax\n"
"\tja 2f\n"
"\tmovq %rax, rt_free(%rip)\n"
"\taddq %rsi, %rax\n"
"\tmovq %rax, rt_limit(%rip)\n"
"\tpopq %rax\n"
"\tpopq %rdi\n"
"\tjmp rt_alloc\n"
"2:\tpopq %rax\n"
"\tpopq %rdi\n"
"\tleaq rt_memory(%rip), %rax\n"
"\tjmp rt_refuse\n"
"\n"
"# Join the texts in %rax and %rcx into a new one.\n"
"rt_join:\n"
"\tpushq %rax\n"
"\tpushq %rcx\n"
"\tmovq (%rax), %rax\n"
"\taddq (%rcx), %rax\n"
"\taddq $8, %rax\n"
"\tcall rt_alloc\n"
"\tpopq %r9\n"
"\tpopq %r8\n"
"\tmovq (%r8), %rcx\n"
"\tmovq (%r9), %rdx\n"
"\tleaq (%rcx,%rdx), %rsi\n"
"\tmovq %rsi, (%rax)\n"
"\tleaq 8(%rax), %rdi\n"
"\tleaq 8(%r8), %rsi\n"
"\trep movsb\n"
"\tmovq %rdx, %rcx\n"
"\tleaq 8(%r9), %rsi\n"
"\trep movsb\n"
"\tret\n"
"\n"
"# Are the texts in %rax and %rcx the same? Gives 1 or 0.\n"
"rt_same:\n"
"\tleaq 8(%rax), %rsi\n"
"\tleaq 8(%rcx), %rdi\n"
"\tmovq (%rax), %rdx\n"
"\txorl %eax, %eax\n"
"\tcmpq (%rcx), %rdx\n"
"\tjne 1f\n"
"\tmovq %rdx, %rcx\n"
"\tcmpq %rax, %rax\t\t# so that two empty texts count as equal\n"
"\trepe cmpsb\n"
"\tsete %al\n"
"1:\tret\n"
"\n"
"# Turn the number in %rax into new text.\n"
"rt_number_text:\n"
"\tpushq %rax\n"
"\tmovl $32, %eax\n"
"\tcall rt_alloc\n"
"\tmovq %rax, %rdi\n"
"\tpopq %rax\n"
"\tpushq %rdi\n"
"\tcall rt_format\n"
"\tpopq %rax\n"
"\tret\n"
"\n"
"# Write the number in %rax as text at %rdi, which has 32 bytes of room.\n"
"rt_format:\n"
"\tmovq %rax, %r8\n"
"\ttestq %rax, %rax\n"
"\tjns 1f\n"
"\tnegq %rax\t\t# read as unsigned from here, so the lowest is safe\n"
"1:\tmovl $10, %ecx\n"
"\tleaq -24(%rsp), %rsi\t# digits are made last first, below the stack\n"
"\tmovq %rsi, %r9\n"
"2:\txorl %edx, %edx\n"
"\tdivq %rcx\n"
"\taddb $48, %dl\n"
"\tdecq %rsi\n"
"\tmovb %dl, (%rsi)\n"
"\ttestq %rax, %rax\n"
"\tjne 2b\n"
"\ttestq %r8, %r8\n"
"\tjns 3f\n"
"\tdecq %rsi\n"
"\tmovb $45, (%rsi)\t# the minus sign\n"
"3:\tmovq %r9, %rcx\n"
"\tsubq %rsi, %rcx\n"
"\tmovq %rcx, (%rdi)\n"
"\taddq $8, %rdi\n"
"\trep movsb\n"
"\tret\n"
"\t.section .note.GNU-stack,\"\",@progbits\n";

/* Turn the whole tree into assembly, finding any mistakes on the way. */
static void gen_file(void)
{
    int program = 0;

    emit("# Made by l66, stage 1.\n\t.text\n");
    for (int i = 0; i < nroutine; i++) {
        gen_routine(&routine[i]);
        if (routine[i].is_program) {
            emit("\t.set rt_main, u_%s\n", routine[i].name);
            program = 1;
        }
    }
    if (!program)
        return;                 /* fine for check; build refuses it */

    const char *base = strrchr(file_name, '/');
    base = base ? base + 1 : file_name;
    int l = text_literal(base, strlen(base));
    emit("\t.set rt_file, T%d\n", l);
}

/* ------------------------------------------------------------------------ */
/* The commands                                                             */
/* ------------------------------------------------------------------------ */

/* Run a program and wait for it. Gives its exit code. */
static int run(char **argv)
{
    int status;
    pid_t pid = fork();
    if (pid < 0)
        trouble("could not start %s: %s", argv[0], strerror(errno));
    if (pid == 0) {
        execvp(argv[0], argv);
        fprintf(stderr, "l66: could not start %s: %s\n", argv[0], strerror(errno));
        _exit(127);
    }
    while (waitpid(pid, &status, 0) < 0)
        if (errno != EINTR)
            trouble("lost track of %s", argv[0]);
    return WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
}

static char *join(const char *a, const char *b)
{
    char *p = need(strlen(a) + strlen(b) + 1);
    return strcat(strcpy(p, a), b);
}

/* Assemble and link the program into `out`. Gives 1 if it worked. */
static int make_program(const char *dir, char *out)
{
    char *s = join(dir, "/p.s"), *o = join(dir, "/p.o");
    FILE *f = fopen(s, "w");
    int ok = f && fwrite(code, 1, code_len, f) == code_len && fputs(RUNTIME, f) >= 0;

    if (f && fclose(f))
        ok = 0;
    if (!ok)
        fprintf(stderr, "l66: could not write %s\n", s);
    ok = ok && run((char *[]){"as", "--64", "-o", o, s, NULL}) == 0;
    ok = ok && run((char *[]){"ld", "-m", "elf_x86_64", "-o", out, o, NULL}) == 0;
    unlink(s);
    unlink(o);
    return ok;
}

/* Rewrite the file in its proper form: capitals, and quotes on keywords.
   Spacing, comments and text are left exactly as they are. */
static void tidy(const char *path)
{
    char *tmp = join(path, ".tidy");
    struct stat st;
    size_t done = 0;
    int same = 1;
    FILE *f = fopen(tmp, "wx");         /* never write over someone's file */

    if (!f)
        trouble("%s: %s", tmp, strerror(errno));
    for (int i = 0; i < ntok; i++) {
        Token *t = &tok[i];
        fwrite(source + done, 1, t->from - done, f);
        size_t len = t->to - t->from;
        if (t->kind == T_KEY || t->kind == T_NAME) {
            const char *q = t->kind == T_KEY ? "'" : "";
            char *w = join(join(q, t->s), q);
            if (strlen(w) != len || memcmp(w, source + t->from, len))
                same = 0;
            fputs(w, f);
        } else {
            fwrite(source + t->from, 1, len, f);
        }
        done = t->to;
    }
    int bad = ferror(f);
    if (fclose(f) || bad) {
        unlink(tmp);
        trouble("could not write %s", tmp);
    }
    if (stat(path, &st) == 0)
        chmod(tmp, st.st_mode & 07777);
    if (same) {
        unlink(tmp);
    } else if (rename(tmp, path)) {     /* swap it in whole, or not at all */
        int e = errno;
        unlink(tmp);
        trouble("%s: %s", path, strerror(e));
    }
}

static int usage(void)
{
    fputs("l66 check FILE.l66    find mistakes\n"
          "l66 build FILE.l66    make a program\n"
          "l66 run   FILE.l66    make it and run it\n"
          "l66 tidy  FILE.l66    put in the capitals and quotes\n", stderr);
    return 2;
}

int main(int argc, char **argv)
{
    if (argc != 3)
        return usage();
    char *cmd = argv[1], *path = argv[2];
    size_t n = strlen(path);
    if (strcmp(cmd, "check") && strcmp(cmd, "build") && strcmp(cmd, "run") && strcmp(cmd, "tidy"))
        return usage();
    if (n < 5 || strcmp(path + n - 4, ".l66"))
        trouble("%s: LOGIC 66 files end in .l66", path);

    read_source(path);
    lex();
    parse_file();
    gen_file();                         /* also finds mistakes in kinds */

    if (!strcmp(cmd, "check"))
        return 0;
    if (!strcmp(cmd, "tidy")) {
        tidy(path);
        return 0;
    }

    int program = 0;
    for (int i = 0; i < nroutine; i++)
        program |= routine[i].is_program;
    if (!program)
        trouble("%s: there is no 'PROGRAM' in this file to %s", path, cmd);

    const char *t = getenv("TMPDIR");
    char *dir = join(t && *t ? t : "/tmp", "/l66-XXXXXX");
    if (!mkdtemp(dir))
        trouble("%s: %s", dir, strerror(errno));

    int code_out;
    if (!strcmp(cmd, "build")) {        /* hello.l66 becomes hello */
        char *out = join(path, "");
        out[n - 4] = 0;
        if (*out == '-')                /* not to be taken for an option */
            out = join("./", out);
        code_out = make_program(dir, out) ? 0 : 2;
    } else {
        char *out = join(dir, "/program");
        code_out = make_program(dir, out) ? run((char *[]){out, NULL}) : 2;
        unlink(out);
    }
    rmdir(dir);
    return code_out;
}
