/*
 * nlwifi - minimal nl80211 client (no libnl), for recovery/test ramdisks
 *
 *   nlwifi scan <iface>            trigger a scan and list BSSes
 *   nlwifi connect <iface> <ssid>  connect to an open network
 *   nlwifi disconnect <iface>
 *   nlwifi link <iface>            show the current BSS
 *
 * Build: arm-linux-gnueabihf-gcc -static -O2 -o nlwifi nlwifi.c
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <errno.h>
#include <net/if.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
#include <linux/genetlink.h>
#include <linux/netlink.h>
#include <linux/nl80211.h>

#define BUFSZ 65536

static int sock, family;
static uint32_t seqno = 1;
static uint32_t grp_scan, grp_mlme;

struct msg {
    char buf[4096];
    struct nlmsghdr *nh;
};

static void put_attr(struct msg *m, uint16_t type, const void *data, int len)
{
    struct nlattr *a = (void *)((char *)m->nh + NLMSG_ALIGN(m->nh->nlmsg_len));

    a->nla_type = type;
    a->nla_len = NLA_HDRLEN + len;
    memcpy((char *)a + NLA_HDRLEN, data, len);
    m->nh->nlmsg_len = NLMSG_ALIGN(m->nh->nlmsg_len) + NLA_ALIGN(a->nla_len);
}

static void put_u32(struct msg *m, uint16_t type, uint32_t v)
{
    put_attr(m, type, &v, 4);
}

static void msg_init(struct msg *m, int fam, int cmd, int flags)
{
    struct genlmsghdr *g;

    memset(m->buf, 0, sizeof(m->buf));
    m->nh = (void *)m->buf;
    m->nh->nlmsg_len = NLMSG_LENGTH(GENL_HDRLEN);
    m->nh->nlmsg_type = fam;
    m->nh->nlmsg_flags = NLM_F_REQUEST | flags;
    m->nh->nlmsg_seq = seqno++;
    g = NLMSG_DATA(m->nh);
    g->cmd = cmd;
    g->version = 1;
}

static int msg_send(struct msg *m)
{
    struct sockaddr_nl sa = { .nl_family = AF_NETLINK };

    return sendto(sock, m->buf, m->nh->nlmsg_len, 0, (void *)&sa, sizeof(sa));
}

typedef int (*attr_cb)(struct nlattr *tb[], int max, void *ctx);

static void parse(struct nlattr *tb[], int max, void *data, int len)
{
    struct nlattr *a;

    memset(tb, 0, sizeof(*tb) * (max + 1));
    for (a = data; len >= NLA_HDRLEN && a->nla_len >= NLA_HDRLEN &&
         a->nla_len <= len;
         len -= NLA_ALIGN(a->nla_len),
         a = (void *)((char *)a + NLA_ALIGN(a->nla_len))) {
        int t = a->nla_type & NLA_TYPE_MASK;

        if (t <= max) {
            tb[t] = a;
        }
    }
}

#define ADATA(a) ((void *)((char *)(a) + NLA_HDRLEN))
#define ALEN(a)  ((a)->nla_len - NLA_HDRLEN)

/* receive until DONE/ACK; call cb for each genl message's attributes */
static int recv_loop(int max, attr_cb cb, void *ctx, int want_cmd,
                     int timeout_ms)
{
    static char buf[BUFSZ];
    struct pollfd p = { .fd = sock, .events = POLLIN };

    for (;;) {
        int n;
        struct nlmsghdr *nh;

        if (poll(&p, 1, timeout_ms) <= 0) {
            return -ETIMEDOUT;
        }
        n = recv(sock, buf, sizeof(buf), 0);
        if (n < 0) {
            return -errno;
        }
        for (nh = (void *)buf; NLMSG_OK(nh, n); nh = NLMSG_NEXT(nh, n)) {
            if (nh->nlmsg_type == NLMSG_DONE) {
                return 0;
            }
            if (nh->nlmsg_type == NLMSG_ERROR) {
                struct nlmsgerr *e = NLMSG_DATA(nh);

                if (e->error || want_cmd < 0) {
                    return e->error;
                }
                continue;
            }
            {
                struct genlmsghdr *g = NLMSG_DATA(nh);
                struct nlattr *tb[NL80211_ATTR_MAX + 1 > CTRL_ATTR_MAX + 1 ?
                                  NL80211_ATTR_MAX + 1 : CTRL_ATTR_MAX + 1];
                int r;

                parse(tb, max, (char *)g + GENL_HDRLEN,
                      nh->nlmsg_len - NLMSG_LENGTH(GENL_HDRLEN));
                r = cb(tb, g->cmd, ctx);
                if (r || (want_cmd > 0 && g->cmd == want_cmd &&
                          !(nh->nlmsg_flags & NLM_F_MULTI))) {
                    return r;
                }
            }
        }
    }
}

