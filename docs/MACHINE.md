# qemu-goyawifi: QEMU machine for the Samsung Galaxy Tab 3 Lite 7.0 Wi-Fi (SM-T110)

`-M goyawifi` emulates the Marvell PXA986 board closely enough to boot the
`ack-linux-4.19` kernel from samsung-goya/android_kernel_samsung_goyawifi
unmodified (plus one real kernel fix, below), the goyawifi U-Boot, and
anything S-Boot would start from a `boot.img`. The memory map, interrupts
and GPIOs come from the kernel's own `pxa988.dtsi` and
`pxa986-samsung-goyawifi.dts`.

> The `prebuilt/` images used in these examples (kernels, DTB, initramfs,
> U-Boot, the Wi-Fi TWRP image) are not in this repository; build them
> with the tools here or take them from a release.

## Quick start

```bash
tools/build-qemu.sh                      # clones QEMU v10.1.2, applies patches/, builds
export QEMU=$PWD/qemu-goyawifi-build/qemu/build/qemu-system-arm

# 1) kernel + DTB + initramfs (QEMU's Linux loader)
tools/run-goyawifi.sh --kernel prebuilt/zImage --dtb prebuilt/pxa986-samsung-goyawifi.dtb \
    --initrd prebuilt/initramfs.cpio.gz --append "console=tty0 console=ttyS0,115200"

# 2) Android boot.img, exactly as S-Boot hands it over
tools/run-goyawifi.sh --bootimg prebuilt/boot.img --gui

# 3) firmware at 0x10008000 (U-Boot or GOYAWIFI_EFI.fd), with an eMMC image
tools/run-goyawifi.sh --bios prebuilt/u-boot.bin --emmc emmc.img --gui

# 4) TWRP (the released twrp-goyawifi.img boots unmodified) on a stock-layout eMMC
tools/mkemmc-goyawifi.sh emmc.img                # sparse 8 GiB, p4/p8-p10/p14-p16 formatted
tools/run-goyawifi.sh --bootimg twrp-goyawifi.img --emmc emmc.img --gui

# 5) Wi-Fi: TWRP with mwifiex built in, AP bridged to user networking
tools/run-goyawifi.sh --bootimg prebuilt/twrp-goyawifi-wifi.img --emmc emmc.img --net --gui

tools/selftest.sh "$QEMU" prebuilt       # boots all paths and checks for expected markers
```

Serial (UART1, `ttyS0`) is on the terminal: `Ctrl-A x` quits, `Ctrl-A c`
opens the monitor. `--gui` opens the 1024x600 LCD, `--vnc N` serves it on
`:N`.

| Input | Emulated as |
|---|---|
| Home / F1 | Home key (GPIO 13) |
| PgUp / F2, PgDn / F3 | Volume up / down (GPIO 1 / 2) |
| End / F4 | Power key (88PM822 ONKEY interrupt) |
| Mouse (absolute or relative) | Zinitix BT532 touchscreen on TWSI1, IRQ on GPIO 94 |

The touch panel reports in its native 600x1024 portrait frame. By default
display coordinates are transposed and X is mirrored. That is the mapping
under which taps land on TWRP's buttons (`TW_ROTATION := 270`, so it
matches the real panel). The `touch-transpose` and `touch-invert-x/y`
machine properties (`--touch-no-invert-x`, `--touch-invert-y`) change it.

## Boot paths

* **`-kernel zImage -dtb … [-initrd]`**: QEMU's loader with the loader
  base at 0x10000000 (like S-Boot), so the initrd and DTB stay out of the
  `cp@6000000`/`ramoops` carve-outs. The DTB memory node is restored to
  `<0 0x40000000>`. r1 = 3908 (MACH_GOYA).
* **`-kernel boot.img`** (detected by `ANDROID!`): emulates S-Boot. Kernel
  and ramdisk go to the header addresses, ATAGs (CORE, MEM, CMDLINE,
  INITRD2) to `tags_addr`, then entry at `kernel_addr` (0x10008000) with
  r0=0, r1=3908, r2=tags in SVC mode with the MMU off. The kernel's
  `ARM_SAMSUNG_PXA_BOOTFIXUP` path therefore runs exactly as on the device.
  `tools/goyawifi-mkbootimg.py` builds such images (appended DTB with
  `samsung,goyawifi-initrd-size` and the initramfs in FDT tail space).
