# CyanogenMod 12.1 "high5-2goya" (YuriR5.1, Android 5.1.1)

Installs with goyatab and boots to the Trebuchet home screen with correct colours (first boot 10-15 min). Wi-Fi, sound and Bluetooth work after the emulator fixes. Kernel: its own 3.4.5 (2022 build), fb 1024x600 BGRA.

### Installer changes it needed
- **Property area:** update-binary's `getprop("ro.product.device")` was empty (no property service) → `abort`. `mkprops.py` writes a bionic trie property area (version 0xfc6ed0ab) to /etc/__properties__, copied to /dev/__properties__ at start (ro.product.device=goyawifi etc.).
- **/sbin tools:** the script calls /sbin/sleep, /sbin/mkdir: all busybox applets are also under /sbin.
- **/cache:** block_image_update stashes in /cache/recovery; without it the main thread bailed and the new-data thread used a dead stack (segfault, exit 139). CACHE is mounted on /cache with recovery/ during the zip step.
- **Zero detection:** goyatab runs the eMMC with `discard=unmap,detect-zeroes=unmap` (first boot ext4 lazy init wrote ~6 GB of zeros into the image).
- Installer and quick-boot merge runs use `-audiodev none` (no host sound device opened).

### Graphics
- The ROM ships no libGLES_android.so → SurfaceFlinger aborts "couldn't find an OpenGL ES implementation". CM11's KitKat libagl links but crashes in libutils.
- Android 5.1 libagl built from LineageOS cm-12.1 sources (arm-linux-gnueabi-g++, softfp, bionic headers, ROM libs; `guest/libagl/`). Needed: `-DNEEDS_VECTORIMPL_SYMBOLS` (the ROM's libutils keeps reserved VectorImpl vtable slots), a Vector.h const operator= fix for GCC 13, and **BGRA_8888 EGL configs**. Both builds ship; emufix picks by grepping libutils for reservedVectorImpl1.
- gralloc.default single-buffer patch at 0x1114 (pattern at 0x110c `44f20161369437945300`).
- Colours: goya-fbfix `--reg-only --watch` only clears DMA_CTRL0 SWAPRB for API ≥ 21.
- **ro.kernel.qemu=0, both ROMs.** SystemServer (4.4 and 5.1) skips the Bluetooth service when ro.kernel.qemu equals "1". With "0": hwui still reports unavailable (its JNI only checks that the property is *defined*, then ro.kernel.qemu.gles=0), and the EGL loader takes its "hardware" path, so the software renderer is also installed as `/system/lib/egl/libGLES_emu.so` (the loader skips libGLES_android.so by name).
- The CM12 lock screen takes ~5 s to draw after waking (and Lollipop's keyguard sleeps again after 10 s). Screenshots taken sooner are black; this is not a display failure.

### Wi-Fi
- The ROM's libhardware_legacy has all `wpa_ctrl_*` stubbed and ships no wpa_supplicant. emufix installs libhardware_legacy rebuilt from LineageOS cm-12.1 with wpa_ctrl/os_unix from wpa_supplicant_8 (+ Marvell's bt_set_drvarg/wifi_set_drvarg/wifi_set_svc_args/setDbg; `guest/hwlegacy-lp/`), plus the static nl80211 wpa_supplicant (logs to logd at /dev/socket/logdw). Connects to QEMU-WiFi, DHCP 10.0.2.15.

### Sound
- Kernel side was fine (card emei-dkb-hifi, 88pm805-i2s ↔ pxa-ssp-dai.1, mmp-pcm-audio). The ROM itself is broken in two places:
  1. `/system/etc/audio_policy.conf` is in Marvell's KitKat format (no sampling_rates/channel_masks/formats per profile); Android 5.1's built-in AudioPolicyManager rejects it ("Default device 00000002 is unreachable"). emufix installs a Lollipop-format conf (`guest/audio_policy-lp.conf`).
  2. `audio.primary.mrvl.so` won't dlopen: its KitKat `libxml2.so` imports ICU 4.8 (`ucnv_*_48`, Lollipop libicuuc exports `_53`), and the HAL imports `list_add_tail/list_init/list_remove` (inline in Lollipop libcutils). Fix: `libicu48.so` shim (`guest/icu48/`). The 5.1 linker searches only *direct* DT_NEEDED, so `goya-elfpatch` renames libxml2's `libicuuc.so` → `libicu48.so` and turns the HAL's unused DT_SONAME into DT_NEEDED libicu48.so, on the user's image (no ROM blob redistributed).

### Bluetooth
- The ROM's Marvell libbt-vendor works with the emulated SD8777 BT function; it opens /dev/mbtchar0 directly. Adapter turns on; the scan finds QEMU Virtual Headset/Phone (BR/EDR) and QEMU Virtual Beacon (LE).

### Still open
- Boot-animation slimming fails on this ROM's bootanimation.zip (not a stored zip); its original is used.
- Boot-time ANRs ("Process system isn't responding", SystemUI killed for "bg anr") under the slow first minutes; they recover.
