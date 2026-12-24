/*
 * What tunnel.l66 asks of the kernel, which does all of the secret writing by itself. Each
 * request is a message with a number and pieces, some of which have pieces of their own.
 */
#ifndef MONDAS_TUNNEL_H
#define MONDAS_TUNNEL_H

#include <arpa/inet.h>
#include <errno.h>
#include <linux/genetlink.h>
#include <linux/if_addr.h>
#include <linux/if_link.h>
#include <linux/rtnetlink.h>
#include <linux/wireguard.h>
#include <net/if.h>
#include <netdb.h>
#include <poll.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

static char whole[65536] __attribute__((aligned(8)));
static struct nlmsghdr *const message = (struct nlmsghdr *)whole;
static char why_not[200];

static struct nlattr *piece(int sort, const void *data, size_t size)
{
    struct nlattr *a = (struct nlattr *)(whole + NLMSG_ALIGN(message->nlmsg_len));
    a->nla_type = (uint16_t)sort;
    a->nla_len = (uint16_t)(NLA_HDRLEN + size);
    memset((char *)a + NLA_HDRLEN, 0, NLA_ALIGN(size));
    if (size)
        memcpy((char *)a + NLA_HDRLEN, data, size);
    message->nlmsg_len = NLMSG_ALIGN(message->nlmsg_len) + NLA_HDRLEN + (uint32_t)NLA_ALIGN(size);
    return a;
}
static struct nlattr *opens(int sort) { return piece(sort | NLA_F_NESTED, NULL, 0); }
static void shuts(struct nlattr *a) { a->nla_len = (uint16_t)(whole + message->nlmsg_len - (char *)a); }

static void begin_message(int sort, int flags, const void *first, size_t size)
{
    memset(whole, 0, 256);
    message->nlmsg_type = (uint16_t)sort;
    message->nlmsg_flags = (uint16_t)(NLM_F_REQUEST | NLM_F_ACK | flags);
    message->nlmsg_len = NLMSG_LENGTH((uint32_t)size);
    memcpy(NLMSG_DATA(message), first, size);
}

/* Send it, and wait to hear how it went: 0, or what was wrong. ANSWER is for what comes
   before that, if anything does. */
static int asked(int sort, void *answer, size_t room, size_t *got)
{
    static char back[65536] __attribute__((aligned(8)));
    int s = socket(AF_NETLINK, SOCK_RAW | SOCK_CLOEXEC, sort), result = -1;
    struct timeval patience = {5, 0};
    if (s < 0)
        return errno;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &patience, sizeof patience);
    if (send(s, message, message->nlmsg_len, 0) < 0)
        result = errno;
    while (result < 0) {
        ssize_t n = recv(s, back, sizeof back, 0);
        if (n < 0) {
            result = errno == EINTR ? -1 : errno;
            continue;
        }
        for (struct nlmsghdr *m = (struct nlmsghdr *)back; NLMSG_OK(m, n); m = NLMSG_NEXT(m, n)) {
            if (m->nlmsg_type == NLMSG_ERROR) {
                result = -((struct nlmsgerr *)NLMSG_DATA(m))->error;
            } else if (m->nlmsg_type == NLMSG_DONE) {
                result = 0;
            } else if (answer && *got + m->nlmsg_len <= room) {
                memcpy((char *)answer + *got, m, m->nlmsg_len);
                *got += NLMSG_ALIGN(m->nlmsg_len);
            }
        }
    }
    close(s);
    return result;
}

static const char *said(int wrong)
{
    if (!wrong)
        return "";
    snprintf(why_not, sizeof why_not, "%s", wrong == EPERM ? "Only the administrator can do that" : wrong == EOPNOTSUPP ? "The kernel has no WireGuard" : strerror(wrong));
    return why_not;
}

/* ---- The tunnel itself ---- */

