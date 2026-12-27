# Starting HakiOS from Android, without another device

Android's kernel can hand the phone over to another one: `kexec`. PixelOS has it switched off. Two ways to have it:

- **`module/`, `hakios_kexec-*.ko`: used by [`boot-helper`](../boot-helper/README.md).** It is loaded into the kernel that runs. No
  other kernel, no computer, nothing written to a partition, gone after a restart. Needs root.
- `0001-*.patch` and `make_boot.py`: PixelOS's kernel with kexec built in. It has to be started with `fastboot boot`, so it needs a
  computer. No longer needed; kept to compare.

`hakios-start` checks the phone, lays everything out and jumps, with whichever of the two is there.

**The jump has not yet worked on a phone.** In QEMU the way works from end to end. QEMU has no Snapdragon, so the screen, the watchdog and the
other processors of the phone are untested.

## The module

It copies HakiOS into free memory, stops Android's drivers and the other processors, and jumps. For HakiOS it also:

- stops the watchdog, which would restart the phone some seconds later;
- keeps the screen on. U-Boot draws at 0x9c000000, where the boot loader's picture was, and the screen reads through the SMMU: that is
  pointed at this memory, with tables of its own. If the screen is not as expected it does not jump, and Android starts again.

It uses the inner structures of one kernel, so it checks `uname -v` and refuses any other build. There is one for each of these
versions of PixelOS, and **after an update to another it must be built again**:

| PixelOS | Kernel | Source, `jonashofficial/android_kernel_motorola_sm6150` | Functions where the ROM's kernel has them |
| --- | --- | --- | --- |
| 17.0-20261125 (the test phone) | 4.14.357-Cybertron-v19.5 | `607a1032` | 63663 of 63664 |
| 17.0-20261209 | 4.14.357-Oryon-17.1 | `f3fc1d5f` | 63592 of 63593 |

The kernel of 17.0-20261125 has a bug in `fs/eventpoll.c`, corrected in 17.0-20261209: a timerfd watched with `EPOLLWAKEUP` may keep a
stale wakeup source, and the kernel panics when the program ends. All of Android ends before the jump. So while an image is loaded, the
module lets `wakeup_source_unregister()` return at once, and undoes that on unload. `test/jump_test.sh` triggers the bug: with
`STALE=1`, before the module is there, a twin of that kernel panics at the same instruction as the phone; with the module it goes on.

`machine_shutdown()` stops the other processors, and gives up if `pm_wakeup_pending()`. On the phone it gave up within 0.1 ms. The test
does the same with `/sys/power/wakeup_count`: the module of app 1.9 fails there at the same line, the present one tries again and
goes on. That this was the phone's reason is likely, not proven: the module now logs the error of each try.

The screen showed the first lines of the picture and stripes below, bluish, the colour the driver gives an underflow. The likely cause
is Android's last wish for memory speed, which stays with the display. `hakios-start` now asks for the driver's highest and logs what was
there. The fourth try found low values there (`core_clk` 171426768) and its photos show no stripes.

## The black box

After the jump the phone has no serial port and perhaps no picture. Android keeps its kernel's log in a piece of memory that outlives a
restart (`ramoops`, 0xaf000000). The module finds the console's part of it from the running device tree and checks its signature. Then
all go on writing there: `jump.S` after each step, U-Boot from its first instruction, with the name of each step of its start, and
the loader, whose text goes through U-Boot. The next Android shows it as `/sys/fs/pstore/console-ramoops-0`, and the app in its report.

| Last line | It stopped in |
| --- | --- |
| `one processor left` | the module, before the MMU was off |
| `over: MMU off` | copying the display's tables |
| `over: the display's tables are there` | giving them to the SMMU |
| `over: U-Boot is copied to its place` | `relocate_kernel.S`, or U-Boot never ran |
| `over: FAULT esr … elr … far …` | `jump.S` itself. It then restarts the phone |
| `> name` | that step of U-Boot |
| `jumping to …` | XNU, or it went on: **the kernel does not write there yet** |

A power-off by the button may flip some letters, and one that lasts longer may lose all of it.

Settings `vendor/hanoip_defconfig`, clang r596125. These kernels take modules without a signature and without version checks of single
functions. `/proc/config.gz` of these ROMs is not their real configuration.

## Tests, 27 December 2026

| Check | Result |
| --- | --- |
| `test/jump_test.sh` with `ROM=1`: the ROM's own kernel, unchanged, takes the module and jumps to U-Boot and the loader; the black box has the whole way | 7 of 7, both versions |
| `test/jump_test.sh` with `MODULE`: twins of both without kexec, all the way to HakiOS's first program, and the black box | 18 of 18 each |
| The same with a `brk` put into `jump.S` | the black box has the fault and its code |
| The module on another kernel | refused |
| `test/jump_test.sh`, the kernel with kexec, which the app does not need | 8 of 13: its own `machine_kexec()` does not survive a wakeup just before the jump. Without one, 12 of 12 |
| `test/plan_test.sh`: where it all goes, with the phone's device tree | 10 of 10 |
| `test/freeze_test.sh`: the page tables for the screen, in a model, module and patch | 21 of 21 each |
| The part of `module/jump.S` that exchanges the screen's memory | **read only, not run** |
| On a phone | root, model and battery pass the app's check; the picture was accepted; then the module crashed the old kernel before the jump (`iommu_get_domain_for_dev(NULL)`: the display's `get_dev()` is NULL on this kernel) and PixelOS came back. Corrected. The second try never came that far: the ROM's kernel panicked while Android was ending (below). Guarded against. The third came as far as `jumping`: the picture's memory was found (context bank 3), the drivers went off, and then the other processors did not stop (below). Tried again now when that happens. The fourth left Android: one processor left, watchdog off. Then a black screen, about 20 seconds until the restart, and no word from U-Boot, which had no way to leave one. With the black box: **not tried** |

With `ROM=1` the way ends at the loader because QEMU then has nobody to answer the loader's HVC calls. The twins have a serial port
more, and `hvc` for `smc` in `scm.c`, since QEMU has no secure world.

## Making it

    CLANG=.../clang-r596125 WORK=out ROM=20261125 android/kexec/build_kernel.sh stock      # out/hakios_kexec-20261125.ko

The module and the kernel are GPL-2.0.

## Trying it

Read [TESTING](../../docs/TESTING.md) first. The owner agrees, an adult is there, there is a full backup. In the app: check, then restart
into HakiOS. Film the screen; the last line says where it stopped. If a computer is at hand, `fastboot boot stage0.img` and then
`stage2.img` first tell more: then a fault is known to be HakiOS's or the jump's.

## What may go wrong

- A black screen. That Android's display driver accepts the picture has been checked by reading its source only.
- A restart or a freeze: memory that Android lent to the modem or the secure world is unknown to U-Boot. Hold the power button for 10
  to 20 seconds.
- Android ends as at a sudden restart: files are written out before, but what an app had not saved is lost.
- U-Boot's USB may be dead: Android switches its power off when no cable is in. Then nothing can be typed into HakiOS, only its text
  can be read.
