/* What the seat keeper asks of the kernel: a socket that programs come to, devices opened for
   them, and the screens of the console. Everything that is decided is in seats.l66. */

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <linux/hidraw.h>
#include <linux/input.h>
#include <linux/kd.h>
#include <linux/vt.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/signalfd.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#define MOST_PEOPLE 32

static int door = -1, bells = -1;
static struct person { int fd; size_t got; unsigned char in[1024]; } people[MOST_PEOPLE];
static long who;                        /* the last that something was about, from 1 */
static unsigned char said[1024];
static size_t said_length;
static size_t said_whole;               /* how much of what came the last message was */

/* Listen at this name. Only the administrator and one group may come. Gives "" or why not. */
static const char *seats_listen(const char *path, long group)
{
    struct sockaddr_un a = {.sun_family = AF_UNIX};
    sigset_t s;

    for (int i = 0; i < MOST_PEOPLE; i++)
        people[i].fd = -1;
    sigemptyset(&s);
    sigaddset(&s, SIGTERM);
    sigaddset(&s, SIGINT);
    sigaddset(&s, SIGUSR1);
    sigaddset(&s, SIGUSR2);
    sigprocmask(SIG_BLOCK, &s, NULL);
    signal(SIGPIPE, SIG_IGN);
    if ((bells = signalfd(-1, &s, SFD_CLOEXEC | SFD_NONBLOCK)) < 0)
        return strerror(errno);
    if (strlen(path) >= sizeof a.sun_path)
        return "Its name is too long";
    strcpy(a.sun_path, path);
    door = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (door < 0)
        return strerror(errno);
    if (connect(door, (struct sockaddr *)&a, sizeof a) == 0)
        return "Somebody keeps the seats already";
    close(door);
    door = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    unlink(path);
    mode_t was = umask(0177);
    int wrong = bind(door, (struct sockaddr *)&a, sizeof a);
    umask(was);
    if (wrong || chown(path, 0, (gid_t)group) || chmod(path, 0660) || listen(door, 8))
        return strerror(errno);
    return "";
}

/* A whole message that has come from this one, if there is one. */
static bool whole_message(struct person *p)
{
    if (said_whole) {                   /* done with the one before */
        p->got -= said_whole;
        memmove(p->in, p->in + said_whole, p->got);
        said_whole = 0;
    }
    if (p->got < 4)
        return false;
    size_t size = 4 + (size_t)(p->in[2] | p->in[3] << 8);
    if (size > sizeof p->in || p->got < size)
        return false;
    memcpy(said, p->in, size);
    said_length = said_whole = size;
    return true;
}

/* Wait for something: 1 to stop, 2 for somebody new, 3 for a message, 4 for somebody who
   has gone, 5 for a screen that is ours now, and 6 for one that is wanted back. */
static long seats_next(void)
{
    if (said_whole && who && people[who - 1].fd >= 0 && whole_message(&people[who - 1]))
        return 3;
    said_whole = 0;
    for (;;) {
        struct pollfd p[MOST_PEOPLE + 2] = {{bells, POLLIN, 0}, {door, POLLIN, 0}};
        for (int i = 0; i < MOST_PEOPLE; i++)
            p[i + 2] = (struct pollfd){people[i].fd, POLLIN, 0};
        if (poll(p, MOST_PEOPLE + 2, -1) < 0) {
            if (errno == EINTR)
                continue;
            return 1;
        }
        struct signalfd_siginfo bell;
        if (p[0].revents && read(bells, &bell, sizeof bell) == sizeof bell)
            return bell.ssi_signo == SIGUSR1 ? 6 : bell.ssi_signo == SIGUSR2 ? 5 : 1;
        for (int i = 0; i < MOST_PEOPLE; i++) {
            struct person *q = &people[i];
            if (!p[i + 2].revents)
                continue;
            who = i + 1;
            ssize_t n = recv(q->fd, q->in + q->got, sizeof q->in - q->got, MSG_DONTWAIT);
            if (n < 0 && (errno == EAGAIN || errno == EINTR))
                continue;
            if (n <= 0)
                return 4;
            q->got += (size_t)n;
            if (whole_message(q))
                return 3;
            if (q->got == sizeof q->in)         /* this can't be one of ours */
                return 4;
        }
        if (p[1].revents) {
            int fd = accept4(door, NULL, NULL, SOCK_CLOEXEC | SOCK_NONBLOCK), i = 0;
            while (i < MOST_PEOPLE && people[i].fd >= 0)
                i++;
            if (fd >= 0 && i < MOST_PEOPLE) {
                people[i] = (struct person){.fd = fd};
                who = i + 1;
                return 2;
            }
            if (fd >= 0)
                close(fd);
        }
    }
}
static long seats_who(void) { return who; }
static struct l66_bytes seats_said(void) { return (struct l66_bytes){said, (long)said_length}; }

