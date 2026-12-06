#!/bin/sh
# Build a minimal busybox initramfs for the goyawifi QEMU machine.
# usage: mkinitramfs.sh <busybox-binary> <output.cpio.gz> [overlay-dir]
# (busybox.links from the busybox build dir must sit next to the binary)
set -e
BB=$1; OUT=$2; OVL=$3
R=$(mktemp -d)
mkdir -p $R/bin $R/sbin $R/usr/bin $R/usr/sbin $R/proc $R/sys $R/dev $R/tmp $R/mnt $R/etc $R/root
cp $BB $R/bin/busybox
mknod -m 600 $R/dev/console c 5 1
mknod -m 666 $R/dev/null c 1 3
LINKS=$(dirname $BB)/busybox.links
for a in $(cat $LINKS); do
  ln -sf /bin/busybox $R/$a 2>/dev/null || true
done
cat > $R/init <<'EOS'
#!/bin/sh
mount -t proc proc /proc
mount -t sysfs sysfs /sys
mount -t devtmpfs devtmpfs /dev 2>/dev/null
mkdir -p /dev/pts && mount -t devpts devpts /dev/pts
mount -t tmpfs tmpfs /tmp
echo 0 > /proc/sys/kernel/printk_ratelimit 2>/dev/null
hostname goyawifi

status() {
  echo "=== Samsung SM-T110 (goyawifi) on QEMU ==="
  echo "kernel : $(uname -r)"
  echo "model  : $(cat /proc/device-tree/model 2>/dev/null)"
  echo "cpus   : $(grep -c ^processor /proc/cpuinfo) online, $(cat /sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq 2>/dev/null) kHz"
  echo "memory : $(grep MemTotal /proc/meminfo)"
  echo "rtc    : $(cat /sys/class/rtc/rtc0/date 2>/dev/null) $(cat /sys/class/rtc/rtc0/time 2>/dev/null)"
  echo "mmc    : $(ls /sys/block | grep mmc | tr '\n' ' ')"
  echo "input  : $(cat /sys/class/input/input*/name 2>/dev/null | tr '\n' ',')"
  echo "fb0    : $(cat /sys/class/graphics/fb0/virtual_size 2>/dev/null)"
}
status
status > /dev/tty0 2>/dev/null
echo "Keys: Home/F1 PgUp/F2 PgDn/F3 End/F4(power); touch = mouse" > /dev/tty0 2>/dev/null

for f in /etc/rc.local; do [ -x $f ] && $f; done
echo
echo "busybox shell on ttyS0 (exit or 'poweroff -f' to stop)"
exec setsid cttyhack /bin/sh
EOS
chmod +x $R/init
[ -n "$OVL" ] && cp -a "$OVL"/. $R/
(cd $R && find . | cpio -o -H newc 2>/dev/null | gzip -9) > $OUT
rm -rf $R
echo "wrote $OUT ($(stat -c %s $OUT) bytes)"