* **`-bios file`**: raw image at 0x10008000, entered the same way. This is
  for U-Boot (`u-boot.bin`) and EDK2 (`GOYAWIFI_EFI.fd`).

Kernels from before the `prepare_page_table()` fix (including the
recovery kernel inside the released TWRP image) would die before the
console comes up, see "Bugs found" below. By default the loader therefore
NOPs `no-map` on the reserved region at DRAM base 0 in the DTB it hands
over, whether passed with `-dtb` or appended to a boot.img kernel. It is
size-preserving, so FDT-tail initramfs layouts are untouched, and is
logged; `-M goyawifi,nomap-workaround=off` keeps the DTB exact.

Storage: `-drive if=sd,index=0` is the eMMC (SDH2, DT `&sdh3`), and
`index=1` is the microSD (SDH0, DT `&sdh1`; card-detect GPIO 11 goes low
when present). QEMU needs SD/eMMC images to be a power-of-two size.


## TWRP

`twrp-goyawifi-16` (`twrp-goyawifi.img`) boots to its UI unmodified,
reaches the main menu with touch, and mounts EFS/Cache/System/Data from an
eMMC built by `tools/mkemmc-goyawifi.sh`. That image is sparse, 8 GiB,
with the device-fstab partition indices: p4 EFS ext4, p8 PARAM, p9
RECOVERY, p10 KERNEL, p14 CACHE ext4, p15 SYSTEM ext4, p16 USER f2fs with
the 16 KiB crypto footer free. The other indices are small placeholders
whose names are *not* the stock PIT names. TWRP shows Internal Storage
4973 MB.

The UI looks sideways in a screenshot because TWRP draws portrait
(600x1024, `TW_ROTATION 270`) onto the landscape-scanned panel, exactly
as on the tablet.

USB (adb/MTP) is not available. The ChipIdea controller is modelled idle
and QEMU cannot act as a USB device, so TWRP's adbd keeps retrying the UDC.

## Wi-Fi (Marvell 88W8777)

`-M goyawifi` puts an emulated 88W8777 on SDH1 (DT `&sdh2`, `wifi@1`).
The kernel's own `mwifiex_sdio` driver talks to it, using your
`sd8777_uapsta.bin` from android_vendor_samsung_goyawifi:

* **SDIO card:** CMD5/3/7/52/53, CCCR/FBR/CIS with Marvell 02df:9131,
  and a function-1 interrupt that drives the SDHCI card interrupt.
* **Boot ROM:** the driver downloads the real firmware. The model parses
  its 435 blocks (`{cmd, addr, len, crc}` headers plus 1 KiB payloads),
  checks both CRCs (MSB-first CRC32, init 0, stored big-endian) and
  re-requests a block with an odd length on mismatch, like the ROM. Then
  it reports `0xfedc` ready. QEMU logs `sd8777: firmware running (434
  blocks, 439272 bytes, 0 CRC retries)`.
* **Firmware:** the SD87xx register file and ports, and enough host
  commands for mwifiex. GET_HW_SPEC (B/G/N, FCC, MAC from `-nic`,
  release 14.68.11.p96), MAC address, VERSION_EXT, TX buffer / port range,
  TX rate set, RSSI, legacy scan, associate and deauth have real replies;
  everything else is acknowledged.
* **Access point:** one emulated open AP (`ap-ssid`, default `QEMU-WiFi`,
  channel 6, -40 dBm). While associated, TxPD/RxPD-framed 802.3 frames
  are bridged to the QEMU netdev from `-nic`/`-netdev`.

So `mlan0` comes up and scan/connect work, and with `--net` (slirp) DHCP,
ping and TCP to the host work too. Not modelled: WPA/WPA2 (the AP is
open), uAP mode (uap0 commands are only acknowledged), P2P, power-save
events, Bluetooth on function 2/3.

There's no `iw`/`wpa_supplicant` in the test ramdisk or in TWRP, so
`tools/nlwifi.c` is a 350 KB static nl80211 client without libnl:
`nlwifi scan|connect <ssid>|disconnect|link <iface>`.

### Wi-Fi in TWRP

The released TWRP kernel is built with `# CONFIG_WLAN is not set` and the
ramdisk has no firmware. `prebuilt/twrp-goyawifi-wifi.img` is the
released image with two changes:

* a recovery kernel from `goyawifi_recovery_defconfig` plus
  `patches/kernel-recovery-wifi.config` (cfg80211 + mwifiex_sdio built
  in) and the `prepare_page_table()` fix;
