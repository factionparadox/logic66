/*
 * What Talon needs of the kernel: starting programs joined end to end, giving them the
 * terminal and taking it back, and remembering those that are held or behind.
 */
#ifndef MONDAS_TALON_H
#define MONDAS_TALON_H

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>

extern char **environ;

static bool has_terminal;
static pid_t own_group;
static struct termios as_found;         /* how the terminal is for other programs */
static volatile sig_atomic_t was_stopped;
static long last_code;

static void stop_asked(int s) { (void)s; was_stopped = 1; }

static void begin_shell(long at_terminal)
{
    struct sigaction a = {.sa_handler = stop_asked};
    has_terminal = at_terminal && isatty(0);
    if (!has_terminal)
        return;
    /* Wait until the terminal is ours, if this was begun behind something. */
    while (tcgetpgrp(0) != (own_group = getpgrp()))
        kill(-own_group, SIGTTIN);
    sigaction(SIGINT, &a, NULL);
    signal(SIGQUIT, SIG_IGN);
    signal(SIGTSTP, SIG_IGN);
    signal(SIGTTIN, SIG_IGN);
    signal(SIGTTOU, SIG_IGN);
    if (getpid() != getsid(0)) {
        setpgid(0, 0);
        own_group = getpgrp();
        tcsetpgrp(0, own_group);
    }
    tcgetattr(0, &as_found);
}

/* Keys one by one while a line is typed, and as they were for whatever runs. */
static void keys_one_by_one(long on)
{
    if (!has_terminal)
        return;
    struct termios t = as_found;
    if (on) {
        t.c_iflag &= ~(tcflag_t)(BRKINT | ICRNL | INPCK | ISTRIP | IXON);
        t.c_lflag &= ~(tcflag_t)(ECHO | ICANON | IEXTEN | ISIG);
        t.c_cc[VMIN] = 1;
        t.c_cc[VTIME] = 0;
    }
    tcsetattr(0, TCSADRAIN, &t);
}

static bool stop_was_asked(void)
{
    bool was = was_stopped;
    was_stopped = 0;
    return was;
}

/* ---- Jobs ---- */

enum { MOST_PARTS = 32, MOST_JOBS = 64 };
struct job {
    bool used, held;
    pid_t group, part[MOST_PARTS];
    int parts, left, code;
    char words[256];
    struct termios how;                 /* how it had the terminal when it was held */
};
static struct job jobs[MOST_JOBS];

/* One part of a job has ended, or been held or let go on. */
static void heard_of(pid_t p, int how)
{
    for (struct job *j = jobs; j < jobs + MOST_JOBS; j++)
        for (int i = 0; j->used && i < j->parts; i++)
            if (j->part[i] == p) {
                if (WIFSTOPPED(how)) {
                    j->held = true;
                } else if (WIFCONTINUED(how)) {
                    j->held = false;
                } else {
                    j->part[i] = 0;
                    j->left--;
                    if (i == j->parts - 1)
                        j->code = WIFEXITED(how) ? WEXITSTATUS(how) : 128 + WTERMSIG(how);
                }
                return;
            }
}

static void look_at_jobs(void)
{
    int how;
    pid_t p;
    while ((p = waitpid(-1, &how, WNOHANG | WUNTRACED | WCONTINUED)) > 0)
        heard_of(p, how);
}

/* Wait until it is over or held, with the terminal its own meanwhile. */
static long wait_for(struct job *j)
{
    int how;
    if (has_terminal)
        tcsetpgrp(0, j->group);
    while (j->left > 0 && !j->held) {
        pid_t p = waitpid(-j->group, &how, WUNTRACED);
        if (p > 0)
            heard_of(p, how);
        else if (errno != EINTR)
            break;
    }
    if (has_terminal) {
        tcsetpgrp(0, own_group);
        if (j->held)
            tcgetattr(0, &j->how);
        tcsetattr(0, TCSADRAIN, &as_found);
    }
    was_stopped = 0;
    if (j->held)
        return last_code = 148;
    j->used = false;
    return last_code = j->code;
}

