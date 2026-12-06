#!/bin/sh
# libhardware_legacy for the high5-2goya CM12.1 ROM: LineageOS cm-12.1 source
# built WITH the wpa_supplicant client (the ROM's copy has it stubbed out),
# against bionic headers and the ROM's own libraries (Android softfp ABI).
set -e
A=/home/claude/dl/aosp; H=$A/hwlegacy; W=/home/claude/wpa/wpa8
GCCINC=$(arm-linux-gnueabi-gcc -print-file-name=include)
INC="-nostdinc -isystem $GCCINC \
 -I$A/android_bionic/libc/include -I$A/android_bionic/libc/arch-arm/include \
 -I$A/android_bionic/libc/kernel/uapi -I$A/android_bionic/libc/kernel/uapi/asm-arm \
 -I$A/android_bionic/libm/include -I$A/android_bionic/libc/private \
 -I$A/android_system_core/include -I$H/include -I$H -I/home/claude/dl/hwl/inc -I/home/claude/dl/aosp/android_hardware_libhardware/include \
 -I$W/src -I$W/src/common -I$W/src/utils"
FLAGS="-march=armv7-a -mfloat-abi=softfp -mfpu=vfpv3-d16 -mthumb -fpic -O2 -fno-short-enums -w \
 -include $A/android_build/core/combo/include/arch/linux-arm/AndroidConfig.h \
 -DANDROID -D__ANDROID__ -DQEMU_HARDWARE -DLIBWPA_CLIENT_EXISTS \
 -DCONFIG_CTRL_IFACE -DCONFIG_CTRL_IFACE_UNIX"
OBJS=
for s in power/power.c uevent/uevent.c vibrator/vibrator.c wifi/wifi.c qemu/qemu.c qemu_tracing/qemu_tracing.c; do
  o=$(basename $s .c).o
  arm-linux-gnueabi-gcc $FLAGS $INC -DLOG_TAG=\"libhardware_legacy\" -c $H/$s -o $o; OBJS="$OBJS $o"; done
for s in common/wpa_ctrl.c utils/os_unix.c; do
  o=$(basename $s .c).o
  arm-linux-gnueabi-gcc $FLAGS $INC -fvisibility=default -c $W/src/$s -o $o; OBJS="$OBJS $o"; done
arm-linux-gnueabi-gcc $FLAGS -c /home/claude/dl/agl/dso.c -o dso.o
arm-linux-gnueabi-gcc $FLAGS -c marvell_compat.c -o mc.o; OBJS="$OBJS mc.o"
arm-linux-gnueabi-gcc -shared -nostdlib -Wl,--hash-style=sysv -Wl,-z,noexecstack \
 -Wl,-soname,libhardware_legacy.so -Wl,--no-undefined \
 -o libhardware_legacy.so dso.o $OBJS -L. -lcutils -llog -lnetutils -ldl -lc -lm \
 $(arm-linux-gnueabi-gcc -mfloat-abi=softfp -print-libgcc-file-name)
arm-linux-gnueabi-strip --strip-unneeded libhardware_legacy.so
ls -la libhardware_legacy.so
