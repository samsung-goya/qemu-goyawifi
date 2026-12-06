#!/bin/sh
set -e
L=/tmp/s12lib/lib
FLAGS="-march=armv7-a -mfloat-abi=softfp -mfpu=vfpv3-d16 -mthumb -fpic -O2 -fno-short-enums -ffreestanding"
arm-linux-gnueabi-gcc $FLAGS -c icu48.c -o icu48.o
arm-linux-gnueabi-gcc $FLAGS -c /home/claude/dl/agl/dso.c -o dso.o
arm-linux-gnueabi-gcc -shared -nostdlib -Wl,--hash-style=sysv -Wl,-z,noexecstack \
 -Wl,-soname,libicu48.so -Wl,--no-undefined -o libicu48.so dso.o icu48.o \
 $L/libicuuc.so $L/libc.so
arm-linux-gnueabi-strip --strip-unneeded libicu48.so
ls -la libicu48.so
