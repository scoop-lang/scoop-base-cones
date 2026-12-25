#!/usr/bin/env bash
# Run one JNI test against HotSpot or Android ART from a Unix host.
set -euo pipefail
cd "$(dirname "$0")"
sdk=${SCOOP_SYSROOT:-$(scoopup show | sed -n 's/^Root: //p')}
include="$sdk/share/scoop/include"
if [[ -f "$sdk/include/scoop_app.h" ]]; then include="$sdk/include"; fi
out="$PWD/target/jni"
mkdir -p "$out"

if [[ "${1:-}" == android ]]; then
    : "${ANDROID_HOME:?Android SDK path required}"
    : "${ANDROID_NDK_HOME:?Android NDK path required}"
    target=aarch64-linux-android
    scoop build . --target "$target" --release
    dir="$PWD/target/$target/release/examples/jni-probe"
    clang=("$ANDROID_NDK_HOME"/toolchains/llvm/prebuilt/*/bin/clang)
    "${clang[0]}" --target=aarch64-linux-android30 -fPIC -shared -Wall -Wextra -Werror \
        -I"$include" bridge.c -L"$dir" -ljni-probe -Wl,-z,defs -o "$out/libjni_probe.so"
    javac --release 17 -d "$out" JniProbe.java
    "$ANDROID_HOME/build-tools/36.0.0/d8" --min-api 30 --lib "$ANDROID_HOME/platforms/android-36/android.jar" \
        --output "$out" "$out/JniProbe.class"
    remote=/data/local/tmp/scoop-jni-$$
    adb shell mkdir "$remote"
    trap 'adb shell "cd $remote && rm -f classes.dex libjni-probe.so libjni_probe.so && rmdir $remote"' EXIT
    adb push "$out/classes.dex" "$dir/libjni-probe.so" "$out/libjni_probe.so" "$remote/"
    adb shell "CLASSPATH=$remote/classes.dex LD_LIBRARY_PATH=$remote app_process -Xcheck:jni /system/bin JniProbe $remote/libjni_probe.so"
    exit
fi

case "$(uname -s)" in
    Darwin)
        JAVA_HOME=${JAVA_HOME:-$(/usr/libexec/java_home)}
        platform=darwin
        suffix=dylib
        flags=(-dynamiclib -Wl,-rpath,@loader_path)
        ;;
    Linux)
        JAVA_HOME=${JAVA_HOME:-$(dirname "$(dirname "$(readlink -f "$(command -v javac)")")")}
        platform=linux
        suffix=so
        flags=(-fPIC -shared '-Wl,-rpath,$ORIGIN')
        ;;
    *) echo 'Use a macOS or Linux host for this example.' >&2; exit 1 ;;
esac
target="$(uname -m)"
if [[ "$target" == arm64 ]]; then target=aarch64; fi
if [[ "$platform" == darwin ]]; then target="$target-apple-darwin"; else target="$target-unknown-linux-gnu"; fi
scoop build . --target "$target" --release
cp "target/$target/release/examples/jni-probe/libjni-probe.$suffix" "$out/"
cc -Wall -Wextra -Werror -I"$include" -I"$JAVA_HOME/include" -I"$JAVA_HOME/include/$platform" \
    "${flags[@]}" bridge.c -L"$out" -ljni-probe -o "$out/libjni_probe.$suffix"
"$JAVA_HOME/bin/javac" -d "$out" JniProbe.java
"$JAVA_HOME/bin/java" -Xcheck:jni --enable-native-access=ALL-UNNAMED -Djava.library.path="$out" -cp "$out" JniProbe
