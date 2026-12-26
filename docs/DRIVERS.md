# Drivers

Nothing here has run on the phone. "Same wiring" means that the phone's device tree and Motorola's kernel source were
compared with what the driver expects.

The drivers come from the Pixel 4a port of HakiOS, `lopro104/hakios_kernel_google_sunfish` at `0e73d73`: the same SoC
(SM7150) and the same XNU (12377.121.6). They are not copied here. Read that repository's licences before publishing a build.

| Part | Driver | On hanoip |
| --- | --- | --- |
| Touch | `touch-ili7807s`, **new**: `drivers/touch/` | Written. Its protocol part is tested with a model of the chip. The kernel part passes the compiler's check |
| Buttons | `buttons-pmic` | Same wiring, in `board.dts` |
| CPU frequency | `cpufreq-epss`, "osm" layout | In `soc.dtsi` |
| GPU | `gpu-a618` | Same GPU, other speeds. **Memory address differs**. Needs this phone's firmware: `tools/collect-gpu-files.sh` |
| Battery | `battery-pm6150`, changed: `drivers/battery/` | This phone's 6000 mAh cell and charging limits written in, tested alone. Passes the compiler's check |
| Bluetooth | `bluetooth-wcn-uart` | Same serial engine (0x88c000), interrupt (604), clocks and pins (38-41), same supplies. In `board.dts`. Needs the modem running and this phone's own firmware |
| Wi-Fi | `wifi-wcn3990` | Same radio, same five supplies. Memory addresses patched, the modem's file area in a new place. The board data file has to be this phone's |
| Audio DSP | `sm7150_adsp` | **Memory address differs** |
| Speaker | `speaker-aw88258`, **new**: `drivers/speaker/` | Written, tested with a model of the chip, passes the compiler's check. Needs the audio DSP running |
| Headphone jack | `jack-wcd937x`: the Pixel's `sm7150_jack.c`, changed | Same codec, addresses, pins and interrupt. The microphone supply is 2.8 V here (2.7 there), and the limits that tell a headset from headphones differ. Passes the compiler's check |
| Microphone | `mic-wcd937x`, **new**: `drivers/audio/` | Written, tested with a model of the codec and its bus, passes the compiler's check. The Pixel's microphone chip is not in this phone |
| Sensors | `sensors-sm7150` | The audio DSP runs them, as on the Pixel. Same channels. Needs this phone's own settings files: `tools/collect-sensor-files.sh` |
| Vibration | `haptic-pm6150`, **new**: `drivers/haptic/` | Written, tested with a model of the supply, passes the compiler's check |
| Brightness | `backlight { type = "wled" }`, **new**: `drivers/backlight/` | Written, tested with a model of the chip, passes the compiler's check |
| Torch | `torch-pm6150l`, changed | Same module and current (300 mA), but the rear LED is on **channel 0 only**; the Pixel lights two. Patched, passes the compiler's check |
| Camera | `camera-look`, **new**: `drivers/camera/` | Finds the four sensors and says who they are. **No pictures.** Tested with a model, passes the compiler's check |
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
| Modem's file area (`RMTFS_ASSIGN_PHYS`) | 0xfde01000 | no fixed address: `qcom,rmtfs_sharedmem` says only 0x200000 bytes, placed at run time. **Chosen here: 0x93901000**, see Wi-Fi |

`patches/kernel/0002-hanoip-memory.patch` puts hanoip's values in, `0004` the last row's. With them the build is for hanoip only,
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
- With this feature listed, the Pixel's microphone chip is left alone: its pins are something else here.
- No driver of the jack or the microphone starts unless its own feature is listed too.

## Headphone jack

- The WCD937x codec, on the audio DSP's SoundWire bus (`wcd937x { }` in `board.dts`). `jack=1` with `adsp=9`: the sound goes to the
  plug while one is in. `jack=0`, as in `board.dts` for the first runs, switches it off.
- 116 to 2700 mV on the plug's microphone ring: a headset. Anything else: headphones. Only its sound is used: **the microphone of a headset is not**.
- The buttons on a headset's cable do nothing.
- The volume (-14 dB at most) and the volume levelling in the codec are the Pixel 4a's; Motorola leaves the levelling off. How loud
  that is here is not known: do the first test with the headphones out of your ears.

## Microphone

