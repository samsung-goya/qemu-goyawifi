/*
 * goya-input: host keyboard for the emulated Galaxy Tab 3 Lite.
 *
 * QEMU's goyawifi machine sends every host key that isn't one of the
 * tablet's four buttons down UART2 (0xd4018000) as 3-byte records
 *   0xa5, code & 0xff, down << 7 | code >> 8      (Linux key codes)
 * This helper turns them into a uinput keyboard, so TWRP and Android get a
 * normal hardware keyboard.  Esc is sent as Back.
 *
 * The emulated accelerometer comes the same way, as 4-byte records
 *   0xa6, axis (0-2), value (int16 LE, 1/100 m/s^2)
 * and becomes the ABS_X/Y/Z of a second uinput device,
 * "goyawifi-emulator-sensors", which the emulator's sensors HAL reads.
 *
 * The emulated GPS position comes as 6-byte records
 *   0xa7, field, value (int32 LE)
 * fields 0 latitude and 1 longitude (1e-7 degrees), 2 altitude (cm),
 * 3 speed (cm/s), 4 bearing (1/100 degree), 5 accuracy (cm; ends a fix).
 * They become ABS_X..ABS_RZ of a third device, "goyawifi-emulator-gps",
 * with a SYN_REPORT after each complete fix; the emulator's GPS HAL
 * (gps-goya.c) reads it.
 *
 * With --modem it also plays a GSM modem for CM11's reference RIL (see
 * goya-modem.c), controlled from the host by 0xa8, length, text records.
 *
 * Runs on the vendor 3.4 kernel (CM11, ttyS2) and the 4.19 one (TWRP, ttyS1):
 * the UART is found by its address, not its name.
 */
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <termios.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <linux/input.h>
#include <linux/uinput.h>

#define UART_ADDR 0xd4018000ul

#include "goya-modem.c"

static int find_uart(char *path, size_t len)
/* path must hold 300 bytes */
{
    DIR *d = opendir("/sys/class/tty");
    struct dirent *e;
    int found = 0;

    if (!d) {
        return 0;
    }
    while (!found && (e = readdir(d))) {
        char f[300], buf[64];
        FILE *fp;

        if (strncmp(e->d_name, "ttyS", 4)) {
            continue;
        }
        snprintf(f, sizeof(f), "/sys/class/tty/%s/iomem_base", e->d_name);
        fp = fopen(f, "r");
        if (!fp) {
            continue;
        }
        if (fgets(buf, sizeof(buf), fp) &&
            strtoul(buf, NULL, 0) == UART_ADDR) {
            /* Android keeps device nodes in /dev, so does TWRP */
            snprintf(path, len, "/dev/%s", e->d_name);
            found = 1;
        }
        fclose(fp);
    }
    closedir(d);
    return found;
}

static int open_uinput(void)
{
    static const char *nodes[] = { "/dev/uinput", "/dev/input/uinput",
                                   "/dev/misc/uinput" };
    int fd = -1, i;

    for (i = 0; i < 3 && fd < 0; i++) {
        fd = open(nodes[i], O_WRONLY | O_NONBLOCK);
    }
    if (fd < 0) {
        perror("uinput");
    }
    return fd;
}

#ifndef INPUT_PROP_ACCELEROMETER
#define INPUT_PROP_ACCELEROMETER 0x06
#endif
#ifndef UI_SET_PROPBIT
#define UI_SET_PROPBIT _IOW(UINPUT_IOCTL_BASE, 110, int)
#endif

