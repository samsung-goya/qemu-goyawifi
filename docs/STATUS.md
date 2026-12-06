# What works: CM11, CM12.1, LineageOS 14.1 and TWRP

Status on 2026-11-30, tested in the emulator from the 2026-11-30 kit after
**Apply emulator fixes** (kit tab 2, or `goyatab.py fix`), which repairs the
ROM on your image.

## At a glance

CM11, CM12.1 and LineageOS 14.1 all boot to a usable Android with Wi-Fi,
sound, Bluetooth (virtual devices), touch, keyboard, the accelerometer and
GPS; CM11 also has a pretend phone network for calls and texts. TWRP boots
and handles partitions and files, but has no networking.

| Feature | CyanogenMod 11 (4.4) | CyanogenMod 12.1 (5.1) | LineageOS 14.1 (7.1) | TWRP |
| --- | --- | --- | --- | --- |
| Install and boot | Works, about 1 min cold boot | Works; first boot 10-15 min | Works; first boot 20-30 min, later about 4 min | Works (started with the fake boot chain) |
| Display and colours | Works (software rendering) | Works (software rendering) | Works (software rendering) | Works |
| 3D / GPU acceleration | No | No | No | Not needed |
| Touch | Works | Works | Works | Works |
| PC keyboard | Works | Works | Works | Works (added by the fixes) |
| Power, Home, Volume keys | Works | Works | Works | Works |
| Wi-Fi | Works (QEMU-WiFi, open) | Works (QEMU-WiFi, open) | Works (QEMU-WiFi, open) | No |
| Bluetooth | Virtual devices only | Virtual devices only | Virtual devices only | No |
| Sound out | Works | Works | Works | No sound in TWRP |
| Microphone | Records silence | Records silence | Not tested | No |
| Accelerometer, auto-rotate | Works (Sensors panel) | Works (Sensors panel) | Works (Sensors panel) | Not used |
| GPS | Works (GPS panel) | Same helper; not tested on this ROM | Works (GPS panel) | No |
| Phone calls and texts | Works (pretend network, no audio or data) | No | No | No |
| Camera | No | No | No | No |
| Sleep and wake | Works | Works; lock screen appears about 5 s after waking | Works | Works |
| Quick boot (saved state) | Works (Wi-Fi may need a restart) | Not tested | Not tested | Not used |
| microSD card | Works | Works | Not tested | Works |
| USB: ADB, MTP, Odin | No | No | No | No |
| Battery and charging status | Not emulated | Not emulated | Not emulated | Not emulated |

How to use it: install a ROM zip with the kit (tab 2), power on (tab 3), and
click **Save quick boot** once Android is up. The keys: End = Power, Home =
Home, PgUp/PgDn = Volume, Esc = Back; everything else types like a USB
keyboard.

## CyanogenMod 11 (Android 4.4)

Tested ROM: `cm-11-20211101-UNOFFICIAL-goyawifi.zip`, its own 3.4.5 kernel.
This is the most complete ROM in the emulator; it boots through the real
S-Boot from your dumps or the fake boot chain.

### Works

- **Boot, sleep, wake:** boots to Trebuchet in portrait. Suspend to RAM and
  wake on End (Power) work. Quick boot resumes in seconds.