- One microphone, the one Android uses for calls and recordings (`handset-mic`: the codec's third input, supply 3). The others are not used.
- `mic=1` sets the way from the microphone to the DSP up for a second, reads it back and undoes it: nothing is recorded. `mic=2` is the
  microphone for Darwin. Off without either.
- The jack and the microphone share one bus, so one thread does both. It switches the microphone off when no program has it open.
- Twelve of the codec's registers can be written. A step that fails undoes all of it.

## Sensors

- Motion, light, proximity and compass hang on the audio DSP, which runs their drivers itself. HakiOS gives it files and asks it
  for values: nothing about a sensor chip is written in the kernel.
- The files are this phone's: `tools/collect-sensor-files.sh OUT` copies them from Android over USB. It only reads, and says what is missing.
  Do not commit them.
- `sns=1` lists what the DSP offers. `fastrpc=1 sns=2` are the sensors for Darwin, with HakiOS's `hakios-fastrpc` and `hakios-sensors` running.
- Which way is up comes from those files. Whether it is right on this phone can only be seen on the phone.
- The factory's calibration is in a partition that needs root to read. It is not copied: the values may be a little off.

## GPU

- The Pixel 4a has the same Adreno 618 and its driver was started there, through U-Boot: 21 steps, from looking at the clocks to the
  3D core writing a word on command. Compared with this phone's device tree (the same in EVT1, DVT1 and DVT2): registers, chip
  number, clocks, fuse and streams are the same. Two things differ:
  - the memory for the signed firmware (`0002`, above);
  - the speeds. The tree offers this phone's chips up to 610, 700, 800 or 825 MHz, by a number in the fuses. The driver knew
    up to 700. `drivers/gpu/adreno_a618_speeds.h` adds 800 and 825 MHz, with at least the voltage level Motorola's kernel gives.
- It starts at 565 MHz, which every one of these chips can do. More only with `adreno_speed=6` to `10`, and never past the chip's own limit.
  800 and 825 MHz have not been run on any phone.
- `adreno=N` does steps 1 to N, says what it touches before it does, and switches it all off again. `gpu=1` does all and leaves it on.
- The files are this phone's: `tools/collect-gpu-files.sh OUT` copies them over USB. It only reads, and checks them as the driver would.
  Do not commit them. TrustZone checks the signature of `a615_zap`: another phone's may be refused.
- **Not done: drawing.** For iOS to draw with the GPU it also needs HakiOS's Metal plug-in (`components/metal/plugin`, `CHIP=618`,
  `metal=1`) in the root. It has not been built here. Until then the processor draws.

## Brightness

- The panel's LEDs hang on the PM6150L's WLED (`backlight { }` in `board.dts`), 12 bits, 27 to 4095 as Android has it.
- `backlight=1` looks at the registers, `backlight=2` sets the brightness. Off without either.
- Eight registers can be written, each is read back. Changes go in small steps. A short or an overvoltage reported by the chip
  switches the light off and ends it for the run. At the end the light is left at half for whatever starts next.

## Battery

- `pm6150_battery=1` reads voltage, current, temperature and says what the charger may do. It sets nothing on the charger but
  one bit: a USB input left switched off by an earlier run is switched on again.
- `pm6150_battery=2` also keeps the charging current to the limits. It only ever lowers what the bootloader set, and puts it back at the
  end of the run.

| Battery | May take |
| --- | --- |
| below 0 C | nothing (Motorola still allows 1164 mA) |
| 0 to 10 C | 3000 mA, 1150 from 4150 mV |
| 10 to 15 C | 3000 mA |
| 15 to 45 C | 3600 mA |
| 45 to 60 C | 3000 mA, nothing from 4150 mV |
| from 60 C | nothing |
| temperature not known | 1000 mA |

- The percentage is an estimate. The cell's resistance is **not measured**: the values lean to a percentage too low. The curves are of one of the
  two makers' cells; the other's are within 29 mV.
- These limits are untested on the phone. Do not charge it under HakiOS while nobody is watching.

## Bluetooth

- `bt=-1` looks, `bt=1` starts and identifies the chip, `bt=2` is Bluetooth for Darwin.
- The chip answers only once the modem runs (`mpss=1`), so `bt_delay=60`.
- Firmware from your own phone (`crbtfw21.tlv`, `crnv21.bin`), at `fw/` in the RAM disk. Do not commit it.

## Wi-Fi