static const char *link_make(const char *name)
{
    struct ifinfomsg i = {.ifi_family = AF_UNSPEC};
    begin_message(RTM_NEWLINK, NLM_F_CREATE | NLM_F_EXCL, &i, sizeof i);
    piece(IFLA_IFNAME, name, strlen(name) + 1);
    struct nlattr *info = opens(IFLA_LINKINFO);
    piece(IFLA_INFO_KIND, "wireguard", 9);
    shuts(info);
    return said(asked(NETLINK_ROUTE, NULL, 0, NULL));
}
static const char *link_remove(const char *name)
{
    struct ifinfomsg i = {.ifi_family = AF_UNSPEC, .ifi_index = (int)if_nametoindex(name)};
    if (!i.ifi_index)
        return "";
    begin_message(RTM_DELLINK, 0, &i, sizeof i);
    return said(asked(NETLINK_ROUTE, NULL, 0, NULL));
}
static bool link_there(const char *name) { return if_nametoindex(name) != 0; }
static const char *link_up(const char *name, long most)
{
    struct ifinfomsg i = {.ifi_family = AF_UNSPEC, .ifi_index = (int)if_nametoindex(name), .ifi_flags = IFF_UP, .ifi_change = IFF_UP};
    uint32_t mtu = (uint32_t)most;
    begin_message(RTM_NEWLINK, 0, &i, sizeof i);
    piece(IFLA_MTU, &mtu, sizeof mtu);
    return said(asked(NETLINK_ROUTE, NULL, 0, NULL));
}

/* "10.2.0.2/32" in parts. Gives how many bytes the address has, or 0. */
static int address_of(const char *text, uint8_t *to, int *bits)
{
    char copy[64];
    snprintf(copy, sizeof copy, "%s", text);
    char *slash = strchr(copy, '/'), *end = NULL;
    if (slash)
        *slash = 0;
    int size = inet_pton(AF_INET, copy, to) == 1 ? 4 : inet_pton(AF_INET6, copy, to) == 1 ? 16 : 0;
    *bits = slash ? (int)strtol(slash + 1, &end, 10) : size * 8;
    return *bits < 0 || *bits > size * 8 || (end && (*end || end == slash + 1)) ? 0 : size;
}

static const char *address_add(const char *name, const char *text)
{
    uint8_t a[16];
    int bits, size = address_of(text, a, &bits);
    struct ifaddrmsg i = {.ifa_family = size == 4 ? AF_INET : AF_INET6, .ifa_prefixlen = (uint8_t)bits, .ifa_index = if_nametoindex(name)};
    if (!size)
        return "Not an address";
    begin_message(RTM_NEWADDR, NLM_F_CREATE | NLM_F_REPLACE, &i, sizeof i);
    piece(IFA_LOCAL, a, (size_t)size);
    piece(IFA_ADDRESS, a, (size_t)size);
    return said(asked(NETLINK_ROUTE, NULL, 0, NULL));
}

/* Are the first BITS of two addresses the same? */
static bool begins_same(const uint8_t *a, const uint8_t *b, int bits)
{
    int all = bits / 8, rest = bits % 8;
    return !memcmp(a, b, (size_t)all) && (!rest || !((a[all] ^ b[all]) >> (8 - rest)));
}

/* A way to some addresses: through a link, or with NAME "" by whichever way it would go
   if there were no tunnel, which is found by asking the kernel. ADDS, or else takes it away. */
