# Boot helper

An Android app for a rooted Moto G60. It checks root, model, bootloader and battery (over 50 % or charging), and after a yes does
one of two things. It has no permissions, asks `su` only when a button is pressed, and writes to no partition.

**Start** goes from Android straight to HakiOS (`stage2.img`, in the app: U-Boot, loader, XNU kernel and a small test program that
writes text), without another device. That is not iOS: there are no icons and no apps. It needs a kernel with kexec, and
PixelOS 17.0-20261209 has none: there the button stays locked and says so. The kernel and the risks: [`kexec`](../kexec/README.md).
The outcome of a start that failed is kept in the app's own folder and shown at the next check.

**Restart in the bootloader** works with any kernel. A computer then sends the image:

    fastboot boot stage0.img

A second Android phone with a USB OTG cable and `fastboot` may do instead. Not tried. Read [TESTING](../../docs/TESTING.md) first.

| Check, 26 December 2026 | Result |
| --- | --- |
| `test/run.sh`: the app in Robolectric with a stand-in for `su` | 16 of 16 |
| On a phone | **not tried** |

`build.sh` builds it. It needs `stage2.img` from `tools/make_image.sh`.
Inside: that image ([kernel, its source and licences](../../build/kernel-hanoip/README.md), U-Boot from `uefi/u-boot`, GPL-2.0) and `hakios-start` (GPL-2.0, `../kexec`, linked with glibc, LGPL-2.1).
`boot-helper.apk` is signed with a key that is not kept: a later version may ask to remove this one first.
SHA-256: `b39b30d0035746fa880d223991673067d7f938974fd02a14f402b23fa04bb550`
