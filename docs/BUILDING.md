# Building

Ubuntu 24.04 was used. Packages: `device-tree-compiler gcc-aarch64-linux-gnu bison flex xxd libssl-dev clang-20 lld-20 llvm-20
qemu-system-arm qemu-efi-aarch64`.

HakiOS: `oosexgang/hakios-xnu-kernel`, commit `af2c28996adea7dabcc63fe323a8170e1e8b9dd3`. The headers of
`iPhoneOS16.5.sdk` as its Documentation/building.md says.

    # 1. the board into HakiOS's tree
    python3 tools/device.py add --from THIS_REPOSITORY/device/hanoip        # run in the tree of HakiOS
    python3 tools/boards.py check && python3 tools/boards.py doctor hanoip

    # 2. kernel and loader (in HakiOS's tree)
    XNU_CLANG_DIR=/usr/lib/llvm-20/bin TOOLCHAIN=llvm DARWIN_SDK=.../iPhoneOS16.5.sdk kernel/build.sh
    arch/arm64/boot/build.sh

    # 3. U-Boot (here; sources are fetched at pinned commits into out/)
    uefi/u-boot/build.sh hanoip
    uefi/u-boot/build.sh qemutest

    # 4. images for the phone: files only
    tools/make_image.sh HAKIOS_TREE KERNEL out/u-boot-hanoip/u-boot.bin out/images

    # 5. tests that need no phone
    tests/chain_test.sh out/u-boot-qemutest/u-boot.bin out/images/stage2.hkub [vendor_boot.img]
    tools/unpack_dtbs.py ROM_DIR DT_DIR && tools/fdtmerge.py DT_DIR/base0.dtb DT_DIR/ov1.dtbo DT_DIR/phone.dtb
    tools/check_reservations.py DT_DIR/phone.dtb out/u-boot-hanoip/dts/upstream/src/arm64/qcom/sm7150-motorola-hanoip.dtb

A loader built without an iPhone device tree says "placeholder identity, and Darwin will not start": enough for the test
user space, not for Apple's.
