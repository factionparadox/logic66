/* What enclose asks of the kernel. What to ask, and in which order, is in enclose.l66. */

#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <limits.h>
#include <linux/audit.h>
#include <linux/capability.h>
#include <linux/filter.h>
#include <linux/mount.h>
#include <linux/netlink.h>
#include <linux/seccomp.h>
#include <net/if.h>
#include <netdb.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <poll.h>
#include <sched.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/mount.h>
#include <sys/personality.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/sysmacros.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>

/* These give "" if it went well, and otherwise why not. */
static const char *went(long r) { return r < 0 ? strerror(errno) : ""; }

/* ---- What a program may see ---- */

/* Places of its own: 1 for files, 2 for the network, 4 for messages between programs, and 8
   for the machine's name. */
static int outside[4] = {-1, -1, -1, -1};      /* the way back to the places it was in before */
static const int kinds[4] = {CLONE_NEWNS, CLONE_NEWNET, CLONE_NEWIPC, CLONE_NEWUTS};
static void go_outside(void)
{
    for (int i = 3; i >= 0; i--)
        if (outside[i] >= 0)
            setns(outside[i], kinds[i]);
}
static const char *apart(long what)
{
    static const char *const names[4] = {"/proc/self/ns/mnt", "/proc/self/ns/net", "/proc/self/ns/ipc", "/proc/self/ns/uts"};
    for (int i = 0; i < 4; i++)
        if (what >> i & 1)
            outside[i] = open(names[i], O_RDONLY | O_CLOEXEC);
    int flags = (what & 1 ? CLONE_NEWNS : 0) | (what & 2 ? CLONE_NEWNET : 0) | (what & 4 ? CLONE_NEWIPC : 0) | (what & 8 ? CLONE_NEWUTS : 0);
    if (unshare(flags))
        return strerror(errno);
    if (what & 1 && mount("", "/", NULL, MS_REC | MS_SLAVE, NULL))      /* nothing we do gets out */
        return strerror(errno);
    if (what & 2) {                             /* a network with only itself on it */
        struct ifreq r = {.ifr_name = "lo", .ifr_flags = IFF_UP};
        int s = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
        ioctl(s, SIOCSIFFLAGS, &r);
        close(s);
    }
    return "";
}

static long set_mount(const char *path, uint64_t set, uint64_t clear, bool all)
{
    struct mount_attr a = {.attr_set = set, .attr_clr = clear};
    return syscall(SYS_mount_setattr, AT_FDCWD, path, all ? AT_RECURSIVE : 0, &a, sizeof a);
}
/* Give a place a mount of its own, so that it can differ from what is around it. */
static const char *stand_alone(const char *path) { return went(mount(path, path, NULL, MS_BIND | MS_REC, NULL)); }
static const char *read_only(const char *path, long yes) { return went(set_mount(path, yes ? MOUNT_ATTR_RDONLY : 0, yes ? 0 : MOUNT_ATTR_RDONLY, true)); }
static const char *put_in(const char *from, const char *to, long all) { return went(mount(from, to, NULL, MS_BIND | (all ? MS_REC : 0), NULL)); }
static const char *empty_over(const char *path, const char *options) { return went(mount("tmpfs", path, "tmpfs", MS_NOSUID | MS_NODEV, options)); }

/* Cover something up, so that it is there but nobody can look in. */
static const char *hide(const char *path)
{
    struct stat s;
    if (stat(path, &s))
        return strerror(errno);
    if (S_ISDIR(s.st_mode)) {
        if (mount("tmpfs", path, "tmpfs", MS_NOSUID | MS_NODEV | MS_NOEXEC, "mode=000,size=4k"))
            return strerror(errno);
        return went(set_mount(path, MOUNT_ATTR_RDONLY, 0, false));
    }
    int fd = open("/run/enclose/nothing", O_CREAT | O_WRONLY | O_CLOEXEC, 0);
    if (fd >= 0)
        close(fd);
    return went(mount("/run/enclose/nothing", path, NULL, MS_BIND, NULL));
}

