/*
 * libbt-vendor.so for the goyawifi emulator (CM11 / Android 4.4).
 *
 * The CM11 build for the SM-T110 ships bluedroid without any vendor
 * library, so Bluetooth can never be switched on.  The Marvell mbt8xxx
 * driver exposes the controller as an H4 character device, /dev/mbtchar0
 * (packets are [type][HCI packet], exactly what libbt-hci's H4 layer
 * speaks), so this library only has to open it and acknowledge the
 * firmware/SCO/LPM/epilog steps: the (virtual) controller needs no
 * configuration.
 */
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <unistd.h>
#include <android/log.h>
#include "bt_vendor_lib.h"

#define LOG_TAG "bt_vendor_goya"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, LOG_TAG, __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, __VA_ARGS__)
#define BT_DEV "/dev/mbtchar0"

static const bt_vendor_callbacks_t *cb;
static int fd = -1;

static int goya_init(const bt_vendor_callbacks_t *p_cb, unsigned char *addr)
{
    (void)addr;
    cb = p_cb;
    LOGI("init");
    return 0;
}

static int goya_op(bt_vendor_opcode_t opcode, void *param)
{
    int i, *fds;

    switch (opcode) {
    case BT_VND_OP_POWER_CTRL:
        LOGI("power %s", *(int *)param == BT_VND_PWR_ON ? "on" : "off");
        return 0;
    case BT_VND_OP_USERIAL_OPEN:
        for (i = 0; i < 50 && access(BT_DEV, F_OK); i++) {
            usleep(100000);             /* driver may still be probing */
        }
        fd = open(BT_DEV, O_RDWR | O_NOCTTY);
        if (fd < 0) {
            LOGE("open %s: %s", BT_DEV, strerror(errno));
            return -1;
        }
        fds = param;
        for (i = 0; i < CH_MAX; i++) {
            fds[i] = fd;
        }
        LOGI("opened %s (fd %d)", BT_DEV, fd);
        return 1;                       /* one fd: H4 framing */
    case BT_VND_OP_USERIAL_CLOSE:
        if (fd >= 0) {
            close(fd);
            fd = -1;
        }
        return 0;
    case BT_VND_OP_FW_CFG:
        if (cb && cb->fwcfg_cb) {
            cb->fwcfg_cb(BT_VND_OP_RESULT_SUCCESS);
        }
        return 0;
    case BT_VND_OP_SCO_CFG:
        if (cb && cb->scocfg_cb) {
            cb->scocfg_cb(BT_VND_OP_RESULT_SUCCESS);
        }
        return 0;
    case BT_VND_OP_GET_LPM_IDLE_TIMEOUT:
        *(unsigned int *)param = 3000;
        return 0;
    case BT_VND_OP_LPM_SET_MODE:
        if (cb && cb->lpm_cb) {
            cb->lpm_cb(BT_VND_OP_RESULT_SUCCESS);
        }
        return 0;
    case BT_VND_OP_LPM_WAKE_SET_STATE:
        return 0;
    case BT_VND_OP_EPILOG:
        if (cb && cb->epilog_cb) {
            cb->epilog_cb(BT_VND_OP_RESULT_SUCCESS);
        }
        return 0;
    default:
        return -1;
    }
}

static void goya_cleanup(void)
{
    if (fd >= 0) {
        close(fd);
        fd = -1;
    }
    cb = NULL;
}

const bt_vendor_interface_t BLUETOOTH_VENDOR_LIB_INTERFACE = {
    sizeof(bt_vendor_interface_t), goya_init, goya_op, goya_cleanup,
};
