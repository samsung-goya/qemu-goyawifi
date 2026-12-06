# libGLES_android for Android 5.1 ROMs

Android's software GLES (frameworks/native/opengl/libagl, LineageOS cm-12.1)
built with arm-linux-gnueabi-g++ (softfp, Android's ABI) against bionic headers
and the ROM's own libraries. `libagl-bgra.patch` adds BGRA_8888 EGL configs
(the goyawifi 3.4 framebuffer is BGRA). `Vector.h-gcc13` fixes a template
GCC 13 rejects. Two builds ship in the installer: with and without
`-DNEEDS_VECTORIMPL_SYMBOLS`, picked by whether the ROM's libutils has the
reserved VectorImpl slots.

## Android 7.1 (LineageOS 14.1)

`n/build.sh` builds the same library from LineageOS cm-14.1 with clang
(`--target=armv7a-none-linux-androideabi`) against libc++'s headers and the
ROM's own libraries, with the same BGRA patch. The installer puts it in
as `libGLES_android.so` on Android 7.x ROMs.
