#!/bin/bash
# Builds boot-helper.apk with Google's build tools alone.
#   BUILD_TOOLS=.../android-14 PLATFORM=.../android.jar KEYSTORE=my.p12 KEYSTORE_PASS=... ./build.sh [OUT.apk]
# Without a KEYSTORE file one is made there. Keep it, and keep it private: an update must be signed with the same one.
set -euo pipefail
cd "$(dirname "$0")"
: "${BUILD_TOOLS:?}" "${PLATFORM:?}" "${KEYSTORE:?}" "${KEYSTORE_PASS:?}"; export KEYSTORE_PASS
out=$(realpath -m "${1:-boot-helper.apk}"); w=$(mktemp -d); trap 'rm -rf "$w"' EXIT
[ -f "$KEYSTORE" ] || keytool -genkeypair -keystore "$KEYSTORE" -storetype PKCS12 -storepass:env KEYSTORE_PASS -alias key \
	-keyalg RSA -keysize 3072 -validity 10000 -dname "CN=HakiOS boot helper"
"$BUILD_TOOLS/aapt2" compile --dir res -o "$w/res.zip"
"$BUILD_TOOLS/aapt2" link -I "$PLATFORM" --manifest AndroidManifest.xml --java "$w/gen" -o "$w/a.apk" "$w/res.zip"
javac -Xlint:all,-options -Werror -source 8 -target 8 -bootclasspath "$PLATFORM:$BUILD_TOOLS/core-lambda-stubs.jar" -d "$w/classes" $(find src "$w/gen" -name '*.java')
"$BUILD_TOOLS/d8" --release --min-api 29 --lib "$PLATFORM" --output "$w" $(find "$w/classes" -name '*.class')
(cd "$w" && zip -q a.apk classes.dex)
"$BUILD_TOOLS/zipalign" -f 4 "$w/a.apk" "$w/b.apk"
"$BUILD_TOOLS/apksigner" sign --ks "$KEYSTORE" --ks-pass env:KEYSTORE_PASS --v4-signing-enabled false --out "$out" "$w/b.apk"
"$BUILD_TOOLS/apksigner" verify "$out"
echo "$out"
