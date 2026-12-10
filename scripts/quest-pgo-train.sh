#!/usr/bin/env bash
# Retrains the Quest PGO profile (recompiler/port/pgo/splatoon-quest.profdata.xz) after large code changes.
#
#   scripts/quest-pgo-train.sh '<path>/code/Gambit.rpx'
#       Builds the instrumented APK, plays the plaza (still and turning), Octo Valley and Octo Valley with
#       shooting, swimming and jumping (scripts/bench-inputs/octo-action.txt) with the input scripts of
#       quest-bench.sh, merges the counters and compresses the profile into the repository.
#   scripts/quest-pgo-train.sh --merge
#       Adds a session played by hand with the instrumented APK (PGO=generate build, launched from the
#       headset menu: it writes files/pgo.profraw every 3000 frames) to the scripted runs above.
# Then rebuild normally: scripts/build-android-game-apk.sh uses the committed profile.
set -euo pipefail

repo=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
serial=${QUEST_SERIAL:-340YC10G8B09ZC}
adb=(adb -s "$serial")
package=com.cpstest.splatquest
files=/data/data/$package/files
out=$repo/build/quest/pgo
profdata=${LLVM_PROFDATA:-$HOME/Android/Sdk/ndk/28.2.13676358/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-profdata}
mkdir -p "$out"

if [[ ${1:-} == --merge ]]; then
    "${adb[@]}" exec-out run-as "$package" cat files/pgo.profraw > "$out/pgo-played-$(date +%Y%m%d-%H%M%S).profraw"
else
    rpx=${1:?usage: $0 <Gambit.rpx> | --merge}
    PGO=generate VR=1 "$repo/scripts/build-android-game-apk.sh" "$rpx"
    "${adb[@]}" install --no-incremental -r "$repo/build/quest/splatoon-vr.apk"
    rm -f "$out"/pgo-plaza.profraw "$out"/pgo-turn.profraw "$out"/pgo-octo.profraw "$out"/pgo-action.profraw
    "${adb[@]}" shell "run-as $package sh -c 'rm -f files/pgo-*.profraw'"

    # name, frame at which the counters are written, extra game variables, extra quest-bench variables
    train() {
        local name=$1 frames=$2 env=$3
        # The instrumented game runs at ~24 FPS: allow it time to reach the scene and the dump frame.
        env ${4:-} BOOT_TIMEOUT=600 RUNS=1 WARMUP=90 MEASURE=120 "$repo/scripts/quest-bench.sh" "pgo-$name" \
            "RBREW_OFFLINE=1;RBREW_PGO_FILE=$files/pgo-$name.profraw;RBREW_PGO_DUMP_FRAMES=$frames${env:+;$env}" ||
            true
        "${adb[@]}" exec-out run-as "$package" cat "files/pgo-$name.profraw" > "$out/pgo-$name.profraw"
    }
    train plaza 3000 ""
    train turn 3000 "RBREW_VR_TEST_TURN=180"
    train octo 4200 "" "TOUCH=1100:512:54 SCENE=3 MIN_DRAWS=1000"
    train action 6800 "" "TOUCH=1100:512:54 SCENE=3 MIN_DRAWS=1000 INPUT_EXTRA=$repo/scripts/bench-inputs/octo-action.txt"
fi

"$profdata" merge -o "$out/splatoon.profdata" "$out"/pgo-*.profraw
xz -9 -T0 -c "$out/splatoon.profdata" > "$repo/recompiler/port/pgo/splatoon-quest.profdata.xz"
echo "Profile updated: recompiler/port/pgo/splatoon-quest.profdata.xz"
