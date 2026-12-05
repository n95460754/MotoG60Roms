#!/usr/bin/env bash
# Download the official Kali arm64 rootfs and put it on the microSD card.
#
#   ./prepare-sdcard.sh /media/$USER/SDCARD [minimal|nano|full]
#
# The card must be FAT32 or ext4 (exFAT may not be readable by the stock kernel).
# "full" is > 4 GB unpacked -> needs the 6 GB RAM model, prefer minimal.
set -euo pipefail

SD=${1:?usage: $0 <mounted-sd-card-dir> [minimal|nano|full]}
FLAVOR=${2:-minimal}
BASE=https://kali.download/nethunter-images/current/rootfs
FILE=kali-nethunter-rootfs-$FLAVOR-arm64.tar.xz
CACHE=$(dirname "$0")/work/rootfs
mkdir -p "$CACHE"

if [ ! -s "$CACHE/$FILE" ]; then
	echo "==> downloading $FILE"
	curl -fL --progress-bar "$BASE/$FILE" -o "$CACHE/$FILE.part"
	mv "$CACHE/$FILE.part" "$CACHE/$FILE"
fi

echo "==> checking SHA256"
curl -fsSL "$BASE/SHA256SUMS" | grep " $FILE\$" > "$CACHE/$FILE.sha256"
(cd "$CACHE" && sha256sum -c "$FILE.sha256")

echo "==> copying to $SD/kali/kali-rootfs.tar.xz"
mkdir -p "$SD/kali"
cp "$CACHE/$FILE" "$SD/kali/kali-rootfs.tar.xz"
sync
echo "done. Eject the card and put it in the phone."
