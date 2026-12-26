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
| Speaker | `speaker-aw88258`, **new**: `drivers/speaker/` | Written, tested with a model of the chip, **not compiled**. Needs the audio DSP running |
| Vibration | `haptic-pm6150`, **new**: `drivers/haptic/` | Written, tested with a model of the supply, **not compiled** |
| Backlight | none | PM6150L WLED; darkened in software meanwhile |
| Torch | `torch-pm6150l`, changed | Same module and current (300 mA), but the rear LED is on **channel 0 only**; the Pixel lights two. Patched, **not compiled** |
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

## Vibration

- An ordinary motor on a supply of the PM6150 (`vibrator { }` in `board.dts`): 3544 mV for the first 30 ms, then 3000 mV.
- `haptic=1` looks, `haptic=2` plays one pulse of 50 ms, `haptic=3` is the motor for Darwin.
- Only three registers can be written, each is read back. No run is longer than a second. One failure ends it for the run.

## Flashlight

- `torch=1` looks, `torch=2` lights it once for 2 s, `torch=3` is the light for Darwin.
- The driver's guard against a hot battery needs a battery driver. Until one runs here only the power chip's own
  temperature is watched: keep the light short.

## Speaker

- The Awinic amplifier (chip ID 0x1852) on I2C (`amplifier { }` in `board.dts`). Its sound port is the one the Pixel 4a uses,
  so `sm7150_adsp.c` stays, and this driver takes the place of the Pixel's amplifiers.
- Tuning: the phone's own `/vendor/firmware/aw882xx_spk_reg.bin`, at `fw/` in the RAM disk. Do not commit it.
- `amp=1` looks at the pins, `amp=2` reads the chip's identity: neither needs the audio DSP. Then `adsp=7` (silent), `adsp=8`
  (a quiet tone), `adsp=9` (Darwin's sound). These need the DSP's firmware from the phone and patch 0002.
- **At least 20 dB down, always.** Android protects the loudspeaker with an algorithm in the DSP that is not there under
  HakiOS. Do not raise the ceiling without that protection.
- The chip's one-time memory (registers 0x72 to 0x77) can never be written, whatever the tuning file says.
- With this feature listed, the Pixel's microphone chip and headphone jack are left alone: those pins are something else here.

## Tests of these two

```
gcc -std=gnu11 -Wall -Wextra -g -fsanitize=address,undefined tests/pm6150_vibrator_test.c -o /tmp/v && /tmp/v
gcc -std=gnu11 -Wall -Wextra -g -fsanitize=address,undefined tests/aw88258_test.c -o /tmp/a && /tmp/a [aw882xx_spk_reg.bin]
```

26 December 2026: all ok, 22 checks for the vibration and 26 for the speaker, three of them with a
real tuning file. The models were written from the same source as the drivers: a misreading of it would not show.
The flashlight's change has no test of its own.

## Into the kernel tree

On `lopro104/hakios_kernel_google_sunfish` at `0e73d73`: copy the files of `drivers/touch`, `drivers/haptic` and
`drivers/speaker` to `drivers/board/`, `device/hanoip` to `arch/arm64/boot/dts/hanoip`, and apply `patches/kernel/0001` to `0003`
in order. They apply cleanly, and `tools/boards.py check` and `tools/kconfig.py check` pass, also with the new features listed.

Left: compile it. Neither the drivers nor the patches have been through a compiler with the kernel's headers. Then stage by
stage on the phone.
