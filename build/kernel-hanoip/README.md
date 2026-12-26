# The kernel, built for the Moto G60

XNU 12377.121.6 with HakiOS and this repository's drivers, 26 December 2026.

**Not a file to flash, and not one `fastboot` can start.** It is the kernel alone: it needs the loader and a root to go with it
(`docs/BUILDING.md`). It has never run on a phone. Every driver of the phone is in it and switched off.

| Check | Result |
| --- | --- |
| `kernel/build.sh` | exit 0 |
| The kernel's own tests in QEMU | 1480 checks, 0 failed |
| `qemu_boot_test.sh` | 109 pass, 1 fails ("its second processor joins it", as before these drivers) |

QEMU has none of the phone's parts: this says nothing about the drivers.

Unpack: `gzip -dk mach.development.hanoip.gz`. Checksums: `SHA256`.

## Source and licence

This file contains Original Code and Modifications of Original Code as defined in and subject to the Apple Public Source License
version 2.0 (`licenses/APSL-2.0`). **The source code is available under that licence**, free of charge:

1. Apple's XNU: https://github.com/apple-oss-distributions/xnu, tag `xnu-12377.121.6`, commit `ac9718fb1af618d5ce8678d0dc6e8a58f252216f`
2. HakiOS's changes: https://github.com/lopro104/hakios_kernel_google_sunfish, commit `0e73d73`
3. This phone's: `drivers/`, `device/hanoip/` and `patches/kernel/0001` to `0005` of this repository

`docs/DRIVERS.md`, "Into the kernel tree", says how they go together. The kernel also holds libdeflate and libzbitmap (MIT) and
LZFSE (BSD 3-clause): `licenses/`. No firmware of Apple, Motorola or Qualcomm is in it.
