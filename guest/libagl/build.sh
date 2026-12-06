#!/bin/sh
# Build Android 5.1's software GLES (libagl) as libGLES_android.so, against
# bionic headers and CM12.1's own shared libraries (Android's softfp ABI).
set -e
A=/home/claude/dl/aosp; L=$A/android_frameworks_native/opengl/libagl
GCCINC=$(arm-linux-gnueabi-gcc -print-file-name=include)
INC="-nostdinc -isystem $GCCINC -I/home/claude/dl/agl/ovl \
 -I$A/android_bionic/libc/include -I$A/android_bionic/libc/arch-arm/include \
 -I$A/android_bionic/libc/kernel/uapi -I$A/android_bionic/libc/kernel/uapi/asm-arm \
 -I$A/android_bionic/libm/include -I$A/android_bionic/libstdc++/include \
 -I$A/android_bionic/libc/private \
 -I$A/android_system_core/include -I$A/android_frameworks_native/include \
 -I$A/android_frameworks_native/opengl/include -I$A/android_hardware_libhardware/include"
FLAGS="-march=armv7-a -mfloat-abi=softfp -mfpu=vfpv3-d16 -fpic -O2 -fno-exceptions -fno-rtti \
 -fno-strict-aliasing -fno-builtin-sin -fno-short-enums -fvisibility=hidden -w \
 -include $A/android_build/core/combo/include/arch/linux-arm/AndroidConfig.h \
 -DANDROID -D__ANDROID__ -DNDEBUG -DNEEDS_VECTORIMPL_SYMBOLS -DLOG_TAG=\"libagl\" -DGL_GLEXT_PROTOTYPES -DEGL_EGLEXT_PROTOTYPES"
OBJS=
for s in egl state texture Tokenizer TokenManager TextureObjectManager BufferObjectManager; do
  arm-linux-gnueabi-g++ $FLAGS -mthumb -std=gnu++11 -fpermissive $INC -c $L/$s.cpp -o $s.o; OBJS="$OBJS $s.o"; done
for s in array fp light matrix mipmap primitives vertex; do
  arm-linux-gnueabi-g++ $FLAGS -marm -fstrict-aliasing -std=gnu++11 -fpermissive $INC -c $L/$s.cpp -o $s.o; OBJS="$OBJS $s.o"; done
for s in fixed_asm iterators; do
  arm-linux-gnueabi-gcc $FLAGS $INC -c $L/$s.S -o $s.o; OBJS="$OBJS $s.o"; done
arm-linux-gnueabi-gcc $FLAGS -c dso.c -o dso.o
arm-linux-gnueabi-g++ -shared -nostdlib -Wl,--hash-style=sysv -Wl,-z,noexecstack \
 -Wl,-soname,libGLES_android.so -Wl,--no-undefined -Wl,-z,relro -Wl,-z,now \
 -Wl,-Map,agl.map -o libGLES_android.so dso.o $OBJS -L. -lcutils -lhardware -lutils -llog -lpixelflinger -lETC1 -lui \
 -lstdc++ -lm -lc -ldl $(arm-linux-gnueabi-gcc -mfloat-abi=softfp -print-libgcc-file-name)
arm-linux-gnueabi-strip --strip-unneeded libGLES_android.so
ls -la libGLES_android.so