- **Display:** software rendering (Android's `libagl`), correct colours via
  the init.d fix that switches the framebuffer to BGRA.
- **Touch and keys:** mouse = finger on the Zinitix BT532 touch model;
  End/Home/PgUp/PgDn are the hardware buttons; other PC keys arrive as a
  USB-style keyboard.
- **Wi-Fi:** the setup wizard and Settings list **QEMU-WiFi**; it connects,
  gets DHCP 10.0.2.15 and browses through your PC. The ROM never loaded the
  Wi-Fi driver and its wpa_supplicant lacked nl80211, so the fixes add a
  driver loader, the firmware and a rebuilt wpa_supplicant.
- **Sound:** plays through your PC speakers at 44.1 kHz stereo (ringtones,
  UI sounds, media). The emulator models the audio DMA and I2S port; CM11's
  own Marvell audio HAL works unchanged.
- **Bluetooth:** switches on; a scan finds **QEMU Virtual Headset** and
  **QEMU Virtual Phone** with names and icons. CM11 ships no Bluetooth
  vendor library, so the fixes add one that talks to `/dev/mbtchar0`.
- **Accelerometer:** the Sensors panel tilts the device; auto-rotate and
  games react. CM11's own sensor HAL looks for a device the kernel never
  creates (broken on real tablets too), so the fixes replace it.
- **Storage:** eMMC partitions and the emulated microSD mount normally.
- **GPS:** apps get a fix once a second, with 8 satellites in view, at the
  position set in the kit's GPS position panel (or `--gps LAT,LON`). The
  tablet's SiRF receiver isn't emulated; the fixes add a GPS module that
  reads the position the emulator sends.
- **Phone calls and texts:** CM11 is a port of the GT-I8200N phone ROM and
  still has the phone apps, so the emulator plays a pretend GSM network,
  **Goya Mobile**, with a ready SIM and signal bars. The Phone network panel
  calls the tablet (the incoming-call screen appears; answer or reply with a
  quick text), hangs up and sends texts; calls dialled on the tablet ring
  for two seconds and are then answered; texts the tablet sends are
  accepted. The fixes point the phone stack at AOSP's reference RIL, which
  talks to the emulator's modem, and patch two places where the ROM's
  Samsung RIL library disagrees with it.

### Doesn't work

- **3D acceleration:** no GPU model; the Vivante driver is disabled by the
  fixes because its suspend would hang without a GPU.
- **Bluetooth pairing:** the virtual devices refuse connections ("couldn't
  pair"); your PC's Bluetooth is not used.
- **Microphone:** recording gives silence.
- **Camera, call audio, mobile data:** not emulated.
- **USB:** no ADB, MTP or Odin download mode.
- **Recovery and download key combos:** S-Boot ignores the emulated combos;
  the kit starts TWRP through the boot-mode flag instead.

### Caveats

- Each sleep attempt spends about 2 s inside the Wi-Fi driver's host-sleep
  step, and the emulated sleep wakes immediately; harmless while the screen
  is off.
- The charger chip sits on bit-banged I2C that isn't emulated, so the kernel
  log shows charger errors.
- During long downloads Wi-Fi can occasionally stop receiving until Android
  restarts.

## CyanogenMod 12.1 "high5-2goya" (Android 5.1)

Tested ROM: `YuriR5.1-20112026-goyawifi.zip` (a3v9/high5-2goya R5-1), its own
3.4.5 kernel. It boots and runs everything CM11 does, but several parts of
the ROM are broken even on a real tablet; the emulator fixes repair them on
your image.

### Works

- **Install and boot:** installs with the kit; the first boot takes 10-15
  minutes while Android compiles its framework, later boots are much faster.
- **Display:** software rendering. The ROM ships no software OpenGL library
  at all, so the fixes add an Android 5.1 build of `libagl` with BGRA colour
  support and a single-buffer gralloc patch.
- **Touch, keys, keyboard, microSD:** as on CM11.
- **Wi-Fi:** connects to QEMU-WiFi with DHCP 10.0.2.15. The ROM's
  `libhardware_legacy` has the Wi-Fi control calls stubbed out and no
  wpa_supplicant; the fixes install a rebuilt library and supplicant.
- **Sound:** plays through your PC. Two ROM bugs are repaired: an audio
  policy file in the old KitKat format that Android 5.1 rejects, and KitKat
  audio libraries that fail to load (they now link against a small ICU
  compatibility library).
- **Bluetooth:** switches on with the ROM's own Marvell library; a scan finds
  QEMU Virtual Headset, QEMU Virtual Phone and the Bluetooth LE **QEMU
  Virtual Beacon**.
- **Accelerometer:** the emulated sensor shows up as "Emulated
  accelerometer"; auto-rotate follows the Sensors panel.
- **Sleep and wake:** work; see the lock-screen caveat below.
- **GPS:** the fixes install the same GPS module as on CM11 (verified on CM11
  and LineageOS 14.1, not yet on this ROM).

### Doesn't work

- **3D acceleration:** no GPU model. The screen-off fade animation
  (ColorFade) also fails because it needs OpenGL ES 2; the screen simply
  switches off without it.
- **Bluetooth pairing, microphone, camera, USB:** same as CM11.
- **Phone calls:** no. This ROM doesn't have CM11's phone stack set up, so
  the pretend network isn't used.
- **Lighter boot animation:** the kit can't slim this ROM's boot animation
  (its zip is compressed), so the original plays.

### Caveats

- After waking, the lock screen takes about 5 seconds to draw, and
  Lollipop's lock screen turns the display off again after 10 seconds if you
  don't unlock.
- On the slow first minutes after a cold boot you may see "Process system
  isn't responding" or SystemUI restarting. Tap **Wait**; it settles once
  boot finishes.
- Quick boot hasn't been tested on this ROM yet.

## LineageOS 14.1 (Android 7.1)

Tested ROM: `lineage-14.1-goyawifi-r7.zip` (jakaco/lineageos-14.1-goyawifi),
its own 3.4.113 kernel. Unlike the CM ROMs it brings its own Wi-Fi,
Bluetooth, audio and sensor setup, so the emulator fixes do less here and
adapt to it instead.

### Works

- **Install and boot:** installs with the kit and boots to the setup wizard
  and home screen. The first boot takes 20-30 minutes on the emulated CPU
  because Android 7 compiles every app; later boots take about 4 minutes.
  The fixes skip the ROM's 15-second wait for the GPU driver.
- **Display:** software rendering with correct colours and no tearing. The
  ROM has no software OpenGL library, so the fixes add an Android 7.1 build
  of `libagl` with BGRA support, switch the framebuffer gralloc to a single
  buffer, and put the emulator's settings into the boot image (this ROM
  ignores `build.prop` for them).
- **Wi-Fi:** finds and connects to QEMU-WiFi, DHCP 10.0.2.15; a 3 MB download
  from the PC arrived intact. Two problems were fixed: the ROM's driver uses
  an "extended scan" command the emulated chip didn't finish, so the fixes
  patch the driver to the classic scan command; and the emulated chip now
  understands how this driver asks for several packets at once (the old
  handling crashed the kernel under load). The ROM's own Wi-Fi setup needs a
  MAC address in EFS, which the fixes write.
- **Bluetooth:** switches on with the ROM's own setup; a scan finds QEMU
  Virtual Headset, QEMU Virtual Phone and QEMU Virtual Beacon.
- **Sound:** the ROM's own audio HAL plays through your PC (ringtones and UI
  sounds tested).
