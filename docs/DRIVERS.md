# Drivers

Nothing here has run on the phone. "Same wiring" means that the phone's device tree and Motorola's kernel source were
compared with what the driver expects.

The drivers come from the Pixel 4a port of HakiOS, `lopro104/hakios_kernel_google_sunfish` at `0e73d73`: the same SoC
(SM7150) and the same XNU (12377.121.6). They are not copied here. Read that repository's licences before publishing a build.

| Part | Driver | On hanoip |
| --- | --- | --- |
| Touch | `touch-ili7807s`, **new**: `drivers/touch/` | Written. Its protocol part is tested with a model of the chip. The kernel part has **not been compiled** |
| Buttons | `buttons-pmic` | Same wiring, in `board.dts` |
| CPU frequency | `cpufreq-epss`, "osm" layout | In `soc.dtsi` |
| GPU | `gpu-a618` | Same GPU. **Memory address differs**, see below |
| Battery | `battery-pm6150` | Same chip. Its charge curves are the Pixel's cell: the percentage will be off |
| Bluetooth | `bluetooth-wcn-uart` | Same serial engine (0x88c000), interrupt (604), clocks and pins (38-41). Supplies still to compare |
| Wi-Fi | `wifi-wcn3990` | Same radio. **Memory addresses differ**. The board data file has to be this phone's |
| Audio DSP | `sm7150_adsp` | **Memory address differs** |
| Speaker | none | Awinic aw882xx at I2C 0x34, reset GPIO 43, interrupt GPIO 91. The Pixel has a Cirrus chip |
| Vibration | none | The PM6150's own vibrator supply (`qcom,qpnp-vibrator-ldo`, 0x5300). The Pixel has a TI chip |
| Backlight | none | PM6150L WLED; darkened in software meanwhile |
| Torch | `torch-pm6150l` | Same module (0xd300). Which LED is on which channel, and at what current, still to compare |
| Camera | `camera-sm7150` | Same SoC blocks, other sensors: needs work |
| Storage | UFS | Exists. Off on purpose |

## Do not switch the Pixel's drivers on as they are

They have the Pixel 4a's reserved memory written into them. On this phone those addresses belong to something else, and the
drivers put firmware there and hand it to TrustZone. From the device tree of PixelOS 17.0-20261209:

| Used by | Pixel 4a's driver | hanoip |
| --- | --- | --- |
| Modem (`MPSS_MEMORY`) | 0x8b000000, 0x9800000 | 0x8b000000, **0x8400000** |
| Audio DSP (`ADSP_MEMORY`) | 0x96b00000, 0x2200000 | **0x95700000, 0x1e00000** |
| Video (`FW_MEMORY`) | 0x94800000, 0x500000 | **0x93400000**, 0x500000 |
| Wi-Fi (`WLFW_MSA_ADDR`) | 0x98d00000, 0x200000 | **0x97500000, 0x180000** |
| Packet engine (`IPA_FW_MEMORY`) | 0x98f80000, 0x10000 | **0x97700000**, 0x10000 |
| GPU (`ZAP_MEMORY`) | 0x98f95000, 0x2000 | **0x97715000**, 0x2000 |
| Modem's file area (`RMTFS_ASSIGN_PHYS`) | 0xfde01000 | no fixed address: `qcom,rmtfs_sharedmem` says only 0x200000 bytes, placed at run time. Wi-Fi waits for a solution |

`patches/kernel/0002-hanoip-memory.patch` puts hanoip's values in, all but the last row. With it the build is for hanoip only,
not for a Pixel 4a.

## The touch driver

- Wiring: `touch { }` in `device/hanoip/board.dts`.
- Firmware: the chip has no flash, so it is sent at every start. The file is Motorola's: take
  `/vendor/firmware/FW_ILITEK_TDDI_TM.bin` from your own phone and put it at `fw/` in the RAM disk. Do not commit it.
- `touchscreen=-1` only looks at clocks and pins. `touchscreen=1` starts it.
- Before sending anything it checks that the chip says ILI7807. After sending, the chip's own checksum must match.
- Test: `gcc -std=gnu11 -Wall -Wextra -g -fsanitize=address,undefined tests/ili7807s_test.c -o /tmp/t && /tmp/t [FILE]`

Result, 26 December 2026: all 16 checks ok, two of them with a real `FW_ILITEK_TDDI_TM.bin` (from TWRP for hanoip): its
four block checksums match and it is made for a 1080 x 2460 panel. The model of the chip was written from the same source as
the driver, so a misreading of that source would not show.

To put it into the Pixel 4a kernel tree at `0e73d73`: copy `drivers/touch/ili7807s.c` and `ili7807s_protocol.h` to
`drivers/board/`, `device/hanoip` to `arch/arm64/boot/dts/hanoip`, and apply `patches/kernel/0001` and `0002`.
`tools/boards.py check` and `tools/kconfig.py check` pass on that tree with the first patch, also with `touch-ili7807s` listed.

Left: compile it. Neither the driver nor the patches have been through a compiler with the kernel's headers. Then stage by
stage on the phone.
