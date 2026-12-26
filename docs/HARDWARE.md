# hanoip's hardware values and their sources

**DT**: the ROM's tree (base from `vendor_boot`, overlay from `dtbo`, PixelOS 17.0-20261209 (also on the test phone), SHA-256 checked against the release).
**K**: Motorola's 4.14 kernel source, `android_kernel_motorola_sm6150`. None was read on a running phone.

| What | Value | Source |
| --- | --- | --- |
| Interrupt controller | dist 0x17a00000, redist 0x17a60000 | DT |
| Cores | 8, number at bit 8; 0-5 small, 6-7 big | DT |
| Timer | PPI 1 2 3 0, 19.2 MHz; virtual = PPI 3 = interrupt 19 | DT |
| UFS | 0x01d84000 | DT |
| SPMI | core 0x0c440000, cnfg 0x0c40a000, obsrvr 0x0e600000, chnls 0x0c600000 | DT |
| TSENS | 0x0c263000, 0x0c265000 | DT |
| GCC, DISPCC, DSI0 | 0x00100000, 0x0af00000, 0x0ae94000 | DT |
| Display clock offsets | 0xb00c; 0x3000, 0x2080, 0x2004, 0x200c | K: gcc-, dispcc-sdmmagpie.c, sdmmagpie-gdsc.dtsi |
| TLMM tiles | west 0x03500000, north 0x03900000, south 0x03d00000 | K: pinctrl-sdmmagpie.c |
| CPU frequency (OSM) | 0x18323000 and 0x18325800, 0x1400 each | DT: cpucc@18321000 |
| Power, volume down | PM6150, slave 0, 0x800 | DT |
| Volume up | PM6150L GPIO2 | DT |
| RTC | PM6150, 0x6000 | DT |
| Panel | Tianma ILI7807S, 1080 x 2460, video mode; light from the PM6150L's WLED | DT |
| Framebuffer | region 0x9c000000, 0x1700000 bytes | DT. **To confirm on the phone** |
| Touch | Ilitek, SPI at 0x00a80000 (SPI 0x161), 12 MHz, reset GPIO 8, interrupt GPIO 9; bus pins 59-62; clocks 0x1800c, 0x18010, 0x18014, votes 18-22 of 0x5200c | DT, gcc-sdmmagpie.c, pinctrl-sdmmagpie.c |
| Speaker amplifier | Awinic aw882xx, I2C 0x34, reset GPIO 43, interrupt GPIO 91 | DT |
| Panel light | WLED of the PM6150L, slave 5, 0xd800 and 0xd900; 27 to 4095 | DT |
| Battery | 6000 mAh, curves and temperature zones | DT: qcom,ATL466271_6000mAh, qcom,mmi-temp-zones |
| Bluetooth | UART 0x0088c000, pins 38-41 (south tile), interrupt 604; clocks 0x17004, 0x17008, 0x173c0, votes 9 8 6 7 13 of 0x5200c | DT, gcc-sdmmagpie.c, pinctrl-sdmmagpie.c |
| Wi-Fi supplies | PM6150 L9; PM6150L L1, L2, L10, L11 | DT: icnss |
| Compute DSP's memory | 0x93900000, 0x1e00000, no-map | DT |
| Jack and microphone codec | WCD937x on SoundWire, reset pin 24, microphone supplies 2800 mV, headset 116 to 2700 mV | DT: qcom,wcd937x_codec, qcom,cdc-micbias1-mv to 3, qcom,msm-mbhc-hs-mic-min- and max-threshold-mv |
| Main microphone | Codec input AMIC3, supply 3, converter 2; DSP port 0xb037 | mixer_paths.xml: amic3, handset-mic; kernel: wcd937x.c, tx-macro.c |
| Sensors | On the audio DSP; ICM4x6xx or LSM6DSO, TMD2755, AK991x or MMC56x3x | the vendor files' etc/sensors/config |
| Cameras: I2C pins, clock, reset | 0: 17/18, MCLK0, 23. 1: 27/28, MCLK2, 25. 2: 19/20, MCLK3, 26. 3: 19/20, MCLK1, 24 | DT: qcom,cam-sensor@0 to @3 |
| Debug UART | 0x00a88000 | DT |
| Boot image | header 3, 4096-byte pages, separate vendor_boot; 64 MiB boot partition | ROM images, BoardConfig.mk |

`platform { io-base, io-size }` is the window the other Snapdragon 7-series ports use, not a value of the tree.
The "osm" register layout is taken from the Pixel 4a port's report on the same SoC.

## Wrong guesses of the generator, corrected

`tools/boards.py new` started the package. These it had wrong or could not back up:

- `pins { tlmm = 0x62b40000 }`: the audio subsystem's pins, not the TLMM.
- `buttons { pon = 0x408 }`: the PM6150L's power-on block, which has no keys. It is 0x008.
- `mic { codec-reset = 29 }`: no source found. Removed.
- The panel was named as the "simulator" one.

## GPU speeds

From `qcom,gpu-pwrlevel-bins`, the same in EVT1, DVT1 and DVT2; the number is in the fuses (0x41a0 from 0x780000, 8 bits from bit 21).

| Number | Fastest |
| --- | --- |
| 0, 172 | 825 MHz |
| 167 | 800 MHz |
| 146 | 700 MHz |
| 128 | 610 MHz |

Voltage levels: `gpucc-sdmmagpie.c` in Motorola's kernel. Memory for the signed firmware: `gpu_region@97715000`, 0x2000.

## Memory

`tools/check_reservations.py` holds U-Boot's tree against the phone's 22 fixed regions; all three revisions pass. Two differ from
the Pixel 4a: `removed_region` is larger (0x4100000), and Motorola adds 0xaefa1800, 0xaefa2000, 0xaefd2000 and ramoops at
0xaf000000.
