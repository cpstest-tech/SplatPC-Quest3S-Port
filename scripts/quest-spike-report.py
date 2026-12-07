#!/usr/bin/env python3
"""Where the time of slow frames goes: simpleperf samples matched to the guest frame CSV.

Each sample (recorded with --clockid monotonic) falls in the frame whose CSV interval holds it.
Prints, per thread and per function, the CPU time per frame in slow frames and in normal ones,
sorted by the difference: what a slow frame does that a normal frame does not.

  simpleperf report-sample -i perf.data --symdir <unstripped libs> > samples.txt
  scripts/quest-spike-report.py bench.csv samples.txt [--slow-ms 45] [--top 40]
"""
import argparse
import bisect
import collections
import csv
import re


def read_samples(path, depth):
    sample = None
    in_chain = False
    with open(path, errors="replace") as f:
        for line in f:
            line = line.rstrip("\n")
            stripped = line.strip()
            if stripped == "sample:":
                if sample:
                    yield sample
                sample = {"chain": []}
                in_chain = False
            elif sample is None:
                continue
            elif stripped == "callchain:":
                in_chain = True
            elif stripped.startswith("time:"):
                sample["time"] = int(stripped.split()[1])
            elif stripped.startswith("event_count:"):
                sample["count"] = int(stripped.split()[1])
            elif stripped.startswith("thread_id:"):
                sample["tid"] = stripped.split()[1]
            elif stripped.startswith("thread_name:"):
                sample["thread"] = stripped.split(":", 1)[1].strip() + ":" + sample.get("tid", "?")
            elif stripped.startswith("symbol:"):
                symbol = stripped.split(":", 1)[1].strip()
                if not in_chain:
                    sample["symbol"] = symbol
                elif len(sample["chain"]) < depth:
                    sample["chain"].append(symbol)
    if sample:
        yield sample


def short(symbol):
    symbol = symbol.replace("(anonymous namespace)::", "").replace("std::__ndk1::", "std::")
    symbol = re.sub(r"\(.*", "", symbol)
    return symbol[-90:] or "?"


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("csv")
    parser.add_argument("samples")
    parser.add_argument("--slow-ms", type=float, default=45.0)
    parser.add_argument("--top", type=int, default=40)
    parser.add_argument("--caller", type=int, default=0, help="attribute to the n-th caller instead of the leaf")
    parser.add_argument("--inclusive", action="store_true", help="count every function on the call chain")
    parser.add_argument("--average", action="store_true", help="rank by total time instead of slow-frame excess")
    args = parser.parse_args()

    with open(args.csv, newline="") as f:
        rows = [r for r in csv.DictReader(f) if int(r.get("Monotonic_ns", 0) or 0) > 0]
    # Monotonic_ns marks the swap that ends the frame: frame i spans (t[i-1], t[i]].
    ends = [int(r["Monotonic_ns"]) for r in rows]
    slow_flags = [float(r["FrameTime_ms"]) > args.slow_ms for r in rows]

    per = {True: collections.Counter(), False: collections.Counter()}
    frames_seen = {True: set(), False: set()}
    thread_ms = {True: collections.Counter(), False: collections.Counter()}
    for s in read_samples(args.samples, 64 if args.inclusive else max(args.caller, 1)):
        if "time" not in s:
            continue
        i = bisect.bisect_left(ends, s["time"])
        if i == 0 or i >= len(ends):
            continue
        slow = slow_flags[i]
        frames_seen[slow].add(i)
        ms = s.get("count", 0) / 1e6
        if args.inclusive:
            symbols = {short(x) for x in [s.get("symbol", "?")] + s["chain"]}
        elif args.caller and len(s["chain"]) >= args.caller:
            symbols = {short(s["chain"][args.caller - 1])}
        else:
            symbols = {short(s.get("symbol", "?"))}
        for symbol in symbols:
            per[slow][(s.get("thread", "?"), symbol)] += ms
        thread_ms[slow][s.get("thread", "?")] += ms

    n_slow = max(len(frames_seen[True]), 1)
    n_norm = max(len(frames_seen[False]), 1)
    slow_times = [float(rows[i]["FrameTime_ms"]) for i in frames_seen[True]]
    norm_times = [float(rows[i]["FrameTime_ms"]) for i in frames_seen[False]]
    avg = lambda v: sum(v) / len(v) if v else 0
    print(f"slow frames (>{args.slow_ms} ms): {len(frames_seen[True])}, mean {avg(slow_times):.1f} ms | "
          f"normal frames: {len(frames_seen[False])}, mean {avg(norm_times):.1f} ms")
    print("\nCPU ms per frame by thread:  slow  normal  diff")
    threads = set(thread_ms[True]) | set(thread_ms[False])
    order = (lambda t: -(thread_ms[True][t] + thread_ms[False][t])) if args.average else (
        lambda t: -(thread_ms[True][t] / n_slow - thread_ms[False][t] / n_norm))
    for t in sorted(threads, key=order):
        a, b = thread_ms[True][t] / n_slow, thread_ms[False][t] / n_norm
        if a > 0.2 or b > 0.2:
            print(f"  {t:<24} {a:7.2f} {b:7.2f} {a - b:+7.2f}")
    print("\nCPU ms per frame by function: slow  normal  diff  thread  function")
    keys = set(per[True]) | set(per[False])
    if args.average:
        ranked = sorted(keys, key=lambda k: -(per[True][k] + per[False][k]))
    else:
        ranked = sorted(keys, key=lambda k: -(per[True][k] / n_slow - per[False][k] / n_norm))
    for k in ranked[: args.top]:
        a, b = per[True][k] / n_slow, per[False][k] / n_norm
        print(f"  {a:7.2f} {b:7.2f} {a - b:+7.2f}  {k[0][:22]:<22} {k[1]}")


if __name__ == "__main__":
    main()
