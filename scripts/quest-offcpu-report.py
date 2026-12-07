#!/usr/bin/env python3
"""Off-CPU time per thread and wait site, from `simpleperf record --trace-offcpu -e cpu-clock --call-graph fp`
turned into text with `simpleperf report-sample --show-callchain`.

    scripts/quest-offcpu-report.py off.samples.txt <seconds recorded> <tid> [tid...]
"""
import sys, collections
samples = []  # (tid, time, type, chain)
names = {}
s = None
def flush():
    if s and s.get('type'): samples.append(s)
for line in open(sys.argv[1], errors='replace'):
    t = line.strip()
    if t == 'sample:':
        flush(); s = {'chain': []}; f = ''
    elif t.startswith('context_switch:'):
        flush(); s = None
    elif s is None: continue
    elif t.startswith('event_type:'): s['type'] = t.split()[1]
    elif t.startswith('time:'): s['time'] = int(t.split()[1])
    elif t.startswith('thread_id:'): s['tid'] = int(t.split()[1])
    elif t.startswith('thread_name:'): names[s.get('tid')] = t[13:]
    elif t.startswith('file:'): f = t[6:]
    elif t.startswith('symbol:'): s['chain'].append((f, t[8:]))
flush()
by = collections.defaultdict(list)
for x in samples: by[x['tid']].append(x)
secs = float(sys.argv[2])
want = [int(a) for a in sys.argv[3:]]
for tid in want:
    xs = sorted(by[tid], key=lambda x: x['time'])
    off = collections.Counter(); total = 0
    for a, b in zip(xs, xs[1:]):
        if a['type'] != 'sched:sched_switch': continue
        d = b['time'] - a['time']
        if b['type'] == 'cpu-clock': d -= 1_000_000  # the next cpu-clock sample covers 1 ms of running
        d = max(d, 0); total += d
        ours = [sym for fl, sym in a['chain'] if 'libSplatoon' in fl]
        key = ' <- '.join(x[:70] for x in ours[:3]) or a['chain'][0][1][:60]
        off[key] += d
    print(f"{names.get(tid)}:{tid} off-CPU {total/1e6/secs:.0f} ms/s")
    for k, v in off.most_common(12): print(f"   {v/1e6/secs:6.1f} ms/s  {k}")
