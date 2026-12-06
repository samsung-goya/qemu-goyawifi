# qemu-goyawifi

A QEMU machine (`-M goyawifi`) for the Samsung Galaxy Tab 3 Lite 7.0 Wi-Fi
(SM-T110, codename "goyawifi", Marvell PXA986), plus a point-and-click kit
that installs and runs Android ROMs on it.

It boots the tablet's own Samsung S-Boot from your bootloader dumps,
CyanogenMod 11 (Android 4.4), CyanogenMod 12.1 (Android 5.1), LineageOS 14.1
(Android 7.1) and TWRP, with Wi-Fi, sound, Bluetooth (virtual devices),
touch, keyboard, the accelerometer and GPS. On CyanogenMod 11, which is a
port of a phone ROM, it also plays a pretend GSM network for calls and
texts. There is no GPU model, so Android renders in software.

**What works on which ROM: [docs/STATUS.md](docs/STATUS.md).**

## Repository layout

| Path | What |
| --- | --- |
| `patches/qemu-v10.1.2-goyawifi.patch` | The machine and its devices, against QEMU v10.1.2 (GPL-2.0-or-later, like QEMU) |
| `patches/kernel-*.patch`, `patches/*.config` | A fix for the goyawifi 4.19 kernel and a recovery kernel config with Wi-Fi |
| `tools/` | Developer tools: build QEMU, run the machine, make eMMC images and boot images, self-test, `nlwifi` |
| `kit/` | The kit's front end: `goyatab.py` (GUI and command line: new image, install a ROM zip, apply emulator fixes, Odin packages, run), `goyaflash.py`, `j4fs-extract.py`, launchers |
| `guest/` | Sources of what runs inside Android: keyboard/sensor/GPS input, the modem, HALs (sensors, GPS, Bluetooth vendor, RIL shim), libagl builds, wpa_supplicant and libhardware_legacy builds, init.d scripts |
| `guest/installer/` | The installer's `/init` (it also holds the "emulator fixes" step that adapts an installed ROM) and the script that packs the installer initramfs |
| `docs/` | User guide, build notes, machine reference and developer notes |

Prebuilt binaries (QEMU for Windows and Linux, the installer kernel and
initramfs, guest helpers) are not committed; they are in the release kits.

## Quick start (kit)

1. Get the kit for your system (`goyawifi-emu-windows-x64.zip` or
   `goyawifi-emu-linux-x86_64.tar.gz`) and unzip it. You need Python 3.
2. Run `Start emulator.bat` (Windows) or `./start-emulator.sh` (Linux).
3. Tab 1: make a tablet image (optionally from your bootloader dumps).
   Tab 2: install a ROM zip. Tab 3: power on.

The full walk-through, command line and machine options are in
[docs/USER-GUIDE.md](docs/USER-GUIDE.md).

## Building

```sh
tools/build-qemu.sh          # clones QEMU v10.1.2, applies the patch, builds qemu-system-arm
```

Windows cross-build and other details: [docs/BUILD.md](docs/BUILD.md). The
guest helpers' build lines are in [guest/README.md](guest/README.md) and at
the top of each source file.

## Documentation

- [docs/STATUS.md](docs/STATUS.md): what works and what doesn't on CM11, CM12.1, LineageOS 14.1 and TWRP
- [docs/USER-GUIDE.md](docs/USER-GUIDE.md): the kit, step by step
- [docs/MACHINE.md](docs/MACHINE.md): the machine, boot paths, inputs, the developer tools
- [docs/BUILD.md](docs/BUILD.md): building QEMU on Linux and for Windows
- Developer notes in [docs/internals/](docs/internals/):
  [machine model](docs/internals/machine-model.md),
  [CyanogenMod 11 and the stock boot chain](docs/internals/cyanogenmod-11.md),
  [CyanogenMod 12.1](docs/internals/cyanogenmod-12.1.md),
  [audio and Bluetooth](docs/internals/audio-bluetooth.md),
  [LineageOS 14.1, GPS and the CM11 phone network](docs/internals/lineageos-14.1-gps-cellular.md)

## Not included

No ROMs, bootloaders or other Samsung files. The kit reads your own
bootloader dumps and ROM zips, and the emulator fixes patch the ROM on your
image rather than shipping changed copies of its files.
