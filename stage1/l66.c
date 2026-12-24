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

   The words marked soft only mean something in a few places. Everywhere else,
   without quotes, they are ordinary names. */
static const struct { const char *word; int stage, soft; } keywords[] = {
    {"PROGRAM",1,0},{"PROCEDURE",1,0},{"FUNCTION",1,0},{"BEGIN",1,0},
    {"END",1,0},{"LET",1,0},{"IF",1,0},{"THEN",1,0},{"ELSE",1,0},
    {"WHILE",1,0},{"DO",1,0},{"FOR",1,0},{"EACH",1,0},{"IN",1,0},{"TO",1,0},
    {"ADD",1,0},{"ANSWER",1,0},{"LEAVE",1,0},{"REFUSE",1,0},{"ATTEMPT",1,0},{"REFUSED",1,0},
    {"NOT",1,0},{"AND",1,0},{"OR",1,0},{"MOD",1,0},{"TRUE",1,0},{"FALSE",1,0},
    {"TRUTH",1,0},{"NUMBER",1,0},{"TEXT",1,0},{"LIST",1,0},{"OF",1,0},
    {"RECORD",1,0},{"USE",1,0},
    {"BYTES",1,0},
    {"TABLE",1,0},{"SWITCH",1,0},{"CASE",1,0},{"OTHERWISE",1,0},{"TAKE",1,0},
    {"EXTERNAL",1,0},{"AS",1,0},{"HEADER",1,1},{"HANDLE",1,1},
    {"FACT",1,0},{"RULE",1,0},{"WHEN",1,0},{"CHANGED",1,0},
    {"SYSTEM",1,0},{"MODULE",1,0},{"OPTION",1,0},{"OVERRIDE",1,0},{"CONTAINS",1,1},{"FILE",1,1},
    {"PACKAGE",3,0},{"ASSIMILATE",3,0},
    {"VERSION",3,1},{"SOURCE",3,1},{"CHECKSUM",3,1},{"NEEDS",3,1},
    {"BUILD",3,1},{"FROM",1,1},{"SERVICE",1,1},{"RUN",1,1},
    {"READY",1,1},{"ONCE",1,1},{"EVERY",1,1},{"MAKES",1,1},{"WITH",1,1},
    {"SECONDS",1,1},{"MINUTES",1,1},{"HOURS",1,1},{"DAYS",1,1},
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
static int bad_line(const char *text, size_t len);
static int read_source(char *path)
{
    FILE *f = fopen(path, "rb");
    struct stat st;
    size_t cap = 65536, n;
    int line;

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

    if ((line = bad_line(src->text, src->len)))
        reject(line, "This byte is not UTF-8 text");
    return 1;
}

/* Walk the bytes, checking each UTF-8 sequence. Gives the line of the first that
   is wrong, or 0. A zero must follow the last. */
static int bad_line(const char *text, size_t len)
{
    int line = 1;
    for (size_t i = 0; i < len; ) {
        unsigned char c = text[i];
        int more = c < 0x80 ? 0 : c >= 0xC2 && c <= 0xDF ? 1 :
                   (c & 0xF0) == 0xE0 ? 2 : c >= 0xF0 && c <= 0xF4 ? 3 : -1;
        if (c == 0 || more < 0)
            return line;
        for (int k = 1; k <= more; k++) {
            unsigned char d = text[i + k];         /* the final NUL stops this */
            if ((d & 0xC0) != 0x80 ||
                (k == 1 && ((c == 0xE0 && d < 0xA0) || (c == 0xED && d > 0x9F) ||
                            (c == 0xF0 && d < 0x90) || (c == 0xF4 && d > 0x8F))))
                return line;
        }
        if (c == '\n' && ++line > 1000000)
            trouble("too many lines in one file");
        i += 1 + more;
    }
    return 0;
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
            size_t first = i;
            if (c == '0' && src->text[i + 1] == 'x') {      /* 0x and hexadecimal */
                for (i += 2; isxdigit((unsigned char)src->text[i]) || src->text[i] == '_'; i++) {
                    int h = toupper((unsigned char)src->text[i]);
                    if (h == '_')
                        continue;
                    if (v > INT64_MAX >> 4)
                        reject(line, "This number is too large");
                    v = v << 4 | (h <= '9' ? h - '0' : h - 'A' + 10);
                }
                if (i == first + 2)
                    reject(line, "0x has to be followed by a number in hexadecimal");
            }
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
typedef struct Written Written;
struct Written {
    int wraps;                  /* how many 'LIST' 'OF' or 'TABLE' 'OF' come first */
    char wrap[101];             /* L or T for each                           */
    int plain;                  /* K_TRUTH and so on, or K_NONE              */
    char *name;                 /* the name of a record or switch            */
    int routine;                /* 1 for a 'PROCEDURE', 2 for a 'FUNCTION'   */
    Written *arg, *answer;      /* and what it takes and gives               */
    int nargs, line;
};

enum { K_NONE, K_TRUTH, K_NUMBER, K_TEXT, K_BYTES };    /* always there */

/* In the table of built-in procedures: text or bytes, whichever is given. */
#define K_EITHER (-1)

enum {
    N_TRUTH, N_NUMBER, N_TEXT, N_NAME, N_CALL,          /* values      */
    N_NOT, N_NEGATE, N_AND, N_OR, N_BINARY, N_CHOICE,
    N_FIELD, N_PLACE, N_LIST, N_EMPTY, N_MAKE, N_TABLE,
    N_BLOCK, N_LET, N_SET, N_ADD, N_DO, N_IF,           /* statements  */
    N_WHILE, N_FOR, N_EACH, N_ANSWER, N_LEAVE, N_REFUSE, N_ATTEMPT,
    N_CONTAINS, N_UNIT, N_FILE, N_SERVICE,
    N_CASE, N_ARM, N_TAKE, N_WHEN, N_CHANGED, N_READY,           /* N_CASE is a value too */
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
    int is_external;            /* it is written in C                        */
    char *c;                    /* and this is what C has to do              */
    char **c_type;              /* the kind of number C wants, if not long   */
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

typedef struct {                /* a value with a few named positions        */
    char *name;
    Source *src;
    int line, kind;
    char **position;
    int npositions;
} Switch;

static Switch **switches;
static int nswitches;

typedef struct {                /* something of C's that is only passed on   */
    char *name;
    Source *src;
    char *c_type;               /* what it points to, as C says it           */
    int line, kind;
} Handle;

static Handle **handle;
static int nhandle;

typedef struct {                /* something C has to include, or a library  */
    char *name;
    Source *src;
    int line;
} FromC;

static FromC *header, *library;
static int nheader, nlibrary;
static int with_c;              /* is anything declared 'EXTERNAL'?          */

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
    Node *first;                /* what a fact begins as, if that is given   */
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
    while (is_key("LIST") || is_key("TABLE")) {
        if (w.wraps == 100)
            reject(now.line, "This is nested too deeply");
        w.wrap[w.wraps++] = src->tok[at++].s[0];
        expect_key("OF");
    }
    check_built();
    if (take_key("TRUTH"))       w.plain = K_TRUTH;
    else if (take_key("NUMBER")) w.plain = K_NUMBER;
    else if (take_key("TEXT"))   w.plain = K_TEXT;
    else if (take_key("BYTES"))  w.plain = K_BYTES;
    else if (is_key("PROCEDURE") || is_key("FUNCTION")) {
        /* 'PROCEDURE'(kind, kind)   or   'FUNCTION'(kind, kind) : kind */
        w.routine = is_key("FUNCTION") ? 2 : 1;
        at++;
        deeper();
        if (take_sign("(")) {
            do {
                w.arg = realloc(w.arg, (w.nargs + 1) * sizeof *w.arg);
                if (!w.arg)
                    trouble("out of memory");
                w.arg[w.nargs++] = parse_kind();
            } while (take_sign(","));
            expect_sign(")");
        }
        if (w.routine == 2) {
            expect_sign(":");
            w.answer = need(sizeof *w.answer);
            *w.answer = parse_kind();
        }
        depth--;
    }
    else if (now.kind == T_NAME) w.name = src->tok[at++].s;
    else
        reject(blame(), "Expected a kind of value but found %s", say(&now));
    return w;
}

static Node *parse_value(void);
static int take_word(const char *w);
static char *unit_name(const char *s);
static Node *parse_when(int outside);
static Node *parse_case(int worth, int *semi);
static void parse_switch(void);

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
        } else if (is_sign("(") && n->what != N_TEXT && n->what != N_NUMBER && n->what != N_NAME) {
            m = parse_call(NULL, now.line);     /* the procedure that is there */
            if (m->what == N_MAKE)
                reject(m->line, "Only a record's own name can make one");
        } else {
            return n;
        }
        m->a = n;
        n = m;
    }
}

static Node *parse_statement(int *semi);

/* What a file held when the program was made: 'FILE' "name", from where this
   file is. */
static Node *parse_held(void)
{
    now.kind = T_KEY;                   /* for tidy */
    Node *n = node(N_TEXT, src->tok[at++].line);
    char *name = src->tok[at++].s, *slash = strrchr(src->name, '/');
    char *path = need(strlen(src->name) + strlen(name) + 2);
    size_t cap = 65536, got;

    if (slash && *name != '/')
        memcpy(path, src->name, slash + 1 - src->name);
    strcat(path, name);
    FILE *f = fopen(path, "rb");
    if (!f)
        reject(n->line, "%s: %s", path, strerror(errno));
    n->s = need(cap);
    while ((got = fread(n->s + n->len, 1, cap - n->len - 1, f)) > 0) {
        n->len += got;
        if (cap - n->len < 2 && !(n->s = realloc(n->s, cap *= 2)))
            trouble("out of memory");
    }
    if (ferror(f))
        reject(n->line, "%s: this can't be read", path);
    fclose(f);
    n->s[n->len] = 0;
    if (bad_line(n->s, n->len))
        reject(n->line, "%s: this is not UTF-8 text", path);
    return n;
}

/*
 * 'CASE' value
 *   'OF' value, value 'THEN' ...
 *   'OTHERWISE' ...
 * 'END'
 *
 * What follows each 'THEN' is a value if WORTH is set, and otherwise a
 * statement. Each arm is a node that holds what it is for in its list, and
 * what to do in a; 'OTHERWISE' is an arm for nothing.
 */
