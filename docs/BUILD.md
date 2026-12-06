# Rebuilding qemu-system-arm with the goyawifi machine

    git clone --branch v10.1.2 --depth 1 https://gitlab.com/qemu-project/qemu.git
    cd qemu && git apply ../patches/qemu-v10.1.2-goyawifi.patch
    mkdir build && cd build
    ../configure --target-list=arm-softmmu --enable-sdl   # or --enable-gtk
    ninja qemu-system-arm

Windows (cross-compiled from Ubuntu with mingw-w64): build glib, pixman,
libslirp and SDL2 for x86_64-w64-mingw32 into a prefix, then

    PKG_CONFIG_LIBDIR=$PREFIX/lib/pkgconfig ../configure \
      --cross-prefix=x86_64-w64-mingw32- --target-list=arm-softmmu \
      --enable-sdl --disable-gtk --disable-werror
    ninja qemu-system-arm.exe

and copy the DLLs it imports next to the .exe.
