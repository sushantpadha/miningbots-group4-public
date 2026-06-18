#!/usr/bin/env python3
"""Overlay Rocket-Parts-over-TICKS for labelled logs -> analysis/<outname>.png.
Tick x-axis is server-tick-rate invariant (unlike exp_plot.py's seconds axis),
so it fairly compares strategy runs taken at different server speeds.
Usage: exp_plot_ticks.py OUTNAME LABEL=log LABEL=log ...
"""
import json, re, sys, os

OUT = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "analysis")

def rockets_over_ticks(path):
    ticks = 0; peak = 0; series = []
    for line in open(path, errors="ignore"):
        if not line.startswith("["): continue
        if "kTickUpdate" in line: ticks += 1
        i = line.find("received ws:{")
        if i < 0: continue
        try: u = json.loads(line[line.find("{", i):].strip())
        except Exception: continue
        m = max((max((c["amount"] for c in b.get("cargo", []) if c["id"]==10), default=0)
                 for b in u.get("bot_updates", []) if b.get("variant")=="kFactoryBot"),
                default=0)
        if m > peak:
            peak = m; series.append((ticks, peak))
    return series

outname = sys.argv[1]
runs = []
for a in sys.argv[2:]:
    label, path = a.split("=", 1)
    if not os.path.exists(path): print("skip", path); continue
    s = rockets_over_ticks(path)
    if s: runs.append((label, s))

import matplotlib; matplotlib.use("Agg"); import matplotlib.pyplot as plt
fig, ax = plt.subplots(figsize=(11, 5))
for label, s in runs:
    ax.step([t for t,_ in s], [r for _,r in s], where="post", linewidth=1.6, label=label)
ax.axhline(20, color="g", ls="--", alpha=.5, label="win = 20")
ax.set(title=outname, xlabel="server ticks (rate-invariant)", ylabel="Rocket Parts (peak held)")
ax.legend(fontsize=8); ax.grid(alpha=.3)
fig.tight_layout(); fig.savefig(f"{OUT}/{outname}.png", dpi=90); plt.close(fig)
print(f"wrote {OUT}/{outname}.png")
