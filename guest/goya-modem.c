/*
 * goya-modem: a pretend GSM modem for CyanogenMod 11 in the emulator.
 *
 * CM11 for this tablet is ported from the GT-I8200N phone, so it carries
 * the whole telephony stack (TeleService, Dialer, Mms) and AOSP's
 * libreference-ril.so.  That RIL drives a modem with AT commands over a
 * local socket ("rild.libargs=-s /dev/socket/goya-modem"), which is what
 * this file answers.  (Not a TCP port: the kernel's qtaguid module logs a
 * line for every loopback packet, which floods the serial console.)  It is built into goya-input ("--modem"), which also reads the
 * host's controls from UART2 as variable-length records
 *     0xa8, length, text
 * with text one of
 *     call NUMBER         an incoming call
 *     sms NUMBER TEXT     an incoming text message (UTF-8)
 *     hangup              the other side ends every call
 *     signal 0-31         signal strength (AT+CSQ)
 *     network on|off      registered / no service
 *
 * Outgoing calls ring for two seconds and are then answered; sent text
 * messages are accepted (and logged).  There is no mobile data and no
 * call audio.
 */
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <time.h>

#define MODEM_MAX_CALLS 4

enum { CALL_ACTIVE = 0, CALL_HELD = 1, CALL_DIALING = 2, CALL_ALERTING = 3,
       CALL_INCOMING = 4, CALL_WAITING = 5 };

struct modem_call {
    int id;                 /* 0 = slot free */
    int mt;                 /* mobile terminated (incoming) */
    int state;
    char number[40];
    long long since;        /* ms, for the outgoing call progression */
};

static struct {
    int lfd, cfd;
    char in[2048];
    int in_len;
    int sms_len;            /* waiting for the PDU of AT+CMGS */
    int radio_on;
    int registered;
    int csq;
    int sms_ref;
    long long last_ring;
    struct modem_call call[MODEM_MAX_CALLS];
} M = { -1, -1 };

static const char *modem_imei = "352099001761481";
static const char *modem_imsi = "001010123456789";
static const char *modem_oper_long = "Goya Mobile";
static const char *modem_oper_short = "Goya";
static const char *modem_oper_num = "00101";

static long long modem_now(void)
{
    struct timespec ts;

    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000LL + ts.tv_nsec / 1000000;
}

static void modem_send(const char *s)
{
    size_t n = strlen(s), off = 0;

    while (M.cfd >= 0 && off < n) {
        ssize_t w = write(M.cfd, s + off, n - off);

        if (w < 0 && errno == EINTR) {
            continue;
        }
        if (w <= 0) {
            break;
        }
        off += w;
    }
}

static void modem_line(const char *s)
{
    modem_send("\r\n");
    modem_send(s);
    modem_send("\r\n");
}

static void modem_log(const char *what, const char *s)
{
    int fd = open("/dev/kmsg", O_WRONLY);

    if (fd >= 0) {
        char buf[300];

        snprintf(buf, sizeof(buf), "goya-modem: %s %s\n", what, s);
        if (write(fd, buf, strlen(buf)) < 0) {
            /* no kernel log: fine */
        }
        close(fd);
    }
}

int modem_init(const char *path)
{
    struct sockaddr_un a;

    M.lfd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (M.lfd < 0) {
        return -1;
    }
    memset(&a, 0, sizeof(a));
    a.sun_family = AF_UNIX;
    snprintf(a.sun_path, sizeof(a.sun_path), "%s", path);
    unlink(path);
    if (bind(M.lfd, (struct sockaddr *)&a, sizeof(a)) < 0 || listen(M.lfd, 2) < 0) {
        close(M.lfd);
        M.lfd = -1;
        return -1;
    }
    chmod(path, 0666);              /* rild runs as the radio user */
    M.radio_on = 1;
    M.registered = 1;
    M.csq = 24;
    return 0;
}

/* ------------------------------------------------------------- calls */

static struct modem_call *modem_find(int state)
{
    int i;

    for (i = 0; i < MODEM_MAX_CALLS; i++) {
        if (M.call[i].id && M.call[i].state == state) {
            return &M.call[i];
        }
    }
    return NULL;
}

static int modem_ncalls(void)
{
    int i, n = 0;

    for (i = 0; i < MODEM_MAX_CALLS; i++) {
        n += M.call[i].id != 0;
    }
    return n;
}

