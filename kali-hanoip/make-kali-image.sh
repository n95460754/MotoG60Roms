#!/bin/sh
# make-kali-image.sh: build kali.img, one ext4 image file with Kali (arm64) + XFCE desktop + SSH, small enough
# for a FAT32 SD card (< 4 GiB per file). Copy it to the card as  kali/kali.img ; the hanoip boot code
# (kali-hanoip/init, also used by the Kali Boot app) loop-mounts it when the card has no Kali ext4 partition.
#
# Runs on any x86-64 or arm64 Linux as root. On x86-64 it needs arm64 emulation: qemu-user-static with
# binfmt_misc (Debian/Ubuntu: apt install qemu-user-static).
#   sudo sh make-kali-image.sh [OUTPUT=kali.img]
set -eu
OUT=${1:-kali.img}
WORK=${WORK:-$(mktemp -d /tmp/kali-image.XXXXXX)}
ROOT=$WORK/root
MIRROR=https://kali.download/kali
ROOTFS=https://kali.download/nethunter-images/current/rootfs/kali-nethunter-rootfs-minimal-arm64.tar.xz
# Desktop on the phone screen (Xorg + touch through libinput) and, as a fallback, over VNC; SSH for the laptop.
# GPS: gpsd fed by an Android NMEA forwarder app over UDP; Bluetooth tools; Kali's top-10 tools except Metasploit
# (EXTRA_PACKAGES= to change them). The image must stay under 4 GiB for a FAT32 card: kali-tools-top10 makes the
# rootfs 5.3 GiB, of which metasploit-framework is 0.6 GiB and the mingw cross compilers it depends on 0.75 GiB.
PACKAGES="xfce4 xfce4-terminal xfce4-whiskermenu-plugin thunar mousepad xserver-xorg-core xserver-xorg-input-libinput
xserver-xorg-video-fbdev xinit x11-xserver-utils xinput dbus-x11 at-spi2-core tigervnc-standalone-server
openssh-server sudo kali-defaults kali-menu fonts-dejavu-core network-manager iw wireless-tools wpasupplicant
nano htop less gpsd gpsd-clients bluez bluez-tools usbutils pciutils net-tools iproute2 iputils-ping curl wget git
${EXTRA_PACKAGES:-aircrack-ng hydra john netexec nmap responder sqlmap wireshark}"

echo "== work dir $WORK"
mkdir -p "$ROOT"
[ -f "$WORK/rootfs.tar.xz" ] || curl -fL -o "$WORK/rootfs.tar.xz" "$ROOTFS"
tar -xJpf "$WORK/rootfs.tar.xz" -C "$ROOT" --strip-components=1 --numeric-owner

cleanup() {
    for m in dev/pts dev proc sys; do umount "$ROOT/$m" 2>/dev/null || true; done
}
trap cleanup EXIT
mount --bind /proc "$ROOT/proc"
mount --bind /sys "$ROOT/sys"
mount --bind /dev "$ROOT/dev"
mount --bind /dev/pts "$ROOT/dev/pts"
rm -f "$ROOT/etc/resolv.conf"
cat /etc/resolv.conf > "$ROOT/etc/resolv.conf"
echo "deb $MIRROR kali-rolling main contrib non-free non-free-firmware" > "$ROOT/etc/apt/sources.list"
printf '#!/bin/sh\nexit 101\n' > "$ROOT/usr/sbin/policy-rc.d"     # no services start inside the build chroot
chmod 755 "$ROOT/usr/sbin/policy-rc.d"

chroot "$ROOT" /usr/bin/env -i PATH=/usr/sbin:/usr/bin:/sbin:/bin DEBIAN_FRONTEND=noninteractive HOME=/root sh -eu -c "
apt-get update
apt-get install -y --no-install-recommends $(echo $PACKAGES)
apt-get purge -y locales-all 2>/dev/null || true     # 0.23 GiB; C.UTF-8 is built in
apt-get autoremove --purge -y
apt-get clean
rm -rf /var/lib/apt/lists/* /usr/share/doc/* /usr/share/man/*
id kali >/dev/null 2>&1 || useradd -m -s /bin/bash -G sudo kali
echo kali:kali | chpasswd
sed -i 's/^#\?PasswordAuthentication.*/PasswordAuthentication yes/' /etc/ssh/sshd_config
rm -f /etc/ssh/ssh_host_*            # made on the phone at first boot (ssh-keygen -A)
echo kali-hanoip > /etc/hostname
"
rm -f "$ROOT/usr/sbin/policy-rc.d"
cat > "$ROOT/etc/resolv.conf" <<EOF
nameserver 1.1.1.1
nameserver 8.8.8.8
EOF
# Phone notes, readable inside Kali.
cat > "$ROOT/root/README-hanoip.txt" <<'EOF'
Kali on the Moto G60 (hanoip), started by kali-hanoip (RAM boot or the Kali Boot app).
- Back to PixelOS: reboot-android
- SSH from the laptop: ssh kali@172.16.42.1 (password kali; change it: passwd)
- Internet over the USB cable: on the laptop share its connection to the 172.16.42.0/24 USB interface
  (NetworkManager: "Shared to other computers"), then here: ip route add default via 172.16.42.2
EOF
cleanup
trap - EXIT

USED=$(du -sm --apparent-size "$ROOT" | cut -f1)
SIZE=$(( USED * 125 / 100 + 300 ))
[ "$SIZE" -ge 3900 ] || SIZE=3900                   # free space for apt install on the phone
[ "$SIZE" -le 4000 ] || { echo "rootfs needs ${SIZE} MiB, more than a FAT32 file can hold (4095 MiB)"; exit 1; }
rm -f "$OUT"
mke2fs -q -t ext4 -L KALI -d "$ROOT" -b 4096 -O ^metadata_csum_seed "$OUT" "${SIZE}M"
echo "== $OUT: ${SIZE} MiB (rootfs ${USED} MiB). Copy it to the SD card as kali/kali.img"