/* Only the devices that any program needs, none of which is a real one. */
static const char *few_devices(void)
{
    static const char *const kept[] = {"null", "zero", "full", "random", "urandom", "tty", NULL};
    char new[] = "/run/enclose/dev", from[64], to[64];
    mkdir(new, 0755);
    if (mount("tmpfs", new, "tmpfs", MS_NOSUID | MS_STRICTATIME, "mode=755,size=4m"))
        return strerror(errno);
    for (int i = 0; kept[i]; i++) {
        snprintf(from, sizeof from, "/dev/%s", kept[i]);
        snprintf(to, sizeof to, "%s/%s", new, kept[i]);
        int fd = open(to, O_CREAT | O_WRONLY | O_CLOEXEC, 0666);
        if (fd >= 0)
            close(fd);
        if (mount(from, to, NULL, MS_BIND, NULL))
            return strerror(errno);
    }
    static const char *const folders[] = {"pts", "shm", NULL};
    for (int i = 0; folders[i]; i++) {
        snprintf(from, sizeof from, "/dev/%s", folders[i]);
        snprintf(to, sizeof to, "%s/%s", new, folders[i]);
        mkdir(to, 0755);
        if (mount(from, to, NULL, MS_BIND, NULL))
            return strerror(errno);
    }
    static const char *const links[][2] = {{"pts/ptmx", "ptmx"}, {"/proc/self/fd", "fd"}, {"/proc/self/fd/0", "stdin"},
                                           {"/proc/self/fd/1", "stdout"}, {"/proc/self/fd/2", "stderr"}, {"/run/systemd/journal/dev-log", "log"}};
    for (int i = 0; i < 6; i++) {
        snprintf(to, sizeof to, "%s/%s", new, links[i][1]);
        if (symlink(links[i][0], to))
            return strerror(errno);
    }
    return went(mount(new, "/dev", NULL, MS_BIND | MS_REC, NULL));
}

/* ---- Who it is, and what it may do ---- */

static uid_t uid;
static gid_t gid, groups[64];
static int group_count;
static uint64_t may = ~0ULL, always;            /* what it may ever do, and what it can from the start */
static bool no_more;                            /* nothing it runs can have more rights than it has */
static struct sock_filter rule[2048];
static unsigned short rules;
static char inside[PATH_MAX] = "/";

static void be_user(long u, long g) { uid = (uid_t)u; gid = (gid_t)g; group_count = 0; }
static void be_in_group(long g) { if (group_count < 64) groups[group_count++] = (gid_t)g; }
static void be_inside(const char *path) { snprintf(inside, sizeof inside, "%s", path); }
static void rights_are(long all, long given, bool no_new) { may = (uint64_t)all; always = (uint64_t)given; no_more = no_new; }

static const char *const right_names[] = {
    "chown", "dac_override", "dac_read_search", "fowner", "fsetid", "kill", "setgid", "setuid", "setpcap", "linux_immutable", "net_bind_service",
    "net_broadcast", "net_admin", "net_raw", "ipc_lock", "ipc_owner", "sys_module", "sys_rawio", "sys_chroot", "sys_ptrace", "sys_pacct", "sys_admin",
    "sys_boot", "sys_nice", "sys_resource", "sys_time", "sys_tty_config", "mknod", "lease", "audit_write", "audit_control", "setfcap", "mac_override",
    "mac_admin", "syslog", "wake_alarm", "block_suspend", "audit_read", "perfmon", "bpf", "checkpoint_restore"};
/* Which right this is, such as "cap_net_admin", or -1. */
static long right_number(const char *name)
{
    if (strncasecmp(name, "cap_", 4))
        return -1;
    for (size_t i = 0; i < sizeof right_names / sizeof *right_names; i++)
        if (!strcasecmp(name + 4, right_names[i]))
            return (long)i;
    return -1;
}

/* ---- What it may ask of the kernel ---- */

static void add_rule(unsigned code, unsigned jt, unsigned jf, unsigned k)
{
    if (rules < sizeof rule / sizeof *rule)
        rule[rules++] = (struct sock_filter){(unsigned short)code, (unsigned char)jt, (unsigned char)jf, k};
}
#define LOAD(what) add_rule(BPF_LD | BPF_W | BPF_ABS, 0, 0, offsetof(struct seccomp_data, what))
#define NO(why) add_rule(BPF_RET | BPF_K, 0, 0, SECCOMP_RET_ERRNO | (why))
#define YES() add_rule(BPF_RET | BPF_K, 0, 0, SECCOMP_RET_ALLOW)

