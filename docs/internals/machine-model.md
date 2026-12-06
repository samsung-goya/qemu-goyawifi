# The `-M goyawifi` machine: hardware model notes

Developer notes on what the QEMU machine models and why (last full update
2026-11-27; Wi-Fi changes since then are in
[lineageos-14.1-gps-cellular.md](lineageos-14.1-gps-cellular.md), audio and
Bluetooth in [audio-bluetooth.md](audio-bluetooth.md)).

## Source of truth
Memory map, IRQs and GPIOs come from `pxa988.dtsi` / `pxa986-samsung-goyawifi.dts` in samsung-goya/android_kernel_samsung_goyawifi (`ack-linux-4.19`), plus the drivers behind each compatible. Commonly quoted hardware summaries have errors: the PMIC is an 88PM822, not an 88PM820; the display bridge is a QuickLogic VX5B3D, not an SN65DSI83; the eMMC SDHCI is SDH2 at 0xd4281000.

## Boot paths
- `-kernel zImage -dtb … -initrd …`: loader base 0x10000000, so initrd/DTB stay clear of `cp@6000000`/ramoops; `/memory` is restored to `<0 0x40000000>`; r1 = 3908.
- `-kernel boot.img`: S-Boot emulation. Header addresses, ATAGs at tags_addr, entry at 0x10008000 with r1 = 3908. Both the FDT-tail initramfs and the standard ramdisk slot (INITRD2) work. The boot.img header's cmdline is appended.
- `-bios u-boot.bin | GOYAWIFI_EFI.fd`: raw image at 0x10008000. U-Boot → GPT eMMC `KERNEL`+1 MiB boot.img → Linux works end to end.
- `boot-chain=sboot|fake|obm|off`: the real S-Boot from the user's dumps, a built-in fake chain, OBM, or none.
- `nomap-workaround` (default on): NOPs `no-map` on the reserved region at DRAM base 0 in the DTB (whether passed with `-dtb` or appended to a boot.img kernel), so kernels without the `prepare_page_table()` fix boot. The released TWRP kernel needs it.

## TWRP
- twrp-goyawifi-16 boots unmodified to the UI (3.7.0_11-0, portrait via TW_ROTATION 270). Touch default = transpose + invert-x.
- No adb/MTP (no USB device emulation); adbd retries the UDC.
- The released TWRP kernel has `# CONFIG_WLAN is not set`. A recovery kernel with `patches/kernel-recovery-wifi.config` (cfg80211 + mwifiex_sdio =y) + the prepare_page_table fix, plus `/vendor/firmware/mrvl/sd8777_uapsta.bin` and `nlwifi` in the ramdisk, is built by `tools/twrp-add-wifi.sh`.
- Ramdisk packing gotchas: goyawifi's BOOTFIXUP `init/initramfs.c` stops after the first archive, and the kernel never creates parent directories. `tools/cpio-merge.py` therefore keeps all original entries in place and appends only new entries, recompressed with xz/CRC32/64 MiB dictionary like TWRP.

## Wi-Fi model (`mrvl-sd8777`, SDH1 / DT `&sdh2` wifi@1)
- SDIO card (CMD5/3/7/52/53, CCCR/FBR/CIS 02df:9131, fn1 IRQ → SDHCI Card Interrupt). Needed new QEMU SD-core pieces: abstract `sd-device` parent, `sdbus_set_sdio_irq()`, and the level-sensitive SDHCI CARDINT.
- Boot ROM: parses the `{cmd,addr,len,crc}` blocks, checks CRCs (MSB-first CRC32, init 0, big-endian) and re-requests bad blocks with an odd length; then reports 0xfedc.
- Firmware: SD87xx register file (RSR int status, rd/wr bitmaps, per-port rx lengths, I/O port 0x10000). Real replies for GET_HW_SPEC (B/G/N, region 0x10, release 14.68.11.p96, mp_end_port 16), MAC address, VERSION_EXT, RECONFIGURE_TX_BUFF, TX_RATE_CFG GET, RSSI, legacy scan with TSF/chan-band TLVs, SCAN_EXT, associate, and deauth. Everything else is echoed.
- DN_LD must be raised after each command and TX; SDIO mwifiex starts with data_sent=true.
- Multi-port reads: the CMD53 address carries either count − 1 in bits 8-11 (mwifiex "new mode") or a port bitmap relative to the start port in bits 4-11 (Marvell's sd8xxx; bit 4 always set, a gap bit when the run wraps from port 15 to 1). At most 6 data ports are filled at once.
- One open AP (`ap-ssid` QEMU-WiFi, ch 6); frames bridged to `-nic`/`-netdev` while associated. Not modelled: WPA, uAP, P2P, PS events.
- `tools/nlwifi.c`: static nl80211 client without libnl (scan/connect/disconnect/link).

## Modelled (rest)
A9MPCore (TWD retuned to CPU/8 on each FC), PL310, PMU (PLL2 1066 / PLL3P 1204.67 MHz, core/DDR FC handshake, CPU1 release via APMU_CC2_AP + CIU vector, hotplug, power islands), MMP timers + WDT (reboot works), 3 UARTs, GPIO (keys), 3 TWSI, 88PM822 (IRQ → SPI 4, ONKEY, RTC from the host clock, VBAT, SW power-down) + 88PM805, Zinitix BT532 touch (mouse, abs or rel), VX5B3D ack stub, 3 SDHCIs (eMMC index 0, microSD index 1 + CD GPIO 11), LCDC + DSI scanout with 60 Hz vsync, idle ChipIdea USB + PHY, thermal (80 °C), audio (TDMA + SSP), SD8777 Bluetooth function. Everything else is a read-back register file or an unimplemented-device catch-all.

Not emulated: GPU, VPU, camera, USB traffic, and the devices on bit-banged I2C (charger, MUIC, accelerometer, camera sensor). The accelerometer, GPS and the CM11 phone network reach Android through UART2 records instead (see the guest helpers).

## Bugs found
1. Kernel `prepare_page_table()` uses memblock region 0 (the no-map `obm@0`) as the first lowmem bank and clears the running kernel's PMDs. On hardware it probably survives only through stale TLB section entries. The fix (`patches/kernel-arm-mm-prepare_page_table-skip-nomap.patch`) skips no-map regions. The released TWRP kernel still has the bug.
2. QEMU sdhci ignored SDMA address writes at a buffer boundary, so SDMA transfers larger than the boundary stalled. Fixed in the QEMU patch.
3. U-Boot: the `generic-ehci` probe failure path ("EHCI fail to reset") corrupts the heap, and the next `malloc` aborts. Not fixed; the emulator avoids that path.

## Tests
`tools/selftest.sh`: zImage+DTB, boot.img, U-Boot→eMMC, TWRP (if `twrp.img` is present), and Wi-Fi firmware/scan/connect/DHCP/ping.

## Known quirks
- `sendkey` presses of ≤100 ms are sometimes lost behind the 30 ms gpio-keys debounce; use ≥300 ms when scripting.
- `-d guest_errors` shows GIC ICACTIVER / SCU power-status / L2C lockdown accesses from cpuidle and L2C setup. They are harmless.
- `-nic user` needs QEMU built with libslirp.
- The Wi-Fi device has no migration state, so quick boot (savevm/loadvm) doesn't restore it.
