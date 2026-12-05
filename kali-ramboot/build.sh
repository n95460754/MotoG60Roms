#!/usr/bin/env bash
# Build kali-ramboot.img for the Moto G60 (hanoip) from YOUR stock boot.img.
#
#   ./build.sh path/to/stock/boot.img
#
# Output: out/kali-ramboot.img  ->  fastboot boot out/kali-ramboot.img
# Runs on Linux / WSL. Needs: python3, curl, cpio, gzip, ar (binutils), xz, tar.
set -euo pipefail

HERE=$(cd "$(dirname "$0")" && pwd)
if [ $# -lt 1 ]; then
	echo "usage: $0 /path/to/stock/boot.img"
	echo "  (boot.img from the Moto G60 stock firmware zip — same version as on the phone)"
	exit 1
fi
if [ ! -f "$1" ]; then
	echo "ERROR: file not found: $1"
	echo "  Check the path. On a Bulgarian system Downloads is ~/Свалени, e.g.:"
	echo "  $0 ~/Свалени/boot.img"
	exit 1
fi
STOCK=$(readlink -f "$1")
trap 'echo; echo "ERROR: build failed at line $LINENO (see message above)"' ERR
WORK=$HERE/work
OUT=$HERE/out
TOOLS=$WORK/tools
mkdir -p "$WORK" "$OUT" "$TOOLS/gki"

for c in python3 curl cpio gzip ar xz tar; do
	command -v $c >/dev/null || { echo "missing tool: $c"; exit 1; }
done

GITILES=https://android.googlesource.com/platform/system/tools/mkbootimg/+/refs/heads/main
fetch_aosp() { # $1 = path in repo, $2 = dest
	[ -s "$2" ] || curl -fsSL "$GITILES/$1?format=TEXT" | base64 -d > "$2"
}

echo "==> AOSP mkbootimg / unpack_bootimg"
fetch_aosp mkbootimg.py                    "$TOOLS/mkbootimg.py"
fetch_aosp unpack_bootimg.py               "$TOOLS/unpack_bootimg.py"
fetch_aosp gki/generate_gki_certificate.py "$TOOLS/gki/generate_gki_certificate.py"
touch "$TOOLS/gki/__init__.py"

echo "==> static busybox (arm64, Debian)"
BB=$WORK/busybox
if [ ! -s "$BB" ]; then
	rm -rf "$WORK/bbdeb" && mkdir -p "$WORK/bbdeb"
	# download the index to a file first (an early-exiting reader in a pipe
	# makes curl fail with error 23 under `set -o pipefail`)
	curl -fsSL https://deb.debian.org/debian/dists/stable/main/binary-arm64/Packages.gz \
		-o "$WORK/bbdeb/Packages.gz"
	DEB_PATH=$(gzip -dc "$WORK/bbdeb/Packages.gz" \
		| awk '/^Package: /{f=($2=="busybox-static")} f&&/^Filename:/{p=$2} END{print p}')
	[ -n "$DEB_PATH" ] || { echo "busybox-static not found in Debian index"; exit 1; }
	curl -fsSL "https://deb.debian.org/debian/$DEB_PATH" -o "$WORK/bbdeb/bb.deb"
	(cd "$WORK/bbdeb" && ar x bb.deb && tar -xf data.tar.* ./usr/bin/busybox)
	cp "$WORK/bbdeb/usr/bin/busybox" "$BB"
fi
file "$BB" 2>/dev/null | grep -q aarch64 || echo "   (warning: could not confirm busybox is aarch64)"

echo "==> unpacking stock boot.img"
rm -rf "$WORK/stock" && mkdir -p "$WORK/stock"
python3 "$TOOLS/unpack_bootimg.py" --boot_img "$STOCK" --out "$WORK/stock" > "$WORK/stock/info.txt"
python3 "$TOOLS/unpack_bootimg.py" --boot_img "$STOCK" --out "$WORK/stock" \
	--format=mkbootimg -0 > "$WORK/stock/args.bin"
cat "$WORK/stock/info.txt"
[ -s "$WORK/stock/kernel" ] || { echo "no kernel in boot.img?!"; exit 1; }

echo "==> building initramfs"
RD=$WORK/ramdisk
rm -rf "$RD" && mkdir -p "$RD"/{bin,sbin,etc,proc,sys,dev,tmp,run,sd,ram,newroot,overlay}
cp -a "$HERE/initramfs/." "$RD/"
install -m 0755 "$BB" "$RD/bin/busybox"
chmod 0755 "$RD/init" "$RD/overlay/usr/local/sbin/g60-setup"
mkdir -p "$RD/overlay/usr/local/bin"
# console node so the kernel can open it before devtmpfs is mounted
command -v fakeroot >/dev/null && FR=fakeroot || FR=""
# Use the SAME compression as the stock ramdisk: the kernel may only be able
# to unpack that one (Android 12+ ROMs usually use lz4 legacy, not gzip).
MAGIC=$(head -c4 "$WORK/stock/ramdisk" | od -An -tx1 | tr -d ' \n')
case "$MAGIC" in
	02214c18)  COMP="lz4 -l -12 -c"; CNAME=lz4-legacy
	           command -v lz4 >/dev/null || { echo "missing tool: lz4  (sudo apt install lz4)"; exit 1; } ;;
	1f8b*)     COMP="gzip -9 -c"; CNAME=gzip ;;
	fd377a58*) COMP="xz --check=crc32 -c"; CNAME=xz ;;
	*)         COMP="gzip -9 -c"; CNAME="gzip (unknown stock magic $MAGIC)" ;;
esac
echo "   stock ramdisk compression: $CNAME"
(cd "$RD" && $FR sh -c 'mknod -m 600 dev/console c 5 1 2>/dev/null; find . | cpio -o -H newc --quiet -R 0:0' \
	| $COMP > "$WORK/ramdisk.img")
echo "   initramfs: $(du -h "$WORK/ramdisk.img" | cut -f1)"

echo "==> repacking boot image"
# Reuse every argument of the stock image (header version, cmdline, offsets,
# os_version, ...) but swap in our ramdisk.
mapfile -d '' ARGS < "$WORK/stock/args.bin"
NEW=()
skip=0
for a in "${ARGS[@]}"; do
	if [ $skip = 1 ]; then skip=0; continue; fi
	if [ "$a" = --ramdisk ]; then skip=1; continue; fi
	# optional: KERNEL=/path/to/Image ./build.sh boot.img  -> swap the kernel
	if [ "$a" = --kernel ] && [ -n "${KERNEL:-}" ]; then skip=1; NEW+=(--kernel "$(readlink -f "$KERNEL")"); continue; fi
	NEW+=("$a")
done
python3 "$TOOLS/mkbootimg.py" "${NEW[@]}" \
	--ramdisk "$WORK/ramdisk.img" \
	--output "$OUT/kali-ramboot.img"

ls -lh "$OUT/kali-ramboot.img"
cat <<EOF

DONE ->  $OUT/kali-ramboot.img

  1. Put the rootfs on the microSD card:   ./prepare-sdcard.sh /media/<your-sd>
  2. Phone in fastboot (Power + Vol-Down), USB to the PC
  3. fastboot boot $OUT/kali-ramboot.img
  4. ssh root@172.16.42.1     (password from initramfs/etc/g60.conf)

Debug if SSH does not come: telnet 172.16.42.1  (initramfs shell)
EOF