static const char *route_set(const char *text, const char *name, long adds)
{
    uint8_t to[16], through[16];
    int bits, size = address_of(text, to, &bits), out = *name ? (int)if_nametoindex(name) : 0, has_way = 0;
    if (!size)
        return "Not an address";
    int family = size == 4 ? AF_INET : AF_INET6;
    if (!*name && adds) {
        static char back[65536] __attribute__((aligned(8)));
        size_t got = 0;
        struct rtmsg r = {.rtm_family = (unsigned char)family};
        int most_far = 1 << 30, longest = -1, own = (int)if_nametoindex("tunnel");
        begin_message(RTM_GETROUTE, NLM_F_DUMP, &r, sizeof r);
        int wrong = asked(NETLINK_ROUTE, back, sizeof back, &got);
        if (wrong)
            return said(wrong);
        /* The one that says most about where it goes counts, and then the nearest. The
           tunnel's own don't, nor what was set here before. */
        long left = (long)got;
        for (struct nlmsghdr *m = (struct nlmsghdr *)back; NLMSG_OK(m, left); m = NLMSG_NEXT(m, left)) {
            struct rtmsg *is = NLMSG_DATA(m);
            int n = (int)RTM_PAYLOAD(m), link = 0, far = 0, way = 0;
            uint8_t gate[16] = {0}, goes[16] = {0};
            if (is->rtm_family != family || is->rtm_dst_len == size * 8 || is->rtm_table != RT_TABLE_MAIN || is->rtm_type != RTN_UNICAST)
                continue;
            for (struct rtattr *a = RTM_RTA(is); RTA_OK(a, n); a = RTA_NEXT(a, n)) {
                if (a->rta_type == RTA_OIF)
                    memcpy(&link, RTA_DATA(a), 4);
                if (a->rta_type == RTA_DST && RTA_PAYLOAD(a) == (size_t)size)
                    memcpy(goes, RTA_DATA(a), (size_t)size);
                if (a->rta_type == RTA_PRIORITY)
                    memcpy(&far, RTA_DATA(a), 4);
                if (a->rta_type == RTA_GATEWAY && RTA_PAYLOAD(a) == (size_t)size) {
                    memcpy(gate, RTA_DATA(a), (size_t)size);
                    way = 1;
                }
            }
            if (link && link != own && begins_same(goes, to, is->rtm_dst_len) && (is->rtm_dst_len > longest || (is->rtm_dst_len == longest && far < most_far))) {
                longest = is->rtm_dst_len;
                most_far = far;
                out = link;
                has_way = way;
                memcpy(through, gate, sizeof through);
            }
        }
        if (!out)
            return "There is no way out yet";
    }
    struct rtmsg r = {.rtm_family = (unsigned char)family, .rtm_dst_len = (unsigned char)bits, .rtm_table = RT_TABLE_MAIN,
                      .rtm_protocol = RTPROT_STATIC, .rtm_scope = adds ? has_way ? RT_SCOPE_UNIVERSE : RT_SCOPE_LINK : RT_SCOPE_NOWHERE, .rtm_type = RTN_UNICAST};
    if (family == AF_INET6)
        r.rtm_scope = RT_SCOPE_UNIVERSE;
    begin_message(adds ? RTM_NEWROUTE : RTM_DELROUTE, adds ? NLM_F_CREATE | NLM_F_REPLACE : 0, &r, sizeof r);
    piece(RTA_DST, to, (size_t)size);
    if (out)
        piece(RTA_OIF, &out, 4);
    if (has_way)
        piece(RTA_GATEWAY, through, (size_t)size);
    int wrong = asked(NETLINK_ROUTE, NULL, 0, NULL);
    return !adds && wrong == ESRCH ? "" : said(wrong);
}

/* ---- Its keys and its other end ---- */

static int wireguard_number(void)
{
    static char back[4096] __attribute__((aligned(8)));
    size_t got = 0;
    struct genlmsghdr g = {.cmd = CTRL_CMD_GETFAMILY, .version = 1};
    begin_message(GENL_ID_CTRL, 0, &g, sizeof g);
    piece(CTRL_ATTR_FAMILY_NAME, WG_GENL_NAME, sizeof WG_GENL_NAME);
    if (asked(NETLINK_GENERIC, back, sizeof back, &got) || !got)
        return 0;
    struct nlmsghdr *m = (struct nlmsghdr *)back;
    for (char *at = (char *)NLMSG_DATA(m) + GENL_HDRLEN; at + NLA_HDRLEN <= back + m->nlmsg_len;) {
        struct nlattr *a = (struct nlattr *)at;
        if (a->nla_type == CTRL_ATTR_FAMILY_ID)
            return *(uint16_t *)(at + NLA_HDRLEN);
        if (a->nla_len < NLA_HDRLEN)
            break;
        at += NLA_ALIGN(a->nla_len);
    }
    return 0;
}

