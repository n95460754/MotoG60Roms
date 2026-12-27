#!/bin/bash
# The jump, in QEMU: the Android kernel -> hakios-start -> kexec -> U-Boot -> HakiOS's loader -> XNU -> /sbin/launchd.
# QEMU's machine is not the phone: this says nothing of the phone's screen, watchdog or other processors.
#
#   test/jump_test.sh IMAGE U-BOOT-QEMUTEST.bin IMAGE.hkub [LOG]
#
# IMAGE: a test twin of the phone's kernel (build_kernel.sh qemu), or with MODULE=hakios_kexec.ko one without kexec
# (build_kernel.sh qemu-stock). STALE=1: programs end before the module is there, to see the ROM's own bug. ROM=1: the ROM's own kernel and the module for it. That kernel has no driver for QEMU's
# serial port, so only what comes after the jump is seen. It needs QEMU to answer its calls to the secure world, and then QEMU has nobody
# to answer the loader's (HVC): the way ends there.
set -eu
cd "$(dirname "$0")/.."
KERNEL=${1:?kernel} UBOOT=${2:?U-Boot} HKUB=${3:?container} LOG=${4:-}
W=$(mktemp -d); trap 'rm -rf "$W"' EXIT
mkdir -p "$W/r/dev" "$W/r/proc" "$W/r/sys"
CC=${CC_ARM64:-aarch64-linux-gnu-gcc}
"$CC" -static -s -O2 -Wall -Wextra -Werror -o "$W/r/hakios-start" hakios-start.c
"$CC" -static -s -O2 -Wall -o "$W/r/init" test/init.c
[ -z "${MODULE:-}" ] || cp "$MODULE" "$W/r/hakios_kexec-test.ko"
python3 -I - "$UBOOT" "$HKUB" "$W/r" <<'PY'
import gzip, struct, sys
u, h, out = open(sys.argv[1], 'rb').read(), open(sys.argv[2], 'rb').read(), sys.argv[3]
pad = lambda b: b + bytes(-len(b) % 4096)
if u[56:60] != b'ARMd':	# QEMU's U-Boot has no image header as the phone's has: a page in front with one, that jumps over itself
    u = struct.pack('<2I6Q4sI', 0x14000400, 0, 0, len(u) + (2 << 20), 10, 0, 0, 0, b'ARMd', 0).ljust(4096, b'\0') + u
