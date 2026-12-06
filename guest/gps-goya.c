/*
 * gps.pxa988.so - GPS for the emulated Galaxy Tab 3 Lite (every ROM).
 *
 * The real tablet's SiRF receiver is driven by Marvell's closed GPS engine;
 * the emulator doesn't model that chip.  Instead QEMU sends a position
 * (machine property "gps", set from the goyatab GPS panel or QMP) over
 * UART2, goya-input turns it into the "goyawifi-emulator-gps" uinput
 * device (ABS_X latitude / ABS_Y longitude in 1e-7 degrees, ABS_Z altitude
 * in cm, ABS_RX speed in cm/s, ABS_RY bearing in 1/100 degree, ABS_RZ
 * accuracy in cm; SYN_REPORT after each fix), and this HAL reports it once
 * a second while Android navigates, with a few satellites in view.
 *
 * Named after ro.hardware, so Android picks it before the ROM's own
 * gps.mrvl.so / gps.default.so.  Uses only the GpsInterface/GpsCallbacks
 * fields that are the same in Android 4.4, 5.1 and 7.1.
 *
 * Freestanding (raw system calls, no bionic headers or libraries):
 *   arm-linux-gnueabihf-gcc -marm -march=armv7-a -mfloat-abi=softfp
 *     -mfpu=vfpv3-d16 -O2 -fPIC -shared -nostdlib -ffreestanding
 *     -Wl,--hash-style=sysv -Wl,-soname,gps.pxa988.so -o gps.pxa988.so
 *     gps-goya.c
 */
typedef unsigned int u32;
typedef int s32;
typedef unsigned short u16;
typedef long long s64;
typedef unsigned int size_t;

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
#define EVIOCGNAME(len) (0x80000000u | ((len) << 16) | ('E' << 8) | 0x06)
#define EVIOCGABS(a) (0x80000000u | (sizeof(struct input_absinfo) << 16) | \
                      ('E' << 8) | (0x40 + (a)))

/* ---- Android HAL structures */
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

typedef s64 GpsUtcTime;
typedef struct {
    size_t size;
    u16 flags;
    double latitude, longitude, altitude;
    float speed, bearing, accuracy;
    GpsUtcTime timestamp;
} GpsLocation;
typedef struct { size_t size; u16 status; } GpsStatus;
typedef struct { size_t size; int prn; float snr, elevation, azimuth; } GpsSvInfo;
typedef struct {
    size_t size;
    int num_svs;
    GpsSvInfo sv_list[32];
    u32 ephemeris_mask, almanac_mask, used_in_fix_mask;
} GpsSvStatus;
typedef void *pthread_t_;
typedef struct {
    size_t size;
    void (*location_cb)(GpsLocation *);
    void (*status_cb)(GpsStatus *);
    void (*sv_status_cb)(GpsSvStatus *);
    void (*nmea_cb)(GpsUtcTime, const char *, int);
    void (*set_capabilities_cb)(u32);
    void (*acquire_wakelock_cb)(void);
    void (*release_wakelock_cb)(void);
    pthread_t_ (*create_thread_cb)(const char *, void (*)(void *), void *);
    void (*request_utc_time_cb)(void);
} GpsCallbacks;
typedef struct {
    size_t size;
    int (*init)(GpsCallbacks *);
    int (*start)(void);
    int (*stop)(void);
    void (*cleanup)(void);
    int (*inject_time)(GpsUtcTime, s64, int);
    int (*inject_location)(double, double, float);
    void (*delete_aiding_data)(u16);
    int (*set_position_mode)(u32, u32, u32, u32, u32);
    const void *(*get_extension)(const char *);
} GpsInterface;
struct gps_device_t {
    struct hw_device_t common;
    const GpsInterface *(*get_gps_interface)(struct gps_device_t *);
};

/* layouts Android's GpsLocation/GpsSvStatus have on 32-bit ARM */
_Static_assert(sizeof(GpsLocation) == 56, "GpsLocation layout");
_Static_assert(sizeof(GpsSvStatus) == 660, "GpsSvStatus layout");

