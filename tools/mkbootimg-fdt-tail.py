#!/usr/bin/env python3
"""
Pack zImage + appended DTB (+ FDT-tail initramfs) into an Android v0 boot.img
the way CONFIG_ARM_SAMSUNG_PXA_BOOTFIXUP expects (see
arch/arm/kernel/samsung_pxa_bootfixup.c):

  kernel field = zImage | DTB' | 4 KiB gap | initramfs
  DTB' has /chosen/bootargs, samsung,goyawifi-initrd-size = len(initramfs),
  linux,initrd-start/end placeholders, and fdt_totalsize covering the tail.

Needs fdtput (device-tree-compiler).
"""
import argparse, os, shutil, struct, subprocess, tempfile

PAGE_GAP = 4096

def run(*a):
    subprocess.run(a, check=True)

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--zimage', required=True)
    ap.add_argument('--dtb', required=True)
    ap.add_argument('--initramfs')
    ap.add_argument('--cmdline', default='console=ttyS0,115200 console=tty0')
    ap.add_argument('--board', default='MRVL')
    ap.add_argument('--base', type=lambda x: int(x, 0), default=0x10000000)
    ap.add_argument('--pagesize', type=int, default=2048)
    ap.add_argument('-o', '--output', required=True)
    a = ap.parse_args()

    with tempfile.TemporaryDirectory() as td:
        dtb = os.path.join(td, 'board.dtb')
        shutil.copy(a.dtb, dtb)
        # room for the new properties
        run('dtc', '-I', 'dtb', '-O', 'dtb', '-p', '1024', '-o', dtb, a.dtb)
        run('fdtput', '-t', 's', dtb, '/chosen', 'bootargs', a.cmdline)
        initrd = open(a.initramfs, 'rb').read() if a.initramfs else b''
        if initrd:
            run('fdtput', '-t', 'u', dtb, '/chosen',
                'samsung,goyawifi-initrd-size', str(len(initrd)))
            run('fdtput', '-t', 'u', dtb, '/chosen', 'linux,initrd-start', '0')
            run('fdtput', '-t', 'u', dtb, '/chosen', 'linux,initrd-end', '0')
        blob = bytearray(open(dtb, 'rb').read())
        dt_size = struct.unpack_from('>I', blob, 4)[0]
        blob = blob[:dt_size]
        if initrd:
            blob += bytes(PAGE_GAP) + initrd
            struct.pack_into('>I', blob, 4, len(blob))

    kernel = open(a.zimage, 'rb').read() + bytes(blob)
    if len(kernel) > 16 * 1024 * 1024:
        raise SystemExit('kernel payload exceeds the 16 MiB KERNEL partition')

    ps = a.pagesize
    hdr = struct.pack('<8sIIIIIIII', b'ANDROID!', len(kernel), a.base + 0x8000,
                      0, a.base + 0x01000000, 0, a.base + 0x00f00000,
                      a.base + 0x100, ps)
    hdr += struct.pack('<II', 0, 0)                 # header_version, os_version
    hdr += a.board.encode()[:16].ljust(16, b'\0')
    hdr += a.cmdline.encode()[:511].ljust(512, b'\0')
    hdr += bytes(32) + bytes(1024)
    pad = lambda b: b + bytes((-len(b)) % ps)
    with open(a.output, 'wb') as f:
        f.write(pad(hdr))
        f.write(pad(kernel))
    print(f'{a.output}: kernel+dtb+initramfs {len(kernel)} bytes '
          f'(initramfs {len(initrd)}), entry 0x{a.base + 0x8000:08x}')

if __name__ == '__main__':
    main()