- `mpss=1 wlanprobe=8`. The driver starts the modem's processor first: its firmware comes from your own phone (`/hakios/fw/modem/`,
  `rmtfs/`, `tftp/`), and the radio's calibration as `/hakios/fw/wlan/bdwlan-hanoip.bin`. Do not commit any of it: these files belong to
  this one phone.
- The modem's file area: this phone's tree gives it no address. It is put into the compute DSP's reserved memory (0x93900000, 30 MB),
  which this kernel never starts. HakiOS does the same on another Snapdragon. **Whether TrustZone accepts it here is not known**;
  if it refuses, Wi-Fi and Bluetooth do not start.

## Camera

- `cam=1` powers each of the four sensors up in turn, asks its number, powers it down. `cam_sensor=0` to `3`: that one only.
- Nothing is written to the sensors, and nothing but its address is sent to the calibration memory beside them.
- **No pictures**: each sensor needs hundreds of settings to make one. They are in Motorola's closed libraries, not in any source.
  Without them the camera cannot be finished.

## Tests of the others

```
gcc -std=gnu11 -Wall -Wextra -g -fsanitize=address,undefined tests/pm6150_vibrator_test.c -o /tmp/v && /tmp/v
gcc -std=gnu11 -Wall -Wextra -g -fsanitize=address,undefined tests/aw88258_test.c -o /tmp/a && /tmp/a [aw882xx_spk_reg.bin]
gcc -std=gnu11 -Wall -Wextra -g -fsanitize=address,undefined tests/wled_test.c -o /tmp/w && /tmp/w
gcc -std=gnu11 -Wall -Wextra -g -fsanitize=address,undefined tests/pm6150_battery_test.c -o /tmp/b && /tmp/b
gcc -std=gnu11 -Wall -Wextra -g -fsanitize=address,undefined tests/camera_look_test.c -o /tmp/c && /tmp/c
gcc -std=gnu11 -Wall -Wextra -g -fsanitize=address,undefined tests/wcd937x_mic_test.c -o /tmp/m && /tmp/m
tests/collect_sensor_files_test.sh
gcc -std=gnu11 -Wall -Wextra -g -fsanitize=address,undefined tests/adreno_a618_speeds_test.c -o /tmp/g && /tmp/g
tests/collect_gpu_files_test.sh
```

26 December 2026: all ok: 22 checks for the vibration, 26 for the speaker (three with a real tuning file), 25 for the
brightness, 19 for the battery's limits and curves, 11 for the camera, 26 for the microphone and the plug's voltages, 7 for the sensor files' collector
(with a stand-in for the phone), 7 for the GPU's speeds and 8 for its files' collector. The models were written from the same source as the drivers: a misreading of it would not show.
The flashlight's change has no test of its own, nor have the jack's sound, the sensors, the memory address of Wi-Fi and the wiring of Bluetooth.

Of the kernel tree's own host tests, those for the brightness, battery, camera, modem, board and driver list pass with the patches (118
scenarios), as do its board, tool and Kconfig tests. They found that patches 0001 to 0003 had left the tree's documents
and one table behind; `0004` puts that right. With `0005` the tests for the audio DSP, the sound
device, the microphone device, boards and driver list (85 scenarios) and the board and tool tests pass. With `0006` those for
the GPU driver the kernel shares between phones and the driver list (20 scenarios) and the board and tool tests pass; the A618's own 21 steps have no test
without a phone.

## Into the kernel tree

On `lopro104/hakios_kernel_google_sunfish` at `0e73d73`: copy the files in all directories of `drivers/`
to `drivers/board/`, `device/hanoip` to `arch/arm64/boot/dts/hanoip`, and apply `patches/kernel/0001` to `0006`
in order. They apply cleanly, and `tools/boards.py check` and `tools/kconfig.py check` pass, also with the new features listed.

`kernel/syntax-check.sh` with Apple's XNU 12377.121.6, 26 December 2026: ok, 140 files compile (syntax, types, formats), all
the drivers above among them. Its first run found a missing include in the brightness and vibration drivers; both are fixed.
It leaves out 21 files that need the real build, `loader_return.c` among them, which `0004` changes, and 22 C++ files. It
links nothing.

`kernel/build.sh`, the same day: exit 0, all of them in the kernel ([the build](../build/kernel-hanoip/README.md)), which starts in
QEMU. `kernel/verify.sh` fails on `0006-bsd-process.patch`, as it does on HakiOS untouched.

Left: stage by
stage on the phone.