static struct modem_call *modem_new_call(const char *number, int mt, int state)
{
    int i, id;

    for (id = 1; id <= MODEM_MAX_CALLS; id++) {
        int used = 0;

        for (i = 0; i < MODEM_MAX_CALLS; i++) {
            used |= M.call[i].id == id;
        }
        if (used) {
            continue;
        }
        for (i = 0; i < MODEM_MAX_CALLS; i++) {
            if (!M.call[i].id) {
                M.call[i].id = id;
                M.call[i].mt = mt;
                M.call[i].state = state;
                M.call[i].since = modem_now();
                snprintf(M.call[i].number, sizeof(M.call[i].number), "%s", number);
                return &M.call[i];
            }
        }
    }
    return NULL;
}

/* the RIL re-reads the call list (AT+CLCC) whenever it sees RING */
static void modem_calls_changed(void)
{
    modem_line("RING");
}

static void modem_clcc(void)
{
    char buf[128];
    int i;

    for (i = 0; i < MODEM_MAX_CALLS; i++) {
        struct modem_call *c = &M.call[i];

        if (!c->id) {
            continue;
        }
        snprintf(buf, sizeof(buf), "+CLCC: %d,%d,%d,0,0,\"%s\",%d", c->id, c->mt,
                 c->state, c->number, c->number[0] == '+' ? 145 : 129);
        modem_line(buf);
    }
}

static void modem_chld(const char *arg)
{
    int i, x = arg[0] ? arg[0] - '0' : 0, id = arg[0] && arg[1] ? atoi(arg + 1) : 0;

    for (i = 0; i < MODEM_MAX_CALLS; i++) {
        struct modem_call *c = &M.call[i];

        if (!c->id) {
            continue;
        }
        switch (x) {
        case 0:     /* release held and waiting calls (also rejects a ringing one) */
            if (c->state == CALL_HELD || c->state == CALL_WAITING ||
                c->state == CALL_INCOMING) {
                c->id = 0;
            }
            break;
        case 1:     /* release the active call(s) (or call id), resume others */
            if (id ? c->id == id : c->state == CALL_ACTIVE) {
                c->id = 0;
            }
            break;
        case 2:     /* swap: active <-> held, accept a waiting call */
            if (id) {
                c->state = c->id == id ? CALL_ACTIVE : CALL_HELD;
            } else if (c->state == CALL_ACTIVE) {
                c->state = CALL_HELD;
            } else if (c->state == CALL_HELD || c->state == CALL_WAITING) {
                c->state = CALL_ACTIVE;
            }
            break;
        case 3:     /* conference: everything active */
            if (c->state == CALL_HELD) {
                c->state = CALL_ACTIVE;
            }
            break;
        }
    }
    if (x == 1 && !id && !modem_find(CALL_ACTIVE)) {
        struct modem_call *c = modem_find(CALL_WAITING);

        if (!c) {
            c = modem_find(CALL_HELD);
        }
        if (c) {
            c->state = CALL_ACTIVE;
        }
    }
}

/* ---------------------------------------------------- text messages */

static int modem_hex(char *out, const unsigned char *p, int n)
{
    static const char h[] = "0123456789ABCDEF";
    int i;

    for (i = 0; i < n; i++) {
        out[2 * i] = h[p[i] >> 4];
        out[2 * i + 1] = h[p[i] & 15];
    }
    out[2 * n] = 0;
    return 2 * n;
}

static unsigned char modem_bcd(int v)
{
    return (v % 10) << 4 | (v / 10 % 10);
}

