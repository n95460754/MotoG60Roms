#!/bin/bash
# U-Boot for the Moto G60, from pinned sources: sm7150-mainline's U-Boot, HakiOS's common changes (as the Pixel 4a port
# carries them), this phone's files. Writes only below WORK. Touches no phone.
#
#   uefi/u-boot/build.sh [hanoip|qemutest]      qemutest: the same hakios command on QEMU's virt machine (tests/)
#
# WORK: where sources and output go (default: out/ of this repository). CROSS_COMPILE: default aarch64-linux-gnu-
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd)
WORK=${WORK:-$HERE/../../out}
VARIANT=${1:-hanoip}
export CROSS_COMPILE=${CROSS_COMPILE:-aarch64-linux-gnu-}
UBOOT_URL=https://github.com/sm7150-mainline/u-boot
UBOOT_COMMIT=f8c04469e8284aa2f1691a30aa3b7dc59fa0b8cd
COMMON_URL=https://github.com/lopro104/hakios_device_google_sunfish
COMMON_COMMIT=6a6de55a0e0fc3019e83b21c87d38a55244b88a6
case $VARIANT in hanoip | qemutest) ;; *) echo "build.sh: hanoip or qemutest, not $VARIANT" >&2; exit 1 ;; esac
for t in "${CROSS_COMPILE}gcc" git bison flex xxd dtc; do
	command -v "$t" > /dev/null || { echo "build.sh: $t is not installed" >&2; exit 1; }
done
mkdir -p "$WORK"
WORK=$(cd "$WORK" && pwd)

fetch() { # URL COMMIT DIR
	[ -e "$3" ] && return
	rm -rf "$3.new"
	git init -q "$3.new"
	git -C "$3.new" fetch -q --depth 1 "$1" "$2"
	git -C "$3.new" checkout -q FETCH_HEAD
	mv "$3.new" "$3"
}
fetch "$COMMON_URL" "$COMMON_COMMIT" "$WORK/common"
UB=$WORK/u-boot
if [ ! -e "$UB" ]; then
	rm -rf "$UB.tree"
	fetch "$UBOOT_URL" "$UBOOT_COMMIT" "$UB.tree"
	C=$WORK/common/u-boot
	git -C "$UB.tree" apply --whitespace=nowarn "$C/common/hakios.patch" "$C/common/openssl-no-engine.patch"
	cp -r "$C/common/files/." "$UB.tree/"
	cp "$C/files/arch/arm/mach-snapdragon/"*.c "$UB.tree/arch/arm/mach-snapdragon/"
	git -C "$UB.tree" apply "$HERE/patches/hakios-ramdisk-v3.patch" "$HERE/patches/hakios-black-box.patch" "$HERE/test/qemu-prior-stage-fdt.patch"
	mv "$UB.tree" "$UB"
fi
cp -r "$HERE/files/." "$UB/"
cp "$HERE/test/hakios_qemutest_defconfig" "$UB/configs/"
make -C "$UB" -s O="$WORK/u-boot-$VARIANT" "hakios_${VARIANT}_defconfig"
make -C "$UB" -s O="$WORK/u-boot-$VARIANT" -j"$(nproc)"
ls -la "$WORK/u-boot-$VARIANT/u-boot.bin"
