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

## The kernel route (decided Dec 2026)

UniXNU's macOS profile (`macos-27.3-26C5035r`) is arm64e and assumes hardware PAC; PAC-less devices are only
supported on arm64 iOS/iPadOS. The route here does **not** invent a mixed arm64/macOS kernel. It builds
UniXNU's supported arm64e macOS kernelcache unchanged and post-processes the **finished** kernelcache with
`tools/pacfix rewrite --kernel`: on Apple's own macOS 27.3 kernelcache that covers 100% of the PAC/LRCPC2
instructions (docs/pac-less-cpu.md). UniXNU's `native-pac-keys.patch` only writes the key registers (no
hardware check), and those writes become NOPs.

The kernel builds on Linux with UniXNU's toolchain (`scripts/linux/setup-toolchain.py`); the few macOS-only
steps can run on a GitHub macOS runner.

**Reuse from the SM7150 sibling: `UniXNU-sweet`** (Redmi Note 10 Pro, same SoC; iOS 16 to SpringBoard):
UniXNU + DarwinBoot integrated into Mu's device package, 16 KiB granule / 32 MiB block alignment in
DarwinBoot, framebuffer console at `0x9C000000` (the same continuous-splash address as hanoip), USB CDC-ECM
telemetry, PM6150 power/volume keys, Adreno 618 power-on. hanoip differs in panel (1080x2460 Tianma ILI7807S),
touch (ILI7807S TDDI instead of Goodix), memory map (Motorola regions) and OS profile (macOS, arm64e + pacfix).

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

## Building the macOS kernel on Linux (notes)

UniXNU's Linux toolchain targets the arm64 iOS 17 kernel; its macOS profile is documented as Mac-only. What
was needed so far to build it on Linux (each change is in this repository):

1. `tools/unixnu-prefetch-xnu-headers.py`: the XNU header restore step downloads from api.github.com /
   raw.githubusercontent.com; this fills its cache from `git` with `file://` URLs (hashes still checked).
2. `unixnu-sm7150` carries SM8550's `sheng-platform-power.patch` (a no-op here) because the macOS profile's
   `zzz-boot-progress.patch` expects it.
3. `unixnu-hanoip/patches/xnu/non-apple-clang-ptrauth-auth-null.patch`: open-source clang has no fourth
   `__ptrauth` argument (`"authenticates-null-values"`); irrelevant on a PAC-less CPU after pacfix.
4. `tools/unixnu-linux-arm64e-toolchain.patch` (apply to the UniXNU checkout): the Linux build environment
   follows the profile (arm64e, iOS-platform `ios_version` 27.0) instead of a fixed `arm64-apple-ios17.0`.
5. Milestone 1 leaves out RamBlock (a RAM-disk root without source storage needs the NativeAES prelinked
   crypto closure: milestone 2).

### Milestone: the hanoip macOS kernelcache builds on Linux (Dec 2026)

`unixnu build kernel -D unixnu-hanoip` (UniXNU Linux toolchain + the changes above) produces
`kernel.macho`: 142,196,736 bytes, arm64e `MH_FILESET` (XNU 12377 built for the macOS 27.3 profile, prelinked
with Apple's macOS 27.3 kexts of the profile's closure). Then `pacfix rewrite --kernel`: 325,260 instructions
rewritten 1:1 (incl. 14 PAC key sysreg writes of UniXNU's native-pac-keys and 21 DIT/SSBS), 3 LDAPUR/STLUR
trampolines, 0 left for traps; a rescan of the output finds nothing. Not run on the phone yet.
Kernel images contain Apple code and are never committed.

Additional build changes for this milestone: sheng's 12377 bring-up prefix (unixnu-hanoip/patches/xnu-12377),
`[kernel] arm_arch = "8.2"`, board stubs (unixnu-hanoip/package/HanoipStubs.c), libcc_kext for the kernel triple.

### Milestone: XNU runs on hanoip (Dec 2026)

With DarwinBoot entering the kernel without ExitBootServices (test N2: one firmware handler never returns
there, investigated by test N), the phone showed DarwinBoot's green hand-off square, XNU's blue entry square and
the magenta square written just before the MMU is enabled: the first macOS kernel instructions ran on the
Moto G60. Nothing can be drawn between the MMU switch and the video console, so the next tests (P1-P6) use
UniXNU's entry probe with a timed PSCI reset instead (`[payload] entry_probe_reset_delay/after/in/occurrence`,
panic screen off because both do not fit in the entry padding): a phone that restarts by itself about 10 s
after the squares got past that point.

| Test | Reset placed |
|---|---|
| P1 | right after the MMU is on |
| P2 | after the 1st `PE_init_platform` in `arm_init` |
| P3 | after `arm_vm_init` |
| P4 | after the 2nd `PE_init_platform` (console created) |
| P5 | after `vm_mem_bootstrap` in `kernel_bootstrap` |
| P6 | after `console_init` |

