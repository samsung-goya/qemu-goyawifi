#!/bin/bash
# Regression test for the goyawifi QEMU machine: boots each path to the
# busybox shell and checks for expected markers.
# usage: selftest.sh <qemu-system-arm> <dir with zImage, dtb, initramfs, boot.img
#        [, u-boot.bin, emmc-gpt.img, twrp.img, zImage-wifi + initramfs-wifi.cpio.gz]>
QEMU=${1:-qemu-system-arm}; D=${2:-.}
pass=0; fail=0
run() {   # name timeout expect... -- qemu args
  local name=$1 tmo=$2; shift 2; local exp=(); while [ "$1" != "--" ]; do exp+=("$1"); shift; done; shift
  local log=$(mktemp)
  (sleep $((tmo-8)); echo "${CMDS:+$CMDS; }dmesg; poweroff -f") | timeout $tmo $QEMU -M goyawifi -m 1G -display none \
     -serial stdio -monitor none "$@" > $log 2>&1
  local ok=1
  for e in "${exp[@]}"; do grep -aq -- "$e" $log || { echo "  missing: $e"; ok=0; }; done
  if [ $ok = 1 ]; then echo "PASS $name"; pass=$((pass+1)); else echo "FAIL $name (log: $log)"; fail=$((fail+1)); return; fi
  rm -f $log
}
run "zImage+dtb+initrd" 45 "CPU1: thread" "mmp-drm" "Zinitix" "busybox shell" "reboot: Power down" -- \
  -kernel $D/zImage -dtb $D/pxa986-samsung-goyawifi.dtb -initrd $D/initramfs.cpio.gz \
  -append "console=tty0 console=ttyS0,115200 loglevel=4"
run "boot.img (S-Boot emulation)" 45 "goyawifi: external initramfs" "busybox shell" -- \
  -kernel $D/boot.img
if [ -f $D/u-boot.bin ] && [ -f $D/emmc-gpt.img ]; then
  cp $D/emmc-gpt.img /tmp/selftest-emmc.img
  run "U-Boot -> eMMC boot.img" 70 "30720 blocks read: OK" "Starting kernel" "busybox shell" -- \
    -bios $D/u-boot.bin -drive if=sd,index=0,file=/tmp/selftest-emmc.img,format=raw
fi
if [ -f $D/twrp.img ]; then
  run "TWRP recovery image" 70 "starting service 'recovery'" -- -kernel $D/twrp.img
fi
if [ -f $D/zImage-wifi ] && [ -f $D/initramfs-wifi.cpio.gz ]; then
  CMDS='for i in $(seq 40); do [ -e /sys/class/net/mlan0 ] \&\& break; sleep 1; done; ip link set mlan0 up; nlwifi scan mlan0; nlwifi connect mlan0 QEMU-WiFi; udhcpc -i mlan0 -n -q -t 5; ping -c 2 10.0.2.2'
  CMDS=${CMDS//\\/} run "Wi-Fi: firmware, scan, connect, DHCP, ping" 110 \
    "sd8777: firmware running (434 blocks" "WLAN FW is active" '"QEMU-WiFi"' \
    "connect: status 0" "lease of 10.0.2.15" "2 packets received" -- \
    -kernel $D/zImage-wifi -dtb $D/pxa986-samsung-goyawifi.dtb \
    -initrd $D/initramfs-wifi.cpio.gz -nic user,model=mrvl-sd8777 \
    -append "console=tty0 console=ttyS0,115200 loglevel=4"
fi
echo "$pass passed, $fail failed"; [ $fail = 0 ]
