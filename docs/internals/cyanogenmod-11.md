# Stock boot chain and CyanogenMod 11 (kernel 3.4)

The real S-Boot 4.0 from a tablet's dumps runs (PIT, j4fs PARAM, `boot_image.jpg`) and boots CM11 (cm-11-20211101-UNOFFICIAL-goyawifi, kernel 3.4.5) to the Trebuchet home screen in portrait, with working touch, sleep (suspend to RAM) and wake on the power key. TWRP 4.19 boots with `boot-chain=fake`.

Machine options: `boot-chain=sboot|fake|obm|off`, `power-on=key|recovery|download|charger`, `portrait=on|off` (LCD rotated 90° clockwise; touch maps 1:1 to the BT532's 600x1024 frame), `cursor=on|off`, `accel=x,y,z` (m/s², settable at run time via QMP `qom-set /machine accel`), `gps=lat,lon[,alt[,speed[,bearing]]]`, `modem` (write-only, CM11 phone network).

### What the 3.4 kernel / S-Boot needed (all in the patch)
- Legacy PXA988 ICU alongside the GIC (S-Boot uses it); SDHCI Auto CMD23; OBM hand-off state (VBAR 0xd1018400, IRQ SP, eMMC preinit, DDR info block at 0xe2000 with ddr_mode=1); simulated power-key press after reset.
- Timer CCR clock select; APMU FC request bits auto-clear; AXI/CP FC; MPMU DVC handshake; chip ID 0x00a0c926; **MPMU_POSR PLL lock bits** (else `clk_pll3_vco_enable` BUGs on the first cpufreq change before suspend).
- **CPU1 power-down on WFI:** when CORE1_IDLE_CFG gets POWER_DOWN set (with the GIC masks still clear, which is how 3.4 orders its writes; the 4.19 port writes them together and expects WFI to return), the halted CPU1 is reset to the CIU warm vector and stays halted until an IPI. Without it hotplug-in panics "core reset should never get here".
- **eMMC sleep:** QEMU's sd.c ignored CMD5 (awake) in sleep state and `sd_mode()` asserted on sleep/bus-test states, killing QEMU on resume. Fixed.
- PDMA stub reports DCSR STOPSTATE when RUN is clear (pxa serial `stop_dma` BUG). The fake chain drops `uart_dma` and adds `no_console_suspend`; the S-Boot copy loaded into RAM has " uart_dma " blanked out too (UART2 carries the host keyboard).
- Zinitix: checksum reg 0x012c = 0x55aa, and a periodic empty event at reg 0x00f1's interval (else the driver's 3 s ESD timer power-cycles the touch chip forever). Touch events are queued (32) and released 5 ms after CLEAR_INT_STATUS.
- LCD: scan out while DUMB_CTRL is on and a frame address is set, because the vendor fb driver only re-enables GRA DMA on the next page flip after resume and single-buffered Android never flips.
- Charger smb327 is on bit-banged I2C: harmless error spam.

### Fixes applied to the ROM (installer step `emufix`, also `goyatab.py fix`)
- **No GPU:** gralloc.mrvl + MRVL EGL disabled, the software renderer exposed as libGLES_emu, `ro.kernel.qemu=0` + `ro.kernel.qemu.gles=0`, gralloc.default patched single-buffered, and `galcore.ko` renamed (its suspend waits forever for the absent GPU → DPM watchdog panic).
- **Colours:** `goya-fbfix` (init.d 05) sets fb0 to BGRA and clears DMA_CTRL0 bit 12 via /dev/mem (gralloc.default hardcodes RGBX while pxa168fb stays RGBA with SWAPRB).
- **Keyboard:** QEMU sends non-button keys over UART2 (0xd4018000; 3.4 ttyS2, 4.19 ttyS1) as `{0xa5, code, down<<7|code>>8}`; `goya-input` (init.d 06) makes a uinput keyboard. TWRP gets it via `patch_twrp()` (ramdisk rebuilt in Python: goya-input + service in init.recovery.pxa988.rc).
- **Sensors:** CM11's sensors.mrvl.so wants an "mpu6k_input" device the kernel never creates (broken on real HW too). Replaced by a freestanding HAL reading the uinput device "goyawifi-emulator-sensors" that goya-input builds from `{0xa6, axis, int16 cm/s²}` records (QEMU resends every second).
- **Partitions:** a fresh image's EFS/CACHE/SYSTEM/USER are blank; installer step `blank` formats empty ones as ext4 (run automatically by `new`).
- **Wi-Fi:** CM11 never loads sd8xxx, lacks `mrvl/sd8777_uapsta.bin`, and its wpa_supplicant was built with only the test driver (no nl80211). Fix: init.d 07 powers rfkill, insmods sd8xxx (`drv_mode=1 sta_name=wlan cfg80211_wext=0xc fw_name=mrvl/sd8777_uapsta.bin`), then `goya-wlancmd wlan0 "MRVL_CMDscancfg 0 0 0 0 0 0"` turns off the driver's extended scan; a static wpa_supplicant_8 (cm-11.0, nl80211, libnl 3.2.25, internal TLS) replaces the stock one; android.hardware.wifi.direct.xml disabled so Android starts plain wpa_supplicant.
- Audio, Bluetooth: see [audio-bluetooth.md](audio-bluetooth.md). GPS and the phone network: see [lineageos-14.1-gps-cellular.md](lineageos-14.1-gps-cellular.md).

Gotchas: mke2fs needs `-b 4096` when given a block count; update-binary must get `</dev/null`; fsck images on the host after unclean shutdowns. Loading sd8xxx immediately after the rfkill write can fail and later crash; wait for the SDIO card.

### Not working
- S-Boot ignores the emulated recovery/download key combos; recovery works via the PARAM boot-mode flag, and the GUI starts TWRP with `boot-chain=fake`.
- TWRP 4.19 via the real S-Boot crashes early (the appended DTB doesn't get the OBM no-map workaround on that path).
- Download (Odin) screen, charger/LPM, OBM BootROM mode untested.
