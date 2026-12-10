#!/usr/bin/env bash
# Screenshots of the game's frame in the plaza, for visual A/B checks: one launch per tag,
# frames FROM..TO every EVERY, saved as build/quest/bench/shots/<tag>-frame_NNNNN.bmp.
#   scripts/quest-shots.sh "a b c" ["RBREW_X=1"]
#   INPUT=my-script.txt FROM=1100 TO=2000 EVERY=150 GAMEPAD=1 scripts/quest-shots.sh "octo"
set -euo pipefail
tags=${1:?usage: $0 "<tags>" [env]}
extra_env=${2:-}
serial=${QUEST_SERIAL:-340YC10G8B09ZC}
from=${FROM:-1000} to=${TO:-1000} every=${EVERY:-200}
package=com.cpstest.splatquest
files=/data/data/$package/files
repo=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
out=$repo/build/quest/bench/shots
adb=(adb -s "$serial")
mkdir -p "$out"
input=$files/title-to-plaza.txt
if [[ -n ${INPUT:-} ]]; then
    "${adb[@]}" push "$INPUT" /data/local/tmp/shots-input.txt > /dev/null
    "${adb[@]}" shell "run-as $package cp /data/local/tmp/shots-input.txt files/"
    input=$files/shots-input.txt
fi
[[ ${GAMEPAD:-0} == 1 ]] && extra_env="RBREW_FRAME_DUMP_GAMEPAD=1${extra_env:+;$extra_env}"
for tag in $tags; do
    "${adb[@]}" shell am force-stop "$package"
    "${adb[@]}" shell "run-as $package rm -rf files/dump; run-as $package mkdir -p files/dump"
    env="RBREW_FRAME_DUMP_DIR=$files/dump;RBREW_FRAME_DUMP_EVERY=$every;RBREW_FRAME_DUMP_FROM=$from;RBREW_FRAME_DUMP_TO=$to"
    env="$env;RBREW_INPUT_SCRIPT=$input${extra_env:+;$extra_env}"
    "${adb[@]}" shell am start -a android.intent.action.MAIN -c com.oculus.intent.category.VR \
        -n "$package/.SplatoonActivity" --es rbrew_env "'$env'" > /dev/null
    sleep $((40 + to / 25))
    for f in $("${adb[@]}" shell "run-as $package ls files/dump"); do
        "${adb[@]}" exec-out run-as "$package" cat "files/dump/$f" > "$out/$tag-$f"
    done
done
"${adb[@]}" shell am force-stop "$package"
