#!/bin/bash
# "hakios-start check" on this computer, with the phone's device tree and a made-up /proc/iomem.
#   test/plan_test.sh PHONE.dtb STAGE0.img [STAGE2.img]      PHONE.dtb: tools/unpack_dtbs.py and tools/fdtmerge.py
set -eu
cd "$(dirname "$0")/.."
W=$(mktemp -d); trap 'rm -rf "$W"' EXIT
sed -e "s|/proc/iomem|$W/iomem|; s|/sys/firmware/fdt|$W/fdt|; s|/sys/kernel/kexec_loaded|$W/kexec|; s|geteuid()|0|" hakios-start.c > "$W/t.c"
cc -g -O1 -fsanitize=address,undefined -I. -o "$W/t" "$W/t.c"
export ASAN_OPTIONS=detect_leaks=0
failed=0
fresh() {
	touch "$W/kexec"; cp "$1" "$W/fdt"; chmod u+w "$W/fdt"
	fdtput -t x "$W/fdt" /chosen linux,initrd-start 0 83700000; fdtput -t x "$W/fdt" /chosen linux,initrd-end 0 84a00000
	printf '%s\n' '80000000-856fffff : System RAM' '  80080000-821fffff : Kernel code' '  82800000-82efffff : Kernel data' \
		'8b000000-8b0fffff : other' 'a0000000-1ffffffff : System RAM' > "$W/iomem"
}
say() { # WHAT WANTED IMAGE
	local got; got=$("$W/t" check "$3" 2>&1) || true
	if grep -q "$2" <<< "$got"; then echo "ok   $1"; else echo "FAIL $1: $got"; failed=1; fi
}
fresh "$1"; say 'the phone takes stage0.img' 'OK: ready' "$2"; "$W/t" check "$2" | head -1
[ -z "${3:-}" ] || { say 'and stage2.img' 'OK: ready' "$3"; "$W/t" check "$3" | head -1; }
rm "$W/kexec"; say 'a kernel without kexec' 'NO: this kernel has no kexec' "$2"
fresh "$1"; fdtput -t s "$W/fdt" / model sunfish; say 'another phone' 'NO: this is not a Moto G60' "$2"
fresh "$1"; sed -i 's/856fffff/804fffff/' "$W/iomem"; sed -i 's/821fffff/804ffffe/' "$W/iomem"; say 'too little memory' 'NO: .*does not fit into' "$2"
fresh "$1"; fdtput -p -t x "$W/fdt" /reserved-memory/new@80400000 reg 0 80400000 0 1000; say 'reserved memory in the way' 'NO: .*reserved memory at 0x80400000' "$2"
fresh "$1"; sed -i '/Kernel code/s/80080000/80180000/' "$W/iomem"; say 'a kernel at an odd place' 'NO: the kernel is not where' "$2"
fresh "$1"; sed -i 's/^\( *\)[0-9a-f]*-[0-9a-f]*/\100000000-00000000/' "$W/iomem"; say 'addresses hidden from other users' 'NO: ' "$2"
fresh "$1"; head -c 9000 "$1" > "$W/fdt"; say 'a device tree that is cut off' 'NO: the boot loader' "$2"
fresh "$1"; fdtput -d "$W/fdt" /chosen linux,initrd-end; say 'no ramdisk to exchange' 'NO: .*no ramdisk' "$2"
exit $failed
