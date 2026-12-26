#!/bin/bash
# The chain the phone will run, in QEMU: U-Boot -> HakiOS's loader -> XNU -> /sbin/launchd, with the ramdisk laid out as a
# bootloader leaves it for boot header version 3: the vendor's ramdisk first, ours right behind it.
# And what must fail: a damaged container. QEMU's machine is not the phone: this says nothing of the phone's hardware.
#
#   tests/chain_test.sh U-BOOT-QEMUTEST.bin IMAGE.hkub [VENDOR_BOOT.img]
#
# IMAGE.hkub: tools/mkbootimg_v3.py -c. Without a vendor_boot.img, 1692 bytes stand in for its ramdisk.
set -u
UBOOT=${1:?U-Boot} HKUB=${2:?container} VENDOR=${3:-}
W=$(mktemp -d)
trap 'rm -rf "$W"' EXIT
python3 -I - "$HKUB" "$W" "$VENDOR" <<'PY'
import struct, sys
hkub, out, vendor = open(sys.argv[1], 'rb').read(), sys.argv[2], sys.argv[3]
front = b'\x02\x21\x4c\x18' + bytes(1688)
if vendor:
    v = open(vendor, 'rb').read()
    page, size = struct.unpack_from('<I', v, 12)[0], struct.unpack_from('<I', v, 24)[0]
    front = v[page:page + size]                 # (the header is one page: 2112 bytes)
open(out + '/good', 'wb').write(front + hkub)
bad = bytearray(front + hkub)
bad[len(front) + 0x100000] ^= 1
open(out + '/bad', 'wb').write(bad)
print(f'the vendor ramdisk in front: {len(front)} bytes')
PY
boot() { # RAMDISK LOG UNTIL SECONDS
	timeout "$4" qemu-system-aarch64 -M virt,gic-version=3 -cpu cortex-a76 -smp 2 -m 6G -accel tcg,tb-size=384 -nic none \
		-kernel "$UBOOT" -initrd "$1" -device ramfb -display none -serial "file:$2" -monitor none -no-reboot 2> /dev/null &
	local pid=$!
	while kill -0 $pid 2> /dev/null && ! grep -aq "$3" "$2" 2> /dev/null; do sleep 1; done
	kill $pid 2> /dev/null
	wait $pid 2> /dev/null
}
failed=0
has() { if grep -aq "$2" "$3"; then echo "ok   $1"; else echo "FAIL $1"; failed=1; fi; }
boot "$W/good" "$W/good.log" 'a shell on the console' 120 &
boot "$W/bad" "$W/bad.log" 'no loader in memory' 60 &
wait
has 'U-Boot finds the container behind the vendor ramdisk' 'bytes into the ramdisk' "$W/good.log"
has 'the loader starts' 'XNULOADER' "$W/good.log"
has 'the kernel starts' 'Darwin Kernel Version' "$W/good.log"
has 'user space starts' 'user space: /sbin/launchd, pid 1' "$W/good.log"
has 'a damaged image is refused' 'is damaged (crc32' "$W/bad.log"
if grep -aq XNULOADER "$W/bad.log"; then echo 'FAIL the damaged image was started'; failed=1; fi
[ -z "${KEEP_LOG:-}" ] || cp "$W/good.log" "$KEEP_LOG"
exit $failed