/* an SMS-DELIVER PDU in UCS-2 (any text, up to 70 characters) */
static void modem_incoming_sms(const char *from, const char *text)
{
    unsigned char pdu[200];
    char hex[420], hdr[32];
    int n = 0, digits = 0, i, ul;
    const unsigned char *s = (const unsigned char *)text;
    time_t now = time(NULL);
    struct tm tm;

    gmtime_r(&now, &tm);
    pdu[n++] = 0x00;                        /* no SMSC address */
    pdu[n++] = 0x04;                        /* SMS-DELIVER, no more messages */
    for (i = 0; from[i]; i++) {
        digits += from[i] >= '0' && from[i] <= '9';
    }
    pdu[n++] = digits;
    pdu[n++] = from[0] == '+' ? 0x91 : 0x81;
    for (i = 0, digits = 0; from[i]; i++) {
        int d;

        if (from[i] < '0' || from[i] > '9') {
            continue;
        }
        d = from[i] - '0';
        if (digits & 1) {
            pdu[n - 1] = (pdu[n - 1] & 0x0f) | d << 4;
        } else {
            pdu[n++] = 0xf0 | d;
        }
        digits++;
    }
    pdu[n++] = 0x00;                        /* PID */
    pdu[n++] = 0x08;                        /* DCS: UCS-2 */
    pdu[n++] = modem_bcd(tm.tm_year % 100);
    pdu[n++] = modem_bcd(tm.tm_mon + 1);
    pdu[n++] = modem_bcd(tm.tm_mday);
    pdu[n++] = modem_bcd(tm.tm_hour);
    pdu[n++] = modem_bcd(tm.tm_min);
    pdu[n++] = modem_bcd(tm.tm_sec);
    pdu[n++] = 0x00;                        /* UTC */
    ul = n++;
    while (*s && n + 2 <= (int)sizeof(pdu) && n - ul - 1 < 140) {
        unsigned cp = *s++;

        if (cp >= 0xe0 && s[0] && s[1]) {   /* UTF-8 -> BMP code point */
            cp = (cp & 0x0f) << 12 | (s[0] & 0x3f) << 6 | (s[1] & 0x3f);
            s += 2;
        } else if (cp >= 0xc0 && s[0]) {
            cp = (cp & 0x1f) << 6 | (s[0] & 0x3f);
            s += 1;
        }
        pdu[n++] = cp >> 8;
        pdu[n++] = cp & 0xff;
    }
    pdu[ul] = n - ul - 1;
    modem_hex(hex, pdu, n);
    snprintf(hdr, sizeof(hdr), "+CMT: ,%d", n - 1);
    modem_line(hdr);
    modem_send(hex);
    modem_send("\r\n");
    modem_log("text message from", from);
}

/* ------------------------------------------------------ AT commands */

static void modem_creg(const char *what, int n)
{
    char buf[64];

    if (!strcmp(what, "CREG")) {
        snprintf(buf, sizeof(buf), "+CREG: %d,%d,\"0001\",\"0000ABCD\"", n,
                 M.radio_on && M.registered ? 1 : 0);
    } else {
        /* no mobile data: the RIL then never tries to set up a data call */
        snprintf(buf, sizeof(buf), "+CGREG: %d,0", n);
    }
    modem_line(buf);
}

static int modem_starts(const char *s, const char *p)
{
    return !strncasecmp(s, p, strlen(p));
}

