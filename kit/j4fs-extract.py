#!/usr/bin/env python3
"""Extract files from a Samsung j4fs (param.lfs) image. Usage: j4fs-extract.py param.lfs outdir"""
import struct, sys, os
d = open(sys.argv[1], 'rb').read(); out = sys.argv[2]; os.makedirs(out, exist_ok=True)
off = 0x20000; files = {}; seen = set()
while off + 0x800 <= len(d) and off not in seen:
    seen.add(off)
    link, typ, flags, ino, x, y, idx, length = struct.unpack_from('<8I', d, off)
    name = d[off+32:off+32+128].split(b'\0')[0].decode('latin1')
    if flags != 0x12345678: break
    data = d[off+0x800: off+0x800+length]
    print(f"{off:#08x} link={link:#08x} t={typ:#x} {x:#x} {y:#x} idx={idx:#x} len={length:7} {name}")
    files[name] = data
    if link in (0, 0xffffffff): break
    off = link
for n, b in files.items():
    open(os.path.join(out, n), 'wb').write(b)
print(len(files), "files")
