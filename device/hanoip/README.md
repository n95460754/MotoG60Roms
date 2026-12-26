# Motorola Moto G60 / G40 Fusion (hanoip), SM7150-AC

**Works:** nothing seen on a phone yet. The files pass `tools/boards.py check`; the kernel and the loader build with them.

- Every value and its source: `docs/HARDWARE.md`. Tests and their order: `docs/TESTING.md`.
- UEFI: U-Boot, `uefi/u-boot/`, not Mu-Silicium. `boards.py doctor` therefore lists the `uefi { }` section and Silicium's files as
  missing; they are not used.
- To confirm on the phone: framebuffer address, stride and format.
- This phone's own drivers (touch, vibration, speaker, brightness, battery, camera) are in `drivers/`, checked by the compiler, not yet built into a kernel or run.
