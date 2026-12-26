#!/bin/sh
# The files the 3D core (Adreno 618) of a Moto G60 needs from the phone's own Android, copied to a folder on this computer:
#
#   a618_gmu.bin   the program of the small processor that powers the 3D core
#   a630_sqe.fw    the 3D core's microcode
#   a615_zap.*     the signed image that lets it out of secure mode. The phone checks the signature: another phone's may fail
#
#   tools/collect-gpu-files.sh OUT              from the phone, in Android, over adb
#   tools/collect-gpu-files.sh OUT --vendor DIR from an unpacked vendor image (DIR has firmware/; files of the modem image, if
#                                               a615_zap is in that one, go in DIR/firmware_mnt)
#
# It only reads: nothing is written to the phone, no root is asked for, nothing is restarted. What cannot be read, or is not
# what the driver takes, is named at the end. The files are Qualcomm's and Motorola's: keep them, do not upload them.
set -eu
[ $# -ge 1 ] || { sed -n '2,13p' "$0"; exit 2; }
out=$1; vendor=
if [ "${2:-}" = --vendor ]; then vendor=${3:?--vendor DIR}; [ -d "$vendor/firmware" ] || { echo "$vendor has no firmware" >&2; exit 1; }; fi
[ ! -e "$out" ] || { echo "$out is there already: give a new folder" >&2; exit 1; }
command -v python3 >/dev/null || { echo "python3 is needed to check the files" >&2; exit 1; }
if [ -z "$vendor" ]; then
	command -v adb >/dev/null && [ "$(adb get-state 2>/dev/null || true)" = device ] ||
		{ echo "no phone over adb: boot it into Android with USB debugging on, or use --vendor DIR" >&2; exit 1; }
	product=$(adb shell getprop ro.product.device | tr -d '\r')
	[ "$product" = hanoip ] || { echo "this phone says it is \"$product\", not hanoip: stopped" >&2; exit 1; }
fi
fetch() {       # NAME PLACE...: from the first place under /vendor that has it; says which
	name=$1; shift
	for place in "$@"; do
		if [ -n "$vendor" ]; then cp "$vendor/$place/$name" "$out/fw/$name" 2>/dev/null || true
		else adb pull "/vendor/$place/$name" "$out/fw/$name" >/dev/null 2>&1 || true; fi
		[ ! -s "$out/fw/$name" ] || { found=$place; return 0; }
		rm -f "$out/fw/$name"
	done
	return 1
}
mkdir -p "$out/fw"
fetch a618_gmu.bin firmware firmware_mnt/image || true
fetch a630_sqe.fw firmware firmware_mnt/image || true
# the parts from the place the list came from: two builds' parts do not fit together
if fetch a615_zap.mdt firmware firmware_mnt/image; then
	for n in 00 01 02 03 04 05 06 07 08 09 10 11 12 13 14 15; do fetch a615_zap.b$n "$found" || true; done
fi
# what the driver (adreno_a618.c) refuses is better found here than on the phone
python3 -I - "$out/fw" <<'PY'
import os, struct, sys
wrong = []
def read(name):
    try:
        return open(os.path.join(sys.argv[1], name), 'rb').read()
    except OSError:
        wrong.append(name + ' is missing')
gmu = read('a618_gmu.bin')
if gmu is not None and (len(gmu) > 0x8000 or len(gmu) % 4):
    wrong.append(f'a618_gmu.bin: {len(gmu)} bytes, not whole words up to 32768')
sqe = read('a630_sqe.fw')
if sqe is not None and (len(sqe) < 8 or len(sqe) % 4):
    wrong.append(f'a630_sqe.fw: {len(sqe)} bytes, not whole words')
mdt = read('a615_zap.mdt')
if mdt is not None:
    count = struct.unpack_from('<H', mdt, 44)[0] if len(mdt) >= 52 else 0
    if mdt[:5] != b'\x7fELF\x01' or not 2 <= count <= 16 or len(mdt) < 52 + 32 * count:
        wrong.append('a615_zap.mdt is not the list of an image')
    else:
        low, high = 1 << 32, 0
        for n in range(count):
            kind, _, _, at, size, memory, flags, _ = struct.unpack_from('<8I', mdt, 52 + 32 * n)
            if kind != 1 or flags >> 24 & 7 == 2 or not memory:
                continue
            low, high = min(low, at), max(high, at + memory + 0xfff & ~0xfff)
            if size:
                part = read(f'a615_zap.b{n:02d}')
                if part is not None and len(part) < size:
                    wrong.append(f'a615_zap.b{n:02d} is cut short')
        if not 0 < high - low <= 0x2000:
            wrong.append('a615_zap does not fit the 8 KiB the phone keeps for it')
if wrong:
    sys.exit('NOT COMPLETE: ' + '; '.join(wrong))
PY
echo "complete: $out/fw goes to /hakios/fw in the image"