Result on the phone: **P1 restarted, P2 and P3 froze**: the MMU switch works; XNU stops between it and the end
of the first `PE_init_platform` in `arm_init` (static_if_init, cpu_data_init, the device-tree parse). Next:

| Test | Reset placed |
|---|---|
| Q0 | after `static_if_init` in `arm_init` |
| Q1 | at the call of `PE_init_platform`, before it (immediate reset) |
| Q2 | after `SecureDTInit` in `PE_init_platform` |
| Q3 | after `pe_identify_machine` in `PE_init_platform` |

Result: **Q0 froze** (reset after `static_if_init`): the stop is between the MMU switch and the end of
`static_if_init`. On this kernel `arm_init` takes the fileset path (kernel header flag bit 31): `set_tcr`
(TCR 0x0008_0032_A51A_2591: 4 KiB granules, T1SZ 26, IPS 40 bits, 16-bit ASIDs, all supported by A55/A76),
chained-fixup walk (empty), `PE_set_kc_header`, `kernel_collection_adjust_mh_addrs`,
`OSRuntimeSignStructorsInFileset`, then `static_if_init`. The disassembly of this path shows no
instruction A76 lacks; the two `brk` sanity checks (first load command LC_SEGMENT_64, collection MH_FILESET) hold
for this kernel. Next:

| Test | Reset placed |
|---|---|
| R1 | after `set_tcr` (first call of `arm_init`) |
| R2 | after `kernel_collection_adjust_mh_addrs` |
| R3 | after `OSRuntimeSignStructorsInFileset` |
| R4 | at the call of `static_if_init`, before it (immediate reset) |

Result: **R1 and R2 restarted, R3 froze** - the stop is `OSRuntimeSignStructorsInFileset`. Cause found in the
disassembly: its helper `OSRuntimeSignStructorsInSegment` lives in `__KLD,__text`, a section in an executable
segment whose flags are 0 (no S_ATTR_*_INSTRUCTIONS). pacfix took code from those flags only, so the section kept
its PAC instructions (`xpaci`, `pacia`, and `retab`, UNDEFINED on A76). pacfix now also treats a `__text` section
in an executable segment as code: 205 more rewrites in `__KLD` (blra 60, bra 3, pac/aut 71, retab 7, xpac 64).
A rescan of every executable segment of the 79 loaded fileset entries finds no PAC instruction left.

Next: S1 (normal boot, panic screen on), S2 (reset after the first `PE_init_platform`, which P2 never reached),
S3 (reset after `console_init`).

### Milestone: XNU reaches its console and panic screen on hanoip (Dec 2026)

S1 (pacfix with `__KLD,__text`) got through `arm_init`, the VM, the console and into kext start-up, and drew
the panic screen: `FIPS Kernel POST Failed (-2074)` @corecrypto_kext.c:365. -2074 = test 2 x 1000 + (-74):
`CCPOST_INTEGRITY_ERROR`. The source-corecrypto bootstrap starts **Apple's** `com.apple.kec.corecrypto` when the
collection has it; its POST hashes its own first `__text` (HMAC-SHA256, key one zero byte) against
`__TEXT,__fips_hmacs`, and pacfix had rewritten that code. UniXNU's seal only covers the source kernel's own
value. `tools/reseal-corecrypto-kext.py` (new `kernel_postprocess` step after pacfix) writes the HMAC of the
rewritten code; checked first on the unmodified kernel (stored = computed, af83a7a9...). No self test is turned
off. Next: T1.

T1 result: FIPS passed; next panic `Undefined kernel instruction ... instr=ce0148d7` (EOR3, FEAT_SHA3) in
FairPlayIOKit's start path (`com_apple_driver_FairPlayIOKit::start` -> `LSKDKext_start` -> obfuscated code). The
pre-boot scan had listed FEAT_SHA3 words in FairPlayIOKit, EndpointSecurity, IO80211 and corecrypto; only
corecrypto checks the CPU (`*_hwassist`). pacfix now turns EOR3/BCAX into stubs (STR q-scratch; EOR/BIC; EOR;
LDR) with a scratch vector register that is none of the operands; a test runs the stubs on a model of V0-V31
for aliasing cases. Words in Libm's `__text` with the same bit patterns are constant tables, so a FEAT_SHA3 word
is rewritten only when an Advanced SIMD instruction sits within 3 words (6 already matched a Libm table; the
only real site this misses is IO80211's `aes_128_eax_encrypt`, Wi-Fi, absent here). T2: 124 stubs.

T2 result: blue/magenta squares, then the UniXNU menu stays on screen with no panic text. The FEAT_SHA3 stubs went
to the padding after the kernel's `__text` (FairPlay's at 0xfffffff00c2cffb0), not into the entry-probe panic
screen (0xfffffff00bbb75c0). Without `-v` XNU draws nothing unless it panics, so a silent screen may also be a
kernel waiting later on (for its root device, expected with no root disk yet). Next: T3 (`-v`), T4 (immediate
reset before `IOFindBSDRoot` in `bsd_init`), T5 (reset after `IOKitInitializeTime`).
