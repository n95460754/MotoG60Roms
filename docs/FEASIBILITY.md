# Feasibility report: XNU on the Moto G60

26 December 2026. "Checked" means done or read here; "reported" means its author says so and it was not verified.

## Verdict

**Feasible for the kernel; the home screen is a long way off.** The SoC is one that HakiOS ports are reported to run on. The
missing parts are this phone's own: its touch controller, its backlight, and above all tests on a real phone.

| Goal | Judgement |
| --- | --- |
| U-Boot and the loader start | Likely. The bootloader takes `fastboot boot`, and the SoC's U-Boot exists |
| The kernel starts, text on the screen | Likely. Same CPU, interrupt controller and timer as the Pixel 4a port |
| Darwin's user space | Possible. The user has to supply Apple's files from an IPSW that matches the kernel |
| Home screen | Possible later. Needs storage or a RAM image, and a touch driver to be usable |
| iOS 16.0.3 exactly | **Not with this kernel**: [IOS-16.0.3.md](IOS-16.0.3.md) |

## The phone (checked in its device tree and kernel source)

- SM7150-AC "sdmmagpie", msm-id 365: 6 Cortex-A55 and 2 Cortex-A76, GICv3, PSCI over SMC, 19.2 MHz timer.
- PM6150 and PM6150L power chips. UFS storage. Adreno 618. WCN3990 for Wi-Fi and Bluetooth.
- 1080 x 2460 LCD in video mode. The three hardware revisions in dtbo differ only in camera supplies, LED current and
  board id, so one package serves them all.

## Has someone done it already?

No working port was found.

- HakiOS's portal lists 105 ports and none is for hanoip. Its forum has no topic on it.
- `LacikaLabs/hakios-xnu-kernel` calls itself a Moto G60 port. Its only branch is an upstream commit and never mentions hanoip.
- `LacikaLabs/HanoipXNU` states "XNU integration: Not started". `HanoipOS` and `HanoipDarwin` hold documents and one host-check
  script.

Nearest relatives, all **reported**: Pixel 4a (`sunfish`, 730G, iOS 27.3), Redmi Note 10 Pro (`sweet`, 732G, 16.7.16),
POCO X3 NFC (`surya`, 732G, 16.5, started from RAM). They are why the SoC side is judged likely to work.

## The way in

    Motorola's bootloader  --fastboot boot-->  U-Boot  -->  HakiOS loader  -->  XNU  -->  launchd
                                               (all in RAM; the boot partitions are not written)

- **`fastboot boot` works on this phone** according to TWRP's official page for hanoip, whose instructions use it. TWRP's own image
  was looked at: header version 3, which is what `tools/mkbootimg_v3.py` makes. The bootloader must be unlocked.
- **U-Boot rather than Mu-Silicium.** Mu-Silicium needs Qualcomm's UEFI drivers taken from the phone's firmware. U-Boot for
  this SoC is open source and builds here.

### A fault found and fixed

With header version 3 the bootloader puts the vendor ramdisk in front of ours. On this ROM it is 1692 bytes. HakiOS's U-Boot
command expects its container at the first byte, so it would have stopped with "nothing known at ...". The fix is
`uefi/u-boot/patches/hakios-ramdisk-v3.patch`. In the emulator, with this ROM's real vendor ramdisk in front, the old
command fails exactly so and the fixed one boots.

## Drivers

| Part | On hanoip | HakiOS |
| --- | --- | --- |
| CPU, GICv3, timer, PSCI | Standard | In the kernel |
| Display | Bootloader's framebuffer | Works through U-Boot, to be confirmed |
| Buttons, clock | PM6150 / PM6150L | `buttons-pmic`, rtc: configured, not listed yet |
| CPU frequency | OSM block | `cpufreq-epss` with the "osm" layout: configured, not listed yet |
| Backlight | PM6150L WLED | Driver written, not yet run: [DRIVERS.md](DRIVERS.md) |
| Touch | Ilitek on SPI, firmware sent by the host at each start | Driver written, not yet run: [DRIVERS.md](DRIVERS.md) |
| Speaker | Awinic aw882xx at I2C 0x34 | A relative exists (`aw88261`; `sweet` has Awinic): adapt |
| GPU | Adreno 618 | Reused from the `sunfish` port, with this phone's memory and speeds |
| Wi-Fi, Bluetooth | WCN3990 | In the `sunfish` port: reuse with this phone's memory addresses: [DRIVERS.md](DRIVERS.md) |
| Storage | UFS | Exists. Stays off until everything before it works |
| Battery, charging | PM6150 | `battery-pm6150` of the `sunfish` port with this phone's cell: not yet run |
| Camera | S5KHM2 or OV64B and three more | The sensors can be asked who they are. Pictures need settings only Motorola's closed libraries have |
| Sensors | The audio DSP runs them, as on the Pixel 4a; the settings files come from the phone | Set up, not run |
| Modem | Not studied in depth | Last |

## Risks to the project

1. No test on the phone yet. Address, stride and pixel format of the framebuffer are the first unknowns.
2. The device tree was read from the ROM, not from a running phone. The bootloader changes it (memory size, panel).
3. Motorola reserves memory at 0xAEFA1800-0xAF0BF7FF that the relatives do not. It is reserved here.
4. HakiOS knows a phone by its framebuffer address. The Pixel 4a has the same one, so a build can hold only one of the two.
5. HakiOS's license terms and Apple's: Apple's files are the user's own to supply and are never published.
