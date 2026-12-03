#!/usr/bin/env bash
# A/B measurement of the Quest optimizations on the headset.
#
# For each configuration the app is restarted with its switches, you walk to
# the same plaza spot (or level), press Enter, and the script samples the
# SplatPCPerf log for SECONDS seconds. A summary per configuration follows.
#
#   scripts/quest-ab.sh            # all configurations
#   SECONDS_PER_RUN=90 scripts/quest-ab.sh baseline all-on
set -euo pipefail

package=org.rebrewu.splatoon
activity=$package/.SplatoonActivity
seconds=${SECONDS_PER_RUN:-60}
out=${OUT_DIR:-build/quest/ab-$(date +%Y%m%d-%H%M%S)}
mkdir -p "$out"

declare -A configs=(
    [all-on]=""
    [no-write-track]="RBREW_WRITE_TRACK=0"
    [no-deferred-clears]="RBREW_DEFERRED_CLEARS=0"
    [no-thread-roles]="RBREW_THREAD_ROLES=0"
    [no-pool-reset]="RBREW_COMMAND_POOL_RESET=0"
    [no-exact-queries]="RBREW_QUERY_EXACT_READS=0"
    [no-srgb-list]="RBREW_SRGB_FORMAT_LIST=0"
    [baseline]="RBREW_WRITE_TRACK=0;RBREW_DEFERRED_CLEARS=0;RBREW_THREAD_ROLES=0;RBREW_COMMAND_POOL_RESET=0;RBREW_QUERY_EXACT_READS=0;RBREW_SRGB_FORMAT_LIST=0"
)
order=(all-on baseline no-write-track no-deferred-clears no-thread-roles no-pool-reset no-exact-queries
    no-srgb-list)
[[ $# -gt 0 ]] && order=("$@")

adb shell setprop log.tag.SplatPCPerf DEBUG
for name in "${order[@]}"; do
    [[ -v configs[$name] ]] || { echo "unknown configuration: $name" >&2; exit 1; }
    env=${configs[$name]}
    echo "== $name ${env:+($env)}"
    adb shell am force-stop "$package"
    sleep 1
    adb shell am start -n "$activity" --es rbrew_env "'$env'" > /dev/null
    read -r -p "   Go to the measuring spot, wait for shaders to settle, then press Enter... "
    adb logcat -c
    timeout "$seconds" adb logcat -s SplatPCPerf:D > "$out/$name.log" || true
    python3 - "$out/$name.log" "$name" <<'PY'
import re, statistics, sys
path, name = sys.argv[1], sys.argv[2]
rows = []
for line in open(path, errors="replace"):
    m = re.search(r"game ([\d.]+) FPS p95 ([\d.]+) ms p99 ([\d.]+) ms", line)
    if not m:
        continue
    extra = dict(re.findall(r"(barriers|folded|flushed|faults) ([\d.]+)", line))
    rows.append((float(m[1]), float(m[2]), float(m[3]), extra))
if not rows:
    print(f"   {name}: no SplatPCPerf samples (is the log tag enabled and the game in front?)")
    sys.exit(0)
fps = statistics.mean(r[0] for r in rows)
p95 = statistics.mean(r[1] for r in rows)
p99 = max(r[2] for r in rows)
def avg(key):
    vals = [float(r[3][key]) for r in rows if key in r[3]]
    return f"{statistics.mean(vals):.1f}" if vals else "-"
print(f"   {name}: {fps:.1f} FPS, p95 {p95:.2f} ms, worst p99 {p99:.2f} ms | per frame: "
      f"barriers {avg('barriers')} clears folded {avg('folded')} flushed {avg('flushed')} "
      f"write faults {avg('faults')} ({len(rows)} samples)")
PY
done
echo "Logs: $out"
