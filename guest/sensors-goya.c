/*
 * sensors.mrvl.so for the emulated Galaxy Tab 3 Lite (CyanogenMod 11).
 *
 * The tablet's own HAL looks for an "mpu6k_input" device that this kernel
 * never creates.  This one offers a single accelerometer whose reading comes
 * from QEMU (machine property "accel", sent over UART2 and turned into the
 * "goyawifi-emulator-sensors" uinput device by goya-input).  It reports the
 * latest reading at the rate Android asks for, so screen rotation and games
 * see a steady stream like from a real sensor.
 *
 * Freestanding (raw system calls, no bionic headers or libraries):
 *   arm-linux-gnueabihf-gcc -marm -march=armv7-a -mfloat-abi=softfp
 *     -mfpu=vfpv3-d16 -O2 -fPIC -shared -nostdlib -ffreestanding
 *     -Wl,--hash-style=sysv -Wl,-soname,sensors.mrvl.so -o sensors.mrvl.so
 *     sensors-goya.c
 */
typedef unsigned int u32;
typedef int s32;
typedef unsigned short u16;
typedef long long s64;

/* ---- system calls (ARM EABI) */
static long sys3(long nr, long a, long b, long c)
{
    register long r0 __asm__("r0") = a;
    register long r1 __asm__("r1") = b;
    register long r2 __asm__("r2") = c;
    register long r7 __asm__("r7") = nr;

    __asm__ volatile("svc #0" : "+r"(r0) : "r"(r1), "r"(r2), "r"(r7)
                     : "memory");
    return r0;
}
#define NR_read 3
#define NR_open 5
#define NR_close 6
#define NR_ioctl 54
#define NR_poll 168
#define NR_clock_gettime 263
#define O_RDONLY_NONBLOCK 04000

struct pollfd { int fd; short events, revents; };
struct timespec { long sec, nsec; };
struct input_event { long sec, usec; u16 type, code; s32 value; };
struct input_absinfo { s32 value, min, max, fuzz, flat, res; };

/* EVIOCGNAME(len) = _IOC(READ, 'E', 0x06, len); EVIOCGABS(a) = _IOR('E', 0x40+a, absinfo) */
#define EVIOCGNAME(len) (0x80000000u | ((len) << 16) | ('E' << 8) | 0x06)
#define EVIOCGABS(a) (0x80000000u | (sizeof(struct input_absinfo) << 16) | \
                      ('E' << 8) | (0x40 + (a)))

/* ---- Android HAL structures (KitKat) */
struct hw_module_t;
struct hw_device_t;
struct hw_module_methods_t {
    int (*open)(const struct hw_module_t *, const char *, struct hw_device_t **);
};
struct hw_module_t {
    u32 tag;
    u16 module_api_version, hal_api_version;
    const char *id, *name, *author;
    struct hw_module_methods_t *methods;
    void *dso;
    u32 reserved[32 - 7];
};
struct hw_device_t {
    u32 tag, version;
    struct hw_module_t *module;
    u32 reserved[12];
    int (*close)(struct hw_device_t *);
};
struct sensor_t {
    const char *name, *vendor;
    int version, handle, type;
    float maxRange, resolution, power;
    s32 minDelay;
    u32 fifoReservedEventCount, fifoMaxEventCount;
    void *reserved[6];
};
struct sensors_event_t {
    s32 version, sensor, type, reserved0;
    s64 timestamp;
    float data[16];
    u32 flags, reserved1[3];
};
struct sensors_module_t {
    struct hw_module_t common;
    int (*get_sensors_list)(struct sensors_module_t *, const struct sensor_t **);
};
struct sensors_poll_device_t {
    struct hw_device_t common;
    int (*activate)(struct sensors_poll_device_t *, int handle, int enabled);
    int (*setDelay)(struct sensors_poll_device_t *, int handle, s64 ns);
    int (*poll)(struct sensors_poll_device_t *, struct sensors_event_t *, int);
};

#define TAG(a, b, c, d) (((u32)(a) << 24) | ((b) << 16) | ((c) << 8) | (d))
#define SENSOR_TYPE_ACCELEROMETER 1

static const struct sensor_t sensor_list[1] = { {
    .name = "Emulated accelerometer",
    .vendor = "QEMU goyawifi",
    .version = 1,
    .handle = 0,
    .type = SENSOR_TYPE_ACCELEROMETER,
    .maxRange = 39.2266f,                     /* 4 g */
    .resolution = 0.01f,
    .power = 0.13f,
    .minDelay = 10000,                        /* us */
} };

static volatile int enabled;
static volatile int delay_ms = 200;
static int in_fd = -1;
static int val[3] = { 0, 981, 0 };            /* 1/100 m/s^2, upright */

static int streq(const char *a, const char *b)
{
    while (*a && *a == *b) {
        a++, b++;
    }
    return *a == *b;
}

