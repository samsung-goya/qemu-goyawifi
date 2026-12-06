#!/bin/bash
# Fetch QEMU v10.1.2, apply the goyawifi machine patch and build qemu-system-arm.
# usage: build-qemu.sh [workdir]
# needs: git, ninja, python3, gcc, glib2 + pixman dev, libfdt-dev; install
# libslirp-dev for -nic user (Wi-Fi access point on user networking)
set -e
HERE=$(cd "$(dirname "$0")/.." && pwd)
W=${1:-$PWD/qemu-goyawifi-build}
mkdir -p "$W" && cd "$W"
[ -d qemu ] || git clone --depth 1 -b v10.1.2 https://gitlab.com/qemu-project/qemu.git qemu \
            || git clone --depth 1 -b v10.1.2 https://github.com/qemu/qemu.git qemu
cd qemu
git apply --check "$HERE/patches/qemu-v10.1.2-goyawifi.patch" 2>/dev/null && \
  git apply "$HERE/patches/qemu-v10.1.2-goyawifi.patch" || echo "patch already applied?"
mkdir -p build && cd build
../configure --target-list=arm-softmmu --disable-docs --disable-werror ${QEMU_CONFIGURE_EXTRA}
ninja qemu-system-arm
echo "built: $PWD/qemu-system-arm"
