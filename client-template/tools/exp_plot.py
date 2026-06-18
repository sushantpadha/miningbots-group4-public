#!/usr/bin/env python3
"""Overlay Rocket-Parts-over-time for labelled logs -> analysis/<outname>.png.
Used to visualise strategy experiments without touching prior plots.
Usage: exp_plot.py OUTNAME LABEL=log LABEL=log ...
"""
import json, re, sys, os

OUT = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "analysis")

def rockets_over_time(path):
    t0 = None; rk_t = {}
    def ts(line):
        m = re.match(r"\[(\d\d)/(\d\d)/(\d\d) (\d\d):(\d\d):(\d\d)\.(\d+)\]", line)
        if not m: return None
        h, mi, s, us = (int(m.group(i)) for i in (4,5,6,7))
        return h*3600 + mi*60 + s + us/1e9
    series = []  # (t, peak_rockets_so_far)
    peak = 0
    for line in open(path, errors="ignore"):
        t = ts(line)
        if t is None: continue
        if t0 is None: t0 = t
        i = line.find("received ws:{")
        if i < 0: continue
        try: u = json.loads(line[line.find("{", i):].strip())
        except Exception: continue
        m = max((max((c["amount"] for c in b.get("cargo", []) if c["id"]==10), default=0)
                 for b in u.get("bot_updates", []) if b.get("variant")=="kFactoryBot"),
                default=0)
        peak = max(peak, m)
        series.append((t - t0, peak))
    return series

outname = sys.argv[1]
runs = []
for a in sys.argv[2:]:
    label, path = a.split("=", 1)
    if not os.path.exists(path): print("skip", path); continue
    s = rockets_over_time(path)
    if s: runs.append((label, s))

import matplotlib; matplotlib.use("Agg"); import matplotlib.pyplot as plt
fig, ax = plt.subplots(figsize=(11, 5))
for label, s in runs:
    ax.plot([t for t,_ in s], [r for _,r in s], linewidth=1.6, label=label)
ax.axhline(20, color="g", ls="--", alpha=.5, label="win = 20")
ax.set(title=outname, xlabel="seconds", ylabel="Rocket Parts (peak held)")
ax.legend(fontsize=8); ax.grid(alpha=.3)
fig.tight_layout(); fig.savefig(f"{OUT}/{outname}.png", dpi=90); plt.close(fig)
print(f"wrote {OUT}/{outname}.png")