static void modem_command(char *cmd)
{
    char buf[128];

    if (!cmd[0]) {
        return;
    }
    if (!modem_starts(cmd, "AT")) {
        return;
    }
    if (modem_starts(cmd, "AT+CMGS=")) {
        M.sms_len = atoi(cmd + 8);
        if (M.sms_len <= 0) {
            M.sms_len = 1;
        }
        modem_send("\r\n> ");                /* prompt, no line end */
        return;
    }
    if (!strcasecmp(cmd, "AT+CPIN?")) {
        modem_line("+CPIN: READY");
    } else if (!strcasecmp(cmd, "AT+CFUN?")) {
        snprintf(buf, sizeof(buf), "+CFUN: %d", M.radio_on);
        modem_line(buf);
    } else if (modem_starts(cmd, "AT+CFUN=")) {
        M.radio_on = atoi(cmd + 8) != 0;
        modem_line("OK");
        modem_line(M.radio_on && M.registered ? "+CREG: 1" : "+CREG: 0");
        return;
    } else if (!strcasecmp(cmd, "AT+CGSN")) {
        modem_line(modem_imei);
    } else if (!strcasecmp(cmd, "AT+CIMI")) {
        modem_line(modem_imsi);
    } else if (modem_starts(cmd, "AT+COPS=3,0;+COPS?")) {
        if (M.radio_on && M.registered) {
            snprintf(buf, sizeof(buf), "+COPS: 0,0,\"%s\"", modem_oper_long);
            modem_line(buf);
            snprintf(buf, sizeof(buf), "+COPS: 0,1,\"%s\"", modem_oper_short);
            modem_line(buf);
            snprintf(buf, sizeof(buf), "+COPS: 0,2,\"%s\"", modem_oper_num);
            modem_line(buf);
        } else {
            modem_line("+COPS: 0");
            modem_line("+COPS: 0");
            modem_line("+COPS: 0");
        }
    } else if (!strcasecmp(cmd, "AT+COPS?")) {
        if (M.radio_on && M.registered) {
            snprintf(buf, sizeof(buf), "+COPS: 0,2,\"%s\"", modem_oper_num);
            modem_line(buf);
        } else {
            modem_line("+COPS: 0");
        }
    } else if (!strcasecmp(cmd, "AT+CREG?")) {
        modem_creg("CREG", 2);
    } else if (!strcasecmp(cmd, "AT+CGREG?")) {
        modem_creg("CGREG", 1);
    } else if (!strcasecmp(cmd, "AT+CSQ")) {
        snprintf(buf, sizeof(buf), "+CSQ: %d,99", M.radio_on && M.registered ? M.csq : 99);
        modem_line(buf);
    } else if (!strcasecmp(cmd, "AT+CLCC")) {
        modem_clcc();
    } else if (modem_starts(cmd, "ATD")) {
        char num[40];
        int i = 0;
        const char *p = cmd + 3;

        if (*p == '*' && strstr(p, "99")) {
            modem_line("NO CARRIER");       /* no data calls */
            return;
        }
        if (!M.radio_on || !M.registered || modem_ncalls() >= MODEM_MAX_CALLS) {
            modem_line("NO CARRIER");
            return;
        }
        while (*p && *p != ';' && *p != 'I' && *p != 'i' && i < (int)sizeof(num) - 1) {
            num[i++] = *p++;
        }
        num[i] = 0;
        /* a new call puts the active one on hold */
        while (modem_find(CALL_ACTIVE)) {
            modem_find(CALL_ACTIVE)->state = CALL_HELD;
        }
        modem_new_call(num, 0, CALL_DIALING);
        modem_log("calling", num);
    } else if (!strcasecmp(cmd, "ATA")) {
        struct modem_call *c = modem_find(CALL_INCOMING);

        if (!c) {
            c = modem_find(CALL_WAITING);
        }
        if (!c) {
            modem_line("NO CARRIER");
            return;
        }
        while (modem_find(CALL_ACTIVE)) {
            modem_find(CALL_ACTIVE)->state = CALL_HELD;
        }
        c->state = CALL_ACTIVE;
    } else if (!strcasecmp(cmd, "ATH") || !strcasecmp(cmd, "ATH0")) {
        memset(M.call, 0, sizeof(M.call));
    } else if (modem_starts(cmd, "AT+CHLD=")) {
        modem_chld(cmd + 8);
    } else if (modem_starts(cmd, "AT+CRSM=")) {
        /* no SIM files: "file not found"; Android copes with that */
        modem_line("+CRSM: 106,130");
    } else if (!strcasecmp(cmd, "AT+CGACT?") || !strcasecmp(cmd, "AT+CGDCONT?")) {
        /* no PDP contexts */
    } else if (modem_starts(cmd, "AT+CGACT=1")) {
        modem_line("ERROR");
        return;
    }
    /* everything else (echo, URC setup, SMS acks, DTMF, ...) is accepted */
    modem_line("OK");
}

static void modem_sms_sent(const char *pdu)
{
    char buf[32];

    snprintf(buf, sizeof(buf), "+CMGS: %d", ++M.sms_ref & 0xff);
    modem_line(buf);
    modem_line("OK");
    modem_log("text message sent, PDU", pdu);
}

static void modem_input(const char *p, int n)
{
    int i;

    for (i = 0; i < n; i++) {
        char c = p[i];

        if (M.sms_len) {
            /* the PDU ends with Ctrl-Z (Esc cancels) */
            if (c == 0x1a || c == 0x1b) {
                M.in[M.in_len] = 0;
                M.sms_len = 0;
                if (c == 0x1a) {
                    modem_sms_sent(M.in);
                } else {
                    modem_line("OK");
                }
                M.in_len = 0;
            } else if (M.in_len < (int)sizeof(M.in) - 1 && c != '\r' && c != '\n') {
                M.in[M.in_len++] = c;
            }
            continue;
        }
        if (c == '\r' || c == '\n') {
            M.in[M.in_len] = 0;
            modem_command(M.in);
            M.in_len = 0;
        } else if (M.in_len < (int)sizeof(M.in) - 1) {
            M.in[M.in_len++] = c;
        }
    }
}

