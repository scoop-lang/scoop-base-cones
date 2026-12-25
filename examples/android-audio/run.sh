#!/usr/bin/env bash
# bash examples/android-audio/run.sh build
# ANDROID_SERIAL=emulator-5554 bash examples/android-audio/run.sh test
set -euo pipefail
cd "$(dirname "$0")"
case "${1:-build}" in
    build|test) mode=${1:-build} ;;
    *) echo "Usage: $0 [build|test]" >&2; exit 2 ;;
esac

: "${ANDROID_HOME:?Android SDK path required}"
: "${ANDROID_NDK_HOME:?Android NDK path required}"
target=aarch64-linux-android
sdk=${SCOOP_SYSROOT:-$(scoopup show | sed -n 's/^Root: //p')}
include="$sdk/share/scoop/include"
if [[ -f "$sdk/include/scoop_app.h" ]]; then include="$sdk/include"; fi
tools="$ANDROID_HOME/build-tools/36.0.0"
jar="$ANDROID_HOME/platforms/android-36/android.jar"
out="$PWD/target/android-audio"
mkdir -p "$out"
work=$(mktemp -d "$out/build.XXXXXXXX")
trap 'rm -rf "$work"' EXIT
libs="$work/lib/arm64-v8a"
mkdir -p "$libs" "$work/classes"

scoop build . --target "$target" --release
cp "target/$target/release/examples/audio-probe/libaudio-probe.so" "$libs/"
clang=("$ANDROID_NDK_HOME"/toolchains/llvm/prebuilt/*/bin/clang)
"${clang[0]}" --target=aarch64-linux-android30 -fPIC -shared -Wall -Wextra -Werror \
    -I"$include" bridge.c -L"$libs" -laudio-probe -Wl,-z,defs,-z,max-page-size=16384 \
    -o "$libs/libaudio_bridge.so"
javac -source 8 -target 8 -bootclasspath "$jar:$tools/core-lambda-stubs.jar" \
    -Xlint:all,-options,-deprecation -Werror -d "$work/classes" AudioProbe.java \
    ../../src/scoop.audio/native/android/java/ScoopAudio.java
"$tools/d8" --min-api 30 --lib "$jar" --output "$work" "$work"/classes/org/scooplang/*/*.class
"$tools/aapt2" link -I "$jar" --manifest AndroidManifest.xml -o "$work/raw.apk"
(cd "$work" && zip -q -0 raw.apk classes.dex lib/arm64-v8a/*.so)
"$tools/zipalign" -P 16 4 "$work/raw.apk" "$work/aligned.apk"
key="$out/debug.p12"
if [[ ! -e "$key" ]]; then
    keytool -genkeypair -keystore "$key" -alias androiddebugkey -dname 'CN=Android Debug' \
        -keyalg RSA -keysize 2048 -validity 10000 -storepass android -keypass android
fi
apk="$out/audio-probe.apk"
"$tools/apksigner" sign --ks "$key" --ks-pass pass:android --out "$apk" "$work/aligned.apk"
"$tools/apksigner" verify "$apk"
"$tools/zipalign" -c -P 16 4 "$apk"
echo "Built $apk"
if [[ "$mode" == build ]]; then exit 0; fi

app=org.scooplang.audioprobe
device=(adb -s "${ANDROID_SERIAL:?Choose an ARM64 API 30+ test device}")
"${device[@]}" install "$apk"
trap 'rm -rf "$work"; "${device[@]}" uninstall "$app"' EXIT
"${device[@]}" shell timeout 90 am instrument -r -w "$app/.AudioProbe" | tee "$out/result.txt"
grep -q '^INSTRUMENTATION_CODE: -1[[:space:]]*$' "$out/result.txt"
