#!/usr/bin/env bash
# Copies a desktop shader cache to the Quest, so the first session on the
# headset does not stop the render thread to translate and compile every new
# shader (Android waits for each compile: 0.5-1 s hitches on new effects).
#
#   scripts/quest-push-cache.sh <desktop vulkan_cache directory>
#
# The directory is the one next to the desktop executable. Copied:
#   translated/  R700 translations, the translation pack and the warm-up list
#   spirv/       compiled SPIR-V modules
# pipelines.bin belongs to the desktop driver and is left out. The headset's own
# warm-up list is merged into the desktop one (the runtime drops duplicates and
# pipelines with formats the Quest lacks), so nothing it recorded is lost.
set -euo pipefail

src=${1:?usage: $0 <desktop vulkan_cache directory>}
package=com.cpstest.splatquest
remote=/data/local/tmp/rbrew-cache
for dir in translated spirv; do
    [[ -d $src/$dir ]] || { echo "missing $src/$dir" >&2; exit 1; }
done

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cp -r "$src/translated" "$src/spirv" "$work/"

adb shell am force-stop "$package"
# Warm-up lists: an 8-byte header, then records. Append the headset's records.
for warm in "$work"/translated/*warm.bin; do
    [[ -e $warm ]] || continue
    name=$(basename "$warm")
    if adb exec-out run-as "$package" cat "files/vulkan_cache/translated/$name" > "$work/quest-$name" 2>/dev/null &&
        [[ $(head -c 4 "$work/quest-$name" | od -An -tx1 | tr -d ' ') == "5242574d" ]]; then
        tail -c +9 "$work/quest-$name" >> "$warm"
        echo "merged the headset's $name"
    fi
    rm -f "$work/quest-$name"
done

adb shell rm -rf "$remote"
adb shell mkdir -p "$remote"
adb push "$work/translated" "$work/spirv" "$remote/" > /dev/null
adb shell chmod -R a+rX "$remote"
adb shell run-as "$package" sh -c "'mkdir -p files/vulkan_cache && cp -r $remote/translated $remote/spirv files/vulkan_cache/'"
adb shell rm -rf "$remote"
echo "copied $(find "$work/translated" -type f | wc -l) translations and $(find "$work/spirv" -type f | wc -l) SPIR-V modules"