static void begin_rules(void)
{
    if (rules)
        return;
    LOAD(arch);
    add_rule(BPF_JMP | BPF_JEQ | BPF_K, 1, 0, AUDIT_ARCH_X86_64);
    NO(ENOSYS);                                 /* the ways in for older programs go round all this */
    LOAD(nr);
    add_rule(BPF_JMP | BPF_JGE | BPF_K, 0, 1, 0x40000000);
    NO(ENOSYS);
}
static void refuse_call(long nr)
{
    begin_rules();
    add_rule(BPF_JMP | BPF_JEQ | BPF_K, 0, 1, (unsigned)nr);
    NO(EPERM);
}

/* The calls that a service seldom needs and that do most harm, in the groups that systemd
   has for them. */
#define C(n) {#n, SYS_##n}
static const struct call { const char *name; int nr; } calls[] = {
    {"@clock", -1}, C(adjtimex), C(clock_adjtime), C(clock_settime), C(settimeofday),
    {"@module", -1}, C(init_module), C(finit_module), C(delete_module),
    {"@mount", -1}, C(mount), C(umount2), C(pivot_root), C(chroot), C(move_mount), C(open_tree), C(fsopen), C(fsconfig), C(fsmount), C(fspick), C(mount_setattr),
    {"@raw-io", -1}, C(ioperm), C(iopl),
    {"@reboot", -1}, C(reboot), C(kexec_load), C(kexec_file_load),
    {"@swap", -1}, C(swapon), C(swapoff),
    {"@debug", -1}, C(ptrace), C(process_vm_readv), C(process_vm_writev), C(perf_event_open), C(pidfd_getfd), C(kcmp),
    {"@cpu-emulation", -1}, C(modify_ldt),
    {"@obsolete", -1}, C(uselib), C(ustat), C(sysfs), C(_sysctl), C(create_module), C(get_kernel_syms), C(query_module), C(nfsservctl),
    {"@privileged", -1}, C(acct), C(bpf), C(quotactl), C(vhangup), C(syslog), C(fanotify_init), C(open_by_handle_at), C(nfsservctl),
    {"@keyring", -1}, C(add_key), C(keyctl), C(request_key),
    {"@resources", -1}, C(ioprio_set), C(mbind), C(migrate_pages), C(move_pages), C(sched_setattr), C(sched_setparam), C(sched_setscheduler), C(set_mempolicy),
        C(setpriority), C(setrlimit),
    {"@setuid", -1}, C(setuid), C(setgid), C(setreuid), C(setregid), C(setresuid), C(setresgid), C(setgroups), C(setfsuid), C(setfsgid),
    {"@chown", -1}, C(chown), C(fchown), C(lchown), C(fchownat),
    {"@sandbox", -1}, C(seccomp), C(landlock_create_ruleset), C(landlock_add_rule), C(landlock_restrict_self),
    {"@io-uring", -1}, C(io_uring_setup), C(io_uring_enter), C(io_uring_register),
    {"@others", -1}, C(unshare), C(setns), C(userfaultfd), C(memfd_create), C(personality), C(execveat), C(sethostname), C(setdomainname),
    {NULL, 0}};
#undef C
static bool refused[1024];
/* Refuse a call, or a group of them, or with NO_MORE as false have it not be refused after
   all. False if there is none of that name here. */
static bool call_refused(const char *name, bool yes)
{
    bool in = false, found = false;
    for (const struct call *c = calls; c->name; c++) {
        if (c->nr < 0)
            in = !strcmp(c->name, name);
        else if (in || !strcmp(c->name, name))
            refused[c->nr] = yes;
        else
            continue;
        found = found || in || c->nr >= 0;
    }
    return found;
}
static void refuse_calls(void)
{
    for (int i = 0; i < 1024; i++)
        if (refused[i])
            refuse_call(i);
}

