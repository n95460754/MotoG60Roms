#!/bin/bash
# hakios_kexec-ROM.ko for the kernel of PixelOS 17.0-20261125 or 17.0-20261209 (ROM=, default the second) on the Moto G60, or that kernel with kexec built in. Writes only below WORK; touches no phone.
#
#   CLANG=.../clang-r596125 WORK=... build_kernel.sh [stock|phone|qemu-stock|qemu]
#
# stock: the ROM's kernel as it is, for its headers and symbols, and WORK/hakios_kexec-ROM.ko, which fits the ROM's own kernel.
# phone: the kernel with kexec and the patch. Not needed for the module.
# qemu-stock, qemu: twins of the two for test/jump_test.sh only, with QEMU's serial port and secure calls that QEMU answers;
# WORK/hakios_kexec-qemu.ko goes with the first. Never for the phone.
# CLANG: https://android.googlesource.com/platform/prebuilts/clang/host/linux-x86/+archive/29182889399818f97baa65ea238c80e8117981eb/clang-r596125.tar.gz
# Also needs gcc, make, bc, bison, flex, cpio, xz, OpenSSL's headers, and the aarch64 and arm binutils.
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd)
: "${CLANG:?}" "${WORK:?}"
KIND=${1:-stock}
case $KIND in stock | phone | qemu-stock | qemu) ;; *) echo "build_kernel.sh: no $KIND" >&2; exit 1 ;; esac
ROM=${ROM:-20261209}
# the commit its build-manifest.xml names, and its uname -v
case $ROM in
20261125) COMMIT=607a1032bb29b831ab9e521fcd0980bb3a741703 NAME='#1 SMP PREEMPT Wed Nov 25 08:49:17 -04 2026' ;;
20261209) COMMIT=f3fc1d5fcdcea8075a92141af7dc2f590c207c02 NAME='#1 SMP PREEMPT Wed Dec 9 15:39:44 -04 2026' ;;
*) echo "build_kernel.sh: ROM $ROM is not known" >&2; exit 1 ;;
esac
URL=https://github.com/jonashofficial/android_kernel_motorola_sm6150
mkdir -p "$WORK"; WORK=$(cd "$WORK" && pwd); T=$WORK/linux-$KIND-$ROM O=$WORK/out-$KIND-$ROM
if [ ! -e "$T" ]; then
	rm -rf "$T.new"; git init -q "$T.new"
	git -C "$T.new" fetch -q --depth 1 "${KERNEL_URL:-$URL}" "$COMMIT"
	git -C "$T.new" checkout -q FETCH_HEAD
	case $KIND in *stock) ;; *) git -C "$T.new" apply "$HERE"/0001-*.patch ;; esac
	case $KIND in qemu*) sed -i 's/"smc\(\s*\)#0/"hvc\1#0/' "$T.new/drivers/soc/qcom/scm.c" ;; esac
	mv "$T.new" "$T"
fi
export PATH=$CLANG/bin:$PATH KBUILD_BUILD_USER=hakios KBUILD_BUILD_HOST=kexec
MAKE=(make -C "$T" O="$O" ARCH=arm64 LLVM=1 LLVM_IAS=1 CROSS_COMPILE=aarch64-linux-gnu-
	CROSS_COMPILE_COMPAT=arm-linux-gnueabi- LOCALVERSION= HOSTCC=gcc HOSTCXX=g++)
"${MAKE[@]}" vendor/hanoip_defconfig
case $KIND in *stock) SET=(-d KEXEC) ;; *) SET=(-e KEXEC) ;; esac
case $KIND in qemu*) SET+=(-e SERIAL_AMBA_PL011 -e SERIAL_AMBA_PL011_CONSOLE) ;; esac
"$T/scripts/config" --file "$O/.config" "${SET[@]}"
"${MAKE[@]}" olddefconfig
"${MAKE[@]}" -j"$(nproc)" Image.gz modules
ls -la "$O/arch/arm64/boot/"
case $KIND in
stock) FOR=$NAME KO=hakios_kexec-$ROM.ko ;;
qemu-stock) FOR=$(strings -a "$O/arch/arm64/boot/Image" | grep -m1 -E '^#[0-9]+ SMP') KO=hakios_kexec-qemu.ko ;;
*) exit 0 ;;
esac
rm -rf "$WORK/module"; cp -r "$HERE/module" "$WORK/module"
"${MAKE[@]}" M="$WORK/module" HAKIOS_FOR="$FOR" modules
"$CLANG/bin/llvm-strip" --strip-debug -o "$WORK/$KO" "$WORK/module/hakios_kexec.ko"
ls -la "$WORK/$KO"
