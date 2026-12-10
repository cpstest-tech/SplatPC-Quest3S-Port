#!/usr/bin/env bash
# Unattended plaza benchmark on the Quest: no need to wear the headset.
#
# Keeps the headset awake (proximity override), starts the installed app with
# an input script that presses ZL+ZR at the title (the manifest skips the news),
# waits until the playable plaza draws (more than 4500 draws per frame: the
# title's plaza fly-by draws about 3300), waits WARMUP seconds, then measures
# MEASURE seconds from the guest frame CSV and the VrApi/SplatQuestPerf logs.
# The first-person view follows the headset on the desk, so leave it still
# between runs.
#
#   scripts/quest-bench.sh <name> ["RBREW_X=1;RBREW_Y=2"]
#   RUNS=3 WARMUP=30 MEASURE=60 scripts/quest-bench.sh baseline
#   PROFILE=1 scripts/quest-bench.sh turn "RBREW_VR_TEST_TURN=180"   # also simpleperf + spike report
#   TOUCH="1100:512:54" SCENE=<id> MIN_DRAWS=1000 scripts/quest-bench.sh octo   # GamePad touch, other scene
#   INPUT_EXTRA=<file> ...   # more input lines ("frame buttons lx ly rx ry touched x y") merged into the script
#
# RBREW_VR_TEST_TURN=<degrees/s> adds a head turn to the headset on the desk (RBREW_VR_TEST_SWING=<degrees>:
# a swing to either side at that peak speed). The "turn" line of the summary says how far the shown image
# lags the head and how many degrees of the eyes' view it leaves black (hooks/vr_latency.h).
set -euo pipefail

name=${1:?usage: $0 <name> [env]}
extra_env=${2:-}
serial=${QUEST_SERIAL:-${ANDROID_SERIAL:-}}
runs=${RUNS:-2}
warmup=${WARMUP:-20}
measure=${MEASURE:-40}
plaza_scene=${SCENE:-2}
min_draws=${MIN_DRAWS:-4500}
repo=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
out=${OUT_DIR:-$repo/build/quest/bench}/$name
package=com.cpstest.splatquest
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
    echo "# frame buttons lx ly rx ry touched x y: ZL+ZR at the title (the news are skipped)"
    for ((f = 240; f < 1500; f += 90)); do
        echo "$f c0 0 0 0 0 0 0 0"
        echo "$((f + 10)) 0 0 0 0 0 0 0 0"
    done
    # TOUCH="frame:x:y ...": GamePad touches held for 10 frames (e.g. 512:54 Octo Valley, 534:331 Battle Dojo).
    for touch in ${TOUCH:-}; do
        IFS=: read -r tf tx ty <<< "$touch"
        echo "$tf 0 0 0 0 0 1 $tx $ty"
        echo "$((tf + 10)) 0 0 0 0 0 0 0 0"
    done
    if [[ -n ${INPUT_EXTRA:-} ]]; then grep -v '^#' "$INPUT_EXTRA"; fi
} | sort -n > "$script" # frames must increase
copy_to_root() {
    "${adb[@]}" shell -T "run-as $package sh -c 'cat > $files/$2'" < "$1"
}
copy_to_root "$script" title-to-plaza.txt
"${adb[@]}" shell setprop log.tag.SplatQuestPerf DEBUG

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
        awk -F, -v s="$plaza_scene" -v d="$min_draws" 'NR > 1 && $2 == s && $9 > d { n++ } END { print n + 0 }'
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
        (($(date +%s) - start > ${BOOT_TIMEOUT:-120})) && { echo "$name run $run: never reached the plaza" >&2; exit 1; }
        sleep 5
    done
    boot=$(($(date +%s) - start))
    sleep "$warmup"
    from=$(csv_rows)
    "${adb[@]}" logcat -c
    if [[ ${PROFILE:-0} == 1 ]]; then
        "${adb[@]}" shell simpleperf record --app "$package" -e cpu-clock -f 1000 --clockid monotonic \
            --call-graph fp --duration "$measure" -o /data/local/tmp/bench.data > "$tag.simpleperf.log" 2>&1 &
    fi
    sleep "$measure"
    wait
    "${adb[@]}" logcat -d -s VrApi:I SplatQuestPerf:D > "$tag.log"
    "${adb[@]}" exec-out run-as "$package" cat "$files/bench.csv" > "$tag.csv"
    "${adb[@]}" shell dumpsys thermalservice | grep -E "Thermal Status|mType=[0-3]," > "$tag.thermal" || true
    cleanup
    python3 "$repo/scripts/quest-bench-summary.py" "$tag.csv" "$tag.log" --from-row "$from" \
        --scene "$plaza_scene" --boot "$boot" --name "$name run $run" | tee "$tag.txt"
    if [[ ${PROFILE:-0} == 1 ]]; then
        "${adb[@]}" pull /data/local/tmp/bench.data "$tag.data" > /dev/null
        simpleperf=${SIMPLEPERF:-$HOME/Android/Sdk/ndk/28.2.13676358/simpleperf/bin/linux/x86_64/simpleperf}
        "$simpleperf" report-sample -i "$tag.data" --show-callchain --symdir "$repo/build/quest/game-runtime" \
            > "$tag.samples.txt" 2> /dev/null
        python3 "$repo/scripts/quest-spike-report.py" "$tag.csv" "$tag.samples.txt" | tee "$tag.spikes.txt"
    fi
done
trap - EXIT
