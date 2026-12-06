#!/usr/bin/env python3
"""
goyaflash.py - build and "flash" an emulated SM-T110 (goyawifi) eMMC image.

The image has the real eMMC layout, so the emulator can run the stock
Samsung boot chain (OBM -> S-Boot -> boot logo -> kernel):

  boot0 (2 MiB)  TIMH at 0, OBM at 0x80000        (as BootROM expects)
  boot1 (2 MiB)  unused
  user area      GPT (p1..p16 named after the PIT), Samsung PIT at sector
                 0x22, DTim/LOKE (S-Boot), PARAM (boot logos), RECOVERY,
                 KERNEL, CACHE, SYSTEM, USER (= /data) ...

Pure Python 3 (Windows, Linux, macOS), no extra packages.

Usage examples:
  goyaflash.py create emmc.img                       # empty 8 GB eMMC
  goyaflash.py flash emmc.img obm.bin timh.bin loke_1st.bin param.lfs ...
  goyaflash.py flash emmc.img KERNEL=boot.img RECOVERY=twrp.img
  goyaflash.py odin emmc.img T110XXUAOC1_HOME.tar.md5   # whole Odin package
  goyaflash.py info emmc.img
  goyaflash.py read emmc.img PARAM param-out.lfs

Files are matched to partitions by PIT file name (boot.img -> KERNEL,
recovery.img -> RECOVERY, param.lfs -> PARAM, ...) or given as NAME=file.
Android sparse images (system.img from Odin packages) are expanded.
"""
import argparse, base64, binascii, hashlib, io, os, struct, sys, tarfile, uuid, zlib

SECTOR = 512
BOOT_PART = 2 * 1024 * 1024
USER_SIZE = 8 * 1024 ** 3 - 2 * BOOT_PART  # image = 8 GiB (QEMU wants a power of 2)
PIT_SECTOR = 0x22
PIT_MAGIC = 0x12349876

# GOYAwifi.pit from an SM-T110 (27 entries + signature), zlib + base64
DEFAULT_PIT = """
eNorm2EiJM3AwODs7xsf4hhk5BPsaWpiaMAAA0xAHAClGWGCLHBphhBPXw8GPKAkMzdDLykzj4EC
ALLbDYhZoW5QAmIBJPkAzxC8+t39Ix3LM9My9QoySyhxgzuSG4yA+Jw8Qt7XxdTDJQi3/twUU73M
3HQGSsOBEckNDAqoAeEb5IJXf1BqTmZiUk6qS2JJIrlxwgTFcDcYYLgh3smbgaYAZD8zshsc0Nzg
GmDEwEB7N7BA3cDKAM0kCxDyrm7BePWnphVTJT2wIofDByAuQI7v4tSistQU3OkBvzyxbmBDLh9S
gCQPQt7H39s13sgPZ8LMyc9OjTfKS6GkjADZzY7shhIsbjAMDsHrBsPiEkrdwIEcFw1AsgGpjHIM
cvTFo78gsSgxVy8nrZjCuOBEdgNIBMkNQa7O/mGuQZG49BelJueXpRZVUpIwQW7gQgkHVDd4uwb5
ufrg1p+Un19CacYAuYEbJRyApcUBpPLB38UVX1wUJaZk5lPoCJAbeJDLhwPMKOHgF+aLVz9Qnirl
Ay+yGxyAJZYDG1zew9PFxdUPt/6MzJSU1DzKnAFyAx+yGxqAqeMAF1ze2dHZwxWP/uTE5IxUKsQF
P0o4iDIwdOjD5YMjg0PwJYjiyuKS1FzKw0EA2Q0nUIvE0GDXIHz6S4FFdQqo3sbhiqLU3MTMPPxl
OcgNgcjlJAtqW87fCX+azE/KpbQpB7bbA9kNCYwobnAJyczVC4IWRFj0E5In1g2eyG4owOKGgKLM
3ETsVhCSJ9YNXuhllANC3jkg3tfRE3fmhMpTFB8gN3ijtKOYUdpRIDuCHRnwuiHYkbIkAXKDD7Ib
ArCGgxGBcDCitO72RXbDBGzhYEQgHIwojgs/ZDcsYIa075HTnHMATv2E5AmBpcxFfqKJFdJu3e++
XZNe9phbd24m4xTD1vDuuKBvV7e0HPh81ubUWs0asw4DrzlG665dL/M+3ct6y+ya+q5p1w/FH0tq
SxTbWGZi4n2RPUBk0m+lCxw6M9+KPHYztf/NskvrsUb7zV23r80J2scz68ACtqaMazLLzr/XCDMW
YP4r3nzuynfHy9w5Otq21QWLn//ec1v/XBon2+dSDmNv/riAmY4uGWU31xy9qSO33eig2qoFWht0
etsPMvldzWS2kVnrGLZQwfuiTYm+XN5pq6h9c64c6M179GFr9oaZ2VN+1nFO/PK5QnDFHQlD/sJV
woqRFXJOHwODle8Eb/m+RLRDa62u5oQznr/OP3IFAN6mKGA=
"""

