# Porting plan: macOS 26 on the Moto G60, RAM only

Reference: [Rubanoxd/macos-pixel8a](https://github.com/Rubanoxd/macos-pixel8a) (Pixel 8a, Tensor G3), itself built on
[macOS-ForSheng](https://github.com/CrossDarwin/macOS-ForSheng) (Xiaomi "sheng", **Qualcomm**),
[UniXNU](https://github.com/UniXNU/UniXNU) and [Mu-Silicium](https://github.com/Project-Silicium/Mu-Silicium).

## What carries over, and from where

The Pixel port's hardware drivers are for Samsung/Google silicon (Exynos UFS, Mali GPU, ACPM, Goodix touch). The
Moto G60 is **Qualcomm**, like macOS-ForSheng's own phone, so for most hardware the closer base is ForSheng, and the
Pixel port contributes the *techniques*.

| Piece | Take it from | Change for hanoip |
|---|---|---|
| UEFI firmware | Mu-Silicium **suryaPkg** (Poco X3 NFC: same SM7150-AC) | `uefi-hanoip/` here: memory map from the G60's own DTB, panel, SMBIOS |
| Boot loader, EL2 -> EL1, secondary cores | UniXNU + DarwinBoot, the Pixel port's fixes (GUIDE 3.2-3.3) | 8 CPUs, MPIDRs in `board/hanoip.toml` |
| Sparse payloads (AKSPRS01) | Pixel port (`sparse-kernel.py`) | also used for the RAM root (`scripts/pack-ramroot.py`) |
| RAM root disk | UniXNU `NativeRamBlock`, `make-akita-adt.py --data-ramdisk` | root, not just Data |
| Kernel (XNU 12377) | macOS-ForSheng | **no PAC** + `kernel/a76emu` (docs/pac-less-cpu.md) |
| GIC, timer | ForSheng (GICv3 on Qualcomm) | addresses in `board/hanoip.toml` |
| Display | `NativeGOPDisplay` (simple framebuffer) | 1080x2460 |
| USB gadget (log, SSH) | Pixel `AkitaUsbGadget` (DWC3) | base 0x0A600000 + Qualcomm PHY |
| Buttons | Pixel `NativeRecoveryInput` (button -> keyboard/mouse) | read PM6150 PON over SPMI |
| Touch | Pixel touch *approach* | the G60's IC (identify with `getevent -il`) |
| GPU | UniXNU's **AdrenoMetal** frontend + Mesa **Turnip** (Adreno 618 is well supported) | later; software compositing first |
| Storage (UFS) | — | **not needed**: RAM-only |

## Phases (each one is a bootable checkpoint)

0. **Prepare** — unlock the bootloader (wipes Android data), `scripts/check-hanoip.sh`, dump the DTB, run
   `tools/dtb-to-memorymap.py`, fix `MemoryMapLib.c`.
1. **UEFI on the G60** — build `hanoipPkg` with Mu-Silicium, `fastboot boot` it: the UEFI menu on screen.
   *Done when:* UEFI shell on the G60's panel, all 8 cores reported.
2. **Check the CPU** — tiny UEFI app (or DarwinBoot) prints `ID_AA64MMFR0_EL1` (TGran16) and `ID_AA64ISAR1_EL1`
   (APA/API = 0 confirms no PAC). *Done when:* 16K granule confirmed.
3. **Retained-RAM test** — write a pattern, warm reset, read it back. Decides the crash-log design.
4. **XNU to the console** — ForSheng kernel built without PAC, kernelcache through `pacfix --kernel`, `a76emu`
   linked in; verbose boot text on the framebuffer. *Done when:* "Waiting for root device" (no root yet).
5. **RAM root** — pruned BaseSystem packed with `pack-ramroot.py`, NativeRamBlock root. *Done when:* launchd runs,
   Recovery UI on screen (minutes, as on the Pixel: SMP with `armcpu-self-ipi=1` first!).
6. **USB network + SSH** — DWC3 gadget. From here, debugging is fast.
7. **Input** — buttons (PON/SPMI), then touch.
8. **More of macOS** — the apps that fit in the RAM budget; trap counters from a76emu guide what to rewrite.
9. **GPU** — Adreno 618 through AdrenoMetal/Turnip (the Pixel port shows the path: Metal -> metal2vulkan -> Vulkan).

## Things that WILL go wrong (learned from the Pixel port)

* The watchdog resets the phone if nobody pets it (Qualcomm: APSS WDT at 0x17C10000, often disabled by UEFI).
* Secondary cores get no IPIs without `armcpu-self-ipi=1`.
* The on-screen console is slow on uncached framebuffer memory: use the write-only mode (`sheng-panel-wrap=1`).
* `fastboot` commands that look harmless can hang the bootloader: only `getvar`, `boot` and `reboot` here.

## Legal

No Apple binaries and no Qualcomm/Motorola firmware are in this repository. Get the IPSW from Apple and the
firmware blobs (panel XML, `uefipil.cfg`...) from your own phone. macOS is Apple's; this is an independent research
project, not affiliated with Apple, Motorola or Qualcomm.
