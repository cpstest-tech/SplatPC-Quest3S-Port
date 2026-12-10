#!/usr/bin/env python3
"""Collect actual presentation timestamps for the Splatoon Android surface."""

import argparse
import csv
import io
import math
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


def report(label, intervals):
    if len(intervals) < 29:
        raise SystemExit(f"{label}: only {len(intervals)} frame intervals")

    percentiles = statistics.quantiles(intervals, n=100, method="inclusive")
    print(
        f"{label}: {1000 / statistics.mean(intervals):.2f} FPS, "
        f"P50 {statistics.median(intervals):.2f} ms, "
        f"P95 {percentiles[94]:.2f} ms, P99 {percentiles[98]:.2f} ms "
        f"({len(intervals)} intervals)"
    )


def presentation_intervals(timestamps):
    times = sorted(set(timestamps))
    return [(end - start) / 1e6 for start, end in zip(times, times[1:])]


def guest_frames(data, start_ns, end_ns):
    reader = csv.DictReader(io.StringIO(data))
    required = {"Monotonic_ns", "FrameTime_ms"}
    if not required.issubset(reader.fieldnames or ()):
        raise ValueError("the guest CSV has no timestamps or frame durations")

    rows = []
    intervals = []
    for row in reader:
        # The app may still be writing the last row while ADB reads the file.
        try:
            timestamp = int(row["Monotonic_ns"])
            interval = float(row["FrameTime_ms"])
        except (ValueError, TypeError):
            continue
        if start_ns <= timestamp <= end_ns and math.isfinite(interval) and interval > 0:
            rows.append(row)
            intervals.append(interval)
    return reader.fieldnames, rows, intervals


def report_guest(output, start_ns, end_ns):
    try:
        deadline = time.monotonic() + 4
        while True:
            data = subprocess.check_output(
                ["adb", "exec-out", "run-as", "com.cpstest.splatquest", "cat", "files/quest-frames.csv"],
                text=True,
                timeout=5,
            )
            fields, rows, intervals = guest_frames(data, start_ns, end_ns)
            # The native writer flushes every 60 frames. Give it time to
            # publish the tail without extending the measured interval.
            if (rows and int(rows[-1]["Monotonic_ns"]) >= end_ns - 100_000_000) or time.monotonic() >= deadline:
                break
            time.sleep(0.5)
    except (subprocess.SubprocessError, ValueError) as error:
        raise SystemExit(f"Guest CSV unavailable: {error}") from error

    output.parent.mkdir(parents=True, exist_ok=True)
    with output.open("w", newline="") as file:
        writer = csv.DictWriter(file, fieldnames=fields)
        writer.writeheader()
        writer.writerows(rows)
    report("Game frames", intervals)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path, help="output CSV")
    parser.add_argument("--seconds", type=float, default=12)
    parser.add_argument("--guest-output", type=Path, help="also save guest frames during the measured interval")
    args = parser.parse_args()
    if not 0 < args.seconds < float("inf"):
        parser.error("--seconds must be a positive finite duration")

    if args.guest_output is not None and args.guest_output.resolve() == args.output.resolve():
        parser.error("presentation and guest CSVs must use different paths")

    layers = adb_shell("dumpsys SurfaceFlinger --list").splitlines()
    layer = next(
        (
            name
            for name in reversed(layers)
            if name.startswith("SurfaceView[com.cpstest.splatquest/") and "](BLAST)" in name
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

    report("Actual presentation", presentation_intervals(row[1] for row in samples))
    report("Desired presentation", presentation_intervals(row[0] for row in samples))
    if args.guest_output is not None:
        report_guest(args.guest_output, samples[0][1], samples[-1][1])


if __name__ == "__main__":
    main()
