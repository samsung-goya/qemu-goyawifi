#!/usr/bin/env python3
"""Merge extra entries into a (compressed) newc initramfs as ONE archive.

Original entries are copied byte-for-byte (headers, modes, owners); entries
from the extra archive replace same-named originals; the result is a single
cpio stream (goyawifi kernels stop unpacking after the first archive).
usage: cpio-merge.py original.cpio[.xz|.gz] extra.cpio out.cpio
"""
import gzip, lzma, sys

def load(path):
    d = open(path, 'rb').read()
    if d[:6] == b'\xfd7zXZ\x00':
        return lzma.decompress(d)
    if d[:2] == b'\x1f\x8b':
        return gzip.decompress(d)
    return d

def entries(d):
    """All entries of every archive in the stream (Android ramdisks are
    several concatenated cpio archives); trailers and padding are skipped."""
    off = 0
    while off + 110 <= len(d):
        if d[off:off + 4] == b'\0\0\0\0':
            off += 4
            continue
        h = d[off:off + 110]
        assert h[:6] in (b'070701', b'070702'), f'bad cpio magic at {off}'
        namesz = int(h[94:102], 16)
        filesz = int(h[54:62], 16)
        name_end = off + 110 + namesz
        name = d[off + 110:name_end - 1].decode()
        data_off = (name_end + 3) & ~3
        end = (data_off + filesz + 3) & ~3
        if name != 'TRAILER!!!':
            yield name, d[off:end]
        off = end

orig, extra = load(sys.argv[1]), load(sys.argv[2])
def is_dir(blob):
    return (int(blob[14:22], 16) & 0o170000) == 0o040000

orig_entries = list(entries(orig))
orig_names = {n for n, _ in orig_entries}
new = {}
for name, blob in entries(extra):
    # the kernel never creates parent directories: keep existing directory
    # entries where they are, only add directories that are missing
    if is_dir(blob) and name in orig_names:
        continue
    new[name] = blob
count = len(orig_entries)
out = bytearray()
for name, blob in orig_entries:
    if name not in new:
        out += blob
for name, blob in new.items():      # parents come first (find order)
    out += blob
trailer = b'070701' + b'0' * 8 * 11 + b'%08X' % 11 + b'0' * 8 + b'TRAILER!!!\0'
out += trailer + bytes(-len(trailer) % 4)
out += bytes(-len(out) % 512)
open(sys.argv[3], 'wb').write(out)
print(f'{count} original + {len(new)} new entries, {len(out)} bytes')
