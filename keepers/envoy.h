/* What envoy asks of the kernel. */

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <string.h>
#include <sys/inotify.h>
#include <time.h>
#include <unistd.h>

static int hold_other = -1;
/* A pipe that one end of is given away: when that has gone everywhere, ours can be read to
   its end. Gives our end, and HOLD_THEIRS the other. */
static long hold_new(void)
{
    int fd[2];
    if (pipe2(fd, O_CLOEXEC | O_NONBLOCK))
        return -1;
    hold_other = fd[1];
    return fd[0];
}
static long hold_theirs(void) { return hold_other; }
static void hold_given(void) { close(hold_other); hold_other = -1; }
static void hold_end(long fd) { close((int)fd); }

static long look_out(const char *folder)
{
    int fd = inotify_init1(IN_CLOEXEC | IN_NONBLOCK);
    if (fd >= 0)
        inotify_add_watch(fd, folder, IN_MOVED_TO | IN_CLOSE_WRITE);
    return fd;
}
static void look_done(long fd) { char room[4096]; while (read((int)fd, room, sizeof room) > 0) ; }
static long now_ms(void) { struct timespec t; clock_gettime(CLOCK_BOOTTIME, &t); return t.tv_sec * 1000 + t.tv_nsec / 1000000; }