* `/vendor/firmware/mrvl/sd8777_uapsta.bin` (that is where
  `firmware_class.path` points) and `/system/bin/nlwifi` added to the
  ramdisk.

It is 16,404,480 bytes, under the 16 MiB KERNEL/RECOVERY limit, and is
packed with the TWRP repo's own `bootimg/goyawifi-mkbootimg.py`
(`tools/twrp-add-wifi.sh` does all of it). Tested in TWRP's shell:
`ifconfig mlan0 up; nlwifi scan mlan0; nlwifi connect mlan0 QEMU-WiFi;
ifconfig mlan0 10.0.2.15 netmask 255.255.255.0`, then an HTTP GET to a
server on the host through `nc 10.0.2.2 8080`. TWRP's toybox has
`ifconfig`/`nc` but no `ip`, `ping` or DHCP client. The emulator test
used a variant with an extra serial-console service; the shipped image
has no such change.

Two packing details: goyawifi kernels stop unpacking after the first cpio
archive (the `ARM_SAMSUNG_PXA_BOOTFIXUP` change in `init/initramfs.c`
treats anything after it as leftover RAM), and the kernel never creates
parent directories. `tools/cpio-merge.py` therefore merges the extra
files into TWRP's ramdisk as a single archive. It walks all of Android's
concatenated archives inside the xz stream, keeps every original entry
byte-for-byte and in place (directories included), and appends only the
new entries. The result is recompressed with TWRP's own settings (xz,
CRC32, 64 MiB dictionary).

## What is modelled

| Block | Address | Model |
|---|---|---|
| 2x Cortex-A9, SCU, GIC, TWD, global timer | 0xd1dfe000 | `a9mpcore_priv` (128 SPIs); TWD retuned to CPU/8 on every frequency change |
| PL310 L2 | 0xd1dfb000 | `l2x0` |
| MPMU / APMU / CIU / APBS | 0xd4050000 / 0xd4282800 / 0xd4282c00 / 0xd4090000 | `pxa988-pmu`: PLL2 1066 MHz, PLL3P 1204.67 MHz as left by S-Boot; core and DDR frequency-change handshake; CPU1 release via `APMU_CC2_AP` + CIU warm-reset vector (hotplug works); power-island ack |
| APB timers + watchdog | 0xd4014000, 0xd4016000, 0xd4080000 | `mmp-timer` (3x3 match, preload, 3.25 MHz); WDT at 256 Hz resets the machine (used by `reboot`) |
| UART1-3 | 0xd4017000, 0xd4018000, 0xd4036000 | 16550 with 4-byte stride |
| GPIO | 0xd4019000 | `mmp-gpio`: 128 lines, edge detect, AP mask |
| TWSI0-2 | 0xd4011000, 0xd4010800, 0xd4037000 | `mmp-twsi` (PXA910 layout, byte-level master) |
| 88PM822 PMIC (0x30-0x32), 88PM805 (0x38) | TWSI2 | register files: chip ID, IRQ status/enable -> SPI 4, ONKEY, RTC from the host clock, VBAT 3.9 V, `poweroff` via WAKEUP1.SW_PDOWN |
| Zinitix BT532 (0x20), VX5B3D bridge (0x64) | TWSI1 | touch protocol (mode 0); bridge accepts its I2C writes |
| SDH0-2 | 0xd4280000 / 0xd4280800 / 0xd4281000 | `sysbus-sdhci` + PXAv3 vendor registers; shared SPI 39 |
| LCD controller + DSI | 0xd420b000 / 0xd420b800 | `pxa988-lcd`: graphics layer scanout (565/1555/888/8888, SWAPRB), 60 Hz vsync/frame-done IRQs, DSI command/FIFO completion and turnaround reads |
| USB ChipIdea + PHY | 0xd4208000 / 0xd4207000 | idle controller: EHCI reset/halt handshake, no port connection, PHY PLL lock |
| Marvell 88W8777 Wi-Fi | SDH1, SDIO fn1 | `mrvl-sd8777`: see "Wi-Fi" above |
| DROTS thermal | 0xd4013200 | reads 80 °C (the sensor floor) |
| ICU, APBC/APBCP, MFPR, RTC, PDMA/ADMA, SSP, CCIC, VPU, GPU, DDRC, CTI | various | read-back register files |
| everything else in 0xc0000000/0xd1000000/0xd4000000 | | `unimplemented-device` (reads 0, logged with `-d unimp`) |

