#!/usr/bin/env bash
set -euo pipefail

if [[ $# -lt 1 ]]; then
    echo "Usage: $0 <path-to-Gambit.rpx> [build-out-dir]" >&2
    exit 1
fi

rpx=$(cd -- "$(dirname -- "$1")" && pwd)/$(basename -- "$1")
repo=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
sdk=${ANDROID_SDK_ROOT:-${ANDROID_HOME:-$HOME/Android/Sdk}}
ndk=${ANDROID_NDK_ROOT:-$sdk/ndk/28.2.13676358}
cmake=${CMAKE:-$sdk/cmake/3.22.1/bin/cmake}
out=${2:-$repo/build/quest}
tools=$sdk/build-tools/35.0.0
android_jar=$sdk/platforms/android-35/android.jar
native_tools=$ndk/toolchains/llvm/prebuilt/linux-x86_64
android_source=$repo/recompiler/port/android/game
jdk=${JAVA_HOME:+$JAVA_HOME/bin/}
if [[ -n $jdk ]]; then
    export PATH="$jdk:$PATH"
fi

# VR=1 builds splatoon-vr.apk: same package, VR manifest, OpenXR loader.
# ONLINE_SERVER, ONLINE_NNCS1, ONLINE_NNCS2 and ONLINE_REGISTER set the default online server (empty: public).
vr=${VR:-0}
split=${QUEST_SPLIT_BENCHMARK:-0}
if [[ $split != 0 && ( $split != 1 || $vr != 1 ) ]]; then
    echo "The split benchmark requires QUEST_SPLIT_BENCHMARK=1 and VR=1." >&2
    exit 1
fi
if [[ ! -f $out/runtime/CMakeCache.txt || ! -d $out/deps/openxr ]]; then
    "$repo/scripts/build-android-runtime.sh" "$out"
fi
out=$(cd -- "$out" && pwd)
jobs=${JOBS:-$(nproc)}
gen_dir=$out/generated-game
manifest=$(python3 "$repo/recompiler/tools/plt_resolver.py" select --rpx "$rpx" --manifest-dir "$repo/Manifest")
revision=$(awk '$1 == "app_version" && $2 == "=" {print $3; exit}' "$manifest")
if [[ ! $revision =~ ^[0-9]+$ ]]; then
    echo "Missing or invalid app_version in $manifest." >&2
    exit 1
fi
if [[ $split == 1 && $manifest != "$repo/Manifest/Gambit_v288.manifest" ]]; then
    echo "The Quest split benchmark requires the EUR v288 manifest." >&2
    exit 1
fi
# Regenerate the game's C++ whenever the recompiler, its manifests or the RPX
# change; reusing an older generation would silently drop recompiler fixes.
"$cmake" -S "$repo/recompiler" -B "$out/host-recompiler" -G Ninja -DCMAKE_BUILD_TYPE=Release
"$cmake" --build "$out/host-recompiler" --parallel "$jobs" --target rebrewu
stamp_file=$gen_dir/.rebrewu-stamp
stamp=$( (sha256sum "$out/host-recompiler/bin/rebrewu" "$rpx"
    find "$repo/Manifest" -type f -print0 2>/dev/null | sort -z | xargs -0r sha256sum) | sha256sum | cut -d' ' -f1)
if [[ ! -f $gen_dir/Gambit_data.cpp || ! -f $stamp_file || $(<"$stamp_file") != "$stamp" ]]; then
    rm -rf -- "$gen_dir"
    "$out/host-recompiler/bin/rebrewu" recompile --rpx "$rpx" --manifest "$manifest" --output "$gen_dir"
    printf '%s\n' "$stamp" > "$stamp_file"
fi

# Profile-guided optimization: the committed Quest profile by default (PGO=off: none, PGO=generate: instrumented
# build for scripts/quest-pgo-train.sh, PGO=<.profdata>: another profile).
pgo=${PGO:-}
pgo_archive=$repo/recompiler/port/pgo/splatoon-quest.profdata.xz
if [[ -z $pgo && -f $pgo_archive ]]; then
    pgo=$out/pgo/splatoon-quest.profdata
    if [[ ! -f $pgo || $pgo_archive -nt $pgo ]]; then
        mkdir -p "$out/pgo"
        xz -dc "$pgo_archive" > "$pgo"
    fi
fi
[[ $pgo == off ]] && pgo=

toolchain=$ndk/build/cmake/android.toolchain.cmake
deps=$out/deps
runtime_build=$out/game-runtime
split_option=OFF
if [[ $split == 1 ]]; then
    runtime_build=$out/game-runtime-split
    split_option=ON
fi
"$cmake" -S "$repo/recompiler/port" -B "$runtime_build" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release \
    "-DCMAKE_TOOLCHAIN_FILE=$toolchain" \
    -DANDROID_ABI=arm64-v8a \
    -DANDROID_PLATFORM=android-29 \
    -DANDROID_STL=c++_shared \
    -DCMAKE_POSITION_INDEPENDENT_CODE=ON \
    "-DCMAKE_FIND_ROOT_PATH=$deps/target;$deps/sdl2-vulkan;$deps/glslang-vulkan" \
    "-DCMAKE_PREFIX_PATH=$deps/target;$deps/sdl2-vulkan;$deps/glslang-vulkan" \
    "-DFETCHCONTENT_SOURCE_DIR_IMGUI=$out/source/imgui" \
    -DCMAKE_FIND_PACKAGE_PREFER_CONFIG=ON \
    -DRBREW_BUILD_GAME=ON \
    -DRBREW_BUILD_TESTS=OFF \
    "-DRBREW_QUEST_SPLIT_BENCHMARK=$split_option" \
    "-DRBREW_DIAGNOSTIC_RUNTIME=${DIAGNOSTIC:-OFF}" \
    "-DRBREW_GUEST_MEM_NONNULL=${GUEST_MEM_NONNULL:-ON}" \
    "-DRBREW_PGO=$pgo" \
    "-DGAMBIT_GENERATED_DIR=$gen_dir" \
    "-DRBREW_OPENXR_INCLUDE_DIR=$deps/openxr/include" \
    "-DRBREW_MANIFEST=$manifest" \
    "-DRBREW_GAME_REVISION=$revision" \
    "-DRBREW_DEFAULT_ONLINE_SERVER=${ONLINE_SERVER:-}" \
    "-DRBREW_DEFAULT_ONLINE_NNCS1=${ONLINE_NNCS1:-}" \
    "-DRBREW_DEFAULT_ONLINE_NNCS2=${ONLINE_NNCS2:-}" \
    "-DRBREW_DEFAULT_ONLINE_REGISTER=${ONLINE_REGISTER:-}"

"$cmake" --build "$runtime_build" --parallel "$jobs" --target Gambit

work=$(mktemp -d "$out/.game-apk.XXXXXX")
trap 'rm -rf -- "$work"' EXIT
mkdir -p "$work/classes" "$work/dex" "$work/package/lib/arm64-v8a"
sdl_java=$out/source/SDL2-2.32.10/android-project/app/src/main/java/org/libsdl/app
"${jdk}javac" -source 8 -target 8 -bootclasspath "$android_jar:$tools/core-lambda-stubs.jar" -d "$work/classes" \
    "$sdl_java"/*.java "$android_source/SplatoonActivity.java"
"${jdk}jar" cf "$work/classes.jar" -C "$work/classes" .
"$tools/d8" --min-api 29 --lib "$android_jar" --output "$work/dex" "$work/classes.jar"
manifest=$android_source/AndroidManifest.xml
apk_name=splatoon.apk
if [[ $vr == 1 ]]; then
    manifest=$android_source/AndroidManifest.vr.xml
    apk_name=splatoon-vr.apk
fi
if [[ $split == 1 ]]; then
    apk_name=splatoon-vr-split.apk
fi
"$tools/aapt2" link -I "$android_jar" --manifest "$manifest" \
    --min-sdk-version 29 --target-sdk-version 34 --version-code 1 --version-name 1.0 -o "$work/unsigned.apk"

cp "$work/dex/classes.dex" "$work/package/"
lib_dir=$work/package/lib/arm64-v8a
cp "$runtime_build/libSplatoon.so" "$lib_dir/"
if [[ $split == 1 ]]; then
    cp "$runtime_build/libsplatquest_bench_runtime.so" "$lib_dir/"
fi
cp "$native_tools/sysroot/usr/lib/aarch64-linux-android/libc++_shared.so" "$lib_dir/"
[[ $vr == 1 ]] && cp "$deps/openxr/lib/libopenxr_loader.so" "$lib_dir/"
"$native_tools/bin/llvm-strip" --strip-unneeded "$lib_dir"/*.so
(cd "$work/package" && zip -q -0 "$work/unsigned.apk" classes.dex lib/arm64-v8a/*.so)
"$tools/zipalign" -P 16 4 "$work/unsigned.apk" "$work/aligned.apk"

key=$out/runtime-probe-debug.jks
if [[ ! -f $key ]]; then
    "${jdk}keytool" -genkeypair -keystore "$key" -storepass android -keypass android \
        -alias androiddebugkey -keyalg RSA -keysize 2048 -validity 10000 -dname 'CN=RebrewU Runtime Debug'
fi
"$tools/apksigner" sign --ks "$key" --ks-key-alias androiddebugkey --ks-pass pass:android \
    --out "$work/$apk_name" "$work/aligned.apk"
"$tools/apksigner" verify "$work/$apk_name"
mv "$work/$apk_name" "$out/$apk_name"
printf '%s\n' "$out/$apk_name"
