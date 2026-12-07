#!/usr/bin/env python3
"""Self time of functions per source line, from a quest-bench.sh PROFILE=1 run.

    scripts/quest-profile-lines.py run1.samples.txt build/quest/game-runtime/libSplatoon.so <frames> fn [fn...]

The library must be the one the profiled APK was built from: copy it before rebuilding.
<frames> is the number of guest frames in the window (first line of quest-spike-report.py).
cpu-clock samples are 1 ms each. A leaf without a frame record (memcpy, memcmp) is attributed
by fp unwinding to its caller's caller.
"""
import collections
import os
import re
import subprocess
import sys

samples, lib, frames, funcs = sys.argv[1], sys.argv[2], float(sys.argv[3]), sys.argv[4:]
ndk = os.environ.get("NDK", os.path.expanduser("~/Android/Sdk/ndk/28.2.13676358"))
symbolizer = f"{ndk}/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-symbolizer"

counts, total = collections.Counter(), collections.Counter()
current, in_chain = {}, False


def flush():
    symbol = current.get("symbol", "")
    for f in funcs:
        if f + "(" in symbol:
            counts[(f, current["vaddr"])] += 1
            total[f] += 1


for line in open(samples, errors="replace"):
    text = line.strip()
    if text == "sample:":
        if current:
            flush()
        current, in_chain = {}, False
    elif text == "callchain:":
        in_chain = True
    elif not in_chain:
        if text.startswith("vaddr_in_file:") and "vaddr" not in current:
            current["vaddr"] = text.split()[1]
        elif text.startswith("symbol:") and "symbol" not in current:
            current["symbol"] = text[8:]
if current:
    flush()

addresses = sorted({a for (_, a) in counts})
out = subprocess.run([symbolizer, f"--obj={lib}", "--inlines"], input="\n".join("0x" + a for a in addresses),
                     capture_output=True, text=True).stdout
where = {}
for address, block in zip(addresses, out.strip("\n").split("\n\n")):
    lines = [l.strip() for l in block.split("\n") if re.search(r"\.(cpp|h|hpp|inc):\d+", l)]
    where[address] = lines[0].split("/")[-1] if lines else "?"  # innermost inlined source line
for f in funcs:
    per_line = collections.Counter()
    for (g, a), n in counts.items():
        if g == f:
            per_line[where[a]] += n
    print(f"== {f}: {total[f] / frames:.2f} ms/frame self")
    for location, n in per_line.most_common(25):
        print(f"  {n / frames:6.3f} ms  {location}")
