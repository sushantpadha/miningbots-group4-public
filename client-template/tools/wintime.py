#!/usr/bin/env python3
"""Time-to-N-Rockets for a client log (the optimisation metric).
Prints: peak rockets, seconds to first / 10th / 20th rocket, healthy flag.
Usage: wintime.py log1 log2 ...   (one line per log)
"""
import json, re, sys, os

def analyze(path):
    t0 = None; peak = {}; firsts = {}; ticks = 0; last_ts = None; frozen = 0
    def ts(line):
        m = re.match(r"\[(\d\d)/(\d\d)/(\d\d) (\d\d):(\d\d):(\d\d)\.(\d+)\]", line)
        if not m: return None
        h, mi, s, us = (int(m.group(i)) for i in (4,5,6,7))
        return h*3600 + mi*60 + s + us/1e9
    rk_t = {}; rk_k = {}  # rockets held -> first (seconds, tick#) reached
    for line in open(path, errors="ignore"):
        t = ts(line)
        if t is None: continue
        if t0 is None: t0 = t
        last_ts = t
        if "kTickUpdate" in line: ticks += 1
        i = line.find("received ws:{")
        if i < 0: continue
        try: u = json.loads(line[line.find("{", i):].strip())
        except Exception: continue
        m = max((max((c["amount"] for c in b.get("cargo", []) if c["id"]==10), default=0)
                 for b in u.get("bot_updates", []) if b.get("variant")=="kFactoryBot"),
                default=0)
        for n in range(1, m+1):
            rk_t.setdefault(n, t - t0)
            rk_k.setdefault(n, ticks)
    peakr = max(rk_t) if rk_t else 0
    dur = (last_ts - t0) if (last_ts is not None and t0 is not None) else 0
    rate = ticks / dur if dur else 0
    def at(n): return rk_t.get(n)
    def ak(n): return rk_k.get(n)
    return dict(peak=peakr, t1=at(1), t10=at(10), t20=at(20),
                k1=ak(1), k10=ak(10), k20=ak(20), ticks=ticks, rate=rate)

def fmt(v): return f"{v:.0f}s" if isinstance(v,(int,float)) else "—"
def fmk(v): return f"{v}" if isinstance(v,int) else "—"

for p in sys.argv[1:]:
    if not os.path.exists(p):
        print(f"{os.path.basename(p):24s} MISSING"); continue
    r = analyze(p)
    print(f"{os.path.basename(p):24s} peak={r['peak']:2d} "
          f"t20={fmt(r['t20'])} | k1={fmk(r['k1'])} k10={fmk(r['k10'])} "
          f"k20={fmk(r['k20'])} ticks | ticks={r['ticks']} rate={r['rate']:.1f}/s")