static int family_cb(struct nlattr *tb[], int cmd, void *ctx)
{
    struct nlattr *g, *gt[CTRL_ATTR_MCAST_GRP_MAX + 1];
    int len;

    if (tb[CTRL_ATTR_FAMILY_ID]) {
        family = *(uint16_t *)ADATA(tb[CTRL_ATTR_FAMILY_ID]);
    }
    if (!tb[CTRL_ATTR_MCAST_GROUPS]) {
        return 0;
    }
    len = ALEN(tb[CTRL_ATTR_MCAST_GROUPS]);
    for (g = ADATA(tb[CTRL_ATTR_MCAST_GROUPS]); len >= NLA_HDRLEN;
         len -= NLA_ALIGN(g->nla_len),
         g = (void *)((char *)g + NLA_ALIGN(g->nla_len))) {
        parse(gt, CTRL_ATTR_MCAST_GRP_MAX, ADATA(g), ALEN(g));
        if (gt[CTRL_ATTR_MCAST_GRP_NAME] && gt[CTRL_ATTR_MCAST_GRP_ID]) {
            const char *n = ADATA(gt[CTRL_ATTR_MCAST_GRP_NAME]);
            uint32_t id = *(uint32_t *)ADATA(gt[CTRL_ATTR_MCAST_GRP_ID]);

            if (!strcmp(n, "scan")) {
                grp_scan = id;
            } else if (!strcmp(n, "mlme")) {
                grp_mlme = id;
            }
        }
    }
    return 0;
}

static void nl_init(void)
{
    struct msg m;
    struct sockaddr_nl sa = { .nl_family = AF_NETLINK };

    sock = socket(AF_NETLINK, SOCK_RAW, NETLINK_GENERIC);
    if (sock < 0 || bind(sock, (void *)&sa, sizeof(sa)) < 0) {
        perror("netlink");
        exit(1);
    }
    msg_init(&m, GENL_ID_CTRL, CTRL_CMD_GETFAMILY, 0);
    put_attr(&m, CTRL_ATTR_FAMILY_NAME, "nl80211", 8);
    msg_send(&m);
    recv_loop(CTRL_ATTR_MAX, family_cb, NULL, CTRL_CMD_NEWFAMILY, 2000);
    if (!family) {
        fprintf(stderr, "nl80211 not available\n");
        exit(1);
    }
}

static void join(uint32_t grp)
{
    setsockopt(sock, SOL_NETLINK, NETLINK_ADD_MEMBERSHIP, &grp, sizeof(grp));
}

static void print_ssid(const uint8_t *ie, int len)
{
    while (len >= 2 && ie[1] + 2 <= len) {
        if (ie[0] == 0) {
            printf("\"%.*s\"", ie[1], ie + 2);
            return;
        }
        len -= ie[1] + 2;
        ie += ie[1] + 2;
    }
    printf("\"\"");
}

static int bss_cb(struct nlattr *tb[], int cmd, void *ctx)
{
    struct nlattr *b[NL80211_BSS_MAX + 1];
    const uint8_t *mac;

    if (!tb[NL80211_ATTR_BSS]) {
        return 0;
    }
    parse(b, NL80211_BSS_MAX, ADATA(tb[NL80211_ATTR_BSS]),
          ALEN(tb[NL80211_ATTR_BSS]));
    if (!b[NL80211_BSS_BSSID]) {
        return 0;
    }
    mac = ADATA(b[NL80211_BSS_BSSID]);
    printf("%02x:%02x:%02x:%02x:%02x:%02x  %4u MHz  %4d dBm  ",
           mac[0], mac[1], mac[2], mac[3], mac[4], mac[5],
           b[NL80211_BSS_FREQUENCY] ?
               *(uint32_t *)ADATA(b[NL80211_BSS_FREQUENCY]) : 0,
           b[NL80211_BSS_SIGNAL_MBM] ?
               *(int32_t *)ADATA(b[NL80211_BSS_SIGNAL_MBM]) / 100 : 0);
    if (b[NL80211_BSS_INFORMATION_ELEMENTS]) {
        print_ssid(ADATA(b[NL80211_BSS_INFORMATION_ELEMENTS]),
                   ALEN(b[NL80211_BSS_INFORMATION_ELEMENTS]));
    }
    if (b[NL80211_BSS_STATUS]) {
        printf("  [%s]", *(uint32_t *)ADATA(b[NL80211_BSS_STATUS]) ==
               NL80211_BSS_STATUS_ASSOCIATED ? "associated" : "auth");
    }
    printf("\n");
    *(int *)ctx += 1;
    return 0;
}

