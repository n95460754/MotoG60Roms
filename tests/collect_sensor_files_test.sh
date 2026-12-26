#!/bin/bash
# tools/collect-sensor-files.sh with a stand-in for the phone: what it copies, what it refuses, and that it only reads.
set -u
C=$(cd "$(dirname "$0")/.." && pwd)/tools/collect-sensor-files.sh
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT; export FAKE=$T; bad=0
P=$T/phone/vendor
mkdir -p "$T/bin" $P/etc/sensors/{config,proto} $P/firmware_mnt/image "$T/phone/sys/devices/soc0"
for f in icm4x6xx tmd2755 ak991x power; do echo '{}' > $P/etc/sensors/config/sdmmagpie_${f}_0.json; done
echo x > $P/etc/sensors/sns_reg_config; echo 365 > "$T/phone/sys/devices/soc0/soc_id"; echo secret > "$T/phone/sys/devices/soc0/serial_number"
python3 -I - $P/firmware_mnt/image <<'PY'
import struct, sys
sizes = [52 + 3 * 32, 100, 0]
head = b'\x7fELF\x01' + bytes(23) + struct.pack('<I', 52) + bytes(10) + struct.pack('<HH', 32, 3) + bytes(6)
for size in sizes:
    head += struct.pack('<8I', 1, 0, 0, 0, size, size, 0, 0)
for name, data in (('adsp.mdt', head), ('adsp.b00', head), ('adsp.b01', bytes(100))):
    open(f'{sys.argv[1]}/{name}', 'wb').write(data)
PY
cat > "$T/bin/adb" <<'ADB'
#!/bin/sh
echo "$*" >> "$FAKE/log"
case $1 in get-state) echo device ;; pull) cp -R "$FAKE/phone$2" "$3" ;;
shell) shift; case $1 in getprop) echo "${PRODUCT:-hanoip}" ;; cat) cat "$FAKE/phone$2" ;; *) exit 9 ;; esac ;; *) exit 9 ;; esac
ADB
chmod +x "$T/bin/adb"
run() { PATH=$T/bin:$PATH sh "$C" "$@" > "$T/said" 2>&1; }
check() { if eval "$2"; then echo "ok   $1"; else echo "FAIL $1"; bad=1; fi; }
run "$T/a"; check "a whole phone: complete" "[ $? = 0 ] && grep -q ^complete '$T/said'"
check "the serial number is not taken" "! grep -rq secret '$T/a'"
run "$T/a"; check "a folder that is there is left alone" "[ $? = 1 ]"
PRODUCT=sunfish run "$T/b"; check "another phone: refused, nothing made" "[ $? = 1 ] && [ ! -e '$T/b' ]"
run "$T/c" --vendor $P; check "from an unpacked vendor image" "[ $? = 0 ]"
truncate -s 50 $P/firmware_mnt/image/adsp.b01; rm $P/etc/sensors/config/*tmd*
run "$T/d"; check "a part cut short and a missing setting are named" "[ $? = 1 ] && grep -q 'light-and-proximity.*adsp.b01' '$T/said'"
check "nothing but reading was asked of the phone" "! grep -vE '^(get-state|pull /vendor/|shell cat /sys/devices/soc0/|shell getprop )' '$T/log'"
exit $bad
