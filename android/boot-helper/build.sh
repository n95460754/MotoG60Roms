#!/bin/bash
# Builds boot-helper.apk with Google's build tools alone.
# The start button needs ../kexec/hakios-start.c (CC_ARM64, default aarch64-linux-gnu-gcc) and
# MODULES: a folder with the hakios_kexec-*.ko (../kexec/build_kernel.sh stock), STAGE2: stage2.img, U-Boot with HakiOS, as ../../tools/make_image.sh makes it.
#   MODULES=... STAGE2=.../stage2.img BUILD_TOOLS=.../android-14 PLATFORM=.../android.jar KEYSTORE=my.p12 KEYSTORE_PASS=... ./build.sh [OUT.apk]
# Without a KEYSTORE file one is made there. Keep it, and keep it private: an update must be signed with the same one.
set -euo pipefail
cd "$(dirname "$0")"
: "${MODULES:?}" "${STAGE2:?}" "${BUILD_TOOLS:?}" "${PLATFORM:?}" "${KEYSTORE:?}" "${KEYSTORE_PASS:?}"; export KEYSTORE_PASS
out=$(realpath -m "${1:-boot-helper.apk}"); w=$(mktemp -d); trap 'rm -rf "$w"' EXIT
[ -f "$KEYSTORE" ] || keytool -genkeypair -keystore "$KEYSTORE" -storetype PKCS12 -storepass:env KEYSTORE_PASS -alias key \
	-keyalg RSA -keysize 3072 -validity 10000 -dname "CN=HakiOS boot helper"
mkdir "$w/assets"
"${CC_ARM64:-aarch64-linux-gnu-gcc}" -static -s -O2 -Wall -Wextra -Werror -o "$w/assets/hakios-start" ../kexec/hakios-start.c
cp "$MODULES"/hakios_kexec-*.ko "$w/assets/"
cp "$STAGE2" "$w/assets/stage2.img"
cp -r ../../build/kernel-hanoip/licenses "$w/assets/"
"$BUILD_TOOLS/aapt2" compile --dir res -o "$w/res.zip"
"$BUILD_TOOLS/aapt2" link -I "$PLATFORM" --manifest AndroidManifest.xml -A "$w/assets" --java "$w/gen" -o "$w/a.apk" "$w/res.zip"
javac -Xlint:all,-options -Werror -source 8 -target 8 -bootclasspath "$PLATFORM:$BUILD_TOOLS/core-lambda-stubs.jar" -d "$w/classes" $(find src "$w/gen" -name '*.java')
"$BUILD_TOOLS/d8" --release --min-api 29 --lib "$PLATFORM" --output "$w" $(find "$w/classes" -name '*.class')
(cd "$w" && zip -q a.apk classes.dex)
"$BUILD_TOOLS/zipalign" -f 4 "$w/a.apk" "$w/b.apk"
"$BUILD_TOOLS/apksigner" sign --ks "$KEYSTORE" --ks-pass env:KEYSTORE_PASS --v4-signing-enabled false --out "$out" "$w/b.apk"
"$BUILD_TOOLS/apksigner" verify "$out"
echo "$out"
