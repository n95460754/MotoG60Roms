# Testing

## Done without a phone (26 December 2026)

| Check | Result |
| --- | --- |
| `kernel/build.sh` with hanoip | exit 0 |
| `boards.py check`, `kconfig-check`, `kernel/verify.sh` | pass |
| `boards.py doctor hanoip` | board, SoC, loader ok; asks for Silicium's files, which are not used |
| Loader started by a UEFI in QEMU (`loader_boot_test.sh`) | 9 of 9 |
| Kernel's own tests in QEMU (`qemu_post_test.sh`) | 1480 checks, 0 failed |
| `qemu_boot_test.sh` | 108 pass, **2 fail** (below) |
| `qemu_smp_test.sh` | 8 pass, **2 fail** (below) |
| `tests/chain_test.sh` | 5 of 5 (a sixth check, that a damaged image is not started, prints only on failure) |
| `check_reservations.py`, EVT1, DVT1, DVT2 | pass |
| `android/kexec/test/jump_test.sh`: from Android's kernel to XNU by kexec, also with the module | 11 of 11 |

The failures: three of the four look for the text "N processors running", which this kernel does not contain (it says "all N
processors are running"). The processors do start: four threads ran on four at once. The fourth, extended attributes, passes
when its commands are typed by hand; why the script fails was not found.

HakiOS's other checks were compared with an untouched copy of it:

| Check | Untouched | With hanoip |
| --- | --- | --- |
| `make lint`, `docs-check`, `kernel/syntax-check.sh` | fail | fail with the same messages |
| `porting_test.sh` | 48 pass | **18 of 48 fail** |
| `make test`, the rest | 4 groups fail | the same 4 fail, nothing else, as far as it ran (stopped in the loader tests, **not run to the end**) |

`porting_test.sh` fails because its made-up phone has its framebuffer at 0x9c000000 too, and HakiOS tells phones apart by that
address. With another address in hanoip's file all 48 pass. It is a limit to know: **one build cannot hold hanoip and the
Pixel 4a**, which has the same address.

# On the phone

## Risks. Read before connecting anything

- **Unlocking the bootloader erases everything on the phone** and may end its warranty. `fastboot boot` needs it unlocked. If yours is
  locked, stop: the owner of the phone (a parent, if it is not you) decides, after a full backup.
- Nothing here charges, cools or watches the battery. Keep runs to a few minutes, never leave the phone alone, stop if it gets hot.
- Unproven code runs with full access to the hardware. These images have no storage driver in U-Boot, and the kernel's is off, but
  no one can promise zero risk. Do not use a phone whose loss would matter.
- Use only `fastboot boot`. **Never** `flash`, `erase`, `format`, `set_active` or `flashing lock` for these tests.

**Going back to Android:** hold the power button for 10 to 20 seconds. The images are only in RAM, so the phone then starts as before.
Before the first test, have the ROM's `boot.img` and the PC tools ready all the same, and see Android start normally.

## Stage 0: look, change nothing

In Android, with root (`adb root` or `su`), read the facts the ROM's files cannot tell:

    adb shell cat /proc/cmdline > cmdline.txt
    adb shell cat /proc/iomem > iomem.txt
    adb exec-out su -c 'cat /sys/firmware/fdt' > live.dtb

These hold serial numbers and addresses: do not publish them unedited. In the bootloader (`adb reboot bootloader`):

    fastboot getvar product          # hanoip (confirmed on the phone, 26 December 2026)
    fastboot getvar unlocked         # must be yes to go on (yes on the test phone, 26 December 2026)

Run `tools/check_reservations.py live.dtb ...` before stage 1. A FAIL means: do not go on.

## Stage 1: U-Boot alone

    fastboot boot stage0.img

| Seen | Meaning |
| --- | --- |
| U-Boot's text, "HakiOS: waiting for the host" | Passed |
| Sheared or wrongly coloured text | Stride or format in the device tree is wrong |
| Black screen, but `fastboot devices` finds it | U-Boot runs, the framebuffer address is wrong |
| Black, no USB | It did not start. Photograph, note the time, power button |

Then keep its log: `fastboot oem console > uboot.log`.

## Stage 2: loader and kernel, one core

    fastboot boot stage2.img

Expected, in this order: `XNULOADER`, `display 1080 x 2460 at 9C000000`, a platform line naming hanoip, `jumping to`,
`Darwin Kernel Version 12377.121.6`, `user space: /sbin/launchd, pid 1`. Film the screen; the last line seen says where it stopped.

## Without a computer: kexec

The app [`boot-helper`](../android/boot-helper/README.md) jumps from the running Android into the image of stage 2. Read the risks in
[`android/kexec`](../android/kexec/README.md) first. Stages 1 and 2 before it make a fault easier to find.

## Later: one feature at a time

A feature goes into `features` in `device/hanoip/board.dts` only after its own test passed on the phone.

| Order | Feature | Test | State |
| --- | --- | --- | --- |
| 1 | All 8 cores | `cpus=2`, then `cpus=8` | waiting |
| 2 | Memory | the kernel's memory line against the phone's size | waiting |
| 3 | Buttons | `buttons-pmic`, `buttons=1`: three presses, three log lines | waiting |
| 4 | CPU frequency | `cpufreq-epss`, `cpufreq=1` | waiting |
| 5 | Touch | `touchscreen=-1`, then `touchscreen=1` | driver written, built into the kernel: [DRIVERS.md](DRIVERS.md) |
| 6 | Battery | `pm6150_battery=1` against Android's own numbers; much later `pm6150_battery=2` | changed for this phone, built into the kernel |
| 7 | Vibration | `haptic=1`, `haptic=2`, `haptic=3` | driver written, built into the kernel |
| 8 | Flashlight | `torch=1`, `torch=2`, `torch=3` | changed for this phone, built into the kernel |
| 9 | Speaker | `amp=1`, `amp=2`, then `adsp=7`, `8`, `9` with the DSP's firmware | driver written, built into the kernel |
| 10 | Brightness | `backlight=1`, then `backlight=2` | driver written, built into the kernel |
| 11 | Camera, who is there | `cam=1` | driver written, built into the kernel; no pictures |
| 12 | Wi-Fi | `mpss=1`, then `mpss=1 wlanprobe=8`, with the phone's own firmware | addresses patched, built into the kernel |
| 13 | Bluetooth | `bt=-1`; with the modem running `bt=1`, `bt=2` | wired in `board.dts`, not run |
| 14 | Headphone jack | after the speaker: `adsp=9 jack=1`. Plug headphones in **at arm's length, not in the ears**, quiet sound first; `sysctl kern.hakios.jack_log` says what was seen | driver changed for this phone, built into the kernel |
| 15 | Microphone | `adsp=9 mic=1` (the path is set up and read back, nothing is recorded), then `mic=2` and a recording | driver written, built into the kernel |
| 16 | Sensors | `tools/collect-sensor-files.sh`, then `adsp=4 sns=1` (a list), then `adsp=9 fastrpc=1 sns=2`: turn the phone, cover the light sensor | set up, built into the kernel |
| 17 | GPU | `tools/collect-gpu-files.sh`, then one step at a time: `adreno=3` only reads, `adreno=10` powers half of it and tries its memory, `adreno=12` asks TrustZone, `adreno=21` runs all and switches it off again; `gpu=1` last, at 565 MHz. Watch the heat | driver changed for this phone, built into the kernel |
| Last | Storage | read only first; ask the owner before any write | off |
