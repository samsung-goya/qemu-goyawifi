# Galaxy Tab 3 Lite (SM-T110, "goyawifi") emulator kit

> This is the README of the ready-to-run kit (Windows and Linux downloads).
> In this repository the kit's `tools/goyatab.py` is `kit/goyatab.py`, and
> its sources are in `guest/` and `patches/`.

QEMU 10.1.2 with a `goyawifi` machine that boots the tablet's own Samsung
S-Boot from your bootloader dumps (boot logo included), CyanogenMod 11
(Android 4.4), CyanogenMod 12.1 (Android 5.1), LineageOS 14.1 (Android 7.1)
and TWRP (kernel 4.19).

## Quick start

1. Install Python 3 (python.org; tick "Add python.exe to PATH").
   Linux: `sudo apt install python3 python3-tk`; QEMU needs (Ubuntu 24.04 names)
   `sudo apt install libfdt1 libslirp0 libpixman-1-0 libpulse0 libasound2t64`.
2. Windows: double-click **Start emulator.bat**. Linux: `./start-emulator.sh`.
3. Tab 1: pick a name for the tablet image, your `dumps` folder, click
   **Create tablet image**.
4. Tab 2: pick the ROM zip (e.g. `cm-11-20211101-UNOFFICIAL-goyawifi.zip`),
   click **Install zip** (3-10 minutes).
5. Tab 3: **Power on**. First boot takes 5-10 minutes.

Keys in the tablet window: End = Power, Home = Home, PgUp/PgDn = Volume,
mouse = touch (a pointer is drawn on the screen; a ring shows while you
press). Every other key types into Android and TWRP like a USB keyboard
(Esc = Back). The tablet sleeps after a minute; press End to wake it.

**Wi-Fi:** turn Wi-Fi on and pick **QEMU-WiFi** (open network). Android
browses through your PC's internet connection.

**Sound:** Android's sound comes out of your PC's speakers (DirectSound on
Windows; PulseAudio, then ALSA, on Linux). If the PC has no usable sound
output the tablet simply runs silent. `goyatab.py run --no-audio` mutes it.

**Bluetooth:** switch it on in Settings → Bluetooth. The emulated chip has
a virtual radio: a scan finds **QEMU Virtual Headset**, **QEMU Virtual
Phone** and (CM12.1) the LE **QEMU Virtual Beacon**. Pairing ends with
"couldn't pair" because no real device is behind them; your PC's Bluetooth
is not used.

**Sensors:** the *Sensors* panel tilts the emulated accelerometer
(Upright, Turned left/right, Upside down, Flat, Face down, or X/Y/Z
sliders), so auto-rotate and games react.

**GPS (every ROM):** the *GPS position* panel sets where the tablet thinks
it is (latitude, longitude, altitude, speed, bearing; *Places* has a few
presets). Apps that ask for GPS get a fix once a second with 8 satellites
in view. `goyatab.py run --gps 47.4979,19.0402` sets the starting point.

**Phone network (CyanogenMod 11):** CM11 for this tablet is a port of the
GT-I8200N phone ROM and still has the phone apps, so the emulator plays a
pretend GSM network, "Goya Mobile", with a SIM. The *Phone network* panel
calls the tablet (answer it, or reply with a quick text), hangs up and
sends text messages (any language; up to 70 characters); calls you dial
from the tablet ring for two seconds and are then answered. Text messages
the tablet sends are accepted. There's no call audio and no mobile data.

**Already installed CM11 before this version?** Tab 2 → **Apply emulator
fixes only** (or `goyatab.py fix mytablet.img`) adds the keyboard, Wi-Fi, sound,
GPS, the phone network,
Bluetooth, boot animation, sensor and colour fixes, formats any empty partition, and teaches TWRP
on RECOVERY the keyboard. It doesn't touch your apps or data.

**Faster booting on older PCs:** the biggest win by far is **Quick boot**
(below): seconds instead of a minute or more. The emulator fixes also keep
both emulated CPU cores on and use a lighter boot animation (same look, a
quarter of the frames); untick **Boot animation** in tab 2 before
installing (or `--no-bootanim`) to switch it off for the fastest cold boot.

