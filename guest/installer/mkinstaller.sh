#!/bin/sh
# Build the installer initramfs (busybox + static mke2fs + installer/init).
# usage: mkinstaller.sh busybox mke2fs out.cpio.gz [guest-binaries-dir]
# guest-binaries-dir holds the built helpers the emufix step installs
# (goya-input, gps.pxa988.so, libgoya-ril.so, libGLES_android-*.so, ...;
# see ../README.md). The release kit's goya-installer.cpio.gz has them all.
set -e
BB=$1; MKE2FS=$2; OUT=$(readlink -f $3); D=$(dirname $(readlink -f $0))
GUEST=${4:-$D/guest-bin}
R=$(mktemp -d)
mkdir -p $R/bin $R/sbin $R/usr/bin $R/usr/sbin $R/proc $R/sys $R/dev $R/tmp $R/etc
cp $BB $R/bin/busybox
for a in $(cat $(dirname $BB)/busybox.links); do ln -sf /bin/busybox $R/$a 2>/dev/null || true; done
rm -f $R/sbin/mke2fs; cp $MKE2FS $R/sbin/mke2fs
cp $D/init $R/init; chmod 755 $R/init
cp $D/mke2fs.conf $R/etc/mke2fs.conf
python3 $D/mkprops.py $R/etc/__properties__
mkdir -p $R/guest; cp $GUEST/* $R/guest/ 2>/dev/null || true
ln -sf /bin/busybox $R/sbin/sh 2>/dev/null || true
# recovery-style updater-scripts call tools as /sbin/<name> (TWRP keeps its
# busybox there): offer every applet under /sbin too
for a in $(cat $(dirname $BB)/busybox.links); do
  n=${a##*/}; [ -e $R/sbin/$n ] || [ -L $R/sbin/$n ] || ln -s /bin/busybox $R/sbin/$n
done
# TWRP's busybox binary itself (LineageOS 14.1's installer runs /sbin/busybox <applet>)
ln -sf /bin/busybox $R/sbin/busybox
# shell getprop over the same fixed properties (TWRP has one; scripts call it)
cat > $R/sbin/getprop <<'GP'
#!/bin/sh
f=/etc/__properties__.txt
if [ -z "$1" ]; then sed 's/^\([^=]*\)=\(.*\)$/[\1]: [\2]/' $f; exit 0; fi
v=$(grep "^$1=" $f | head -1 | cut -d= -f2-)
echo "${v:-$2}"
GP
chmod 755 $R/sbin/getprop
mknod -m 600 $R/dev/console c 5 1 2>/dev/null || true
(cd $R && find . | cpio -o -H newc --owner=0:0 2>/dev/null | gzip -9) > $OUT
rm -rf $R
ls -la $OUT
