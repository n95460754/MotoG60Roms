# HakiOS / XNU on the Motorola Moto G60 (hanoip)

A port of [HakiOS](https://github.com/oosexgang/hakios-xnu-kernel) (Apple's XNU kernel with Darwin's user space) to the
Moto G60 / G40 Fusion: Snapdragon 732G, SM7150-AC. **It has not run on a phone yet.** Everything marked "emulator" below ran
in QEMU, on QEMU's hardware, not on the Moto G60's.

## Status (26 December 2026)

| Part | Status | Evidence |
| --- | --- | --- |
| Kernel compilation | **Builds**, with this board and all its drivers in it; runs in the emulator | [the build](build/kernel-hanoip/README.md) |
| UEFI (U-Boot) | **Builds** for hanoip; not run on the phone | `uefi/u-boot/build.sh` from nothing, exit 0 |
| UEFI loader | **Builds**, has this board; starts the kernel in the emulator | [log](docs/logs/qemu-chain-2026-12-26.log) |
| CPU initialization | Emulator only (2 cores) | same log |
| Memory | Emulator only; hanoip's 22 fixed carve-outs checked against U-Boot's tree | `tools/check_reservations.py` |
| Display | Not tested. Expected from the bootloader's framebuffer | needs the phone |
| Touchscreen | Driver **written**, protocol tested with a model of the chip; built into the kernel, not run on the phone | [drivers](docs/DRIVERS.md) |
| GPU | Not tested, off | |
| Storage | Not tested, off on purpose | |
| Audio, vibration, flashlight | Drivers written, built into the kernel, not run ([docs/DRIVERS.md](docs/DRIVERS.md)), off | |
| Brightness, battery | Drivers written or changed for this phone, tested with models, built into the kernel; not run, off | [drivers](docs/DRIVERS.md) |
| Wi-Fi, Bluetooth | Set up for this phone's wiring and memory, built into the kernel; not run, off | [drivers](docs/DRIVERS.md) |
| Camera | Only a driver that finds the sensors: **no pictures**. Built into the kernel, not run, off | [drivers](docs/DRIVERS.md) |
| Darwin user space | Emulator only: HakiOS's own test `/sbin/launchd`, not Apple's | same log |
| Home screen | Not reached | |

## Read this first

- [docs/FEASIBILITY.md](docs/FEASIBILITY.md): can it work, what is missing, what other ports show
- [docs/TESTING.md](docs/TESTING.md): **risks**, then the tests on the phone, one at a time
- [docs/HARDWARE.md](docs/HARDWARE.md): every hardware value and where it was read
- [docs/DRIVERS.md](docs/DRIVERS.md): every driver, where it comes from, what stops it
- [docs/IOS-16.0.3.md](docs/IOS-16.0.3.md): what is in that IPSW and why it does not fit this kernel
- [docs/BUILDING.md](docs/BUILDING.md): from nothing to the images

## What is here

| Path | What |
| --- | --- |
| `device/hanoip/` | HakiOS device package: `board.dts`, `soc.dtsi` |
| `drivers/touch/` | Touch driver for the Ilitek ILI7807S |
| `patches/kernel/` | For the Pixel 4a kernel tree: the touch driver registered, hanoip's memory addresses |
| `build/kernel-hanoip/` | The built kernel, its checksums, source and licences |
| `uefi/u-boot/` | U-Boot for hanoip: device tree, configuration, a fix for boot header version 3, `build.sh` |
| `tools/` | Device tree extraction and merging, the boot image packer, the reservations check |
| `tests/chain_test.sh` | U-Boot, loader, kernel and user space started one from the other in QEMU |

Nothing here flashes, erases or unlocks a phone. No file of Apple's, Motorola's or Qualcomm's firmware is in this repository; do not
commit any. The built kernel is made from Apple's published source, under its licence.
