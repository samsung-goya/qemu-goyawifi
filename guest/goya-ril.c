/*
 * libgoya-ril.so: a thin RIL shim between CM11's rild and AOSP's
 * libreference-ril.so (which talks to goya-input's pretend modem).
 *
 * CM11 for this tablet comes from a Samsung phone ROM: its prebuilt libril
 * and the reference RIL built with the ROM disagree on RIL_CardStatus (the
 * reference RIL's applications are 52 bytes, AOSP's 32), so libril rejects
 * every GET_SIM_STATUS answer and Android reports "no SIM"; and libril's
 * SIM_IO request has an extra leading field, which crashes the reference
 * RIL; libril's RIL_Call is longer than AOSP's (uusInfo 4 bytes further
 * on).  This shim passes everything through, repacks the SIM status reply
 * into AOSP's RIL_CardStatus_v6 (280 bytes), strips that SIM_IO field and
 * widens the call list.  (libril also writes one field too many per call
 * into the parcel for the framework; the installer patches that out.)  Freestanding: it
 * imports only dlopen/dlsym.
 */
typedef unsigned int size_t;
typedef void *RIL_Token;

struct RIL_Env {
    void (*OnRequestComplete)(RIL_Token t, int e, void *response, size_t len);
    void (*OnUnsolicitedResponse)(int unsolResponse, const void *data, size_t len);
    void (*RequestTimedCallback)(void (*cb)(void *), void *param, const void *relativeTime);
};

typedef struct {
    int version;
    void (*onRequest)(int request, void *data, size_t datalen, RIL_Token t);
    int (*onStateRequest)(void);
    int (*supports)(int requestCode);
    void (*onCancel)(RIL_Token t);
    const char *(*getVersion)(void);
} RIL_RadioFunctions;

extern void *dlopen(const char *filename, int flag);
extern void *dlsym(void *handle, const char *symbol);

#define RIL_REQUEST_GET_SIM_STATUS 1
#define RIL_REQUEST_GET_CURRENT_CALLS 9
#define RIL_REQUEST_SIM_IO 28
#define MAX_CALLS 8
#define AOSP_CALL_SIZE 40       /* AOSP RIL_Call */
#define LIBRIL_CALL_SIZE 48     /* libril's: one more char, uusInfo at 40 */
#define APP_STATUS_SIZE 32      /* AOSP RIL_AppStatus on 32-bit ARM */
#define SRC_APPS 8
#define TOKENS 8

static const struct RIL_Env *real_env;
static struct RIL_Env shim_env;
static const RIL_RadioFunctions *real_funcs;
static RIL_RadioFunctions shim_funcs;
static RIL_Token sim_tokens[TOKENS];
static unsigned sim_next;
static unsigned char aosp[24 + SRC_APPS * APP_STATUS_SIZE];
static RIL_Token call_tokens[TOKENS];
static unsigned call_next;
static unsigned char calls[MAX_CALLS][LIBRIL_CALL_SIZE];
static void *call_ptrs[MAX_CALLS];

static void copy(void *d, const void *s, size_t n)
{
    unsigned char *dp = d;
    const unsigned char *sp = s;

    while (n--) {
        *dp++ = *sp++;
    }
}

static int take_token(RIL_Token *tokens, RIL_Token t)
{
    unsigned i;

    for (i = 0; i < TOKENS; i++) {
        if (tokens[i] == t) {
            tokens[i] = 0;
            return 1;
        }
    }
    return 0;
}

static void shim_complete(RIL_Token t, int e, void *response, size_t len)
{
    /* the reference RIL: 24-byte v6 header, then 8 applications whose
     * first 32 bytes are AOSP's RIL_AppStatus fields in AOSP's order */
    if (take_token(call_tokens, t) && response && len >= 4 && len / 4 <= MAX_CALLS) {
        /* AOSP RIL_Call -> libril's: same fields up to namePresentation
         * (offset 32), then a spare int, then uusInfo at 40 */
        void **src = response;
        size_t i, n = len / 4;

        for (i = 0; i < n; i++) {
            unsigned char *c = calls[i];
            size_t k;

            for (k = 0; k < LIBRIL_CALL_SIZE; k++) {
                c[k] = 0;
            }
            copy(c, src[i], 36);
            copy(c + 40, (unsigned char *)src[i] + 36, 4);
            call_ptrs[i] = c;
        }
        response = call_ptrs;
    } else if (take_token(sim_tokens, t) && response && len > sizeof(aosp) &&
        (len - 24) % SRC_APPS == 0) {
        size_t stride = (len - 24) / SRC_APPS, i;
        const unsigned char *src = response;

        copy(aosp, src, 24);
        for (i = 0; i < SRC_APPS; i++) {
            copy(aosp + 24 + i * APP_STATUS_SIZE, src + 24 + i * stride, APP_STATUS_SIZE);
        }
        response = aosp;
        len = sizeof(aosp);
    }
    real_env->OnRequestComplete(t, e, response, len);
}

static void shim_request(int request, void *data, size_t datalen, RIL_Token t)
{
    if (request == RIL_REQUEST_GET_SIM_STATUS) {
        sim_tokens[sim_next++ % TOKENS] = t;
    } else if (request == RIL_REQUEST_GET_CURRENT_CALLS) {
        call_tokens[call_next++ % TOKENS] = t;
    } else if (request == RIL_REQUEST_SIM_IO && data && datalen == 40) {
        /* libril's RIL_SIM_IO has one extra int in front of AOSP's
         * {command, fileid, path, p1, p2, p3, data, pin2, aidPtr} */
        data = (char *)data + 4;
        datalen = 36;
    }
    real_funcs->onRequest(request, data, datalen, t);
}

const RIL_RadioFunctions *RIL_Init(const struct RIL_Env *env, int argc, char **argv)
{
    void *h = dlopen("/system/lib/libreference-ril.so", 0 /* RTLD_NOW */);
    const RIL_RadioFunctions *(*init)(const struct RIL_Env *, int, char **);

    if (!h) {
        return 0;
    }
    init = (const RIL_RadioFunctions *(*)(const struct RIL_Env *, int, char **))
           dlsym(h, "RIL_Init");
    if (!init) {
        return 0;
    }
    real_env = env;
    shim_env = *env;
    shim_env.OnRequestComplete = shim_complete;
    real_funcs = init(&shim_env, argc, argv);
    if (!real_funcs) {
        return 0;
    }
    shim_funcs = *real_funcs;
    shim_funcs.onRequest = shim_request;
    return &shim_funcs;
}
