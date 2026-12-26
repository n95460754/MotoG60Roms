#!/bin/bash
# The app in Robolectric with a stand-in for su. ROBOLECTRIC: a folder with the jars of org.robolectric:robolectric:4.14.1,
# junit:junit:4.13.2, androidx.test:monitor:1.7.2 (classes.jar of the .aar) and org.robolectric:android-all-instrumented:14-robolectric-10818077-i7 and :15-robolectric-12650502-i7. APK: what build.sh made.
set -euo pipefail
cd "$(dirname "$0")/.."
: "${ROBOLECTRIC:?}" "${APK:?}" "${BUILD_TOOLS:?}" "${PLATFORM:?}"
w=$(mktemp -d); trap 'rm -rf "$w"' EXIT
export FAKE=${FAKE:-$w/fake}
mkdir -p "$FAKE/bin" "$w/c/com/android/tools" "$w/deps"
cat > "$FAKE/bin/su" <<'SU'
#!/bin/sh
[ "$1" = -c ] || exit 9
case $2 in
"/system/bin/reboot bootloader") echo REBOOT >> "$FAKE/log" ;;
*reboot*) echo BAD >> "$FAKE/log"; exit 9 ;;
*"hakios-start go stage0.img"*) echo START >> "$FAKE/log" ;;
*"hakios-start check stage0.img"*) echo LOOK >> "$FAKE/log"; exec sh -c "$(printf %s "$2" | sed "s|./hakios-start check|$FAKE/kexec|")" ;;
*) echo LOOK >> "$FAKE/log"; exec sh -c "$2" ;;
esac
SU
cat > "$FAKE/bin/id" <<'ID'
#!/bin/sh
exec /bin/cat "$FAKE/uid"
ID
cat > "$FAKE/bin/getprop" <<'PROP'
#!/bin/sh
[ "$1" = ro.product.device ] && exec /bin/cat "$FAKE/device"
PROP
cat > "$FAKE/bin/cat" <<'CAT'
#!/bin/sh
[ "$1" = /proc/cmdline ] && exec /bin/cat "$FAKE/cmdline"
exec /bin/cat "$@"
CAT
cat > "$FAKE/kexec" <<'KEXEC'
#!/bin/sh
[ -x ./hakios-start ] && [ -s "$1" ] || { echo "NO: files missing"; exit 1; }
/bin/cat "$FAKE/kernel"
grep -q ^OK "$FAKE/kernel"
KEXEC
chmod +x "$FAKE/kexec" "$FAKE"/bin/*
printf 'android_resource_apk=%s\nandroid_merged_manifest=%s\n' "$(realpath "$APK")" "$PWD/AndroidManifest.xml" \
	> "$w/c/com/android/tools/test_config.properties"
"$BUILD_TOOLS/aapt2" compile --dir res -o "$w/r.zip"
"$BUILD_TOOLS/aapt2" link -I "$PLATFORM" --manifest AndroidManifest.xml --java "$w/gen" -o "$w/x.apk" "$w/r.zip"
ln -s "$(realpath "$ROBOLECTRIC")"/android-all-instrumented-*.jar "$w/deps/"
jars=$(ls "$ROBOLECTRIC"/*.jar | grep -v android-all | tr '\n' ':')
javac -nowarn -d "$w/c" -cp "$jars:$PLATFORM" $(find src "$w/gen" test -name '*.java')
PATH=$FAKE/bin:$PATH java -Drobolectric.offline=true -Drobolectric.dependency.dir="$w/deps" -cp "$w/c:$jars$PLATFORM" \
	org.junit.runner.JUnitCore org.hakios.boothelper.AppTest
