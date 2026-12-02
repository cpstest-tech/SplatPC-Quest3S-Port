#!/usr/bin/env bash
set -euo pipefail

repo=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
sdk=${ANDROID_SDK_ROOT:-${ANDROID_HOME:-$HOME/Android/Sdk}}
ndk=${ANDROID_NDK_ROOT:-$sdk/ndk/28.2.13676358}
adb=${ADB:-$sdk/platform-tools/adb}
out=${1:-$repo/build/quest}
libcxx=$ndk/toolchains/llvm/prebuilt/linux-x86_64/sysroot/usr/lib/aarch64-linux-android/libc++_shared.so
programs=(gambit_guest_bench gambit_memory_tests gambit_render_bench)
artifacts=("$libcxx")
for program in "${programs[@]}"; do
    artifacts+=("$out/runtime/$program")
done

for artifact in "${artifacts[@]}"; do
    if [[ ! -f $artifact ]]; then
        echo "Missing $artifact. Run scripts/build-android-runtime.sh first." >&2
        exit 1
    fi
done

abi=$("$adb" shell getprop ro.product.cpu.abi | tr -d '\r')
if [[ $abi != arm64-v8a ]]; then
    echo "Expected arm64-v8a, got $abi" >&2
    exit 1
fi

remote=$("$adb" shell mktemp -d /data/local/tmp/rebrew-runtime.XXXXXX | tr -d '\r')
if [[ ! $remote =~ ^/data/local/tmp/rebrew-runtime\.[a-zA-Z0-9]+$ ]]; then
    echo "Unexpected device directory: $remote" >&2
    exit 1
fi
trap '"$adb" shell rm -rf "$remote" >/dev/null' EXIT
"$adb" push "${artifacts[@]}" "$remote/"
"$adb" shell "cd '$remote' && chmod 755 ${programs[*]}"

status=0
run_test() {
    local binary=$1 mode=$2
    echo "Running $mode on Android"
    "$adb" shell "cd '$remote' && LD_LIBRARY_PATH='$remote' './$binary' '$mode'" || status=1
}

run_test gambit_guest_bench paired_equivalence
run_test gambit_guest_bench psq_equivalence
run_test gambit_memory_tests policy
run_test gambit_memory_tests allocator
run_test gambit_memory_tests transfers
run_test gambit_render_bench geometry
run_test gambit_render_bench fallback
exit "$status"
