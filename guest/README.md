# Guest helpers (ARM, static)

Built with `arm-linux-gnueabihf-gcc -static -Os -s -march=armv7-a+fp -mthumb`
unless noted:

- `goya-fbfix.c`: sets the framebuffer to BGRA so CM11's colours are right.
- `goya-input.c`: turns the keys, accelerometer and GPS position QEMU sends
  over UART2 into uinput devices (keyboard; "goyawifi-emulator-sensors";
  "goyawifi-emulator-gps"). With `--modem` it also includes `goya-modem.c`,
  a pretend GSM modem for CM11's reference RIL on /dev/socket/goya-modem
  (calls, texts, signal), driven by QEMU's `modem` property.
- `goya-ril.c`: `libgoya-ril.so`, a shim between CM11's Samsung libril and
  AOSP's libreference-ril (SIM status, SIM I/O and call list structures
  differ). Freestanding, links against the ROM's libdl.so.
- `gps-goya.c`: the GPS HAL (`gps.pxa988.so`, also installed as
  `gps.unknown.so` for LineageOS 14.1); freestanding.
- `goya-wlancmd.c`: sends Marvell private driver commands (used to switch
  sd8xxx to the classic scan command); freestanding, raw system calls.
- `goya-emu.sh`: run at boot on ROMs with their own Wi-Fi/Bluetooth setup
  scripts (LineageOS 14.1): starts goya-input and the CPU settings.
- `sensors-goya.c`: `sensors.mrvl.so` HAL for the accelerometer
  (freestanding; build line at the top of the file).
- `wpa_supplicant/`: stubs and `.config` to build CM11's wpa_supplicant_8
  (LineageOS `android_external_wpa_supplicant_8`, branch `cm-11.0`) as a
  static binary with nl80211, against libnl 3.2.25:
  `CFLAGS="-Os -march=armv7-a+fp -mthumb -DANDROID -DCONFIG_ANDROID_LOG -I<stubs> -I<libnl>/include -fcommon -MMD" LDFLAGS="-static -L<libnl>/lib/.libs" LIBS=goya_android.o EXTRALIBS=-lm make CC=arm-linux-gnueabihf-gcc wpa_supplicant`
- `05goyafbfix`, `06goyainput`, `07goyawifi`: the init.d scripts.
- `installer-init.sh`: the installer's `/init` (copied from the cpio for
  reference); the "emufix" step that patches an installed ROM is in it.
- `goya-elfpatch.c`: renames a `DT_NEEDED` entry or turns the unused
  `DT_SONAME` into one, in place (static ARM, `-static -Os -s`). Used to link
  CM12's KitKat audio blobs against `libicu48.so` on the user's own image,
  so no ROM file is redistributed.
- `icu48/`: `libicu48.so`, ICU 4.8 → 53 forwarders plus KitKat libcutils'
  `list_*`, so CM12's `libxml2.so` and `audio.primary.mrvl.so` load
  (Android softfp build against the ROM's own libraries).
- `audio_policy-lp.conf`: Lollipop-format audio policy for CM12 (the ROM
  ships the KitKat Marvell format, which Android 5.1 cannot parse).
- `bt-vendor/`: `libbt-vendor.so` for CM11, which ships none: opens the
  `/dev/mbtchar0` H4 device that mbt8xxx creates for the emulated SD8777
  Bluetooth function.
- `hwlegacy-lp/`: build of LineageOS cm-12.1 `libhardware_legacy` with the
  wpa_supplicant client (CM12 Wi-Fi), plus Marvell's extra symbols.
