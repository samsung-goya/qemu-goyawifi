/*
 * goya-elfpatch - in-place DT_NEEDED edits for 32-bit ARM ELF libraries
 *
 *   goya-elfpatch FILE rename OLD NEW   rename DT_NEEDED OLD to NEW
 *                                       (NEW no longer than OLD)
 *   goya-elfpatch FILE add NEW          turn the DT_SONAME entry into a
 *                                       DT_NEEDED for NEW (bionic 5.x does
 *                                       not use DT_SONAME)
 *
 * Both are idempotent: if FILE already needs NEW, nothing is written.
 * Exit status: 0 patched or already patched, 1 not applicable, 2 error.
 */
#include <elf.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static unsigned char *img;
static size_t img_len;

static long v2off(Elf32_Phdr *ph, int n, Elf32_Addr va)
{
    for (int i = 0; i < n; i++) {
        if (ph[i].p_type == PT_LOAD && va >= ph[i].p_vaddr &&
            va < ph[i].p_vaddr + ph[i].p_filesz) {
            return ph[i].p_offset + (va - ph[i].p_vaddr);
        }
    }
    return -1;
}

int main(int argc, char **argv)
{
    int fd, add;
    struct stat st;
    Elf32_Ehdr *eh;
    Elf32_Phdr *ph;
    Elf32_Dyn *dyn = NULL, *d, *son = NULL, *old = NULL;
    long stroff = -1;
    const char *oldn = NULL, *newn;
    size_t ndyn = 0;

    if (argc == 5 && !strcmp(argv[2], "rename")) {
        add = 0; oldn = argv[3]; newn = argv[4];
    } else if (argc == 4 && !strcmp(argv[2], "add")) {
        add = 1; newn = argv[3];
    } else {
        fprintf(stderr, "usage: %s FILE rename OLD NEW | FILE add NEW\n",
                argv[0]);
        return 2;
    }
    fd = open(argv[1], O_RDWR);
    if (fd < 0 || fstat(fd, &st) < 0) {
        perror(argv[1]);
        return 2;
    }
    img_len = st.st_size;
    img = malloc(img_len);
    if (!img || read(fd, img, img_len) != (ssize_t)img_len) {
        perror("read");
        return 2;
    }
    eh = (Elf32_Ehdr *)img;
    if (img_len < sizeof(*eh) || memcmp(eh->e_ident, ELFMAG, SELFMAG) ||
        eh->e_ident[EI_CLASS] != ELFCLASS32 ||
        eh->e_phoff + (size_t)eh->e_phnum * sizeof(*ph) > img_len) {
        fprintf(stderr, "%s: not a 32-bit ELF\n", argv[1]);
        return 2;
    }
    ph = (Elf32_Phdr *)(img + eh->e_phoff);
    for (int i = 0; i < eh->e_phnum; i++) {
        if (ph[i].p_type == PT_DYNAMIC &&
            ph[i].p_offset + ph[i].p_filesz <= img_len) {
            dyn = (Elf32_Dyn *)(img + ph[i].p_offset);
            ndyn = ph[i].p_filesz / sizeof(*dyn);
        }
    }
    if (!dyn) {
        fprintf(stderr, "%s: no dynamic section\n", argv[1]);
        return 2;
    }
    for (d = dyn; d < dyn + ndyn && d->d_tag != DT_NULL; d++) {
        if (d->d_tag == DT_STRTAB) {
            stroff = v2off(ph, eh->e_phnum, d->d_un.d_ptr);
        }
    }
    if (stroff < 0) {
        fprintf(stderr, "%s: no string table\n", argv[1]);
        return 2;
    }
    for (d = dyn; d < dyn + ndyn && d->d_tag != DT_NULL; d++) {
        const char *s = (const char *)img + stroff + d->d_un.d_val;

        if ((size_t)(stroff + d->d_un.d_val) >= img_len) {
            continue;
        }
        if (d->d_tag == DT_NEEDED && !strcmp(s, newn)) {
            printf("%s: already needs %s\n", argv[1], newn);
            return 0;
        }
        if (d->d_tag == DT_NEEDED && oldn && !strcmp(s, oldn)) {
            old = d;
        }
        if (d->d_tag == DT_SONAME) {
            son = d;
        }
    }
    d = add ? son : old;
    if (!d) {
        fprintf(stderr, "%s: no %s entry\n", argv[1],
                add ? "DT_SONAME" : oldn);
        return 1;
    }
    {
        char *s = (char *)img + stroff + d->d_un.d_val;
        size_t room = strlen(s);

        if (strlen(newn) > room) {
            fprintf(stderr, "%s: '%s' does not fit in '%s'\n", argv[1],
                    newn, s);
            return 1;
        }
        memset(s, 0, room);
        memcpy(s, newn, strlen(newn));
        d->d_tag = DT_NEEDED;
    }
    if (pwrite(fd, img, img_len, 0) != (ssize_t)img_len || fsync(fd)) {
        perror("write");
        return 2;
    }
    close(fd);
    printf("%s: now needs %s\n", argv[1], newn);
    return 0;
}