k = gzip.compress(u, mtime=0)
img = pad(struct.pack('<8sIIII4II1536s', b'ANDROID!', len(k), len(h), 0, 1580, 0, 0, 0, 0, 3, b'')) + pad(k) + pad(h)
open(out + '/good.img', 'wb').write(img)
bad = bytearray(img[:4096 + len(pad(k))]); bad[4096 + 300000] ^= 1; struct.pack_into('<I', bad, 12, 0)
open(out + '/bad.img', 'wb').write(bad)
open(out + '/short.img', 'wb').write(img[:len(img) // 2])
PY
(cd "$W/r" && find . | cpio -o -H newc --quiet) | gzip -1 > "$W/initrd"
# the phone's ramoops_mem, at its place: what is written there after the jump is what the next Android would show
qemu-system-aarch64 -M "virt,gic-version=3${ROM:+,virtualization=on},dumpdtb=$W/dtb" -cpu cortex-a76 -smp 8 -m 6G -nic none \
	-device ramfb -display none > /dev/null 2>&1 < /dev/null
dtc -q -I dtb -O dts "$W/dtb" > "$W/dts"
cat >> "$W/dts" <<'DTS'
/ {
	reserved-memory {
		#address-cells = <2>;
		#size-cells = <2>;
		ranges;
		ramoops_mem@af000000 {
			compatible = "ramoops";
			no-map;
			reg = <0 0xaf000000 0 0xbf800>;
			console-size = <0x40000>;
			pmsg-size = <0x40000>;
			record-size = <0x3f800>;
			no-dump-oops;
		};
	};
};
DTS
dtc -q -I dts -O dtb -o "$W/dtb" "$W/dts"
timeout $((${SECONDS_MAX:-150} + 15)) qemu-system-aarch64 -M "virt,gic-version=3${ROM:+,virtualization=on}" -cpu cortex-a76 -smp 8 -m 6G -accel tcg,tb-size=384 -nic none \
	-kernel "$KERNEL" -initrd "$W/initrd" -append "console=ttyAMA0 panic=1${STALE:+ stale=1}" -device ramfb -display none \
	-dtb "$W/dtb" -serial "file:$W/log" -qmp "unix:$W/qmp,server=on,wait=off" -action reboot=shutdown,shutdown=pause 2> "$W/err" &
pid=$!; end=$((SECONDS + ${SECONDS_MAX:-150}))
while kill -0 $pid 2> /dev/null && [ $SECONDS -lt $end ] && ! grep -aq "a shell on the console\|test: still here${ROM:+\|^identity: }" "$W/log" 2> /dev/null; do sleep 1; done
sleep 1
python3 -I - "$W/qmp" "$W/kept" <<'PY' || true
import json, socket, sys
s = socket.socket(socket.AF_UNIX); s.settimeout(10); s.connect(sys.argv[1]); f = s.makefile('rw')
f.readline()
for c in {'execute': 'qmp_capabilities'}, {'execute': 'pmemsave', 'arguments': {'val': 0xaf03f800, 'size': 0x40000, 'filename': sys.argv[2]}}:
    f.write(json.dumps(c) + '\n'); f.flush()
    while 'return' not in (r := json.loads(f.readline())):
        if 'error' in r: sys.exit(str(r))
b = open(sys.argv[2], 'rb').read()
sig, start, size = (int.from_bytes(b[i:i + 4], 'little') for i in (0, 4, 8))
d = b[12:]
open(sys.argv[2], 'wb').write((d[start:] + d[:start] if size == len(d) else d[:size]) if sig == 0x43474244 else b'')
PY
kill $pid 2> /dev/null || true
wait $pid 2> /dev/null || true
[ -z "$LOG" ] || { cp "$W/log" "$LOG"; cp "$W/kept" "$LOG.kept" 2> /dev/null || true; }
failed=0
[ -z "${STALE:-}" ] || { grep -a -m4 "Unable to handle\|[ ][pl][cr] : \|test: programs ended" "$W/log"; exit; }
has() { if grep -aq "$2" "$W/log"; then echo "ok   $1"; else echo "FAIL $1"; failed=1; fi; }
[ -n "${ROM:-}" ] || {
has 'the kernel runs on 8 processors' 'cpus online: 0-7'
has 'a machine that is not a Moto G60 is refused' 'NO: \(this is not a Moto G60\|the kernel is not where\)'
has 'a damaged U-Boot is refused' 'NO: U-Boot in /bad.img is damaged'
has 'an image that is cut off is refused' 'NO: /short.img is cut off'
has 'the image is loaded' '^OK: loaded'
has 'programs may end meanwhile (PixelOS 17.0-20261125 panics without the module)' 'test: programs ended'
has 'and unloaded' '^OK: unloaded'
has 'something wakes it just before the jump' 'test: woken: 1'
has 'the kernel jumps' 'Bye!\|hakios: jumping'
}
has 'U-Boot starts after the jump' '^U-Boot .*20[0-9][0-9]'
has 'the loader starts' 'XNULOADER'
[ -z "${MODULE:-}" ] || {
kept() { if grep -aq "$2" "$W/kept" 2> /dev/null; then echo "ok   $1"; else echo "FAIL $1"; failed=1; fi; }
kept 'the kept log has the old kernel' 'hakios: one processor left'
kept 'and the way over' 'hakios: over: U-Boot is copied to its place'
kept 'and U-Boot from its first instruction' 'hakios: U-Boot: first instruction'
kept 'and U-Boot to its end' 'hakios: loader of'
kept 'and the loader' 'XNULOADER'
}
[ -z "${ROM:-}" ] || exit $failed
has 'the XNU kernel starts' 'Darwin Kernel Version'
has 'user space starts' 'user space: /sbin/launchd, pid 1'
exit $failed