**Not emulated:** Bluetooth, WPA, GPS, audio data paths, the
Vivante GPU (etnaviv reports "Unknown GPU model"), VPU, camera, USB traffic,
and the devices on bit-banged GPIO I2C buses (SMB328 charger, RT8973A MUIC,
BMA255 accelerometer, camera sensor). Without the charger, `pm822-battery`
keeps deferring.

## Bugs found while bringing it up

1. **Kernel, `arch/arm/mm/mmu.c` `prepare_page_table()`**
   (`patches/kernel-arm-mm-prepare_page_table-skip-nomap.patch`). It treats
   `memblock.memory.regions[0]` as "the first lowmem bank". On goyawifi,
   region 0 is the 1 MiB `obm@0` no-map carve-out, so the function clears
   every kernel PMD from 0xb0100000 up, including the running kernel. On
   the tablet it probably survives only because the A9 TLB still holds the
   1 MiB section entries. QEMU caches translations per 4 KiB page and takes
   a prefetch abort in `__create_mapping`. The fix skips no-map regions.
2. **QEMU `hw/sd/sdhci.c`** (included in the QEMU patch). Writes to the
   SDMA System Address register were ignored while a transfer was in
   progress, but that write is exactly how a transfer paused at a buffer
   boundary resumes. Any SDMA read larger than the boundary stalled.
   U-Boot reads the 15 MiB boot.img with SDMA and hit this; Linux uses
   ADMA2 and was unaffected.
3. **QEMU SD core / SDHCI (in the QEMU patch).** QEMU had no way for a
   non-memory card to sit on the SD bus (cards had to derive from the
   private `sdmmc-common` type) and no SDIO card interrupt. The patch adds
   an abstract `sd-device` parent, `sdbus_set_sdio_irq()`, and a
   level-sensitive Card Interrupt in SDHCI, gated by its status enable as
   the spec requires.
4. **U-Boot (not fixed here).** When `generic-ehci` fails to probe ("EHCI
   fail to reset"), the error path corrupts the heap, and the next
   `malloc` after `bootflow scan` takes a data abort. The emulator now
   resets the controller like the hardware does, so this no longer
   triggers. It is still worth a look in `ehci-generic.c` /
   `phy-pxa988-usb.c` in case the reset ever times out on a real device.

## Notes

* Default clocks: CPU 1066 MHz (PLL2), DDR 533 MHz, AXI 208 MHz. cpufreq can
  select 312/624/1066/1204.67 MHz, and the TWD follows each change.
* Short GPIO key presses (≤100 ms, e.g. `sendkey` with its default hold
  time) are sometimes lost behind the 30 ms software debounce in
  gpio-keys. Use `sendkey home 300` when scripting.
* `-d unimp,guest_errors` shows GIC/SCU/L2C accesses QEMU's A9 models don't
  implement (`GICD_ICACTIVER`, SCU power-status bytes, L2C lockdown) that
  cpuidle and L2C setup touch. They are harmless.

## Files

* `patches/qemu-v10.1.2-goyawifi.patch`: machine, devices, TWD
  rate-change hook, SDHCI fixes, SD-bus SDIO support, 88W8777 model
* `patches/kernel-recovery-wifi.config`: defconfig fragment for the
  Wi-Fi TWRP kernel
* `patches/kernel-arm-mm-prepare_page_table-skip-nomap.patch`
* `tools/`:
  * `build-qemu.sh`
  * `run-goyawifi.sh`
  * `selftest.sh`: boot paths, TWRP if `twrp.img` is present, and Wi-Fi
    DHCP/ping
  * `mkinitramfs.sh`: static busybox initramfs plus an optional overlay
  * `mkbootimg-fdt-tail.py`: test packer
  * `mkemmc-goyawifi.sh`
  * `twrp-add-wifi.sh` and `cpio-merge.py`
  * `nlwifi.c`
* `prebuilt/`:
  * 4.19 `zImage` (goyawifi_defconfig + the fix, gcc 13), DTB, busybox
    initramfs, and a `boot.img` built from those
  * `zImage-wifi` (cfg80211/mwifiex built in) and `initramfs-wifi.cpio.gz`
    (firmware + nlwifi + udhcpc hook)
  * `twrp-goyawifi-wifi.img`
  * `nlwifi-armhf`
  * `u-boot.bin` from u-boot_goyawifi `60f63fe9`
