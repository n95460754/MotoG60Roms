#!/bin/sh
# Build KaliBoot.apk without Gradle: javac -> d8 -> aapt2 link -> zipalign -> apksigner.
#   SDK=<dir with build-tools/* and platforms/android-35/android.jar> BUSYBOX=<static arm64 busybox> sh build.sh
# Needs a JDK (17+). The APK is signed with a local key (kaliboot.keystore, made on first build).
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
: "${SDK:?SDK= build-tools/platform directory}" "${BUSYBOX:?BUSYBOX= static arm64 busybox}"
BT=$(ls -d "$SDK"/build-tools/* | tail -n1)
JAR=$SDK/platforms/android-35/android.jar
OUT=${OUT:-$HERE/build}
rm -rf "$OUT" && mkdir -p "$OUT/classes" "$OUT/dex" "$OUT/assets"

cp "$HERE/payload/kaliboot.sh" "$HERE/payload/switch-init" "$OUT/assets/"
cp "$HERE/../kali-hanoip/init" "$OUT/assets/kali-init"
cp "$HERE/../kali-hanoip/kali-shell" "$HERE/../kali-hanoip/sd-usb" "$HERE/../kali-hanoip/kali-desktop" "$OUT/assets/"
cp "$BUSYBOX" "$OUT/assets/busybox"
# keystate: freestanding arm64 helper for the power-on boot menu (no libc, any clang with the AArch64 target).
${CLANG:-clang} --target=aarch64-linux-gnu -nostdlib -static -ffreestanding -fno-stack-protector -fno-builtin -O2 \
    -fuse-ld=lld -o "$OUT/assets/keystate" "$HERE/payload/keystate.c"

javac -source 11 -target 11 -Xlint:-options -cp "$JAR" -d "$OUT/classes" $(find "$HERE/src" -name '*.java')
"$BT/d8" --release --min-api 30 --lib "$JAR" --output "$OUT/dex" $(find "$OUT/classes" -name '*.class')
"$BT/aapt2" link -o "$OUT/unsigned.apk" --manifest "$HERE/AndroidManifest.xml" -I "$JAR" -A "$OUT/assets" \
    --min-sdk-version 30 --target-sdk-version 35
(cd "$OUT/dex" && zip -q -X "$OUT/unsigned.apk" classes.dex)
"$BT/zipalign" -f -p 4 "$OUT/unsigned.apk" "$OUT/aligned.apk"
KS=${KEYSTORE:-$HERE/kaliboot.keystore}
[ -f "$KS" ] || keytool -genkeypair -keystore "$KS" -storepass kaliboot -keypass kaliboot -alias kaliboot \
    -keyalg RSA -keysize 2048 -validity 10000 -dname "CN=Kali Boot (hanoip)" >/dev/null 2>&1
"$BT/apksigner" sign --ks "$KS" --ks-pass pass:kaliboot --key-pass pass:kaliboot --ks-key-alias kaliboot \
    --out "$OUT/KaliBoot.apk" "$OUT/aligned.apk"
"$BT/apksigner" verify "$OUT/KaliBoot.apk"
echo "$OUT/KaliBoot.apk"
