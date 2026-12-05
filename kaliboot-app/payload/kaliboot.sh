#!/system/bin/sh
# Kali Boot app back end, run as root through Magisk's su:  sh kaliboot.sh COMMAND FILES_DIR
#   status       slot, switch installed or not, Kali on the SD card or not
#   install      back up the current boot partition, add the switch (magiskboot), write it, verify
#   reboot-kali  set the one-time flag and restart into Kali
#   uninstall    write the backup back
CMD=$1
FILES=$2
D=/data/adb/kaliboot
MB=/data/adb/magisk/magiskboot
SLOT=$(getprop ro.boot.slot_suffix)
BOOT=/dev/block/by-name/boot$SLOT
BACKUP=$D/boot-backup$SLOT.img

say() { echo "$*"; }
fail() { echo "ERROR: $*"; exit 1; }

switch_installed() {
    mkdir -p $D/probe && cd $D/probe || return 1
    dd if=$BOOT of=probe.img bs=4M 2>/dev/null
    $MB unpack probe.img >/dev/null 2>&1
    $MB cpio ramdisk.cpio "exists kali/kali-init" >/dev/null 2>&1
    r=$?
    cd /; rm -rf $D/probe
    return $r
}

kali_on_sd() {
    for img in /mnt/media_rw/*/kali/kali.img; do
        [ -f "$img" ] && { echo "image $img"; return 0; }
    done
    for p in /dev/block/mmcblk0p*; do
        [ -b "$p" ] || continue
        if blkid "$p" 2>/dev/null | grep -q 'TYPE="ext4"'; then
            mkdir -p $D/sdprobe
            found=
            if mount -t ext4 -o ro "$p" $D/sdprobe 2>/dev/null; then
                grep -qi kali $D/sdprobe/etc/os-release 2>/dev/null && found=$p
                umount $D/sdprobe
                [ -n "$found" ] && { echo "partition $found"; return 0; }
            fi
        fi
    done
    return 1
}

mkdir -p $D
[ -x $MB ] || fail "Magisk's magiskboot not found ($MB): is Magisk installed?"
[ -b $BOOT ] || fail "boot partition $BOOT not found"

case "$CMD" in
status)
    say "slot: ${SLOT:-none}  boot: $BOOT"
    if switch_installed; then say "switch: INSTALLED"; else say "switch: not installed"; fi
    [ -f $BACKUP ] && say "backup: $BACKUP"
    if where=$(kali_on_sd); then say "Kali on SD card: $where"; else say "Kali on SD card: NOT FOUND (kali/kali.img or an ext4 partition)"; fi
    ;;
install)
    [ -n "$FILES" ] && [ -f "$FILES/switch-init" ] || fail "app files missing"
    switch_installed && { say "switch already installed"; exit 0; }
    rm -rf $D/work && mkdir -p $D/work && cd $D/work || fail "work dir"
    dd if=$BOOT of=current.img bs=4M 2>/dev/null || fail "reading $BOOT"
    [ -f $BACKUP ] || cp current.img $BACKUP || fail "backup"
    say "backup of the current boot image: $BACKUP"
    $MB unpack current.img || fail "magiskboot unpack"
    [ -f ramdisk.cpio ] || fail "no ramdisk in the boot image"
    for f in switch-init kali-init kali-shell sd-usb kali-desktop keystate busybox; do cp "$FILES/$f" . || fail "copy $f"; done
    $MB cpio ramdisk.cpio \
        "mv init init.kaliboot-next" \
        "add 0750 init switch-init" \
        "mkdir 0755 kali" \
        "add 0755 kali/busybox busybox" \
        "add 0755 kali/kali-init kali-init" \
        "add 0755 kali/kali-shell kali-shell" \
        "add 0755 kali/sd-usb sd-usb" \
        "add 0755 kali/kali-desktop kali-desktop" \
        "add 0755 kali/keystate keystate" || fail "magiskboot cpio"
    $MB repack current.img new-boot.img || fail "magiskboot repack"
    size=$(stat -c %s new-boot.img); part=$(blockdev --getsize64 $BOOT)
    [ "$size" -le "$part" ] || fail "new image ($size bytes) larger than the partition ($part)"
    dd if=new-boot.img of=$BOOT bs=4M 2>/dev/null || fail "writing $BOOT (restore: dd if=$BACKUP of=$BOOT)"
    sync
    dd if=$BOOT of=check.img bs=4M count=$(( (size + 4194303) / 4194304 )) 2>/dev/null
    cmp -n "$size" new-boot.img check.img || { dd if=$BACKUP of=$BOOT bs=4M; sync; fail "verify failed, backup written back"; }
    cd /; rm -rf $D/work
    say "switch installed in $BOOT"
    ;;
reboot-kali)
    switch_installed || fail "install the switch first"
    where=$(kali_on_sd) || fail "no Kali on the SD card (kali/kali.img or an ext4 partition with Kali)"
    say "Kali: $where"
    mkdir -p /metadata/kaliboot && touch /metadata/kaliboot/next || fail "cannot write /metadata/kaliboot/next"
    sync
    say "rebooting into Kali..."
    sleep 1
    /system/bin/svc power reboot 2>/dev/null || reboot
    ;;
uninstall)
    [ -f $BACKUP ] || fail "no backup at $BACKUP"
    dd if=$BACKUP of=$BOOT bs=4M 2>/dev/null || fail "writing the backup"
    sync
    rm -f /metadata/kaliboot/next
    say "original boot image written back to $BOOT"
    ;;
desktop-start)
    # Kali from the SD card while PixelOS runs: PixelOS keeps the screen, touch, Wi-Fi and sound; Kali's XFCE
    # desktop runs in a VNC server on 127.0.0.1:5901 (local only, no password) and a VNC app shows it full screen.
    K=/data/local/kali-sd
    if grep -q " $K " /proc/mounts && pgrep -f "Xtigervnc :1" >/dev/null; then say "Kali desktop already running"; exit 0; fi
    where=$(kali_on_sd) || fail "no Kali on the SD card (kali/kali.img or an ext4 partition with Kali)"
    say "Kali: $where"
    mkdir -p $K
    if ! grep -q " $K " /proc/mounts; then
        case "$where" in
            image*) mount -t ext4 -o loop,rw,noatime "${where#image }" $K || fail "cannot mount ${where#image }" ;;
            partition*) mount -t ext4 -o rw,noatime "${where#partition }" $K || fail "cannot mount ${where#partition }" ;;
        esac
    fi
    for d in proc sys dev dev/pts run tmp media/sdcard; do mkdir -p $K/$d; done
    grep -q " $K/proc " /proc/mounts || mount -t proc proc $K/proc
    grep -q " $K/sys " /proc/mounts || mount -t sysfs sysfs $K/sys
    grep -q " $K/dev " /proc/mounts || mount -o bind /dev $K/dev
    grep -q " $K/dev/pts " /proc/mounts || mount -t devpts -o gid=5,mode=620,newinstance,ptmxmode=0666 devpts $K/dev/pts
    grep -q " $K/run " /proc/mounts || mount -t tmpfs -o mode=0755 run $K/run
    grep -q " $K/tmp " /proc/mounts || mount -t tmpfs -o mode=1777 tmp $K/tmp
    mkdir -p $K/dev/shm && { grep -q " $K/dev/shm " /proc/mounts || mount -t tmpfs -o mode=1777 shm $K/dev/shm; }
    # The SD card's Android storage (DCIM, Download...) inside Kali, as in the native boot.
    sd=$(ls -d /mnt/media_rw/*/ 2>/dev/null | head -n1)
    [ -n "$sd" ] && { grep -q " $K/media/sdcard " /proc/mounts || mount -o bind "$sd" $K/media/sdcard; }
    printf 'nameserver 1.1.1.1\nnameserver 8.8.8.8\n' > $K/etc/resolv.conf
    # vncserver needs the host name to resolve (it refuses to start otherwise; found in an emulated test).
    printf '127.0.0.1 localhost\n127.0.1.1 %s\n::1 localhost ip6-localhost\n' "$(hostname)" > $K/etc/hosts
    # Android's network: allow Kali's processes to use sockets (Android restricts them to group inet, 3003).
    chroot $K /usr/bin/env -i PATH=/usr/sbin:/usr/bin:/sbin:/bin sh -c '
        getent group aid_inet >/dev/null || groupadd -g 3003 aid_inet
        usermod -aG aid_inet kali; usermod -aG aid_inet root 2>/dev/null
        mkdir -p /run/dbus; [ -S /run/dbus/system_bus_socket ] || dbus-daemon --system --fork
        # GPS: an Android NMEA forwarder app (e.g. "GPSd Forwarder") sends the phone GPS to UDP 127.0.0.1:6000.
        if command -v gpsd >/dev/null && ! pgrep -x gpsd >/dev/null; then gpsd -n -G udp://127.0.0.1:6000; fi
        su - kali -c "mkdir -p ~/.vnc; vncserver -kill :1 >/dev/null 2>&1; rm -f /tmp/.X1-lock /tmp/.X11-unix/X1;
            vncserver :1 -geometry 1080x2340 -dpi 300 -localhost yes -SecurityTypes None --I-KNOW-THIS-IS-INSECURE \
            -xstartup /usr/bin/startxfce4"
    ' || fail "VNC desktop did not start (see Kali's ~/.vnc/*.log)"
    say "Kali desktop running: vnc://127.0.0.1:5901"
    ;;
desktop-stop)
    K=/data/local/kali-sd
    if grep -q " $K " /proc/mounts; then
        chroot $K /usr/bin/env -i PATH=/usr/sbin:/usr/bin:/sbin:/bin su - kali -c "vncserver -kill :1" 2>/dev/null
        for p in $(ls /proc | grep -E '^[0-9]+$'); do
            [ "$(readlink /proc/$p/root 2>/dev/null)" = "$K" ] && kill "$p" 2>/dev/null
        done
        sleep 2
        for m in media/sdcard dev/shm dev/pts dev tmp run sys proc ""; do umount "$K/$m" 2>/dev/null || umount -l "$K/$m" 2>/dev/null; done
    fi
    say "Kali desktop stopped"
    ;;
*)
    fail "unknown command $CMD"
    ;;
esac