# ----------------------------------------------------------------- PIT

class Part:
    def __init__(self, raw):
        (self.bin_type, self.dev_type, self.id, self.attr, self.update,
         self.start, self.count, self.fota_off,
         self.fota_size) = struct.unpack('<9I', raw[:36])
        self.name = raw[36:68].split(b'\0')[0].decode('latin1')
        self.file = raw[68:100].split(b'\0')[0].decode('latin1')
        self.fota = raw[100:132].split(b'\0')[0].decode('latin1')
        # dev 2 = MMC; TIMH/OBM live in the eMMC boot0 partition
        self.boot0 = self.name in ('TIMH', 'OBM')

    def __repr__(self):
        return f"{self.id:3} {self.name:14} start={self.start:#x} count={self.count:#x} file={self.file}"


def parse_pit(data):
    magic, n = struct.unpack('<II', data[:8])
    if magic != PIT_MAGIC:
        raise SystemExit("not a Samsung PIT file")
    parts = []
    for i in range(n):
        raw = data[28 + i * 132: 28 + (i + 1) * 132]
        parts.append(Part(raw))
    return parts


def default_pit():
    return zlib.decompress(base64.b64decode(''.join(DEFAULT_PIT.split())))

# ---------------------------------------------------------- image file

class Image:
    def __init__(self, path, create=False, size=None, pit=None):
        self.path = path
        if create:
            total = 2 * BOOT_PART + (size or USER_SIZE)
            f = open(path, 'wb')
            _make_sparse(f)
            f.truncate(total)
            f.close()
        self.f = open(path, 'r+b')
        self.f.seek(0, 2)
        self.size = self.f.tell()
        self.user_size = self.size - 2 * BOOT_PART
        if pit is None:
            pit = self.read_user(PIT_SECTOR * SECTOR, 8192)
            if struct.unpack('<I', pit[:4])[0] != PIT_MAGIC:
                pit = default_pit()
        self.pit_raw = pit
        self.parts = parse_pit(pit)

    # user-area / boot0 accessors
    def write_user(self, off, data):
        self.f.seek(2 * BOOT_PART + off); self.f.write(data)

    def read_user(self, off, n):
        self.f.seek(2 * BOOT_PART + off); return self.f.read(n)

    def part(self, key):
        key = os.path.basename(key)
        for p in self.parts:
            if key.lower() in (p.name.lower(), p.file.lower()):
                return p
        # Odin packages sometimes carry *.img.ext4, *.lz4 etc.
        stem = key.split('.')[0].lower()
        for p in self.parts:
            if p.file and stem == p.file.split('.')[0].lower():
                return p
        return None

    def part_bytes(self, p):
        if p.count:
            return p.count * SECTOR
        return self.user_size - p.start * SECTOR - 34 * SECTOR   # "remained"

    def write_part(self, p, src, size_hint=None):
        """src: bytes or file object; Android sparse images are expanded."""
        if isinstance(src, (bytes, bytearray)):
            src = io.BytesIO(src)
        head = src.read(28); src.seek(0)
        limit = self.part_bytes(p)
        if p.boot0:
            base = p.start * SECTOR
            def put(off, data):
                self.f.seek(base + off); self.f.write(data)
            limit = BOOT_PART - base
        else:
            base = p.start * SECTOR
            def put(off, data):
                self.write_user(base + off, data)
        if struct.unpack('<I', head[:4])[0] == 0xED26FF3A:
            n = unsparse(src, put, limit)
        else:
            n = 0
            while True:
                b = src.read(1 << 20)
                if not b:
                    break
                if n + len(b) > limit:
                    raise SystemExit(f"{p.name}: image larger than partition ({limit} bytes)")
                put(n, b); n += len(b)
        print(f"  {p.name:14} <- {n:>11,} bytes")
        return n

    def write_gpt(self):
        """GPT with p1..p16 = PIT ids 1..16 (what S-Boot creates)."""
        lba_count = self.user_size // SECTOR
        disk_guid = uuid.UUID(bytes=hashlib.md5(b'goyawifi-emmc').digest())
        basic = uuid.UUID('EBD0A0A2-B9E5-4433-87C0-68B6B72699C7')
        entries = bytearray(128 * 128)
        for p in self.parts:
            if 1 <= p.id <= 128 and not p.boot0 and p.dev_type == 2 and p.id < 70:
                first = p.start
                last = (first + p.count - 1) if p.count else lba_count - 34
                ent = struct.pack('<16s16sQQQ72s', basic.bytes_le,
                                  uuid.UUID(bytes=hashlib.md5(p.name.encode()).digest()).bytes_le,
                                  first, last, 0, p.name.encode('utf-16-le'))
                entries[(p.id - 1) * 128:p.id * 128] = ent
        ecrc = binascii.crc32(entries) & 0xffffffff

        def header(cur, backup, entries_lba):
            h = struct.pack('<8sIIIIQQQQ16sQIII', b'EFI PART', 0x10000, 92, 0, 0,
                            cur, backup, 34, lba_count - 34, disk_guid.bytes_le,
                            entries_lba, 128, 128, ecrc)
            crc = binascii.crc32(h) & 0xffffffff
            h = h[:16] + struct.pack('<I', crc) + h[20:]
            return h + bytes(SECTOR - len(h))
        mbr = bytearray(SECTOR)
        mbr[446:462] = struct.pack('<BBBBBBBBII', 0, 0, 2, 0, 0xEE, 0xff, 0xff, 0xff, 1,
                                   min(lba_count - 1, 0xffffffff))
        mbr[510:512] = b'\x55\xaa'
        self.write_user(0, bytes(mbr))
        self.write_user(SECTOR, header(1, lba_count - 1, 2))
        self.write_user(2 * SECTOR, bytes(entries))
        self.write_user((lba_count - 33) * SECTOR, bytes(entries))
        self.write_user((lba_count - 1) * SECTOR, header(lba_count - 1, 1, lba_count - 33))

    def write_pit(self):
        self.write_user(PIT_SECTOR * SECTOR, self.pit_raw)

    def close(self):
        self.f.close()


