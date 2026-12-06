/* goya-fbfix: put the vendor pxa168fb driver into BGRA888 mode (red in the
 * low byte), which is what Android's gralloc.default renders (RGBX_8888).
 * Without it the CM11 UI shows red and blue swapped. */
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <linux/fb.h>
#include <sys/mman.h>
#include <stdint.h>
#include <stdlib.h>

#define LCD_BASE        0xd420b000u
#define LCD_DMA_CTRL0   0x190
#define CFG_GRA_SWAPRB  (1u << 12)

/*
 * The driver only writes its queued DMA_CTRL0 at a frame interrupt it
 * enables while someone pans or waits for vsync, which a single-buffered
 * Android never does (and it re-writes the old value after a resume), so
 * keep the swap bit right directly.  Returns 1 if it had to change it.
 */
static int fix_reg(void)
{
    static volatile uint32_t *lcd;
    uint32_t v;

    if (!lcd) {
        int fd = open("/dev/mem", O_RDWR | O_SYNC);
        void *p;

        if (fd < 0) {
            return -1;
        }
        p = mmap(NULL, 0x1000, PROT_READ | PROT_WRITE, MAP_SHARED, fd, LCD_BASE);
        close(fd);
        if (p == MAP_FAILED) {
            return -1;
        }
        lcd = p;
    }
    v = lcd[LCD_DMA_CTRL0 / 4];
    if (((v >> 16) & 0xf) == 4 && (v & CFG_GRA_SWAPRB)) {   /* 32-bit, swapped */
        lcd[LCD_DMA_CTRL0 / 4] = v & ~CFG_GRA_SWAPRB;
        return 1;
    }
    return 0;
}

static void watch(void)
{
    /* stay around (in the background) and keep it right */
    fflush(stdout);
    if (fork() == 0) {
        int n = open("/dev/null", O_RDWR);
        dup2(n, 0); dup2(n, 1); dup2(n, 2);
        setsid();
        for (;;) {
            fix_reg();
            sleep(1);
        }
    }
}

int main(int argc, char **argv)
{
    const char *dev = argc > 1 ? argv[1] : "/dev/graphics/fb0";

    /*
     * --reg-only: leave the framebuffer format alone (Lollipop's gralloc and
     * the emulator's libagl render the BGRA the 3.4 kernel reports) and only
     * keep the LCD's red/blue swap bit off.
     */
    if (argc > 2 && !strcmp(argv[2], "--reg-only")) {
        printf("register: %d\n", fix_reg());
        if (argc > 3 && !strcmp(argv[3], "--watch")) {
            watch();
        }
        return 0;
    }
    struct fb_var_screeninfo v;
    int fd = open(dev, O_RDWR);

    if (fd < 0 || ioctl(fd, FBIOGET_VSCREENINFO, &v) < 0) {
        perror(dev);
        return 1;
    }
    printf("before: %ux%u virt %ux%u bpp %u r%u g%u b%u a%u/%u nonstd %#x\n",
           v.xres, v.yres, v.xres_virtual, v.yres_virtual, v.bits_per_pixel,
           v.red.offset, v.green.offset, v.blue.offset, v.transp.offset,
           v.transp.length, v.nonstd);
    if (v.bits_per_pixel != 32) {
        printf("not 32 bpp, nothing to do\n");
        return 0;
    }
    v.red.offset = 0;    v.red.length = 8;
    v.green.offset = 8;  v.green.length = 8;
    v.blue.offset = 16;  v.blue.length = 8;
    v.transp.offset = 24; v.transp.length = 8;
    v.nonstd = 0;
    v.activate = FB_ACTIVATE_NOW | FB_ACTIVATE_FORCE;
    if (ioctl(fd, FBIOPUT_VSCREENINFO, &v) < 0) {
        printf("FBIOPUT_VSCREENINFO: %s\n", strerror(errno));
        return 1;
    }
    ioctl(fd, FBIOGET_VSCREENINFO, &v);
    printf("after:  r%u g%u b%u a%u\n", v.red.offset, v.green.offset,
           v.blue.offset, v.transp.offset);
    /*
     * The driver queues register changes for the next frame interrupt,
     * which it only enables while someone pans or waits for vsync; a
     * single-buffered Android never does, so do it once here.
     */
    if (ioctl(fd, FBIOPAN_DISPLAY, &v) < 0)
        printf("FBIOPAN_DISPLAY: %s\n", strerror(errno));
    printf("register: %d\n", fix_reg());
    if (argc > 2 && !strcmp(argv[2], "--watch")) {
        /* stay around (in the background) and keep it right */
        fflush(stdout);
        if (fork() == 0) {
            int n = open("/dev/null", O_RDWR);

            dup2(n, 0); dup2(n, 1); dup2(n, 2);
            setsid();
            for (;;) {
                fix_reg();
                sleep(1);
            }
        }
    }
    return 0;
}