static void find_device(void)
{
    char path[] = "/dev/input/event00";
    char name[80];
    int i, fd, a;

    for (i = 0; i < 32 && in_fd < 0; i++) {
        path[16] = i < 10 ? '0' + i : '0' + i / 10;
        path[17] = i < 10 ? 0 : '0' + i % 10;
        fd = sys3(NR_open, (long)path, O_RDONLY_NONBLOCK, 0);
        if (fd < 0) {
            continue;
        }
        name[0] = 0;
        if (sys3(NR_ioctl, fd, EVIOCGNAME(sizeof(name) - 1), (long)name) > 0) {
            name[sizeof(name) - 1] = 0;
            if (streq(name, "goyawifi-emulator-sensors")) {
                in_fd = fd;
                for (a = 0; a < 3; a++) {
                    struct input_absinfo ai;

                    if (sys3(NR_ioctl, fd, EVIOCGABS(a), (long)&ai) == 0) {
                        val[a] = ai.value;
                    }
                }
                break;
            }
        }
        sys3(NR_close, fd, 0, 0);
    }
}

static void drain(void)
{
    struct input_event ev[16];
    long n;
    int i;

    while ((n = sys3(NR_read, in_fd, (long)ev, sizeof(ev))) > 0) {
        for (i = 0; i < n / (long)sizeof(ev[0]); i++) {
            if (ev[i].type == 3 /* EV_ABS */ && ev[i].code < 3) {
                val[ev[i].code] = ev[i].value;
            }
        }
    }
    if (n == 0 || (n < 0 && n != -11 /* EAGAIN */ && n != -4)) {
        sys3(NR_close, in_fd, 0, 0);          /* device went away */
        in_fd = -1;
    }
}

static int dev_activate(struct sensors_poll_device_t *d, int handle, int on)
{
    if (handle != 0) {
        return -22;
    }
    enabled = on;
    return 0;
}

static int dev_set_delay(struct sensors_poll_device_t *d, int handle, s64 ns)
{
    long ms;

    if (handle != 0) {
        return -22;
    }
    ms = (long)(ns >> 20);                    /* ~ns / 1e6, no libgcc */
    delay_ms = ms < 10 ? 10 : ms > 1000 ? 1000 : ms;
    return 0;
}

static int dev_poll(struct sensors_poll_device_t *d,
                    struct sensors_event_t *e, int count)
{
    struct pollfd p;
    struct timespec ts;
    int i;

    if (in_fd < 0) {
        find_device();
    }
    p.fd = in_fd;
    p.events = 1;                             /* POLLIN */
    p.revents = 0;
    if (in_fd >= 0) {
        sys3(NR_poll, (long)&p, 1, enabled ? delay_ms : 500);
        drain();
    } else {
        sys3(NR_poll, 0, 0, enabled ? delay_ms : 500);
    }
    if (!enabled || count < 1) {
        return 0;
    }
    sys3(NR_clock_gettime, 1 /* CLOCK_MONOTONIC */, (long)&ts, 0);
    for (i = 0; i < (int)(sizeof(*e) / 4); i++) {
        ((u32 *)e)[i] = 0;
    }
    e->version = sizeof(*e);
    e->sensor = 0;
    e->type = SENSOR_TYPE_ACCELEROMETER;
    e->timestamp = (s64)ts.sec * 1000000000 + ts.nsec;
    for (i = 0; i < 3; i++) {
        e->data[i] = val[i] * 0.01f;
    }
    e->data[3] = 3.0f;                        /* status: accuracy high */
    return 1;
}

static int dev_close(struct hw_device_t *d)
{
    return 0;
}

static struct sensors_poll_device_t device;

static int module_open(const struct hw_module_t *m, const char *id,
                       struct hw_device_t **out)
{
    device.common.tag = TAG('H', 'W', 'D', 'T');
    device.common.version = 1;                /* SENSORS_DEVICE_API_VERSION_0_1 */
    device.common.module = (struct hw_module_t *)m;
    device.common.close = dev_close;
    device.activate = dev_activate;
    device.setDelay = dev_set_delay;
    device.poll = dev_poll;
    *out = &device.common;
    return 0;
}

static int get_list(struct sensors_module_t *m, const struct sensor_t **list)
{
    *list = sensor_list;
    return 1;
}

static struct hw_module_methods_t methods = { .open = module_open };

__attribute__((visibility("default")))
struct sensors_module_t HMI = {
    .common = {
        .tag = TAG('H', 'W', 'M', 'T'),
        .module_api_version = 1,
        .hal_api_version = 0,
        .id = "sensors",
        .name = "goyawifi emulator sensors",
        .author = "goyawifi-emu",
        .methods = &methods,
    },
    .get_sensors_list = get_list,
};
