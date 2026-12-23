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
 *     read_source    loads a file and checks that it is UTF-8
 *     lex            cuts it into tokens (words, numbers, text, signs)
 *     parse_*        builds a tree of nodes from the tokens
 *     gen_*          checks the kinds of value and writes the assembly
 *     runtime.s      the helpers every program carries with it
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

typedef struct Token Token;
typedef struct Source Source;
struct Source {
    char *name;                 /* the file, as the user typed it            */
    char *text;                 /* its whole contents, with a 0 after them   */
    size_t len;
    Token *tok;                 /* its tokens, ending with T_END             */
    int ntok, captok;
    int number;                 /* its place in all[]                        */
    dev_t dev;                  /* which file it really is, so that 'USE'    */
    ino_t ino;                  /* brings each one in only once              */
    struct Source **uses;       /* the files it uses                         */
    int nuses, ordered;
};

static Source **all;            /* every file of the program                 */
static int nsource;
static Source *src;             /* the one being worked on                   */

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
    const char *p = src->text, *e;
    va_list ap;
    int n;

    for (n = 1; n < line && *p; p++)            /* find the line */
        if (*p == '\n')
            n++;
    while (*p == ' ' || *p == '\t')
        p++;
    e = p + strcspn(p, "\r\n");

    fprintf(stderr, "\n REJECTED\n --------            %s\n\n", src->name);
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

struct Token {
    int kind, line;
    size_t from, to;            /* where it sits in the source, for tidy     */
    char *s;                    /* word, sign or decoded text                */
    size_t len;                 /* length of s: text may hold any byte but 0 */
    int64_t num;
};

static int at;                  /* the parser's place in src->tok            */
#define now (src->tok[at])

/* The words the language keeps for itself. The number is the stage that
   brings the word in: anything above 1 is recognised but not built yet, and
   0 is part of stage 1 that is still to come.

   The words marked soft only mean something inside a 'PACKAGE' or 'SYSTEM'.
   Without quotes they are ordinary names. */
static const struct { const char *word; int stage, soft; } keywords[] = {
    {"PROGRAM",1,0},{"PROCEDURE",1,0},{"FUNCTION",1,0},{"BEGIN",1,0},
    {"END",1,0},{"LET",1,0},{"IF",1,0},{"THEN",1,0},{"ELSE",1,0},
    {"WHILE",1,0},{"DO",1,0},{"FOR",1,0},{"EACH",1,0},{"IN",1,0},{"TO",1,0},
    {"ADD",1,0},{"ANSWER",1,0},{"REFUSE",1,0},{"ATTEMPT",1,0},{"REFUSED",1,0},
    {"NOT",1,0},{"AND",1,0},{"OR",1,0},{"MOD",1,0},{"TRUE",1,0},{"FALSE",1,0},
    {"TRUTH",1,0},{"NUMBER",1,0},{"TEXT",1,0},{"LIST",1,0},{"OF",1,0},
    {"RECORD",1,0},{"USE",1,0},
    {"BYTES",1,0},
    {"EXTERNAL",0,0},{"AS",0,0},
    {"FACT",1,0},{"RULE",1,0},{"WHEN",2,0},{"CHANGED",2,0},
    {"SYSTEM",1,0},{"MODULE",1,0},{"OPTION",1,0},{"OVERRIDE",1,0},{"CONTAINS",1,1},{"FILE",1,1},
    {"PACKAGE",3,0},{"ASSIMILATE",3,0},
    {"VERSION",3,1},{"SOURCE",3,1},{"CHECKSUM",3,1},{"NEEDS",3,1},
    {"BUILD",3,1},{"FROM",1,1},{"SERVICE",1,1},{"RUN",1,1},
};
#define NKEY ((int)(sizeof keywords / sizeof *keywords))

static int find_keyword(const char *w)
{
    for (int i = 0; i < NKEY; i++)
        if (!strcmp(keywords[i].word, w))
            return i;
    return -1;
}

/* Load a file into `src`. Refuse anything that is not plain UTF-8 text.
   Gives 0, and sets `src` all the same, if it is already part of the program. */
static int read_source(char *path)
{
    FILE *f = fopen(path, "rb");
    struct stat st;
    size_t cap = 65536, n;

    if (!f || fstat(fileno(f), &st))
        trouble("%s: %s", path, strerror(errno));
    if (S_ISDIR(st.st_mode))
        trouble("%s: is a directory", path);
    for (int i = 0; i < nsource; i++)
        if (all[i]->dev == st.st_dev && all[i]->ino == st.st_ino) {
            fclose(f);
            src = all[i];
            return 0;
        }
    if (nsource == 2000)
        trouble("too many files");

    all = realloc(all, (nsource + 1) * sizeof *all);
    if (!all)
        trouble("out of memory");
    src = all[nsource] = need(sizeof *src);
    src->number = nsource++;
    src->name = path;
    src->dev = st.st_dev;
    src->ino = st.st_ino;
    src->text = need(cap);
    while ((n = fread(src->text + src->len, 1, cap - src->len - 1, f)) > 0) {
        src->len += n;
        if (cap - src->len < 2) {
            if (cap > 32u << 20)
                trouble("%s: too large", path);
            src->text = realloc(src->text, cap *= 2);
            if (!src->text)
                trouble("out of memory");
        }
    }
    if (ferror(f))
        trouble("%s: %s", path, strerror(errno));
    fclose(f);
    src->text[src->len] = 0;

    /* Walk the bytes, checking each UTF-8 sequence. */
    int line = 1;
    for (size_t i = 0; i < src->len; ) {
        unsigned char c = src->text[i];
        int more = c < 0x80 ? 0 : c >= 0xC2 && c <= 0xDF ? 1 :
                   (c & 0xF0) == 0xE0 ? 2 : c >= 0xF0 && c <= 0xF4 ? 3 : -1;
        if (c == 0 || more < 0)
            reject(line, "This byte is not UTF-8 text");
        for (int k = 1; k <= more; k++) {
            unsigned char d = src->text[i + k];    /* the final NUL stops this */
            if ((d & 0xC0) != 0x80 ||
                (k == 1 && ((c == 0xE0 && d < 0xA0) || (c == 0xED && d > 0x9F) ||
                            (c == 0xF0 && d < 0x90) || (c == 0xF4 && d > 0x8F))))
                reject(line, "This byte is not UTF-8 text");
        }
        if (c == '\n' && ++line > 1000000)
            trouble("%s: too many lines", path);
        i += 1 + more;
    }
    return 1;
}

