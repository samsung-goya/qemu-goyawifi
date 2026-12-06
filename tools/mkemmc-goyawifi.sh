#!/bin/bash
# Create a sparse 8 GiB eMMC image with the SM-T110 partition indices used by
# TWRP / the device fstab (p4 EFS, p8 PARAM, p9 RECOVERY, p10 KERNEL,
# p14 CACHE, p15 SYSTEM, p16 USER).  Other indices are small placeholders
# (names are not the stock PIT names).  Needs sgdisk, mke2fs, mkfs.f2fs.
# usage: mkemmc-goyawifi.sh out.img [recovery.img] [boot.img]
set -e
OUT=$1; REC=$2; BOOT=$3
rm -f "$OUT"; truncate -s 8G "$OUT"
#      idx name       size(MiB)
parts="1:RESERVED1:4 2:RESERVED2:4 3:RESERVED3:4 4:EFS:20 5:RESERVED5:4 6:RESERVED6:4 7:RESERVED7:4
8:PARAM:16 9:RECOVERY:16 10:KERNEL:16 11:RESERVED11:4 12:RESERVED12:4 13:RESERVED13:4
14:CACHE:344 15:SYSTEM:1485 16:USER:5130"
args=(-Z -o)
for p in $parts; do
  IFS=: read i n s <<< "$p"; args+=(-n "$i:0:+${s}M" -c "$i:$n")
done
sgdisk "${args[@]}" "$OUT" > /dev/null
off() { echo $(( $(sgdisk -i $1 "$OUT" | awk '/First sector/{print $3}') * 512 )); }
len() { sgdisk -i $1 "$OUT" | awk '/Partition size/{print $3 * 512}'; }
mkext4() {  # idx label
  local tmp=$(mktemp); truncate -s $(len $1) $tmp
  mke2fs -q -t ext4 -L "$2" -O ^metadata_csum $tmp
  dd if=$tmp of="$OUT" bs=1M seek=$(( $(off $1) / 1048576 )) conv=sparse,notrunc status=none; rm -f $tmp
}
mkext4 4 efs; mkext4 14 cache; mkext4 15 system
tmp=$(mktemp); truncate -s $(( $(len 16) - 16384 )) $tmp   # leave the crypto footer
mkfs.f2fs -q -l data $tmp > /dev/null
dd if=$tmp of="$OUT" bs=1M seek=$(( $(off 16) / 1048576 )) conv=sparse,notrunc status=none; rm -f $tmp
[ -n "$REC" ]  && dd if="$REC"  of="$OUT" bs=1M seek=$(( $(off 9) / 1048576 ))  conv=notrunc status=none
[ -n "$BOOT" ] && dd if="$BOOT" of="$OUT" bs=1M seek=$(( $(off 10) / 1048576 )) conv=notrunc status=none
sgdisk -p "$OUT" | tail -17
du -h --apparent-size "$OUT"; du -h "$OUT"