/* 32 bytes in base 64, as keys are written. */
static bool key_of(const char *text, uint8_t *key)
{
    static const char letters[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    uint32_t bits = 0;
    int at = 0;
    if (strlen(text) != 44 || text[43] != '=')
        return false;
    for (int i = 0; i < 43; i++) {
        const char *l = strchr(letters, text[i]);
        if (!l || !*l)
            return false;
        bits = bits << 6 | (uint32_t)(l - letters);
        if (i % 4 == 3) {
            key[at++] = (uint8_t)(bits >> 16);
            key[at++] = (uint8_t)(bits >> 8);
            key[at++] = (uint8_t)bits;
        }
    }
    key[at++] = (uint8_t)(bits >> 10);
    key[at++] = (uint8_t)(bits >> 2);
    return true;
}

/* The address of the other end by its name, as "1.2.3.4". IPv4 first. */
static const char *address_found(const char *host)
{
    static char text[64];
    struct addrinfo want = {.ai_socktype = SOCK_DGRAM}, *all = NULL, *best;
    *text = 0;
    if (getaddrinfo(host, NULL, &want, &all))
        return "";
    for (best = all; best && best->ai_family != AF_INET; best = best->ai_next) {
    }
    best = best ? best : all;
    getnameinfo(best->ai_addr, best->ai_addrlen, text, sizeof text, NULL, 0, NI_NUMERICHOST);
    freeaddrinfo(all);
    return text;
}

static char key_mine[64], key_theirs[64], key_shared[64];
static void tunnel_keys(const char *mine, const char *theirs, const char *shared)
{
    snprintf(key_mine, sizeof key_mine, "%s", mine);
    snprintf(key_theirs, sizeof key_theirs, "%s", theirs);
    snprintf(key_shared, sizeof key_shared, "%s", shared);
}

/* ALLOWED has a space after each. */
static const char *tunnel_set(const char *name, const char *address, long port, const char *allowed, long alive, long listens)
{
    int family = wireguard_number(), bits;
    uint8_t mine[32], theirs[32], shared[32] = {0}, to[16];
    if (!family)
        return "The kernel has no WireGuard";
    if (!key_of(key_mine, mine))
        return "PrivateKey. Not a key";
    if (!key_of(key_theirs, theirs))
        return "PublicKey. Not a key";
    if (*key_shared && !key_of(key_shared, shared))
        return "PresharedKey. Not a key";
    struct genlmsghdr g = {.cmd = WG_CMD_SET_DEVICE, .version = WG_GENL_VERSION};
    uint32_t flags = WGDEVICE_F_REPLACE_PEERS, peer_flags = WGPEER_F_REPLACE_ALLOWEDIPS;
    uint16_t every = (uint16_t)alive, on = (uint16_t)listens;
    begin_message(family, 0, &g, sizeof g);
    piece(WGDEVICE_A_IFNAME, name, strlen(name) + 1);
    piece(WGDEVICE_A_PRIVATE_KEY, mine, 32);
    piece(WGDEVICE_A_FLAGS, &flags, 4);
    if (on)
        piece(WGDEVICE_A_LISTEN_PORT, &on, 2);
    struct nlattr *peers = opens(WGDEVICE_A_PEERS), *peer = opens(0);
    piece(WGPEER_A_PUBLIC_KEY, theirs, 32);
    piece(WGPEER_A_PRESHARED_KEY, shared, 32);
    piece(WGPEER_A_FLAGS, &peer_flags, 4);
    int size = address_of(address, to, &bits);
    if (size == 4) {
        struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons((uint16_t)port)};
        memcpy(&a.sin_addr, to, 4);
        piece(WGPEER_A_ENDPOINT, &a, sizeof a);
    } else if (size == 16) {
        struct sockaddr_in6 a = {.sin6_family = AF_INET6, .sin6_port = htons((uint16_t)port)};
        memcpy(&a.sin6_addr, to, 16);
        piece(WGPEER_A_ENDPOINT, &a, sizeof a);
    }
    piece(WGPEER_A_PERSISTENT_KEEPALIVE_INTERVAL, &every, 2);
    struct nlattr *ips = opens(WGPEER_A_ALLOWEDIPS);
    char copy[4096], *rest = NULL;
    snprintf(copy, sizeof copy, "%s", allowed);
    for (char *w = strtok_r(copy, " ", &rest); w && message->nlmsg_len < 60000; w = strtok_r(NULL, " ", &rest)) {
        if (!(size = address_of(w, to, &bits)))
            return "AllowedIPs. Not an address";
        uint16_t f = size == 4 ? AF_INET : AF_INET6;
        uint8_t mask = (uint8_t)bits;
        struct nlattr *one = opens(0);
        piece(WGALLOWEDIP_A_FAMILY, &f, 2);
        piece(WGALLOWEDIP_A_IPADDR, to, (size_t)size);
        piece(WGALLOWEDIP_A_CIDR_MASK, &mask, 1);
        shuts(one);
    }
    shuts(ips);
    shuts(peer);
    shuts(peers);
    int wrong = asked(NETLINK_GENERIC, NULL, 0, NULL);
    explicit_bzero(whole, sizeof whole);
    explicit_bzero(mine, sizeof mine);
    explicit_bzero(shared, sizeof shared);
    return said(wrong);
}