#define TAG(a, b, c, d) (((u32)(a) << 24) | ((b) << 16) | ((c) << 8) | (d))
#define GPS_LOCATION_HAS_LAT_LONG 0x0001
#define GPS_LOCATION_HAS_ALTITUDE 0x0002
#define GPS_LOCATION_HAS_SPEED    0x0004
#define GPS_LOCATION_HAS_BEARING  0x0008
#define GPS_LOCATION_HAS_ACCURACY 0x0010
#define GPS_STATUS_SESSION_BEGIN 1
#define GPS_STATUS_SESSION_END   2
#define GPS_STATUS_ENGINE_ON     3
#define GPS_STATUS_ENGINE_OFF    4
#define GPS_CAPABILITY_SCHEDULING 0x1

static GpsCallbacks *cb;
static volatile int running, alive, interval_ms = 1000;
static int in_fd = -1;
static s32 val[6];                 /* lat, lon (1e-7 deg), alt cm, speed cm/s, bearing 1/100 deg, acc cm */
static int have_fix;

static int streq(const char *a, const char *b)
{
    while (*a && *a == *b) {
        a++, b++;
    }
    return *a == *b;
}

static void zero(void *p, int n)
{
    char *c = p;

    while (n--) {
        *c++ = 0;
    }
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
            if (streq(name, "goyawifi-emulator-gps")) {
                in_fd = fd;
                for (a = 0; a < 6; a++) {
                    struct input_absinfo ai;
                    int code = a < 3 ? a : 3 + a;     /* ABS_X..Z, ABS_RX..RZ */

                    if (sys3(NR_ioctl, fd, EVIOCGABS(code), (long)&ai) == 0) {
                        val[a] = ai.value;
                    }
                }
                have_fix = val[0] || val[1];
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
            if (ev[i].type == 3 /* EV_ABS */) {
                int c = ev[i].code;

                if (c <= 2) {
                    val[c] = ev[i].value;
                } else if (c >= 3 && c <= 5) {
                    val[c] = ev[i].value;      /* ABS_RX..RZ = 3..5 */
                }
            } else if (ev[i].type == 0 /* EV_SYN */) {
                have_fix = 1;
            }
        }
    }
    if (n == 0 || (n < 0 && n != -11 && n != -4)) {
        sys3(NR_close, in_fd, 0, 0);
        in_fd = -1;
    }
}

static void report(void)
{
    GpsLocation loc;
    GpsSvStatus sv;
    struct timespec ts;
    static const int prn[8] = { 3, 6, 11, 14, 17, 19, 22, 28 };
    static const float el[8] = { 72, 45, 30, 60, 15, 50, 25, 38 };
    static const float az[8] = { 40, 110, 190, 260, 320, 20, 150, 290 };
    static const float snr[8] = { 38, 31, 24, 35, 19, 33, 27, 30 };
    int i;

    zero(&sv, sizeof(sv));
    sv.size = sizeof(sv);
    sv.num_svs = 8;
    for (i = 0; i < 8; i++) {
        sv.sv_list[i].size = sizeof(GpsSvInfo);
        sv.sv_list[i].prn = prn[i];
        sv.sv_list[i].snr = snr[i];
        sv.sv_list[i].elevation = el[i];
        sv.sv_list[i].azimuth = az[i];
    }
    sv.ephemeris_mask = sv.almanac_mask = sv.used_in_fix_mask = 0;
    for (i = 0; i < 8; i++) {
        u32 bit = 1u << (prn[i] - 1);

        sv.ephemeris_mask |= bit;
        sv.almanac_mask |= bit;
        if (i < 7) {
            sv.used_in_fix_mask |= bit;
        }
    }
    if (cb->sv_status_cb) {
        cb->sv_status_cb(&sv);
    }
    if (!have_fix) {
        return;
    }
    sys3(NR_clock_gettime, 0 /* CLOCK_REALTIME */, (long)&ts, 0);
    zero(&loc, sizeof(loc));
    loc.size = sizeof(loc);
    loc.flags = GPS_LOCATION_HAS_LAT_LONG | GPS_LOCATION_HAS_ALTITUDE |
                GPS_LOCATION_HAS_SPEED | GPS_LOCATION_HAS_BEARING |
                GPS_LOCATION_HAS_ACCURACY;
    loc.latitude = val[0] / 1e7;
    loc.longitude = val[1] / 1e7;
    loc.altitude = val[2] / 100.0;
    loc.speed = val[3] / 100.0f;
    loc.bearing = val[4] / 100.0f;
    loc.accuracy = val[5] > 0 ? val[5] / 100.0f : 5.0f;
    /* no integer divide on this CPU and no libgcc: scale with the FPU */
    loc.timestamp = (s64)ts.sec * 1000 + (int)(ts.nsec * 1e-6);
    cb->location_cb(&loc);
}

