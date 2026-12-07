#!/usr/bin/env bash
# Screenshots of the game's frame in the plaza, for visual A/B checks: one launch per tag,
# frames FROM..TO every EVERY, saved as build/quest/bench/shots/<tag>-frame_NNNNN.bmp.
#   scripts/quest-shots.sh "a b c" ["RBREW_X=1"]
set -euo pipefail
tags=${1:?usage: $0 "<tags>" [env]}
extra_env=${2:-}
serial=${QUEST_SERIAL:-340YC10G8B09ZC}
from=${FROM:-1000} to=${TO:-1000} every=${EVERY:-200}
package=org.rebrewu.splatoon
files=/data/data/$package/files
repo=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
out=$repo/build/quest/bench/shots
adb=(adb -s "$serial")
mkdir -p "$out"
for tag in $tags; do
    "${adb[@]}" shell am force-stop "$package"
    "${adb[@]}" shell "run-as $package rm -rf files/dump; run-as $package mkdir -p files/dump"
    env="RBREW_FRAME_DUMP_DIR=$files/dump;RBREW_FRAME_DUMP_EVERY=$every;RBREW_FRAME_DUMP_FROM=$from;RBREW_FRAME_DUMP_TO=$to"
    env="$env;RBREW_INPUT_SCRIPT=$files/title-to-plaza.txt${extra_env:+;$extra_env}"
    "${adb[@]}" shell am start -a android.intent.action.MAIN -c com.oculus.intent.category.VR \
        -n "$package/.SplatoonActivity" --es rbrew_env "'$env'" > /dev/null
    sleep $((40 + to / 40))
    for f in $("${adb[@]}" shell "run-as $package ls files/dump"); do
        "${adb[@]}" exec-out run-as "$package" cat "files/dump/$f" > "$out/$tag-$f"
    done
done
"${adb[@]}" shell am force-stop "$package"
