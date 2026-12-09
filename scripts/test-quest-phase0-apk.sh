#!/usr/bin/env bash
set -euo pipefail

repo=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
sdk=${ANDROID_SDK_ROOT:-${ANDROID_HOME:-$HOME/Android/Sdk}}
ndk=${ANDROID_NDK_ROOT:-$sdk/ndk/28.2.13676358}
tools=$sdk/build-tools/35.0.0
readelf=$ndk/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-readelf
apk=${1:-$repo/build/quest/splatpc-quest-phase0.apk}
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT

"$tools/zipalign" -c -P 16 4 "$apk"
"$tools/apksigner" verify "$apk"
"$tools/aapt2" dump badging "$apk" > "$work/badging"
grep -q "^package: name='org.rebrewu.questphase0'" "$work/badging"
grep -qx "targetSdkVersion:'34'" "$work/badging"
grep -q "^launchable-activity: name='org.rebrewu.questphase0.HubActivity'" "$work/badging"
if grep -q '^application-debuggable' "$work/badging"; then
    echo "The distribution probe must be non-debuggable" >&2
    exit 1
fi

unzip -q "$apk" 'lib/arm64-v8a/*.so' 'assets/*.so' -d "$work"
payload=$work/assets/libsplatpc_phase0_payload.so
bootstrap=$work/lib/arm64-v8a/libsplatpc_phase0.so
test ! -e "$work/lib/arm64-v8a/libsplatpc_phase0_payload.so"
"$readelf" --dyn-syms "$payload" > "$work/payload.symbols"
"$readelf" --dyn-syms "$bootstrap" > "$work/bootstrap.symbols"
"$readelf" --dynamic "$bootstrap" > "$work/bootstrap.dynamic"
grep -Eq 'FUNC +GLOBAL +DEFAULT +[0-9]+ +SDL_main$' "$work/payload.symbols"
grep -Eq 'FUNC +GLOBAL +DEFAULT +[0-9]+ +JNI_OnLoad$' "$work/payload.symbols"
grep -Eq 'FUNC +GLOBAL +DEFAULT +[0-9]+ +SDL_main$' "$work/bootstrap.symbols"
grep -Eq 'FUNC +GLOBAL +DEFAULT +[0-9]+ +Java_org_libsdl_app_SDLActivity_nativeRunMain$' "$work/bootstrap.symbols"
if grep -q 'Shared library: \[libsplatpc_phase0_payload.so\]' "$work/bootstrap.dynamic"; then
    echo "The bootstrap must load the payload at run time" >&2
    exit 1
fi