static int word_start(int c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'); }
static int digit(int c)      { return c >= '0' && c <= '9'; }
static int word_char(int c)  { return word_start(c) || digit(c) || c == '_'; }

/* Copy a word out of the source in capitals. */
static char *capitals(size_t from, size_t to)
{
    char *w = need(to - from + 1);
    for (size_t i = from; i < to; i++)
        w[i - from] = src->text[i] >= 'a' && src->text[i] <= 'z' ? src->text[i] - 32 : src->text[i];
    return w;
}

/* Text of several lines, between """ and """. Everything in it is taken exactly
   as written, so nothing needs a backslash. The closing """ is on a line of its
   own, and however far it is indented is taken off every line. */
static char *lex_lines(size_t *place, int *line, size_t *size)
{
    const char *text = src->text;
    size_t i = *place + 3, first, close, in, n = 0;
    int opened = *line, at_line;

    while (text[i] == ' ' || text[i] == '\t')
        i++;
    if (text[i] != '\n')
        reject(opened, "Text that opens with \"\"\" begins on the next line");
    first = i + 1;
    for (close = first; ; ) {               /* find the line that closes it */
        in = strspn(text + close, " \t");
        if (!strncmp(text + close + in, "\"\"\"", 3))
            break;
        close += strcspn(text + close, "\n");
        if (!text[close])
            reject(opened, "This text has no closing \"\"\" on a line of its own");
        close++;
    }
    char *s = need(close - first + 1);
    at_line = opened;
    for (i = first; i < close; ) {
        size_t len = strcspn(text + i, "\n");
        at_line++;
        if (len >= in && !memcmp(text + i, text + close, in)) {
            memcpy(s + n, text + i + in, len - in);
            n += len - in;
        } else if (strspn(text + i, " \t") < len) {
            reject(at_line, "This line is indented less than the \"\"\" that closes the text");
        }
        s[n++] = '\n';
        i += len + 1;
    }
    *place = close + in + 3;
    *line = at_line + 1;
    *size = n;
    return s;
}

static Token *add_token(int kind, int line, size_t from, size_t to)
{
    if (src->ntok == src->captok) {
        src->captok = src->captok ? src->captok * 2 : 256;
        src->tok = realloc(src->tok, src->captok * sizeof *src->tok);
        if (!src->tok)
            trouble("out of memory");
    }
    Token *t = &src->tok[src->ntok++];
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
        char c = src->text[i];

        if (c == '\n') { line++; i++; continue; }
        if (c == ' ' || c == '\t' || c == '\r') { i++; continue; }
        if (c == '-' && src->text[i + 1] == '-') {         /* comment */
            while (src->text[i] && src->text[i] != '\n')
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
            while (word_char(src->text[i]))
                i++;
            if (i == w || src->text[i] != '\'')
                reject(line, "A keyword needs a quote on both sides, like 'IF'");
            char *s = capitals(w, i++);
            if (find_keyword(s) < 0)
                reject(line, "'%s' is not a LOGIC 66 keyword", s);
            t = add_token(T_KEY, line, from, i);
            t->s = s;
        } else if (word_start(c)) {     /* a name, or a keyword without quotes */
            while (word_char(src->text[i]))
                i++;
            char *s = capitals(from, i);
            int k = find_keyword(s);
            t = add_token(k >= 0 && !keywords[k].soft ? T_KEY : T_NAME, line, from, i);
            t->s = s;
        } else if (digit(c)) {
            uint64_t v = 0;
            while (digit(src->text[i]) || src->text[i] == '_') {
                if (src->text[i] != '_') {
                    unsigned d = src->text[i] - '0';
                    if (v > ((uint64_t)INT64_MAX - d) / 10)
                        reject(line, "This number is too large");
                    v = v * 10 + d;
                }
                i++;
            }
            if (src->text[i - 1] == '_' || word_start(src->text[i]))
                reject(line, "This is neither a number nor a name");
            t = add_token(T_NUMBER, line, from, i);
            t->num = (int64_t)v;
            t->s = "a number";
        } else if (!strncmp(src->text + i, "\"\"\"", 3)) {
            int first = line;
            size_t n;
            char *s = lex_lines(&i, &line, &n);
            t = add_token(T_TEXT, first, from, i);
            t->s = s;
            t->len = n;
        } else if (c == '"') {
            size_t cap = strcspn(src->text + i + 1, "\n") + 1, n = 0;
            char *s = need(cap);
            for (i++; src->text[i] != '"'; i++) {
                if (!src->text[i] || src->text[i] == '\n')
                    reject(line, "This text has no closing \"");
                if (src->text[i] != '\\') { s[n++] = src->text[i]; continue; }
                switch (src->text[++i]) {
                case 'n':  s[n++] = '\n'; break;
                case 't':  s[n++] = '\t'; break;
                case '"':  s[n++] = '"';  break;
                case '\\': s[n++] = '\\'; break;
                default:   reject(line, "Only \\n, \\t, \\\" and \\\\ may follow a backslash");
                }
            }
            t = add_token(T_TEXT, line, from, ++i);
            t->s = s;
            t->len = n;
        } else {                                        /* signs */
            static const char *two[] = {":=", "<>", "<=", ">="};
            int n = 0;
            for (int k = 0; k < 4; k++)
                if (!strncmp(src->text + i, two[k], 2))
                    n = 2;
            if (!n && strchr("+-*/=<>():;,.[]", c))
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

/* A kind of value as it is written: 'LIST' 'OF' UNIT and so on. Records can be
   used before they are defined, so names are only looked up at the end. */
typedef struct {
    int lists;                  /* how many times 'LIST' 'OF' comes first    */
    int plain;                  /* K_TRUTH and so on, or K_NONE for a record */
    char *name;                 /* the record's name                         */
    int line;
} Written;

enum { K_NONE, K_TRUTH, K_NUMBER, K_TEXT, K_BYTES };    /* always there */

/* In the table of built-in procedures: text or bytes, whichever is given. */
#define K_EITHER (-1)

enum {
    N_TRUTH, N_NUMBER, N_TEXT, N_NAME, N_CALL,          /* values      */
    N_NOT, N_NEGATE, N_AND, N_OR, N_BINARY, N_CHOICE,
    N_FIELD, N_PLACE, N_LIST, N_EMPTY, N_MAKE,
    N_BLOCK, N_LET, N_SET, N_ADD, N_DO, N_IF,           /* statements  */
    N_WHILE, N_FOR, N_EACH, N_ANSWER, N_REFUSE, N_ATTEMPT,
    N_CONTAINS, N_UNIT, N_FILE, N_SERVICE,
};

typedef struct Node Node;
struct Node {
    int what, line;
    char *s;                    /* a name, a sign or text                    */
    size_t len;
    int64_t num;
    Node *a, *b, *c;            /* the parts, in the order they are written  */
    Node **list;                /* statements of a block, values of a call   */
    char **names;               /* N_MAKE: the field each value is for       */
    int n;
    Written of;                 /* N_EMPTY: the kind of the list             */
};

typedef struct {                /* a program, procedure or function          */
    char *name;
    Source *src;
    int line, is_program, is_function;
    int is_system;              /* a program that gives a description        */
    int is_module;              /* a part of a system, with options          */
    int visited, placed;        /* used to put modules in order              */
    char **arg;
    Written *arg_of, answer_of;
    int *arg_kind, nargs;
    int answers;                /* the kind given back, or K_NONE            */
    Node *body;
} Routine;

typedef struct {
    char *name;
    Source *src;
    int line;
    char **field;
    Written *field_of;
    int *field_kind, nfields;
    int kind;                   /* its own kind                              */
    int looking;                /* used to find records inside themselves    */
} Record;

static Record **record;
static int nrecord;

typedef struct {                /* a 'LET' outside everything else           */
    char *name;
    Source *src;
    Node *value;
    int line, kind;             /* the kind is known once it has been made   */
} Shared;

static Shared *shared;
static int nshared;

typedef struct {                /* something about a module that can be set  */
    char *name, *module;        /* its own name, and whose it is             */
    char *full;                 /* both: "DESK.COLUMNS"                      */
    Source *src;
    Written of;                 /* its kind, if that is all that is given    */
    Node *usual;                /* or what it is unless it is set            */
    size_t from, to;            /* where that is in the file                 */
    int line, kind;
} Option;

static Option *option;
static int noption;

typedef struct {                /* a 'FACT', or a 'RULE' if it has a value   */
    char *name;
    Source *src;
    Written of;
    Node *value;
    int line, kind;
    int visited;                /* 1 while its needs are being followed, 2 after */
} Fact;

static Fact *fact;
static int nfact;

static Source **file_order;     /* the files, with any a file uses before it */
static int nfile_order;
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

typedef struct {
    char *path;
    Source *by;                 /* the file that asked                       */
} Use;

static Use *used;               /* files asked for by 'USE', still to read   */
static int nused;
static int depth;               /* how far nested, so it can't run away      */

static void deeper(void)
{
    if (++depth > 500)
        reject(now.line, "This is nested too deeply");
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

static int is_key(const char *w)  { return now.kind == T_KEY  && !strcmp(now.s, w); }
static int is_sign(const char *w) { return now.kind == T_SIGN && !strcmp(now.s, w); }
static int take_key(const char *w)  { return is_key(w)  ? ++at : 0; }
static int take_sign(const char *w) { return is_sign(w) ? ++at : 0; }

/* A missing sign is reported on the line it should have ended. */
static int blame(void)
{
    return at && src->tok[at - 1].line < now.line ? src->tok[at - 1].line : now.line;
}

static void expect_key(const char *w)
{
    if (!take_key(w))
        reject(blame(), "Expected '%s' but found %s", w, say(&now));
}

static void expect_sign(const char *w)
{
    if (!take_sign(w))
        reject(blame(), "Expected %s but found %s", w, say(&now));
}

/* If this is a word whose stage hasn't been built, say so plainly. */
static void check_built(void)
{
    if (now.kind != T_KEY)
        return;
    int k = find_keyword(now.s);
    if (keywords[k].stage == 0)
        reject(now.line, "'%s' is planned but not built yet", now.s);
    if (keywords[k].stage > 1)
        reject(now.line, "'%s' arrives in stage %d", now.s, keywords[k].stage);
}

static char *expect_name(const char *what)
{
    if (now.kind == T_KEY)
        reject(now.line, "'%s' is a keyword, so it can't be %s", now.s, what);
    if (now.kind != T_NAME)
        reject(blame(), "Expected %s but found %s", what, say(&now));
    return src->tok[at++].s;
}

static Written parse_kind(void)
{
    Written w = {0};
    w.line = now.line;
    while (take_key("LIST")) {
        expect_key("OF");
        if (++w.lists > 100)
            reject(now.line, "This is nested too deeply");
    }
    check_built();
    if (take_key("TRUTH"))       w.plain = K_TRUTH;
    else if (take_key("NUMBER")) w.plain = K_NUMBER;
    else if (take_key("TEXT"))   w.plain = K_TEXT;
    else if (take_key("BYTES"))  w.plain = K_BYTES;
    else if (now.kind == T_NAME) w.name = src->tok[at++].s;
    else
        reject(blame(), "Expected a kind of value but found %s", say(&now));
    return w;
}

static Node *parse_value(void);

/* NAME(value, value, ...): the name has been read already. If the first thing
   inside is FIELD := value, this makes a record. */
static Node *parse_call(char *name, int line)
{
    Node *n = node(N_CALL, line);
    n->s = name;
    expect_sign("(");
    if (now.kind == T_NAME && src->tok[at + 1].kind == T_SIGN &&
        !strcmp(src->tok[at + 1].s, ":=")) {
        n->what = N_MAKE;
        do {
            n->names = realloc(n->names, (n->n + 1) * sizeof *n->names);
            if (!n->names)
                trouble("out of memory");
            n->names[n->n] = expect_name("the name of a field");
            expect_sign(":=");
            add_to(n, parse_value());
        } while (take_sign(","));
    } else if (!is_sign(")")) {
        do
            add_to(n, parse_value());
        while (take_sign(","));
    }
    expect_sign(")");
    return n;
}

/* What may follow a value: .FIELD and [place], any number of times. */
static Node *parse_path(Node *n)
{
    int steps = 0;
    for (;;) {
        Node *m;
        if (is_sign(".") || is_sign("["))
            if (++steps > 500)
                reject(now.line, "This is nested too deeply");
        if (is_sign(".")) {
            m = node(N_FIELD, src->tok[at++].line);
            m->s = expect_name("the name of a field");
        } else if (is_sign("[")) {
            m = node(N_PLACE, src->tok[at++].line);
            m->b = parse_value();
            expect_sign("]");
        } else {
            return n;
        }
        m->a = n;
        n = m;
    }
}

/* The smallest parts of a value. */
static Node *parse_part(void)
{
    Token *t = &now;
    Node *n;

    deeper();
    if (take_sign("(")) {
        n = parse_value();
        expect_sign(")");
    } else if (take_sign("-")) {
        n = node(N_NEGATE, t->line);
        n->a = parse_part();
        depth--;
        return n;
    } else if (take_sign("[")) {                /* [value, value, ...] */
        n = node(N_LIST, t->line);
        if (is_sign("]"))
            reject(t->line, "An empty list needs its kind, like 'LIST' 'OF' 'TEXT'");
        do
            add_to(n, parse_value());
        while (take_sign(","));
        expect_sign("]");
    } else if (is_key("LIST")) {                /* an empty list */
        n = node(N_EMPTY, t->line);
        n->of = parse_kind();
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
    n = parse_path(n);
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
        Token *t = &src->tok[at++];
        n = pair(n, t, parse_part());
    }
    return n;
}

static Node *parse_sum(void)
{
    Node *n = parse_product();
    while (is_sign("+") || is_sign("-")) {
        Token *t = &src->tok[at++];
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
        Node *n = node(N_NOT, src->tok[at++].line);
        deeper();
        n->a = parse_comparison();
        depth--;
        return n;
    }
    Node *n = parse_sum();
    if (is_comparison()) {
        Token *t = &src->tok[at++];
        n = pair(n, t, parse_sum());
        if (is_comparison())
            reject(now.line, "Compare two values at a time, and join them with 'AND'");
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
            reject(now.line, "'AND' and 'OR' need brackets when they are mixed");
        Node *m = node(what, src->tok[at++].line);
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
        n = node(N_CHOICE, src->tok[at++].line);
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
static Node *parse_body(int opened, const char *opener);

/* FIREFOX_BIN is the unit firefox-bin. */
static char *unit_name(const char *s)
{
    char *u = need(strlen(s) + 1);
    for (int i = 0; s[i]; i++)
        u[i] = s[i] == '_' ? '-' : tolower((unsigned char)s[i]);
    return u;
}

/* 'CONTAINS' unit, unit, ...: a bare name is a unit, unless it is the name of
   a value, which is only known later. Anything else is worked out. */
static Node *parse_contains(void)
{
    Node *n = node(N_CONTAINS, src->tok[at++].line);
    do {
        Token *t = &now, *next = &src->tok[at + 1];
        if (t->kind == T_NAME && next->kind == T_SIGN && (!strcmp(next->s, ",") || !strcmp(next->s, ";"))) {
            Node *u = node(N_UNIT, t->line);
            u->s = t->s;
            at++;
            add_to(n, u);
        } else {
            add_to(n, parse_value());
        }
    } while (take_sign(","));
    return n;
}

/* Take a word that is a keyword here, with or without its quotes. */
static int take_word(const char *w)
{
    if ((now.kind != T_KEY && now.kind != T_NAME) || strcmp(now.s, w))
        return 0;
    now.kind = T_KEY;                   /* for tidy */
    at++;
    return 1;
}

/* Is this SERVICE, typed without its quotes? Only the keyword can come
   straight before a name or text. */
static int soft_service(void)
{
    Token *next = &src->tok[at + 1];
    if (now.kind != T_NAME || strcmp(now.s, "SERVICE")
        || (next->kind != T_TEXT && next->kind != T_NAME))
        return 0;
    now.kind = T_KEY;
    return 1;
}

/* 'SERVICE' NAME; ['FROM' unit;] 'RUN' word, word, ...; 'END' */
static Node *parse_service(void)
{
    Node *n = node(N_SERVICE, src->tok[at++].line);
    Token *t = &now;

    if (t->kind != T_NAME && t->kind != T_TEXT)
        reject(blame(), "Expected a name for the service but found %s", say(t));
    at++;
    n->s = t->kind == T_NAME ? unit_name(t->s) : t->s;
    n->len = t->kind == T_NAME ? strlen(n->s) : t->len;
    expect_sign(";");
    if (take_word("FROM")) {
        Token *next = &src->tok[at + 1];
        if (now.kind == T_NAME && next->kind == T_SIGN && !strcmp(next->s, ";")) {
            n->a = node(N_UNIT, now.line);
            n->a->s = src->tok[at++].s;
        } else {
            n->a = parse_value();
        }
        expect_sign(";");
    }
    if (!take_word("RUN"))
        reject(blame(), "Expected 'RUN' and what the service runs, but found %s", say(&now));
    do
        add_to(n, parse_value());
    while (take_sign(","));
    expect_sign(";");
    if (take_key("WHILE")) {            /* only while this is so */
        n->b = parse_value();
        expect_sign(";");
    }
    if (!take_key("END"))
        reject(blame(), "Expected 'WHILE' or 'END' after what the service runs, but found %s", say(&now));
    return n;
}

/* Is this CONTAINS, typed without its quotes? It is an ordinary name too, so
   look at what follows. If so, note that it is a keyword, for tidy. */
static int soft_contains(void)
{
    Token *next = &src->tok[at + 1];
    if (now.kind != T_NAME || strcmp(now.s, "CONTAINS"))
        return 0;
    if (next->kind == T_SIGN && strcmp(next->s, "["))
        return 0;
    if (next->kind == T_SIGN)           /* CONTAINS[1] := ... or a list */
        for (int i = at + 1; src->tok[i].kind != T_END; i++)
            if (src->tok[i].kind == T_SIGN) {
                if (!strcmp(src->tok[i].s, ":=")) return 0;
                if (!strcmp(src->tok[i].s, ";")) break;
            }
    now.kind = T_KEY;
    return 1;
}

/*
 * One statement, without its semicolon. *semi is set if one must follow:
 * a statement that ends in a 'BEGIN' ... 'END' block doesn't need one.
 */
/* The program whose files are being given, inside 'PROGRAM' ... 'END'. */
static Token *files_of;

/* 'PROGRAM' FOOT; ... 'END', as a statement: the settings of one program. It
   is an ordinary block, except that 'FILE' can be used in it. */
static Node *parse_settings(void)
{
    int opened = src->tok[at++].line;
    Token *t = &now;
    Node *n;

    if (files_of)
        reject(opened, "The settings of one program can't be inside another's");
    if (t->kind != T_NAME && t->kind != T_TEXT)
        reject(blame(), "Expected a program's name but found %s", say(t));
    at++;
    expect_sign(";");
    files_of = t;
    n = parse_body(opened, "PROGRAM");
    files_of = NULL;
    return n;
}

/* Is this FILE, typed without its quotes? As with CONTAINS, look at what
   follows: nothing but the keyword can come straight before a name or text. */
static int soft_file(void)
{
    Token *next = &src->tok[at + 1];
    if (now.kind != T_NAME || strcmp(now.s, "FILE") || !files_of
        || (next->kind != T_TEXT && next->kind != T_NAME))
        return 0;
    now.kind = T_KEY;
    return 1;
}

/* 'FILE' name := text */
static Node *parse_file_given(void)
{
    Node *n = node(N_FILE, src->tok[at++].line);
    if (!files_of)
        reject(n->line, "'FILE' belongs inside 'PROGRAM' ... 'END', which says whose file it is");
    n->s = files_of->s;
    n->len = files_of->len;
    if (files_of->kind == T_NAME) {
        n->s = unit_name(n->s);
        n->len = strlen(n->s);
    }
    n->a = parse_value();
    expect_sign(":=");
    n->b = parse_value();
    return n;
}

static Node *parse_statement(int *semi)
{
    Token *t = &now;
    Node *n;

    deeper();
    *semi = 1;
    if (is_key("BEGIN")) {
        n = parse_block();
        *semi = 0;
    } else if (soft_contains() || is_key("CONTAINS")) {
        n = parse_contains();
    } else if (is_key("PROGRAM")) {
        n = parse_settings();
        *semi = 0;
    } else if (soft_service() || is_key("SERVICE")) {
        n = parse_service();
        *semi = 0;
    } else if (soft_file() || is_key("FILE")) {
        n = parse_file_given();
    } else if (is_key("OPTION")) {
        reject(t->line, "A module's options come first, before anything it does");
    } else if (take_key("OVERRIDE")) {
        n = node(N_SET, t->line);
        n->num = 1;
        n->a = node(N_NAME, now.line);
        n->a->s = expect_name("a module's name");
        n->a = parse_path(n->a);
        expect_sign(":=");
        n->b = parse_value();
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
        if (is_sign(";") && src->tok[at + 1].kind == T_KEY && !strcmp(src->tok[at + 1].s, "ELSE"))
            reject(now.line, "There must be no semicolon before 'ELSE'");
        if (take_key("ELSE"))
            n->c = parse_statement(semi);
    } else if (take_key("WHILE")) {
        n = node(N_WHILE, t->line);
        n->a = parse_value();
        expect_key("DO");
        n->b = parse_statement(semi);
    } else if (take_key("FOR")) {
        n = node(N_FOR, t->line);
        if (take_key("EACH")) {
            n->what = N_EACH;
            n->s = expect_name("a name");
            expect_key("IN");
            n->a = parse_value();
            expect_key("DO");
            n->c = parse_statement(semi);
            depth--;
            return n;
        }
        n->s = expect_name("a name");
        expect_sign(":=");
        n->a = parse_value();
        expect_key("TO");
        n->b = parse_value();
        expect_key("DO");
        n->c = parse_statement(semi);
    } else if (take_key("ADD")) {
        n = node(N_ADD, t->line);
        n->b = parse_value();
        expect_key("TO");
        n->a = node(N_NAME, now.line);
        n->a->s = expect_name("the name of a list");
        n->a = parse_path(n->a);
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
            if (n->a->what == N_MAKE)
                reject(t->line, "This record is made but not used");
            if (is_sign(".") || is_sign("[") || is_sign(":="))
                reject(t->line, "An answer can't be changed; use 'LET' to name it first");
        } else {
            n = node(N_SET, t->line);
            n->a = node(N_NAME, t->line);
            n->a->s = t->s;
            n->a = parse_path(n->a);
            if (is_sign("="))
                reject(t->line, "Use := to set a name; = only compares");
            expect_sign(":=");
            n->b = parse_value();
        }
    } else {
        check_built();
        reject(blame(), "Expected a statement but found %s", say(t));
        return NULL;
    }
    depth--;
    return n;
}

/* Statements up to 'END'. The word that opened them has been read. */
static Node *parse_body(int opened, const char *opener)
{
    Node *n = node(N_BLOCK, opened);
    int semi;

    while (!take_key("END")) {
        if (now.kind == T_END)
            reject(opened, "This '%s' has no 'END'", opener);
        Node *s = parse_statement(&semi);
        add_to(n, s);
        if (semi)
            expect_sign(";");
        else
            take_sign(";");
    }
    return n;
}

static Node *parse_block(void)
{
    int opened = now.line;
    expect_key("BEGIN");
    return parse_body(opened, "BEGIN");
}

static Routine *find_routine(const char *name)
{
    for (int i = 0; i < nroutine; i++)
        if (!strcmp(routine[i].name, name))
            return &routine[i];
    return NULL;
}

static Record *find_record(const char *name)
{
    for (int i = 0; i < nrecord; i++)
        if (!strcmp(record[i]->name, name))
            return record[i];
    return NULL;
}

/* In the table below: */
#define K_WORDS (-2)            /* a list of text  */
#define K_LUMPS (-3)            /* a list of bytes */
#define K_COUNTS (-4)           /* a list of numbers */

/* Procedures and functions that are part of the language. Each is a helper
   in runtime.s. PRINT's kinds are checked by hand, to give better advice, and
   TEXT_OF and COUNT take more than one kind, so gen_builtin deals with those. */
static const struct {
    const char *name;
    int nargs, arg[4];          /* the kinds it takes                        */
    int answers;                /* the kind it gives                         */
    const char *helper;
} builtin[] = {
    {"PRINT",         1, {K_TEXT},                       K_NONE,   "rt_print"},
    {"SAY",           1, {K_TEXT},                       K_NONE,   "rt_say"},
    {"KEY",           0, {0},                            K_NUMBER, "rt_key"},
    {"FORGET_KEYS",   0, {0},                            K_NONE,   "rt_forget_keys"},
    {"STOP",          1, {K_NUMBER},                     K_NONE,   "rt_stop"},
    {"TEXT_OF",       1, {K_NONE},                       K_TEXT,   NULL},
    {"COUNT",         1, {K_NONE},                       K_NUMBER, NULL},
    {"LENGTH",        1, {K_EITHER},                     K_NUMBER, NULL},
    {"SLICE",         3, {K_EITHER, K_NUMBER, K_NUMBER}, K_EITHER, "rt_slice"},
    {"BYTE_AT",       2, {K_EITHER, K_NUMBER},           K_NUMBER, "rt_byte_at"},
    {"CHARACTER",     1, {K_NUMBER},                     K_TEXT,   "rt_character"},
    {"BYTE",          1, {K_NUMBER},                     K_BYTES,  "rt_byte"},
    {"BYTES_OF",      1, {K_TEXT},                       K_BYTES,  "rt_text_bytes"},
    {"READ_FILE",     1, {K_EITHER},                     K_TEXT,   "rt_read_file"},
    {"READ_BYTES",    1, {K_EITHER},                     K_BYTES,  "rt_read_bytes"},
    {"WRITE_FILE",    2, {K_EITHER, K_EITHER},           K_NONE,   "rt_write_file"},
    {"MAKE_FOLDER",   1, {K_EITHER},                     K_NONE,   "rt_make_folder"},
    {"MAKE_LINK",     2, {K_EITHER, K_EITHER},           K_NONE,   "rt_make_link"},
    {"MAKE_RUNNABLE", 1, {K_EITHER},                     K_NONE,   "rt_make_runnable"},
    {"MOVE",          2, {K_EITHER, K_EITHER},           K_NONE,   "rt_move"},
    {"REMOVE",        1, {K_EITHER},                     K_NONE,   "rt_remove"},
    {"EXISTS",        1, {K_EITHER},                     K_TRUTH,  "rt_exists"},
    {"NAMES_IN",      1, {K_EITHER},                     K_LUMPS,  "rt_names_in"},
    {"SETTING",       1, {K_TEXT},                       K_TEXT,   "rt_setting"},
    {"PROGRAM_PLACE", 0, {0},                            K_TEXT,   "rt_program_place"},
    {"ARGUMENTS",     0, {0},                            K_WORDS,  "rt_arguments"},
    {"COMMAND",       1, {K_WORDS},                      K_NUMBER, "rt_command"},
    {"OUTPUT_OF",     1, {K_WORDS},                      K_TEXT,   "rt_output_of"},
    {"PLACE_OF",      1, {K_TEXT},                       K_TEXT,   "rt_place_of"},
    {"HEAR_HARDWARE", 0, {0},                            K_NONE,   "rt_hear_hardware"},
    {"START",         3, {K_WORDS, K_WORDS, K_TEXT},     K_NUMBER, "rt_start"},
    {"NEXT_EVENT",    1, {K_NUMBER},                     K_COUNTS, "rt_next_event"},
    {"SEND",          2, {K_NUMBER, K_NUMBER},           K_NONE,   "rt_send"},
    {"MOUNT",         4, {K_TEXT, K_TEXT, K_TEXT, K_TEXT}, K_NONE, "rt_mount"},
    {"LOAD_MODULE",   1, {K_TEXT},                       K_NONE,   "rt_load_module"},
    {"HOST_NAME",     1, {K_TEXT},                       K_NONE,   "rt_host_name"},
    {"TAKE_RESTART_KEYS", 0, {0},                        K_NONE,   "rt_take_keys"},
    {"POWER_OFF",     0, {0},                            K_NONE,   "rt_power_off"},
    {"RESTART",       0, {0},                            K_NONE,   "rt_restart"},
};
#define NBUILTIN ((int)(sizeof builtin / sizeof *builtin))

static int is_builtin(const char *name)
{
    for (int i = 0; i < NBUILTIN; i++)
        if (!strcmp(builtin[i].name, name))
            return 1;
    return 0;
}

/* The option called NAME of MODULE. */
static Option *find_option(const char *module, const char *name)
{
    for (int i = 0; i < noption; i++)
        if (!strcmp(option[i].module, module) && !strcmp(option[i].name, name))
            return &option[i];
    return NULL;
}

static int is_module(const char *name)
{
    Routine *r = find_routine(name);
    return r && r->is_module;
}

static Shared *find_shared(const char *name)
{
    for (int i = 0; i < nshared; i++)
        if (!strcmp(shared[i].name, name))
            return &shared[i];
    return NULL;
}

/* A new name for the whole program may be used only once. */
static char *define_name(void)
{
    int line = now.line;
    char *name = expect_name("a name");
    if (find_routine(name) || find_record(name) || is_builtin(name))
        reject(line, "%s is already defined", name);
    return name;
}

/* NAME : kind, added to a growing pair of lists. */
static void parse_named_kind(char ***name, Written **of, int *n)
{
    *name = realloc(*name, (*n + 1) * sizeof **name);
    *of = realloc(*of, (*n + 1) * sizeof **of);
    if (!*name || !*of)
        trouble("out of memory");
    int line = now.line;
    char *s = expect_name("a name");
    for (int i = 0; i < *n; i++)
        if (!strcmp((*name)[i], s))
            reject(line, "%s is already defined", s);
    (*name)[*n] = s;
    expect_sign(":");
    (*of)[(*n)++] = parse_kind();
}

static void parse_record(void)
{
    Record *r = need(sizeof *r);
    r->src = src;
    r->line = src->tok[at++].line;
    r->name = define_name();
    expect_sign(";");
    while (!take_key("END")) {
        if (now.kind == T_END)
            reject(r->line, "This 'RECORD' has no 'END'");
        parse_named_kind(&r->field, &r->field_of, &r->nfields);
        expect_sign(";");
    }
    if (!r->nfields)
        reject(r->line, "A record needs at least one field");
    take_sign(";");
    record = realloc(record, (nrecord + 1) * sizeof *record);
    if (!record)
        trouble("out of memory");
    record[nrecord++] = r;
}

static char *join(const char *a, const char *b)
{
    char *p = need(strlen(a) + strlen(b) + 1);
    return strcat(strcpy(p, a), b);
}

/* The folder this compiler is in, with a / at the end. Its modules are there. */
static char *own_folder(void)
{
    static char name[4096];
    ssize_t n = readlink("/proc/self/exe", name, sizeof name - 1);
    if (n <= 0)
        trouble("can't tell where l66 is: %s", strerror(errno));
    name[n] = 0;
    strrchr(name, '/')[1] = 0;
    return name;
}

/* 'USE' "file.l66"; the name is taken from where this file is. */
static void ask_for(char *path)
{
    used = realloc(used, (nused + 1) * sizeof *used);
    if (!used)
        trouble("out of memory");
    used[nused++] = (Use){path, src};
    expect_sign(";");
}

static void parse_use(void)
{
    int line = src->tok[at++].line;
    char *slash = strrchr(src->name, '/');
    Token *t = &now;

    if (t->kind != T_TEXT)
        reject(blame(), "Expected the name of a file but found %s", say(t));
    at++;
    if (t->len < 5 || strcmp(t->s + t->len - 4, ".l66"))
        reject(line, "LOGIC 66 files end in .l66");
    if (!strncmp(t->s, "mondas/", 7)) {         /* one that comes with LOGIC 66 */
        char *path = join(join(own_folder(), "modules/"), t->s + 7);
        if (access(path, R_OK))
            reject(line, "%s: %s", path, strerror(errno));
        ask_for(path);
        return;
    }
    size_t folder = slash && *t->s != '/' ? (size_t)(slash + 1 - src->name) : 0;
    char *path = need(folder + t->len + 1);
    memcpy(path, src->name, folder);
    strcpy(path + folder, t->s);
    if (access(path, R_OK))
        reject(line, "%s: %s", path, strerror(errno));
    ask_for(path);
}

/* 'LET' NAME := value; outside everything else. The whole program can use the
   name, and nothing can change it. */
static void parse_shared(void)
{
    Shared x = {0};
    x.src = src;
    x.line = src->tok[at++].line;
    x.name = expect_name("a name");
    if (find_shared(x.name))
        reject(x.line, "%s is already defined", x.name);
    expect_sign(":=");
    x.value = parse_value();
    expect_sign(";");
    shared = realloc(shared, (nshared + 1) * sizeof *shared);
    if (!shared)
        trouble("out of memory");
    shared[nshared++] = x;
}

static Fact *find_fact(const char *name)
{
    for (int i = 0; i < nfact; i++)
        if (!strcmp(fact[i].name, name))
            return &fact[i];
    return NULL;
}

static void add_fact(Fact f)
{
    if (find_fact(f.name))
        reject(f.line, "%s is already defined", f.name);
    fact = realloc(fact, (nfact + 1) * sizeof *fact);
    if (!fact)
        trouble("out of memory");
    fact[nfact++] = f;
}

/* 'FACT' NAME, NAME : kind;   or   'RULE' NAME := value; */
static void parse_facts(void)
{
    Fact f = {.src = src, .line = now.line};
    int first = nfact;

    if (take_key("RULE")) {
        f.name = expect_name("a name");
        expect_sign(":=");
        f.value = parse_value();
        add_fact(f);
    } else {
        at++;
        do {
            f.name = expect_name("a name");
            add_fact(f);
        } while (take_sign(","));
        expect_sign(":");
        f.of = parse_kind();
        for (int i = first; i < nfact; i++)
            fact[i].of = f.of;
    }
    expect_sign(";");
}

/* 'OPTION' NAME := usual value;   or, if it has to be given,
   'OPTION' NAME : kind; */
static void parse_option(char *module)
{
    Option o = {0};
    o.src = src;
    o.module = module;
    o.line = src->tok[at++].line;
    o.name = expect_name("a name");
    if (find_option(module, o.name))
        reject(o.line, "%s is already defined", o.name);
    o.full = need(strlen(module) + strlen(o.name) + 2);
    sprintf(o.full, "%s.%s", module, o.name);
    if (take_sign(":")) {
        o.of = parse_kind();
    } else {
        if (!is_sign(":="))
            reject(blame(), "An option needs its usual value, after :=, or its kind, after :");
        at++;
        o.from = now.from;
        o.usual = parse_value();
        o.to = src->tok[at - 1].to;
    }
    expect_sign(";");
    option = realloc(option, (noption + 1) * sizeof *option);
    if (!option)
        trouble("out of memory");
    option[noption++] = o;
}

/* One file: records, programs, procedures and functions, in any order. */
static void parse_file(void)
{
    at = 0;
    while (now.kind != T_END) {
        Routine r = {0};
        r.src = src;
        r.line = now.line;
        check_built();
        if (is_key("USE")) { parse_use(); continue; }
        if (is_key("RECORD")) { parse_record(); continue; }
        if (is_key("LET")) { parse_shared(); continue; }
        if (is_key("FACT") || is_key("RULE")) { parse_facts(); continue; }
        r.is_function = is_key("FUNCTION");
        r.is_system = is_key("SYSTEM");
        r.is_program = is_key("PROGRAM") || r.is_system;
        r.is_module = is_key("MODULE");
        if (!r.is_function && !r.is_program && !r.is_module && !is_key("PROCEDURE"))
            reject(now.line, "Expected 'PROGRAM', 'SYSTEM', 'MODULE', 'FACT', 'RULE', 'PROCEDURE', 'FUNCTION', 'RECORD', 'LET' or 'USE' "
                   "but found %s", say(&now));
        at++;
        r.name = define_name();
        if (r.is_program && src->number)
            reject(r.line, "A file brought in by 'USE' can't hold a 'PROGRAM' or a 'SYSTEM'");
        for (int i = 0; r.is_program && i < nroutine; i++)
            if (routine[i].is_program)
                reject(r.line, "A file can hold only one 'PROGRAM' or 'SYSTEM'");

        if (!r.is_program && !r.is_module && take_sign("(")) {
            do
                parse_named_kind(&r.arg, &r.arg_of, &r.nargs);
            while (take_sign(","));
            expect_sign(")");
        }
        if (r.is_function) {
            expect_sign(":");
            r.answer_of = parse_kind();
        }
        expect_sign(";");
        while (r.is_module && is_key("OPTION"))
            parse_option(r.name);
        r.body = r.is_system ? parse_body(r.line, "SYSTEM")
               : r.is_module ? parse_body(r.line, "MODULE") : parse_block();
        take_sign(";");

        routine = realloc(routine, (nroutine + 1) * sizeof *routine);
        if (!routine)
            trouble("out of memory");
        routine[nroutine++] = r;
    }
}

/* The file asked for, then every file it uses, and every file those use. */
static void parse_everything(char *path)
{
    read_source(path);
    lex();
    parse_file();
    for (int i = 0; i < nused; i++) {
        Source *by = used[i].by;
        int fresh = read_source(used[i].path);
        by->uses = realloc(by->uses, (by->nuses + 1) * sizeof *by->uses);
        if (!by->uses)
            trouble("out of memory");
        by->uses[by->nuses++] = src;
        if (fresh) {
            lex();
            parse_file();
        }
    }
}

/* ------------------------------------------------------------------------ */
/* Kinds of value                                                           */
/*                                                                          */
/* Every kind has a number: the plain ones first, then each record and each */
/* sort of list as it turns up. The same kind always has the same number.   */
/* ------------------------------------------------------------------------ */

typedef struct {
    int list_of;                /* what a list holds, or K_NONE              */
    Record *record;
    char *say;                  /* how it is named in a report               */
} Kind;

static Kind *kind;
static int nkind;

static int add_kind(int list_of, Record *r, char *say_it)
{
    kind = realloc(kind, (nkind + 1) * sizeof *kind);
    if (!kind)
        trouble("out of memory");
    kind[nkind] = (Kind){list_of, r, say_it};
    return nkind++;
}

/* Text, bytes, lists and records are held: see runtime.s. */
static int is_held(int k) { return k >= K_TEXT; }

static int list_of(int k)
{
    static const char *many[] = {"nothing", "truths", "numbers", "text", "bytes"};
    for (int i = 0; i < nkind; i++)
        if (kind[i].list_of == k)
            return i;
    const char *what = k <= K_BYTES ? many[k] : kind[k].say;
    char *s = need(strlen(what) + 16);
    sprintf(s, "a list of %s", what);
    return add_kind(k, NULL, s);
}

/* Look up a kind as it was written. */
static int find_kind(const Written *w)
{
    int k = w->plain;
    if (w->name) {
        Record *r = find_record(w->name);
        if (!r)
            reject(w->line, find_routine(w->name) || is_builtin(w->name)
                   ? "%s is not a kind of value" : "Nothing is called %s", w->name);
        k = r->kind;
    }
    for (int i = 0; i < w->lists; i++)
        k = list_of(k);
    return k;
}

/* A record can't hold itself, since it would never end. Holding a list of
   itself is fine: the list can be empty. */
static void check_endless(Record *r, Record *first)
{
    if (r->looking)
        return;
    r->looking = 1;
    for (int i = 0; i < r->nfields; i++) {
        Record *inner = kind[r->field_kind[i]].record;
        if (inner == first) {
            src = first->src;
            reject(first->line, "%s would hold itself without end; use a 'LIST' of it", first->name);
        }
        if (inner)
            check_endless(inner, first);
    }
}

/* Work out every kind used in a definition. */
static void find_kinds(void)
{
    static char *plain[] = {"nothing", "a truth", "a number", "text", "bytes"};
    for (int i = 0; i <= K_BYTES; i++)
        add_kind(K_NONE, NULL, plain[i]);
    for (int i = 0; i < nrecord; i++) {
        char *s = need(strlen(record[i]->name) + 10);
        sprintf(s, "a record %s", record[i]->name);
        record[i]->kind = add_kind(K_NONE, record[i], s);
    }
    for (int i = 0; i < nrecord; i++) {
        Record *r = record[i];
        src = r->src;
        r->field_kind = need(r->nfields * sizeof(int));
        for (int f = 0; f < r->nfields; f++)
            r->field_kind[f] = find_kind(&r->field_of[f]);
    }
    for (int i = 0; i < nrecord; i++) {
        for (int j = 0; j < nrecord; j++)
            record[j]->looking = 0;
        check_endless(record[i], record[i]);
    }
    for (int i = 0; i < nroutine; i++) {
        Routine *r = &routine[i];
        src = r->src;
        r->arg_kind = need(r->nargs * sizeof(int));
        for (int a = 0; a < r->nargs; a++)
            r->arg_kind[a] = find_kind(&r->arg_of[a]);
        if (r->is_function)
            r->answers = find_kind(&r->answer_of);
    }
}

/* ------------------------------------------------------------------------ */
/* Checking and code                                                        */
/*                                                                          */
/* gen_value leaves a value in %rax. If it is held, it belongs to whoever   */
/* asked for it, who must put it somewhere or release it.                   */
/*                                                                          */
/* Names, and values in the middle of being worked out, live in 8-byte      */
/* places below %rbp. A place for a held value is 0 when it is empty. Each  */
/* routine carries a list of such places, so that if something refuses, the */
/* runtime can empty them all and nothing is lost.                          */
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

typedef struct { char *name; int kind, place, fixed; } Local;
static Local *local;            /* the names that can be seen right now      */
static int nlocal, caplocal;
static Routine *here;           /* the routine being written                 */
static int nlabel;

static int guard[512], nguard;  /* open 'ATTEMPT's: where each record sits   */

/* The places of this routine: which are for held values, and which of the
   ones for passing values are free to be used again. */
static char *place_held;
static int nplace, capplace;
static int *spare, nspare, capspare;

/* A place's offset from %rbp. The first 8 bytes are the list of places. */
static int offset(int place) { return -8 * (place + 2); }

static int new_place(int held)
{
    if (nplace == capplace) {
        capplace = capplace ? capplace * 2 : 64;
        place_held = realloc(place_held, capplace);
        if (!place_held)
            trouble("out of memory");
    }
    if (nplace > 1000000)
        reject(here->line, "%s is too large", here->name);
    place_held[nplace] = held;
    return nplace++;
}

/* Keep the value in %rax for a moment. let_go gives the place back, and
   empties it if it is for a held value; %rax is left alone. */
static int keep(int k)
{
    int p = -1;
    for (int i = nspare - 1; i >= 0; i--)
        if (place_held[spare[i]] == is_held(k)) {
            p = spare[i];
            spare[i] = spare[--nspare];
            break;
        }
    if (p < 0)
        p = new_place(is_held(k));
    emit("\tmovq %%rax, %d(%%rbp)\n", offset(p));
    return p;
}

static void give_up(int p)              /* the place only, not what is in it */
{
    if (nspare == capspare) {
        capspare = capspare ? capspare * 2 : 64;
        spare = realloc(spare, capspare * sizeof *spare);
        if (!spare)
            trouble("out of memory");
    }
    spare[nspare++] = p;
}

static void empty(int p)
{
    emit("\tleaq %d(%%rbp), %%rcx\n\tcall rt_drop\n", offset(p));
}

static void let_go(int p)
{
    if (place_held[p])
        empty(p);
    give_up(p);
}

/* Take the value back out of a place, leaving the place empty. */
static void take_back(int p, const char *reg)
{
    emit("\tmovq %d(%%rbp), %s\n", offset(p), reg);
    if (place_held[p])
        emit("\tmovq $0, %d(%%rbp)\n", offset(p));
    give_up(p);
}

static Local *find_local(const char *name)
{
    for (int i = nlocal - 1; i >= 0; i--)
        if (!strcmp(local[i].name, name))
            return &local[i];
    return NULL;
}

/* Bring in a new name. Hiding another value's name is not allowed. Sharing one
   with a procedure or record is fine: only those are followed by brackets, and
   otherwise a new procedure could break a library that never mentions it. For
   the same reason, a shared name from another file gives way. */
static int new_local(char *name, int k, int fixed, int line)
{
    Shared *x = find_shared(name);
    if (find_local(name) || (x && x->src == src)
        || (here->is_module && find_option(here->name, name)))
        reject(line, "%s is already defined", name);
    if (nlocal == caplocal) {
        caplocal = caplocal ? caplocal * 2 : 32;
        local = realloc(local, caplocal * sizeof *local);
        if (!local)
            trouble("out of memory");
    }
    int p = new_place(is_held(k));
    local[nlocal++] = (Local){name, k, p, fixed};
    return p;
}

/* Put the value in %rax into a name's place. */
static void set_place(int p)
{
    if (place_held[p])
        emit("\tleaq %d(%%rbp), %%rcx\n\tcall rt_put\n", offset(p));
    else
        emit("\tmovq %%rax, %d(%%rbp)\n", offset(p));
}

/* Names after the first `seen` are finished with. */
static void forget(int seen)
{
    while (nlocal > seen)
        if (is_held(local[--nlocal].kind))
            empty(local[nlocal].place);
}

/* Put some text in the read-only part of the program; gives its label. It
   has the header of a held value, marked as never to be handed back. */
static int text_literal(const char *s, size_t len)
{
    int l = nlabel++;
    emit("\t.section .rodata\n\t.balign 8\n\t.quad 0, 0, -1\nT%d:\t.quad %zu\n", l, len);
    for (size_t i = 0; i <= len; i++)
        emit("%s%u%s", i % 16 ? "," : "\t.byte ", i < len ? (unsigned char)s[i] : 0,
             i % 16 == 15 || i == len ? "\n" : "");
    emit("\t.text\n");
    return l;
}

static void want(int line, int got, int wanted, const char *where)
{
    if (got != wanted)
        reject(line, "%s must be %s, but this is %s", where, kind[wanted].say, kind[got].say);
}

/* Before anything that may refuse: note where it is, for the report. */
static void note(int line)
{
    emit("\tmovq $%d, rt_where(%%rip)\n", src->number << 20 | line);
}

/* Refuse with one of the runtime's own reasons unless the jump is taken. */
static void refuse_unless(const char *jump, const char *reason, int line)
{
    emit("\t%s 1f\n", jump);
    note(line);
    emit("\tleaq %s(%%rip), %%rax\n\tjmp rt_refuse\n1:\n", reason);
}

static int gen_value(Node *n);

/* The shape of a value, for the runtime. Lists: 1 for held items, 2 if not. */
static void shape_of(int k, const char *reg)
{
    if (kind[k].record)
        emit("\tleaq R_%s(%%rip), %s\n", kind[k].record->name, reg);
    else
        emit("\tmovq $%d, %s\n", is_held(kind[k].list_of) ? 1 : 2, reg);
}

/* UNIT(NAME := "foot", ...): every field, once, in any order. */
static int gen_make(Node *n)
{
    Record *r = find_record(n->s);
    if (!r)
        reject(n->line, "There is no record called %s", n->s);

    int *from = need(r->nfields * sizeof(int));         /* field -> place + 1 */
    for (int i = 0; i < n->n; i++) {
        int f = 0;
        while (f < r->nfields && strcmp(r->field[f], n->names[i]))
            f++;
        if (f == r->nfields)
            reject(n->list[i]->line, "%s has no field called %s", r->name, n->names[i]);
        if (from[f])
            reject(n->list[i]->line, "%s is given twice", n->names[i]);
        want(n->list[i]->line, gen_value(n->list[i]), r->field_kind[f], n->names[i]);
        from[f] = keep(r->field_kind[f]) + 1;
    }
    for (int f = 0; f < r->nfields; f++)
        if (!from[f])
            reject(n->line, "%s needs a value for %s", r->name, r->field[f]);
    note(n->line);
    shape_of(r->kind, "%rcx");
    emit("\tmovq $%d, %%rax\n\tcall rt_alloc\n", 8 * r->nfields);
    for (int f = 0; f < r->nfields; f++) {
        take_back(from[f] - 1, "%rdx");
        emit("\tmovq %%rdx, %d(%%rax)\n", 8 * f);
    }
    return r->kind;
}

/* [value, value, ...] */
static int gen_list(Node *n)
{
    int k = K_NONE, *p = need(n->n * sizeof(int));
    for (int i = 0; i < n->n; i++) {
        int got = gen_value(n->list[i]);
        if (i && got != k)
            reject(n->list[i]->line, "Everything in a list must be the same kind; this is %s, "
                   "but the first is %s", kind[got].say, kind[k].say);
        k = got;
        p[i] = keep(k);
    }
    k = list_of(k);
    note(n->line);
    shape_of(k, "%rcx");
    emit("\tmovq $%d, %%rax\n\tcall rt_new_list\n\tmovq $%d, (%%rax)\n", n->n, n->n);
    for (int i = 0; i < n->n; i++) {
        take_back(p[i], "%rdx");
        emit("\tmovq %%rdx, %d(%%rax)\n", 16 + 8 * i);
    }
    return k;
}

/* The option that N names, as in DESK.COLUMNS, or NULL if N is anything else. */
static Option *named_option(Node *n)
{
    if (n->what != N_FIELD || n->a->what != N_NAME || find_local(n->a->s)
        || find_shared(n->a->s) || !is_module(n->a->s))
        return NULL;
    Option *o = find_option(n->a->s, n->s);
    if (o)
        return o;
    char list[400] = "";                /* say what there is instead */
    for (int i = 0; i < noption; i++)
        if (!strcmp(option[i].module, n->a->s) && strlen(list) + strlen(option[i].name) < 390)
            sprintf(list + strlen(list), "%s%s", *list ? ", " : "", option[i].name);
    reject(n->line, "%s has no option called %s. It has %s", n->a->s, n->s, *list ? list : "none");
    return NULL;
}

/* How the runtime can tell whether two values of kind K are the same: 0 for
   comparing them as numbers, 1 as text, and 2 if it can't. */
static int how_compared(int k)
{
    return k == K_TRUTH || k == K_NUMBER ? 0 : k == K_TEXT || k == K_BYTES ? 1 : 2;
}

/*
 * Places inside values: NAME, NAME.FIELD, NAME[3].FIELD and so on.
 *
 * This happens in two halves, because the value being put there is worked out
 * in between. start_path works out every [number] and keeps them; finish_path
 * then walks to the place and leaves its address in %rax. When something is
 * to be changed, each value on the way is first made this path's own, so that
 * no copy of it changes too.
 */
typedef struct {
    Node *step[512];            /* the fields and places, first to last      */
    int number[512];            /* where each [number] is kept               */
    int n, root, kind;          /* the first value's place and kind          */
    Option *option;             /* or one of these, used at this line        */
    int line;
    int root_kept;              /* it was an answer, kept only for this      */
    Shared *shared;             /* or the root is one of these               */
} Path;

static Path *start_path(Node *n, int change)
{
    Path *p = need(sizeof *p);
    for (Node *m = n; m->what == N_FIELD || m->what == N_PLACE; m = m->a)
        if (++p->n > 512)
            reject(n->line, "This is nested too deeply");
    for (int i = p->n; i > 0; n = n->a)
        p->step[--i] = n;

    if (n->what == N_NAME) {
        Local *v = find_local(n->s);
        Option *o = v || !here->is_module ? NULL : find_option(here->name, n->s);
        int own = o != NULL;
        if (!o && p->n)
            o = named_option(p->step[0]);
        if (o) {
            if (change)
                reject(n->line, own ? "%s is this module's own option, which is for others to set"
                                    : "Set the whole of %s, not a part of it", own ? o->name : o->full);
            if (!o->kind)
                reject(n->line, "%s is used before it is made", o->full);
            p->option = o;
            p->kind = o->kind;
            p->line = n->line;
            if (!own)                   /* its name was the first step */
                memmove(p->step, p->step + 1, --p->n * sizeof *p->step);
            goto steps;
        }
        Shared *x = v ? NULL : find_shared(n->s);
        if (x) {
            if (change)
                reject(n->line, "%s can't be changed here", n->s);
            if (!x->kind)
                reject(n->line, "%s is used before it is made", n->s);
            p->shared = x;
            p->kind = x->kind;
            goto steps;
        }
        if (!v && is_module(n->s))
            reject(n->line, "%s is a module. Name one of its options, as in %s.NAME", n->s, n->s);
        if (!v && find_fact(n->s))
            reject(n->line, "%s is only known while the machine runs. It can be used in a 'RULE', "
                            "or in the 'WHILE' of a service", n->s);
        if (!v)
            reject(n->line, find_routine(n->s) || is_builtin(n->s) || find_record(n->s)
                   ? "%s needs brackets after it to be used"
                   : change ? "Nothing is called %s; use 'LET' to make it"
                            : "Nothing is called %s", n->s);
        if (change && v->fixed)
            reject(n->line, "%s can't be changed here", n->s);
        p->root = v->place;
        p->kind = v->kind;
    } else {
        p->kind = gen_value(n);
        p->root = keep(p->kind);
        p->root_kept = 1;
    }

steps:
    /* Check each step, working out the numbers on the way. */
    for (int i = 0; i < p->n; i++) {
        Node *s = p->step[i];
        Record *r = kind[p->kind].record;
        if (s->what == N_FIELD) {
            int f = 0;
            if (!r)
                reject(s->line, "Only a record has fields, but this is %s", kind[p->kind].say);
            while (f < r->nfields && strcmp(r->field[f], s->s))
                f++;
            if (f == r->nfields)
                reject(s->line, "%s has no field called %s", r->name, s->s);
            p->number[i] = f;
            p->kind = r->field_kind[f];
        } else {
            if (!kind[p->kind].list_of)
                reject(s->line, "Only a list has places, but this is %s", kind[p->kind].say);
            want(s->line, gen_value(s->b), K_NUMBER, "A place in a list");
            p->number[i] = keep(K_NUMBER);
            p->kind = kind[p->kind].list_of;
        }
    }
    return p;
}

static void finish_path(Path *p, int change)
{
    if (p->option) {
        note(p->line);
        emit("\tleaq O_%s(%%rip), %%rax\n\tcall rt_option_read\n", p->option->full);
    } else if (p->shared) {
        /* A function may run, while the shared values are being made, before
           the one it wants is ready. */
        emit("\tcmpq $0, S_%s+8(%%rip)\n\tjne 1f\n", p->shared->name);
        note(p->shared->line);
        emit("\tleaq rt_early(%%rip), %%rax\n\tjmp rt_refuse\n1:\tleaq S_%s(%%rip), %%rax\n",
             p->shared->name);
    } else {
        emit("\tleaq %d(%%rbp), %%rax\n", offset(p->root));
    }
    for (int i = 0; i < p->n; i++) {
        Node *s = p->step[i];
        if (change || s->what == N_PLACE)
            note(s->line);
        emit(change ? "\tcall rt_own\n" : "\tmovq (%%rax), %%rax\n");
        if (s->what == N_FIELD) {
            if (p->number[i])
                emit("\taddq $%d, %%rax\n", 8 * p->number[i]);
        } else {
            take_back(p->number[i], "%rcx");
            emit("\tcall rt_item\n");
        }
    }
}

static void needs_system(Node *n, const char *word);

/* A call to something that is part of the language. */
static int gen_builtin(Node *n, int b)
{
    static const char *reg[] = {"%rax", "%rcx", "%rdx", "%rsi"};
    const char *name = n->s;
    int p[4], k = K_NONE, nargs, answers;
    const char *helper;
    int arg[4] = {0};

    if (!strcmp(name, "PLACE_OF"))
        needs_system(n, "PLACE_OF");
    nargs = builtin[b].nargs;
    answers = builtin[b].answers;
    helper = builtin[b].helper;
    memcpy(arg, builtin[b].arg, sizeof arg);
    if (answers == K_WORDS || answers == K_LUMPS || answers == K_COUNTS)
        answers = list_of(answers == K_WORDS ? K_TEXT : answers == K_LUMPS ? K_BYTES : K_NUMBER);
    if (n->n != nargs)
        reject(n->line, "%s takes %d value%s, but %d %s given", name, nargs,
               nargs == 1 ? "" : "s", n->n, n->n == 1 ? "was" : "were");

    for (int i = 0; i < nargs; i++) {
        k = gen_value(n->list[i]);
        if ((!strcmp(name, "PRINT") || !strcmp(name, "SAY")) && (k == K_NUMBER || k == K_TRUTH))
            reject(n->line, "%s needs text; use TEXT_OF to turn %s into text", name, kind[k].say);
        if (!strcmp(name, "TEXT_OF") && k != K_NUMBER && k != K_TRUTH && k != K_BYTES)
            reject(n->line, "TEXT_OF takes a number, a truth or bytes, but this is %s", kind[k].say);
        if (!strcmp(name, "COUNT") && !kind[k].list_of)
            reject(n->line, "COUNT takes a list, but this is %s", kind[k].say);
        if (arg[i] == K_EITHER) {
            if (k != K_TEXT && k != K_BYTES)
                reject(n->list[i]->line, "%s must be text or bytes, but this is %s", name, kind[k].say);
            if (answers == K_EITHER) {          /* SLICE gives what it is given */
                answers = k;
                if (k == K_BYTES)
                    helper = "rt_slice_bytes";
            }
        } else if (arg[i]) {
            want(n->list[i]->line, k, arg[i] == K_WORDS ? list_of(K_TEXT) : arg[i], name);
        }
        p[i] = keep(k);
    }
    for (int i = 0; i < nargs; i++)
        emit("\tmovq %d(%%rbp), %s\n", offset(p[i]), reg[i]);

    if (helper) {
        note(n->line);
        emit("\tcall %s\n", helper);
    } else if (strcmp(name, "TEXT_OF")) {       /* COUNT and LENGTH */
        emit("\tmovq (%%rax), %%rax\n");
    } else if (k == K_NUMBER || k == K_BYTES) {
        note(n->line);
        emit("\tcall %s\n", k == K_NUMBER ? "rt_number_text" : "rt_bytes_text");
    } else {
        emit("\ttestq %%rax, %%rax\n\tleaq rt_false(%%rip), %%rax\n"
             "\tleaq rt_true(%%rip), %%rcx\n\tcmovneq %%rcx, %%rax\n");
    }
    for (int i = 0; i < nargs; i++)
        let_go(p[i]);
    return answers;
}

/* A call. Gives the kind answered, K_NONE for a procedure. */
static int gen_call(Node *n)
{
    for (int i = 0; i < NBUILTIN; i++)
        if (!strcmp(builtin[i].name, n->s))
            return gen_builtin(n, i);

    Routine *r = find_routine(n->s);
    if (!r && find_record(n->s))
        reject(n->line, "To make a record, name each field: %s(%s := ...)", n->s,
               find_record(n->s)->field[0]);
    if (!r)
        reject(n->line, find_local(n->s) ? "%s is not a procedure or function"
                                         : "Nothing is called %s", n->s);
    if (r->is_module)
        reject(n->line, "%s is a module. It is used by setting its options", n->s);
    if (r->is_program)
        reject(n->line, "%s is the program itself, so it can't be called", n->s);
    if (n->n != r->nargs)
        reject(n->line, "%s takes %d value%s, but %d %s given", n->s, r->nargs,
               r->nargs == 1 ? "" : "s", n->n, n->n == 1 ? "was" : "were");

    /* Work them all out first, then hand them over together: from then on
       held values belong to the routine being called. */
    int *p = need(n->n * sizeof(int));
    for (int i = 0; i < n->n; i++) {
        want(n->list[i]->line, gen_value(n->list[i]), r->arg_kind[i], r->arg[i]);
        p[i] = keep(r->arg_kind[i]);
    }
    for (int i = 0; i < n->n; i++) {
        take_back(p[i], "%rax");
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
    int ka = gen_value(n->a), a = keep(ka);
    int kb = gen_value(n->b);

    if (ka != kb)
        reject(n->line, "%s can't join %s and %s", s, kind[ka].say, kind[kb].say);

    if ((ka == K_TEXT || ka == K_BYTES) && (!strcmp(s, "+") || !strcmp(s, "=") || !strcmp(s, "<>"))) {
        int b = keep(kb);
        emit("\tmovq %%rax, %%rcx\n\tmovq %d(%%rbp), %%rax\n", offset(a));
        if (*s == '+') {
            note(n->line);
            emit("\tcall rt_join\n");
        } else {
            emit("\tcall rt_same\n%s", *s == '=' ? "" : "\txorq $1, %rax\n");
        }
        let_go(b);
        let_go(a);
        return *s == '+' ? ka : K_TRUTH;
    }
    if (is_held(ka))
        reject(n->line, ka <= K_BYTES ? "%s works on numbers, but this is %s"
                                     : "%s can't be used on %s yet", s, kind[ka].say);

    emit("\tmovq %%rax, %%rcx\n");
    take_back(a, "%rax");                       /* a in %rax, b in %rcx */
    if (!strcmp(s, "=") || !strcmp(s, "<>")) {
        emit("\tcmpq %%rcx, %%rax\n\t%s %%al\n\tmovzbl %%al, %%eax\n",
             *s == '=' ? "sete" : "setne");
        return K_TRUTH;
    }
    if (ka != K_NUMBER)
        reject(n->line, "%s works on numbers, but this is %s", s, kind[ka].say);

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
    Path *p;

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
    case N_FIELD:
    case N_PLACE:
        p = start_path(n, 0);
        finish_path(p, 0);
        emit("\tmovq (%%rax), %%rax\n");
        if (is_held(p->kind))
            emit("\tcall rt_retain\n");
        if (p->root_kept)
            let_go(p->root);
        return p->kind;
    case N_CALL:
        if (!(k = gen_call(n)))
            reject(n->line, "%s is a procedure, so it gives no answer", n->s);
        return k;
    case N_MAKE:
        return gen_make(n);
    case N_LIST:
        return gen_list(n);
    case N_EMPTY:
        k = find_kind(&n->of);
        note(n->line);
        shape_of(k, "%rcx");
        emit("\txorl %%eax, %%eax\n\tcall rt_new_list\n");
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

/* The first 'CONTAINS' or 'FILE', to be blamed if this isn't a system. */
static Source *contains_src;
static int contains_line;
static const char *contains_word;

static void needs_system(Node *n, const char *word)
{
    if (contains_src)
        return;
    contains_src = src;
    contains_line = n->line;
    contains_word = word;
}

/* 'FILE' name := text, for the program in n->s. */
static void gen_file_given(Node *n)
{
    needs_system(n, "FILE");
    want(n->a->line, gen_value(n->a), K_TEXT, "A file's name");
    int name = keep(K_TEXT);
    want(n->b->line, gen_value(n->b), K_TEXT, "What a file holds");
    int whole = keep(K_TEXT);
    note(n->line);
    emit("\tleaq T%d(%%rip), %%rax\n\tmovq %d(%%rbp), %%rcx\n\tmovq %d(%%rbp), %%rdx\n\tcall rt_file_given\n",
         text_literal(n->s, n->len), offset(name), offset(whole));
    let_go(whole);
    let_go(name);
}

/* A bare name where a unit is wanted is that unit, unless a value has it. */
static void settle_unit(Node *u)
{
    if (u->what != N_UNIT)
        return;
    u->what = find_local(u->s) || find_shared(u->s)
              || (here->is_module && find_option(here->name, u->s)) ? N_NAME : N_TEXT;
    if (u->what == N_TEXT) {
        u->s = unit_name(u->s);
        u->len = strlen(u->s);
    }
}

/* ---- What is worked out while the machine runs ----

   A rule, or the 'WHILE' of a service, can't be worked out here, because the
   facts in it aren't known yet. So it goes into the description, for init to
   work out: every value first and then what is done to them, as in
   "ON_BATTERY NOT BATTERY_LEVEL 30 > AND". The parts that depend on no fact
   are worked out now, and go in as plain values. */

typedef struct {
    const char *text;           /* a part that is known now                  */
    int place, kind;            /* or where its value is kept                */
} Piece;

static Piece *piece;
static int npiece;

static void add_piece(const char *text, int place, int k)
{
    piece = realloc(piece, (npiece + 1) * sizeof *piece);
    if (!piece)
        trouble("out of memory");
    piece[npiece++] = (Piece){text, place, k};
}

/* The fact or rule that N names, unless a value has that name. */
static Fact *named_fact(Node *n)
{
    if (n->what != N_NAME || find_local(n->s) || find_shared(n->s)
        || (here->is_module && find_option(here->name, n->s)))
        return NULL;
    return find_fact(n->s);
}

static int has_fact(Node *n)
{
    if (!n)
        return 0;
    if (named_fact(n) || has_fact(n->a) || has_fact(n->b) || has_fact(n->c))
        return 1;
    for (int i = 0; i < n->n; i++)
        if (has_fact(n->list[i]))
            return 1;
    return 0;
}

/* Take N apart into pieces. Gives its kind. */
static int watch_value(Node *n)
{
    Fact *f = named_fact(n);
    int k, l;

    if (f) {
        add_piece(f->name, -1, 0);
        return f->kind;
    }
    if (!has_fact(n)) {
        k = gen_value(n);
        if (k != K_TRUTH && k != K_NUMBER)
            reject(n->line, "A rule works with truths and numbers, but this is %s", kind[k].say);
        add_piece(NULL, keep(k), k);
        return k;
    }
    switch (n->what) {
    case N_NOT:
        want(n->line, watch_value(n->a), K_TRUTH, "What follows 'NOT'");
        add_piece("NOT", -1, 0);
        return K_TRUTH;
    case N_NEGATE:
        want(n->line, watch_value(n->a), K_NUMBER, "What follows -");
        add_piece("NEGATE", -1, 0);
        return K_NUMBER;
    case N_AND:
    case N_OR:
        want(n->line, watch_value(n->a), K_TRUTH, "What is joined by 'AND' or 'OR'");
        want(n->line, watch_value(n->b), K_TRUTH, "What is joined by 'AND' or 'OR'");
        add_piece(n->what == N_AND ? "AND" : "OR", -1, 0);
        return K_TRUTH;
    case N_BINARY:
        k = watch_value(n->a);
        l = watch_value(n->b);
        if (k != l)
            reject(n->line, "%s can't join %s and %s", n->s, kind[k].say, kind[l].say);
        add_piece(n->s, -1, 0);
        if (!strcmp(n->s, "=") || !strcmp(n->s, "<>"))
            return K_TRUTH;
        if (k != K_NUMBER)
            reject(n->line, "%s works on numbers, but this is %s", n->s, kind[k].say);
        return strchr("<>", *n->s) ? K_TRUTH : K_NUMBER;
    case N_CHOICE:
        want(n->line, watch_value(n->a), K_TRUTH, "What follows 'IF'");
        k = watch_value(n->b);
        if (watch_value(n->c) != k)
            reject(n->line, "Both sides of a choice must be the same kind");
        add_piece("IF", -1, 0);
        return k;
    default:
        reject(n->line, "A fact can be used with 'AND', 'OR', 'NOT', 'IF', = and sums, but not in this");
        return 0;
    }
}

/* Tell the pieces as one part of the line, and forget them. */
static void tell_pieces(void)
{
    emit("\tleaq rt_empty(%%rip), %%rax\n\tcall rt_tell_part\n");
    for (int i = 0; i < npiece; i++) {
        if (piece[i].text)
            emit("\tleaq T%d(%%rip), %%rax\n\tcall rt_tell\n",
                 text_literal(piece[i].text, strlen(piece[i].text)));
        else
            emit("\tmovq %d(%%rbp), %%rax\n\tcall %s\n", offset(piece[i].place),
                 piece[i].kind == K_TRUTH ? "rt_tell_truth" : "rt_tell_number");
        emit("\tleaq rt_space(%%rip), %%rax\n\tcall rt_tell\n");
    }
    emit("\tleaq rt_newline(%%rip), %%rax\n\tcall rt_tell\n");
    for (int i = npiece - 1; i >= 0; i--)
        if (!piece[i].text)
            let_go(piece[i].place);
    npiece = 0;
}

static Fact **fact_order;       /* with those a rule needs before it          */
static int nfact_order;

/* Follow what every name in N needs. */
static void order_fact(Fact *f);
static void order_facts_in(Node *n)
{
    if (!n)
        return;
    if (named_fact(n))
        order_fact(named_fact(n));
    order_facts_in(n->a);
    order_facts_in(n->b);
    order_facts_in(n->c);
    for (int i = 0; i < n->n; i++)
        order_facts_in(n->list[i]);
}

static Fact *following[1000];   /* the rules being followed, to show a circle */
static int nfollowing;

static void order_fact(Fact *f)
{
    if (f->visited == 2)
        return;
    if (f->visited == 1) {
        char list[400] = "";
        int i = nfollowing - 1;
        while (following[i] != f)
            i--;
        for (; i < nfollowing; i++)
            if (strlen(list) + strlen(following[i]->name) < 380)
                sprintf(list + strlen(list), "%s, ", following[i]->name);
        src = f->src;
        reject(f->line, "Rules can't depend on themselves, but these go in a circle: %s%s", list, f->name);
    }
    if (nfollowing == 1000)
        reject(f->line, "These rules depend on one another too deeply");
    f->visited = 1;
    following[nfollowing++] = f;
    order_facts_in(f->value);
    nfollowing--;
    f->visited = 2;
    fact_order[nfact_order++] = f;
}

static void open_frame(const char *name);
static void close_frame(const char *name);

/* Tell every fact and rule. This is made before the system itself, so that the
   kinds of the rules are known to it, but it runs last. */
static void gen_telling(void)
{
    static Routine telling = {.name = "telling"};

    here = &telling;
    nlocal = nplace = nspare = nguard = 0;
    open_frame("telling");
    fact_order = need((nfact + 1) * sizeof *fact_order);
    for (int i = 0; i < nfact; i++) {
        telling.src = src = fact[i].src;
        if (find_shared(fact[i].name))
            reject(fact[i].line, "%s is already defined", fact[i].name);
        order_fact(&fact[i]);
    }
    for (int i = 0; i < nfact_order; i++) {
        Fact *f = fact_order[i];
        Node n = {.line = f->line};
        telling.src = src = f->src;
        telling.line = f->line;
        needs_system(&n, f->value ? "RULE" : "FACT");
        f->kind = f->value ? watch_value(f->value) : find_kind(&f->of);
        if (f->kind != K_TRUTH && f->kind != K_NUMBER)
            reject(f->line, "A fact is a truth or a number, but %s is %s", f->name, kind[f->kind].say);
        note(f->line);
        emit("\tleaq %s(%%rip), %%rax\n\tcall rt_tell_where\n"
             "\tleaq T%d(%%rip), %%rax\n\tcall rt_tell\n"
             "\tleaq T%d(%%rip), %%rax\n\tcall rt_tell_part\n",
             f->value ? "rt_rule_is" : "rt_fact_is", text_literal(f->name, strlen(f->name)),
             f->kind == K_TRUTH ? text_literal("truth", 5) : text_literal("number", 6));
        tell_pieces();
    }
    emit("\tcall rt_leave\n\tleave\n\tret\n");
    close_frame("telling");
}

/* 'SERVICE': its name, the unit it is from, and the words that run it. All are
   worked out first, so that nothing can interrupt the line that tells them. */
static void gen_service(Node *n)
{
    int from = -1, *p = need(n->n * sizeof *p), *k = need(n->n * sizeof *k);

    needs_system(n, "SERVICE");
    if (n->a) {
        settle_unit(n->a);
        want(n->a->line, gen_value(n->a), K_TEXT, "The unit a service is from");
        from = keep(K_TEXT);
    }
    for (int i = 0; i < n->n; i++) {
        k[i] = gen_value(n->list[i]);
        if (k[i] != K_TEXT && kind[k[i]].list_of != K_TEXT)
            reject(n->list[i]->line, "'RUN' takes text or a list of text, but this is %s", kind[k[i]].say);
        p[i] = keep(k[i]);
    }
    note(n->line);
    emit("\tleaq rt_service_is(%%rip), %%rax\n\tcall rt_tell_where\n"
         "\tleaq T%d(%%rip), %%rax\n\tcall rt_tell_safely\n", text_literal(n->s, n->len));
    if (from >= 0)
        emit("\tmovq %d(%%rbp), %%rax\n\tcall rt_tell_part\n", offset(from));
    else
        emit("\tleaq rt_empty(%%rip), %%rax\n\tcall rt_tell_part\n");
    for (int i = 0; i < n->n; i++)
        emit("\tmovq %d(%%rbp), %%rax\n\tcall %s\n", offset(p[i]),
             k[i] == K_TEXT ? "rt_tell_part" : "rt_tell_parts");
    emit("\tleaq rt_newline(%%rip), %%rax\n\tcall rt_tell\n");

    /* When it runs has a line of its own, empty if that is always. */
    if (n->b)
        want(n->b->line, watch_value(n->b), K_TRUTH, "What follows 'WHILE'");
    note(n->line);
    emit("\tleaq rt_while_is(%%rip), %%rax\n\tcall rt_tell_where\n"
         "\tleaq T%d(%%rip), %%rax\n\tcall rt_tell_safely\n", text_literal(n->s, n->len));
    tell_pieces();
    for (int i = n->n - 1; i >= 0; i--)
        let_go(p[i]);
    if (from >= 0)
        let_go(from);
}

static void gen_contains(Node *n)
{
    needs_system(n, "CONTAINS");
    for (int i = 0; i < n->n; i++) {
        Node *u = n->list[i];
        settle_unit(u);
        int k = gen_value(u);
        if (k != K_TEXT && kind[k].list_of != K_TEXT)
            reject(u->line, "'CONTAINS' takes text or a list of text, but this is %s", kind[k].say);
        int p = keep(k);
        note(u->line);
        emit("\tcall %s\n", k == K_TEXT ? "rt_contains" : "rt_contains_list");
        let_go(p);
    }
}

/* Write a statement. Gives 1 if nothing after it can be reached. */
static int gen_statement(Node *n)
{
    Option *o;
    int l, k, p, q, a, b, seen = nlocal;
    Path *path;

    switch (n->what) {
    case N_BLOCK:
        for (int i = 0; i < n->n; i++)
            if (gen_statement(n->list[i])) {
                if (i + 1 < n->n)
                    reject(n->list[i + 1]->line, "This can never be reached");
                nlocal = seen;
                return 1;
            }
        forget(seen);                   /* the block's names end with it */
        return 0;

    case N_LET:
        k = gen_value(n->a);            /* first, so it can't mention itself */
        set_place(new_local(n->s, k, 0, n->line));
        return 0;

    case N_SET:
        if ((o = named_option(n->a))) {
            want(n->line, gen_value(n->b), o->kind, o->full);
            note(n->line);
            emit("\tleaq O_%s(%%rip), %%rcx\n\tmovl $%d, %%edx\n\tcall %s\n", o->full,
                 how_compared(o->kind), n->num ? "rt_option_override" : "rt_option_set");
            return 0;
        }
        if (n->num)
            reject(n->line, "'OVERRIDE' is only for the options of a module");
        path = start_path(n->a, 1);
        want(n->line, gen_value(n->b), path->kind, "What is put here");
        if (!path->n) {
            set_place(path->root);
            return 0;
        }
        p = keep(path->kind);
        finish_path(path, 1);
        emit("\tmovq %%rax, %%rcx\n");
        take_back(p, "%rax");
        emit(is_held(path->kind) ? "\tcall rt_put\n" : "\tmovq %%rax, (%%rcx)\n");
        return 0;

    case N_ADD:                         /* 'ADD' value 'TO' list */
        if ((o = named_option(n->a))) {
            if (!kind[o->kind].list_of)
                reject(n->line, "'ADD' puts something in a list, but %s is %s", o->full, kind[o->kind].say);
            k = kind[o->kind].list_of;
            want(n->line, gen_value(n->b), k, "What is added");
            p = keep(k);
            note(n->line);
            emit("\tleaq O_%s(%%rip), %%rax\n\tleaq %d(%%rbp), %%rcx\n\tmovl $%d, %%edx\n\tcall rt_option_add\n",
                 o->full, offset(p), is_held(k));
            take_back(p, "%rax");
            return 0;
        }
        path = start_path(n->a, 1);
        if (!kind[path->kind].list_of)
            reject(n->line, "'ADD' puts something in a list, but this is %s", kind[path->kind].say);
        k = kind[path->kind].list_of;
        want(n->line, gen_value(n->b), k, "What is added");
        p = keep(k);
        finish_path(path, 1);
        note(n->line);
        emit("\tleaq %d(%%rbp), %%rcx\n\tcall rt_add\n", offset(p));
        take_back(p, "%rax");           /* the list holds it now */
        return 0;

    case N_CONTAINS:
        gen_contains(n);
        return 0;

    case N_FILE:
        gen_file_given(n);
        return 0;

    case N_SERVICE:
        gen_service(n);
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
        if (!a) forget(seen);
        nlocal = seen;
        emit("\tjmp L%d\nL%d:\n", l + 1, l);
        b = n->c ? gen_statement(n->c) : 0;
        if (!b) forget(seen);
        nlocal = seen;
        emit("L%d:\n", l + 1);
        return a && b;

    case N_WHILE:
        l = nlabel;
        nlabel += 2;
        emit("L%d:\n", l);
        want(n->line, gen_value(n->a), K_TRUTH, "What follows 'WHILE'");
        emit("\ttestq %%rax, %%rax\n\tje L%d\n", l + 1);
        if (!gen_statement(n->b)) forget(seen);
        nlocal = seen;
        emit("\tjmp L%d\nL%d:\n", l, l + 1);
        return 0;

    case N_FOR:                         /* both ends are worked out once */
        l = nlabel;
        nlabel += 2;
        want(n->line, gen_value(n->a), K_NUMBER, "Where 'FOR' starts");
        a = keep(K_NUMBER);
        want(n->line, gen_value(n->b), K_NUMBER, "Where 'FOR' stops");
        take_back(a, "%rcx");
        p = new_local(n->s, K_NUMBER, 1, n->line);
        q = new_place(0);               /* a nameless place for the far end */
        emit("\tmovq %%rcx, %d(%%rbp)\n\tmovq %%rax, %d(%%rbp)\n"
             "\tcmpq %%rax, %%rcx\n\tjg L%d\nL%d:\n", offset(p), offset(q), l + 1, l);
        if (!gen_statement(n->c)) forget(seen + 1);
        nlocal = seen;
        /* Test before adding, so the largest number can't overflow. */
        emit("\tmovq %d(%%rbp), %%rax\n\tcmpq %d(%%rbp), %%rax\n\tjge L%d\n"
             "\tincq %d(%%rbp)\n\tjmp L%d\nL%d:\n",
             offset(p), offset(q), l + 1, offset(p), l, l + 1);
        return 0;

    case N_EACH:                        /* the list is held, so it can't change */
        l = nlabel;
        nlabel += 2;
        k = gen_value(n->a);
        if (!kind[k].list_of)
            reject(n->line, "'EACH' goes through a list, but this is %s", kind[k].say);
        a = new_place(1);
        q = new_place(0);
        set_place(a);
        k = kind[k].list_of;
        p = new_local(n->s, k, 1, n->line);
        emit("\tmovq $0, %d(%%rbp)\nL%d:\n"
             "\tmovq %d(%%rbp), %%rcx\n\tmovq %d(%%rbp), %%rdx\n"
             "\tcmpq (%%rcx), %%rdx\n\tjge L%d\n"
             "\tmovq 16(%%rcx,%%rdx,8), %%rax\n\tincq %d(%%rbp)\n",
             offset(q), l, offset(a), offset(q), l + 1, offset(q));
        if (is_held(k))
            emit("\tcall rt_retain\n");
        set_place(p);
        if (!gen_statement(n->c)) forget(seen + 1);
        nlocal = seen + 1;
        emit("\tjmp L%d\nL%d:\n", l, l + 1);
        forget(seen);
        empty(a);
        return 0;

    case N_ANSWER:
        if (!here->answers)
            reject(n->line, "Only a 'FUNCTION' gives an answer");
        want(n->line, gen_value(n->a), here->answers, "The answer");
        if (nguard)                     /* leave every open 'ATTEMPT' */
            emit("\tmovq %d(%%rbp), %%rcx\n\tmovq %%rcx, rt_guard(%%rip)\n", guard[0]);
        emit("\tcall rt_leave\n\tleave\n\tret\n");
        return 1;

    case N_REFUSE:
        want(n->line, gen_value(n->a), K_TEXT, "The reason");
        note(n->line);
        emit("\tjmp rt_refuse\n");
        return 1;

    case N_ATTEMPT: {
        /* A record of where to go if something refuses: the record before it,
           this routine's frame, and the address to jump to. */
        l = nlabel;
        nlabel += 2;
        new_place(0);
        new_place(0);
        int rec = offset(new_place(0)); /* the lowest of the three */
        if (nguard == 512)
            reject(n->line, "This is nested too deeply");
        emit("\tmovq rt_guard(%%rip), %%rax\n\tmovq %%rax, %d(%%rbp)\n"
             "\tmovq %%rbp, %d(%%rbp)\n\tleaq L%d(%%rip), %%rax\n\tmovq %%rax, %d(%%rbp)\n"
             "\tleaq %d(%%rbp), %%rax\n\tmovq %%rax, rt_guard(%%rip)\n",
             rec, rec + 8, l, rec + 16, rec);
        guard[nguard++] = rec;
        int first = nplace;
        a = gen_statement(n->a);
        if (!a) forget(seen);
        nlocal = seen;
        nguard--;
        emit("\tmovq %d(%%rbp), %%rax\n\tmovq %%rax, rt_guard(%%rip)\n\tjmp L%d\n", rec, l + 1);

        /* It refused. rt_refuse has already put the earlier record back. Any
           value left half-way in this routine is let go of. */
        emit("L%d:\n\tleaq -frame_%s(%%rbp), %%rsp\n", l, here->name);
        for (int i = first; i < nplace; i++)
            if (place_held[i])
                empty(i);
        for (int i = 0; i < nspare; i++)
            if (spare[i] < first && place_held[spare[i]])
                empty(spare[i]);
        emit("\tmovq rt_reason(%%rip), %%rax\n");
        set_place(new_local(n->s, K_TEXT, 1, n->line));
        b = gen_statement(n->b);
        if (!b) forget(seen);
        nlocal = seen;
        emit("L%d:\n", l + 1);
        return a && b;
    }
    }
    trouble("internal: statement %d", n->what);
    return 0;
}

/* The start of a routine. The frame's size is only known at the end, so it goes
   in as a name. Every place starts at 0, and the list of held places goes on
   top. */
static void open_frame(const char *name)
{
    emit("\nu_%s:\n\tpushq %%rbp\n\tmovq %%rsp, %%rbp\n\tsubq $frame_%s, %%rsp\n"
         "\tmovq %%rsp, %%rdi\n\tmovl $frame_%s / 8, %%ecx\n\txorl %%eax, %%eax\n\trep stosq\n"
         "\tleaq P_%s(%%rip), %%rax\n\tmovq %%rax, -8(%%rbp)\n", name, name, name, name);
}

static void close_frame(const char *name)
{
    emit("\t.set frame_%s, %d\n\t.section .rodata\n\t.balign 4\nP_%s:\n",
         name, 8 * (nplace + 1), name);
    for (int i = 0; i < nplace; i++)
        if (place_held[i])
            emit("\t.long %d\n", offset(i));
    emit("\t.long 0\n\t.text\n");
}

/* The order to make the shared values in: a file's come after those of the
   files it uses, and otherwise as they are written. */
static void order_files(Source *s, Source **order, int *n)
{
    if (s->ordered)
        return;
    s->ordered = 1;
    for (int i = 0; i < s->nuses; i++)
        order_files(s->uses[i], order, n);
    order[(*n)++] = s;
}

/* Work out every shared value. This comes first, so that their kinds are known
   to everything else. Each has 16 bytes: the value, and whether it is ready. */
static void gen_shared(void)
{
    static Routine making = {.name = "making"};
    Source **order = file_order;
    int n = nfile_order;

    /* If one is worked out by a function that uses another, only running it
       can tell whether that one is ready. */
    here = &making;
    making.src = src = all[0];
    nlocal = nplace = nspare = nguard = 0;
    open_frame("making");
    for (int f = 0; f < n; f++) {
        for (int i = 0; i < nshared; i++) {
            Shared *x = &shared[i];
            if (x->src != order[f])
                continue;
            src = x->src;
            making.src = src;
            making.line = x->line;
            int k = gen_value(x->value);
            x->kind = k;
            emit("\tmovq %%rax, S_%s(%%rip)\n\tmovq $1, S_%s+8(%%rip)\n", x->name, x->name);
        }
        for (int i = 0; i < noption; i++) {     /* then its options */
            Option *o = &option[i];
            if (o->src != order[f])
                continue;
            making.src = src = o->src;
            making.line = o->line;
            if (!o->usual) {
                o->kind = find_kind(&o->of);
                continue;
            }
            o->kind = gen_value(o->usual);
            emit("\tmovq %%rax, O_%s(%%rip)\n\tmovq $1, O_%s+48(%%rip)\n", o->full, o->full);
        }
    }
    emit("\tcall rt_leave\n\tleave\n\tret\n");
    close_frame("making");
    emit("\t.bss\n\t.balign 8\n");
    for (int i = 0; i < nshared; i++)
        emit("S_%s:\t.skip 16\n", shared[i].name);

    /* What is in an option's place: see "Options" in runtime.s. */
    int *l = need(noption * sizeof(int));
    for (int i = 0; i < noption; i++)
        l[i] = text_literal(option[i].full, strlen(option[i].full));
    emit("\t.data\n\t.balign 8\n");
    for (int i = 0; i < noption; i++)
        emit("O_%s:\t.quad 0, 0, 0, 0, T%d, %d, 0\n", option[i].full, l[i], is_held(option[i].kind));
    emit("\t.text\n");
}

/* What a routine does with options: bits of `uses`, for each module. */
enum { SETS = 1, READS = 2 };

/* Look through N, and everything it calls, for modules whose options are set
   or read. A value that happens to share a module's name may count as well;
   that can only make the order stricter. */
static void look_for_options(Node *n, char *uses)
{
    if (!n)
        return;
    if (n->what == N_CALL) {
        Routine *r = find_routine(n->s);
        if (r && !r->visited) {
            r->visited = 1;
            look_for_options(r->body, uses);
        }
    }
    if (n->what == N_FIELD && n->a->what == N_NAME && is_module(n->a->s)) {
        uses[find_routine(n->a->s) - routine] |= READS;
        return;
    }
    if ((n->what == N_SET || n->what == N_ADD) && n->a->what == N_FIELD
        && n->a->a->what == N_NAME && is_module(n->a->a->s))
        uses[find_routine(n->a->a->s) - routine] |= SETS;
    else
        look_for_options(n->a, uses);
    look_for_options(n->b, uses);
    look_for_options(n->c, uses);
    for (int i = 0; i < n->n; i++)
        look_for_options(n->list[i], uses);
}

/* Run every module. One that sets an option comes before all those that use
   it, and otherwise they go in the order of their files. */
static void gen_modules(void)
{
    char **uses = need(nroutine * sizeof *uses);
    int *blocker = need(nroutine * sizeof *blocker), left = 0;

    for (int i = 0; i < nroutine; i++) {
        if (!routine[i].is_module)
            continue;
        left++;
        for (int j = 0; j < nroutine; j++)
            routine[j].visited = 0;
        uses[i] = need(nroutine);
        look_for_options(routine[i].body, uses[i]);
        uses[i][i] |= READS;            /* its own */
    }
    while (left) {
        int found = -1, stuck = -1;
        for (int f = 0; f < nfile_order && found < 0; f++)
            for (int i = 0; i < nroutine && found < 0; i++) {
                if (!routine[i].is_module || routine[i].placed || routine[i].src != file_order[f])
                    continue;
                blocker[i] = -1;
                for (int s = 0; s < nroutine; s++)      /* who must go first? */
                    for (int m = 0; m < nroutine && routine[s].is_module && !routine[s].placed && s != i; m++)
                        if (uses[s][m] & SETS && uses[i][m] & READS)
                            blocker[i] = s;
                if (blocker[i] < 0)
                    found = i;
                stuck = i;
            }
        if (found < 0) {                /* follow them round to find the circle */
            char list[400];
            for (int i = 0; i < nroutine; i++)
                stuck = blocker[stuck];
            strcpy(list, "");
            int m = stuck;
            do {
                if (strlen(list) + strlen(routine[m].name) < 380)
                    sprintf(list + strlen(list), "%s%s", *list ? ", " : "", routine[m].name);
                m = blocker[m];
            } while (m != stuck);
            src = routine[stuck].src;
            reject(routine[stuck].line, "These modules set each other's options, in a circle: %s", list);
        }
        emit("\tcall u_%s\n", routine[found].name);
        routine[found].placed = 1;
        left--;
    }
}

/* A program, procedure or function. */
static void gen_routine(Routine *r)
{
    here = r;
    src = r->src;
    nlocal = nplace = nspare = nguard = 0;

    open_frame(r->name);
    for (int i = 0; i < r->nargs; i++) {        /* take in the values given */
        int p = new_local(r->arg[i], r->arg_kind[i], 0, r->line);
        emit("\tmovq %d(%%rbp), %%rax\n\tmovq %%rax, %d(%%rbp)\n",
             16 + 8 * (r->nargs - 1 - i), offset(p));
    }
    emit("\tcmpq rt_floor(%%rip), %%rsp\n");
    refuse_unless("ja", "rt_deep", r->line);

    if (r->is_module) {
        Node n = {.line = r->line};
        needs_system(&n, "MODULE");
    }
    if (r->is_program) {
        if (r->is_system)
            emit("\tmovq $2, rt_print_to(%%rip)\n");
        emit("\tcall u_making\n");
    }
    int ended = gen_statement(r->body);
    if (r->answers && !ended)
        reject(r->line, "%s can reach its end without an 'ANSWER'", r->name);
    if (r->is_system) {
        gen_modules();                  /* once the system has had its say */
        emit("\tcall u_telling\n");
        src = r->src;
    }
    if (!ended)
        emit("\tcall rt_leave\n\tleave\n\tret\n");

    close_frame(r->name);
}

/* Turn the whole tree into assembly, finding any mistakes on the way. */
static void gen_file(void)
{
    int program = 0;

    find_kinds();
    emit("# Made by l66, stage 1.\n\t.text\n");
    file_order = need(nsource * sizeof *file_order);
    order_files(all[0], file_order, &nfile_order);
    gen_shared();
    gen_telling();
    for (int i = 0; i < nroutine; i++) {
        gen_routine(&routine[i]);
        if (routine[i].is_program) {
            emit("\t.set rt_main, u_%s\n", routine[i].name);
            program = 1 + routine[i].is_system;
        }
    }
    if (!program)
        return;                 /* fine for check; build refuses it */
    if (program == 1 && contains_src) {
        src = contains_src;
        reject(contains_line, "'%s' only means something as part of a 'SYSTEM'", contains_word);
    }

    /* The shape of each record: see rt_release in runtime.s. */
    emit("\t.section .rodata\n\t.balign 8\n");
    for (int i = 0; i < nrecord; i++) {
        emit("R_%s:\t.quad %d\n", record[i]->name, record[i]->nfields);
        for (int f = 0; f < record[i]->nfields; f++)
            if (is_held(record[i]->field_kind[f]))
                emit("\t.quad %d\n", f);
        emit("\t.quad -1\n");
    }

    /* The name of each file, for reports. */
    int *l = need(nsource * sizeof(int));
    for (int i = 0; i < nsource; i++) {
        const char *base = strrchr(all[i]->name, '/');
        base = base ? base + 1 : all[i]->name;
        l[i] = text_literal(base, strlen(base));
    }
    emit("\t.section .rodata\n\t.balign 8\nrt_files:\n");
    for (int i = 0; i < nsource; i++)
        emit("\t.quad T%d\n", l[i]);
    emit("\t.text\n");
}

/* ------------------------------------------------------------------------ */
/* The commands                                                             */
/* ------------------------------------------------------------------------ */

/* Run a program and wait for it. Gives its exit code. */
static int run_program(char **argv)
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

/* runtime.s, held inside this program so that l66 is a single file. */
__asm__("\t.section .rodata\n"
        "runtime:\t.incbin \"runtime.s\"\n"
        "runtime_end:\n"
        "\t.text\n");
extern const char runtime[], runtime_end[];

/* Assemble and link the program into `out`. Gives 1 if it worked. */
static int make_program(const char *dir, char *out)
{
    char *s = join(dir, "/p.s"), *o = join(dir, "/p.o");
    FILE *f = fopen(s, "w");
    int ok = f && fwrite(code, 1, code_len, f) == code_len && 
             fwrite(runtime, 1, runtime_end - runtime, f) == (size_t)(runtime_end - runtime);

    if (f && fclose(f))
        ok = 0;
    if (!ok)
        fprintf(stderr, "l66: could not write %s\n", s);
    ok = ok && run_program((char *[]){"as", "--64", "-o", o, s, NULL}) == 0;
    ok = ok && run_program((char *[]){"ld", "-m", "elf_x86_64", "-o", out, o, NULL}) == 0;
    unlink(s);
    unlink(o);
    return ok;
}

/* Rewrite the file in its proper form: capitals, and quotes on keywords.
   Spacing, comments and text are left exactly as they are. */
static void tidy(const char *path)
{
    src = all[0];                       /* not the files it uses */
    char *tmp = join(path, ".tidy");
    struct stat st;
    size_t done = 0;
    int same = 1;
    FILE *f = fopen(tmp, "wx");         /* never write over someone's file */

    if (!f)
        trouble("%s: %s", tmp, strerror(errno));
    for (int i = 0; i < src->ntok; i++) {
        Token *t = &src->tok[i];
        fwrite(src->text + done, 1, t->from - done, f);
        size_t len = t->to - t->from;
        if (t->kind == T_KEY || t->kind == T_NAME) {
            const char *q = t->kind == T_KEY ? "'" : "";
            char *w = join(join(q, t->s), q);
            if (strlen(w) != len || memcmp(w, src->text + t->from, len))
                same = 0;
            fputs(w, f);
        } else {
            fwrite(src->text + t->from, 1, len, f);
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

/* List the options of every module, with the note beside each. */
static void show_options(void)
{
    int shown = 0;
    for (int f = 0; f < nfile_order; f++)
        for (int m = 0; m < nroutine; m++) {
            Routine *r = &routine[m];
            if (!r->is_module || r->src != file_order[f])
                continue;
            const char *base = strrchr(r->src->name, '/');
            printf("\n %s\n ", r->name);
            for (size_t i = 0; r->name[i]; i++)
                putchar('-');
            printf("%*s%s\n\n", (int)(strlen(r->name) < 18 ? 19 - strlen(r->name) : 1), "",
                   base ? base + 1 : r->src->name);
            for (int i = 0; i < noption; i++) {
                Option *o = &option[i];
                if (strcmp(o->module, r->name))
                    continue;
                printf("    %s.%*s", o->name, (int)(strlen(o->name) < 13 ? 14 - strlen(o->name) : 1), "");
                size_t size = o->to - o->from, in_line = strcspn(r->src->text + o->from, "\n");
                if (o->usual)           /* the first line of it, if it has several */
                    printf("%s, usually %.*s\n", kind[o->kind].say, (int)(in_line < size ? in_line : size),
                           r->src->text + o->from);
                else
                    printf("%s, which has to be given\n", kind[o->kind].say);
                /* the comment on the lines just above it */
                const char *text = r->src->text;
                size_t line = 0;
                for (int k = 0; k < r->src->ntok && !line; k++)
                    if (r->src->tok[k].line == o->line)
                        line = r->src->tok[k].from;
                while (line && text[line - 1] != '\n')
                    line--;
                size_t first = line;
                while (first) {
                    size_t up = first - 1;
                    while (up && text[up - 1] != '\n')
                        up--;
                    if (strncmp(text + up + strspn(text + up, " \t"), "--", 2))
                        break;
                    first = up;
                }
                while (first < line) {
                    size_t in = first + strspn(text + first, " \t") + 2, len;
                    in += strspn(text + in, " ");
                    len = strcspn(text + in, "\n");
                    printf("%19s%.*s\n", "", (int)len, text + in);
                    first = in + len + 1;
                }
                shown++;
            }
        }
    puts(shown ? "" : "There are no options here.");
}

static int usage(void)
{
    fputs("l66 check FILE.l66      find mistakes\n"
          "l66 build FILE.l66 [AS] make a program, called AS if that is given\n"
          "l66 run   FILE.l66 ...  make it and run it, handing it the rest\n"
          "l66 options FILE.l66    list what can be set in the modules it uses\n"
          "l66 tidy  FILE.l66      put in the capitals and quotes\n", stderr);
    return 2;
}

int main(int argc, char **argv)
{
    if (argc < 3 || (argc > 3 && strcmp(argv[1], "run") && (argc > 4 || strcmp(argv[1], "build"))))
        return usage();
    char *cmd = argv[1], *path = argv[2];
    size_t n = strlen(path);
    if (strcmp(cmd, "check") && strcmp(cmd, "build") && strcmp(cmd, "run") && strcmp(cmd, "tidy")
        && strcmp(cmd, "options"))
        return usage();
    if (n < 5 || strcmp(path + n - 4, ".l66"))
        trouble("%s: LOGIC 66 files end in .l66", path);

    parse_everything(path);
    gen_file();                         /* also finds mistakes in kinds */

    if (!strcmp(cmd, "check"))
        return 0;
    if (!strcmp(cmd, "options")) {
        show_options();
        return 0;
    }
    if (!strcmp(cmd, "tidy")) {
        tidy(path);
        return 0;
    }

    int program = 0;
    for (int i = 0; i < nroutine; i++)
        program |= routine[i].is_program;
    if (!program)
        trouble("%s: there is no 'PROGRAM' or 'SYSTEM' in this file to %s", path, cmd);

    const char *t = getenv("TMPDIR");
    char *dir = join(t && *t ? t : "/tmp", "/l66-XXXXXX");
    if (!mkdtemp(dir))
        trouble("%s: %s", dir, strerror(errno));

    int code_out;
    if (!strcmp(cmd, "build")) {        /* hello.l66 becomes hello */
        char *out = join(argc == 4 ? argv[3] : path, "");
        if (argc < 4)
            out[n - 4] = 0;
        if (*out == '-')                /* not to be taken for an option */
            out = join("./", out);
        code_out = make_program(dir, out) ? 0 : 2;
    } else {
        char *out = join(dir, "/program");
        argv += 2;                      /* the rest is for the program */
        argv[0] = out;
        code_out = make_program(dir, out) ? run_program(argv) : 2;
        unlink(out);
    }
    rmdir(dir);
    return code_out;
}
