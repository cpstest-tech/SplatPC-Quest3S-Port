#!/usr/bin/env bash
# Unattended plaza benchmark on the Quest: no need to wear the headset.
#
# Keeps the headset awake (proximity override), starts the installed app with
# an input script that presses ZL+ZR at the title (the manifest skips the news),
# waits until the playable plaza draws (more than 4500 draws per frame: the
# title's plaza fly-by draws about 3300), waits WARMUP seconds, then measures
# MEASURE seconds from the guest frame CSV and the VrApi/SplatPCPerf logs.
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
serial=${QUEST_SERIAL:-340YC10G8B09ZC}
runs=${RUNS:-2}
warmup=${WARMUP:-20}
measure=${MEASURE:-40}
plaza_scene=${SCENE:-2}
min_draws=${MIN_DRAWS:-4500}
repo=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
out=${OUT_DIR:-$repo/build/quest/bench}/$name
package=org.rebrewu.splatoon
files=/data/data/$package/files
adb=(adb -s "$serial")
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
"${adb[@]}" push "$script" /data/local/tmp/title-to-plaza.txt > /dev/null
"${adb[@]}" shell "run-as $package cp /data/local/tmp/title-to-plaza.txt files/"
"${adb[@]}" shell setprop log.tag.SplatPCPerf DEBUG

# Some RBREW_* overrides are saved back to settings.ini / vr.ini by the game:
# restore the player's files after every run so runs cannot affect each other.
for ini in settings.ini vr.ini; do
    "${adb[@]}" exec-out run-as "$package" cat "files/$ini" > "$out/$ini.saved"
done
restore_ini() {
    for ini in settings.ini vr.ini; do
        "${adb[@]}" push "$out/$ini.saved" "/data/local/tmp/$ini" > /dev/null
        "${adb[@]}" shell "run-as $package cp /data/local/tmp/$ini files/$ini"
    done
}

csv_rows() { "${adb[@]}" exec-out run-as "$package" cat files/bench.csv 2> /dev/null | wc -l; }
plaza_frames() {
    "${adb[@]}" exec-out run-as "$package" cat files/bench.csv 2> /dev/null |
        awk -F, -v s="$plaza_scene" -v d="$min_draws" 'NR > 1 && $2 == s && $9 > d { n++ } END { print n + 0 }'
}

for ((run = 1; run <= runs; run++)); do
    tag=$out/run$run
    "${adb[@]}" shell am broadcast -a com.oculus.vrpowermanager.prox_close > /dev/null
    "${adb[@]}" shell am force-stop "$package"
    "${adb[@]}" shell "run-as $package rm -f files/bench.csv"
    sleep 2
    "${adb[@]}" logcat -c
    env="RBREW_BENCHMARK_CSV=$files/bench.csv;RBREW_INPUT_SCRIPT=$files/title-to-plaza.txt${extra_env:+;$extra_env}"
    "${adb[@]}" shell am start -a android.intent.action.MAIN -c com.oculus.intent.category.VR \
        -n "$package/.SplatoonActivity" --es rbrew_env "'$env'" > /dev/null
    start=$(date +%s)
    sleep 15
    # Horizon OS refuses launches while a system dialog (Guardian, "put on the headset") is open.
    if ! "${adb[@]}" shell pidof "$package" > /dev/null ||
        "${adb[@]}" logcat -d | grep -q "Launch is blocked"; then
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
    "${adb[@]}" logcat -d -s VrApi:I SplatPCPerf:D > "$tag.log"
    "${adb[@]}" exec-out run-as "$package" cat files/bench.csv > "$tag.csv"
    "${adb[@]}" shell dumpsys thermalservice | grep -E "Thermal Status|mType=[0-3]," > "$tag.thermal" || true
    "${adb[@]}" shell am force-stop "$package"
    restore_ini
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
