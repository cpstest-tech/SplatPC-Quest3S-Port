#!/usr/bin/env python3
"""Compare interleaved quest-bench.sh runs: per-run means, difference to a control, 95% CI (Welch)."""
import csv
import glob
import math
import re
import statistics
import sys

# Two-sided 95% Student t quantiles by degrees of freedom.
T95 = {1: 12.71, 2: 4.303, 3: 3.182, 4: 2.776, 5: 2.571, 6: 2.447, 7: 2.365, 8: 2.306, 9: 2.262, 10: 2.228,
       12: 2.179, 15: 2.131, 20: 2.086, 30: 2.042}


def t95(df):
    return T95[min(T95, key=lambda k: (abs(k - df), k))]


def run_stats(txt):
    text = open(txt).read()
    fps = float(re.search(r"game ([\d.]+) FPS", text)[1])
    p95 = float(re.search(r"p95 ([\d.]+)", text)[1])
    hitches = int(re.search(r"hitches>50ms (\d+)", text)[1])
    thermal = txt.replace(".txt", ".thermal")
    status, hottest = "-", 0.0
    try:
        th = open(thermal).read()
        status = re.search(r"Thermal Status: (\d+)", th)[1]
        hottest = max(float(v) for v in re.findall(r"mValue=([\d.]+), mType=[01],", th))
    except (OSError, TypeError, ValueError):
        pass
    return fps, p95, hitches, status, hottest


def main():
    bench, control, variants = sys.argv[1], sys.argv[2], sys.argv[3:]
    data = {}
    for name in [control] + variants:
        runs = [run_stats(f) for f in sorted(glob.glob(f"{bench}/{name}-r*/run1.txt"))]
        data[name] = runs
    base = [r[0] for r in data[control]]
    for name in [control] + variants:
        runs = data[name]
        fps = [r[0] for r in runs]
        line = (f"{name:22} n={len(fps)} FPS {statistics.mean(fps):6.2f} (runs {' / '.join(f'{v:.2f}' for v in fps)}) "
                f"p95 {statistics.mean(r[1] for r in runs):.1f} hitches {sum(r[2] for r in runs)} "
                f"thermal status {','.join(sorted({r[3] for r in runs}))} hottest CPU/GPU {max(r[4] for r in runs):.1f} C")
        if name != control and len(fps) > 1 and len(base) > 1:
            va, vb = statistics.variance(fps) / len(fps), statistics.variance(base) / len(base)
            diff = statistics.mean(fps) - statistics.mean(base)
            df = (va + vb) ** 2 / (va ** 2 / (len(fps) - 1) + vb ** 2 / (len(base) - 1)) if va + vb else 1
            half = t95(round(df)) * math.sqrt(va + vb)
            pct = 100 * diff / statistics.mean(base)
            verdict = "REAL" if abs(diff) > half else "noise"
            line += f"\n{'':22} vs {control}: {diff:+.2f} FPS ({pct:+.1f}%), 95% CI [{diff - half:+.2f}, {diff + half:+.2f}] -> {verdict}"
        print(line)


if __name__ == "__main__":
    main()
