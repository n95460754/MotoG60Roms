# RAM-only boot: nothing on the phone's storage

The Pixel 8a port already *boots* from RAM (`fastboot boot`), but its macOS **root** lives in a window of the
`userdata` partition (flashed once), plus a persistent home, swap and a log window on flash.

This port keeps **everything in RAM**. The phone's UFS is never opened: no flashing, no wiped Android data, and
a reboot brings back the untouched Android. The price: every boot starts clean, and RAM is tight.

## Boot chain

```
PC: fastboot boot hanoip-macos-ram.img          (one image, nothing written to flash)
 └─ ABL (Motorola's bootloader) loads the image into RAM
     └─ Mu-Silicium UEFI for hanoip               (uefi-hanoip/, derived from surya: same SM7150-AC)
         └─ UniXNU menu -> DarwinBoot
             ├─ expands the AKSPRS01 root image into a RAM window   (scripts/pack-ramroot.py)
             ├─ describes it in the ADT /chosen/memory-map as "RAMDisk" (make-akita-adt.py --data-ramdisk)
             └─ XNU (built without PAC, pacfix'ed kexts, a76emu trap handler)
                 └─ NativeRamBlock publishes the RAM window as a disk -> root = BaseSystem in RAM
                     ├─ /private, /Users, /var: tmpfs (in RAM, lost at reboot)
                     └─ no swap (there is no disk to swap to): memory compression only
```

What changes compared with the Pixel port:

| Pixel 8a (akita) | Moto G60 (hanoip), RAM-only |
|---|---|
| `NativeUfs` + root window in `userdata` | `NativeRamBlock` only (already in UniXNU); **no UFS driver needed** |
| `AkitaDataDisk`: persistent home + swap on flash | tmpfs home, no swap |
| Log window: last 32 MiB of `userdata`, read back by DarwinBoot | **retained-RAM log** (below) + live log over USB |
| full macOS root (22 GiB) on flash | **pruned root**, must fit in RAM next to the running system |

## The two limits

1. **How big one `fastboot boot` image may be.** `fastboot getvar max-download-size`
   (`scripts/check-hanoip.sh`): **768 MiB on the tested XT2135-2** (805306368). The image holds UEFI + kernelcache + the packed root.
   The Pixel's ABL also hung on large *compressed kernel fields* (~155 MB); the Pixel port solved it by sending
   only non-zero pages (AKSPRS01). Find the G60's ABL limit the same way: grow a test payload until it stops.
2. **How much RAM there is.** 6 GiB minus Qualcomm/Motorola carve-outs (modem, TZ, ADSP, display...).
   `tools/dtb-to-memorymap.py stock.dtb` prints the largest free run: DarwinBoot hands XNU that run, and the
   expanded root takes its share of it.

`scripts/pack-ramroot.py root.img -o root.sparse --download-limit <max-download-size> --ram <largest run>`
checks both and refuses a root that would leave macOS less than ~2 GiB to work in.

### Budget (6 GiB phone; measured: largest usable run ~5.3 GiB from 0xAF0C0000, docs/device-report.md)

| | MiB |
|---|---|
| DRAM | 6144 |
| carve-outs (modem/PIL ~220, TZ/QTEE ~45, display 24, HYP, SMEM...) | ~ -400 |
| UEFI leftovers, DarwinBoot, kernelcache + kexts | ~ -250 |
| **left for root + running system** | **~5500** |
| expanded RAM root (pruned BaseSystem + the apps you want) | 1200-2000 |
| running macOS (kernel heaps, WindowServer, launchd, apps), no swap | >= 2048 |

So: a **Recovery-class** system (BaseSystem: Terminal, Disk Utility, Safari-in-Recovery, Finder-like apps added on
top) fits. The full 22 GiB macOS system of the Pixel port does **not**, and never will on 6 GiB.

## Measured: macOS 27.3 BaseSystem as the RAM root (Dec 2026)

`BaseSystem` of `UniversalMac_27.3_26C5035r_Restore.ipsw` (`022-22253-021.dmg.aea`, 1,248 MiB, AEA1), decrypted
on Linux with blacktop's `ipsw fw aea` (key from Apple's public key service), UDIF decoded with UniXNU's
`scripts/unixnu/udif.py`:

| | |
|---|---|
| raw disk (GPT + APFS) | **1,752 MiB** |
| AKSPRS01 packed (zero pages dropped) | 1,663 MiB (94.9% of pages are used) |
| zlib-6 estimate | ~1,270 MiB (the files inside are already APFS-compressed) |
| RAM after root + kernel (5,391 MiB run) | ~3,479 MiB: **fits** |
| one `fastboot boot` (768 MiB) | **does not fit**, even compressed |

**Decision: a second fastboot, inside our UEFI.** Motorola's ABL limits one download to 768 MiB, but our UEFI
already carries Qualcomm's USB device stack (`UsbfnDwc3Dxe`, which produces the standard
`EFI_USBFN_IO_PROTOCOL`). A small UEFI app ("RamFastboot") speaks the fastboot protocol over it, with a download
buffer allocated from the 5.3 GiB free run, so the PC sends the RAM root with the ordinary `fastboot` tool:

```
fastboot boot Mu-hanoip.img            # Motorola ABL: UEFI + kernel (small)
fastboot stage basesystem.sparse       # our UEFI's fastboot: the RAM root, no 768 MiB limit
fastboot continue                      # DarwinBoot gets the root as RAMDisk, boots XNU
```

Still RAM only: nothing is written to the phone's storage. Pruning the root stays useful for the RAM budget.

## Making the root small

Start from the BaseSystem of the macOS 26.5 IPSW (what the Pixel port's Recovery stage used) and remove what a
RAM-only phone cannot use: other languages (`*.lproj` except en/bg), Siri/ML models, printer drivers, fonts beyond
`Fonts/Base`, installer payloads. Keep the dyld shared cache **sub-caches** that the kept binaries need. Every
removed MiB is a MiB of RAM the running system gets back.

## Logs without storage

There is no flash to write a log window to. Two channels instead:

1. **Live, over USB** (the main one). The G60's USB controller is a DWC3, the same IP as the Pixel's, so the Pixel
   port's USB gadget driver (`AkitaUsbGadget.h`, CDC-ECM, `en0` at 169.254.7.2, SSH) ports with a new base address
   (`0x0A600000`) and Qualcomm PHY setup. From the PC: `ssh` and a kernel log stream.
2. **Retained RAM** (for crashes). The G60 already has Android's `ramoops` region at **`0xAF000000` (766 KiB)**,
   which pstore uses precisely because it survives a *warm* reset. Have the kernel copy its log ring there and
   DarwinBoot print it on the next `fastboot boot`. Still worth one test from UEFI: write a pattern, warm-reset,
   read it back. (On the Pixel RAM did *not* survive; on Qualcomm it usually does.)

The RAM disk window must avoid `0xAEFA1000..0xAF0C0000` (Motorola's debug regions, incl. ramoops): DarwinBoot
takes the largest run from the UEFI memory map, where the `MMI Debug` row keeps it out.

## What persists

Nothing on the phone. To keep a file, copy it to the PC over the USB network (`scp`). That is the deal of a
RAM-only system, and also what makes it safe: a reboot always returns to the stock Android, untouched.