static int event_cb(struct nlattr *tb[], int cmd, void *ctx)
{
    int *want = ctx;

    if (cmd == want[0] || (want[1] && cmd == want[1])) {
        want[2] = cmd;
        if (tb[NL80211_ATTR_STATUS_CODE]) {
            want[3] = *(uint16_t *)ADATA(tb[NL80211_ATTR_STATUS_CODE]);
        }
        return 1;
    }
    return 0;
}

static int dump_bss(int ifindex, int *count)
{
    struct msg m;

    msg_init(&m, family, NL80211_CMD_GET_SCAN, NLM_F_DUMP);
    put_u32(&m, NL80211_ATTR_IFINDEX, ifindex);
    msg_send(&m);
    return recv_loop(NL80211_ATTR_MAX, bss_cb, count, 0, 3000);
}

int main(int argc, char **argv)
{
    struct msg m;
    int ifindex, want[4] = { 0 }, count = 0, r;

    if (argc < 3) {
        fprintf(stderr, "usage: %s scan|connect|disconnect|link <iface> "
                "[ssid]\n", argv[0]);
        return 2;
    }
    ifindex = if_nametoindex(argv[2]);
    if (!ifindex) {
        fprintf(stderr, "%s: no such interface\n", argv[2]);
        return 1;
    }
    nl_init();

    if (!strcmp(argv[1], "scan")) {
        join(grp_scan);
        msg_init(&m, family, NL80211_CMD_TRIGGER_SCAN, NLM_F_ACK);
        put_u32(&m, NL80211_ATTR_IFINDEX, ifindex);
        msg_send(&m);
        want[0] = NL80211_CMD_NEW_SCAN_RESULTS;
        want[1] = NL80211_CMD_SCAN_ABORTED;
        r = recv_loop(NL80211_ATTR_MAX, event_cb, want, 0, 15000);
        if (r < 0 && r != -ETIMEDOUT) {
            fprintf(stderr, "scan: %s\n", strerror(-r));
            return 1;
        }
        if (want[2] == NL80211_CMD_SCAN_ABORTED) {
            fprintf(stderr, "scan aborted\n");
        }
        dump_bss(ifindex, &count);
        printf("%d BSS found\n", count);
        return 0;
    }
    if (!strcmp(argv[1], "link")) {
        dump_bss(ifindex, &count);
        return 0;
    }
    if (!strcmp(argv[1], "connect") && argc > 3) {
        join(grp_mlme);
        msg_init(&m, family, NL80211_CMD_CONNECT, NLM_F_ACK);
        put_u32(&m, NL80211_ATTR_IFINDEX, ifindex);
        put_attr(&m, NL80211_ATTR_SSID, argv[3], strlen(argv[3]));
        put_u32(&m, NL80211_ATTR_AUTH_TYPE, NL80211_AUTHTYPE_OPEN_SYSTEM);
        msg_send(&m);
        want[0] = NL80211_CMD_CONNECT;
        want[3] = -1;
        r = recv_loop(NL80211_ATTR_MAX, event_cb, want, 0, 20000);
        if (r < 0) {
            fprintf(stderr, "connect: %s\n", strerror(-r));
            return 1;
        }
        printf("connect: status %d (%s)\n", want[3],
               want[3] == 0 ? "connected" : "failed");
        return want[3] != 0;
    }
    if (!strcmp(argv[1], "disconnect")) {
        msg_init(&m, family, NL80211_CMD_DISCONNECT, NLM_F_ACK);
        put_u32(&m, NL80211_ATTR_IFINDEX, ifindex);
        put_u32(&m, NL80211_ATTR_REASON_CODE, 3);
        msg_send(&m);
        r = recv_loop(NL80211_ATTR_MAX, event_cb, want, -1, 3000);
        printf("disconnect: %s\n", r ? strerror(-r) : "ok");
        return r != 0;
    }
    fprintf(stderr, "bad command\n");
    return 2;
}
