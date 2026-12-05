# Kali Linux в RAM на Moto G60 (hanoip)

Kali стартира **изцяло в RAM паметта** — нищо в телефона не се пипа.
Рестартираш и си обратно в Android.

## Защо не Tow-Boot?

[Tow-Boot](https://wiki.pine64.org/wiki/PinePhone_Installation_Instructions#Using_Tow-Boot)
е U-Boot за телефони/платки с **Allwinner/Rockchip** чипове (PinePhone, Pinebook).
Moto G60 е с **Qualcomm Snapdragon 732G (SM7150)** и подписан bootloader на Motorola —
Tow-Boot не може да се сложи там.

Същата идея („зареди система в RAM без да флашваш") на Qualcomm телефон се прави с:

```
fastboot boot image.img
```

Bootloader-ът зарежда image-а в RAM и го пуска само веднъж. Това използваме.

| PinePhone + Tow-Boot | Moto G60 + този проект |
|---|---|
| Tow-Boot (U-Boot) в SPI flash | Bootloader-ът на Motorola (ABL), както си е |
| USB Mass Storage / SD boot | `fastboot boot kali-ramboot.img` |
| Mainline ядро | Stock ядрото на Motorola (от твоя boot.img) |
| Rootfs на SD/eMMC | Rootfs от microSD → **разархивиран в RAM (tmpfs)** |

## Как работи

1. `build.sh` взима ядрото от **твоя** stock `boot.img` и му слага нов initramfs.
2. Initramfs-ът (busybox) пуска USB мрежа (NCM/RNDIS) и telnet за дебъг.
3. Намира `kali/kali-rootfs.tar.xz` на microSD картата.
4. Разархивира го в tmpfs (RAM) и прави `switch_root` в Kali.
5. Kali пуска `sshd` → влизаш от компютъра с `ssh root@172.16.42.1`.

## Какво ти трябва

- Moto G60 с **отключен bootloader** (официално от Motorola; **изтрива всичко на телефона**).
- microSD карта, форматирана **FAT32 или ext4**.
- Компютър с Linux (или WSL) и `fastboot` (Android platform-tools).
- `boot.img` от **същата** stock фърмуер версия, която е на телефона
  (от пакета на фърмуера за hanoip, напр. от lolinet mirrors).

## Стъпки

```bash
cd kali-ramboot
./build.sh ~/Downloads/boot.img            # -> out/kali-ramboot.img
./prepare-sdcard.sh /media/$USER/SDCARD    # сваля официалния Kali arm64 rootfs + SHA256 проверка
```

Сложи картата в телефона, влез във fastboot (Power + Vol-Down), свържи USB:

```bash
fastboot boot out/kali-ramboot.img
```

След ~30–60 сек (разархивиране в RAM):

```bash
ssh root@172.16.42.1        # парола: toor (смени я в initramfs/etc/g60.conf!)
```

Интернет в Kali: сподели интернета на компютъра към USB интерфейса (NAT);
Kali вече има default route през `172.16.42.2`.

## Настройки — `initramfs/etc/g60.conf`

- `RAM_SIZE` — колко RAM за системата (по подразбиране 70%).
- `KALI_INIT=busybox` (сигурно) или `systemd` (може да не тръгне на Android ядрото).
- `ROOT_PASSWORD`, IP адреси, име/папка на rootfs.

`prepare-sdcard.sh` приема `minimal` (по подразбиране), `nano` или `full`.
`full` е огромен в разархивиран вид — само за 6 GB модела.

## Ако нещо не тръгне

| Симптом | Какво да пробваш |
|---|---|
| `fastboot boot` дава грешка | Провери дали bootloader-ът е отключен. Някои Motorola firmware-и отказват `boot` — тогава единственият вариант е `fastboot flash boot_b` + `fastboot set_active b` (**вече не е само RAM** — пази stock boot.img!). |
| Нищо не се появява в USB | Ядрото няма NCM/RNDIS gadget; рестартирай с Power + Vol-Down 10 сек. |
| Има мрежа, няма SSH | `telnet 172.16.42.1` → initramfs shell, виж `/tmp/g60.log`. |
| „no kali/... on microSD" | Картата е exFAT → форматирай FAT32/ext4. |
| SSH работи, но после се разпада | В Kali: `telnet 172.16.42.1 2323` (резервен вход). |

Екранът остава черен — интерфейсът е през USB (SSH). Това е нормално за
Android ядро без Android userspace.

## Важно

- Всичко е в RAM: **промените изчезват при рестарт**. Запазвай файлове на microSD.
- Работи на твоя отговорност. Kali инструментите — само върху собствени устройства/мрежи
  или с разрешение.
- Отключването на bootloader-а изтрива телефона и може да спре гаранцията.
