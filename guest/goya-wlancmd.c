/*
 * goya-wlancmd IFACE "COMMAND": send an Android private driver command
 * (what wpa_supplicant's "DRIVER ..." does) to Marvell's sd8xxx driver.
 * The emulator uses it to switch the driver to the classic scan command.
 *
 * Freestanding (raw ARM EABI system calls, no C library), so it is a few
 * KiB and runs on any Android version.
 */
#define AF_INET          2
#define SOCK_DGRAM       2
#define SIOCDEVPRIVATE   0x89f0
#define IFNAMSIZ         16

#define NR_exit          1
#define NR_write         4
#define NR_ioctl         54
#define NR_socket        281

struct android_wifi_priv_cmd {
    char *buf;
    int used_len;
    int total_len;
};

struct ifreq_min {
    char name[IFNAMSIZ];
    void *data;
    char pad[12];
};

static long sys3(long nr, long a, long b, long c)
{
    register long r0 __asm__("r0") = a;
    register long r1 __asm__("r1") = b;
    register long r2 __asm__("r2") = c;
    register long r7 __asm__("r7") = nr;

    __asm__ volatile("svc #0" : "+r"(r0) : "r"(r1), "r"(r2), "r"(r7) : "memory");
    return r0;
}

static int len(const char *s)
{
    int n = 0;

    while (s[n]) {
        n++;
    }
    return n;
}

static void out(int fd, const char *s)
{
    sys3(NR_write, fd, (long)s, len(s));
}

static __attribute__((noreturn)) void quit(int code)
{
    sys3(NR_exit, code, 0, 0);
    for (;;) {
    }
}

static char buf[1024];

static int run(int argc, char **argv)
{
    struct android_wifi_priv_cmd pc;
    struct ifreq_min ifr;
    long s, r;
    int i;

    if (argc != 3) {
        out(2, "usage: goya-wlancmd IFACE \"COMMAND\"\n");
        return 2;
    }
    for (i = 0; argv[2][i] && i < (int)sizeof(buf) - 1; i++) {
        buf[i] = argv[2][i];
    }
    pc.buf = buf;
    pc.used_len = i + 1;
    pc.total_len = sizeof(buf);
    for (i = 0; i < (int)sizeof(ifr); i++) {
        ((char *)&ifr)[i] = 0;
    }
    for (i = 0; argv[1][i] && i < IFNAMSIZ - 1; i++) {
        ifr.name[i] = argv[1][i];
    }
    ifr.data = &pc;
    s = sys3(NR_socket, AF_INET, SOCK_DGRAM, 0);
    if (s < 0) {
        out(2, "goya-wlancmd: socket failed\n");
        return 1;
    }
    r = sys3(NR_ioctl, s, SIOCDEVPRIVATE + 1, (long)&ifr);
    if (r < 0) {
        out(2, "goya-wlancmd: ioctl failed\n");
        return 1;
    }
    buf[sizeof(buf) - 1] = 0;
    if ((unsigned char)buf[0] >= 32) {
        out(1, buf);
        out(1, "\n");
    }
    return 0;
}

/* entry: the kernel leaves argc at [sp], argv right after it */
__attribute__((naked, noreturn)) void _start(void)
{
    __asm__ volatile("mov r0, sp\n"
                     "bic sp, sp, #7\n"
                     "bl cstart\n");
}

__attribute__((used, noreturn)) void cstart(long *sp)
{
    quit(run((int)sp[0], (char **)(sp + 1)));
}
