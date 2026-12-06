#!/bin/bash
# Make a Wi-Fi-capable TWRP image for the SM-T110 (goyawifi):
#   - swap in a recovery zImage that has cfg80211 + mwifiex_sdio built in,
#     keeping the original appended DTB and kernel command line;
#   - merge into the original ramdisk (one xz/CRC32 cpio, original entries
#     kept byte-for-byte)
#     /vendor/firmware/mrvl/sd8777_uapsta.bin (firmware_class.path) and
#     /system/bin/nlwifi.  The original ramdisk bytes stay untouched.
# EXTRA_DIR=dir adds more files (e.g. a test-only serial console rc).
# usage: twrp-add-wifi.sh twrp.img zImage sd8777_uapsta.bin nlwifi goyawifi-mkbootimg.py out.img
set -e
IMG=$1; ZIMAGE=$2; FW=$3; NLWIFI=$4; MKBOOT=$5; OUT=$6
W=$(mktemp -d)
python3 - "$IMG" "$W" <<'PY'
import struct, sys
img, w = sys.argv[1], sys.argv[2]
d = open(img, 'rb').read()
ks, ka, rs, ra, ss, sa, ta, ps = struct.unpack_from('<8I', d, 8)
cmd = d[64:64 + 512].split(b'\0')[0].decode()
ko = ps; ro = ko + -(-ks // ps) * ps
k = d[ko:ko + ks]
i = k.rfind(b'\xd0\x0d\xfe\xed')
assert i > 0 and i + struct.unpack_from('>I', k, i + 4)[0] == len(k), 'no appended DTB'
open(f'{w}/board.dtb', 'wb').write(k[i:])
open(f'{w}/ramdisk.orig', 'wb').write(d[ro:ro + rs])
open(f'{w}/cmdline', 'w').write(cmd)
open(f'{w}/base', 'w').write(hex(ka - 0x8000))
PY
mkdir -p $W/ovl/vendor/firmware/mrvl $W/ovl/system/bin
install -m 0644 "$FW" $W/ovl/vendor/firmware/mrvl/sd8777_uapsta.bin
install -m 0755 "$NLWIFI" $W/ovl/system/bin/nlwifi
[ -n "$EXTRA_DIR" ] && cp -a "$EXTRA_DIR"/. $W/ovl/
(cd $W/ovl && find . -mindepth 1 | sed 's|^\./||' | cpio -o -H newc -R 0:0 --quiet) > $W/extra.cpio
# goyawifi kernels unpack only the first archive: merge into one stream
python3 "$(dirname "$0")/cpio-merge.py" $W/ramdisk.orig $W/extra.cpio $W/merged.cpio > /dev/null
xz --check=crc32 --lzma2=preset=9e,dict=64MiB,nice=273,depth=0 -T1 -c $W/merged.cpio > $W/ramdisk.new
python3 "$MKBOOT" --kernel "$ZIMAGE" --dtb $W/board.dtb --ramdisk $W/ramdisk.new \
    --cmdline "$(cat $W/cmdline)" --base $(cat $W/base) -o "$OUT" > /dev/null
ls -la "$OUT"
rm -rf $W