static long jobs_there(void) { return MOST_JOBS; }
/* 0 for none, 1 running behind, 2 held, 3 over */
static long job_state(long n)
{
    if (n < 1 || n > MOST_JOBS || !jobs[n - 1].used)
        return 0;
    return jobs[n - 1].left <= 0 ? 3 : jobs[n - 1].held ? 2 : 1;
}
static const char *job_words(long n) { return job_state(n) ? jobs[n - 1].words : ""; }
static long job_code(long n) { return jobs[n - 1].code; }
static void job_forget(long n) { jobs[n - 1].used = false; }

static long job_goes_on(long n, long in_front)
{
    struct job *j = &jobs[n - 1];
    if (j->held && in_front && has_terminal)
        tcsetattr(0, TCSADRAIN, &j->how);
    j->held = false;
    if (in_front && has_terminal)
        tcsetpgrp(0, j->group);
    kill(-j->group, SIGCONT);
    return in_front ? wait_for(j) : 0;
}

/* ---- Starting ---- */

/* What to start comes as pieces, each a letter and then text up to a zero byte:
     w word      v NAME=value for that program only      | the next one
     < file      > file      a file, added to            e file for errors   E the same, added to
     m errors go where the rest goes                                                         */
struct start {
    char *word[4096], *own[64], *to[64];
    char how[64];
    int words, owns, ways;
};

static void take_way(char how, const char *name)
{
    int onto = how == 'e' || how == 'E' ? 2 : how == '<' ? 0 : 1, fd;
    if (how == 'm') {
        dup2(1, 2);
        return;
    }
    fd = open(name, how == '<' ? O_RDONLY : O_WRONLY | O_CREAT | (how == 'a' || how == 'E' ? O_APPEND : O_TRUNC), 0666);
    if (fd < 0) {
        dprintf(2, "Refused. %s. %s\n", name, strerror(errno));
        _exit(1);
    }
    dup2(fd, onto);
    close(fd);
}

static void become(struct start *s, pid_t group, bool in_front, int in, int out)
{
    sigset_t none;
    setpgid(0, group);
    if (in_front && has_terminal)
        tcsetpgrp(0, group ? group : getpid());
    for (int k = 1; k < 32; k++)
        signal(k, SIG_DFL);
    sigemptyset(&none);
    sigprocmask(SIG_SETMASK, &none, NULL);
    if (in >= 0) {
        dup2(in, 0);
        close(in);
    }
    if (out >= 0) {
        dup2(out, 1);
        close(out);
    }
    for (int i = 0; i < s->ways; i++)
        take_way(s->how[i], s->to[i]);
    for (int i = 0; i < s->owns; i++)
        putenv(s->own[i]);
    if (!s->words)
        _exit(0);
    s->word[s->words] = NULL;
    execvp(s->word[0], s->word);
    dprintf(2, "Refused. %s. %s\n", s->word[0], errno == ENOENT ? "No such program" : strerror(errno));
    _exit(errno == ENOENT ? 127 : 126);
}

/* Start them all. KEEP is where the last one writes, or -1. Gives the job, or null. */
static struct job *start_all(const char *what, long length, const char *words, bool in_front, int keep)
{
    static struct start s;
    struct job *j = jobs;
    char *copy = malloc((size_t)length + 1), *at = copy;
    int from_last = -1;