/* Only these sorts of socket: their numbers, as bits. */
static void only_sockets(long bits)
{
    begin_rules();
    int allowed = 0;
    for (int i = 0; i < 63; i++)
        allowed += (bits >> i) & 1;
    add_rule(BPF_JMP | BPF_JEQ | BPF_K, 0, (unsigned)allowed * 2 + 3, SYS_socket);
    LOAD(args[0]);
    for (int i = 0; i < 63; i++)
        if ((bits >> i) & 1) {
            add_rule(BPF_JMP | BPF_JEQ | BPF_K, 0, 1, (unsigned)i);
            YES();
        }
    NO(EAFNOSUPPORT);
    LOAD(nr);
}
static long socket_sort(const char *name)
{
    static const struct { const char *name; int n; } all[] = {{"AF_UNIX", AF_UNIX}, {"AF_LOCAL", AF_UNIX}, {"AF_INET", AF_INET}, {"AF_INET6", AF_INET6},
        {"AF_NETLINK", AF_NETLINK}, {"AF_PACKET", AF_PACKET}, {"AF_BLUETOOTH", AF_BLUETOOTH}, {"AF_ALG", AF_ALG}, {"AF_CAN", AF_CAN}, {"AF_VSOCK", AF_VSOCK},
        {"AF_QIPCRTR", AF_QIPCRTR}, {"AF_XDP", AF_XDP}, {"AF_KEY", AF_KEY}, {"AF_TIPC", AF_TIPC}};
    for (size_t i = 0; i < sizeof all / sizeof *all; i++)
        if (!strcmp(name, all[i].name))
            return all[i].n;
    return -1;
}

/* One part of a call has to be as said, or it is refused: when that part, with MASK on it, is
   (or isn't) VALUE. */
static void refuse_when(long nr, int part, unsigned mask, unsigned value, bool is)
{
    begin_rules();
    add_rule(BPF_JMP | BPF_JEQ | BPF_K, 0, 5, (unsigned)nr);
    add_rule(BPF_LD | BPF_W | BPF_ABS, 0, 0, (unsigned)(offsetof(struct seccomp_data, args) + 8 * (size_t)part));
    add_rule(BPF_ALU | BPF_AND | BPF_K, 0, 0, mask);
    add_rule(BPF_JMP | BPF_JEQ | BPF_K, is ? 0 : 1, is ? 1 : 0, value);
    NO(EPERM);
    LOAD(nr);
}
static void no_new_places(void)
{
    refuse_when(SYS_clone, 0, 0x7E020000, 0, false);
    begin_rules();
    add_rule(BPF_JMP | BPF_JEQ | BPF_K, 0, 1, SYS_clone3);
    NO(ENOSYS);                                 /* its parts can't be looked at, and programs then use the other */
    refuse_call(SYS_unshare);
    refuse_call(SYS_setns);
}
static void no_realtime(void)
{
    refuse_when(SYS_sched_setscheduler, 1, 0xF, SCHED_FIFO, true);
    refuse_when(SYS_sched_setscheduler, 1, 0xF, SCHED_RR, true);
    refuse_call(SYS_sched_setattr);
}
static void no_other_personality(void) { refuse_when(SYS_personality, 0, 0xFFFFFFFF, 0, false); }
static void no_setuid_files(void)
{
    static const struct { int nr, part; } all[] = {{SYS_chmod, 1}, {SYS_fchmod, 1}, {SYS_fchmodat, 2}, {452, 2}, {SYS_mkdir, 1}, {SYS_mknod, 1}};
    for (size_t i = 0; i < sizeof all / sizeof *all; i++)
        refuse_when(all[i].nr, all[i].part, 06000, 0, false);
}
static const char *no_made_code(void) { return went(prctl(65 /* PR_SET_MDWE */, 1UL, 0UL, 0UL, 0UL)); }

/* ---- Limits ---- */

