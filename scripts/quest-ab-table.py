#!/usr/bin/env python3
"""Mean and spread per configuration of quest-bench.sh runs named <prefix>-<config>-r<N>.

    scripts/quest-ab-table.py <prefix>          # e.g. runs ab1-p0-r1, ab1-p0-r2, ab1-p1-r1 ...
"""
import collections
import glob
import os
import re
import statistics
import sys

prefix = sys.argv[1]
root = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "build", "quest", "bench") + "/"
data = collections.defaultdict(lambda: collections.defaultdict(list))
for path in sorted(glob.glob(f"{root}{prefix}-*-r*/run1.txt")):
    config = re.match(rf"{re.escape(root + prefix)}-(.*)-r\d+/", path)[1]
    text = open(path).read()
    m = re.search(r"game ([\d.]+) FPS.*p95 ([\d.]+).*hitches>50ms (\d+).*stale/s ([\d.]+) GPU ([\d.]+)", text)
    if m:
        for k, v in zip(["fps", "p95", "hitch", "stale", "gpu"], m.groups()):
            data[config][k].append(float(v))
    m = re.search(r"image age ([\d.]+) ms \| layer offset ([\d.]+) deg \(max ([\d.]+)\) \| "
                  r"uncovered ([\d.]+) deg \(max ([\d.]+)\), ([\d.]+)%", text)
    if m:
        for k, v in zip(["age", "offset", "offmax", "unc", "uncmax", "uncfr"], m.groups()):
            data[config][k].append(float(v))
keys = ["fps", "p95", "hitch", "stale", "gpu", "age", "offset", "offmax", "unc", "uncmax", "uncfr"]
print("config".ljust(14) + "".join(k.rjust(14) for k in keys))
for config, d in data.items():
    row = config.ljust(14)
    for k in keys:
        v = d.get(k, [])
        spread = statistics.stdev(v) if len(v) > 1 else 0
        row += (f"{statistics.mean(v):.2f}±{spread:.2f}" if v else "-").rjust(14)
    print(row + f"  n={len(d['fps'])}")
