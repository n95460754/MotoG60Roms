# unixnu-sm7150: minimal UniXNU SoC package for Qualcomm SM7150

Used by `../unixnu-hanoip` (Moto G60). UniXNU has no shared SM7150 repository; this one carries only what the
first macOS kernel needs:

* `patches/xnu-12377/native-smp-secondary.patch` (and the `xnu` copy): from UniXNU-sm8550-common, unchanged
  (BSD-2-Clause-Patent, see LICENSE). SM7150 numbers its cores in MPIDR Affinity1 (`0x000`..`0x700`), like SM8550.

SM8550's `sheng-platform-power.patch` is board power management for sheng and is not used.
