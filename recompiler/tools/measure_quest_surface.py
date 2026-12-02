#!/usr/bin/env python3
"""Collect actual presentation timestamps for the Splatoon Android surface."""

import argparse
import csv
from pathlib import Path
import shlex
import statistics
import subprocess
import time


def adb_shell(command):
    return subprocess.check_output(["adb", "shell", command], text=True, timeout=5)


def snapshot(command):
    return {
        tuple(map(int, fields))
        for line in adb_shell(command).splitlines()
        if len(fields := line.split()) == 3
        and all(value.isdigit() and 0 < int(value) < 2**63 - 1 for value in fields)
    }


def report(label, timestamps):
    times = sorted(set(timestamps))
    intervals = [(end - start) / 1e6 for start, end in zip(times, times[1:])]
    if len(intervals) < 29:
        raise SystemExit(f"{label}: only {len(intervals)} frame intervals")

    percentiles = statistics.quantiles(intervals, n=100, method="inclusive")
    print(
        f"{label}: {1000 / statistics.mean(intervals):.2f} FPS, "
        f"P50 {statistics.median(intervals):.2f} ms, "
        f"P95 {percentiles[94]:.2f} ms, P99 {percentiles[98]:.2f} ms "
        f"({len(intervals)} intervals)"
    )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path, help="output CSV")
    parser.add_argument("--seconds", type=float, default=12)
    args = parser.parse_args()
    if not 0 < args.seconds < float("inf"):
        parser.error("--seconds must be a positive finite duration")

    layers = adb_shell("dumpsys SurfaceFlinger --list").splitlines()
    layer = next(
        (
            name
            for name in reversed(layers)
            if name.startswith("SurfaceView[org.rebrewu.splatoon/") and "](BLAST)" in name
        ),
        None,
    )
    if layer is None:
        raise SystemExit("Splatoon has no visible SurfaceView. Bring the game to the foreground.")

    command = "dumpsys SurfaceFlinger --latency " + shlex.quote(layer)
    first = max((row[1] for row in snapshot(command)), default=0)
    samples = set()
    deadline = time.monotonic() + args.seconds
    while time.monotonic() < deadline:
        samples.update(row for row in snapshot(command) if row[1] > first)
        time.sleep(0.35)
    samples = sorted(samples, key=lambda row: row[1])

    args.output.parent.mkdir(parents=True, exist_ok=True)
    with args.output.open("w", newline="") as file:
        writer = csv.writer(file)
        writer.writerow(("Desired_ns", "Presented_ns", "Ready_ns"))
        writer.writerows(samples)

    report("Desired presentation", (row[0] for row in samples))
    report("Actual presentation", (row[1] for row in samples))


if __name__ == "__main__":
    main()
