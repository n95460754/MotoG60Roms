#!/bin/bash
# The image for the first runs on the phone, written to a file; it starts nothing and touches no phone.
#
#   tools/make_image.sh HAKIOS_TREE KERNEL U-BOOT.bin OUT_DIR
#
# HAKIOS_TREE: hakios-xnu-kernel with this board added (tools/device.py add) and its loader built; KERNEL: built from it.
# Writes stage0.img (U-Boot alone: no kernel in it) and stage2.img (loader + kernel + the test root of HakiOS's
# tools/qemu-root.sh: no Apple file), and stage2.hkub.
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd)
HK=${1:?HakiOS tree} KERNEL=${2:?kernel} UBOOT=${3:?u-boot.bin} OUT=${4:?output directory}
mkdir -p "$OUT"
# phone_first's switches, one core, no access to the storage from the kernel, the virtual timer on interrupt 19
ARGS="-v cpus=1 rd=md0 vtimer_intid=19 console_screen=1 gpu=0 metal=0 wifi=0 cpufreq=0 ddr=0 adsp=0 sound=0 cam=0 haptic=0"
ARGS+=" sensors=0 backlight=0 touchscreen=0 buttons=0 battery=0 bt=0 ufs_native=0 ufs_write=0"
"$HK/tools/qemu-root.sh" "$OUT/root.img"
python3 "$HK/arch/arm64/boot/mkpayload.py" -o "$OUT/payload.bin" kernel="$KERNEL" ramdisk="$OUT/root.img" "--cmdline=$ARGS"
python3 "$HERE/mkbootimg_v3.py" -u "$UBOOT" -o "$OUT/stage0.img"
python3 "$HERE/mkbootimg_v3.py" -u "$UBOOT" -l "$HK/arch/arm64/boot/loader.efi" -p "$OUT/payload.bin" -o "$OUT/stage2.img" -c "$OUT/stage2.hkub"
(cd "$OUT" && sha256sum stage0.img stage2.img stage2.hkub | tee SHA256SUMS)
