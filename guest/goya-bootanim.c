/*
 * goya-bootanim IN.zip OUT.zip [FPS]
 *
 * Makes a lighter copy of an Android boot animation for the emulator: keeps
 * every Nth frame of each part and lowers the frame rate in desc.txt by the
 * same factor, so the animation plays at the same speed with far fewer
 * frames for the (software-rendered, emulated) bootanimation to draw.
 * Boot animations are "stored" (uncompressed) zips; that's all this handles.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

static uint32_t crc_table[256];

static void crc_init(void)
{
    for (uint32_t i = 0; i < 256; i++) {
        uint32_t c = i;
        for (int k = 0; k < 8; k++) {
            c = c & 1 ? 0xedb88320u ^ (c >> 1) : c >> 1;
        }
        crc_table[i] = c;
    }
}

static uint32_t crc32(const uint8_t *p, size_t n)
{
    uint32_t c = 0xffffffffu;
    while (n--) {
        c = crc_table[(c ^ *p++) & 0xff] ^ (c >> 8);
    }
    return c ^ 0xffffffffu;
}

static uint16_t rd16(const uint8_t *p) { return p[0] | p[1] << 8; }
static uint32_t rd32(const uint8_t *p) { return rd16(p) | (uint32_t)rd16(p + 2) << 16; }
static void wr16(uint8_t *p, uint16_t v) { p[0] = v; p[1] = v >> 8; }
static void wr32(uint8_t *p, uint32_t v) { wr16(p, v); wr16(p + 2, v >> 16); }

struct ent {
    char name[256];
    uint8_t *data;
    uint32_t len, crc, off;
};

int main(int argc, char **argv)
{
    FILE *f;
    uint8_t *z;
    long zl;
    struct ent *e;
    int ne = 0, i, keep_every, old_fps = 0, new_fps;
    int target = argc > 3 ? atoi(argv[3]) : 12;
    char desc[4096];
    size_t dl = 0;

    if (argc < 3) {
        fprintf(stderr, "usage: %s IN.zip OUT.zip [FPS]\n", argv[0]);
        return 2;
    }
    crc_init();
    f = fopen(argv[1], "rb");
    if (!f) {
        perror(argv[1]);
        return 1;
    }
    fseek(f, 0, SEEK_END);
    zl = ftell(f);
    rewind(f);
    z = malloc(zl);
    if (!z || fread(z, 1, zl, f) != (size_t)zl) {
        fprintf(stderr, "read failed\n");
        return 1;
    }
    fclose(f);
    e = calloc(4096, sizeof(*e));

    /* walk the local file headers */
    for (long o = 0; o + 30 <= zl && rd32(z + o) == 0x04034b50 && ne < 4096;) {
        uint16_t method = rd16(z + o + 8), flags = rd16(z + o + 6);
        uint32_t csize = rd32(z + o + 18);
        uint16_t nl = rd16(z + o + 26), xl = rd16(z + o + 28);

        if (method != 0 || (flags & 8)) {
            fprintf(stderr, "not a stored zip; left alone\n");
            return 3;
        }
        if (nl >= sizeof(e[ne].name)) {
            return 3;
        }
        memcpy(e[ne].name, z + o + 30, nl);
        e[ne].name[nl] = 0;
        e[ne].data = z + o + 30 + nl + xl;
        e[ne].len = csize;
        ne++;
        o += 30 + nl + xl + csize;
    }

    /* desc.txt: "W H FPS" then part lines */
    for (i = 0; i < ne && strcmp(e[i].name, "desc.txt"); i++) {
    }
    if (i == ne || e[i].len >= sizeof(desc) - 16) {
        fprintf(stderr, "no desc.txt\n");
        return 3;
    }
    {
        int w, h;
        char rest[4096];
        char *nlp;

        memcpy(rest, e[i].data, e[i].len);
        rest[e[i].len] = 0;
        if (sscanf(rest, "%d %d %d", &w, &h, &old_fps) != 3 || old_fps <= 0) {
            return 3;
        }
        keep_every = old_fps > target ? old_fps / target : 1;
        if (keep_every <= 1) {
            fprintf(stderr, "already %d fps; left alone\n", old_fps);
            return 4;
        }
        new_fps = old_fps / keep_every;
        nlp = strchr(rest, '\n');
        dl = snprintf(desc, sizeof(desc), "%d %d %d%s", w, h, new_fps,
                      nlp ? nlp : "\n");
        e[i].data = (uint8_t *)desc;
        e[i].len = dl;
    }

    /* drop frames: in each directory keep the 0th, Nth, 2Nth... file */
    {
        char dir[256] = "";
        int idx = 0, kept = 0, dropped = 0;

        for (i = 0; i < ne; i++) {
            char *slash = strrchr(e[i].name, '/');
            size_t l = strlen(e[i].name);

            if (!slash || slash == e[i].name + l - 1) {
                continue;               /* top-level file or directory */
            }
            if (strncmp(dir, e[i].name, slash - e[i].name) ||
                dir[slash - e[i].name]) {
                memcpy(dir, e[i].name, slash - e[i].name);
                dir[slash - e[i].name] = 0;
                idx = 0;
            }
            if (idx++ % keep_every) {
                e[i].name[0] = 0;       /* dropped */
                dropped++;
            } else {
                kept++;
            }
        }
        fprintf(stderr, "%d -> %d fps, %d frames kept, %d dropped\n",
                old_fps, new_fps, kept, dropped);
    }

    /* write: local headers, then the central directory */
    f = fopen(argv[2], "wb");
    if (!f) {
        perror(argv[2]);
        return 1;
    }
    {
        uint32_t off = 0, cdoff, cdlen = 0;
        int n = 0;
        uint8_t h[46];

        for (i = 0; i < ne; i++) {
            uint16_t nl = strlen(e[i].name);

            if (!nl) {
                continue;
            }
            e[i].crc = crc32(e[i].data, e[i].len);
            e[i].off = off;
            memset(h, 0, 30);
            wr32(h, 0x04034b50);
            wr16(h + 4, 10);
            wr32(h + 14, e[i].crc);
            wr32(h + 18, e[i].len);
            wr32(h + 22, e[i].len);
            wr16(h + 26, nl);
            fwrite(h, 1, 30, f);
            fwrite(e[i].name, 1, nl, f);
            fwrite(e[i].data, 1, e[i].len, f);
            off += 30 + nl + e[i].len;
        }
        cdoff = off;
        for (i = 0; i < ne; i++) {
            uint16_t nl = strlen(e[i].name);

            if (!nl) {
                continue;
            }
            memset(h, 0, 46);
            wr32(h, 0x02014b50);
            wr16(h + 4, 10);
            wr16(h + 6, 10);
            wr32(h + 16, e[i].crc);
            wr32(h + 20, e[i].len);
            wr32(h + 24, e[i].len);
            wr16(h + 28, nl);
            wr32(h + 42, e[i].off);
            fwrite(h, 1, 46, f);
            fwrite(e[i].name, 1, nl, f);
            cdlen += 46 + nl;
            n++;
        }
        memset(h, 0, 22);
        wr32(h, 0x06054b50);
        wr16(h + 8, n);
        wr16(h + 10, n);
        wr32(h + 12, cdlen);
        wr32(h + 16, cdoff);
        fwrite(h, 1, 22, f);
    }
    if (fclose(f)) {
        perror(argv[2]);
        return 1;
    }
    return 0;
}
