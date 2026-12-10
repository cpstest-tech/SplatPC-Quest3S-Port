#!/usr/bin/env bash
set -euo pipefail

repo=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
sdk=${ANDROID_SDK_ROOT:-${ANDROID_HOME:-$HOME/Android/Sdk}}
ndk=${ANDROID_NDK_ROOT:-$sdk/ndk/28.2.13676358}
cmake=${CMAKE:-$sdk/cmake/3.22.1/bin/cmake}
out=${1:-$repo/build/quest}
jobs=${JOBS:-$(nproc)}
toolchain=$ndk/build/cmake/android.toolchain.cmake

if [[ ! -x $cmake || ! -f $toolchain ]]; then
    echo "Install Android NDK 28.2.13676358 and CMake 3.22.1, or set ANDROID_NDK_ROOT and CMAKE." >&2
    exit 1
fi

mkdir -p "$out"
out=$(cd -- "$out" && pwd)
downloads=$out/downloads
deps=$out/deps
mkdir -p "$downloads" "$deps" "$out/source"
scratch=$(mktemp -d "$out/.download.XXXXXX")
trap 'rm -rf -- "$scratch"' EXIT

download() {
    local file=$1 url=$2 hash=$3
    if [[ ! -f $downloads/$file ]]; then
        local urls=("$url")
        # Maven Central rate-limits busy CI runners (HTTP 429): Google's mirror of it serves the same files.
        if [[ $url == https://repo1.maven.org/maven2/* ]]; then
            urls+=("https://maven-central.storage-download.googleapis.com/maven2/${url#https://repo1.maven.org/maven2/}")
        fi
        local source
        for source in "${urls[@]}"; do
            curl --fail --silent --show-error --location --retry 4 --retry-delay 10 "$source" --output "$scratch/$file" &&
                break
        done
        sha256sum --check --status <<< "$hash  $scratch/$file"
        mv -- "$scratch/$file" "$downloads/$file"
    elif ! sha256sum --check --status <<< "$hash  $downloads/$file"; then
        echo "Checksum mismatch for $downloads/$file" >&2
        return 1
    fi
}

unpack() {
    local name=$1 archive=$2
    [[ -d $out/source/$name ]] && return 0
    mkdir "$scratch/$name"
    tar -xf "$downloads/$archive" -C "$scratch/$name" --strip-components=1
    mv -- "$scratch/$name" "$out/source/$name"
}

download SDL2-2.32.10.zip https://github.com/libsdl-org/SDL/releases/download/release-2.32.10/SDL2-2.32.10.zip \
    12b2dc2eb8f2836100a7916b5d394a0c82f1f7e32693f95f98305403af242f08
download glslang-16.4.0.tar.gz https://github.com/KhronosGroup/glslang/archive/refs/tags/16.4.0.tar.gz \
    c634d6237eb0cc04d5ddf5dc9955daa175d82b0f8797acab45b49965e9f6df13
download vulkan-headers.tar.gz https://github.com/KhronosGroup/Vulkan-Headers/archive/refs/tags/vulkan-sdk-1.4.363.0.tar.gz \
    4a078be12bef21cfebc09d878b77a63cff9d68f899254a0b00d0e37ef73e7f7e
download volk.tar.gz https://github.com/zeux/volk/archive/refs/tags/vulkan-sdk-1.4.363.0.tar.gz \
    1547d8d74395d4048fb3f4a6313da56db626e89b55db238d0d7e8944c8a645f3
download mbedtls-3.6.4.tar.bz2 https://github.com/Mbed-TLS/mbedtls/releases/download/mbedtls-3.6.4/mbedtls-3.6.4.tar.bz2 \
    ec35b18a6c593cf98c3e30db8b98ff93e8940a8c4e690e66b41dfc011d678110
download curl-8.11.1.tar.gz https://github.com/curl/curl/releases/download/curl-8_11_1/curl-8.11.1.tar.gz \
    a889ac9dbba3644271bd9d1302b5c22a088893719b72be3487bc3d401e5c4e80
download imgui-5635ee0.tar.gz https://github.com/ocornut/imgui/archive/5635ee045a44345c42ab906d341018a3123568a6.tar.gz \
    9864066ec9f07d75e779a6f75ce4237ce27d4f4df195b553b3731bd07d36c1db
download openxr_loader_for_android-1.1.65.aar \
    https://repo1.maven.org/maven2/org/khronos/openxr/openxr_loader_for_android/1.1.65/openxr_loader_for_android-1.1.65.aar \
    a298c326085b09181c85235fb04d37510939bd30938ed4322c093c09780e8643

if [[ ! -d $out/source/SDL2-2.32.10 ]]; then
    unzip -q "$downloads/SDL2-2.32.10.zip" -d "$scratch"
    mv -- "$scratch/SDL2-2.32.10" "$out/source/"
fi
python3 "$repo/recompiler/tools/build_vulkan_dependencies.py" \
    --sdl-source "$out/source/SDL2-2.32.10" --glslang-archive "$downloads/glslang-16.4.0.tar.gz" \
    --build-root "$out/deps-build" --prefix "$deps" --android-ndk "$ndk" --cmake "$cmake" --jobs "$jobs"

unpack vulkan-headers vulkan-headers.tar.gz
unpack volk volk.tar.gz
unpack mbedtls mbedtls-3.6.4.tar.bz2
unpack curl curl-8.11.1.tar.gz
unpack imgui imgui-5635ee0.tar.gz
# OpenXR (VR build): headers and the arm64 loader from the Khronos package.
if [[ ! -d $deps/openxr ]]; then
    mkdir "$scratch/openxr"
    unzip -q "$downloads/openxr_loader_for_android-1.1.65.aar" 'prefab/modules/headers/include/*' \
        'jni/arm64-v8a/libopenxr_loader.so' -d "$scratch/openxr"
    mkdir -p "$deps/openxr/lib"
    mv -- "$scratch/openxr/prefab/modules/headers/include" "$deps/openxr/include"
    mv -- "$scratch/openxr/jni/arm64-v8a/libopenxr_loader.so" "$deps/openxr/lib/"
fi

common=(-G Ninja -DCMAKE_BUILD_TYPE=Release "-DCMAKE_TOOLCHAIN_FILE=$toolchain" -DANDROID_ABI=arm64-v8a
    -DANDROID_PLATFORM=android-29 -DANDROID_STL=c++_shared -DCMAKE_POSITION_INDEPENDENT_CODE=ON)
build_dependency() {
    local name=$1
    shift
    "$cmake" -S "$out/source/$name" -B "$out/deps-build/$name" "${common[@]}" \
        "-DCMAKE_INSTALL_PREFIX=$deps/target" "$@"
    "$cmake" --build "$out/deps-build/$name" --target install --parallel "$jobs"
}

build_dependency vulkan-headers
build_dependency volk -DVOLK_INSTALL=ON -DVOLK_PULL_IN_VULKAN=OFF "-DVULKAN_HEADERS_INSTALL_DIR=$deps/target"
build_dependency mbedtls -DENABLE_PROGRAMS=OFF -DENABLE_TESTING=OFF
build_dependency curl -DBUILD_CURL_EXE=OFF -DBUILD_SHARED_LIBS=OFF -DBUILD_TESTING=OFF \
    -DCURL_USE_OPENSSL=OFF -DCURL_USE_MBEDTLS=ON -DCURL_USE_LIBPSL=OFF -DCURL_USE_LIBSSH2=OFF \
    -DCURL_BROTLI=OFF -DCURL_ZSTD=OFF -DCURL_USE_GSSAPI=OFF -DUSE_NGHTTP2=OFF -DUSE_LIBIDN2=OFF \
    "-DMBEDTLS_INCLUDE_DIRS=$deps/target/include" "-DMBEDTLS_LIBRARY=$deps/target/lib/libmbedtls.a" \
    "-DMBEDX509_LIBRARY=$deps/target/lib/libmbedx509.a" "-DMBEDCRYPTO_LIBRARY=$deps/target/lib/libmbedcrypto.a"

"$cmake" -S "$repo/recompiler/port" -B "$out/runtime" "${common[@]}" \
    "-DCMAKE_FIND_ROOT_PATH=$deps/target;$deps/sdl2-vulkan;$deps/glslang-vulkan" \
    "-DCMAKE_PREFIX_PATH=$deps/target;$deps/sdl2-vulkan;$deps/glslang-vulkan" \
    "-DFETCHCONTENT_SOURCE_DIR_IMGUI=$out/source/imgui" \
    -DCMAKE_FIND_PACKAGE_PREFER_CONFIG=ON -DRBREW_BUILD_GAME=OFF -DRBREW_BUILD_TESTS=ON \
    -DRBREW_DIAGNOSTIC_RUNTIME=ON "-DRBREW_OPENXR_INCLUDE_DIR=$deps/openxr/include"
"$cmake" --build "$out/runtime" --parallel "$jobs" --target \
    gambit_runtime gambit_guest_bench gambit_memory_tests gambit_render_bench gambit_write_tracker_tests
