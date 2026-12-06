#!/bin/sh
# Build Android 7.1's software GLES (libagl) as libGLES_android.so for
# LineageOS 14.1 goyawifi, against cm-14.1 headers and the ROM's own libraries.
set -e
A=/home/claude/dl/aosp14; L=$A/frameworks_native/opengl/libagl
GCCINC=$(clang -print-resource-dir)/include
CXX="clang++ --target=armv7a-none-linux-androideabi"
INC="-nostdinc -isystem $A/external_libcxx/include -isystem $GCCINC -I/home/claude/dl/agl14/ovl \
 -I$A/bionic/libc/include -I$A/bionic/libc/arch-arm/include \
 -I$A/bionic/libc/kernel/uapi -I$A/bionic/libc/kernel/uapi/asm-arm -I$A/bionic/libc/kernel/android/uapi \
 -I$A/bionic/libm/include -I$A/bionic/libc/private \
 -I$A/system_core/include -I$A/system_core/libpixelflinger/include -I$A/system_core/libsync/include -I$A/frameworks_native/include \
 -I$A/frameworks_native/opengl/include -I$A/hardware_libhardware/include"
FLAGS="-march=armv7-a -mfloat-abi=softfp -mfpu=vfpv3-d16 -fpic -O2 -fno-exceptions -fno-rtti \
 -fno-strict-aliasing -fno-builtin-sin -fno-short-enums -fvisibility=hidden -w \
 -DANDROID -D__ANDROID__ -D__ANDROID_API__=25 -DNDEBUG -DLOG_TAG=\"libagl\" -DGL_GLEXT_PROTOTYPES -DEGL_EGLEXT_PROTOTYPES"
OBJS=
for s in egl state texture Tokenizer TokenManager TextureObjectManager BufferObjectManager; do
  $CXX $FLAGS -mthumb -std=gnu++14 -nostdinc++ -D_LIBCPP_HAS_NO_ASAN -D_USING_LIBCXX -fpermissive $INC -c $L/$s.cpp -o $s.o; OBJS="$OBJS $s.o"; done
for s in array fp light matrix mipmap primitives vertex; do
  $CXX $FLAGS -marm -fstrict-aliasing -std=gnu++14 -nostdinc++ -D_LIBCPP_HAS_NO_ASAN -D_USING_LIBCXX -fpermissive $INC -c $L/$s.cpp -o $s.o; OBJS="$OBJS $s.o"; done
for s in fixed_asm iterators; do
  arm-linux-gnueabi-gcc $FLAGS $INC -c $L/$s.S -o $s.o; OBJS="$OBJS $s.o"; done
arm-linux-gnueabi-gcc $FLAGS -c dso.c -o dso.o
arm-linux-gnueabi-g++ -shared -nostdlib -Wl,--hash-style=sysv -Wl,-z,noexecstack \
 -Wl,-soname,libGLES_android.so -Wl,--no-undefined -Wl,-z,relro -Wl,-z,now \
 -o libGLES_android.so dso.o $OBJS -L. -lcutils -lhardware -lutils -llog -lpixelflinger -lETC1 -lui \
 -lc++ -lm -lc -ldl $(arm-linux-gnueabi-gcc -mfloat-abi=softfp -print-libgcc-file-name)
arm-linux-gnueabi-strip --strip-unneeded libGLES_android.so
ls -la libGLES_android.so
