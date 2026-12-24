/* What scribe asks of the kernel: messages, and who they are from. */

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

static int ears[2] = {-1, -1};
static char heard[65536];
static long heard_length, heard_from, heard_on;

static const char *hear_at(long which, const char *path)
{
    struct sockaddr_un a = {.sun_family = AF_UNIX};
    int one = 1, room = 1 << 20;
    if (strlen(path) >= sizeof a.sun_path)
        return "Its name is too long";
    strcpy(a.sun_path, path);
    unlink(path);
    int fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (fd < 0 || bind(fd, (struct sockaddr *)&a, sizeof a) || chmod(path, 0666) || setsockopt(fd, SOL_SOCKET, SO_PASSCRED, &one, sizeof one))
        return strerror(errno);
    setsockopt(fd, SOL_SOCKET, SO_RCVBUFFORCE, &room, sizeof room);
    ears[which] = fd;
    return "";
}
/* Wait for the next one. */
static struct l66_bytes hear_one(void)
{
    for (;;) {
        struct pollfd p[2] = {{ears[0], POLLIN, 0}, {ears[1], POLLIN, 0}};
        if (poll(p, 2, -1) <= 0)
            continue;
        heard_on = p[0].revents ? 0 : 1;
        struct iovec v = {heard, sizeof heard};
        union { char room[256]; struct cmsghdr first; } extra;
        struct msghdr m = {.msg_iov = &v, .msg_iovlen = 1, .msg_control = &extra, .msg_controllen = sizeof extra};
        ssize_t got = recvmsg(ears[heard_on], &m, MSG_CMSG_CLOEXEC);
        if (got < 0)
            continue;
        heard_length = got;
        heard_from = 0;
        for (struct cmsghdr *c = CMSG_FIRSTHDR(&m); c; c = CMSG_NXTHDR(&m, c)) {
            if (c->cmsg_level != SOL_SOCKET)
                continue;
            if (c->cmsg_type == SCM_CREDENTIALS) {
                struct ucred u;
                memcpy(&u, CMSG_DATA(c), sizeof u);
                heard_from = u.pid;
            } else if (c->cmsg_type == SCM_RIGHTS)      /* a long one comes as a file */
                for (size_t i = 0; i < (c->cmsg_len - CMSG_LEN(0)) / sizeof(int); i++) {
                    int fd;
                    memcpy(&fd, CMSG_DATA(c) + i * sizeof fd, sizeof fd);
                    int seals = fcntl(fd, F_GET_SEALS);
                    if (!got && seals >= 0 && (seals & F_SEAL_WRITE)) {
                        ssize_t n = pread(fd, heard, sizeof heard, 0);
                        heard_length = n < 0 ? 0 : n;
                    }
                    close(fd);
                }
        }
        if (heard_length)
            return (struct l66_bytes){heard, heard_length};
    }
}
static long who_said(void) { return heard_from; }
static long where_said(void) { return heard_on; }
/* Put it at the end of a file. */
static void put_down(const char *file, const void *line, long length)
{
    int fd = open(file, O_WRONLY | O_APPEND | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0644);
    if (fd >= 0) {
        if (write(fd, line, (size_t)length) < 0)
            errno = 0;
        close(fd);
    }
}
