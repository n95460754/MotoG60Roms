# Boot helper

An Android app for a rooted Moto G60. It checks root, model, bootloader and battery, and after a yes restarts the phone in its
bootloader. The battery must be over 50 % or charging. It has no permissions, asks `su` only when a button is pressed, and writes to no partition.

**It cannot start HakiOS by itself.** The kernel of PixelOS 17.0-20261209 says `# CONFIG_KEXEC is not set` and
`CONFIG_MODULE_SIG_FORCE=y`: even with root, Android cannot jump to another kernel, nor load a module that would. The other way,
writing to the boot partition, would put Android at risk and is not done here. So a computer sends the image:

    fastboot boot stage0.img

A second Android phone with a USB OTG cable and `fastboot` may do instead. Not tried. Read [TESTING](../../docs/TESTING.md) first.

| Check, 26 December 2026 | Result |
| --- | --- |
| `test/run.sh`: the app in Robolectric with a stand-in for `su` | 11 of 11 |
| On a phone | **not tried** |

`build.sh` builds it. `boot-helper.apk` is signed with a key that is not kept: a later version may ask to remove this one first.
SHA-256: `78cde523edd4123a284c0069692685343b4d113e15468f83391fcc29c33198b4`
