# Kali Boot (Android app, Magisk root)

A button in PixelOS that **reboots the Moto G60 (hanoip) into Kali Linux from the SD card**; rebooting from Kali
returns to PixelOS. The PixelOS kernel and its drivers stay in use (no Android user space runs while Kali does).

| Button | What runs (as root, `payload/kaliboot.sh`) |
|---|---|
| Install boot switch | back up the current boot partition to `/data/adb/kaliboot/boot-backup<slot>.img`; with Magisk's `magiskboot`: `mv init init.kaliboot-next`, add `init` = `switch-init` and `/kali/{busybox,kali-init,kali-shell,sd-usb}`; repack, write, read back and compare (on mismatch the backup is written back) |
| Reboot to Kali Linux | check a Kali is on the SD card (`kali/kali.img` or an ext4 partition), create `/metadata/kaliboot/next`, reboot |
| Kali desktop on this screen | Kali from the SD card **while PixelOS runs** (chroot): XFCE in TigerVNC on 127.0.0.1:5901 (local only, no password), opened full screen with touch in a VNC app (AVNC from F-Droid, `vnc://` link). PixelOS keeps screen, touch, Wi-Fi, sound. Tested in an emulated copy of kali.img: Xtigervnc, xfce4-session, xfwm4, panel, desktop up, port 5901 open |
| Stop Kali desktop | stop VNC and every process in the chroot, unmount |
| Status | slot, switch installed or not, backup, Kali found or not |
| Uninstall | write the backup back |

`switch-init` (PID 1): finds the `metadata` partition by GPT name, and if the flag is there **deletes it first**,
then starts `kali-init` (= `kali-hanoip/init`: USB network 172.16.42.1, Kali chroot, SSH). Otherwise it puts the
original init (magiskinit) back at `/init` and runs it, as magiskinit expects (it copies `/init` for its second
stage). A Kali boot that fails therefore never repeats: the next restart is PixelOS. Tested off-device with arm64
emulation: normal path, flag path, flag cleared.

## Dual boot

| Start | System |
|---|---|
| normal power-on | PixelOS (Magisk) |
| **hold Volume Up while the phone starts** (after the Motorola logo appears) | Kali, natively from the SD card |
| app: Reboot to Kali Linux | Kali, natively (one-time flag) |
| app: Kali desktop on this screen | Kali inside PixelOS (VNC, touch, Wi-Fi, Bluetooth peripherals, GPS through gpsd) |
| in Kali: `reboot-android`, or restart | PixelOS |

The key is read by `payload/keystate.c`, a freestanding arm64 helper (EVIOCGKEY: a key already held before the
driver probed produces no event, so BusyBox alone cannot see it). It is only asked when there is no flag; with
no key held, PixelOS starts after up to about one second.

Remove the switch (Uninstall) before updating Magisk or PixelOS; install it again afterwards.

## Build

```
SDK=<dir with build-tools/<ver>/ and platforms/android-35/android.jar> BUSYBOX=<static arm64 busybox> sh build.sh
```
