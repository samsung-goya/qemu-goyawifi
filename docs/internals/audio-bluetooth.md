# Audio and Bluetooth emulation

Both work on CM11, CM12.1 and LineageOS 14.1. Sources: `hw/audio/goya_audio.c` and the Bluetooth function in `hw/net/mrvl_sd8777.c` (QEMU patch); guest pieces in `guest/` (installer/init, icu48/, goya-elfpatch.c, audio_policy-lp.conf, bt-vendor/).

## Audio: `goya-audio` device
- Replaces the register stubs at **ADMA/SQU 0xd42a0800** (mmp-tdma "pxa910-squ", 2 channels at +0/+4, one shared IRQ, GIC SPI 46) and **SSP1 0xd42a0c00** (pxa-ssp-dai.1).
- Hi-fi path (Samsung 3.4 kernel, emei-dkb machine driver): mmp-pcm-audio + pxa-ssp-dai.1, **fixed 44.1 kHz**, SSCR0 |= 0x41D0003F → 32-bit frames = S16 L/R packed. Buffer and cyclic descriptor ring both in audio SRAM ("asram", d1004000+). Board pdata: 20 KB buffer, periods up to 4 KB.
- TDMA model: CHANEN+FETCHND loads {byte_cnt, src, dst, next} from TDNDPR; the QEMU audio out callback consumes from TDSAR (position = TDSAR − desc[0].src, read by snd_dmaengine_pcm_pointer); TDISR COMP + IRQ per descriptor, then chain. Capture channel (1) gets silence at 44.1 kHz from a virtual-clock timer. SSP SSSR reads TNF, never BSY. vmstate included.
- Host backend: machine property `audiodev`. With none given, QEMU's default list is used (Windows dsound/sdl; Linux pa, alsa, oss) and falls back to silence. goyatab `run --no-audio` → `-audiodev none`.

## Bluetooth: SDIO function 2 on mrvl-sd8777
- Card reports 2 functions (CMD5), FBR/CIS for fn2 = 0x02df:**0x9132**, CCCR IOE/IEN bit 2, int-pending bits fn1=0x02, fn2=0x04.
- Driver: Marvell **mbt8xxx M2614110**. Registers: 0x00 config (HOST_POWER_UP bit1), 0x01 RSR, 0x02 mask, 0x03 int status (UP_LD 1 / DN_LD 2, reset-to-read), 0x30 card status 0x0b, 0x60/61 fw status, 0x62 RX len in units of 1<<0x63 (unit 2, needed for 261-byte extended inquiry results), I/O port 0x78-7a = 0x10000. Packets: 3-byte LE length incl. 4-byte header + type (1 cmd, 2 ACL, 3 SCO, 4 event, 0xfe Marvell vendor).
- **fn2 reports FIRMWARE_READY (0xfedc) immediately.** Making it wait for the Wi-Fi download deadlocks: mbt8xxx polls with the SDIO host claimed for up to 100 s, so sd8xxx can't download the firmware it waits for.
- Driver bring-up vendor commands (OGF 0x3f: module cfg 0x5b, auto sleep 0x23, HS config 0x59, SDIO pull 0x69, FW version 0x0f) are answered with Command Complete → /dev/mbtchar0 is created.
- **Host sleep (0x5a) needs Command Complete AND a Marvell vendor event** (type 0xfe, `ff 02 5a 00`). The vendor event sets HS_ACTIVATED (otherwise every suspend fails -EBUSY and Android hangs in freeze/thaw loops). The Command Complete clears the driver's `sendcmdflag`: while that flag is set, `check_evtpkt` swallows every event that isn't a Command Complete. While host sleep is active, events are held until HOST_POWER_UP / the next host write.
- Virtual controller: BT 4.0 dual mode, BD_ADDR = Wi-Fi MAC + 1. Inquiry (standard/RSSI/extended with EIR) finds "QEMU Virtual Headset" 52:54:00:b7:00:01 (CoD 0x240404) and "QEMU Virtual Phone" :02 (0x5a020c); remote name works; LE scan reports "QEMU Virtual Beacon" (random static c2:54:00:b7:00:03) every second; Create Connection → Connection Complete status 0x04 (page timeout).
- Trace events: `sd8777_bt_cmd`, `sd8777_bt_evt`, `sd8777_bt_rx` (log backend → `-D` file; can be enabled live with QMP trace-event-set-state).

## Android side
- **CM11** ships no libbt-vendor.so → `libbt-vendor-goya.so` (`guest/bt-vendor/`, KitKat bt_vendor_lib ABI: one H4 fd on /dev/mbtchar0) goes to /system/vendor/lib when none exists.
- **CM12.1**: see [cyanogenmod-12.1.md](cyanogenmod-12.1.md). **LineageOS 14.1** brings its own working setup scripts and libbt-vendor.
- CM11/CM12: Bluetooth service needs **ro.kernel.qemu ≠ "1"** (SystemServer "No Bluetooth Service (emulator)").
- KitKat's IBluetoothManager has CM-specific transaction numbers (enable ≠ 6). Use the REQUEST_ENABLE intent / Settings for tests.

## Known
- Each suspend spends ~2.1 s inside sdhci-pxav3.1 suspend (Wi-Fi host-sleep wait), and the emulated suspend resumes at once.
- No microphone (capture = silence); no real Bluetooth radio passthrough.
