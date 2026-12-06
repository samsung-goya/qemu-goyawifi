#!/system/bin/sh
# goyawifi emulator helpers for ROMs with their own init (LineageOS 14.1).
# Started as root (in the background) from the ROM's goya-wifi-setup.sh, which
# its ramdisk runs early in boot; CyanogenMod ROMs use init.d instead.
T=/system/bin/toybox
# host keyboard, accelerometer and GPS position from QEMU (UART2 -> uinput)
if [ -x /system/xbin/goya-input ]; then
    /system/xbin/goya-input --daemon
    # Android's input stack reads uinput nodes as system; the sensors and GPS
    # HALs (in system_server) read the emulator's devices by name
    for i in 1 2 3 4 5 6 7 8 9 10; do
        $T ls /sys/class/input/*/name >/dev/null 2>&1 && break
        $T sleep 0.2
    done
fi
# both emulated CPU cores on, full clock
[ -f /system/etc/goya-perf.sh ] && /system/bin/sh /system/etc/goya-perf.sh
# tests only: a debug hook that exists only on development images
[ -x /system/etc/goya-test.sh ] && /system/etc/goya-test.sh &
exit 0
