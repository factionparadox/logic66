/* What the device keeper asks of the kernel: news of devices, passing it on to programs, and
   a few settings of keyboards and the like. Everything that is decided is in devices.l66. */

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <linux/input.h>
#include <linux/netlink.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/signalfd.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static int news = -1, bells = -1;
static long loading;                    /* how many programs are at work loading parts */

/* Listen to the kernel. Gives "" or why not. */
static const char *news_listen(void)
{
    struct sockaddr_nl a = {.nl_family = AF_NETLINK, .nl_groups = 1};
    int one = 1, room = 64 << 20;
    sigset_t s;

    sigemptyset(&s);
    sigaddset(&s, SIGTERM);
    sigaddset(&s, SIGINT);
    sigaddset(&s, SIGCHLD);
    sigprocmask(SIG_BLOCK, &s, NULL);
    if ((bells = signalfd(-1, &s, SFD_CLOEXEC | SFD_NONBLOCK)) < 0)
        return strerror(errno);
    news = socket(AF_NETLINK, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, NETLINK_KOBJECT_UEVENT);
    if (news < 0)
        return strerror(errno);
    setsockopt(news, SOL_SOCKET, SO_RCVBUFFORCE, &room, sizeof room);
    if (setsockopt(news, SOL_SOCKET, SO_PASSCRED, &one, sizeof one) || bind(news, (struct sockaddr *)&a, sizeof a))
        return strerror(errno);
    return "";
}

static char heard[16384];
static long heard_length;

/* Wait so long for something: 0 if nothing came, 1 to stop, 2 for news of a device, and 3 if
   a program that was loading parts has ended. -1 waits for ever. */
static long news_next(long ms)
{
    for (;;) {
        struct pollfd p[2] = {{news, POLLIN, 0}, {bells, POLLIN, 0}};
        int n = poll(p, 2, (int)ms);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            return 0;
        if (p[1].revents) {
            struct signalfd_siginfo bell;
            if (read(bells, &bell, sizeof bell) == sizeof bell) {
                if (bell.ssi_signo != SIGCHLD)
                    return 1;
                while (waitpid(-1, NULL, WNOHANG) > 0)
                    if (loading > 0)
                        loading--;
                return 3;
            }
        }
        if (p[0].revents) {
            struct sockaddr_nl from;
            struct iovec v = {heard, sizeof heard};
            union { char room[CMSG_SPACE(sizeof(struct ucred))]; struct cmsghdr first; } extra;
            struct msghdr m = {.msg_name = &from, .msg_namelen = sizeof from, .msg_iov = &v, .msg_iovlen = 1,
                               .msg_control = &extra, .msg_controllen = sizeof extra};
            ssize_t got = recvmsg(news, &m, MSG_DONTWAIT);
            /* Only the kernel itself has no number. */
            if (got <= 0 || from.nl_pid != 0 || (m.msg_flags & MSG_TRUNC))
                continue;
            size_t head = strnlen(heard, (size_t)got) + 1;      /* "add@/devices/..." */
            if (head >= (size_t)got)
                continue;
            heard_length = (long)((size_t)got - head);
            memmove(heard, heard + head, (size_t)heard_length);
            return 2;
        }
    }
}
/* NAME=value, NAME=value and so on, with a zero after each. */
static struct l66_bytes news_said(void) { return (struct l66_bytes){heard, heard_length}; }

/* What libudev sorts messages by before it looks at them. */
static uint32_t mark_of(const char *s)
{
    uint32_t n = (uint32_t)strlen(s), h = n;
    const unsigned char *b = (const unsigned char *)s;
    for (; n >= 4; n -= 4, b += 4) {
        uint32_t k;
        memcpy(&k, b, 4);
        k *= 0x5bd1e995;
        k ^= k >> 24;
        k *= 0x5bd1e995;
        h = h * 0x5bd1e995 ^ k;
    }
    if (n == 3) h ^= (uint32_t)b[2] << 16;
    if (n >= 2) h ^= (uint32_t)b[1] << 8;
    if (n >= 1) h = (h ^ b[0]) * 0x5bd1e995;
    h ^= h >> 13;
    h *= 0x5bd1e995;
    return h ^ h >> 15;
}
static uint64_t mark_of_tag(const char *s)
{
    uint32_t h = mark_of(s);
    return 1ULL << (h & 63) | 1ULL << (h >> 6 & 63) | 1ULL << (h >> 12 & 63) | 1ULL << (h >> 18 & 63);
}

/* Pass news on, with what was found out added, to every program that listens for it. */
static void news_tell(const char *subsystem, const char *devtype, const char *tag, const void *data, long length)
{
    struct { char who[8]; uint32_t magic, size, at, length, subsystem, devtype, tag_high, tag_low; } h = {
        "libudev", htonl(0xfeedcafe), sizeof h, sizeof h, (uint32_t)length, htonl(mark_of(subsystem)), 0, 0, 0};
    struct sockaddr_nl to = {.nl_family = AF_NETLINK, .nl_groups = 2};
    struct iovec v[2] = {{&h, sizeof h}, {(void *)(uintptr_t)data, (size_t)length}};
    struct msghdr m = {.msg_name = &to, .msg_namelen = sizeof to, .msg_iov = v, .msg_iovlen = 2};

    if (*devtype)
        h.devtype = htonl(mark_of(devtype));
    if (*tag) {
        h.tag_high = htonl((uint32_t)(mark_of_tag(tag) >> 32));
        h.tag_low = htonl((uint32_t)mark_of_tag(tag));
    }
    sendmsg(news, &m, 0);               /* nobody listening is a mistake to the kernel, not to us */
}

/* ---- Files ---- */