static Node *parse_case(int worth, int *semi)
{
    Node *n = node(N_CASE, src->tok[at++].line);
    int s;

    n->num = worth;
    n->a = parse_value();
    while (is_key("OF") || is_key("OTHERWISE")) {
        Node *arm = node(N_ARM, now.line);
        if (n->n && !n->list[n->n - 1]->n)
            reject(now.line, "'OTHERWISE' comes last");
        if (take_key("OF")) {
            do
                add_to(arm, parse_value());
            while (take_sign(","));
            expect_key("THEN");
        } else {
            at++;
        }
        if (worth) {
            arm->a = parse_value();
        } else {
            arm->a = parse_statement(&s);
            if (s)
                expect_sign(";");
            else
                take_sign(";");
        }
        add_to(n, arm);
    }
    if (!n->n || !n->list[0]->n)
        reject(blame(), "Expected 'OF' and what the value may be, but found %s", say(&now));
    if (!take_key("END"))
        reject(blame(), "Expected 'OF', 'OTHERWISE' or the 'END' of this 'CASE', but found %s", say(&now));
    if (semi)
        *semi = 0;
    return n;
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
        if (take_sign("]")) {                   /* []: of whatever kind is wanted */
            n->what = N_EMPTY;
            n->num = 1;
            depth--;
            return n;
        }
        do {
            add_to(n, parse_value());
            if (n->n == 1 && is_sign(":"))      /* [name : value, ...] */
                n->what = N_TABLE;
            if (n->what == N_TABLE) {
                expect_sign(":");
                add_to(n, parse_value());
            }
        } while (take_sign(","));
        expect_sign("]");
    } else if (is_key("CASE")) {
        n = parse_case(1, NULL);
    } else if (is_key("LIST") || is_key("TABLE")) {     /* an empty one */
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
    } else if (is_key("READY") || (now.kind == T_NAME && !strcmp(now.s, "READY")
                                   && src->tok[at + 1].kind == T_NAME)) {
        /* 'READY' SEATS: whether a service has done what others wait for. */
        now.kind = T_KEY;
        n = node(N_READY, src->tok[at++].line);
        n->s = unit_name(expect_name("the name of a service"));
    } else if ((is_key("FILE") || (now.kind == T_NAME && !strcmp(now.s, "FILE")))
               && src->tok[at + 1].kind == T_TEXT) {
        n = parse_held();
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
           is_sign(">") || is_sign("<=") || is_sign(">=") || is_key("IN");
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
    while (!take_key("END")) {          /* how it runs, in any order */
        static const char *how[] = {"ONCE", "EVERY", "AS", "MAKES", "WITH", "WHILE"};
        int line = now.line, h = 0;
        while (h < 6 && !take_word(how[h]))
            h++;
        if (h == 6)
            reject(blame(), "Expected 'WHILE', 'AS', 'MAKES', 'WITH', 'ONCE', 'EVERY' or 'END' after what the service runs, but found %s",
                   say(&now));
        for (Node *c = n->c; c; c = c->c)
            if (!strcmp(c->s, how[h]))
                reject(line, "'%s' is here twice", how[h]);
        if (h == 5) {                   /* only while this is so */
            if (n->b)
                reject(line, "'WHILE' is here twice");
            n->b = parse_value();
        } else {
            Node *c = node(N_SERVICE, line);
            c->s = (char *)how[h];
            if (h > 0)
                do
                    add_to(c, parse_value());
                while (h == 4 && take_sign(","));
            if (h == 1) {               /* 'EVERY' 6 'HOURS' */
                static const char *unit[] = {"SECONDS", "MINUTES", "HOURS", "DAYS"};
                static const int seconds[] = {1, 60, 3600, 86400};
                for (int u = 0; u < 4; u++)
                    if ((now.kind == T_NAME || now.kind == T_KEY) && !strcmp(now.s, unit[u]))
                        c->num = seconds[u];
                if (!c->num)
                    reject(blame(), "Expected SECONDS, MINUTES, HOURS or DAYS but found %s", say(&now));
                at++;
            }
            c->c = n->c;
            n->c = c;
        }
        expect_sign(";");
    }
    return n;
}

/*
 * 'WHEN' truth 'RUN' word, word, ...      inside a system: init runs a program
 * 'WHEN' truth 'DO' statement             outside, in a program with facts
 *
 * In place of the truth can be 'CHANGED' and the name of a fact or rule.
 */
static Node *parse_when(int outside)
{
    Node *n = node(N_WHEN, src->tok[at++].line);
    int semi = 1;

    if (is_key("CHANGED")) {
        n->a = node(N_CHANGED, src->tok[at++].line);
        n->a->s = expect_name("the name of a fact or rule");
    } else {
        n->a = parse_value();
    }
    if (outside) {
        if (is_key("RUN") || (now.kind == T_NAME && !strcmp(now.s, "RUN")))
            reject(now.line, "'WHEN' ... 'RUN' belongs inside a 'SYSTEM' or 'MODULE'; out here it is 'WHEN' ... 'DO'");
        expect_key("DO");
        n->b = parse_statement(&semi);
        if (semi)
            expect_sign(";");
        else
            take_sign(";");
        return n;
    }
    if (is_key("DO"))
        reject(now.line, "'WHEN' ... 'DO' belongs outside everything else; in here it is 'WHEN' ... 'RUN'");
    if (!take_word("RUN"))
        reject(blame(), "Expected 'RUN' and what is to be run, but found %s", say(&now));
    do
        add_to(n, parse_value());
    while (take_sign(","));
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
    } else if (is_key("CASE")) {
        n = parse_case(0, semi);
    } else if (is_key("WHEN")) {
        n = parse_when(0);
    } else if (take_key("TAKE")) {              /* 'TAKE' place 'FROM' list */
        n = node(N_TAKE, t->line);
        n->b = parse_value();
        if (!take_word("FROM"))
            reject(blame(), "Expected 'FROM' but found %s", say(&now));
        n->a = node(N_NAME, now.line);
        n->a->s = expect_name("the name of a list or table");
        n->a = parse_path(n->a);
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
    } else if (take_key("LEAVE")) {
        n = node(N_LEAVE, t->line);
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
            if (n->a->what == N_CALL) {
                n->what = N_DO;
                depth--;
                return n;
            }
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
    {"READ_PART",     3, {K_EITHER, K_NUMBER, K_NUMBER}, K_BYTES,  "rt_read_part"},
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
    {"TAKE_TERMINAL", 0, {0},                            K_NONE,   "rt_take_terminal"},
    {"GIVE_TERMINAL_BACK", 0, {0},                       K_NONE,   "rt_put_terminal_back"},
    {"KEYS",          1, {K_NUMBER},                     K_BYTES,  "rt_keys"},
    {"TERMINAL_SIZE", 0, {0},                            K_COUNTS, "rt_terminal_size"},
    {"ABOUT",         1, {K_EITHER},                     K_COUNTS, "rt_about"},
    {"FOR_USER",      2, {K_NUMBER, K_COUNTS},           K_NONE,   "rt_for_user"},
    {"GIVE",          3, {K_EITHER, K_NUMBER, K_NUMBER}, K_NONE,   "rt_give"},
    {"ALLOW",         2, {K_EITHER, K_NUMBER},           K_NONE,   "rt_allow"},
    {"HEAR_FOLDER",   1, {K_TEXT},                       K_NONE,   "rt_hear_folder"},
    {"NEXT_EVENT",    1, {K_NUMBER},                     K_COUNTS, "rt_next_event"},
    {"SEND",          2, {K_NUMBER, K_NUMBER},           K_NONE,   "rt_send"},
    {"MOUNT",         4, {K_TEXT, K_TEXT, K_TEXT, K_TEXT}, K_NONE, "rt_mount"},
    {"MOVE_ROOT",     1, {K_TEXT},                       K_NONE,   "rt_move_root"},
    {"LOAD_MODULE",   1, {K_TEXT},                       K_NONE,   "rt_load_module"},
    {"HOST_NAME",     1, {K_TEXT},                       K_NONE,   "rt_host_name"},
    {"SET_LIMIT",     2, {K_NUMBER, K_NUMBER},           K_NONE,   "rt_set_limit"},
    {"TAKE_RESTART_KEYS", 0, {0},                        K_NONE,   "rt_take_keys"},
    {"POWER_OFF",     0, {0},                            K_NONE,   "rt_power_off"},
    {"RESTART",       0, {0},                            K_NONE,   "rt_restart"},
};
#define NBUILTIN ((int)(sizeof builtin / sizeof *builtin))

