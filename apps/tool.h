/* Copying, for tool.l66: what is in a file, who may use it and when it was changed. */
#ifndef MONDAS_TOOL_H
#define MONDAS_TOOL_H

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* "" if it went well, or what was wrong. What is there already is never written over. */
static const char *copy_one(const char *from, const char *to)
{
    static char room[1 << 18];
    struct stat is;
    if (lstat(from, &is) < 0)
        return strerror(errno);
    struct timespec when[2] = {is.st_atim, is.st_mtim};
    if (S_ISLNK(is.st_mode)) {
        ssize_t n = readlink(from, room, 4096);
        if (n < 0 || n == 4096)
            return "The link can't be read";
        room[n] = 0;
        return symlink(room, to) < 0 ? strerror(errno) : "";
    }
    if (!S_ISREG(is.st_mode))
        return "Not an ordinary file";
    int in = open(from, O_RDONLY | O_CLOEXEC);
    if (in < 0)
        return strerror(errno);
    int out = open(to, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    int wrong = out < 0 ? errno : 0;
    while (!wrong) {
        /* The disk can often do it by itself, or not copy anything until it has to. */
        ssize_t n = copy_file_range(in, NULL, out, NULL, 1 << 30, 0);
        if (n == 0)
            break;
        if (n < 0) {
            while ((n = read(in, room, sizeof room)) > 0)
                for (ssize_t at = 0, k; at < n; at += k)
                    if ((k = write(out, room + at, (size_t)(n - at))) < 0) {
                        wrong = errno;
                        goto over;
                    }
            if (n < 0)
                wrong = errno;
            break;
        }
    }
over:
    if (out >= 0) {
        fchmod(out, is.st_mode & 07777);
        futimens(out, when);
        if (close(out) < 0 && !wrong)
            wrong = errno;
        if (wrong)
            unlink(to);                 /* half of a file is worse than none */
    }
    close(in);
    return wrong ? strerror(wrong) : "";
}

/* And the last two for a folder, once everything is in it. */
static void finish_folder(const char *from, const char *to)
{
    struct stat is;
    if (stat(from, &is) == 0) {
        struct timespec when[2] = {is.st_atim, is.st_mtim};
        chmod(to, is.st_mode & 07777);
        utimensat(AT_FDCWD, to, when, 0);
    }
}

/* Is something being handed to it, as by | or <? */
static int is_handed(void)
{
    struct stat is;
    return fstat(0, &is) == 0 && (S_ISFIFO(is.st_mode) || S_ISREG(is.st_mode) || S_ISSOCK(is.st_mode));
}

/* From one name to another, but only if that is free. */
static const char *move_one(const char *from, const char *to)
{
    struct stat is;
    if (lstat(to, &is) == 0)
        return "Something is there already";
    return rename(from, to) == 0 ? "" : errno == EXDEV ? "-" : strerror(errno);
}

#endif
