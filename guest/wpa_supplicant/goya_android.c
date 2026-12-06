/* Bits of Android's libc/liblog/vendor driver lib for a static wpa_supplicant */
#include <stdio.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/uio.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <net/if.h>
#include "android/log.h"

static int log_fd = -2;

int __android_log_vprint(int prio, const char *tag, const char *fmt, va_list ap)
{
    char msg[1024];
    unsigned char p = prio;
    struct iovec iov[3];

    vsnprintf(msg, sizeof(msg), fmt, ap);
    if (log_fd == -2)
        log_fd = open("/dev/log/main", O_WRONLY | O_CLOEXEC);
    if (log_fd < 0) {
        fprintf(stderr, "%s: %s\n", tag, msg);
        return 0;
    }
    iov[0].iov_base = &p;
    iov[0].iov_len = 1;
    iov[1].iov_base = (void *)tag;
    iov[1].iov_len = strlen(tag) + 1;
    iov[2].iov_base = msg;
    iov[2].iov_len = strlen(msg) + 1;
    return writev(log_fd, iov, 3);
}

int __android_log_print(int prio, const char *tag, const char *fmt, ...)
{
    va_list ap;
    int r;

    va_start(ap, fmt);
    r = __android_log_vprint(prio, tag, fmt, ap);
    va_end(ap);
    return r;
}

/* the vendor's private "DRIVER ..." commands: answer MACADDR, accept the rest */
struct i802_bss { void *drv; void *next; int ifindex; unsigned long long wdev_id; char ifname[IFNAMSIZ + 1]; };

int wpa_driver_nl80211_driver_cmd(void *priv, char *cmd, char *buf, size_t buf_len)
{
    struct i802_bss *bss = priv;

    if (strcasecmp(cmd, "MACADDR") == 0) {
        struct ifreq ifr;
        int s = socket(AF_INET, SOCK_DGRAM, 0);
        unsigned char *m = (unsigned char *)ifr.ifr_hwaddr.sa_data;

        memset(&ifr, 0, sizeof(ifr));
        strncpy(ifr.ifr_name, bss->ifname, IFNAMSIZ - 1);
        if (s < 0 || ioctl(s, SIOCGIFHWADDR, &ifr) < 0) {
            if (s >= 0)
                close(s);
            return -1;
        }
        close(s);
        return snprintf(buf, buf_len, "Macaddr = %02x:%02x:%02x:%02x:%02x:%02x\n",
                        m[0], m[1], m[2], m[3], m[4], m[5]);
    }
    return 0;
}

#include <sys/syscall.h>
#include <linux/capability.h>
int capset(cap_user_header_t h, const cap_user_data_t d)
{
    return syscall(SYS_capset, h, d);
}

