#!/bin/sh
# The files the sensors, the microphone and the sound of a Moto G60 need from its own Android, copied to a folder on this
# computer. The sensors hang on the audio DSP (ADSP), which reads its settings through HakiOS's file server (hakios-fastrpc).
#
#   tools/collect-sensor-files.sh OUT              from the phone, in Android, over adb
#   tools/collect-sensor-files.sh OUT --vendor DIR from an unpacked vendor image (DIR has etc/sensors); soc0/ then comes over
#                                                  adb if a phone is there, and is missing otherwise
#
# It only reads: nothing is written to the phone, no root is asked for, nothing is restarted. What Android does not let it
# read is named at the end. The files are Motorola's and Qualcomm's: keep them, do not upload them.
set -eu
[ $# -ge 1 ] || { sed -n '2,12p' "$0"; exit 2; }
out=$1; vendor=
if [ "${2:-}" = --vendor ]; then vendor=${3:?--vendor DIR}; [ -d "$vendor/etc/sensors" ] || { echo "$vendor has no etc/sensors" >&2; exit 1; }; fi
[ ! -e "$out" ] || { echo "$out is there already: give a new folder" >&2; exit 1; }
phone=no
if command -v adb >/dev/null && [ "$(adb get-state 2>/dev/null || true)" = device ]; then phone=yes; fi
if [ -z "$vendor" ]; then
	[ $phone = yes ] || { echo "no phone over adb: boot it into Android with USB debugging on, or use --vendor DIR" >&2; exit 1; }
	product=$(adb shell getprop ro.product.device | tr -d '\r')
	[ "$product" = hanoip ] || { echo "this phone says it is \"$product\", not hanoip: stopped" >&2; exit 1; }
fi
missing=
fetch() {       # FROM (under /vendor) TO: a file or a directory; false when it cannot be read
	if [ -n "$vendor" ]; then [ -e "$vendor/$1" ] && cp -R "$vendor/$1" "$2" 2>/dev/null
	else adb pull "/vendor/$1" "$2" >/dev/null 2>&1; fi
}
mkdir -p "$out/fw" "$out/sensors-fw/soc0" "$out/sensors-fw/dsp"
fetch etc/sensors "$out/sensors-fw/sensors" || missing="$missing sensors-fw/sensors"

# the DSP's own program: a list of parts, adsp.mdt and adsp.bNN
for place in firmware_mnt/image firmware; do
	[ ! -s "$out/fw/adsp.mdt" ] || break
	fetch $place/adsp.mdt "$out/fw/adsp.mdt" || { rm -f "$out/fw/adsp.mdt"; continue; }
	n=0
	while [ $n -lt 64 ]; do
		part=adsp.b$(printf %02d $n)
		fetch $place/$part "$out/fw/$part" || rm -f "$out/fw/$part"
		n=$((n + 1))
	done
done
[ -s "$out/fw/adsp.mdt" ] || missing="$missing fw/adsp.mdt"
for lib in libsns_device_mode_skel.so libsns_low_lat_stream_skel.so; do
	fetch lib/rfsa/adsp/$lib "$out/sensors-fw/dsp/$lib" || echo "note: no $lib (only some of Android's own sensor modes use it)"
done

# which chip and board this is, as the DSP asks; not the serial number, which is this phone's alone
if [ $phone = yes ]; then
	for f in family hw_platform machine platform_subtype platform_subtype_id platform_version raw_id raw_version revision soc_id vendor; do
		adb shell cat /sys/devices/soc0/$f 2>/dev/null < /dev/null | tr -d '\r' > "$out/sensors-fw/soc0/$f" || true
		[ -s "$out/sensors-fw/soc0/$f" ] || rm -f "$out/sensors-fw/soc0/$f"
	done
fi
[ -s "$out/sensors-fw/soc0/soc_id" ] || missing="$missing sensors-fw/soc0/soc_id"

# the G60 was made with one of several chips for each job: a settings file for each must be there, the DSP finds which it is
config=$out/sensors-fw/sensors/config
have() { for f in "$config"/$1; do [ -s "$f" ] && return 0; done; return 1; }
have '*icm4x6x*' || have '*lsm6dso*' || missing="$missing config:motion-sensor"
have '*tmd2755*' || missing="$missing config:light-and-proximity"
have '*ak991x*' || have '*mmc56x3x*' || missing="$missing config:compass"
have '*_power_0.json' || missing="$missing config:power"
[ -s "$out/sensors-fw/sensors/sns_reg_config" ] || missing="$missing sns_reg_config"
# every part the DSP's list names (its program headers) that has bytes in it must have come along
if [ -s "$out/fw/adsp.mdt" ] && command -v python3 >/dev/null; then
	parts=$(python3 -I - "$out/fw" <<'PY'
import os, struct, sys
d = open(sys.argv[1] + '/adsp.mdt', 'rb').read()
if d[:5] != b'\x7fELF\x01' or len(d) < 52:
    print('fw/adsp.mdt:not-a-list'); sys.exit()
at, size, count = struct.unpack_from('<I', d, 28)[0], *struct.unpack_from('<HH', d, 42)
for n in range(count):
    if at + n * size + 32 > len(d):
        print('fw/adsp.mdt:cut-short'); break
    want = struct.unpack_from('<I', d, at + n * size + 16)[0]
    path = f'{sys.argv[1]}/adsp.b{n:02d}'
    if want and (not os.path.exists(path) or os.path.getsize(path) != want):
        print(f'fw/adsp.b{n:02d}')
PY
	)
	[ -z "$parts" ] || missing="$missing $(echo "$parts" | tr '\n' ' ')"
fi
echo "in $out: $(find "$out" -type f | wc -l | tr -d ' ') files, $(find "$config" -name '*.json' 2>/dev/null | wc -l | tr -d ' ') of them sensor settings"
if [ -n "$missing" ]; then
	echo "NOT COMPLETE, missing:$missing" >&2
	exit 1
fi
echo "complete: fw/ goes to /hakios/fw and sensors-fw/ to /hakios/sensors-fw in the image"
