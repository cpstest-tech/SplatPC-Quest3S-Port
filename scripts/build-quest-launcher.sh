#!/usr/bin/env bash
set -euo pipefail

repo=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
sdk=${ANDROID_SDK_ROOT:-${ANDROID_HOME:-$HOME/Android/Sdk}}
ndk=${ANDROID_NDK_ROOT:-$sdk/ndk/28.2.13676358}
cmake=${CMAKE:-$sdk/cmake/3.22.1/bin/cmake}
out=${1:-$repo/build/quest}
jobs=${JOBS:-$(nproc)}
version=${QUEST_VERSION:-0.0.1}
tools=$sdk/build-tools/35.0.0
android_jar=$sdk/platforms/android-35/android.jar
native_tools=$ndk/toolchains/llvm/prebuilt/linux-x86_64
src=$repo/recompiler/port/android/launcher
jdk=${JAVA_HOME:+$JAVA_HOME/bin/}

if [[ ! $version =~ ^(0|[1-9][0-9]{0,4})\.(0|[1-9][0-9]?)\.(0|[1-9][0-9]?)$ ]]; then
    echo "Expected a numeric Quest release version, for example 1.4.0." >&2
    exit 1
fi
version_code=$((BASH_REMATCH[1] * 10000 + BASH_REMATCH[2] * 100 + BASH_REMATCH[3]))
if ((version_code < 1)); then
    echo "The Quest version code must be positive." >&2
    exit 1
fi

if [[ ! -d "$out/deps/openxr" ]]; then
    "$repo/scripts/build-android-runtime.sh" "$out"
fi
out=$(cd -- "$out" && pwd)
deps=$out/deps
build=${QUEST_RUNTIME_BUILD:-$out/distribution-runtime}
if [[ -z ${QUEST_RUNTIME_BUILD:-} ]]; then
    "$cmake" -S "$repo/recompiler/port" -B "$build" -G Ninja -DCMAKE_BUILD_TYPE=Release \
        "-DCMAKE_TOOLCHAIN_FILE=$ndk/build/cmake/android.toolchain.cmake" \
        -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-29 -DANDROID_STL=c++_shared \
        -DCMAKE_POSITION_INDEPENDENT_CODE=ON \
        "-DCMAKE_FIND_ROOT_PATH=$deps/target;$deps/sdl2-vulkan;$deps/glslang-vulkan" \
        "-DCMAKE_PREFIX_PATH=$deps/target;$deps/sdl2-vulkan;$deps/glslang-vulkan" \
        "-DFETCHCONTENT_SOURCE_DIR_IMGUI=$out/source/imgui" -DCMAKE_FIND_PACKAGE_PREFER_CONFIG=ON \
        -DRBREW_BUILD_GAME=OFF -DRBREW_BUILD_TESTS=OFF -DRBREW_DIAGNOSTIC_RUNTIME=OFF \
        -DRBREW_QUEST_RUNTIME=ON -DRBREW_GAME_REVISION=288 "-DRBREW_OPENXR_INCLUDE_DIR=$deps/openxr/include" \
        "-DRBREW_APP_VERSION=$version" "-DRBREW_RELEASE_HASH=${QUEST_RELEASE_HASH:-}" \
        "-DRBREW_MANIFEST=$repo/Manifest/Gambit_v288.manifest"
    "$cmake" --build "$build" --parallel "$jobs" --target gambit_runtime
fi

# Use the same C++ standard library as the runtime when packaging a separate build.
if [[ -f "$build/CMakeCache.txt" ]]; then
    toolchain=$(sed -n 's/^CMAKE_TOOLCHAIN_FILE:[^=]*=//p' "$build/CMakeCache.txt")
    if [[ $toolchain == */build/cmake/android.toolchain.cmake ]]; then
        ndk=${toolchain%/build/cmake/android.toolchain.cmake}
        native_tools=$ndk/toolchains/llvm/prebuilt/linux-x86_64
    fi
fi
libcxx=$native_tools/sysroot/usr/lib/aarch64-linux-android/libc++_shared.so
runtime_imports=$("$native_tools/bin/llvm-nm" -D --undefined-only --format=posix "$build/libsplatquest_runtime.so")
libcxx_exports=$("$native_tools/bin/llvm-nm" -D --defined-only --format=posix "$libcxx")
if awk '$1 == "__cxa_init_primary_exception" { found = 1 } END { exit !found }' <<< "$runtime_imports" &&
   ! awk '$1 == "__cxa_init_primary_exception" { found = 1 } END { exit !found }' <<< "$libcxx_exports"; then
    echo "The Quest runtime requires __cxa_init_primary_exception. Package libc++_shared.so from its Android NDK." >&2
    exit 1
fi

work=$(mktemp -d "$out/.launcher.XXXXXX")
trap 'rm -rf -- "$work"' EXIT
mkdir -p "$work/java" "$work/classes" "$work/dex" "$work/apk/lib/arm64-v8a" "$work/apk/assets" "$work/sdk/include/rebrewu" "$work/sdk/runtime"
dist=$out/distribution
mkdir -p "$dist"

