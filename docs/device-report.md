# Device report: tested phone

From `fastboot getvar all` on the tested phone (serial number, IMEI and CID removed).

| Field | Value | What it means for the port |
|---|---|---|
| product / sku | `hanoip` / `XT2135-2` (Europe, `reteu`) | exactly the target of `uefi-hanoip` |
| securestate | `flashing_unlocked` | `fastboot boot` of our own image is allowed |
| secure | `yes` | secure boot is fused: only an unlocked bootloader runs unsigned images |
| kernel | `uefi` | Motorola's ABL is the UEFI-based Qualcomm one (MBM-3.0) |
| cpu | `SM7150 1.0` | Cortex-A76/A55, no PAC (docs/pac-less-cpu.md) |
| ram | `6GB SAMSUNG LP4x` | the whole RAM budget of docs/ram-only-boot.md |
| ufs | `128GB SAMSUNG KM2V8001CM` | never used (RAM-only) |
| max-download-size | `805306368` = **768 MiB** | upper bound for UEFI + kernelcache + packed RAM root |
| primary-display | `tm_ili7807s_fhd_vid` | Tianma panel, Ilitek ILI7807S (TDDI: display + touch in one IC), video mode |
| build | Android 12, `S2RI32.32-20-7`, kernel 4.14.190 | the DTB to read comes from this build's `boot.img` |
| current-slot | `a` | |

## Still needed

* The DTB (memory carve-outs): `python3 tools/dtb-to-memorymap.py boot.img` works directly on the stock `boot.img`
  of this build (the tool finds every device tree inside the file).