**Quick boot:** once Android is up, click **Save quick boot**. Every later
**Power on** resumes from that point in a few seconds instead of booting.
**Forget saved state** (tab 3) folds it back into the tablet image.

The beginner's guide has the details and troubleshooting.

## ROMs

- **CyanogenMod 11** (Android 4.4): everything in this README works.
- **CyanogenMod 12.1 "high5-2goya"** (Android 5.1, `YuriR5.1-...-goyawifi.zip`):
  installs and boots to the home screen; the emulator fixes add an Android
  5.1 software renderer it lacks and set the colours. The first boot takes
  10-15 minutes (Android compiles its framework). Wi-Fi, sound, Bluetooth,
  keyboard, touch and sensors work. The ROM ships a few pieces broken even
  for the real tablet (Wi-Fi control stubbed out of `libhardware_legacy`, an
  audio policy file Android 5.1 can't read, KitKat audio libraries that don't
  load); the emulator fixes repair them on your image. The lock screen takes
  a few seconds to appear after waking.
- **LineageOS 14.1** (Android 7.1, `lineage-14.1-goyawifi-r7.zip`): installs
  and boots to the setup wizard and home screen. Wi-Fi, Bluetooth, sound,
  keyboard, touch, the accelerometer and GPS work. The first boot takes
  20-30 minutes on the emulated CPU (Android 7 compiles every app) and
  "System isn't responding" dialogs come up for the first minutes after
  each boot: tap **Wait**. Later boots take about 4 minutes. The emulator
  fixes set it up for software rendering, patch the Wi-Fi driver to the
  scan command the emulated chip answers, and turn off SELinux enforcement
  (the helpers need it).

## Command line

    python3 tools/goyatab.py new     mytablet.img --dumps dumps
    python3 tools/goyatab.py install mytablet.img cm-11-20211101-UNOFFICIAL-goyawifi.zip
    python3 tools/goyatab.py fix     mytablet.img [--no-bootanim]
    python3 tools/goyatab.py run     mytablet.img [--mode recovery] [--chain fake] [--gps LAT,LON]

    qemu/qemu-system-arm -M goyawifi -m 1G -drive file=mytablet.img,if=sd,index=0,format=raw

Machine options (`-M goyawifi,opt=val,...`): `boot-chain=sboot|fake|obm|off`,
`power-on=key|recovery`, `portrait=on|off`, `cursor=on|off`,
`accel=x,y,z` (m/s², also settable at run time with QMP `qom-set /machine accel`),
`gps=lat,lon[,alt[,speed[,bearing]]]` (degrees, metres, m/s, degrees; QMP
`qom-set /machine gps` too). QMP `qom-set /machine modem "call +3612345678"`
(also `sms NUMBER TEXT`, `hangup`, `signal 0-31`, `network on|off`) drives
CM11's phone network.

## Contents

| Path | What |
| --- | --- |
| `qemu/` | qemu-system-arm (+ DLLs on Windows) |
| `installer/` | 4.19 kernel, DTB and initramfs that run a ROM zip's update-binary |
| `tools/goyatab.py` | the GUI / CLI front end |
| `tools/goyaflash.py` | eMMC image builder: PIT/GPT, flash, Odin tar, PARAM, microSD |
| `tools/j4fs-extract.py` | extracts PARAM (j4fs) files such as boot_image.jpg |
| `src/qemu-v10.1.2-goyawifi.patch` | the QEMU changes; apply to v10.1.2 and build with `--target-list=arm-softmmu` |
| `src/guest/` | sources of the helpers the emulator fixes put into Android |

## Limits

No GPU, so no 3D acceleration (Android renders in software, the
installer's "emulator fixes" set this up), Bluetooth only reaches the virtual devices above, no microphone
(recording gives silence), no USB/Odin protocol (Odin packages
are written straight into the image instead). Quick boot doesn't save
the emulated Wi-Fi chip's state, so Wi-Fi may not work after a quick boot.
During long downloads Wi-Fi on CM11 can occasionally stop receiving until
Android restarts.