/* Where a link leads, as it is written in it, or "". */
static const char *link_in(const char *name)
{
    static char to[4096];
    ssize_t n = readlink(name, to, sizeof to - 1);
    to[n > 0 ? n : 0] = 0;
    return to;
}
/* The name of a file with no links left in it, or "". */
static const char *real_place(const char *path)
{
    static char at[PATH_MAX];
    return realpath(path, at) ? at : "";
}
/* Something in /sys has to be written with one write to what is there. Whether it worked. */
static bool tell_kernel(const char *name, const char *what)
{
    int fd = open(name, O_WRONLY | O_CLOEXEC);
    if (fd < 0)
        return false;
    bool well = write(fd, what, strlen(what)) == (ssize_t)strlen(what);
    close(fd);
    return well;
}
/* The way in to a device that isn't there yet, so that opening it has the kernel fetch it. */
static bool make_device(const char *name, bool blocks, long major_one, long minor_one)
{
    return mknod(name, (blocks ? S_IFBLK : S_IFCHR) | 0600, makedev((unsigned)major_one, (unsigned)minor_one)) == 0;
}
static long microseconds(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000000 + t.tv_nsec / 1000;
}

/* ---- Keyboards, mice and the like ---- */

/* How large a pad or a screen that is touched is, as "width height" in millimetres, or "". */
static const char *touch_size(const char *name)
{
    static char size[32];
    struct input_absinfo x = {0}, y = {0};
    int fd = open(name, O_RDONLY | O_CLOEXEC | O_NONBLOCK | O_NOCTTY);
    size[0] = 0;
    if (fd < 0)
        return size;
    if (ioctl(fd, EVIOCGABS(ABS_X), &x) >= 0 && ioctl(fd, EVIOCGABS(ABS_Y), &y) >= 0 && x.resolution > 0 && y.resolution > 0)
        snprintf(size, sizeof size, "%d %d", (x.maximum - x.minimum) / x.resolution, (y.maximum - y.minimum) / y.resolution);
    close(fd);
    return size;
}
/* Have what one key sends mean another. */
static bool key_means(const char *name, long sends, long key)
{
    unsigned map[2] = {(unsigned)sends, (unsigned)key};
    int fd = open(name, O_RDWR | O_CLOEXEC | O_NONBLOCK | O_NOCTTY);
    if (fd < 0)
        return false;
    bool well = ioctl(fd, EVIOCSKEYCODE, map) >= 0;
    close(fd);
    return well;
}
/* Correct what a device says of one of its measures: "least:most:resolution:fuzz:flat", where
   what is left out stays as it is. */
static bool measure_is(const char *name, long which, const char *what)
{
    struct input_absinfo a;
    int fd = open(name, O_RDWR | O_CLOEXEC | O_NONBLOCK | O_NOCTTY);
    if (fd < 0)
        return false;
    bool well = ioctl(fd, EVIOCGABS((unsigned)which), &a) >= 0;
    __s32 *part[] = {&a.minimum, &a.maximum, &a.resolution, &a.fuzz, &a.flat};
    for (int i = 0; well && i < 5 && *what; i++) {
        char *end;
        long n = strtol(what, &end, 0);
        if (end != what)
            *part[i] = (__s32)n;
        what = *end == ':' ? end + 1 : "";
    }
    well = well && ioctl(fd, EVIOCSABS((unsigned)which), &a) >= 0;
    close(fd);
    return well;
}

/* ---- Parts of the kernel ---- */

/* Have the loader fetch these, a line for each, without waiting for it. */
static void parts_load(const char *loader, const char *names)
{
    char *all = strdup(names), *word[4096];
    int n = 0;
    word[n++] = (char *)(uintptr_t)loader;
    word[n++] = "-abq";
    word[n++] = "--";
    for (char *w = strtok(all, "\n"); w && n < 4095; w = strtok(NULL, "\n"))
        word[n++] = w;
    word[n] = NULL;
    pid_t pid = n > 3 ? fork() : -1;
    if (pid == 0) {
        sigset_t s;
        sigemptyset(&s);
        sigprocmask(SIG_SETMASK, &s, NULL);
        int fd = open("/dev/null", O_RDWR);
        dup2(fd, 0);
        dup2(fd, 1);
        dup2(fd, 2);
        execv(loader, word);
        _exit(127);
    }
    if (pid > 0)
        loading++;
    free(all);
}
static long parts_loading(void) { return loading; }

/* ---- Cameras ---- */

#include <linux/videodev2.h>

/* What something for pictures can do, as ":capture:", and what it calls itself on a second
   line, or "" if it can't be asked. */
static const char *camera_says(const char *name)
{
    static char said[80];
    struct v4l2_capability c = {0};
    int fd = open(name, O_RDONLY | O_CLOEXEC | O_NONBLOCK | O_NOCTTY);
    said[0] = 0;
    if (fd < 0)
        return said;
    if (ioctl(fd, VIDIOC_QUERYCAP, &c) == 0) {
        unsigned can = c.capabilities & V4L2_CAP_DEVICE_CAPS ? c.device_caps : c.capabilities;
        snprintf(said, sizeof said, ":%s%s\n%.32s",
                 can & (V4L2_CAP_VIDEO_CAPTURE | V4L2_CAP_VIDEO_CAPTURE_MPLANE) ? "capture:" : "",
                 can & (V4L2_CAP_VIDEO_OUTPUT | V4L2_CAP_VIDEO_OUTPUT_MPLANE) ? "video_output:" : "", (const char *)c.card);
        for (char *p = said; *p; p++)
            if (*p != '\n' && ((unsigned char)*p < 32 || (unsigned char)*p > 126))
                *p = '_';
    }
    close(fd);
    return said;
}
