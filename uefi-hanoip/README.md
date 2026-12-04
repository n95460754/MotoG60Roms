# Mu-Silicium device package for the Moto G60 (hanoip)

Derived from Mu-Silicium's `Platforms/Xiaomi/suryaPkg` (Poco X3 NFC), upstream commit
`147965d764700d020b3b76b025573d617592dabf`: both phones use the SM7150-AC SoC ("Moorea", `MooreaPkg`).

## Build

```
git clone --recursive https://github.com/Project-Silicium/Mu-Silicium
cp -r uefi-hanoip/Platforms/Motorola/hanoipPkg Mu-Silicium/Platforms/Motorola/
# ACPI: start from surya's tables (same SoC); the DSC expects them at Silicium-ACPI/Platforms/Motorola/hanoip
cp -r Mu-Silicium/Silicium-ACPI/Platforms/Xiaomi/surya Mu-Silicium/Silicium-ACPI/Platforms/Motorola/hanoip
# firmware blobs from YOUR phone (never from surya): Binaries/hanoip/RawFiles/{SecParti.cfg,uefipil.cfg,QcomChargerCfg.cfg}
cd Mu-Silicium && ./build_uefi.sh -d hanoip
```

## Before the first `fastboot boot`

1. `tools/dtb-to-memorymap.py` on the G60's own DTB, and compare its carve-outs with
   `Library/MemoryMapLib/MemoryMapLib.c` (the rows there are surya's). A wrong carve-out resets the phone.
2. `USE_CUSTOM_DISPLAY_DRIVER = 0`: the panel stays as ABL lit it (simple framebuffer, 1080x2460).
3. Only `fastboot boot`. Never `fastboot flash` anything from this project.
