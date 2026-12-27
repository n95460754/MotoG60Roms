# Boot helper

An Android app for a rooted Moto G60. It checks root, model, bootloader and battery (over 50 % or charging), and after a yes does
one of two things. It has no permissions, asks `su` only when a button is pressed, and writes to no partition.

**Restart into HakiOS** goes from Android straight to HakiOS (`stage2.img`, in the app: U-Boot, loader, XNU kernel and a small test
program that writes text), without a computer. That is not iOS: there are no icons and no apps. The next restart brings Android back.
PixelOS's kernel has no kexec, so the app loads it as a module, [`hakios_kexec-*.ko`](../kexec/README.md), into memory only. There
is one for PixelOS 17.0-20261125 and one for 17.0-20261209. With any other version the button stays locked and says so.
The outcome of a start that failed is kept in the app's own folder and shown at the next check.

**Report of the last attempt** only reads: the tool's log, the restart reason and the end of the old kernel's log in `/sys/fs/pstore`,
and what the jump, U-Boot and the loader wrote behind it.
It is shown and copied, and sent nowhere. Lines that look like serial numbers, IMEI, network names or addresses are left out.

**Restart in the bootloader** works with any kernel. A computer then sends the image:

    fastboot boot stage0.img

A second Android phone with a USB OTG cable and `fastboot` may do instead. Not tried. Read [TESTING](../../docs/TESTING.md) first.

| Check, 27 December 2026 | Result |
| --- | --- |
| `test/run.sh`: the app in Robolectric with a stand-in for `su` | 19 of 19 |
| On a phone, 1.4 on PixelOS 17.0-20261125 | the check works, and rightly locked the start: 1.4 had no module for it. |
| On the same phone, 1.5, start pressed | the phone restarted and PixelOS came back, not HakiOS. The report of 1.6 showed the cause: [a NULL pointer in the module](../kexec/README.md) |
| 1.7, with that corrected | PixelOS came back: [a bug of its own kernel](../kexec/README.md) struck while Android was ending, before the corrected part |
| 1.9, guarded against that (from 1.8), and seeing the charger's cable at once | Android ended, the screen was taken over, the drivers went off; the other processors did not stop, stripes on the screen, and PixelOS came back |
| 1.10, which tries that again and asks for the display's full speed | **the first jump out of Android**: `one processor left, watchdog off`. Then about 20 seconds of black screen, and PixelOS after a restart. Nothing shows whether U-Boot ran |
| 1.11, which also logs what comes after the jump | **not tried** on a phone |

`build.sh` builds it. It needs `stage2.img` from `tools/make_image.sh` and the module from
`../kexec/build_kernel.sh`.
Inside: that image ([kernel, its source and licences](../../build/kernel-hanoip/README.md), U-Boot from `uefi/u-boot`, GPL-2.0) the module and `hakios-start` (GPL-2.0, `../kexec`, linked with glibc, LGPL-2.1).
`boot-helper.apk` is signed with a key that is not kept: a later version may ask to remove this one first.
SHA-256: `18cdf1cfc698f2f74031cba50ecc62a2b9b8f9d0615d547bd7c560adb92cb107`
