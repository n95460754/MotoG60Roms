#!/bin/bash
# tools/collect-gpu-files.sh with a stand-in for the phone: what it copies, what it refuses, and that it only reads.
set -u
C=$(cd "$(dirname "$0")/.." && pwd)/tools/collect-gpu-files.sh
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT; export FAKE=$T; bad=0
P=$T/phone/vendor
mkdir -p "$T/bin" $P/firmware $P/firmware_mnt/image
head -c 32768 /dev/zero > $P/firmware/a618_gmu.bin; head -c 4096 /dev/zero > $P/firmware/a630_sqe.fw
zap() {         # DIR MEMORY: a list and parts of the shape of a real one: the list itself, the hashes, one part to load
	python3 -I - "$1" "$2" <<'PY'
import struct, sys
where, memory = sys.argv[1], int(sys.argv[2], 0)
head = b'\x7fELF\x01' + bytes(39) + struct.pack('<H', 3) + bytes(6)
for kind, size, mem, flags in ((0, 148, 0, 7 << 24), (0, 200, 0x1000, 2 << 24), (1, 64, memory, 7)):
    head += struct.pack('<8I', kind, 0, 0, 0x8000, size, mem, flags, 0)
for name, data in (('mdt', head), ('b00', head), ('b01', bytes(200)), ('b02', bytes(64))):
    open(f'{where}/a615_zap.{name}', 'wb').write(data)
PY
}
zap $P/firmware_mnt/image 0x7c0
cat > "$T/bin/adb" <<'ADB'
#!/bin/sh
echo "$*" >> "$FAKE/log"
case $1 in get-state) echo device ;; pull) cp "$FAKE/phone$2" "$3" ;;
shell) shift; case $1 in getprop) echo "${PRODUCT:-hanoip}" ;; *) exit 9 ;; esac ;; *) exit 9 ;; esac
ADB
chmod +x "$T/bin/adb"
run() { PATH=$T/bin:$PATH sh "$C" "$@" > "$T/said" 2>&1; }
check() { if eval "$2"; then echo "ok   $1"; else echo "FAIL $1"; cat "$T/said"; bad=1; fi; }
run "$T/a"; check "a whole phone: complete" "[ $? = 0 ] && grep -q ^complete '$T/said'"
check "the files are the phone's" "cmp -s '$T/a/fw/a615_zap.b02' $P/firmware_mnt/image/a615_zap.b02 && cmp -s '$T/a/fw/a618_gmu.bin' $P/firmware/a618_gmu.bin"
run "$T/a"; check "a folder that is there is left alone" "[ $? = 1 ]"
PRODUCT=sunfish run "$T/b"; check "another phone: refused, nothing made" "[ $? = 1 ] && [ ! -e '$T/b' ]"
run "$T/c" --vendor $P; check "from an unpacked vendor image" "[ $? = 0 ]"
truncate -s 10 $P/firmware_mnt/image/a615_zap.b02; rm $P/firmware/a630_sqe.fw; head -c 40000 /dev/zero > $P/firmware/a618_gmu.bin
run "$T/d"; check "a missing, a cut and a too large file are named" "[ $? = 1 ] && grep -q 'a618_gmu.*a630_sqe.*b02 is cut' '$T/said'"
zap $P/firmware_mnt/image 0x2001
run "$T/e"; check "a zap too large for its memory is named" "[ $? = 1 ] && grep -q '8 KiB' '$T/said'"
check "nothing but reading was asked of the phone" "! grep -vE '^(get-state|pull /vendor/|shell getprop )' '$T/log'"
exit $bad
