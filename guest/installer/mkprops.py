#!/usr/bin/env python3
"""Write an Android system-property area (/dev/__properties__, the trie format
bionic uses from KitKat on, version 0xfc6ed0ab) holding a few fixed
properties, so ROM update-binaries run by the goyawifi installer see e.g.
ro.product.device=goyawifi (their getprop() otherwise returns "").

usage: mkprops.py OUT [name=value ...]
"""
import struct
import sys

PA_SIZE = 128 * 1024
MAGIC, VERSION = 0x504f5250, 0xfc6ed0ab
HDR = 4 * 4 + 28 * 4          # bytes_used, serial, magic, version, reserved[28]
PROP_VALUE_MAX = 92

DEFAULT = {
    'ro.product.device': 'goyawifi',
    'ro.build.product': 'goyawifi',
    'ro.product.name': 'goyawifixx',
    'ro.product.model': 'SM-T110',
    'ro.product.brand': 'samsung',
    'ro.product.manufacturer': 'samsung',
    'ro.product.board': 'PXA986',
    'ro.board.platform': 'mrvl',
    'ro.hardware': 'pxa988',
}


class Area:
    def __init__(self):
        self.data = bytearray()
        self.root = self.new_bt(b'')

    def alloc(self, n):
        n = (n + 3) & ~3
        off = len(self.data)
        self.data += b'\0' * n
        return off

    # prop_bt: u8 namelen, u8 reserved[3], u32 prop, left, right, children, name
    def new_bt(self, name):
        off = self.alloc(20 + len(name) + 1)
        self.data[off] = len(name)
        self.data[off + 20:off + 20 + len(name)] = name
        return off

    def get(self, off, field):          # field: 0 prop, 1 left, 2 right, 3 children
        return struct.unpack_from('<I', self.data, off + 4 + 4 * field)[0]

    def set(self, off, field, val):
        struct.pack_into('<I', self.data, off + 4 + 4 * field, val)

    def name(self, off):
        n = self.data[off]
        return bytes(self.data[off + 20:off + 20 + n])

    @staticmethod
    def cmp(a, b):
        if len(a) != len(b):
            return -1 if len(a) < len(b) else 1
        return (a > b) - (a < b)

    def find_in_level(self, parent, seg):
        """children of parent form a binary tree ordered by (len, bytes)."""
        cur = self.get(parent, 3)
        if not cur:
            node = self.new_bt(seg)
            self.set(parent, 3, node)
            return node
        while True:
            c = self.cmp(seg, self.name(cur))
            if c == 0:
                return cur
            field = 1 if c < 0 else 2
            nxt = self.get(cur, field)
            if not nxt:
                node = self.new_bt(seg)
                self.set(cur, field, node)
                return node
            cur = nxt

    def add(self, name, value):
        name, value = name.encode(), value.encode()
        assert len(value) < PROP_VALUE_MAX
        node = self.root
        for seg in name.split(b'.'):
            node = self.find_in_level(node, seg)
        # prop_info: u32 serial (len << 24), char value[92], char name[]
        off = self.alloc(4 + PROP_VALUE_MAX + len(name) + 1)
        struct.pack_into('<I', self.data, off, len(value) << 24)
        self.data[off + 4:off + 4 + len(value)] = value
        self.data[off + 4 + PROP_VALUE_MAX:off + 4 + PROP_VALUE_MAX + len(name)] = name
        self.set(node, 0, off)

    def blob(self):
        hdr = struct.pack('<4I', len(self.data), 0, MAGIC, VERSION) + b'\0' * 112
        out = hdr + bytes(self.data)
        assert len(out) <= PA_SIZE
        return out + b'\0' * (PA_SIZE - len(out))


def main():
    props = dict(DEFAULT)
    for a in sys.argv[2:]:
        k, _, v = a.partition('=')
        props[k] = v
    area = Area()
    for k, v in props.items():
        area.add(k, v)
    with open(sys.argv[1], 'wb') as f:
        f.write(area.blob())
    # the same list as text, for the shell getprop (recovery scripts call it)
    with open(sys.argv[1] + '.txt', 'w') as f:
        for k, v in props.items():
            f.write(f'{k}={v}\n')


if __name__ == '__main__':
    main()
