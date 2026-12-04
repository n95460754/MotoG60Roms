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

## Honest risks

* **Performance.** Rewritten code runs at full speed. Each trap costs hundreds of nanoseconds; a hot loop with an
  un-rewritten instruction will crawl. The emulator must count traps per binary (see INTEGRATION.md).
* **Hidden assumptions.** Some code may check that a signed pointer *differs* from the raw one, or store PAC
  signatures on disk. Expect individual crashes to chase, one by one.
* **dyld shared cache size.** It is several GiB and split into sub-caches; for the RAM-only build only the images the
  RAM root actually uses can be kept (see ram-only-boot.md).
