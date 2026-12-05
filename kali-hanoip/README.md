# Kali on the Moto G60 (hanoip), booted into RAM

`fastboot boot kali-hanoip-boot.img` starts **PixelOS's own kernel** (the build installed on the phone) with a
small ramdisk instead of Android. The ramdisk mounts the **Kali root filesystem on the SD card** and gives a Kali
shell over the USB cable. Nothing is flashed; restart the phone to get PixelOS back.

## Why a chroot and not Kali's own init

The PixelOS 17 kernel for hanoip (4.14.357 "Cybertron", build 20261125) has no `DEVTMPFS`, `FHANDLE` or
`AUTOFS`, which systemd requires, and is older than what current systemd supports. No `FRAMEBUFFER_CONSOLE`
either. Everything else Kali needs is built in (ext4, SD card `sdhci-msm`, USB gadget NCM/ACM, namespaces,
seccomp, IPv6), and so are the phone's drivers: touch (Ilitek), Wi-Fi (`icnss`/`wlan_hdd`), display
(`msm_drm`), buttons (`qpnp-pon`). Kali therefore runs as a chroot, like NetHunter, but with no Android.

## Build

```
tools/ota-extract-remote.py <PixelOS OTA zip URL> img boot          # boot.img of the installed build
kali-hanoip/build.py --boot img/boot.img --busybox <static arm64 busybox> -o kali-hanoip-boot.img
```
Static busybox: Debian `busybox-static` (arm64), `usr/bin/busybox`. The boot image must come from the same
PixelOS build as the phone: the bootloader adds the phone's own `vendor_boot` (dtb, command line).

## Preparing the SD card (no card reader needed)

The card needs an **ext4 partition** with Kali's arm64 root filesystem (FAT32/exFAT cannot hold Linux files,
and an image file on FAT32 is limited to 4 GiB). Android's FAT32 partition can stay, shrunk.

1. Boot this image, `telnet 172.16.42.1`, run `sd-usb`: the whole SD card appears on the laptop as a USB drive
   (`lsblk`; about 125 GB on the hanoip tested). Telnet reconnects after a few seconds.
2. Back up what you need from the card's FAT32 partition.
3. GParted on the laptop: shrink the FAT32 partition, create an **ext4** partition (label `KALI`, 16 GB or more)
   in the freed space, apply.
4. Kali's NetHunter arm64 rootfs (XFCE, KeX, SSH, user `kali`):
   ```
   wget https://kali.download/nethunter-images/current/rootfs/kali-nethunter-rootfs-full-arm64.tar.xz
   sudo mount /dev/sdX2 /mnt          # the new ext4 partition
   sudo tar -xJpf kali-nethunter-rootfs-full-arm64.tar.xz -C /mnt --strip-components=1 --numeric-owner
   sync && sudo umount /mnt
   ```
5. In telnet: `sd-usb off`, then restart the phone and boot this image again.

## Use

1. SD card: an ext4 partition with a Kali arm64 root filesystem (`/etc/os-release` says Kali).
2. `fastboot boot kali-hanoip-boot.img`. The screen keeps the boot logo (no console on screen yet).
3. On the laptop a new USB network interface appears and gets 172.16.42.2 by DHCP. Then:
   * `ssh kali@172.16.42.1` (Kali's own sshd, password of the Kali image, usually `kali`), or
   * `telnet 172.16.42.1`: root shell inside Kali, no password (reachable only over the USB cable), or
   * serial console: `/dev/ttyACM0` (`screen /dev/ttyACM0 115200`).
4. Boot log: `cat /run/kali-boot.log` in the ramdisk, `dmesg | grep kali-hanoip`.

## Not yet

Screen output and touch for Kali (X11 on `msm_drm`), Wi-Fi (needs the modem/WCN firmware path from the phone's
partitions and Qualcomm user-space services), audio.