/* --------------------------------------------------- host controls */

void modem_host(const char *cmd)
{
    if (!strncmp(cmd, "call ", 5)) {
        struct modem_call *c;

        if (!M.radio_on || !M.registered) {
            return;
        }
        c = modem_new_call(cmd + 5, 1, modem_ncalls() ? CALL_WAITING : CALL_INCOMING);
        if (c) {
            modem_log("incoming call from", c->number);
            if (c->state == CALL_WAITING) {
                char buf[80];

                snprintf(buf, sizeof(buf), "+CCWA: \"%s\",%d,1", c->number,
                         c->number[0] == '+' ? 145 : 129);
                modem_line(buf);
            } else {
                modem_calls_changed();
            }
            M.last_ring = modem_now();
        }
    } else if (!strncmp(cmd, "sms ", 4)) {
        char from[40];
        const char *sp = strchr(cmd + 4, ' ');
        int n;

        if (!sp) {
            return;
        }
        n = sp - (cmd + 4);
        if (n >= (int)sizeof(from)) {
            n = sizeof(from) - 1;
        }
        memcpy(from, cmd + 4, n);
        from[n] = 0;
        if (M.radio_on && M.registered) {
            modem_incoming_sms(from, sp + 1);
        }
    } else if (!strcmp(cmd, "hangup")) {
        if (modem_ncalls()) {
            memset(M.call, 0, sizeof(M.call));
            modem_line("NO CARRIER");
        }
    } else if (!strncmp(cmd, "signal ", 7)) {
        M.csq = atoi(cmd + 7);
        if (M.csq < 0 || M.csq > 31) {
            M.csq = 99;
        }
    } else if (!strncmp(cmd, "network ", 8)) {
        M.registered = !strcmp(cmd + 8, "on");
        if (!M.registered) {
            memset(M.call, 0, sizeof(M.call));
        }
        modem_line(M.registered && M.radio_on ? "+CREG: 1" : "+CREG: 0");
    }
}

/* -------------------------------------------------------- main loop */

/* fill in up to 2 pollfds; returns how many */
int modem_pollfds(struct pollfd *p)
{
    int n = 0;

    if (M.lfd >= 0) {
        p[n].fd = M.lfd;
        p[n++].events = POLLIN;
    }
    if (M.cfd >= 0) {
        p[n].fd = M.cfd;
        p[n++].events = POLLIN;
    }
    return n;
}

void modem_poll(struct pollfd *p, int n)
{
    int i;

    for (i = 0; i < n; i++) {
        if (!(p[i].revents & (POLLIN | POLLHUP | POLLERR))) {
            continue;
        }
        if (p[i].fd == M.lfd) {
            int fd = accept(M.lfd, NULL, NULL);

            if (fd >= 0) {
                if (M.cfd >= 0) {
                    close(M.cfd);       /* rild restarted */
                }
                M.cfd = fd;
                M.in_len = 0;
                M.sms_len = 0;
                modem_log("RIL connected", "");
            }
        } else if (p[i].fd == M.cfd) {
            char buf[512];
            ssize_t r = read(M.cfd, buf, sizeof(buf));

            if (r <= 0) {
                close(M.cfd);
                M.cfd = -1;
            } else {
                modem_input(buf, r);
            }
        }
    }
}

/* every few hundred ms: outgoing calls progress, incoming ones ring */
void modem_tick(void)
{
    long long now = modem_now();
    int i, changed = 0;

    for (i = 0; i < MODEM_MAX_CALLS; i++) {
        struct modem_call *c = &M.call[i];

        if (!c->id || c->mt) {
            continue;
        }
        if (c->state == CALL_DIALING && now - c->since > 800) {
            c->state = CALL_ALERTING;
            changed = 1;
        } else if (c->state == CALL_ALERTING && now - c->since > 3000) {
            c->state = CALL_ACTIVE;     /* the other side picks up */
            changed = 1;
        }
    }
    if (changed) {
        modem_calls_changed();
    }
    if (modem_find(CALL_INCOMING) && now - M.last_ring > 3000) {
        modem_calls_changed();
        M.last_ring = now;
    }
}