static const char *limit_to(long which, long soft, long hard)
{
    struct rlimit r = {soft < 0 ? RLIM_INFINITY : (rlim_t)soft, hard < 0 ? RLIM_INFINITY : (rlim_t)hard};
    return went(setrlimit((int)which, &r));
}
static const char *be_nice(long n) { return went(setpriority(PRIO_PROCESS, 0, (int)n)); }
static const char *take_turns(long policy, long priority)
{
    struct sched_param p = {.sched_priority = (int)priority};
    return went(sched_setscheduler(0, (int)policy, &p));
}
static void make_files(long mask) { umask((mode_t)mask); }

/* ---- Sockets that are opened for it ---- */

static int opened[64];
static int opened_count;
/* SORT is 1 for a stream, 2 for single messages and 5 for messages in order. AT is a path, a
   port, or an address and a port. */
static const char *open_socket(long sort, const char *at, long mode, long owner, long group)
{
    union { struct sockaddr any; struct sockaddr_un un; struct sockaddr_in in; struct sockaddr_in6 in6; } a = {0};
    socklen_t size = 0;
    int one = 1, none = 0;
    if (*at == '/' || *at == '@') {
        a.un.sun_family = AF_UNIX;
        if (strlen(at) >= sizeof a.un.sun_path)
            return "Its name is too long";
        strcpy(a.un.sun_path, at);
        size = (socklen_t)(offsetof(struct sockaddr_un, sun_path) + strlen(at) + (*at == '/'));
        if (*at == '@')
            a.un.sun_path[0] = 0;
        else
            unlink(at);
    } else {
        char host[128];
        const char *port = strrchr(at, ':');
        snprintf(host, sizeof host, "%s", at);
        if (port)
            host[port++ - at] = 0;
        char *h = host;
        if (*h == '[') {
            h++;
            h[strcspn(h, "]")] = 0;
        }
        if (!port) {
            a.in6 = (struct sockaddr_in6){.sin6_family = AF_INET6, .sin6_port = htons((uint16_t)atoi(at)), .sin6_addr = in6addr_any};
            size = sizeof a.in6;
        } else if (inet_pton(AF_INET, h, &a.in.sin_addr) == 1) {
            a.in.sin_family = AF_INET;
            a.in.sin_port = htons((uint16_t)atoi(port));
            size = sizeof a.in;
        } else if (inet_pton(AF_INET6, h, &a.in6.sin6_addr) == 1) {
            a.in6.sin6_family = AF_INET6;
            a.in6.sin6_port = htons((uint16_t)atoi(port));
            size = sizeof a.in6;
        } else
            return "This isn't an address";
    }
    int fd = socket(a.any.sa_family, (int)sort | SOCK_CLOEXEC, 0);
    if (fd < 0 || opened_count == 64)
        return strerror(errno);
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    if (a.any.sa_family == AF_INET6)
        setsockopt(fd, IPPROTO_IPV6, IPV6_V6ONLY, &none, sizeof none);
    mode_t was = umask(0177);
    int wrong = bind(fd, &a.any, size);
    umask(was);
    if (!wrong && *at == '/')
        wrong = chown(at, (uid_t)owner, (gid_t)group) || chmod(at, (mode_t)mode);
    if (!wrong && sort != SOCK_DGRAM)
        wrong = listen(fd, 128);
    if (wrong)
        return strerror(errno);
    opened[opened_count++] = fd;
    return "";
}

/* ---- Running ---- */

static long my_number(void) { return getpid(); }
static void be_named(const char *name) { prctl(PR_SET_NAME, name, 0UL, 0UL, 0UL); }

/* The words and the surroundings come with a zero after each. */
static char **listed(const void *data, long length)
{
    char *all = malloc((size_t)length + 1), **out = malloc(((size_t)length + 1) * sizeof *out);
    long n = 0;
    memcpy(all, data, (size_t)length);
    for (long i = 0; i < length; i += (long)strlen(all + i) + 1)
        out[n++] = all + i;
    out[n] = NULL;
    return out;
}

/* Take on everything that was settled above, and become this program. Only comes back if
   that can't be done. */