/* How many seconds ago both ends last agreed on a key, or -1 if they never have. */
static long tunnel_heard(const char *name)
{
    static char back[65536] __attribute__((aligned(8)));
    size_t got = 0;
    int family = wireguard_number();
    struct genlmsghdr g = {.cmd = WG_CMD_GET_DEVICE, .version = WG_GENL_VERSION};
    long found = -1;
    if (!family)
        return -1;
    begin_message(family, NLM_F_DUMP, &g, sizeof g);
    piece(WGDEVICE_A_IFNAME, name, strlen(name) + 1);
    if (!asked(NETLINK_GENERIC, back, sizeof back, &got) && got) {
        struct nlmsghdr *m = (struct nlmsghdr *)back;
        char *end = back + m->nlmsg_len;
        for (char *a = (char *)NLMSG_DATA(m) + GENL_HDRLEN; a + 4 <= end && ((struct nlattr *)a)->nla_len >= 4; a += NLA_ALIGN(((struct nlattr *)a)->nla_len))
            if ((((struct nlattr *)a)->nla_type & NLA_TYPE_MASK) == WGDEVICE_A_PEERS)
                for (char *p = a + 8; p + 4 <= a + ((struct nlattr *)a)->nla_len && ((struct nlattr *)p)->nla_len >= 4; p += NLA_ALIGN(((struct nlattr *)p)->nla_len))
                    if ((((struct nlattr *)p)->nla_type & NLA_TYPE_MASK) == WGPEER_A_LAST_HANDSHAKE_TIME) {
                        int64_t when;
                        memcpy(&when, p + 4, 8);
                        if (when)
                            found = (long)(time(NULL) - when);
                    }
    }
    explicit_bzero(back, sizeof back);
    return found < -1 ? 0 : found;
}

/* ---- Waiting ---- */

static volatile sig_atomic_t told_to_stop;
static void stop_told(int s) { (void)s; told_to_stop = 1; }

/* Until a route or an address changes, or that many seconds, or it is told to stop. */
static long wait_for_change(long seconds)
{
    static int s = -1;
    char back[8192];
    if (s < 0) {
        struct sockaddr_nl a = {.nl_family = AF_NETLINK, .nl_groups = RTMGRP_IPV4_ROUTE | RTMGRP_IPV4_IFADDR | RTMGRP_LINK};
        struct sigaction act = {.sa_handler = stop_told};
        sigaction(SIGTERM, &act, NULL);
        sigaction(SIGINT, &act, NULL);
        sigaction(SIGHUP, &act, NULL);
        s = socket(AF_NETLINK, SOCK_RAW | SOCK_CLOEXEC | SOCK_NONBLOCK, NETLINK_ROUTE);
        bind(s, (struct sockaddr *)&a, sizeof a);
    }
    struct pollfd p = {s, POLLIN, 0};
    if (!told_to_stop && poll(&p, 1, seconds < 0 ? -1 : (int)seconds * 1000) > 0) {
        /* Several come together, so let them all come. */
        usleep(300000);
        while (recv(s, back, sizeof back, 0) > 0) {
        }
        return told_to_stop ? 0 : 1;
    }
    return told_to_stop ? 0 : 2;
}

#endif
