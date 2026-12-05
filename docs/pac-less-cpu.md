# The big difference from the Pixel 8a port: a CPU without pointer authentication

The Pixel 8a (Tensor G3: Cortex-X3/A715/A510) and the Xiaomi "sheng" that macOS-ForSheng was written for
(Snapdragon 8 Gen 2) are **ARMv9** cores with **pointer authentication (PAC)**. macOS 26 is compiled for Apple
cores (ARMv8.5 + PAC, the `arm64e` ABI) and leans on that everywhere.

The Moto G60's Snapdragon 732G is **2x Cortex-A76 + 6x Cortex-A55 = ARMv8.2**. No PAC. That is the single
biggest obstacle of this port, and it is not a driver problem: it touches every binary of macOS.

## What breaks, and how much

| Instruction group | On ARMv8.2 | Where macOS uses it |
|---|---|---|
| `PACIASP`, `AUTIBSP`, `PACIBSP`, `XPACLRI`, `BTI` (HINT space) | **NOP** (harmless) | every function prologue/epilogue |
| `RETAB`, `BRAA`, `BLRAAZ`, `LDRAA`, `PACIA x,y`, `AUTDA`, `PACGA`, `XPACI` | **UNDEFINED** -> SIGILL / kernel panic | everywhere in arm64e code: virtual calls, returns, vtable loads, `ptrauth_*` |
| `MSR APIAKeyLo_EL1` ... (PAC key registers) | UNDEFINED | kernel context switch |
| `FJCVTZS` (ARMv8.3 JSCVT) | UNDEFINED | JavaScriptCore (Safari, every WebKit view) |
| `CFINV`, `RMIF`, `SETF8/16`, `AXFLAG/XAFLAG` (v8.4/8.5 FlagM) | UNDEFINED | rare, compiler-generated |
| `FRINT32Z/X`, `FRINT64Z/X` (v8.5 FRINTTS) | UNDEFINED | rare, float -> int code |
| `LDAPUR`/`STLUR` with offset (v8.4 LRCPC2) | UNDEFINED | atomics in C++/Swift runtime |
| `SB` (v8.5) | UNDEFINED | speculation barriers |
| `LDAPR` (v8.3 LRCPC) | **present** on A76 and A55 | fine |
| 16 KiB pages | A76/A55 support the 16K granule (check `ID_AA64MMFR0_EL1.TGran16` on boot) | required by macOS |

## The plan: never sign anything

If no pointer is ever signed, then:

* every **sign** (`PACIA`, `PACGA`...) can do nothing,
* every **authenticate** (`AUTIA`, `XPACI`...) of an unsigned pointer returns it unchanged,
* every **authenticated branch/load** (`BLRAA`, `RETAB`, `LDRAA`) is the plain one (`BLR`, `RET`, `LDR`).

Security is lost (PAC is a defence against exploits), but correctness is kept. This is done in two layers:

### 1. Ahead of time: `tools/pacfix` (fast, no traps)

Rewrites machine code one instruction for one instruction, only inside Mach-O sections marked as code (a
`__cstring` that happens to contain the bytes of `RETAB` is never touched). Run it on:

* the kernelcache, with `--kernel` (also neutralises the PAC key registers),
* every kext linked in,
* the dyld shared cache images (`--raw` with the `__text` ranges from `ipsw dyld macho --json`),
* `dyld` itself and the binaries of the RAM root.

```
python3 tools/pacfix/pacfix.py scan    kernelcache.macho
python3 tools/pacfix/pacfix.py rewrite kernelcache.macho -o kernelcache.a76 --kernel
```

Code signatures break: re-sign ad hoc and boot with the relaxed AMFI policy the reference ports already use for
their own drivers and plugins.

### 2. At run time: `kernel/a76emu` (correct for everything else)

An "undefined instruction" handler in XNU that emulates whatever `pacfix` could not rewrite: `LDRAA` with a far
offset, JIT code, binaries that were not in the image, and the non-PAC extras (`FJCVTZS`, FlagM, `FRINT32/64`,
`LDAPUR`/`STLUR`). Integer-only code (no FP registers in the trap path), host-tested against the host's IEEE
arithmetic on ~1.5 million inputs: `make -C kernel/a76emu test`. Hook-up: `kernel/a76emu/INTEGRATION.md`.

### 3. The kernel itself

Build XNU (macOS-ForSheng's tree) **without PAC**: no `HAS_APPLE_PAC`, `-mbranch-protection=none`, and accept
`arm64e` user processes in `grade_binary()`. The Apple kexts that are linked in prebuilt go through `pacfix`.

## Measured: the real macOS kernelcache (Dec 2026)

`kernelcache.release.mac17j` from Apple's `UniversalMac_27.3_26C5035r_Restore.ipsw` (the kernelcache UniXNU's
`macos-27.3-26C5035r` profile pins; SHA-256 `d1003b51…db9fe9`, matching the pin), decompressed: 124.5 MB,
arm64e `MH_FILESET` with 370 entries. `pacfix.py rewrite --kernel` (18 s):