jq --arg version "$version" --argjson versionCode "$version_code" --arg key "${QUEST_UPDATE_KEY_DER:-}" \
    --arg feed "${QUEST_UPDATE_URL:-}" --arg fallback "${QUEST_UPDATE_FALLBACK_URL:-}" \
    '. + {version: $version, version_code: $versionCode, update_key: $key, update_url: $feed, update_fallback_url: $fallback}' \
    "$build/quest-compat.json" > "$work/apk/assets/launcher.json"
cp -R "$src/res" "$work/res"
mkdir -p "$work/res/font" "$work/apk/assets/licenses"
cp "$repo/Builder/ui/assets/"{lilita_one.ttf,nunito.ttf} "$work/res/font/"
# Every bundled library's licence; the Go modules are only in the Builder.
cp "$repo/LICENSE.txt" "$work/apk/assets/licenses/SplatQuest-MPL-2.0.txt"
find "$repo/LICENSES" -maxdepth 1 -name '*.txt' ! -name 'builder-go-modules.txt' -exec cp {} "$work/apk/assets/licenses/" \;
ed25519=$(bash "$repo/scripts/quest-ed25519-jar.sh" "$out/downloads")
"$tools/aapt2" compile --dir "$work/res" -o "$work/resources.zip"
"$tools/aapt2" link -I "$android_jar" --manifest "$src/AndroidManifest.xml" --java "$work/java" \
    --min-sdk-version 29 --target-sdk-version 34 --version-code "$version_code" --version-name "$version" \
    -o "$work/unsigned.apk" "$work/resources.zip"
sdl_java=$out/source/SDL2-2.32.10/android-project/app/src/main/java/org/libsdl/app
"${jdk}javac" -source 8 -target 8 -bootclasspath "$android_jar:$tools/core-lambda-stubs.jar" -cp "$ed25519" -d "$work/classes" \
    "$sdl_java"/*.java "$src"/*.java "$work/java/com/cpstest/splatquest/R.java"
"${jdk}jar" cf "$work/classes.jar" -C "$work/classes" .
"$tools/d8" --min-api 29 --lib "$android_jar" --output "$work/dex" "$work/classes.jar" "$ed25519"

libs=$work/apk/lib/arm64-v8a
cp "$build/libsplatquest_runtime.so" "$deps/openxr/lib/libopenxr_loader.so" \
    "$libcxx" "$libs/"
"$native_tools/bin/llvm-strip" --strip-unneeded "$libs"/*.so
cp "$work/dex/"classes*.dex "$work/apk/"
(cd "$work/apk" && zip -q -0 "$work/unsigned.apk" classes*.dex lib/arm64-v8a/*.so assets/launcher.json assets/licenses/*.txt)
"$tools/zipalign" -P 16 4 "$work/unsigned.apk" "$work/aligned.apk"

key=${QUEST_APK_KEYSTORE:-}
alias=${QUEST_APK_KEY_ALIAS:-}
if [[ -z $key && ${QUEST_CI_TEST_KEY:-0} == 1 ]]; then
    key=$work/test.jks
    alias=quest-test
    export QUEST_APK_KEYSTORE_PASSWORD=android QUEST_APK_KEY_PASSWORD=android
    "${jdk}keytool" -genkeypair -keystore "$key" -storepass android -keypass android \
        -alias "$alias" -keyalg RSA -keysize 2048 -validity 365 -dname 'CN=SplatQuest CI Test'
fi
if [[ ! -f $key || -z $alias || -z ${QUEST_APK_KEYSTORE_PASSWORD:-} || -z ${QUEST_APK_KEY_PASSWORD:-} ]]; then
    echo "Configure the Quest APK signing key." >&2
    exit 1
fi
"$tools/apksigner" sign --ks "$key" --ks-key-alias "$alias" \
    --ks-pass env:QUEST_APK_KEYSTORE_PASSWORD --key-pass env:QUEST_APK_KEY_PASSWORD \
    --out "$work/SplatQuest-Launcher.apk" "$work/aligned.apk"
"$tools/apksigner" verify "$work/SplatQuest-Launcher.apk"
mv "$work/SplatQuest-Launcher.apk" "$dist/"

port=$repo/recompiler/port
cp "$port/runtime/"{game_revision.h,memory_layout.h,rbrew_diagnostics.h,rebrewu_coverage.h,rebrewu_runtime.h} "$work/sdk/runtime/"
cp "$port/include/splat_cpu_state.h" "$work/sdk/include/"
cp "$repo/recompiler/include/rebrewu/logger.hpp" "$work/sdk/include/rebrewu/"
cp "$src/"{quest_contract.h,game_info.cpp} "$build/quest-compat.json" "$libs/libsplatquest_runtime.so" "$work/sdk/"
(cd "$work/sdk" && zip -q -r "$work/runtime-sdk.zip" .)
mv "$work/runtime-sdk.zip" "$dist/splatquest-runtime-android-$version.zip"
cp "$libs/libsplatquest_runtime.so" "$dist/splatquest-runtime-android-$version.so"
cp "$build/quest-compat.json" "$dist/"
