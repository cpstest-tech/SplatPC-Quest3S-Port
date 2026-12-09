#!/usr/bin/env bash
# Unattended plaza benchmark on the Quest: no need to wear the headset.
#
# Keeps the headset awake (proximity override), starts the installed app with
# an input script that presses ZL+ZR at the title and A through its dialogs,
# waits until the playable plaza draws (more than 4500 draws per frame: the
# title's plaza fly-by draws about 3300), waits WARMUP seconds, then measures
# MEASURE seconds from the guest frame CSV and the VrApi/SplatPCPerf logs.
# The first-person view follows the headset on the desk, so leave it still
# between runs.
#
#   scripts/quest-bench.sh <name> ["RBREW_X=1;RBREW_Y=2"]
#   RUNS=3 WARMUP=30 MEASURE=60 scripts/quest-bench.sh baseline
set -euo pipefail

name=${1:?usage: $0 <name> [env]}
extra_env=${2:-}
serial=${QUEST_SERIAL:-${ANDROID_SERIAL:-}}
runs=${RUNS:-2}
warmup=${WARMUP:-20}
measure=${MEASURE:-40}
plaza_scene=${SCENE:-2}
repo=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
out=${OUT_DIR:-$repo/build/quest/bench}/$name
package=org.rebrewu.splatoon
game_root=${GAME_ROOT:-internal}
case "$game_root" in
    internal) files=/data/data/$package/files; external_root=0 ;;
    external) files=/sdcard/Android/data/$package/files; external_root=1 ;;
    *) echo "GAME_ROOT must be internal or external." >&2; exit 1 ;;
esac
adb=(adb)
if [[ -n $serial ]]; then
    adb+=(-s "$serial")
fi
mkdir -p "$out"

script=$out/title-to-plaza.txt
{
    echo "# frame buttons lx ly rx ry touched x y: ZL+ZR at the title, then A through dialogs"
    for ((f = 240; f < 1500; f += 90)); do
        echo "$f c0 0 0 0 0 0 0 0"
        echo "$((f + 10)) 0 0 0 0 0 0 0 0"
        echo "$((f + 45)) 8000 0 0 0 0 0 0 0"
        echo "$((f + 53)) 0 0 0 0 0 0 0 0"
    done
} > "$script"
copy_to_root() {
    "${adb[@]}" shell -T "run-as $package sh -c 'cat > $files/$2'" < "$1"
}
copy_to_root "$script" title-to-plaza.txt
"${adb[@]}" shell setprop log.tag.SplatPCPerf DEBUG

# Some RBREW_* overrides are saved back to settings.ini / vr.ini by the game:
# restore the player's files after every run so runs cannot affect each other.
"${adb[@]}" shell am force-stop "$package"
for ini in settings.ini vr.ini; do
    "${adb[@]}" exec-out run-as "$package" cat "$files/$ini" > "$out/$ini.saved"
done
restore_ini() {
    for ini in settings.ini vr.ini; do
        copy_to_root "$out/$ini.saved" "$ini" || return
    done
}

cleanup() {
    "${adb[@]}" shell am force-stop "$package"
    restore_ini
}
trap cleanup EXIT

csv_rows() { "${adb[@]}" exec-out run-as "$package" cat "$files/bench.csv" 2> /dev/null | wc -l; }
plaza_frames() {
    "${adb[@]}" exec-out run-as "$package" cat "$files/bench.csv" 2> /dev/null |
        awk -F, -v s="$plaza_scene" 'NR > 1 && $2 == s && $9 > 4500 { n++ } END { print n + 0 }'
}

for ((run = 1; run <= runs; run++)); do
    tag=$out/run$run
    "${adb[@]}" shell am broadcast -a com.oculus.vrpowermanager.prox_close > /dev/null
    "${adb[@]}" shell am force-stop "$package"
    "${adb[@]}" shell run-as "$package" rm -f "$files/bench.csv"
    sleep 2
    "${adb[@]}" logcat -c
    env="RBREW_BENCHMARK_CSV=$files/bench.csv;RBREW_INPUT_SCRIPT=$files/title-to-plaza.txt${extra_env:+;$extra_env};RBREW_ANDROID_EXTERNAL_ROOT=$external_root"
    start=$(date +%s)
    "${adb[@]}" shell am start -a android.intent.action.MAIN -c com.oculus.intent.category.VR \
        -n "$package/.SplatoonActivity" --es rbrew_env "'$env'" > /dev/null
    sleep 2
    # Horizon OS refuses launches while a system dialog (Guardian, "put on the headset") is open.
    if ! "${adb[@]}" shell pidof "$package" > /dev/null ||
        "${adb[@]}" logcat -d | grep "Launch is blocked" > /dev/null; then
        echo "$name run $run: the app did not start (system dialog open in the headset?)" >&2
        exit 1
    fi
    until (($(plaza_frames) > 0)); do
        (($(date +%s) - start > 120)) && { echo "$name run $run: never reached the plaza" >&2; exit 1; }
        sleep 1
    done
    boot=$(($(date +%s) - start))
    sleep "$warmup"
    from=$(csv_rows)
    "${adb[@]}" logcat -c
    sleep "$measure"
    "${adb[@]}" logcat -d -s VrApi:I SplatPCPerf:D > "$tag.log"
    "${adb[@]}" exec-out run-as "$package" cat "$files/bench.csv" > "$tag.csv"
    "${adb[@]}" shell dumpsys thermalservice | grep -E "Thermal Status|mType=[0-3]," > "$tag.thermal" || true
    cleanup
    python3 "$repo/scripts/quest-bench-summary.py" "$tag.csv" "$tag.log" --from-row "$from" \
        --scene "$plaza_scene" --boot "$boot" --name "$name run $run" | tee "$tag.txt"
done
trap - EXIT