static const char *become(const void *words, long words_length, const void *around, long around_length, bool in_full)
{
    char **w = listed(words, words_length), **e = listed(around, around_length);
    if (in_full) {
        struct __user_cap_header_struct h = {_LINUX_CAPABILITY_VERSION_3, 0};
        for (int i = 0; i < 41; i++)
            if (!(may >> i & 1) && prctl(PR_CAPBSET_DROP, (unsigned long)i, 0, 0, 0) && errno != EINVAL)
                return strerror(errno);
        if (setgroups((size_t)group_count, groups) || setresgid(gid, gid, gid))
            return strerror(errno);
        if (uid) {
            prctl(PR_SET_KEEPCAPS, 1UL, 0UL, 0UL, 0UL);
            if (setresuid(uid, uid, uid))
                return strerror(errno);
        }
        if (uid || always) {
            uint64_t has = uid ? always : may;
            struct __user_cap_data_struct d[2];
            if (!uid && syscall(SYS_capget, &h, d) == 0)
                has &= (uint64_t)d[1].permitted << 32 | d[0].permitted;
            for (int i = 0; i < 2; i++)
                d[i] = (struct __user_cap_data_struct){(unsigned)(has >> 32 * i), (unsigned)(has >> 32 * i), (unsigned)(always >> 32 * i)};
            if (syscall(SYS_capset, &h, d))
                return strerror(errno);
            for (int i = 0; i < 41; i++)
                if (always >> i & 1)
                    prctl(PR_CAP_AMBIENT, (unsigned long)PR_CAP_AMBIENT_RAISE, (unsigned long)i, 0UL, 0UL);
        }
        if ((no_more || (rules && (uid || !(may >> CAP_SYS_ADMIN & 1)))) && prctl(PR_SET_NO_NEW_PRIVS, 1UL, 0UL, 0UL, 0UL))
            return strerror(errno);
    }
    if (chdir(inside))
        return "Its folder isn't there";
    for (int i = 0; i < opened_count; i++) {    /* where it looks for them: from 3 on */
        if (opened[i] == 3 + i)
            fcntl(3 + i, F_SETFD, 0);
        else {
            for (int j = i + 1; j < opened_count; j++)
                if (opened[j] == 3 + i)
                    opened[j] = fcntl(opened[j], F_DUPFD_CLOEXEC, 100);
            dup2(opened[i], 3 + i);
        }
    }
    signal(SIGPIPE, SIG_DFL);
    if (in_full && rules) {
        YES();
        struct sock_fprog p = {rules, rule};
        if (prctl(PR_SET_SECCOMP, (unsigned long)SECCOMP_MODE_FILTER, &p, 0UL, 0UL))
            return strerror(errno);
    }
    execve(w[0], w, e);
    return strerror(errno);
}
/* The same for something to be done on the way. Gives how it ended. */
static long run_beside(const void *words, long words_length, const void *around, long around_length, bool in_full)
{
    int status;
    pid_t p = fork();
    if (p == 0) {
        opened_count = 0;
        if (!in_full)                           /* one that is to have all rights has them everywhere */
            go_outside();
        const char *why = become(words, words_length, around, around_length, in_full);
        fprintf(stderr, "%s. %s\n", (const char *)words, why);
        _exit(127);
    }
    if (p < 0 || waitpid(p, &status, 0) < 0)
        return 127;
    return WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
}
/* For a service whose first program ends and leaves another: what that leaves becomes ours,
   and so does knowing how it ended. */
static void adopt(void) { prctl(PR_SET_CHILD_SUBREAPER, 1UL, 0UL, 0UL, 0UL); }
/* The one that has been running longest of those it left, or 0. */
static long adopted(void)
{
    char name[64];
    long n = 0;
    snprintf(name, sizeof name, "/proc/self/task/%d/children", getpid());
    FILE *f = fopen(name, "re");
    if (f) {
        if (fscanf(f, "%ld", &n) != 1)
            n = 0;
        fclose(f);
    }
    return n;
}
/* Wait until it has ended, and give how, taking in any other that ends on the way. */
static long end_of(long pid)
{
    int status;
    pid_t p;
    while ((p = waitpid(-1, &status, 0)) != pid)
        if (p < 0 && errno != EINTR)
            return 1;
    return WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
}

