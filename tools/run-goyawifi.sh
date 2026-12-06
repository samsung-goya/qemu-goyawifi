#!/bin/bash
# Launch the Samsung SM-T110 (goyawifi) QEMU machine.
#
#   run-goyawifi.sh --kernel zImage --dtb pxa986-samsung-goyawifi.dtb [--initrd rd.cpio.gz] [--append "..."]
#   run-goyawifi.sh --bootimg boot.img              # S-Boot emulation (kernel field = zImage+DTB[+FDT-tail initramfs])
#   run-goyawifi.sh --bios u-boot.bin               # or GOYAWIFI_EFI.fd, entered at 0x10008000
# common:
#   --emmc img   eMMC (SDH2)      --sd img   microSD (SDH0, card-detect GPIO 11)
#   --gui        GTK/SDL window (default: serial on this terminal, no display)
#   --vnc N      VNC display :N   --gdb      wait for gdb on :1234
#   --smp 1|2    CPUs (default 2)
#   --net        put the emulated Wi-Fi access point on QEMU user networking
#                (DHCP 10.0.2.15, gateway/host 10.0.2.2); needs QEMU with slirp
#   --netdev ARGS  any other backend for the AP, e.g. "tap,ifname=tap0"
#   --ssid NAME  SSID of the emulated open access point (default QEMU-WiFi)
#   --no-wifi    leave SDIO slot 1 empty
# Keys in the display: Home/F1 = Home, PgUp/F2 = Vol+, PgDn/F3 = Vol-, End/F4 = Power.
# The mouse drives the Zinitix touchscreen.  Ctrl-A x quits (serial on stdio).
QEMU=${QEMU:-qemu-system-arm}
args=(); disp=(-display none); smp=2; machine=goyawifi; ssid=
while [ $# -gt 0 ]; do
  case $1 in
    --kernel)  args+=(-kernel "$2"); shift;;
    --bootimg) args+=(-kernel "$2"); shift;;
    --dtb)     args+=(-dtb "$2"); shift;;
    --initrd)  args+=(-initrd "$2"); shift;;
    --append)  args+=(-append "$2"); shift;;
    --bios)    args+=(-bios "$2"); shift;;
    --emmc)    args+=(-drive "if=sd,index=0,format=raw,file=$2"); shift;;
    --sd)      args+=(-drive "if=sd,index=1,format=raw,file=$2"); shift;;
    --gui)     disp=();;
    --vnc)     disp=(-display "vnc=:$2"); shift;;
    --gdb)     args+=(-s -S);;
    --smp)     smp=$2; shift;;
    --net)     args+=(-nic user,model=mrvl-sd8777);;
    --netdev)  args+=(-netdev "$2,id=wifinet" -global mrvl-sd8777.netdev=wifinet); shift;;
    --ssid)    args+=(-global "mrvl-sd8777.ap-ssid=$2"); shift;;
    --no-wifi) machine+=",wifi=off";;
    --touch-no-invert-x) machine+=",touch-invert-x=off";;
    --touch-invert-y) machine+=",touch-invert-y=on";;
    --nomap-workaround-off) machine+=",nomap-workaround=off";;
    --) shift; args+=("$@"); break;;
    *) echo "unknown option $1" >&2; exit 1;;
  esac
  shift
done
exec $QEMU -M $machine -m 1G -smp $smp "${disp[@]}" -serial mon:stdio "${args[@]}"