| | count | detail |
|---|---|---|
| **rewritten 1:1** | **783,991** | `pac/aut` 308,872 · `blra` 252,650 · `retab` 116,552 · `xpac` 53,462 · `bra` 52,362 · `pacga` 48 · key sysregs 16 · `blraz` 23 · `braz` 3 · `sb` 2 · `stlur #0` 1 |
| **trampolines** | **784** | LDAPUR/STLUR with an offset (FEAT_LRCPC2), 9,928 bytes of the 57,512 bytes of zero padding in the executable segments |
| **left for traps** | **0** | |

Checks on the output: a second scan finds nothing; all 787,257 changed words lie in code sections or padding;
all 784 trampolines branch to their stub and return to the next instruction.

Two lessons, both now handled by `pacfix` and covered by tests:

* **Fileset offsets.** Inside an `MH_FILESET`, the entries' section offsets count from the start of the file.
  (A first version added the entry's base and read the wrong bytes.)
* **Umbrella sections.** The kernel entry's `__PRELINK_TEXT,__text` (14 MB) is flagged as code but spans 814 data
  sections of the prelinked kexts: strings, constants, `0xFF` padding. Bytes there can look like PAC or LDAPUR
  instructions (`_KERN_MEMORY_SKYWALK` decodes as `ldapurh wzr, …`), so any code section that overlaps data
  sections is skipped. Without this rule `pacfix` would have corrupted kernel data.

**Trampolines.** LDAPUR/STLUR have exactly the same fields as LDUR/STUR, so the stub is the plain access plus a
barrier, with no scratch register: acquire load = `LDUR …; DMB ISHLD`, release store =
`DMB ISH; STUR …; DMB ISH` (at least as strongly ordered as the original). The kernel uses `ldapur wzr, [xN, #off]`
(an acquire load whose value is discarded) 522 times as an ordering point, which is why a no-scratch form matters.

UniXNU confirms the territory: its macOS profile is an "arm64e profile" that *requires* hardware PAC
(docs/porting/arm64e.md there), and PAC-less devices are only supported on arm64 iOS/iPadOS (<= 18). Running
macOS on a PAC-less CPU through rewriting is new work.

## Honest risks

* **Performance.** Rewritten code runs at full speed. Each trap costs hundreds of nanoseconds; a hot loop with an
  un-rewritten instruction will crawl. The emulator must count traps per binary (see INTEGRATION.md).
* **Hidden assumptions.** Some code may check that a signed pointer *differs* from the raw one, or store PAC
  signatures on disk. Expect individual crashes to chase, one by one.
* **dyld shared cache size.** It is several GiB and split into sub-caches; for the RAM-only build only the images the
  RAM root actually uses can be kept (see ram-only-boot.md).

## Pre-boot scan of the payload kernel (Dec 2026, before XNU first ran on hanoip)

Every MSR/MRS/SYS, barrier, hint and PSTATE write, plus the ARMv8.3+ instruction classes Cortex-A76/A55 lack
(SHA3/SHA512/SM, FCMA, MOPS, BF16, I8MM, WFxT, MTE, SVE), was counted in the **reachable** code: the sections of
the 79 fileset entries (kernel + 78 kexts). About 46 MB of `__TEXT_EXEC` belong to no entry: Apple kexts outside
the profile's closure, copied but never linked or run; they hold the only `TLBI ...OS` / `TLBI RVAE1OS` (ARMv8.4)
and most Apple IMPDEF register accesses, so they do not matter.

Reachable and fixed by `pacfix rewrite --kernel` (new rules, tests in `test_pacfix.py`):

| What | Where | Rewrite |
|---|---|---|
| `S3_5_C15_C2_6` (Apple IMPDEF, UNDEFINED here) | kernel x4, AppleARMWatchdogTimer x4 | MSR -> NOP, MRS -> `MOV Xt, XZR` |
| `MSR ACTLR_EL1` (`set_aux_control`, Apple value; trappable by HCR_EL2.TACR) | kernel x1 | NOP |
| `TLBI ...OS` / range (only in dead code today) | - | IS form / `TLBI VMALLE1IS` |

Reachable and left alone: SHA512/SHA3 in Apple's corecrypto (274), FairPlayIOKit, EndpointSecurity and
IO80211 - corecrypto picks them only when the commpage advertises them, and XNU derives that from
`ID_AA64ISAR0_EL1` (here SHA2=1, SHA3=0: not advertised). "SVE"/"MOPS"/"FCMLA" hits in the kernel are bytes of
strings and tables inside `__text`, not instructions. Barriers, hints (PAC/BTI hints are NOPs) and PSTATE writes
(PAN, SPSel, DAIF) are all ARMv8.2.

The generated ADT was checked against ArmCpu's expectations: `/arm-io` ranges is 24 bytes (0 -> 0x17000000,
16 MiB), `/arm-io/intc` is `arm,gic-v3` with distributor 0x17a00000 and redistributors 0x17a60000 (stride
0x20000); ArmCpu uses the virtual timer PPI 27 without a DT node.
