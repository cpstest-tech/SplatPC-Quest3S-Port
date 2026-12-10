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
sdl_java=$out/source/SDL2-2.32.10/android-project/app/src/main/java/org/libsdl/app
source_dir=$repo/recompiler/port/android/phase0
jdk=${JAVA_HOME:+$JAVA_HOME/bin/}

if [[ ! -f $out/runtime/CMakeCache.txt ]]; then
    "$repo/scripts/build-android-runtime.sh" "$out"
fi
"$cmake" -S "$repo/recompiler/port" -B "$out/runtime" -DRBREW_QUEST_PHASE0=ON
"$cmake" --build "$out/runtime" --parallel "${JOBS:-$(nproc)}" --target splatquest_phase0 splatquest_phase0_payload

out=$(cd -- "$out" && pwd)
work=$(mktemp -d "$out/.phase0-apk.XXXXXX")
trap 'rm -rf -- "$work"' EXIT
mkdir -p "$work/java" "$work/classes" "$work/dex" "$work/package/lib/arm64-v8a" "$work/package/assets"
"$tools/aapt2" compile --dir "$source_dir/res" -o "$work/resources.zip"
"$tools/aapt2" link -I "$android_jar" --manifest "$source_dir/AndroidManifest.xml" \
    --java "$work/java" --min-sdk-version 29 --target-sdk-version 34 --version-code 1 \
    --version-name 0.1 -o "$work/unsigned.apk" "$work/resources.zip"
"${jdk}javac" -source 8 -target 8 -bootclasspath "$android_jar:$tools/core-lambda-stubs.jar" -d "$work/classes" \
    "$sdl_java"/*.java "$source_dir"/*.java "$work/java/com/cpstest/splatquest/phase0/R.java"
"${jdk}jar" cf "$work/classes.jar" -C "$work/classes" .
"$tools/d8" --min-api 29 --lib "$android_jar" --output "$work/dex" "$work/classes.jar"

cp "$work/dex/classes.dex" "$work/package/"
libs=$work/package/lib/arm64-v8a
cp "$out/runtime/libsplatquest_phase0.so" "$out/deps/openxr/lib/libopenxr_loader.so" \
    "$native_tools/sysroot/usr/lib/aarch64-linux-android/libc++_shared.so" "$libs/"
cp "$out/runtime/libsplatquest_phase0_payload.so" "$work/package/assets/"
"$native_tools/bin/llvm-strip" --strip-unneeded "$libs"/*.so "$work/package/assets/"*.so
(cd "$work/package" && zip -q -0 "$work/unsigned.apk" classes.dex lib/arm64-v8a/*.so assets/*.so)
"$tools/zipalign" -P 16 4 "$work/unsigned.apk" "$work/aligned.apk"

key=$out/quest-phase0.jks
if [[ ! -f $key ]]; then
    "${jdk}keytool" -genkeypair -keystore "$key" -storepass android -keypass android \
        -alias phase0 -keyalg RSA -keysize 2048 -validity 10000 -dname 'CN=SplatQuest Phase 0'
fi
"$tools/apksigner" sign --ks "$key" --ks-key-alias phase0 --ks-pass pass:android \
    --out "$work/splatquest-phase0.apk" "$work/aligned.apk"
"$tools/apksigner" verify "$work/splatquest-phase0.apk"
mv "$work/splatquest-phase0.apk" "$out/"