/* All that is around this program, with a zero after each. */
extern char **environ;
static struct l66_bytes around_us(void)
{
    static char all[131072];
    size_t n = 0;
    for (char **e = environ; *e && n + strlen(*e) + 1 < sizeof all; e++) {
        strcpy(all + n, *e);
        n += strlen(*e) + 1;
    }
    return (struct l66_bytes){all, (long)n};
}

/* Wait for a device to come or go, or for so long. */
static void wait_for_device(long ms)
{
    static int fd = -1;
    char room[8192];
    if (fd < 0) {
        struct sockaddr_nl a = {.nl_family = AF_NETLINK, .nl_groups = 1};
        fd = socket(AF_NETLINK, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, NETLINK_KOBJECT_UEVENT);
        if (fd >= 0 && bind(fd, (struct sockaddr *)&a, sizeof a))
            ms = 1000;
    }
    struct pollfd p = {fd, POLLIN, 0};
    poll(&p, 1, (int)ms);
    while (recv(fd, room, sizeof room, 0) > 0)
        ;
}
static void rest(long ms) { poll(NULL, 0, (int)ms); }

/* ---- Hearing how it is ---- */

static int ear = -1, watched = -1;
static const char *listen_for_news(const char *path)
{
    struct sockaddr_un a = {.sun_family = AF_UNIX};
    int one = 1;
    if (strlen(path) >= sizeof a.sun_path)
        return "Its name is too long";
    strcpy(a.sun_path, path);
    unlink(path);
    ear = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (ear < 0 || bind(ear, (struct sockaddr *)&a, sizeof a) || chmod(path, 0666) || setsockopt(ear, SOL_SOCKET, SO_PASSCRED, &one, sizeof one))
        return strerror(errno);
    return "";
}
/* Go on as two: gives true in the one that watches the other, which belongs to neither. */
static bool watch_from_aside(void)
{
    pid_t me = getpid(), p = fork();
    if (p < 0)
        return false;
    if (p > 0) {
        waitpid(p, NULL, 0);
        if (ear >= 0)
            close(ear);
        return false;
    }
    if (fork())
        _exit(0);
    setsid();
    watched = (int)syscall(SYS_pidfd_open, me, 0);
    for (int i = 0; i < opened_count; i++)
        close(opened[i]);
    opened_count = 0;
    return true;
}
static char told[4096];
static long told_length;
/* Wait so long for news: 0 if none came, 1 if the service has ended, and 2 for some. */
static long next_news(long ms)
{
    for (;;) {
        struct pollfd p[2] = {{watched, POLLIN, 0}, {ear, POLLIN, 0}};
        int n = poll(p, 2, (int)ms);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            return 0;
        if (p[0].revents)
            return 1;
        struct iovec v = {told, sizeof told};
        union { char room[256]; struct cmsghdr first; } extra;
        struct msghdr m = {.msg_iov = &v, .msg_iovlen = 1, .msg_control = &extra, .msg_controllen = sizeof extra};
        ssize_t got = recvmsg(ear, &m, MSG_DONTWAIT | MSG_CMSG_CLOEXEC);
        if (got <= 0)
            continue;
        bool ours = false;
        for (struct cmsghdr *c = CMSG_FIRSTHDR(&m); c; c = CMSG_NXTHDR(&m, c)) {
            if (c->cmsg_level != SOL_SOCKET)
                continue;
            if (c->cmsg_type == SCM_CREDENTIALS) {
                struct ucred u;
                memcpy(&u, CMSG_DATA(c), sizeof u);
                ours = u.uid == 0 || u.uid == uid;
            } else if (c->cmsg_type == SCM_RIGHTS)      /* files to keep for it: we don't */
                for (size_t i = 0; i < (c->cmsg_len - CMSG_LEN(0)) / sizeof(int); i++) {
                    int fd;
                    memcpy(&fd, CMSG_DATA(c) + i * sizeof fd, sizeof fd);
                    close(fd);
                }
        }
        if (!ours)
            continue;
        told_length = got;
        return 2;
    }
}
static struct l66_bytes news_told(void) { return (struct l66_bytes){told, told_length}; }
static void give_up_on(long pid) { kill((pid_t)pid, SIGABRT); }
