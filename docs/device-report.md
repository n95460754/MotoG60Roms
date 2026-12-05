# Device report: tested phone

From `fastboot getvar all` on the tested phone (serial number, IMEI and CID removed).

| Field | Value | What it means for the port |
|---|---|---|
| product / sku | `hanoip` / `XT2135-2` (Europe, `reteu`) | exactly the target of `uefi-hanoip` |
| securestate | `flashing_unlocked` | `fastboot boot` of our own image is allowed |
| secure | `yes` | secure boot is fused: only an unlocked bootloader runs unsigned images |
| kernel | `uefi` | Motorola's ABL is the UEFI-based Qualcomm one (MBM-3.0) |
| cpu | `SM7150 1.0` | Cortex-A76/A55, no PAC (docs/pac-less-cpu.md) |
| ram | `6GB SAMSUNG LP4x` | the whole RAM budget of docs/ram-only-boot.md |
| ufs | `128GB SAMSUNG KM2V8001CM` | never used (RAM-only) |
| max-download-size | `805306368` = **768 MiB** | upper bound for UEFI + kernelcache + packed RAM root |
| primary-display | `tm_ili7807s_fhd_vid` | Tianma panel, Ilitek ILI7807S (TDDI: display + touch in one IC), video mode |
| build | Android 12, `S2RI32.32-20-7`, kernel 4.14.190 | the DTB to read comes from this build's `boot.img` |
| current-slot | `a` | |

## Memory carve-outs (done)

Reading `/proc/device-tree/reserved-memory` on the running phone without root gives the region **names and base
addresses** but `Permission denied` for the sizes. The sizes come from the published hanoip kernel build
(`moto-common/android_device_motorola_hanoip-kernel` @ `865268de`: `dtbs/sdmmagpie-hanoi-base.dtb` + `dtbo.img`).
Every name and address seen on the phone matches that build.

`hanoipPkg/Library/MemoryMapLib/MemoryMapLib.c` was checked against all 20 no-map carve-outs: each one is inside a
reserved row or in an undescribed gap; none overlaps memory the UEFI or XNU may use. Changes from surya:

* **MMI Debug** row added, `0xAEFA1000 + 0x11F000`: Motorola's own regions from `dtbo.img` (mmi_annotate,
  tzlog_dump, wdog_cpuctx, **ramoops** at `0xAF000000`). The surya map does not know them, and they sit in the
  RAM above `0xA0000000` that the RAM disk would otherwise use.
* **TZApps** widened to `0x3E00000` (the `TzAppsRegnSize` of the configuration map), covering hanoip's larger
  `removed_region` (`0x86200000 + 0x4100000`).
* **AOP** row: `Conv` -> `Reserv` (it lies inside hanoip's no-map `xbl_aop_mem`).

To check on the first UEFI boot: that Mu-Silicium's dynamic DDR registration above `0x9FFFFFFF` honours the
MMI Debug row (look for it in the UEFI memory map, `memmap` in the UEFI shell).

## Notes

* A TWRP build booted with `fastboot boot` stayed on the Motorola logo. Useful to remember: an image the ABL
  accepts can still hang before showing anything. Our UEFI image must draw on screen as early as possible.
* `ramoops_mem` exists: Android's pstore survives warm resets on this phone, so the RAM-only crash log
  (docs/ram-only-boot.md) can use it.

## First UEFI boot (phase 1): PASSED

`fastboot boot Mu-hanoip.img` (Mu-Silicium `147965d7`, surya DXEs, hanoip memory map and DTB) on the XT2135-2:
the ABL accepted the image, Mu-Silicium started, the panel showed the Project Silicium screen
"failed to find an operating system", and the phone powered off after 10 s (Mu's normal behaviour
with nothing to boot). Holding Volume Up during boot opens the Mu boot manager.

Phase 2 image: `HanoipBootManagerLib` prints the CPU ID registers (16K pages, PAC) and the UEFI memory
map on that screen for 60 s.

## CPU and memory report (phase 2): PASSED

Read by `HanoipBootManagerLib` on the phone (boot CPU):

| Register | Value | Meaning |
|---|---|---|
| MIDR_EL1 | `0x51DF805E` | Qualcomm (0x51) Kryo 470 Silver, part 0x805 (Cortex-A55 based) |
| ID_AA64MMFR0_EL1 | `0x101122` | **TGran16 = 1: 16 KiB pages supported, macOS can run**; 40-bit PA; 4K/64K also supported |
| ID_AA64ISAR0_EL1 | `0x0000100010211120` | AES, SHA1/2, CRC32, LSE atomics, RDM, DotProd; no SHA3/FHM/FlagM |
| ID_AA64ISAR1_EL1 | `0x100001` | **no pointer authentication, no JSCVT**, LRCPC = 1 (LDAPR, no LDAPUR), DPB |

Exactly what docs/pac-less-cpu.md assumed: pacfix + a76emu are required, and FlagM, FRINTTS, SB and LRCPC2
need emulation too.

UEFI memory map: 6092 MiB described, 5741 MiB usable after boot, **largest usable run starts at
`0xAF0C0000`** (right after the MMI Debug row) and is ~5.3 GiB: that is what DarwinBoot will hand to XNU.
The Motorola debug/ramoops region at `0xAF000000` is EfiReservedMemoryType: reserved, as intended.

## Touch, Wi-Fi and Bluetooth hardware (from the hanoip DTB and dtbo, Dec 2026)

Facts for later drivers; nothing of this is in the macOS build yet (the kernel does not get past
`PE_init_platform` so far, tests P/Q).

**Touch** (dtbo fragment@73, target `qupv3_se6_spi`): Ilitek in-cell TDDI of the ILI7807S panel,
`compatible = "tchip,ilitek"`, SPI chip-select 0 at up to 12 MHz (`spi-max-frequency = 0xb71b00`), no polling.
Bus: QUPv3 SE6 GENI SPI at **0x00A80000** (+0x4000), GIC SPI 0x161, `status = "disabled"` in the base DTB
(the overlay enables it). Reset on TLMM GPIO 8, interrupt on TLMM GPIO 9 (falling edge, 0x2002). Gesture keys
reported. Linux driver: Ilitek `ili9881x`-family SPI protocol. A macOS driver needs: GENI SPI master (SE clocks via
GCC), TLMM GPIO 8/9 and the GPIO interrupt, the Ilitek protocol, and an IOHIDEventService multitouch digitizer.

**Wi-Fi** (`qcom,icnss`): WCN3990, the integrated WLAN of SM7150; registers at **0x18800000** (+0x800000),
12 interrupts (GIC SPI 0x19E..0x1A9), behind the SMMU (`iommus`, IOVA 0xA0000000). Firmware runs on the WCN
core and is brought up through the modem subsystem with QMI (Linux: ath10k_snoc + qcom_q6v5/remoteproc + QMI).
**Bluetooth** (`qca,wcn3990`): the same chip, HCI over a QUPv3 UART, four regulators (vdd-io/core/pa/xtal).
