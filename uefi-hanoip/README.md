# Mu-Silicium device package for the Moto G60 (hanoip)

Derived from Mu-Silicium's `Platforms/Xiaomi/suryaPkg` (Poco X3 NFC), upstream commit
`147965d764700d020b3b76b025573d617592dabf`: both phones use the SM7150-AC SoC ("Moorea", `MooreaPkg`).

## Build

```
git clone --recursive https://github.com/Project-Silicium/Mu-Silicium
cp -r uefi-hanoip/Platforms/Motorola/hanoipPkg Mu-Silicium/Platforms/Motorola/
# ACPI: start from surya's tables (same SoC); the DSC expects them at Silicium-ACPI/Platforms/Motorola/hanoip
cp -r Mu-Silicium/Silicium-ACPI/Platforms/Xiaomi/surya Mu-Silicium/Silicium-ACPI/Platforms/Motorola/hanoip
cp uefi-hanoip/Resources/Configs/hanoip.toml Mu-Silicium/Resources/Configs/
# DTB the ABL matches: hanoip's real kernel DTB
git clone --depth 1 https://github.com/moto-common/android_device_motorola_hanoip-kernel
cp android_device_motorola_hanoip-kernel/dtbs/sdmmagpie-hanoi-base.dtb Mu-Silicium/Resources/DTBs/hanoip.dtb
# Qualcomm DXE drivers: first build uses surya's (same SoC); replace with hanoip's own when extracted
cp -r Mu-Silicium/Binaries/surya Mu-Silicium/Binaries/hanoip
# UniXNU boot chain: keep the ABL's FDT address for UniXNURamDiskDxe (payload discovery)
git -C Mu-Silicium apply ../uefi-hanoip/patches/0001-sec-entry-argument-hob.patch
# UniXNU builds (-D UNIXNU=1): no Windows KernelErrataPatcher hooks in BdsDxe
git -C Mu-Silicium apply ../uefi-hanoip/patches/0002-unixnu-no-kernel-errata-patcher.patch
cd Mu-Silicium && python3 build_uefi.py -d hanoip      # -> Mu-hanoip.img
```

## Before the first `fastboot boot`

1. `tools/dtb-to-memorymap.py` on the G60's own DTB, and compare its carve-outs with
   `Library/MemoryMapLib/MemoryMapLib.c` (the rows there are surya's). A wrong carve-out resets the phone.
2. `USE_CUSTOM_DISPLAY_DRIVER = 0`: the panel stays as ABL lit it (simple framebuffer, 1080x2460).
3. Only `fastboot boot`. Never `fastboot flash` anything from this project.

## Build log

* First build (Mu-Silicium `147965d7`, clang 18): **success**, `Mu-hanoip.img` 1,308,672 bytes,
  boot image header v1, gzip kernel = boot shim + UEFI FD, appended DTB = `sdmmagpie-hanoi-base.dtb`.
  Untested on the phone yet. Built images are not committed (they contain Qualcomm DXE binaries).

## patches/0001-sec-entry-argument-hob.patch

Upstream Mu-Silicium's SEC overwrites x0 (the FDT address the ABL passes, Linux boot protocol) on its first
instructions. UniXNU's `UniXNURamDiskDxe` finds the payload through `/chosen/linux,initrd-start/-end` of that FDT,
read from the entry-argument HOB (`DAEE82E6-8090-4E72-BFB9-78C13CD4E359`). The patch keeps x0 in x28 (unused on the
path to `SecEntry`), passes it to `SecEntry` and builds that HOB. Without it the UniXNU menu showed
"built-in configuration / no boot entry found" on the phone (test B, Dec 2026).

## patches/0002-unixnu-no-kernel-errata-patcher.patch

SiliciumPkg links `KernelErrataPatcherLib` into BdsDxe. At ReadyToBoot it replaces `gBS->AllocatePages` and
`gBS->ExitBootServices` to find and patch Windows' winload. With UniXNU, DarwinBoot's call to ExitBootServices
ran every EBS handler and then never returned (tests H-J); test K showed `gBS->ExitBootServices` owned by BdsDxe
(`6D33944A-...`) instead of DxeCore. The patch leaves the library out when `UNIXNU` is defined.
