/* The socket that leads to a D-Bus. What is said over it is in bus.l66. */

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

static int bus = -1;
static int bus_also[128];                       /* other things to wake up for */
static int bus_also_count;
static char *bus_held;                          /* what has come, but not been taken */
static size_t bus_have, bus_room;
static size_t bus_taken;                        /* how much of that is the message being looked at */

static bool bus_heeds;                          /* does a signal, as when a window changes size, end a wait? */
static void bus_heed_signals(bool yes) { bus_heeds = yes; }

/* Numbers with a fraction, which are hundredths in LOGIC 66. */
static struct l66_bytes bus_fraction(long hundredths)
{
    static char b[8];
    double d = (double)hundredths / 100;
    memcpy(b, &d, 8);
    return (struct l66_bytes){b, 8};
}
static long bus_hundredths(const void *data, long length)
{
    double d = 0;
    if (length == 8)
        memcpy(&d, data, 8);
    return d > 9e15 || d < -9e15 || d != d ? 0 : (long)(d * 100 + (d < 0 ? -0.5 : 0.5));
}

static bool bus_put(const void *data, size_t length, int fd)
{
    const char *p = data;
    while (length) {
        struct iovec v = {(void *)p, length};
        union { char room[CMSG_SPACE(sizeof(int))]; struct cmsghdr first; } extra = {{0}};
        struct msghdr m = {.msg_iov = &v, .msg_iovlen = 1};
        if (fd >= 0) {
            m.msg_control = &extra;
            m.msg_controllen = sizeof extra;
            struct cmsghdr *c = CMSG_FIRSTHDR(&m);
            c->cmsg_level = SOL_SOCKET;
            c->cmsg_type = SCM_RIGHTS;
            c->cmsg_len = CMSG_LEN(sizeof fd);
            memcpy(CMSG_DATA(c), &fd, sizeof fd);
        }
        ssize_t n = sendmsg(bus, &m, MSG_NOSIGNAL);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            return false;
        fd = -1;
        p += n;
        length -= (size_t)n;
    }
    return true;
}
static bool bus_line(const char *say, const char *expect)
{
    char got[256];
    size_t n = 0;
    if (!bus_put(say, strlen(say), -1))
        return false;
    while (n < sizeof got - 1) {
        struct pollfd p = {bus, POLLIN, 0};
        if (poll(&p, 1, 5000) <= 0 || read(bus, got + n, 1) != 1)
            return false;
        if (got[n++] == '\n')
            break;
    }
    got[n] = 0;
    return !strncmp(got, expect, strlen(expect));
}

/* Go to the bus at this path. Gives "" or why not. */
static const char *bus_open(const char *path)
{
    struct sockaddr_un a = {.sun_family = AF_UNIX};
    char who[16], hello[64] = "AUTH EXTERNAL ";
    if (strlen(path) >= sizeof a.sun_path)
        return "Its name is too long";
    strcpy(a.sun_path, path);
    /* A name that begins with an @ is in no folder, and is as long as it is. */
    socklen_t size = *path == '@' ? (socklen_t)(offsetof(struct sockaddr_un, sun_path) + strlen(path)) : (socklen_t)sizeof a;
    if (*path == '@')
        a.sun_path[0] = 0;
    if (bus >= 0)
        close(bus);
    bus_have = bus_taken = 0;
    bus = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (bus < 0 || connect(bus, (struct sockaddr *)&a, size))
        return strerror(errno);
    snprintf(who, sizeof who, "%u", (unsigned)geteuid());
    for (char *c = who; *c; c++)
        sprintf(hello + strlen(hello), "%02x", *c);
    strcat(hello, "\r\n");
    if (!bus_put("", 1, -1) || !bus_line(hello, "OK") || !bus_line("NEGOTIATE_UNIX_FD\r\n", "AGREE") || !bus_put("BEGIN\r\n", 7, -1))
        return "It wouldn't have us";
    return "";
}
static void bus_close(void) { if (bus >= 0) close(bus); bus = -1; }
static bool bus_say(const void *data, long length, long fd) { return bus >= 0 && bus_put(data, (size_t)length, (int)fd); }

/* Have BUS_WAIT come back as well when this can be read, or its other end is gone. */
static void bus_watch(long fd) { if (bus_also_count < 127) bus_also[bus_also_count++] = (int)fd; }
static void bus_unwatch(long fd)
{
    for (int i = 0; i < bus_also_count; i++)
        if (bus_also[i] == fd)
            bus_also[i--] = bus_also[--bus_also_count];
}
static int bus_woke = -1;
static long bus_which(void) { return bus_woke; }

/* Wait for a message: 0 if none came in time, 1 for one, 2 if the bus is gone, and 3 for
   something else that is being watched. */
static long bus_wait(long ms)
{
    if (bus_taken) {
        memmove(bus_held, bus_held + bus_taken, bus_have - bus_taken);
        bus_have -= bus_taken;
        bus_taken = 0;
    }
    for (;;) {
        if (bus_have >= 16) {
            unsigned body, fields;
            memcpy(&body, bus_held + 4, 4);
            memcpy(&fields, bus_held + 12, 4);
            if (bus_held[0] != 'l' || body > 128u << 20 || fields > 64u << 20)
                return 2;
            size_t whole = 16 + ((size_t)fields + 7) / 8 * 8 + body;
            if (bus_have >= whole) {
                bus_taken = whole;
                return 1;
            }
        }
        struct pollfd p[128] = {{bus, POLLIN, 0}};
        for (int i = 0; i < bus_also_count; i++)
            p[i + 1] = (struct pollfd){bus_also[i], POLLIN, 0};
        int n = poll(p, (nfds_t)bus_also_count + 1, (int)ms);
        if (n < 0 && errno == EINTR && !bus_heeds)
            continue;
        if (n <= 0)
            return 0;
        if (!p[0].revents) {
            for (int i = 0; i < bus_also_count; i++)
                if (p[i + 1].revents) {
                    bus_woke = p[i + 1].fd;
                    return 3;
                }
            continue;
        }
        if (bus_room - bus_have < 65536) {
            bus_room = bus_room * 2 + 131072;
            bus_held = realloc(bus_held, bus_room);
        }
        struct iovec v = {bus_held + bus_have, 65536};
        union { char room[1024]; struct cmsghdr first; } extra;
        struct msghdr m = {.msg_iov = &v, .msg_iovlen = 1, .msg_control = &extra, .msg_controllen = sizeof extra};
        ssize_t got = recvmsg(bus, &m, MSG_CMSG_CLOEXEC);
        if (got <= 0)
            return 2;
        for (struct cmsghdr *c = CMSG_FIRSTHDR(&m); c; c = CMSG_NXTHDR(&m, c))
            if (c->cmsg_type == SCM_RIGHTS)     /* nothing here is meant to be given any */
                for (size_t i = 0; i < (c->cmsg_len - CMSG_LEN(0)) / sizeof(int); i++) {
                    int fd;
                    memcpy(&fd, CMSG_DATA(c) + i * sizeof fd, sizeof fd);
                    close(fd);
                }
        bus_have += (size_t)got;
    }
}
static struct l66_bytes bus_message(void) { return (struct l66_bytes){bus_held, (long)bus_taken}; }