    while (j < jobs + MOST_JOBS && j->used)
        j++;
    if (!copy || j == jobs + MOST_JOBS) {
        free(copy);
        l66_refuse("Jobs. There are too many");
        return NULL;
    }
    memcpy(copy, what, (size_t)length);
    copy[length] = 0;
    memset(j, 0, sizeof *j);
    snprintf(j->words, sizeof j->words, "%s", words);
    for (char *c = j->words + strlen(j->words); c > j->words && (c[-1] & 0xc0) == 0x80 && strlen(words) >= sizeof j->words; c--)
        c[-1] = 0;                      /* never half of a character at the end */
    if (strlen(words) >= sizeof j->words && *j->words)
        j->words[strlen(j->words) - 1] = 0;
    fflush(stdout);
    while (at < copy + length) {
        memset(&s, 0, sizeof s);
        while (at < copy + length && *at != '|') {
            char how = *at++;
            if (how == 'w' && s.words < 4095)
                s.word[s.words++] = at;
            else if (how == 'v' && s.owns < 64)
                s.own[s.owns++] = at;
            else if (how != 'w' && how != 'v' && s.ways < 64) {
                s.how[s.ways] = how;
                s.to[s.ways++] = at;
            }
            at += strlen(at) + 1;
        }
        bool more = at < copy + length;
        if (more)
            at += 2;                    /* the | and its zero */
        int join[2] = {-1, -1};
        if (more && pipe2(join, O_CLOEXEC) < 0)
            break;
        pid_t p = j->parts < MOST_PARTS ? fork() : -1;
        if (p == 0)
            become(&s, j->group, in_front, from_last, more ? join[1] : keep);
        if (from_last >= 0)
            close(from_last);
        if (join[1] >= 0)
            close(join[1]);
        from_last = join[0];
        if (p < 0)
            break;
        if (!j->group)
            j->group = p;
        setpgid(p, j->group);
        j->part[j->parts++] = p;
        j->left++;
    }
    if (from_last >= 0)
        close(from_last);
    free(copy);
    if (!j->parts) {
        l66_refuse("It can't be started");
        return NULL;
    }
    j->used = true;
    return j;
}

/* Gives its code, or for one that is left behind, its number below 0. */
static long launch(const void *what, long length, const char *words, long behind)
{
    struct job *j = start_all(what, length, words, !behind, -1);
    if (!j)
        return 0;
    return behind ? -(j - jobs + 1) : wait_for(j);
}

/* The same, giving what it wrote. */
static struct l66_bytes launch_and_hear(const void *what, long length, const char *words)
{
    static char *all;
    static size_t room;
    size_t now = 0;
    int join[2];
    if (pipe2(join, O_CLOEXEC) < 0) {
        l66_refuse("It can't be started");
        return (struct l66_bytes){"", 0};
    }
    struct job *j = start_all(what, length, words, true, join[1]);
    close(join[1]);
    while (j) {
        if (now == room) {
            size_t more = room ? room * 2 : 65536;
            char *bigger = more <= 1u << 30 ? realloc(all, more) : NULL;
            if (!bigger) {
                kill(-j->group, SIGTERM);
                break;
            }
            all = bigger;
            room = more;
        }
        ssize_t n = read(join[0], all + now, room - now);
        if (n > 0)
            now += (size_t)n;
        else if (n == 0 || errno != EINTR)
            break;
    }
    close(join[0]);
    if (j)
        wait_for(j);
    return (struct l66_bytes){all ? all : "", (long)now};
}

/* ---- Surroundings ---- */

static bool go_to(const char *folder) { return chdir(folder) == 0; }
static const char *folder_now(void)
{
    static char name[4096];
    return getcwd(name, sizeof name) ? name : "/";
}
static bool is_set(const char *name) { return getenv(name) != NULL; }
static const char *set_to(const char *name) { const char *v = getenv(name); return v ? v : ""; }
static void set_as(const char *name, const char *value) { setenv(name, value, 1); }
static void set_no_more(const char *name) { unsetenv(name); }
static bool can_run(const char *name) { return access(name, X_OK) == 0; }
static bool add_line(const char *file, const char *line)
{
    int fd = open(file, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0600);
    if (fd < 0)
        return false;
    bool good = dprintf(fd, "%s\n", line) > 0;
    close(fd);
    return good;
}

#endif