- **Accelerometer:** "Emulated accelerometer" shows up and auto-rotate
  follows the Sensors panel (the screen turned landscape when tilted).
- **GPS:** fixes at the GPS panel's position, updated live when you move it.
  This ROM reports its hardware as "unknown", so the fixes install the GPS
  module under that name too; otherwise Android would load the ROM's own
  Marvell GPS engine, which can't work without the chip.
- **Touch, keys, keyboard, sleep and wake:** as on CM11.

### Doesn't work

- **3D acceleration:** no GPU model (see Limits). Building a Vivante GC1000
  model or a GL pass-through to the PC's GPU would be a project of its own.
- **Bluetooth pairing, camera, phone calls, USB:** as on CM11 (no pretend
  phone network on this ROM).

### Caveats

- "Process system isn't responding" dialogs come up for the first minutes
  after every boot while Android finishes starting on the slow emulated CPU.
  Tap **Wait**.
- SELinux is set to permissive (the emulator helpers need it).
- Not tested yet: quick boot, the microphone and the microSD card.

## TWRP

Tested build: twrp-goyawifi-16 (TWRP 3.7.0_11-0, Linux 4.19 kernel),
unmodified apart from the keyboard helper the fixes add to its ramdisk. The
kit starts it from tab 3 (Recovery) with the fake boot chain.

### Works

- **Boot to the UI** in portrait, with touch mapped correctly (verified by
  tapping TWRP's buttons).
- **PC keyboard:** typing in the terminal, file names and the keyboard
  screens (the fixes add `goya-input` and its service to TWRP's ramdisk).
- **Hardware keys:** Power, Home, Volume.
- **Partitions:** mounts the eMMC partitions (EFS, CACHE, SYSTEM, USER/data)
  and the emulated microSD; the file manager and terminal work.
- **Sleep and wake** on the Power key.

### Doesn't work

- **Booting through the real S-Boot:** crashes early, because the DTB
  appended to TWRP's kernel doesn't get the emulator's reserved-memory
  workaround on that path. Use the kit's Recovery button, which uses the
  fake chain.
- **Wi-Fi:** the released TWRP kernel is built without any Wi-Fi driver. (A
  test image with a Wi-Fi kernel works; see [MACHINE.md](MACHINE.md).)
- **ADB and MTP:** no USB device emulation, so TWRP's adbd keeps retrying.
- **Sound and Bluetooth:** not used by TWRP.

### Not tested

- Flashing zips, backups and restores from inside TWRP. The kit installs
  ROMs with its own installer instead (tab 2), which runs the zip's
  `update-binary` directly and is faster.

## Limits shared by all ROMs

These come from what the emulator models, not from the ROMs.

| Hardware | Status | Why / workaround |
| --- | --- | --- |
| GPU (Vivante GC1000) | Not emulated | Android draws in software; slower on old PCs, and apps that require OpenGL ES 2 won't run. |
| Wi-Fi security | Open network only | One virtual access point, QEMU-WiFi; WPA, hotspot and Wi-Fi Direct aren't modelled. |
| Bluetooth radio | Virtual devices only | Discovery works; connections end with page timeout. Host Bluetooth passthrough isn't implemented. |
| Microphone | Silence | The capture DMA runs, so recorder apps work, but they record nothing. |
| Camera, real cellular modem, GPS chip | Not emulated | The SM-T110 is Wi-Fi only; the camera needs a new device model. GPS works through the emulator's position feed instead of the SiRF chip, and CM11's phone network is simulated (no call audio, no mobile data). |
| USB | Idle | No ADB, MTP or Odin; Odin packages are written straight into the image by `goyatab.py odin`. |
| Battery, charger, MUIC | Not emulated | They sit on bit-banged I2C; Android shows a fixed battery state. |
| Video decoding (VPU) | Not emulated | Video plays through software codecs. |

General tips: save a quick boot once Android is up for fast starts; on slow
PCs untick **Boot animation** before installing; run **Apply emulator
fixes** again after updating the kit so new fixes reach an installed ROM,
then save a new quick boot.
