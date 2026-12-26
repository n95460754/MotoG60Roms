# Starting HakiOS from Android, without another device

Android's kernel can hand the phone over to another one: `kexec`. PixelOS has it switched off. Here are its kernel with it on, and
`hakios-start`, which the start button of [`boot-helper`](../boot-helper/README.md) runs.

**It has never run on a phone.** In QEMU the way works from end to end: this kernel, the jump, U-Boot, HakiOS's loader, XNU and its
first program. QEMU has no Snapdragon, so the screen, the watchdog and the other processors of the phone are untested.

## What the kernel changes

Source: `jonashofficial/android_kernel_motorola_sm6150` at `f3fc1d5f`, the one PixelOS 17.0-20261209 names, with its settings
(`vendor/hanoip_defconfig`), its compiler (clang r596125) and `CONFIG_KEXEC=y`. The patch here adds, only for the jump:

- The watchdog is stopped. It would restart the phone some seconds later.
- The screen stays on. U-Boot draws at 0x9c000000, where the boot loader's picture was. Android gives that memory away, and its
  screen reads through the SMMU: so the memory is kept (23 MB less for Android), and the SMMU is pointed at it, with tables of its own.

`/proc/config.gz` of this ROM is not its real configuration: the kernel's Makefile puts Motorola's old one there. What counts is
whether `/sys/kernel/kexec_loaded` exists.

## Tests, 26 December 2026

| Check | Result |
| --- | --- |
| Kernel and its modules | exit 0, same version name as the ROM's, same size of `Image` |
| `test/jump_test.sh`: the whole way in QEMU | 11 of 11 |
| `test/plan_test.sh`: where it all goes, with the phone's device tree | 10 of 10 |
| `test/freeze_test.sh`: the page tables for the screen, in a model | 21 of 21 |
| On a phone | **not tried** |

`jump_test.sh` uses a twin of the kernel: a serial port more, and `hvc` for `smc` in `scm.c`, since QEMU has no secure world.

## Making it

    CLANG=.../clang-r596125 WORK=out android/kexec/build_kernel.sh
    android/kexec/make_boot.py boot.img out/out-phone/arch/arm64/boot/Image.gz kexec-boot.img

`boot.img` is the ROM's own, of exactly 17.0-20261209. The ramdisk stays as it is, so there is no root in it: `hakios-start` needs
root, so let Magisk patch `kexec-boot.img` first. The kernel is GPL-2.0: the source is the commit above with the patch here.

## Trying it, in this order

Read [TESTING](../../docs/TESTING.md) first. The owner agrees, an adult is there, there is a full backup, and a computer is ready.

1. `fastboot boot stage0.img` works and shows U-Boot's text. If not, stop: kexec cannot do better.
2. `fastboot boot` the patched `kexec-boot.img`. **This is a whole Android with the phone's own data**, not a small test like
   stage 0: a fault in the kernel can damage the data. Look at Wi-Fi, calls, camera and sound. A restart brings the old kernel back.
3. `fastboot boot stage2.img` from a computer: U-Boot, loader and kernel without the jump. Note the last line on the screen.
4. In the app: check, then start. It should get as far as step 3 did.

Without a computer it only works once this kernel is in the boot partition. That is the owner's decision, after steps 1 to 4, and
nothing here does it.

## What may go wrong

- A black screen. The picture that Android's display driver must accept has been checked by reading its source only.
- A restart or a freeze: memory that Android lent to the modem or the secure world is unknown to U-Boot. Hold the power button.
- U-Boot's USB may be dead: Android switches its power off when no cable is in. Then nothing can be typed into HakiOS, only
  its text can be read.
