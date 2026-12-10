#!/usr/bin/env python3
"""Summarise one quest-bench.sh run: guest frame CSV plus VrApi/SplatQuestPerf log."""
import argparse
import csv
import re
import statistics


def percentile(values, p):
    ordered = sorted(values)
    return ordered[min(len(ordered) - 1, int(round(p / 100 * (len(ordered) - 1))))]


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("csv")
    parser.add_argument("log")
    parser.add_argument("--from-row", type=int, default=0)
    parser.add_argument("--scene", type=int, default=2)
    parser.add_argument("--boot", type=int, default=0)
    parser.add_argument("--name", default="run")
    args = parser.parse_args()

    with open(args.csv, newline="") as f:
        rows = list(csv.DictReader(f))[max(0, args.from_row - 1):]
    rows = [r for r in rows if int(r["Scene"]) == args.scene and float(r["FrameTime_ms"]) > 0]
    if not rows:
        print(f"{args.name}: no frames in scene {args.scene}")
        return
    times = [float(r["FrameTime_ms"]) for r in rows]
    work = [float(r["GuestWork_ms"]) for r in rows]
    worst = sorted(times)[-max(1, len(times) // 100):]
    hitches = sum(t > 50 for t in times)
    compiles = sum(int(r["ShaderCompiles"]) for r in rows)
    draws = statistics.mean(int(r["Draws"]) for r in rows)

    vr = {"GPU%": [], "CPU%": [], "Stale": [], "FPS": [], "App": [], "Temp": []}
    perf = {"barriers": [], "faults": []}
    turn = {"age": [], "offset": [], "max": [], "uncovered": [], "worst": [], "share": []}
    turn_re = re.compile(
        r"vr turn: .*age ([\d.]+) ms .*offset ([\d.]+) max ([\d.]+) deg \| uncovered ([\d.]+) max ([\d.]+) deg, "
        r"frames ([\d.]+)%"
    )
    for line in open(args.log, errors="replace"):
        if "VrApi" in line and "GPU%=" in line:
            vr["GPU%"].append(float(re.search(r"GPU%=([\d.]+)", line)[1]))
            vr["CPU%"].append(float(re.search(r"CPU%=([\d.]+)", line)[1]))
            vr["Stale"].append(int(re.search(r"Stale=(\d+)", line)[1]))
            vr["FPS"].append(int(re.search(r"FPS=(\d+)", line)[1]))
            vr["App"].append(float(re.search(r"App=([\d.]+)ms", line)[1]))
            vr["Temp"].append(float(re.search(r"Temp=([\d.]+)C", line)[1]))
        elif "vr turn:" in line:
            m = turn_re.search(line)
            if m:
                for key, value in zip(turn, m.groups()):
                    turn[key].append(float(value))
        elif "SplatQuestPerf" in line:
            for key in perf:
                m = re.search(key + r" ([\d.]+)", line)
                if m:
                    perf[key].append(float(m[1]))

    def avg(values, fmt="{:.2f}"):
        return fmt.format(statistics.mean(values)) if values else "-"

    mean = statistics.mean(times)
    print(
        f"{args.name}: {len(times)} frames | game {1000 / mean:.2f} FPS, mean {mean:.2f} ms, "
        f"median {statistics.median(times):.2f}, p95 {percentile(times, 95):.2f}, p99 {percentile(times, 99):.2f}, "
        f"1% low {1000 / statistics.mean(worst):.1f} FPS, hitches>50ms {hitches}, max {max(times):.1f} | "
        f"guest work {statistics.mean(work):.2f} ms | draws {draws:.0f} | shader compiles {compiles} | "
        f"display {avg(vr['FPS'], '{:.0f}')} Hz stale/s {avg(vr['Stale'], '{:.1f}')} GPU {avg(vr['GPU%'])} "
        f"CPU {avg(vr['CPU%'])} xr-app {avg(vr['App'])} ms temp {avg(vr['Temp'], '{:.0f}')}C | "
        f"barriers {avg(perf['barriers'], '{:.1f}')} | boot {args.boot}s"
    )
    if turn["age"]:
        print(
            f"{args.name} turn: image age {avg(turn['age'], '{:.1f}')} ms | layer offset {avg(turn['offset'])} deg "
            f"(max {max(turn['max']):.2f}) | uncovered {avg(turn['uncovered'])} deg (max {max(turn['worst']):.2f}), "
            f"{avg(turn['share'], '{:.1f}')}% of display frames"
        )


if __name__ == "__main__":
    main()