static int make_sensors(void)
{
    struct uinput_user_dev u;
    int fd = open_uinput(), i;

    if (fd < 0) {
        return -1;
    }
    ioctl(fd, UI_SET_EVBIT, EV_ABS);
    ioctl(fd, UI_SET_EVBIT, EV_SYN);
    ioctl(fd, UI_SET_PROPBIT, INPUT_PROP_ACCELEROMETER);
    memset(&u, 0, sizeof(u));
    for (i = ABS_X; i <= ABS_Z; i++) {
        ioctl(fd, UI_SET_ABSBIT, i);
        u.absmin[i] = -32768;
        u.absmax[i] = 32767;
    }
    snprintf(u.name, sizeof(u.name), "goyawifi-emulator-sensors");
    u.id.bustype = BUS_VIRTUAL;
    u.id.vendor = 0x1d6b;
    u.id.product = 0x0105;
    u.id.version = 1;
    if (write(fd, &u, sizeof(u)) != sizeof(u) || ioctl(fd, UI_DEV_CREATE) < 0) {
        perror("uinput create (sensors)");
        close(fd);
        return -1;
    }
    return fd;
}

/* GPS position device: ignored by Android's input stack like the sensors
 * one (accelerometer property), read only by gps-goya.c */
static int make_gps(void)
{
    struct uinput_user_dev u;
    int fd = open_uinput(), i;

    if (fd < 0) {
        return -1;
    }
    ioctl(fd, UI_SET_EVBIT, EV_ABS);
    ioctl(fd, UI_SET_EVBIT, EV_SYN);
    ioctl(fd, UI_SET_PROPBIT, INPUT_PROP_ACCELEROMETER);
    memset(&u, 0, sizeof(u));
    /* no range: 3.4's uinput computes max - min in an int, so a full
     * 32-bit range is refused (EINVAL); min = max = 0 skips that check and
     * the input core passes values through unclamped */
    for (i = ABS_X; i <= ABS_RZ; i++) {
        ioctl(fd, UI_SET_ABSBIT, i);
    }
    snprintf(u.name, sizeof(u.name), "goyawifi-emulator-gps");
    u.id.bustype = BUS_VIRTUAL;
    u.id.vendor = 0x1d6b;
    u.id.product = 0x0106;
    u.id.version = 1;
    if (write(fd, &u, sizeof(u)) != sizeof(u) || ioctl(fd, UI_DEV_CREATE) < 0) {
        perror("uinput create (gps)");
        close(fd);
        return -1;
    }
    return fd;
}

static int make_keyboard(void)
{
    struct uinput_user_dev u;
    int fd = open_uinput(), i;

    if (fd < 0) {
        return -1;
    }
    ioctl(fd, UI_SET_EVBIT, EV_KEY);
    ioctl(fd, UI_SET_EVBIT, EV_SYN);
    ioctl(fd, UI_SET_EVBIT, EV_REP);        /* kernel auto-repeat */
    for (i = 1; i < 256; i++) {
        ioctl(fd, UI_SET_KEYBIT, i);
    }
    memset(&u, 0, sizeof(u));
    snprintf(u.name, sizeof(u.name), "goyawifi-emulator-keyboard");
    u.id.bustype = BUS_VIRTUAL;
    u.id.vendor = 0x1d6b;
    u.id.product = 0x0104;
    u.id.version = 1;
    if (write(fd, &u, sizeof(u)) != sizeof(u) || ioctl(fd, UI_DEV_CREATE) < 0) {
        perror("uinput create");
        close(fd);
        return -1;
    }
    return fd;
}

static void emit(int fd, int type, int code, int value)
{
    struct input_event ev;

    memset(&ev, 0, sizeof(ev));
    ev.type = type;
    ev.code = code;
    ev.value = value;
    if (write(fd, &ev, sizeof(ev)) < 0) {
        /* nothing useful to do */
    }
}