def _make_sparse(f):
    """Mark a new file sparse on NTFS so an 8 GB image costs no disk space."""
    if os.name != 'nt':
        return
    try:
        import ctypes, msvcrt
        from ctypes import wintypes
        FSCTL_SET_SPARSE = 0x000900C4
        h = msvcrt.get_osfhandle(f.fileno())
        ret = wintypes.DWORD()
        ctypes.windll.kernel32.DeviceIoControl(h, FSCTL_SET_SPARSE, None, 0, None, 0,
                                               ctypes.byref(ret), None)
    except Exception:
        pass


def unsparse(src, put, limit):
    """Expand an Android sparse image (simg) through put(offset, bytes)."""
    hdr = src.read(28)
    magic, major, minor, fhs, chs, blk, total_blks, total_chunks, _ = \
        struct.unpack('<IHHHHIIII', hdr)
    src.read(fhs - 28)
    if blk * total_blks > limit:
        raise SystemExit("sparse image larger than partition")
    off = 0
    for _ in range(total_chunks):
        ctype, _, nblk, tsize = struct.unpack('<HHII', src.read(12))
        src.read(chs - 12)
        n = nblk * blk
        if ctype == 0xCAC1:             # raw
            left = n
            while left:
                b = src.read(min(left, 1 << 20)); put(off + n - left, b); left -= len(b)
        elif ctype == 0xCAC2:           # fill
            fill = src.read(4)
            if fill != b'\0\0\0\0':
                chunk = fill * (min(n, 1 << 20) // 4)
                done = 0
                while done < n:
                    m = min(len(chunk), n - done); put(off + done, chunk[:m]); done += m
        elif ctype == 0xCAC3:           # don't care
            pass
        elif ctype == 0xCAC4:           # crc
            src.read(4)
        off += n
    return off

# ------------------------------------------------------------ commands

def load_items(img, items):
    out = []
    for it in items:
        if '=' in it and not os.path.exists(it):
            name, path = it.split('=', 1)
        else:
            name, path = os.path.basename(it), it
        p = img.part(name)
        if not p:
            raise SystemExit(f"no PIT partition for '{name}' (use NAME=file)")
        out.append((p, path))
    return out


def cmd_create(a):
    pit = open(a.pit, 'rb').read() if a.pit else default_pit()
    size = int(a.size * 1024 * 1024) if a.size else None
    img = Image(a.image, create=True, size=size, pit=pit)
    img.write_gpt(); img.write_pit()
    print(f"created {a.image}: boot0/boot1 2 MiB + user {img.user_size / 1048576:.0f} MiB, "
          f"{len(img.parts)} PIT partitions")
    if a.files:
        for p, path in load_items(img, a.files):
            with open(path, 'rb') as f:
                img.write_part(p, f)
    img.close()


def cmd_flash(a):
    img = Image(a.image)
    for p, path in load_items(img, a.files):
        with open(path, 'rb') as f:
            img.write_part(p, f)
    img.close()


def cmd_odin(a):
    img = Image(a.image)
    for pkg in a.packages:
        print(f"{pkg}:")
        with tarfile.open(pkg, 'r:') as t:
            for m in t:
                if not m.isfile():
                    continue
                if m.name.endswith('.pit'):
                    print("  (PIT in package: keeping the PIT already on the image)")
                    continue
                p = img.part(m.name)
                if not p:
                    print(f"  skip {m.name} (not in PIT)")
                    continue
                img.write_part(p, t.extractfile(m))
    img.close()


def cmd_info(a):
    img = Image(a.image)
    print(f"{a.image}: user area {img.user_size / 1048576:.0f} MiB")
    for p in sorted(img.parts, key=lambda p: (not p.boot0, p.start)):
        where = 'boot0' if p.boot0 else 'user '
        print(f"  {where} id {p.id:3} {p.name:14} sector {p.start:#9x} "
              f"{img.part_bytes(p) / 1048576:9.2f} MiB  {p.file}")
    img.close()


def cmd_read(a):
    img = Image(a.image)
    p = img.part(a.name)
    if p.boot0:
        img.f.seek(p.start * SECTOR); data = img.f.read(BOOT_PART - p.start * SECTOR)
    else:
        data = img.read_user(p.start * SECTOR, img.part_bytes(p))
    open(a.out, 'wb').write(data)
    print(f"{p.name}: {len(data)} bytes -> {a.out}")


# ------------------------------------------------- microSD (FAT32)

def make_sdcard(path, files, size_mb=None):
    """MBR + one FAT32 partition holding @files, sized to a power of two
    (QEMU's SD card model requires that).  Pure Python."""
    need = sum(os.path.getsize(f) for f in files) + 64 * 1024 * 1024
    size = 1 << max(28, (need - 1).bit_length())          # >= 256 MiB
    if size_mb:
        size = max(size, 1 << (int(size_mb * 1048576) - 1).bit_length())
    part_lba = 2048
    part_sectors = size // SECTOR - part_lba
    cluster = 4096 if size >= (1 << 30) else 2048 if size >= (1 << 29) else 1024
    spc = cluster // SECTOR
    reserved = 32
    # FAT size: solve clusters = (part - reserved - 2*fatsz) / spc
    fatsz = 1
    while True:
        clusters = (part_sectors - reserved - 2 * fatsz) // spc
        need_fat = (clusters + 2) * 4 // SECTOR + 1
        if need_fat <= fatsz:
            break
        fatsz = need_fat
    data_lba = reserved + 2 * fatsz          # relative to partition
    f = open(path, 'wb'); _make_sparse(f); f.truncate(size)

    def put(lba, data):
        f.seek(lba * SECTOR); f.write(data)
    mbr = bytearray(SECTOR)
    mbr[446:462] = struct.pack('<BBBBBBBBII', 0, 0xfe, 0xff, 0xff, 0x0c, 0xfe, 0xff, 0xff,
                               part_lba, part_sectors)
    mbr[510:512] = b'\x55\xaa'
    put(0, bytes(mbr))
    bs = bytearray(SECTOR)
    bs[0:3] = b'\xeb\x58\x90'; bs[3:11] = b'GOYAQEMU'
    struct.pack_into('<HBHBHHBHHHII', bs, 11, SECTOR, spc, reserved, 2, 0, 0, 0xf8, 0,
                     63, 255, part_lba, part_sectors)
    struct.pack_into('<IHHIHH', bs, 36, fatsz, 0, 0, 2, 1, 6)
    struct.pack_into('<BBBI11s8s', bs, 64, 0x80, 0, 0x29, 0x20261127, b'NO NAME    ', b'FAT32   ')
    bs[510:512] = b'\x55\xaa'
    fsinfo = bytearray(SECTOR)
    struct.pack_into('<I', fsinfo, 0, 0x41615252); struct.pack_into('<I', fsinfo, 484, 0x61417272)
    struct.pack_into('<II', fsinfo, 488, 0xffffffff, 0xffffffff); fsinfo[510:512] = b'\x55\xaa'
    for base in (0, 6):
        put(part_lba + base, bytes(bs)); put(part_lba + base + 1, bytes(fsinfo))

    fat = {0: 0x0ffffff8, 1: 0x0fffffff, 2: 0x0fffffff}     # cluster 2 = root dir
    entries = bytearray()
    nxt = 3
    used_names = set()
    for idx, src in enumerate(files):
        name = os.path.basename(src)
        n = os.path.getsize(src)
        ncl = max(1, (n + cluster - 1) // cluster)
        first = nxt
        for c in range(first, first + ncl):
            fat[c] = c + 1
        fat[first + ncl - 1] = 0x0fffffff
        nxt += ncl
        with open(src, 'rb') as inp:
            off = 0
            while True:
                b = inp.read(1 << 22)
                if not b:
                    break
                put(part_lba + data_lba + (first - 2) * spc + off // SECTOR, b)
                off += len(b)
        stem, ext = (name.rsplit('.', 1) + [''])[:2]
        short = ''.join(ch for ch in stem.upper() if ch.isalnum())[:6] + '~%d' % (idx + 1)
        sfn = (short.ljust(8)[:8] + ''.join(ch for ch in ext.upper() if ch.isalnum()).ljust(3)[:3]).encode()
        csum = 0
        for ch in sfn:
            csum = ((csum >> 1) | ((csum & 1) << 7)) + ch & 0xff
        u = name.encode('utf-16-le') + b'\0\0'
        u += b'\xff' * ((-len(u)) % 26)
        parts = [u[i:i + 26] for i in range(0, len(u), 26)]
        for k in range(len(parts), 0, -1):
            pc = parts[k - 1]
            e = bytearray(32)
            e[0] = k | (0x40 if k == len(parts) else 0)
            e[1:11] = pc[0:10]; e[11] = 0x0f; e[13] = csum; e[14:26] = pc[10:22]; e[28:32] = pc[22:26]
            entries += e
        e = bytearray(32)
        e[0:11] = sfn; e[11] = 0x20
        dt = ((2026 - 1980) << 9) | (11 << 5) | 27
        struct.pack_into('<HH', e, 14, 12 << 11, dt)          # created
        struct.pack_into('<H', e, 18, dt)                     # accessed
        struct.pack_into('<HH', e, 22, 12 << 11, dt)          # modified
        struct.pack_into('<H', e, 20, first >> 16)
        struct.pack_into('<H', e, 26, first & 0xffff); struct.pack_into('<I', e, 28, n)
        entries += e
    if len(entries) > cluster:
        raise SystemExit("too many files for the root directory")
    put(part_lba + data_lba, bytes(entries))
    fatbytes = bytearray(fatsz * SECTOR)
    for c, v in fat.items():
        struct.pack_into('<I', fatbytes, c * 4, v)
    put(part_lba + reserved, bytes(fatbytes)); put(part_lba + reserved + fatsz, bytes(fatbytes))
    f.close()
    print(f"{path}: {size >> 20} MiB FAT32 microSD with {len(files)} file(s)")


def cmd_sdcard(a):
    make_sdcard(a.image, a.files, a.size)


# ----------------------------------------------------- PARAM (j4fs)

def j4fs_files(data):
    """Latest version of each file in a Samsung j4fs image: name -> (data offset, length)."""
    off, files, seen = 0x20000, {}, set()
    while off + 0x800 <= len(data) and off not in seen:
        seen.add(off)
        link, typ, flags, ino, x, y, idx, length = struct.unpack_from('<8I', data, off)
        if flags != 0x12345678:
            break
        name = data[off + 32:off + 160].split(b'\0')[0].decode('latin1')
        files[name] = (off + 0x800, length)
        if link in (0, 0xffffffff):
            break
        off = link
    return files


def cmd_param(a):
    img = Image(a.image)
    p = img.part('PARAM')
    size = min(img.part_bytes(p), 4 * 1024 * 1024)
    data = bytearray(img.read_user(p.start * SECTOR, size))
    files = j4fs_files(data)
    if a.extract:
        os.makedirs(a.extract, exist_ok=True)
        for n, (o, l) in files.items():
            open(os.path.join(a.extract, n), 'wb').write(data[o:o + l])
        print(f"{len(files)} files -> {a.extract}")
    if a.bootmode:
        # S-Boot boots RECOVERY while this is 0x01000000 ("reboot recovery")
        val = {'normal': 0, 'recovery': 0x01000000}[a.bootmode]
        name = 'samsung_bootmode_setting.inf'
        if name not in files:
            raise SystemExit(f"{name} not in PARAM")
        o, l = files[name]
        img.write_user(p.start * SECTOR + o, struct.pack('<I', val))
        print(f"{name} = {val:#010x} ({a.bootmode})")
    if not a.extract and not a.bootmode:
        for n, (o, l) in sorted(files.items()):
            print(f"  {l:8}  {n}")
    img.close()


# --- Android boot image / ramdisk editing (used to teach TWRP the host keyboard)

def _cpio_parse(data):
    """newc cpio -> list of [name, mode, body, header fields]."""
    out, o = [], 0
    while o + 110 <= len(data):
        if data[o:o + 6] not in (b'070701', b'070702'):
            break
        f = [int(data[o + 6 + 8 * i:o + 14 + 8 * i], 16) for i in range(13)]
        nsize, fsize = f[11], f[6]
        name = data[o + 110:o + 110 + nsize - 1].decode('utf-8', 'replace')
        o = (o + 110 + nsize + 3) & ~3
        body = data[o:o + fsize]
        o = (o + fsize + 3) & ~3
        if name == 'TRAILER!!!':
            break
        out.append([name, f[1], body, f])
    return out


def _cpio_build(entries):
    out = bytearray()
    ino = 300000
    for name, mode, body, f in entries + [['TRAILER!!!', 0, b'', None]]:
        ino += 1
        nb = name.encode() + b'\0'
        if f is None:
            f = [0] * 13
            f[2] = f[3] = 0
            f[4] = 1 if mode & 0o170000 != 0o040000 else 2
        f = list(f)
        f[0], f[1], f[6], f[11] = ino, mode, len(body), len(nb)
        if name == 'TRAILER!!!':
            f = [0] * 13
            f[4], f[11] = 1, len(nb)
        out += b'070701' + b''.join(b'%08X' % v for v in f) + nb
        out += b'\0' * (-len(out) % 4) + body
        out += b'\0' * (-len(out) % 4)
    return bytes(out)


def patch_bootimg_ramdisk(img, files, append=None, limit=None, require=None):
    """Return a copy of Android boot image @img with @files ({path: (mode,
    bytes)}) put into its ramdisk and @append ({path: bytes}) added to the end
    of existing ramdisk files.  Keeps the ramdisk's compression (xz or gzip)."""
    import gzip, lzma
    if img[:8] != b'ANDROID!':
        raise ValueError("not an Android boot image")
    ks, ka, rs, ra, ss, sa, ta, ps = struct.unpack('<8I', img[8:40])
    hdr_ver = struct.unpack('<I', img[40:44])[0]
    if hdr_ver > 2 or ps < 2048:
        raise ValueError(f"unsupported boot image (header v{hdr_ver})")
    al = lambda n: (n + ps - 1) // ps * ps
    ko, ro = ps, ps + al(ks)
    so = ro + al(rs)
    rd = img[ro:ro + rs]
    if rd[:6] == b'\xfd7zXZ\x00':
        raw, kind = lzma.decompress(rd), 'xz'
    elif rd[:2] == b'\x1f\x8b':
        raw, kind = gzip.decompress(rd), 'gz'
    else:
        raise ValueError("ramdisk is neither xz nor gzip")
    ents = _cpio_parse(raw)
    byname = {e[0]: e for e in ents}
    if require and require not in byname:
        raise ValueError(f"no {require} in the ramdisk")
    for path, extra in (append or {}).items():
        e = byname.get(path)
        if e is None:
            e = [path, 0o100750, b'', None]
            ents.append(e)
            byname[path] = e
        if extra not in e[2]:
            e[2] = e[2] + extra
    for path, (mode, body) in files.items():
        if path in byname:
            byname[path][1], byname[path][2] = mode, body
        else:
            e = [path, mode, body, None]
            ents.append(e)
            byname[path] = e
    raw = _cpio_build(ents)
    if kind == 'xz':
        # the kernel's XZ decoder: LZMA2 only, CRC32 check
        rd = lzma.compress(raw, format=lzma.FORMAT_XZ, check=lzma.CHECK_CRC32,
                           filters=[{'id': lzma.FILTER_LZMA2, 'preset': 6,
                                     'dict_size': 8 << 20}])
    else:
        rd = gzip.compress(raw, 9)
    # second stage, then (header v1/v2) recovery dtbo and dtb
    tail = al(ss)
    if hdr_ver >= 1:
        tail += al(struct.unpack('<I', img[1632:1636])[0])
    if hdr_ver >= 2:
        tail += al(struct.unpack('<I', img[1648:1652])[0])
    rest = img[so:so + tail]
    new = bytearray(img[:ps])
    struct.pack_into('<I', new, 16, len(rd))
    # SHA-1 id is not checked by anything that boots this image
    new += img[ko:ko + al(ks)]
    new += rd + b'\0' * (al(len(rd)) - len(rd))
    new += rest
    new += b'\0' * (-len(new) % ps)
    if limit and len(new) > limit:
        raise ValueError(f"patched image is {len(new)} bytes, partition holds {limit}")
    return bytes(new)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    sub = ap.add_subparsers(dest='cmd', required=True)
    c = sub.add_parser('create', help='make a new empty eMMC image (GPT + PIT)')
    c.add_argument('image'); c.add_argument('files', nargs='*')
    c.add_argument('--pit', help='PIT file (default: built-in SM-T110 PIT)')
    c.add_argument('--size', type=float, help='user area size in MiB (default 8188, total image 8 GiB)')
    c.set_defaults(fn=cmd_create)
    f = sub.add_parser('flash', help='write files to partitions')
    f.add_argument('image'); f.add_argument('files', nargs='+'); f.set_defaults(fn=cmd_flash)
    o = sub.add_parser('odin', help='flash Odin .tar/.tar.md5 packages')
    o.add_argument('image'); o.add_argument('packages', nargs='+'); o.set_defaults(fn=cmd_odin)
    i = sub.add_parser('info', help='show the partition table')
    i.add_argument('image'); i.set_defaults(fn=cmd_info)
    r = sub.add_parser('read', help='dump a partition to a file')
    r.add_argument('image'); r.add_argument('name'); r.add_argument('out'); r.set_defaults(fn=cmd_read)
    sd = sub.add_parser('sdcard', help='make a FAT32 microSD image holding files')
    sd.add_argument('image'); sd.add_argument('files', nargs='*')
    sd.add_argument('--size', type=float, help='minimum size in MiB')
    sd.set_defaults(fn=cmd_sdcard)
    pp = sub.add_parser('param', help='list/extract PARAM (boot logo) files, set boot mode')
    pp.add_argument('image'); pp.add_argument('--extract', metavar='DIR')
    pp.add_argument('--bootmode', choices=['normal', 'recovery'])
    pp.set_defaults(fn=cmd_param)
    a = ap.parse_args()
    a.fn(a)


if __name__ == '__main__':
    main()