/* Send this one something, with an open device if that isn't -1. */
static bool seats_tell(long to, const void *data, long length, long device)
{
    int fd = (int)device;
    union { char room[CMSG_SPACE(sizeof fd)]; struct cmsghdr first; } extra = {0};
    struct iovec v = {(void *)(uintptr_t)data, (size_t)length};
    struct msghdr m = {.msg_iov = &v, .msg_iovlen = 1};
    if (fd >= 0) {
        m.msg_control = &extra;
        m.msg_controllen = sizeof extra.room;
        struct cmsghdr *c = CMSG_FIRSTHDR(&m);
        c->cmsg_level = SOL_SOCKET;
        c->cmsg_type = SCM_RIGHTS;
        c->cmsg_len = CMSG_LEN(sizeof fd);
        memcpy(CMSG_DATA(c), &fd, sizeof fd);
    }
    return sendmsg(people[to - 1].fd, &m, MSG_NOSIGNAL | MSG_DONTWAIT) == (ssize_t)length;
}
static void seats_end(long whom)
{
    close(people[whom - 1].fd);
    people[whom - 1].fd = -1;
    people[whom - 1].got = 0;
    if (whom == who)
        said_whole = 0;
}

/* The name of a file with no links or .. left in it, or "" if there is none. */
static const char *real_place(const char *path)
{
    static char at[PATH_MAX];
    return realpath(path, at) ? at : "";
}

/* These give 0 or more if it went well, and otherwise less than 0: which mistake it was. */
static long device_open(const char *path)
{
    int fd = open(path, O_RDWR | O_NOCTTY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK);
    return fd < 0 ? -errno : fd;
}
static void device_close(long fd) { close((int)fd); }
static long asked_of(int fd, unsigned long what, long with) { return ioctl(fd, what, with) < 0 ? -errno : 0; }
static long device_master(long fd, long on) { return asked_of((int)fd, on ? _IO('d', 0x1e) : _IO('d', 0x1f), 0); }
static long device_revoke_input(long fd) { return asked_of((int)fd, EVIOCREVOKE, 0); }
static long device_revoke_raw(long fd)
{
#ifdef HIDIOCREVOKE
    return asked_of((int)fd, HIDIOCREVOKE, 0);
#else
    return asked_of((int)fd, _IOW('H', 0x0D, int), 0);
#endif
}

/* ---- The console ---- */

static int console(long n)
{
    char name[40];
    snprintf(name, sizeof name, "/dev/tty%ld", n);
    return open(name, O_RDWR | O_NOCTTY | O_CLOEXEC);
}
/* The one that is on the screen, or -1. */
static long screen_now(void)
{
    struct vt_stat s;
    int fd = console(0);
    long n = fd < 0 || ioctl(fd, VT_GETSTATE, &s) < 0 ? -1 : s.v_active;
    if (fd >= 0)
        close(fd);
    return n;
}
/* Take one over for pictures, or make it an ordinary console again. While it is taken, the
   kernel asks before it shows another, and leaves the keys alone. */
static bool screen_take(long n, long on)
{
    struct vt_mode m = {.mode = on ? VT_PROCESS : VT_AUTO, .relsig = on ? SIGUSR1 : 0, .acqsig = on ? SIGUSR2 : 0};
    int fd = console(n);
    if (fd < 0)
        return false;
    ioctl(fd, VT_SETMODE, &m);
    ioctl(fd, KDSKBMODE, (long)(on ? K_OFF : K_UNICODE));
    ioctl(fd, KDSETMODE, (long)(on ? KD_GRAPHICS : KD_TEXT));
    close(fd);
    return true;
}
/* Ask for another to be shown. */
static bool screen_go(long from, long to)
{
    struct vt_mode m = {.mode = VT_PROCESS, .relsig = SIGUSR1, .acqsig = SIGUSR2};
    int fd = console(from);
    if (fd < 0)
        return false;
    ioctl(fd, VT_SETMODE, &m);
    bool well = ioctl(fd, VT_ACTIVATE, to) == 0;
    close(fd);
    return well;
}
/* Say that the kernel may go ahead: 1 with showing another, and VT_ACKACQ with this one. */
static void screen_allow(long n, long leaving)
{
    int fd = console(n < 0 ? 0 : n);
    if (fd < 0)
        return;
    ioctl(fd, VT_RELDISP, leaving ? 1L : (long)VT_ACKACQ);
    close(fd);
}