int main(int argc, char **argv)
{
    char tty[300];
    struct termios t;
    unsigned char rec[260];
    int n = 0, len = 3, ufd, afd, gfd, sfd, bg = 0, modem = 0, i;

    tty[0] = 0;
    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--daemon")) {
            bg = 1;
        } else if (!strcmp(argv[i], "--modem")) {
            modem = 1;
        } else {
            snprintf(tty, sizeof(tty), "%s", argv[i]);
        }
    }
    if (!tty[0] && !find_uart(tty, sizeof(tty))) {
        /* no iomem_base in sysfs (older kernels): the 3.4 kernel names
         * UART2 ttyS2, the 4.19 one ttyS1 (and has no ttyS2) */
        snprintf(tty, sizeof(tty), access("/sys/class/tty/ttyS2", F_OK) ?
                 "/dev/ttyS1" : "/dev/ttyS2");
    }
    if (0) {
        fprintf(stderr, "goya-input: UART2 not found\n");
        return 1;
    }
    sfd = open(tty, O_RDONLY | O_NOCTTY);
    if (sfd < 0) {
        perror(tty);
        return 1;
    }
    tcgetattr(sfd, &t);
    cfmakeraw(&t);
    cfsetispeed(&t, B115200);
    cfsetospeed(&t, B115200);
    t.c_cc[VMIN] = 1;
    t.c_cc[VTIME] = 0;
    tcsetattr(sfd, TCSANOW, &t);

    ufd = make_keyboard();
    if (ufd < 0) {
        return 1;
    }
    afd = make_sensors();
    gfd = make_gps();
    fprintf(stderr, "goya-input: %s -> uinput keyboard\n", tty);
    if (modem && modem_init("/dev/socket/goya-modem") < 0) {
        perror("goya-input: /dev/socket/goya-modem");
        modem = 0;
    }
    if (bg && daemon(0, 0) < 0) {
        return 1;
    }

    for (;;) {
        unsigned char in[64];
        struct pollfd pf[3];
        int np, k, r;

        pf[0].fd = sfd;
        pf[0].events = POLLIN;
        np = 1 + (modem ? modem_pollfds(pf + 1) : 0);
        r = poll(pf, np, modem ? 300 : -1);
        if (modem) {
            if (r > 0) {
                modem_poll(pf + 1, np - 1);
            }
            modem_tick();
        }
        if (r <= 0 || !(pf[0].revents & (POLLIN | POLLHUP | POLLERR))) {
            continue;
        }
        r = read(sfd, in, sizeof(in));
        if (r <= 0) {
            if (r < 0 && errno == EINTR) {
                continue;
            }
            sleep(1);
            continue;
        }
        for (k = 0; k < r; k++) {
        unsigned char c = in[k];
        int code;

        if (n == 0) {
            if (c == 0xa5) {
                len = 3;
            } else if (c == 0xa6) {
                len = 4;
            } else if (c == 0xa7) {
                len = 6;
            } else if (c == 0xa8) {
                len = 2;                    /* then the length byte says */
            } else {
                continue;                   /* resync */
            }
        }
        rec[n++] = c;
        if (rec[0] == 0xa8 && n == 2) {
            len = 2 + rec[1];
        }
        if (n < len) {
            continue;
        }
        n = 0;
        if (rec[0] == 0xa8) {
            rec[len] = 0;
            if (modem) {
                modem_host((const char *)rec + 2);
            }
            continue;
        }
        if (rec[0] == 0xa7) {
            if (gfd >= 0 && rec[1] <= 5) {
                int v = rec[2] | rec[3] << 8 | rec[4] << 16 | rec[5] << 24;

                /* ABS_X..ABS_Z, then ABS_RX..ABS_RZ */
                emit(gfd, EV_ABS, rec[1] < 3 ? ABS_X + rec[1] : ABS_RX + rec[1] - 3, v);
                if (rec[1] == 5) {
                    emit(gfd, EV_SYN, SYN_REPORT, 0);
                }
            }
            continue;
        }
        if (rec[0] == 0xa6) {
            if (afd >= 0 && rec[1] <= 2) {
                emit(afd, EV_ABS, ABS_X + rec[1], (short)(rec[2] | rec[3] << 8));
                emit(afd, EV_SYN, SYN_REPORT, 0);
            }
            continue;
        }
        code = rec[1] | ((rec[2] & 3) << 8);
        if (code == KEY_ESC) {
            code = KEY_BACK;
        }
        if (code <= 0 || code >= 256) {
            continue;
        }
        emit(ufd, EV_KEY, code, (rec[2] & 0x80) ? 1 : 0);
        emit(ufd, EV_SYN, SYN_REPORT, 0);
        }
    }
}
