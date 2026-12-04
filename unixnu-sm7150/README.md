# unixnu-sm7150: minimal UniXNU SoC package for Qualcomm SM7150

Used by `../unixnu-hanoip` (Moto G60). UniXNU has no shared SM7150 repository; this one carries only what the
first macOS kernel needs:

* `patches/xnu-12377/native-smp-secondary.patch` (and the `xnu` copy): from UniXNU-sm8550-common, unchanged
  (BSD-2-Clause-Patent, see LICENSE). SM7150 numbers its cores in MPIDR Affinity1 (`0x000`..`0x700`), like SM8550.

* `sheng-platform-power.patch`: also from SM8550, unchanged. It only adds a call guarded by `XNU_SHENG_PMGR`,
  which hanoip never sets, so it compiles to nothing here; it is carried because the macOS profile's
  `zzz-boot-progress.patch` was written against `bsd_init.c` with it applied.
