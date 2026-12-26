# iOS 16.0.3 (20A392) for iPhone14,5: what is in it, and does it fit?

Read from the IPSW with HTTP range requests (manifest, kernelcache and device tree only). Nothing of it is in this repository.

| | |
| --- | --- |
| Kernel | `Darwin Kernel Version 22.0.0 ... root:xnu-8792.2.15~1/RELEASE_ARM64_T8110` |
| Kernelcache | IM4P "krnl", LZFSE; inside, a Mach-O file set (type 12), arm64e, 242 entries, 71,647,232 bytes |
| Device tree | IM4P; `D17AP`, `iPhone14,5`, `arm-io,t8110` |
| Hardware it drives | Apple's: `aic,2` interrupts, `dart,t8110` IOMMU, `gpu,t8110`, Samsung-type UART, ANS storage |
| System | `098-13742-006.dmg` plus two cryptexes (`098-13312-006.dmg`, `098-09552-009.dmg`) |

## Does it fit?

**The kernelcache: no.** It is a finished binary for the A15 chip. No driver in it matches a Snapdragon, and it is arm64e with
pointer authentication, which these ARMv8.2 cores lack.

**Its source: not published.** Apple's oldest tag of that line is `xnu-8792.41.9`, a later release. `xnu-8792.2.15` is not
among the tags, so the exact kernel cannot be rebuilt. An IPSW is not a source repository.

**The user space with HakiOS's kernel: not as it is.**

| | iOS 16.0.3 | HakiOS main |
| --- | --- | --- |
| XNU | 8792.2.15 | 12377.121.6 |
| Darwin | 22.0.0 | 26 / 27 |

launchd, dyld and the frameworks call private kernel interfaces that change between generations. HakiOS's hooks are tied to
the addresses of particular builds, too. Mixing the two is not something to try blindly.

## Options (yours to choose; none was taken)

1. **Match this kernel: a Darwin 26/27 user space.** It is what HakiOS's main branch supports. Not iOS 16.0.3.
2. **iOS 16.5 or 16.7.16 with the kernels of the `surya` or `sweet` ports** (8796.121.2, 8796.141.3). Same SoC, closest
   generation reported to work. Not 16.0.3 either.
3. **Exactly 16.0.3:** port HakiOS's changes to `xnu-8792.41.9` and find by testing what 16.0.3 misses. New research, and
   no guarantee.

Useful from the IPSW in all cases: the device tree, for the identity the loader hands to Darwin. For option 3 also the system
image and cryptexes, after `pacstrip`.

Until this is chosen, only HakiOS's own test user space is used, which needs no Apple file.