static int is_builtin(const char *name)
{
    if (!strcmp(name, "SORTED"))        /* takes a function, so it has its own code */
        return 1;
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

static Switch *find_switch(const char *name)
{
    for (int i = 0; i < nswitches; i++)
        if (!strcmp(switches[i]->name, name))
            return switches[i];
    return NULL;
}

static Handle *find_handle(const char *name)
{
    for (int i = 0; i < nhandle; i++)
        if (!strcmp(handle[i]->name, name))
            return handle[i];
    return NULL;
}

/* A new name for the whole program may be used only once. */
static char *define_name(void)
{
    int line = now.line;
    char *name = expect_name("a name");
    if (find_routine(name) || find_record(name) || find_switch(name) || find_handle(name)
        || is_builtin(name))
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

/* 'SWITCH' NAME := POSITION, POSITION, ...; */
static void parse_switch(void)
{
    Switch *w = need(sizeof *w);
    w->src = src;
    w->line = src->tok[at++].line;
    w->name = define_name();
    expect_sign(":=");
    do {
        int line = now.line;
        char *p = expect_name("the name of a position");
        for (int i = 0; i < w->npositions; i++)
            if (!strcmp(w->position[i], p))
                reject(line, "%s is already defined", p);
        w->position = realloc(w->position, (w->npositions + 1) * sizeof *w->position);
        if (!w->position)
            trouble("out of memory");
        w->position[w->npositions++] = p;
    } while (take_sign(","));
    if (w->npositions < 2)
        reject(w->line, "A switch needs at least two positions");
    expect_sign(";");
    switches = realloc(switches, (nswitches + 1) * sizeof *switches);
    if (!switches)
        trouble("out of memory");
    switches[nswitches++] = w;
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

static Node **event;            /* every 'WHEN' ... 'DO'                      */
static Source **event_src;
static int nevent;

/* 'FACT' NAME, NAME : kind;   'FACT' NAME := first value;   'RULE' NAME := value; */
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
        if (take_sign(":=")) {
            if (nfact - first > 1)
                reject(f.line, "Give each fact its first value by itself");
            fact[first].first = parse_value();
        } else {
            expect_sign(":");
            f.of = parse_kind();
            for (int i = first; i < nfact; i++)
                fact[i].of = f.of;
        }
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

static char *expect_text(const char *what)
{
    if (now.kind != T_TEXT)
        reject(blame(), "Expected %s in double quotes but found %s", what, say(&now));
    if (strlen(now.s) != now.len)
        reject(now.line, "This can't hold a zero byte");
    return src->tok[at++].s;
}

static void add_from_c(FromC **list, int *n, const char *what)
{
    FromC f = {.src = src, .line = now.line, .name = expect_text(what)};
    *list = realloc(*list, (*n + 1) * sizeof **list);
    if (!*list)
        trouble("out of memory");
    (*list)[(*n)++] = f;
}

/*
 * 'EXTERNAL' "library", ...;                     as pkg-config knows them
 *   'HEADER' "file.h", ...;
 *   'HANDLE' NAME 'AS' "struct x";
 *   'FUNCTION' NAME(A : kind, N : 'NUMBER' 'AS' "int") : kind 'AS' "f(A, N)";
 *   'PROCEDURE' NAME(...) 'AS' "...";
 * 'END'
 *
 * What follows the last 'AS' is a value in C, where what is given goes by its
 * own name. If it is only a name, it is a function that takes them all.
 */
static void parse_external(void)
{
    int opened = src->tok[at++].line;

    with_c = 1;
    if (!is_sign(";"))
        do
            add_from_c(&library, &nlibrary, "the name of a library");
        while (take_sign(","));
    expect_sign(";");
    while (!take_key("END")) {
        int line = now.line;
        if (now.kind == T_END)
            reject(opened, "This 'EXTERNAL' has no 'END'");
        if (take_word("HEADER")) {
            do
                add_from_c(&header, &nheader, "the name of a header");
            while (take_sign(","));
            expect_sign(";");
            continue;
        }
        if (take_word("HANDLE")) {
            Handle *h = need(sizeof *h);
            h->src = src;
            h->line = line;
            h->name = define_name();
            expect_key("AS");
            h->c_type = expect_text("what C calls it");
            expect_sign(";");
            handle = realloc(handle, (nhandle + 1) * sizeof *handle);
            if (!handle)
                trouble("out of memory");
            handle[nhandle++] = h;
            continue;
        }
        Routine r = {.src = src, .line = line, .is_external = 1, .is_function = is_key("FUNCTION")};
        if (!r.is_function && !is_key("PROCEDURE"))
            reject(line, "Expected 'HEADER', 'HANDLE', 'FUNCTION', 'PROCEDURE' or 'END' but found %s", say(&now));
        at++;
        r.name = define_name();
        if (take_sign("(")) {
            do {
                parse_named_kind(&r.arg, &r.arg_of, &r.nargs);
                r.c_type = realloc(r.c_type, r.nargs * sizeof *r.c_type);
                if (!r.c_type)
                    trouble("out of memory");
                r.c_type[r.nargs - 1] = take_key("AS") ? expect_text("the kind of number C wants") : NULL;
            } while (take_sign(","));
            expect_sign(")");
        }
        if (r.is_function) {
            expect_sign(":");
            r.answer_of = parse_kind();
        }
        if (take_key("AS")) {
            r.c = expect_text("what C has to do");
        } else {                        /* the same name, in small letters */
            r.c = need(strlen(r.name) + 1);
            for (int i = 0; r.name[i]; i++)
                r.c[i] = tolower((unsigned char)r.name[i]);
        }
        expect_sign(";");
        routine = realloc(routine, (nroutine + 1) * sizeof *routine);
        if (!routine)
            trouble("out of memory");
        routine[nroutine++] = r;
    }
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
        if (is_key("SWITCH")) { parse_switch(); continue; }
        if (is_key("EXTERNAL")) { parse_external(); take_sign(";"); continue; }
        if (is_key("FACT") || is_key("RULE")) { parse_facts(); continue; }
        if (is_key("WHEN")) {
            event = realloc(event, (nevent + 1) * sizeof *event);
            event_src = realloc(event_src, (nevent + 1) * sizeof *event_src);
            if (!event || !event_src)
                trouble("out of memory");
            event_src[nevent] = src;
            event[nevent++] = parse_when(1);
            continue;
        }
        r.is_function = is_key("FUNCTION");
        r.is_system = is_key("SYSTEM");
        r.is_program = is_key("PROGRAM") || r.is_system;
        r.is_module = is_key("MODULE");
        if (!r.is_function && !r.is_program && !r.is_module && !is_key("PROCEDURE"))
            reject(now.line, "Expected 'PROGRAM', 'SYSTEM', 'MODULE', 'FACT', 'RULE', 'WHEN', 'PROCEDURE', 'FUNCTION', "
                   "'RECORD', 'SWITCH', 'EXTERNAL', 'LET' or 'USE' but found %s", say(&now));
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
    int table_of;               /* what a table holds, or K_NONE             */
    int held;                   /* text, bytes, lists, tables and records are:
                                   see runtime.s                             */
    Record *record;
    Switch *sw;
    Handle *handle;
    int routine;                /* 1 for a procedure, 2 for a function,      */
    int *arg, nargs, answers;   /* and what it takes and gives               */
    char *say;                  /* how it is named in a report               */
} Kind;

static Kind *kind;
static int nkind;

static int add_kind(Kind k)
{
    kind = realloc(kind, (nkind + 1) * sizeof *kind);
    if (!kind)
        trouble("out of memory");
    kind[nkind] = k;
    return nkind++;
}

static int is_held(int k) { return kind[k].held; }

static const char *many(int k)
{
    static const char *plain[] = {"nothing", "truths", "numbers", "text", "bytes"};
    return k <= K_BYTES ? plain[k] : kind[k].say;
}

static char *words(const char *fmt, ...)
{
    va_list ap;
    char *w = need(2000);
    va_start(ap, fmt);
    vsnprintf(w, 2000, fmt, ap);
    va_end(ap);
    return w;
}

static int list_of(int k)
{
    for (int i = 0; i < nkind; i++)
        if (kind[i].list_of == k)
            return i;
    return add_kind((Kind){.list_of = k, .held = 1, .say = words("a list of %s", many(k))});
}

static int table_of(int k)
{
    for (int i = 0; i < nkind; i++)
        if (kind[i].table_of == k)
            return i;
    return add_kind((Kind){.table_of = k, .held = 1, .say = words("a table of %s", many(k))});
}

/* The kind of a procedure or function that takes and gives these. */
static int routine_kind(int routine, const int *arg, int nargs, int answers)
{
    for (int i = 0; i < nkind; i++)
        if (kind[i].routine == routine && kind[i].nargs == nargs && kind[i].answers == answers
            && !memcmp(kind[i].arg, arg, nargs * sizeof *arg))
            return i;
    char *w = words(routine == 2 ? "a function" : "a procedure");
    for (int i = 0; i < nargs; i++)
        w = words("%s%s%s", w, i ? " and " : routine == 2 ? " from " : " taking ", kind[arg[i]].say);
    if (routine == 2)
        w = words("%s to %s", w, kind[answers].say);
    Kind k = {.routine = routine, .nargs = nargs, .answers = answers, .say = w};
    k.arg = need(nargs * sizeof *arg);
    memcpy(k.arg, arg, nargs * sizeof *arg);
    return add_kind(k);
}

/* Look up a kind as it was written. */
static int find_kind(const Written *w)
{
    int k = w->plain;
    if (w->routine) {
        int *arg = need(w->nargs * sizeof *arg);
        for (int i = 0; i < w->nargs; i++)
            arg[i] = find_kind(&w->arg[i]);
        k = routine_kind(w->routine, arg, w->nargs, w->answer ? find_kind(w->answer) : K_NONE);
    }
    if (w->name) {
        Record *r = find_record(w->name);
        Switch *sw = find_switch(w->name);
        Handle *h = find_handle(w->name);
        if (!r && !sw && !h)
            reject(w->line, find_routine(w->name) || is_builtin(w->name)
                   ? "%s is not a kind of value" : "Nothing is called %s", w->name);
        k = r ? r->kind : sw ? sw->kind : h->kind;
    }
    for (int i = w->wraps; i > 0; i--)
        k = w->wrap[i - 1] == 'L' ? list_of(k) : table_of(k);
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
        add_kind((Kind){.held = i >= K_TEXT, .say = plain[i]});
    for (int i = 0; i < nrecord; i++)
        record[i]->kind = add_kind((Kind){.record = record[i], .held = 1, .say = words("a record %s", record[i]->name)});
    for (int i = 0; i < nswitches; i++)
        switches[i]->kind = add_kind((Kind){.sw = switches[i], .say = words("a switch %s", switches[i]->name)});
    for (int i = 0; i < nhandle; i++)
        handle[i]->kind = add_kind((Kind){.handle = handle[i], .say = words("a handle %s", handle[i]->name)});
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
static void gen_wanted(int line, Node *n, int wanted, const char *where);
static int gen_case(Node *n, int *worth);

/* The shape of a value, for the runtime. Lists: 1 for held items, 2 if not.
   Tables: 3 for held values, 4 if not. */
static void shape_of(int k, const char *reg)
{
    if (kind[k].record)
        emit("\tleaq R_%s(%%rip), %s\n", kind[k].record->name, reg);
    else
        emit("\tmovq $%d, %s\n", kind[k].table_of ? (is_held(kind[k].table_of) ? 3 : 4)
                                                  : is_held(kind[k].list_of) ? 1 : 2, reg);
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
        gen_wanted(n->list[i]->line, n->list[i], r->field_kind[f], n->names[i]);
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

/* [name : value, ...] */
static int gen_table(Node *n)
{
    int k = K_NONE, *p = need(n->n * sizeof(int));
    for (int i = 0; i < n->n; i++) {
        int got = gen_value(n->list[i]);
        if (i % 2 == 0)
            want(n->list[i]->line, got, K_TEXT, "A name in a table");
        else if (i > 1 && got != k)
            reject(n->list[i]->line, "Every value in a table must be the same kind; this is %s, "
                   "but the first is %s", kind[got].say, kind[k].say);
        else
            k = got;
        for (int j = 0; j < i && i % 2 == 0; j += 2)
            if (n->list[i]->what == N_TEXT && n->list[j]->what == N_TEXT && n->list[i]->len == n->list[j]->len
                && !memcmp(n->list[i]->s, n->list[j]->s, n->list[i]->len))
                reject(n->list[i]->line, "This name is in the table already");
        p[i] = keep(got);
    }
    int t = table_of(k);
    note(n->line);
    shape_of(t, "%rcx");
    emit("\tmovq $%d, %%rax\n\tcall rt_new_list\n", n->n);
    int whole = keep(t);
    for (int i = 0; i < n->n; i += 2) {
        note(n->line);
        emit("\tleaq %d(%%rbp), %%rax\n\tmovq %d(%%rbp), %%rcx\n\tcall rt_slot\n\tmovq %%rax, %%rcx\n",
             offset(whole), offset(p[i]));
        take_back(p[i + 1], "%rax");
        emit(is_held(k) ? "\tcall rt_put\n" : "\tmovq %%rax, (%%rcx)\n");
        let_go(p[i]);
    }
    take_back(whole, "%rax");
    return t;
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

/* How the runtime tells whether two values of kind K are the same: 0 for
   comparing them as numbers, 1 as text, and 2 for all the way through. */
static int how_compared(int k)
{
    return !is_held(k) ? 0 : k == K_TEXT || k == K_BYTES ? 1 : 2;
}

/* The names of a list, as "RED, AMBER, GREEN", for a report. */
static char *listed(char **name, int n)
{
    char *w = words("%s", n ? name[0] : "none");
    for (int i = 1; i < n && strlen(w) < 400; i++)
        w = words("%s, %s", w, name[i]);
    return w;
}

/* The position that N names, as in LAMP.RED: its switch, and its number in
   *WHICH. NULL if N is anything else. */
static Switch *named_position(Node *n, int *which)
{
    if (n->what != N_FIELD || n->a->what != N_NAME || find_local(n->a->s) || find_shared(n->a->s))
        return NULL;
    Switch *w = find_switch(n->a->s);
    if (!w)
        return NULL;
    for (*which = 0; *which < w->npositions; ++*which)
        if (!strcmp(w->position[*which], n->s))
            return w;
    reject(n->line, "%s has no position called %s. It has %s", w->name, n->s, listed(w->position, w->npositions));
    return NULL;
}

/* The procedure or function that N names by itself, to be handed over and not
   called, or NULL if N is anything else. */
static Routine *named_routine(Node *n)
{
    if (n->what != N_NAME || find_local(n->s) || find_shared(n->s) || find_fact(n->s)
        || (here->is_module && find_option(here->name, n->s)))
        return NULL;
    if (is_builtin(n->s))
        reject(n->line, "%s is part of the language. To hand it over, put it in a procedure of your own", n->s);
    Routine *r = find_routine(n->s);
    return r && !r->is_program && !r->is_module ? r : NULL;
}

/* Whether facts, rules and events belong to this program, which then keeps
   them itself. In a system they go to init instead. */
static int live;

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
    int number[512];            /* where each [number] or [name] is kept     */
    int named[512];             /* whether it is a name: this step is a table's */
    int n, root, kind;          /* the first value's place and kind          */
    Option *option;             /* or one of these, used at this line        */
    int line;
    int root_kept;              /* it was an answer, kept only for this      */
    Fact *fact;                 /* or the root is one of these               */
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
        Fact *f = v ? NULL : find_fact(n->s);
        if (f && live) {
            if (change && f->value)
                reject(n->line, "%s is a rule, so it follows from the facts and can't be changed", n->s);
            if (!f->kind)
                reject(n->line, "%s is used before it is made", n->s);
            p->fact = f;
            p->kind = f->kind;
            goto steps;
        }
        if (!v && find_switch(n->s))
            reject(n->line, "%s is a switch. Name one of its positions, as in %s.%s", n->s, n->s,
                   find_switch(n->s)->position[0]);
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
            if (kind[p->kind].table_of) {
                gen_wanted(s->line, s->b, K_TEXT, "A name in a table");
                p->number[i] = keep(K_TEXT);
                p->named[i] = 1;
                p->kind = kind[p->kind].table_of;
                continue;
            }
            if (!kind[p->kind].list_of)
                reject(s->line, "Only a list has places, but this is %s", kind[p->kind].say);
            gen_wanted(s->line, s->b, K_NUMBER, "A place in a list");
            p->number[i] = keep(K_NUMBER);
            p->kind = kind[p->kind].list_of;
        }
    }
    return p;
}

/* CHANGE is 1 if what is there will be changed, and 2 if it will be replaced:
   then the last step can be a name that a table doesn't have yet. */
static void finish_path(Path *p, int change)
{
    if (p->option) {
        note(p->line);
        emit("\tleaq O_%s(%%rip), %%rax\n\tcall rt_option_read\n", p->option->full);
    } else if (p->shared || p->fact) {
        /* A function may run, while the shared values are being made, before
           the one it wants is ready. */
        const char *l = words("%c_%s", p->shared ? 'S' : 'F', p->shared ? p->shared->name : p->fact->name);
        emit("\tcmpq $0, %s+8(%%rip)\n\tjne 1f\n", l);
        note(p->shared ? p->shared->line : p->fact->line);
        emit("\tleaq rt_early(%%rip), %%rax\n\tjmp rt_refuse\n1:\tleaq %s(%%rip), %%rax\n", l);
    } else {
        emit("\tleaq %d(%%rbp), %%rax\n", offset(p->root));
    }
    for (int i = 0; i < p->n; i++) {
        Node *s = p->step[i];
        if (change || s->what == N_PLACE)
            note(s->line);
        if (p->named[i] && change == 2 && i == p->n - 1) {
            emit("\tmovq %d(%%rbp), %%rcx\n\tcall rt_slot\n", offset(p->number[i]));
            let_go(p->number[i]);
            continue;
        }
        emit(change ? "\tcall rt_own\n" : "\tmovq (%%rax), %%rax\n");
        if (s->what == N_FIELD) {
            if (p->number[i])
                emit("\taddq $%d, %%rax\n", 8 * p->number[i]);
        } else if (p->named[i]) {
            emit("\tmovq %d(%%rbp), %%rcx\n\tcall rt_lookup\n", offset(p->number[i]));
            let_go(p->number[i]);
        } else {
            take_back(p->number[i], "%rcx");
            emit("\tcall rt_item\n");
        }
    }
}

static void needs_system(Node *n, const char *word);

/* SORTED(list)   or   SORTED(list, function): the list in order. */
static int gen_sorted(Node *n)
{
    int f = -1;

    if (n->n != 1 && n->n != 2)
        reject(n->line, "SORTED takes a list, and may be given a function that says which of two comes first");
    int k = gen_value(n->list[0]), of = kind[k].list_of;
    if (!of)
        reject(n->line, "SORTED takes a list, but this is %s", kind[k].say);
    int p = keep(k);
    if (n->n == 2) {
        int two[2] = {of, of};
        int wanted = routine_kind(2, two, 2, K_TRUTH), got = gen_value(n->list[1]);
        want(n->list[1]->line, got, wanted, "What says which comes first");
        f = keep(got);
    } else if (of != K_NUMBER && of != K_TEXT && of != K_BYTES && !kind[of].sw) {
        int needed = routine_kind(2, (int[]){of, of}, 2, K_TRUTH);
        reject(n->line, "SORTED can't tell which of these comes first. Give it %s", kind[needed].say);
    }
    note(n->line);                              /* somewhere to work, twice as large */
    emit("\tmovq %d(%%rbp), %%rax\n\tmovq (%%rax), %%rax\n\taddq %%rax, %%rax\n"
         "\tmovq $2, %%rcx\n\tcall rt_new_list\n", offset(p));
    int work = keep(k);
    note(n->line);
    if (f >= 0)
        emit("\tmovq %d(%%rbp), %%rdx\n", offset(f));
    else
        emit("\tmovl $%d, %%edx\n", is_held(of));
    emit("\tleaq %d(%%rbp), %%rax\n\tleaq %d(%%rbp), %%rcx\n\tcall rt_sort\n", offset(p), offset(work));
    let_go(work);
    if (f >= 0)
        let_go(f);
    take_back(p, "%rax");
    return k;
}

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
        if (!strcmp(name, "TEXT_OF") && k != K_NUMBER && k != K_TRUTH && k != K_BYTES && !kind[k].sw)
            reject(n->line, "TEXT_OF takes a number, a truth, a switch or bytes, but this is %s", kind[k].say);
        if (!strcmp(name, "COUNT") && !kind[k].list_of && !kind[k].table_of)
            reject(n->line, "COUNT takes a list or a table, but this is %s", kind[k].say);
        if (!strcmp(name, "SLICE") && i == 0 && kind[k].list_of) {
            answers = k;                        /* part of a list */
            helper = "rt_slice_list";
        } else if (arg[i] == K_EITHER) {
            if (k != K_TEXT && k != K_BYTES)
                reject(n->list[i]->line, "%s must be text or bytes, but this is %s", name, kind[k].say);
            if (answers == K_EITHER) {          /* SLICE gives what it is given */
                answers = k;
                if (k == K_BYTES)
                    helper = "rt_slice_bytes";
            }
        } else if (arg[i]) {
            want(n->list[i]->line, k, arg[i] == K_WORDS ? list_of(K_TEXT) : arg[i] == K_COUNTS ? list_of(K_NUMBER) : arg[i], name);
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
        if (kind[k].table_of)                   /* names and values take turns */
            emit("\tshrq $1, %%rax\n");
    } else if (kind[k].sw) {                    /* the position's name */
        emit("\tleaq W_%s(%%rip), %%rcx\n\tmovq (%%rcx,%%rax,8), %%rax\n", kind[k].sw->name);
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
/* Work out what a routine is given, and call it: the one with the label U, or
   the one whose address is in the place AT. */
static void hand_over(Node *n, const int *arg_kind, char **arg, const char *u, int at_place)
{
    /* Work them all out first, then hand them over together: from then on
       held values belong to the routine being called. */
    int *p = need(n->n * sizeof(int));
    for (int i = 0; i < n->n; i++) {
        gen_wanted(n->list[i]->line, n->list[i], arg_kind[i], arg ? arg[i] : "What is given");
        p[i] = keep(arg_kind[i]);
    }
    for (int i = 0; i < n->n; i++) {
        take_back(p[i], "%rax");
        emit("\tpushq %%rax\n");
    }
    if (u)
        emit("\tcall u_%s\n", u);
    else
        emit("\tcall *%d(%%rbp)\n", offset(at_place));
    if (n->n)
        emit("\taddq $%d, %%rsp\n", 8 * n->n);
}

static void count_given(Node *n, const char *name, int wanted)
{
    if (n->n != wanted)
        reject(n->line, "%s takes %d value%s, but %d %s given", name, wanted,
               wanted == 1 ? "" : "s", n->n, n->n == 1 ? "was" : "were");
}

/* [] is of the kind that its place wants, when that is a list or a table. */
static void empty_is(Node *n, int k)
{
    if (n->what == N_EMPTY && n->num && (kind[k].list_of || kind[k].table_of))
        n->n = k;
}

/* A value where the kind is known. */
static void gen_wanted(int line, Node *n, int wanted, const char *where)
{
    empty_is(n, wanted);
    want(line, gen_value(n), wanted, where);
}

/* A call. Gives the kind of its answer, or K_NONE if it is a procedure. */
static int gen_call(Node *n)
{
    /* A value that is a procedure: one that is in a name, or anywhere else. */
    Node name = {.what = N_NAME, .line = n->line, .s = n->s}, *callee = n->a;
    if (n->s) {
        Local *v = find_local(n->s);
        Shared *x = v ? NULL : find_shared(n->s);
        Option *o = v || !here->is_module ? NULL : find_option(here->name, n->s);
        int k = v ? v->kind : o ? o->kind : x ? x->kind : 0;
        if (k && kind[k].routine && (v || !find_routine(n->s)))
            callee = &name;
    }
    if (callee) {
        int k = gen_value(callee);
        if (!kind[k].routine)
            reject(n->line, "Only a procedure or function can be called, but this is %s", kind[k].say);
        count_given(n, "This", kind[k].nargs);
        int p = keep(k);
        int answers = kind[k].answers;
        hand_over(n, kind[k].arg, NULL, NULL, p);
        let_go(p);
        return answers;
    }

    if (!strcmp(n->s, "SORTED"))
        return gen_sorted(n);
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
    count_given(n, n->s, r->nargs);
    hand_over(n, r->arg_kind, r->arg, r->name, 0);
    return r->answers;
}

/* a <sign> b */
static int gen_binary(Node *n)
{
    char *s = n->s;
    int ka = gen_value(n->a), a = keep(ka);
    empty_is(n->b, ka);
    int kb = gen_value(n->b);

    if (!strcmp(s, "IN")) {                     /* value 'IN' list, name 'IN' table */
        if (!kind[kb].list_of && !kind[kb].table_of)
            reject(n->line, "'IN' looks in a list or a table, but this is %s", kind[kb].say);
        want(n->line, ka, kind[kb].list_of ? kind[kb].list_of : K_TEXT, "What 'IN' looks for");
        int b = keep(kb);
        note(n->line);
        emit("\tmovq %d(%%rbp), %%rcx\n\tmovl $%d, %%edx\n\tcall %s\n", offset(a), how_compared(ka),
             kind[kb].list_of ? "rt_in_list" : "rt_in_table");
        let_go(b);
        let_go(a);
        return K_TRUTH;
    }
    if (ka != kb)
        reject(n->line, "%s can't join %s and %s", s, kind[ka].say, kind[kb].say);

    int text = ka == K_TEXT || ka == K_BYTES, same = !strcmp(s, "=") || !strcmp(s, "<>");
    if (is_held(ka) && (same || (*s == '+' && (text || kind[ka].list_of)) || (text && strchr("<>", *s)))) {
        int b = keep(kb);
        note(n->line);
        emit("\tmovq %%rax, %%rcx\n\tmovq %d(%%rbp), %%rax\n", offset(a));
        if (*s == '+')
            emit("\tcall %s\n", text ? "rt_join" : "rt_join_lists");
        else if (same)
            emit("\tcall %s\n%s", text ? "rt_same" : "rt_equal", *s == '=' ? "" : "\txorq $1, %rax\n");
        else
            emit("\tcall rt_compare\n\t%s %%al\n\tmovzbl %%al, %%eax\n",
                 !strcmp(s, "<") ? "setl" : !strcmp(s, ">") ? "setg" : !strcmp(s, "<=") ? "setle" : "setge");
        let_go(b);
        let_go(a);
        return *s == '+' ? ka : K_TRUTH;
    }
    if (is_held(ka))
        reject(n->line, "%s works on numbers, but this is %s", s, kind[ka].say);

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
        if (n->what == N_NAME && named_routine(n)) {
            Routine *r = named_routine(n);
            emit("\tleaq u_%s(%%rip), %%rax\n", r->name);
            return routine_kind(r->is_function ? 2 : 1, r->arg_kind, r->nargs, r->answers);
        }
        Switch *w = named_position(n, &l);
        if (w) {
            emit("\tmovq $%d, %%rax\n", l);
            return w->kind;
        }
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
            reject(n->line, "%s is a procedure, so it gives no answer", n->s ? n->s : "This");
        return k;
    case N_CASE:
        gen_case(n, &k);
        return k;
    case N_TABLE:
        return gen_table(n);
    case N_MAKE:
        return gen_make(n);
    case N_LIST:
        return gen_list(n);
    case N_EMPTY:
        if (n->num && !n->n)
            reject(n->line, "An empty list needs its kind, like 'LIST' 'OF' 'TEXT'");
        k = n->num ? n->n : find_kind(&n->of);
        note(n->line);
        shape_of(k, "%rcx");
        emit("\txorl %%eax, %%eax\n\tcall rt_new_list\n");
        return k;
    case N_NOT:
        gen_wanted(n->line, n->a, K_TRUTH, "What follows 'NOT'");
        emit("\txorq $1, %%rax\n");
        return K_TRUTH;
    case N_NEGATE:
        gen_wanted(n->line, n->a, K_NUMBER, "What follows -");
        emit("\tnegq %%rax\n");
        refuse_unless("jno", "rt_overflow", n->line);
        return K_NUMBER;
    case N_AND:
    case N_OR:                          /* stop as soon as the answer is known */
        l = nlabel++;
        gen_wanted(n->line, n->a, K_TRUTH, "What is joined by 'AND' or 'OR'");
        emit("\ttestq %%rax, %%rax\n\t%s L%d\n", n->what == N_AND ? "je" : "jne", l);
        gen_wanted(n->line, n->b, K_TRUTH, "What is joined by 'AND' or 'OR'");
        emit("L%d:\n", l);
        return K_TRUTH;
    case N_BINARY:
        return gen_binary(n);
    case N_CHOICE:
        l = nlabel;
        nlabel += 2;
        gen_wanted(n->line, n->a, K_TRUTH, "What follows 'IF'");
        emit("\ttestq %%rax, %%rax\n\tje L%d\n", l);
        k = gen_value(n->b);
        empty_is(n->c, k);
        emit("\tjmp L%d\nL%d:\n", l + 1, l);
        if (gen_value(n->c) != k)
            reject(n->line, "Both sides of a choice must be the same kind");
        emit("L%d:\n", l + 1);
        return k;
    }
    if (n->what == N_READY)
        reject(n->line, "Only init knows whether a service is ready, so this belongs in a 'RULE', 'WHEN' or 'WHILE' of a 'SYSTEM'");
    trouble("internal: value %d", n->what);
    return 0;
}

static int gen_statement(Node *n);

/* Is value B in a 'CASE' certain to be the same as A? Then it is a mistake. */
static int surely_same(Node *a, Node *b)
{
    int i, j;
    if (a->what != b->what)
        return 0;
    if (a->what == N_NUMBER || a->what == N_TRUTH)
        return a->num == b->num;
    if (a->what == N_TEXT)
        return a->len == b->len && !memcmp(a->s, b->s, a->len);
    return a->what == N_FIELD && named_position(a, &i) && named_position(b, &j) && i == j;
}

/* 'CASE', as a statement, or as a value if WORTH is given: that is where its kind
   goes. Gives 1 if nothing after it can be reached. */
static int gen_case(Node *n, int *worth)
{
    int k = gen_value(n->a), p = keep(k), end = nlabel++, all_end = 1, seen = nlocal;
    int others = !n->list[n->n - 1]->n;         /* is there an 'OTHERWISE'? */
    char **missing = NULL;                      /* the positions left over */
    int nmissing = 0, limited = kind[k].sw || k == K_TRUTH;

    for (int i = 0; i < n->n; i++)              /* nothing twice */
        for (int v = 0; v < n->list[i]->n; v++)
            for (int j = 0; j <= i; j++)
                for (int w = 0; w < (j == i ? v : n->list[j]->n); w++)
                    if (surely_same(n->list[j]->list[w], n->list[i]->list[v]))
                        reject(n->list[i]->list[v]->line, "This is dealt with already, on line %d",
                               n->list[j]->list[w]->line);
    if (limited) {
        int of = kind[k].sw ? kind[k].sw->npositions : 2;
        missing = need(of * sizeof *missing);
        for (int q = 0; q < of; q++) {
            int there = 0, which;
            for (int i = 0; i < n->n; i++)
                for (int v = 0; v < n->list[i]->n; v++) {
                    Node *x = n->list[i]->list[v];
                    there |= kind[k].sw ? named_position(x, &which) && which == q : x->what == N_TRUTH && x->num == q;
                }
            if (!there)
                missing[nmissing++] = kind[k].sw ? kind[k].sw->position[q] : q ? "'TRUE'" : "'FALSE'";
        }
        if (others && !nmissing)
            reject(n->list[n->n - 1]->line, "Everything is dealt with already, so this 'OTHERWISE' can never be reached");
        if (!others && nmissing)
            reject(n->line, "This 'CASE' doesn't say what to do for %s", listed(missing, nmissing));
    }
    if (worth && !others && !limited)
        reject(n->line, "This 'CASE' has to give a value whatever happens, so it needs an 'OTHERWISE'");

    for (int i = 0; i < n->n; i++) {
        Node *arm = n->list[i];
        int found = nlabel++, next = nlabel++;
        for (int v = 0; v < arm->n; v++) {
            gen_wanted(arm->list[v]->line, arm->list[v], k, "What follows 'OF'");
            if (is_held(k)) {
                int q = keep(k);
                note(arm->list[v]->line);
                emit("\tmovq %%rax, %%rcx\n\tmovq %d(%%rbp), %%rax\n\tcall rt_equal\n", offset(p));
                let_go(q);
                emit("\ttestl %%eax, %%eax\n\tjne L%d\n", found);
            } else {
                emit("\tcmpq %d(%%rbp), %%rax\n\tje L%d\n", offset(p), found);
            }
        }
        if (arm->n)
            emit("\tjmp L%d\n", next);
        emit("L%d:\n", found);
        if (is_held(k))
            empty(p);                           /* it has done its work */
        if (worth) {
            int got = gen_value(arm->a);
            if (i && got != *worth)
                reject(arm->line, "Every value of a 'CASE' must be the same kind; this is %s, but the first is %s",
                       kind[got].say, kind[*worth].say);
            *worth = got;
        } else {
            int ended = gen_statement(arm->a);
            if (!ended)
                forget(seen);
            nlocal = seen;
            all_end &= ended;
        }
        emit("\tjmp L%d\nL%d:\n", end, next);
    }
    if (is_held(k))                             /* none of them */
        empty(p);
    emit("L%d:\n", end);
    give_up(p);
    return all_end && (others || limited);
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
    gen_wanted(n->a->line, n->a, K_TEXT, "A file's name");
    int name = keep(K_TEXT);
    gen_wanted(n->b->line, n->b, K_TEXT, "What a file holds");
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
    if (n->what == N_READY)
        return 1;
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
    if (n->what == N_READY) {
        add_piece(words("READY:%s", n->s), -1, 0);
        return K_TRUTH;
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

/* Tell some of the pieces as one part of the line, beginning with MARK. */
static void tell_some(int first, int end, const char *mark)
{
    emit("\tleaq %s(%%rip), %%rax\n\tcall rt_tell_part\n", mark);
    for (int i = first; i < end; i++) {
        if (piece[i].text)
            emit("\tleaq T%d(%%rip), %%rax\n\tcall rt_tell\n",
                 text_literal(piece[i].text, strlen(piece[i].text)));
        else
            emit("\tmovq %d(%%rbp), %%rax\n\tcall %s\n", offset(piece[i].place),
                 piece[i].kind == K_TRUTH ? "rt_tell_truth" : "rt_tell_number");
        emit("\tleaq rt_space(%%rip), %%rax\n\tcall rt_tell\n");
    }
}

/* End the line, and forget the pieces. */
static void end_pieces(void)
{
    emit("\tleaq rt_newline(%%rip), %%rax\n\tcall rt_tell\n");
    for (int i = npiece - 1; i >= 0; i--)
        if (!piece[i].text)
            let_go(piece[i].place);
    npiece = 0;
}

static void tell_pieces(void)
{
    tell_some(0, npiece, "rt_empty");
    end_pieces();
}

static Fact **fact_order;       /* with those a rule needs before it          */
static int nfact_order;

/* Mark in USES every fact and rule that N mentions, or that anything it calls
   does. SEEN marks the routines looked through. A value in a routine that
   happens to share a fact's name counts too; that can only do more work. */
static void look_for_facts(Node *n, char *uses, char *seen)
{
    if (!n)
        return;
    if (n->what == N_NAME || n->what == N_CALL || n->what == N_CHANGED) {
        Fact *f = n->s ? find_fact(n->s) : NULL;
        Routine *r = n->s && !f ? find_routine(n->s) : NULL;
        if (f)
            uses[f - fact] = 1;
        if (r && !seen[r - routine]) {
            seen[r - routine] = 1;
            look_for_facts(r->body, uses, seen);
        }
    }
    look_for_facts(n->a, uses, seen);
    look_for_facts(n->b, uses, seen);
    look_for_facts(n->c, uses, seen);
    for (int i = 0; i < n->n; i++)
        look_for_facts(n->list[i], uses, seen);
}

static char *facts_in(Node *n)
{
    char *uses = need(nfact + 1);
    look_for_facts(n, uses, need(nroutine + 1));
    return uses;
}

static void order_fact(Fact *f);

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
    char *uses = facts_in(f->value);
    for (int i = 0; i < nfact; i++)
        if (uses[i])
            order_fact(&fact[i]);
    nfollowing--;
    f->visited = 2;
    fact_order[nfact_order++] = f;
}

static void open_frame(const char *name);
static void close_frame(const char *name);
static void gen_routine(Routine *r);
static void gen_when(Node *n);
static void gen_fact_put(Fact *f, int line);
static void fact_touched(Fact *f, int line);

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
        if (f->first && has_fact(f->first))
            reject(f->line, "What a fact begins as can't depend on another fact");
        f->kind = f->value ? watch_value(f->value) : f->first ? watch_value(f->first) : find_kind(&f->of);
        if (f->kind != K_TRUTH && f->kind != K_NUMBER)
            reject(f->line, "A fact is a truth or a number, but %s is %s", f->name, kind[f->kind].say);
        note(f->line);
        int name = text_literal(f->name, strlen(f->name));
        int sort = f->kind == K_TRUTH ? text_literal("truth", 5) : text_literal("number", 6);
        emit("\tleaq %s(%%rip), %%rax\n\tcall rt_tell_where\n"
             "\tleaq T%d(%%rip), %%rax\n\tcall rt_tell\n"
             "\tleaq T%d(%%rip), %%rax\n\tcall rt_tell_part\n",
             f->value ? "rt_rule_is" : "rt_fact_is", name, sort);
        tell_pieces();
    }
    emit("\tcall rt_leave\n\tleave\n\tret\n");
    close_frame("telling");
}

/* ---- Facts and events that a program keeps itself ----

   A fact or rule F has three numbers at F_F: its value, whether it has been
   made, and whether it has changed since the events last looked. An event has
   two: whether its truth held last time, and whether it is about to act.

   Whatever changes a fact then calls u_settling, which goes round until nothing
   more changes: first every rule that depends on something that did, then every
   event, and only then what the events do. */

/* Put the value in %rax into a fact or rule, and mark it if that is a change. */
static void gen_fact_put(Fact *f, int line)
{
    int p = keep(f->kind), l = nlabel;
    nlabel += 2;
    emit("\tcmpq $0, F_%s+8(%%rip)\n\tje L%d\n", f->name, l);
    if (is_held(f->kind)) {
        note(line);
        emit("\tmovq F_%s(%%rip), %%rax\n\tmovq %d(%%rbp), %%rcx\n\tcall rt_equal\n"
             "\ttestl %%eax, %%eax\n\tjne L%d\n", f->name, offset(p), l + 1);
    } else {
        emit("\tmovq F_%s(%%rip), %%rax\n\tcmpq %d(%%rbp), %%rax\n\tje L%d\n", f->name, offset(p), l + 1);
    }
    emit("L%d:\tmovq %d(%%rbp), %%rax\n", l, offset(p));
    if (is_held(f->kind))
        emit("\tmovq $0, %d(%%rbp)\n\tleaq F_%s(%%rip), %%rcx\n\tcall rt_put\n", offset(p), f->name);
    else
        emit("\tmovq %%rax, F_%s(%%rip)\n", f->name);
    emit("\tmovq $1, F_%s+8(%%rip)\n\tmovq $1, F_%s+16(%%rip)\nL%d:\n", f->name, f->name, l + 1);
    let_go(p);
}

/* Part of what fact F holds was changed in place. F may be NULL. */
static void fact_touched(Fact *f, int line)
{
    if (!f)
        return;
    note(line);
    emit("\tmovq $1, F_%s+16(%%rip)\n\tcall u_settling\n", f->name);
}

/* Leave in %rax whether anything that N depends on has changed. */
static void emit_changed(Node *n)
{
    char *uses = facts_in(n);
    emit("\txorl %%eax, %%eax\n");
    for (int i = 0; i < nfact; i++)
        if (uses[i])
            emit("\torq F_%s+16(%%rip), %%rax\n", fact[i].name);
}

static void gen_settling(void)
{
    static Routine settling = {.name = "settling"};
    Routine *action = need((nevent + 1) * sizeof *action);

    for (int i = 0; i < nfact; i++) {
        src = fact[i].src;
        if (find_shared(fact[i].name))
            reject(fact[i].line, "%s is already defined", fact[i].name);
    }
    here = &settling;
    nlocal = nplace = nspare = nguard = 0;
    open_frame("settling");
    fact_order = need((nfact + 1) * sizeof *fact_order);
    for (int i = 0; i < nfact; i++)
        order_fact(&fact[i]);

    /* If this is already at work further down the stack, it will go round again:
       it has only to be told. */
    int rounds = new_place(0), again = nlabel++;
    emit("\tmovq rt_settling(%%rip), %%rax\n\tcmpq %%rsp, %%rax\n\tjbe 1f\n"
         "\tmovq $1, rt_again(%%rip)\n\tcall rt_leave\n\tleave\n\tret\n"
         "1:\tmovq %%rsp, rt_settling(%%rip)\nL%d:\tincq %d(%%rbp)\n\tcmpq $1000, %d(%%rbp)\n",
         again, offset(rounds), offset(rounds));
    settling.src = src = all[0];
    emit("\tjle 1f\n\tleaq rt_restless(%%rip), %%rax\n\tjmp rt_refuse\n1:\n");    /* by the last event */
    emit("\tmovq $0, rt_again(%%rip)\n");

    for (int i = 0; i < nfact_order; i++) {
        Fact *f = fact_order[i];
        if (!f->value)
            continue;
        int l = nlabel;
        nlabel += 2;
        settling.src = src = f->src;
        settling.line = f->line;
        emit("\tcmpq $0, F_%s+8(%%rip)\n\tje L%d\n", f->name, l);
        emit_changed(f->value);
        emit("\ttestq %%rax, %%rax\n\tje L%d\nL%d:\n", l + 1, l);
        f->kind = gen_value(f->value);
        gen_fact_put(f, f->line);
        emit("L%d:\n", l + 1);
    }
    for (int i = 0; i < nevent; i++) {
        Node *n = event[i];
        int l = nlabel++;
        settling.src = src = event_src[i];
        settling.line = n->line;
        if (n->a->what == N_CHANGED) {          /* not when it is first made */
            Fact *f = find_fact(n->a->s);
            if (!f)
                reject(n->line, "%s is not a fact or a rule", n->a->s);
            emit("\tmovq F_%s+16(%%rip), %%rax\n\tandq rt_begun(%%rip), %%rax\n\tje L%d\n"
                 "\tmovq $1, E_%d+8(%%rip)\nL%d:\n", f->name, l, i, l);
            continue;
        }
        emit("\tcmpq $0, rt_begun(%%rip)\n\tje 1f\n");
        emit_changed(n->a);
        emit("\ttestq %%rax, %%rax\n\tje L%d\n1:\n", l);
        gen_wanted(n->line, n->a, K_TRUTH, "What follows 'WHEN'");
        if (!memchr(facts_in(n->a), 1, nfact + 1))
            reject(n->line, "This depends on no fact, so it can never become true");
        emit("\txchgq %%rax, E_%d(%%rip)\n\ttestq %%rax, %%rax\n\tjne L%d\n"
             "\tmovq E_%d(%%rip), %%rax\n\torq %%rax, E_%d+8(%%rip)\nL%d:\n", i, l, i, i, l);
    }
    emit("\tmovq $1, rt_begun(%%rip)\n");
    for (int i = 0; i < nfact; i++)
        emit("\tmovq $0, F_%s+16(%%rip)\n", fact[i].name);
    for (int i = 0; i < nevent; i++) {
        int l = nlabel++;
        src = event_src[i];
        note(event[i]->line);
        emit("\tcmpq $0, E_%d+8(%%rip)\n\tje L%d\n\tmovq $0, E_%d+8(%%rip)\n\tcall u_when_%d\nL%d:\n", i, l, i, i, l);
    }
    emit("\tcmpq $0, rt_again(%%rip)\n\tjne L%d\n\tmovq $0, rt_settling(%%rip)\n"
         "\tcall rt_leave\n\tleave\n\tret\n", again);
    close_frame("settling");

    for (int i = 0; i < nevent; i++) {          /* what each event does */
        action[i] = (Routine){.name = words("when_%d", i), .src = event_src[i], .line = event[i]->line,
                              .body = event[i]->b};
        gen_routine(&action[i]);
    }
    emit("\t.bss\n\t.balign 8\n");
    for (int i = 0; i < nevent; i++)
        emit("E_%d:\t.skip 16\n", i);
    emit("\t.text\n");
}

/* 'WHEN' truth 'RUN' word, word: tells init. A word can depend on facts, and is
   then worked out at the moment it is needed. */
static void gen_when(Node *n)
{
    int *from = need(n->n * sizeof *from), *to = need(n->n * sizeof *to);
    int *p = need(n->n * sizeof *p), *k = need(n->n * sizeof *k), truth;

    needs_system(n, "WHEN");
    if (n->a->what == N_CHANGED) {
        if (!find_fact(n->a->s))
            reject(n->line, "%s is not a fact or a rule", n->a->s);
        add_piece("CHANGED", -1, 0);
        add_piece(n->a->s, -1, 0);
    } else {
        if (!has_fact(n->a))
            reject(n->line, "This depends on no fact, so it can never become true");
        want(n->a->line, watch_value(n->a), K_TRUTH, "What follows 'WHEN'");
    }
    truth = npiece;
    for (int i = 0; i < n->n; i++) {
        from[i] = npiece;
        p[i] = -1;
        if (has_fact(n->list[i])) {
            watch_value(n->list[i]);
        } else {
            k[i] = gen_value(n->list[i]);
            if (k[i] != K_TEXT && kind[k[i]].list_of != K_TEXT)
                reject(n->list[i]->line, "'RUN' takes text or a list of text, but this is %s", kind[k[i]].say);
            p[i] = keep(k[i]);
        }
        to[i] = npiece;
    }
    note(n->line);
    emit("\tleaq rt_when_is(%%rip), %%rax\n\tcall rt_tell_where\n"
         "\tincq rt_whens(%%rip)\n\tmovq rt_whens(%%rip), %%rax\n\tcall rt_tell_number\n");
    tell_some(0, truth, "rt_empty");
    for (int i = 0; i < n->n; i++)
        if (p[i] < 0)
            tell_some(from[i], to[i], "rt_worked_out");
        else
            emit("\tmovq %d(%%rbp), %%rax\n\tcall %s\n", offset(p[i]),
                 k[i] == K_TEXT ? "rt_tell_part" : "rt_tell_parts");
    end_pieces();
    for (int i = n->n - 1; i >= 0; i--)
        if (p[i] >= 0)
            let_go(p[i]);
}

/* 'SERVICE': its name, the unit it is from, and the words that run it. All are
   worked out first, so that nothing can interrupt the line that tells them. */
static void gen_service(Node *n)
{
    int from = -1, *p = need(n->n * sizeof *p), *k = need(n->n * sizeof *k);

    needs_system(n, "SERVICE");
    if (n->a) {
        settle_unit(n->a);
        gen_wanted(n->a->line, n->a, K_TEXT, "The unit a service is from");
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

    /* How it runs has a line of its own too, if there is anything to say: pairs of
       a word and what goes with it. */
    int nhow = 0, *hp = NULL, *hk = NULL;
    const char **hw = NULL;
    for (Node *c = n->c; c; c = c->c) {
        for (int i = 0; i < (c->n ? c->n : 1); i++) {
            hp = realloc(hp, (nhow + 1) * sizeof *hp);
            hk = realloc(hk, (nhow + 1) * sizeof *hk);
            hw = realloc(hw, (nhow + 1) * sizeof *hw);
            if (!hp || !hk || !hw)
                trouble("out of memory");
            hw[nhow] = c->s;
            hk[nhow] = -1;
            if (c->num) {               /* 'EVERY': as so many seconds */
                gen_wanted(c->line, c->list[0], K_NUMBER, "What follows 'EVERY'");
                emit("\timulq $%lld, %%rax\n\tcall rt_number_text\n", (long long)c->num);
                hk[nhow] = K_TEXT;
            } else if (c->n) {
                hk[nhow] = gen_value(c->list[i]);
                if (hk[nhow] != K_TEXT && (strcmp(c->s, "WITH") || kind[hk[nhow]].list_of != K_TEXT))
                    reject(c->line, "'%s' takes text, but this is %s", c->s, kind[hk[nhow]].say);
            }
            hp[nhow] = hk[nhow] < 0 ? -1 : keep(hk[nhow]);
            nhow++;
        }
    }
    if (nhow) {
        note(n->line);
        emit("\tleaq rt_how_is(%%rip), %%rax\n\tcall rt_tell_where\n"
             "\tleaq T%d(%%rip), %%rax\n\tcall rt_tell_safely\n", text_literal(n->s, n->len));
    }
    for (int i = 0; i < nhow; i++) {
        /* A list is several of the same: a word, and then each part. */
        emit("\tleaq T%d(%%rip), %%rax\n\tcall rt_tell_part\n", text_literal(hw[i], strlen(hw[i])));
        if (hk[i] < 0)
            emit("\tleaq rt_empty(%%rip), %%rax\n\tcall rt_tell_part\n");
        else if (hk[i] == K_TEXT)
            emit("\tmovq %d(%%rbp), %%rax\n\tcall rt_tell_part\n", offset(hp[i]));
        else
            emit("\tleaq T%d(%%rip), %%rcx\n\tmovq %d(%%rbp), %%rax\n\tcall rt_tell_pairs\n",
                 text_literal(hw[i], strlen(hw[i])), offset(hp[i]));
    }
    if (nhow)
        emit("\tleaq rt_newline(%%rip), %%rax\n\tcall rt_tell\n");
    for (int i = nhow - 1; i >= 0; i--)
        if (hp[i] >= 0)
            let_go(hp[i]);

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

/* Text that grows at its end:   PLACE := PLACE + a + b;   Everything that is added
   is worked out first, and then put after what is there, which is only moved when
   it has no more room. Gives 0, having done nothing, if N is something else. */
static int gen_growing(Node *n, Path *path)
{
    int k = path->kind, many = 0, at[64];
    Node *sum = n->b, *added[64];

    if (path->n || path->fact || path->shared || path->option || (k != K_TEXT && k != K_BYTES))
        return 0;
    for (; sum->what == N_BINARY && !strcmp(sum->s, "+") && many < 64; sum = sum->a)
        added[many++] = sum;
    if (!many || sum->what != N_NAME || strcmp(sum->s, n->a->s))
        return 0;
    for (int i = many - 1; i >= 0; i--) {
        int kb = gen_value(added[i]->b);
        if (kb != k)
            reject(added[i]->line, "+ can't join %s and %s", kind[k].say, kind[kb].say);
        at[i] = keep(kb);
    }
    for (int i = many - 1; i >= 0; i--) {
        note(added[i]->line);
        emit("\tleaq %d(%%rbp), %%rax\n\tmovq %d(%%rbp), %%rcx\n\tcall rt_grow\n", offset(path->root), offset(at[i]));
        let_go(at[i]);
    }
    return 1;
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
            gen_wanted(n->line, n->b, o->kind, o->full);
            note(n->line);
            emit("\tleaq O_%s(%%rip), %%rcx\n\tmovl $%d, %%edx\n\tcall %s\n", o->full,
                 how_compared(o->kind), n->num ? "rt_option_override" : "rt_option_set");
            return 0;
        }
        if (n->num)
            reject(n->line, "'OVERRIDE' is only for the options of a module");
        path = start_path(n->a, 1);
        if (gen_growing(n, path))
            return 0;
        gen_wanted(n->line, n->b, path->kind, "What is put here");
        if (path->fact && !path->n) {
            gen_fact_put(path->fact, n->line);
            emit("\tcall u_settling\n");
            return 0;
        }
        if (!path->n) {
            set_place(path->root);
            return 0;
        }
        p = keep(path->kind);
        finish_path(path, 2);
        emit("\tmovq %%rax, %%rcx\n");
        take_back(p, "%rax");
        emit(is_held(path->kind) ? "\tcall rt_put\n" : "\tmovq %%rax, (%%rcx)\n");
        fact_touched(path->fact, n->line);
        return 0;

    case N_TAKE:                        /* 'TAKE' place 'FROM' list */
        if ((o = named_option(n->a)))
            reject(n->line, "%s is an option, so nothing can be taken out of it", o->full);
        path = start_path(n->a, 1);
        if (!kind[path->kind].list_of && !kind[path->kind].table_of)
            reject(n->line, "'TAKE' takes something out of a list or a table, but this is %s", kind[path->kind].say);
        k = kind[path->kind].list_of ? K_NUMBER : K_TEXT;
        gen_wanted(n->line, n->b, k, k == K_TEXT ? "The name to take out of a table" : "The place to take out of a list");
        p = keep(k);
        finish_path(path, 1);
        note(n->line);
        emit("\tmovq %d(%%rbp), %%rcx\n\tcall %s\n", offset(p), k == K_TEXT ? "rt_take_name" : "rt_take_item");
        let_go(p);
        fact_touched(path->fact, n->line);
        return 0;

    case N_CASE:
        return gen_case(n, NULL);

    case N_WHEN:
        gen_when(n);
        return 0;

    case N_ADD:                         /* 'ADD' value 'TO' list */
        if ((o = named_option(n->a))) {
            if (!kind[o->kind].list_of)
                reject(n->line, "'ADD' puts something in a list, but %s is %s", o->full, kind[o->kind].say);
            k = kind[o->kind].list_of;
            gen_wanted(n->line, n->b, k, "What is added");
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
        gen_wanted(n->line, n->b, k, "What is added");
        p = keep(k);
        finish_path(path, 1);
        note(n->line);
        emit("\tleaq %d(%%rbp), %%rcx\n\tcall rt_add\n", offset(p));
        take_back(p, "%rax");           /* the list holds it now */
        fact_touched(path->fact, n->line);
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
            reject(n->line, "The answer from %s is not used", n->a->s ? n->a->s : "this");
        return 0;

    case N_IF:
        l = nlabel;
        nlabel += 2;
        gen_wanted(n->line, n->a, K_TRUTH, "What follows 'IF'");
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
        gen_wanted(n->line, n->a, K_TRUTH, "What follows 'WHILE'");
        emit("\ttestq %%rax, %%rax\n\tje L%d\n", l + 1);
        if (!gen_statement(n->b)) forget(seen);
        nlocal = seen;
        emit("\tjmp L%d\nL%d:\n", l, l + 1);
        return 0;

    case N_FOR:                         /* both ends are worked out once */
        l = nlabel;
        nlabel += 2;
        gen_wanted(n->line, n->a, K_NUMBER, "Where 'FOR' starts");
        a = keep(K_NUMBER);
        gen_wanted(n->line, n->b, K_NUMBER, "Where 'FOR' stops");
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
        if (!kind[k].list_of && !kind[k].table_of)
            reject(n->line, "'EACH' goes through a list or a table, but this is %s", kind[k].say);
        a = new_place(1);
        q = new_place(0);
        set_place(a);
        b = kind[k].table_of ? 2 : 1;   /* in a table, a name every second place */
        k = kind[k].table_of ? K_TEXT : kind[k].list_of;
        p = new_local(n->s, k, 1, n->line);
        emit("\tmovq $0, %d(%%rbp)\nL%d:\n"
             "\tmovq %d(%%rbp), %%rcx\n\tmovq %d(%%rbp), %%rdx\n"
             "\tcmpq (%%rcx), %%rdx\n\tjge L%d\n"
             "\tmovq 16(%%rcx,%%rdx,8), %%rax\n\taddq $%d, %d(%%rbp)\n",
             offset(q), l, offset(a), offset(q), l + 1, b, offset(q));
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
        gen_wanted(n->line, n->a, here->answers, "The answer");
        /* fall through */
    case N_LEAVE:
        if (n->what == N_LEAVE && here->answers)
            reject(n->line, "A 'FUNCTION' has to give an 'ANSWER'");
        if (n->what == N_LEAVE && (here < routine || here >= routine + nroutine || here->is_system || here->is_module))
            reject(n->line, "Only a 'PROCEDURE' or a 'PROGRAM' can be left");
        if (nguard)                     /* leave every open 'ATTEMPT' */
            emit("\tmovq %d(%%rbp), %%rcx\n\tmovq %%rcx, rt_guard(%%rip)\n", guard[0]);
        emit("\tcall rt_leave\n\tleave\n\tret\n");
        return 1;

    case N_REFUSE:
        gen_wanted(n->line, n->a, K_TEXT, "The reason");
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
    for (int i = 0; i < nfact && live; i++) {
        Fact *f = &fact[i];
        making.src = src = f->src;
        making.line = f->line;
        if (f->value)
            continue;
        if (f->first) {
            f->kind = gen_value(f->first);
        } else {
            f->kind = find_kind(&f->of);
            if (is_held(f->kind) && f->kind != K_TEXT && f->kind != K_BYTES)
                reject(f->line, "%s is %s, so it needs a first value, after :=", f->name, kind[f->kind].say);
            if (kind[f->kind].routine || kind[f->kind].sw)
                reject(f->line, "%s is %s, so it needs a first value, after :=", f->name, kind[f->kind].say);
            emit(is_held(f->kind) ? "\tleaq rt_empty(%%rip), %%rax\n" : "\txorl %%eax, %%eax\n");
        }
        emit("\tmovq %%rax, F_%s(%%rip)\n\tmovq $1, F_%s+8(%%rip)\n", f->name, f->name);
    }
    emit("\tcall rt_leave\n\tleave\n\tret\n");
    close_frame("making");
    emit("\t.bss\n\t.balign 8\n");
    for (int i = 0; i < nfact; i++)
        emit("F_%s:\t.skip 24\n", fact[i].name);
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
    if ((n->what == N_CALL || n->what == N_NAME) && n->s) {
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

/* ---- C ----

   For each thing declared 'EXTERNAL' there are two parts. The first is in C, and
   written to `glue`: a function that takes and gives plain numbers, and does what
   the 'AS' says. C's own compiler then checks that against C's own headers. The
   second is a routine like any other, which hands over what it was given. */

static FILE *glue;
static char *glue_text;

/* Is this a kind that C can be given, or can give? */
static int fits_c(int k, int giving)
{
    if (k == K_TRUTH || k == K_NUMBER || k == K_TEXT || k == K_BYTES || kind[k].handle)
        return 1;
    return kind[k].sw || (!giving && kind[k].routine);
}

static void gen_external(Routine *r)
{
    static const char *reg[] = {"%rdi", "%rsi", "%rdx", "%rcx", "%r8", "%r9"};
    int bare = isalpha((unsigned char)*r->c) || *r->c == '_', used = 0;
    const char *none = r->answers == K_BYTES ? "(struct l66_bytes){0, 0}" : "0";
    const char *base = strrchr(r->src->name, '/');

    here = r;
    src = r->src;
    nlocal = nplace = nspare = nguard = 0;
    for (int i = 0; r->c[i]; i++)
        bare &= isalnum((unsigned char)r->c[i]) || r->c[i] == '_';

    /* In C. */
    fprintf(glue, "#line %d \"%s\"\n%s x_%s(", r->line, base ? base + 1 : r->src->name,
            r->answers == K_BYTES ? "struct l66_bytes" : "long", r->name);
    for (int i = 0; i < r->nargs; i++) {
        int k = r->arg_kind[i];
        const char *a = r->arg[i];
        if (!fits_c(k, 0))
            reject(r->line, "C can't be given %s", kind[k].say);
        for (int j = 0; kind[k].routine && j < kind[k].nargs; j++)
            if (is_held(kind[k].arg[j]))
                reject(r->line, "C can call %s only if it takes plain values, but this takes %s", a,
                       kind[kind[k].arg[j]].say);
        if (kind[k].routine && is_held(kind[k].answers))
            reject(r->line, "C can call %s only if its answer is a plain value", a);
        if (r->c_type[i] && k != K_NUMBER)
            reject(r->line, "Only a number can say what C wants, but %s is %s", a, kind[k].say);
        if (i)
            fputs(", ", glue);
        if (kind[k].handle)
            fprintf(glue, "%s *%s", kind[k].handle->c_type, a);
        else if (k == K_TEXT)
            fprintf(glue, "const char *%s", a);
        else if (k == K_BYTES)
            fprintf(glue, "const void *%s, long %s_length", a, a);
        else if (kind[k].routine)
            fprintf(glue, "void *%s", a);
        else
            fprintf(glue, r->c_type[i] ? "long %s_given" : "long %s", a);
    }
    fprintf(glue, "%s) {\n", r->nargs ? "" : "void");
    for (int i = 0; i < r->nargs; i++)          /* a number must fit */
        if (r->c_type[i])
            fprintf(glue, "%s %s = (%s)%s_given; if ((long)%s != %s_given) { l66_refuse(\"%s. Too big for C's %s\"); return %s; }\n",
                    r->c_type[i], r->arg[i], r->c_type[i], r->arg[i], r->arg[i], r->arg[i], r->arg[i], r->c_type[i], none);
    fprintf(glue, "#line %d\n", r->line);
    if (r->answers && !fits_c(r->answers, 1))
        reject(r->line, "C can't give %s", kind[r->answers].say);
    if (!r->answers)
        fputs("(void)(", glue);
    else if (kind[r->answers].handle)
        fprintf(glue, "%s *l66_answer = (", kind[r->answers].handle->c_type);
    else if (r->answers == K_TEXT)
        fputs("const char *l66_answer = (", glue);
    else if (r->answers == K_BYTES)
        fputs("struct l66_bytes l66_answer = (", glue);
    else
        fputs(r->answers == K_TRUTH ? "long l66_answer = (" : "long l66_answer = (long)(", glue);
    fputs(r->c, glue);
    if (bare) {
        fputs("(", glue);
        for (int i = 0; i < r->nargs; i++)
            fprintf(glue, r->arg_kind[i] == K_BYTES ? "%s%s, %s_length" : "%s%s", i ? ", " : "", r->arg[i], r->arg[i]);
        fputs(")", glue);
    }
    fprintf(glue, ")%s;\n", r->answers == K_TRUTH ? " ? 1 : 0" : "");
    if (r->answers && kind[r->answers].sw)      /* it has to be one of the positions */
        fprintf(glue, "if (l66_answer < 0 || l66_answer >= %d) { l66_refuse(\"%s. Gave a position that %s hasn't got\"); return 0; }\n",
                kind[r->answers].sw->npositions, r->name, kind[r->answers].sw->name);
    fprintf(glue, "return %s;\n}\n",
            r->answers == K_BYTES ? "l66_answer" : r->answers ? "(long)l66_answer" : "0");

    /* In assembly. Held values belong to this routine, so C only borrows them. */
    open_frame(r->name);
    for (int i = 0; i < r->nargs; i++) {
        int p = new_place(is_held(r->arg_kind[i]));
        emit("\tmovq %d(%%rbp), %%rax\n\tmovq %%rax, %d(%%rbp)\n", 16 + 8 * (r->nargs - 1 - i), offset(p));
        if (r->arg_kind[i] == K_TEXT)           /* C stops at a zero byte */
            emit("\tcall rt_name\n");
    }
    for (int i = 0; i < r->nargs; i++) {
        int k = r->arg_kind[i];
        if (used + (k == K_BYTES) >= 6)
            reject(r->line, "C can be given at most 6 values here, and bytes count as two");
        emit("\tmovq %d(%%rbp), %s\n", offset(i), reg[used]);
        if (k == K_BYTES)
            emit("\tmovq (%s), %s\n", reg[used], reg[used + 1]);
        if (is_held(k))
            emit("\taddq $8, %s\n", reg[used]);
        used += 1 + (k == K_BYTES);
    }
    emit("\tandq $-16, %%rsp\n\tcall x_%s\n\tcall rt_after_c\n", r->name);
    if (r->answers == K_TEXT || r->answers == K_BYTES || kind[r->answers].handle)
        emit("\tleaq T%d(%%rip), %%rcx\n\tcall %s\n", text_literal(r->name, strlen(r->name)),
             r->answers == K_TEXT ? "rt_text_given" : r->answers == K_BYTES ? "rt_bytes_given" : "rt_something");
    emit("\tcall rt_leave\n\tleave\n\tret\n");
    close_frame(r->name);
}

/* What every piece of C begins with. */
static void begin_glue(void)
{
    fputs("#define _GNU_SOURCE\n#include <stdbool.h>\n#include <stddef.h>\n#include <stdint.h>\n"
          "/* Call a procedure or function that LOGIC 66 handed over. */\n"
          "long l66_call(void *code, long count, const long *given);\n"
          "/* Refuse. This comes back: what called C refuses once C has finished. */\n"
          "void l66_refuse(const char *why);\n"
          "/* What a function that answers with bytes gives back. They are copied at once. */\n"
          "struct l66_bytes { const void *data; long length; };\n", glue);
    for (int i = 0; i < nswitches; i++) {       /* so that C can name positions too */
        fputs("enum {", glue);
        for (int j = 0; j < switches[i]->npositions; j++)
            fprintf(glue, " l66_%s_%s,", switches[i]->name, switches[i]->position[j]);
        fputs(" };\n", glue);
    }
    for (int i = 0; i < nheader; i++)           /* our own, or one of a library's */
        fprintf(glue, "#line %d \"%s\"\n#include \"%s\"\n", header[i].line,
                strrchr(header[i].src->name, '/') ? strrchr(header[i].src->name, '/') + 1 : header[i].src->name,
                header[i].name);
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
        if (live)
            emit("\tcall u_settling\n");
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
    live = 1;                   /* unless there is a system or a module */
    for (int i = 0; i < nroutine; i++)
        if (routine[i].is_system || routine[i].is_module)
            live = 0;
    if (!live && nevent) {
        src = event_src[0];
        reject(event[0]->line, "'WHEN' ... 'DO' is for a 'PROGRAM'. In a system, put 'WHEN' ... 'RUN' inside it");
    }
    gen_shared();
    if (live)
        gen_settling();
    else
        gen_telling();
    char *text;
    size_t size;
    if (!(glue = open_memstream(&text, &size)))
        trouble("out of memory");
    begin_glue();
    for (int i = 0; i < nroutine; i++) {
        if (routine[i].is_external) {
            gen_external(&routine[i]);
            continue;
        }
        gen_routine(&routine[i]);
        if (routine[i].is_program) {
            emit("\t.set rt_main, u_%s\n", routine[i].name);
            program = 1 + routine[i].is_system;
        }
    }
    fclose(glue);
    glue_text = text;
    if (!program)
        return;                 /* fine for check; build refuses it */
    if (program == 2 && with_c)
        trouble("a 'SYSTEM' only describes, so it can't use anything 'EXTERNAL'");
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

    /* The name of each position of each switch, for TEXT_OF. */
    for (int i = 0; i < nswitches; i++) {
        int *l = need(switches[i]->npositions * sizeof(int));
        for (int q = 0; q < switches[i]->npositions; q++)
            l[q] = text_literal(switches[i]->position[q], strlen(switches[i]->position[q]));
        emit("\t.section .rodata\n\t.balign 8\nW_%s:\n", switches[i]->name);
        for (int q = 0; q < switches[i]->npositions; q++)
            emit("\t.quad T%d\n", l[q]);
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

/* What a program prints, cut up at every space, onto the end of LIST. Gives 0 if
   the program failed. */
static int words_from(char **argv, char ***list, int *n)
{
    int end[2], status;
    char *said = NULL;
    size_t size = 0;
    pid_t pid;

    if (pipe(end) || (pid = fork()) < 0)
        trouble("could not start %s: %s", argv[0], strerror(errno));
    if (pid == 0) {
        dup2(end[1], 1);
        close(end[0]);
        close(end[1]);
        execvp(argv[0], argv);
        fprintf(stderr, "l66: could not start %s: %s\n", argv[0], strerror(errno));
        _exit(127);
    }
    close(end[1]);
    FILE *f = fdopen(end[0], "r");
    if (!f || (getdelim(&said, &size, 0, f) < 0 && ferror(f)))
        trouble("lost track of %s", argv[0]);
    fclose(f);
    while (waitpid(pid, &status, 0) < 0)
        if (errno != EINTR)
            trouble("lost track of %s", argv[0]);
    if (status)
        return 0;
    for (char *w = said ? strtok(said, " \n") : NULL; w; w = strtok(NULL, " \n")) {
        *list = realloc(*list, (*n + 2) * sizeof **list);
        if (!*list)
            trouble("out of memory");
        (*list)[(*n)++] = w;
        (*list)[*n] = NULL;
    }
    return 1;
}

static void add_word(char ***list, int *n, char *w)
{
    *list = realloc(*list, (*n + 2) * sizeof **list);
    if (!*list)
        trouble("out of memory");
    (*list)[(*n)++] = w;
    (*list)[*n] = NULL;
}

/* What the linker is told besides, if anything. It only matters to a program that
   has C in it, since any other is complete by itself. */
static char **linker_words;
static int nlinker_words;

/* Compile the C part, and link a program that has one. Both are done by C's own
   compiler, which is strict here: nothing may be cut short, or be taken for
   something it isn't. */
static int make_with_c(const char *dir, char *o, char *out)
{
    char *c = join(dir, "/c.c"), *co = join(dir, "/c.o"), **w = NULL, **l = NULL;
    int nw = 0, nl = 0, ok;
    FILE *f = fopen(c, "w");

    ok = f && fputs(glue_text, f) >= 0;
    if (f && fclose(f))
        ok = 0;
    if (!ok)
        fprintf(stderr, "l66: could not write %s\n", c);
    char *strict[] = {"cc", "-std=gnu11", "-O2", "-fno-pie", "-c", "-o", co, "-Wconversion", "-Wno-sign-conversion",
                      "-Werror=conversion", "-Werror=float-conversion", "-Werror=incompatible-pointer-types",
                      "-Werror=int-conversion", "-Werror=implicit-function-declaration", "-Werror=discarded-qualifiers",
                      "-Werror=return-type"};
    for (size_t i = 0; i < sizeof strict / sizeof *strict; i++)
        add_word(&w, &nw, strict[i]);
    for (int i = 0; i < nheader; i++) {         /* beside the file that asked */
        char *folder = join(header[i].src->name, "");
        char *slash = strrchr(folder, '/');
        add_word(&w, &nw, "-iquote");
        add_word(&w, &nw, slash ? (*slash = 0, *folder ? folder : "/") : ".");
    }
    for (int i = 0; i < nlibrary && ok; i++) {
        int first = nw;
        if (!words_from((char *[]){"pkg-config", "--cflags", library[i].name, NULL}, &w, &nw)
            || !words_from((char *[]){"pkg-config", "--libs", library[i].name, NULL}, &l, &nl)) {
            fprintf(stderr, "l66: %s:%d: the library %s isn't here, or its files for building with aren't\n",
                    library[i].src->name, library[i].line, library[i].name);
            ok = 0;
        }
        for (int j = first; j < nw; j++)        /* its headers are not ours to judge */
            if (!strncmp(w[j], "-I", 2))
                w[j] = join("-isystem", w[j] + 2);
    }
    add_word(&w, &nw, c);
    ok = ok && run_program(w) == 0;

    char **link = NULL;
    int n = 0;
    char *first[] = {"cc", "-no-pie", "-z", "noexecstack", "-o", out, o, co};
    for (size_t i = 0; i < sizeof first / sizeof *first; i++)
        add_word(&link, &n, first[i]);
    for (int i = 0; i < nl; i++)
        add_word(&link, &n, l[i]);
    for (int i = 0; i < nlinker_words; i++)
        add_word(&link, &n, linker_words[i]);
    /* C's own functions for fractions are in a library apart, though they need no asking. */
    add_word(&link, &n, "-Wl,--as-needed");
    add_word(&link, &n, "-lm");
    ok = ok && run_program(link) == 0;
    unlink(c);
    unlink(co);
    return ok;
}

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
    if (with_c) {
        ok = ok && run_program((char *[]){"as", "--64", "--defsym", "RT_WITH_C=1", "-o", o, s, NULL}) == 0;
        ok = ok && make_with_c(dir, o, out);
    } else {
        ok = ok && run_program((char *[]){"as", "--64", "-o", o, s, NULL}) == 0;
        ok = ok && run_program((char *[]){"ld", "-m", "elf_x86_64", "-o", out, o, NULL}) == 0;
    }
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
          "                        words like -Wl,... after AS are for the linker\n"
          "l66 run   FILE.l66 ...  make it and run it, handing it the rest\n"
          "l66 options FILE.l66    list what can be set in the modules it uses\n"
          "l66 show  FILE.l66      show the assembly it becomes, and any C\n"
          "l66 tidy  FILE.l66      put in the capitals and quotes\n", stderr);
    return 2;
}

int main(int argc, char **argv)
{
    if (argc < 3 || (argc > 3 && strcmp(argv[1], "run") && strcmp(argv[1], "build")))
        return usage();
    if (argc > 4 && !strcmp(argv[1], "build"))
        for (int i = 4; i < argc; i++) {
            if (strncmp(argv[i], "-Wl,", 4) && strcmp(argv[i], "-static"))
                return usage();
            add_word(&linker_words, &nlinker_words, argv[i]);
        }
    char *cmd = argv[1], *path = argv[2];
    size_t n = strlen(path);
    if (strcmp(cmd, "check") && strcmp(cmd, "build") && strcmp(cmd, "run") && strcmp(cmd, "tidy")
        && strcmp(cmd, "options") && strcmp(cmd, "show"))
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
    if (!strcmp(cmd, "show")) {
        fwrite(code, 1, code_len, stdout);
        if (with_c)
            fputs(glue_text, stdout);
        return fflush(stdout) ? 2 : 0;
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
        char *out = join(argc > 3 ? argv[3] : path, "");
        if (argc < 4)
            out[n - 4] = 0;
        if (*out == '-')                /* not to be taken for an option */
            out = join("./", out);
        struct stat st;                 /* never write over what it is made from */
        for (int i = 0; !stat(out, &st) && i < nsource; i++)
            if (st.st_dev == all[i]->dev && st.st_ino == all[i]->ino) {
                rmdir(dir);
                trouble("%s: this is what the program is made from; call it something else", out);
            }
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
