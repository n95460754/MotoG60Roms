# macOS on the Moto G60 — RAM only

Port plan and tooling to boot **macOS 26** on the **Motorola Moto G60 / G40 Fusion** (`hanoip`, Snapdragon 732G),
following [macos-pixel8a](https://github.com/Rubanoxd/macos-pixel8a) — but with **everything in RAM**: one
`fastboot boot`, nothing written to the phone's storage, Android untouched after a reboot.

> ⚠️ **Research project, early stage.** Nothing here boots macOS yet. This repository holds the plan, the device
> package, and the tools for the problems that are *specific* to this phone. It contains no Apple binaries and no
> Qualcomm/Motorola firmware.

## Why the G60 is harder than the Pixel 8a

1. **No pointer authentication.** The G60's Cortex-A76/A55 are ARMv8.2; macOS (arm64e) is full of PAC instructions
   that are *undefined* there. → [`docs/pac-less-cpu.md`](docs/pac-less-cpu.md), solved in two layers:
   [`tools/pacfix`](tools/pacfix/pacfix.py) rewrites them ahead of time, [`kernel/a76emu`](kernel/a76emu/) emulates
   the rest in the kernel.
2. **RAM only, 6 GiB.** The root disk, the kernel and the running system share the RAM, with no swap.
   → [`docs/ram-only-boot.md`](docs/ram-only-boot.md): a Recovery-class system fits; the full 22 GiB system does not.

And one thing that is *easier*: the G60 is Qualcomm, like macOS-ForSheng's phone, and the RAM-only design needs
**no storage driver at all**. Full plan, phase by phase: [`docs/PORTING-PLAN.md`](docs/PORTING-PLAN.md).

## What is here

| Path | What it is | Status |
|---|---|---|
| `uefi-hanoip/Platforms/Motorola/hanoipPkg` | Mu-Silicium device package for the G60, derived from `suryaPkg` (same SM7150-AC) | builds in a Mu-Silicium tree; **memory map must be checked against your phone** |
| `board/hanoip.toml` | CPU layout, GIC, timer, USB, display facts for DarwinBoot/ADT | values marked `verify` |
| `tools/pacfix/pacfix.py` | arm64e → ARMv8.2 machine-code rewriter for Mach-O (thin, FAT, kernelcache filesets) | tested (encodings from LLVM, real Mach-O round trip) |
| `kernel/a76emu/` | XNU undefined-instruction emulator: PAC, FJCVTZS, FlagM, FRINT32/64, LRCPC2 | host-tested (~1.5 M FP cases), builds `-mgeneral-regs-only` for arm64e |
| `tools/dtb-to-memorymap.py` | stock DTB → `MemoryMapLib.c` rows + largest free RAM run | tested |
| `scripts/pack-ramroot.py` | root image → AKSPRS01 sparse RAM disk, checks the download and RAM budget | tested |
| `scripts/check-hanoip.sh` | read-only fastboot check (product, unlock, max download size) | |

## Run the tests

```
make test
```

## Quick start (phase 0, safe and read-only)

```
./scripts/check-hanoip.sh                              # phone in fastboot mode
adb shell su -c 'cat /sys/firmware/fdt' > stock.dtb    # needs root; or take the dtb from your vendor_boot.img
python3 tools/dtb-to-memorymap.py stock.dtb            # compare with hanoipPkg/Library/MemoryMapLib/MemoryMapLib.c
```

## Credits

[macos-pixel8a](https://github.com/Rubanoxd/macos-pixel8a) (the approach, sparse payloads, USB gadget, RAM-disk plumbing),
[macOS-ForSheng](https://github.com/CrossDarwin/macOS-ForSheng), [UniXNU](https://github.com/UniXNU/UniXNU),
[Mu-Silicium](https://github.com/Project-Silicium/Mu-Silicium) (`suryaPkg`, BSD-2-Clause-Patent, kept in `uefi-hanoip/`).

## License

Own code: GPL-3.0-or-later. `uefi-hanoip/` keeps Mu-Silicium's BSD-2-Clause-Patent headers.
macOS and its trademarks belong to Apple; not affiliated with Apple, Motorola, Qualcomm or Google.
