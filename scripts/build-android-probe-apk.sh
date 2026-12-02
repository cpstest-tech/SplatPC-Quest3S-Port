#!/usr/bin/env bash
set -euo pipefail

repo=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
sdk=${ANDROID_SDK_ROOT:-${ANDROID_HOME:-$HOME/Android/Sdk}}
ndk=${ANDROID_NDK_ROOT:-$sdk/ndk/28.2.13676358}
cmake=${CMAKE:-$sdk/cmake/3.22.1/bin/cmake}
out=${1:-$repo/build/quest}
tools=$sdk/build-tools/35.0.0
android_jar=$sdk/platforms/android-35/android.jar
native_tools=$ndk/toolchains/llvm/prebuilt/linux-x86_64
android_source=$repo/recompiler/port/android
jdk=${JAVA_HOME:+$JAVA_HOME/bin/}
if [[ -n $jdk ]]; then
    export PATH="$jdk:$PATH"
fi

if [[ ! -f $out/runtime/CMakeCache.txt ]]; then
    "$repo/scripts/build-android-runtime.sh" "$out"
fi
out=$(cd -- "$out" && pwd)
jobs=${JOBS:-$(nproc)}
"$cmake" -S "$repo/recompiler" -B "$out/host-recompiler" -G Ninja -DCMAKE_BUILD_TYPE=Release
"$cmake" --build "$out/host-recompiler" --parallel "$jobs" --target rebrewu
"$cmake" -S "$repo/recompiler/port" -B "$out/runtime" \
    "-DRBREW_ANDROID_PROBE_RECOMPILER=$out/host-recompiler/bin/rebrewu"
"$cmake" --build "$out/runtime" --parallel "$jobs" --target gambit_android_probe gambit_render_bench

work=$(mktemp -d "$out/.probe-apk.XXXXXX")
trap 'rm -rf -- "$work"' EXIT
mkdir -p "$work/classes" "$work/dex" "$work/package/lib/arm64-v8a"
sdl_java=$out/source/SDL2-2.32.10/android-project/app/src/main/java/org/libsdl/app
"${jdk}javac" -source 8 -target 8 -bootclasspath "$android_jar:$tools/core-lambda-stubs.jar" -d "$work/classes" \
    "$sdl_java"/*.java "$android_source/RuntimeProbeActivity.java"
"${jdk}jar" cf "$work/classes.jar" -C "$work/classes" .
"$tools/d8" --min-api 29 --lib "$android_jar" --output "$work/dex" "$work/classes.jar"
"$tools/aapt2" link -I "$android_jar" --manifest "$android_source/AndroidManifest.xml" \
    --min-sdk-version 29 --target-sdk-version 34 --version-code 1 --version-name 0.1 -o "$work/unsigned.apk"

cp "$work/dex/classes.dex" "$work/package/"
lib_dir=$work/package/lib/arm64-v8a
cp "$out/runtime/libgambit_android_probe.so" "$lib_dir/"
cp "$native_tools/sysroot/usr/lib/aarch64-linux-android/libc++_shared.so" "$lib_dir/"
"$native_tools/bin/llvm-strip" --strip-unneeded "$lib_dir"/*.so
(cd "$work/package" && zip -q -0 "$work/unsigned.apk" classes.dex lib/arm64-v8a/*.so)
"$tools/zipalign" -P 16 4 "$work/unsigned.apk" "$work/aligned.apk"

key=$out/runtime-probe-debug.jks
if [[ ! -f $key ]]; then
    "${jdk}keytool" -genkeypair -keystore "$key" -storepass android -keypass android \
        -alias androiddebugkey -keyalg RSA -keysize 2048 -validity 10000 -dname 'CN=RebrewU Runtime Debug'
fi
"$tools/apksigner" sign --ks "$key" --ks-key-alias androiddebugkey --ks-pass pass:android \
    --out "$work/runtime-probe.apk" "$work/aligned.apk"
"$tools/apksigner" verify "$work/runtime-probe.apk"
mv "$work/runtime-probe.apk" "$out/runtime-probe.apk"
printf '%s\n' "$out/runtime-probe.apk"
