# HakiOS on the Motorola Moto G60

Apple's open source XNU kernel and [HakiOS](https://github.com/oosexgang/hakios-xnu-kernel), being ported to the Moto G60 / G40 Fusion
(`hanoip`, Snapdragon 732G).

> **This is an experiment, not a ROM you can install.** The kernel builds and starts in an emulator. **Nothing has run on a phone yet.**
> There is no home screen, no App Store and no Apple ID.

## Where it stands (26 December 2026)

| Step | State |
| --- | --- |
| 1. Study the phone, collect its hardware values | ✅ done |
| 2. Build U-Boot, the loader and the kernel | ✅ done |
| 3. Start them one from the other in an emulator | ✅ done ([log](docs/logs/qemu-chain-2026-12-26.log), from the build before the newest drivers) |
| 4. Write this phone's drivers and build them into the kernel | ✅ done, except pictures from the camera and drawing with the GPU |
| 5. **Start U-Boot on a real phone** | ⏳ the app has left Android on a phone (27 December); whether U-Boot ran is not known yet |
| 6. Start the kernel on a real phone | waiting for 5 |
| 7. Switch the drivers on, one at a time | waiting for 6 |

## Parts of the phone

Every driver is switched off until its own test passes on the phone.

| Part | State |
| --- | --- |
| Screen | Uses the picture the bootloader sets up. Not tested |
| Touch, vibration, flashlight, speaker | Driver in the kernel. Not tested on the phone |
| Brightness, battery | Driver in the kernel. Not tested on the phone |
| Wi-Fi, Bluetooth | Set up for this phone. Need firmware from your own phone. Not tested |
| Camera | Can only ask the four sensors who they are: **no pictures** |
| Headphone jack, microphone | Driver in the kernel. Not tested on the phone |
| Sensors (motion, light, proximity, compass) | Set up for this phone. Need settings files from your own phone. Not tested |
| GPU | Driver in the kernel, set up for this phone. Needs firmware from your own phone. Not tested, and iOS does **not draw** with it yet |
| Storage | Off on purpose, so that Android is not touched |

More about each: [docs/DRIVERS.md](docs/DRIVERS.md).

## Trying it on a phone

**Read [docs/TESTING.md](docs/TESTING.md) first: it has the risks.** You need an unlocked bootloader, a full backup and the phone's owner's
permission. If you are not an adult, have one with you.

    fastboot boot stage0.img

This loads U-Boot into memory only. If it works, the screen says "HakiOS: waiting for the host".

- **Never use `flash`, `erase`, `format`, `set_active` or `flashing lock`** with these files.
- To go back to Android, hold the power button for 10 to 20 seconds.
- Check the file before use. Its SHA-256: `a855fc8d9b7123092b9db7d374793372f8adeb539c57af0ff43c71443b74553f`

## What is here

| Path | What |
| --- | --- |
| `stage0.img` | The first test: U-Boot alone, without HakiOS |
| [`build/kernel-hanoip/`](build/kernel-hanoip/README.md) | The built kernel. Not a file to flash or start by itself |
| `device/hanoip/` | The phone described for HakiOS: `board.dts`, `soc.dtsi` |
| `drivers/` | This phone's drivers: touch, vibration, speaker, brightness, battery, camera, microphone, GPU speeds |
| `patches/kernel/` | What changes in the Pixel 4a's HakiOS, which this port starts from |
| `uefi/u-boot/` | U-Boot for this phone, with its build script |
| [`android/boot-helper/`](android/boot-helper/README.md) | App that checks the phone, then restarts into HakiOS without a computer, or into the bootloader |
| [`android/kexec/`](android/kexec/README.md) | kexec for PixelOS's kernel, as a module, and the program that jumps. Works in QEMU, never tried on a phone |
| `tests/`, `tools/` | Tests that need no phone, and the tools that make the images |

## Documents

- [TESTING](docs/TESTING.md): risks, then the tests on the phone, one at a time
- [DRIVERS](docs/DRIVERS.md): every driver, where it comes from, what stops it
- [HARDWARE](docs/HARDWARE.md): every hardware value and where it was read
- [BUILDING](docs/BUILDING.md): from nothing to the images
- [FEASIBILITY](docs/FEASIBILITY.md): can it work, what is missing, what other ports show
- [IOS-16.0.3](docs/IOS-16.0.3.md): why that iOS version does not fit this kernel

## Credits and licences

- XNU is Apple's, under the APSL 2.0. HakiOS and its Pixel 4a port (`lopro104/hakios_kernel_google_sunfish`) are their authors' work.
  The built kernel's source and licences: [build/kernel-hanoip](build/kernel-hanoip/README.md).
- `stage0.img` is U-Boot (GPL 2.0). `uefi/u-boot/build.sh` fetches its source and builds it.
- There is no firmware of Apple, Motorola or Qualcomm here. Please do not add any.
- This project has nothing to do with Apple or Motorola.