static void status(int s)
{
    GpsStatus st;

    st.size = sizeof(st);
    st.status = s;
    if (cb && cb->status_cb) {
        cb->status_cb(&st);
    }
}

static void gps_thread(void *arg)
{
    struct pollfd p;
    struct timespec now, last = { 0, 0 };

    (void)arg;
    while (alive) {
        if (in_fd < 0) {
            find_device();
        }
        p.fd = in_fd;
        p.events = 1;
        p.revents = 0;
        if (in_fd >= 0) {
            sys3(NR_poll, (long)&p, 1, 200);
            drain();
        } else {
            sys3(NR_poll, 0, 0, 500);
        }
        if (!running) {
            continue;
        }
        sys3(NR_clock_gettime, 1 /* CLOCK_MONOTONIC */, (long)&now, 0);
        if ((now.sec - last.sec) * 1000 + (int)((now.nsec - last.nsec) * 1e-6) >=
            interval_ms) {
            last = now;
            report();
        }
    }
}

static int gps_init(GpsCallbacks *c)
{
    cb = c;
    if (cb->set_capabilities_cb) {
        cb->set_capabilities_cb(GPS_CAPABILITY_SCHEDULING);
    }
    if (!alive) {
        alive = 1;
        cb->create_thread_cb("goya-gps", gps_thread, 0);
    }
    return 0;
}

static int gps_start(void)
{
    running = 1;
    status(GPS_STATUS_SESSION_BEGIN);
    return 0;
}

static int gps_stop(void)
{
    running = 0;
    status(GPS_STATUS_SESSION_END);
    return 0;
}

static void gps_cleanup(void)
{
    running = 0;
    status(GPS_STATUS_ENGINE_OFF);
}

static int gps_inject_time(GpsUtcTime t, s64 ref, int unc)
{
    return 0;
}

static int gps_inject_location(double lat, double lon, float acc)
{
    return 0;
}

static void gps_delete_aiding(u16 flags)
{
}

static int gps_set_mode(u32 mode, u32 rec, u32 min_interval, u32 acc, u32 t)
{
    interval_ms = min_interval < 1000 ? 1000 : min_interval > 60000 ? 60000 : min_interval;
    return 0;
}

static const void *gps_get_extension(const char *name)
{
    return 0;
}

static const GpsInterface iface = {
    .size = sizeof(GpsInterface),
    .init = gps_init,
    .start = gps_start,
    .stop = gps_stop,
    .cleanup = gps_cleanup,
    .inject_time = gps_inject_time,
    .inject_location = gps_inject_location,
    .delete_aiding_data = gps_delete_aiding,
    .set_position_mode = gps_set_mode,
    .get_extension = gps_get_extension,
};

static const GpsInterface *get_iface(struct gps_device_t *d)
{
    return &iface;
}

static int dev_close(struct hw_device_t *d)
{
    return 0;
}

static struct gps_device_t device;

static int module_open(const struct hw_module_t *m, const char *id,
                       struct hw_device_t **out)
{
    device.common.tag = TAG('H', 'W', 'D', 'T');
    device.common.version = 0;
    device.common.module = (struct hw_module_t *)m;
    device.common.close = dev_close;
    device.get_gps_interface = get_iface;
    *out = &device.common;
    return 0;
}

static struct hw_module_methods_t methods = { .open = module_open };

__attribute__((visibility("default")))
struct hw_module_t HMI = {
    .tag = TAG('H', 'W', 'M', 'T'),
    .module_api_version = 1,
    .hal_api_version = 0,
    .id = "gps",
    .name = "goyawifi emulator GPS",
    .author = "goyawifi-emu",
    .methods = &methods,
};
