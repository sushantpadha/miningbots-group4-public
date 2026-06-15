#!/usr/bin/env python3
"""Plots for the endgame 2nd-factory analysis (does NOT touch analyze.py's
01-04 plots). Overlays several games so the two findings are visual:

  endgame_01_vibranium_vs_cost.png  - assembler Vibranium over time vs the 400
                                       factory price -> the surplus gap.
  endgame_02_rocket_crunch.png      - Rocket Parts over time -> the ~150s crunch.

Usage: python3 tools/analyze_endgame.py LABEL=log LABEL=log ...
  default = the preserved winning single-factory batch logs.
"""
import json, re, sys, os, collections

OUT = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "analysis")
os.makedirs(OUT, exist_ok=True)
FACTORY_VIB_COST = 400  # kg Vibranium to build a factory (the wall the idea hits)

def parse(logpath):
    """Return (T, vib, rocket) for the assembler in one log."""
    t0 = None
    fac_seen = collections.Counter()
    samples = []
    def ts(line):
        m = re.match(r"\[(\d\d)/(\d\d)/(\d\d) (\d\d):(\d\d):(\d\d)\.(\d+)\]", line)
        if not m: return None
        h, mi, s, us = (int(m.group(i)) for i in (4, 5, 6, 7))
        return h*3600 + mi*60 + s + us/1e9
    for line in open(logpath, errors="ignore"):
        t = ts(line)
        if t is None: continue
        if t0 is None: t0 = t
        i = line.find("received ws:{")
        if i < 0: continue
        try:
            u = json.loads(line[line.find("{", i):].strip())
        except Exception:
            continue
        for b in u.get("bot_updates", []):
            if b.get("variant") == "kFactoryBot":
                fac_seen[b["id"]] += 1
                cargo = {c["id"]: c["amount"] for c in b.get("cargo", [])}
                samples.append((t - t0, b["id"], cargo))
    if not samples:
        return [], [], []
    # assembler = the factory that holds the most Rocket Parts (the winner)
    peak_rocket = collections.defaultdict(int)
    for _, fid, cg in samples:
        peak_rocket[fid] = max(peak_rocket[fid], cg.get(10, 0))
    assembler = max(peak_rocket, key=lambda f: (peak_rocket[f], fac_seen[f]))
    asm = [(t, cg) for (t, fid, cg) in samples if fid == assembler]
    return ([t for t, _ in asm],
            [cg.get(1, 0) for _, cg in asm],
            [cg.get(10, 0) for _, cg in asm])

def main():
    args = sys.argv[1:]
    if not args:
        base = "/tmp"
        args = [f"{tag}={base}/mb_{tag.replace('.', '.')}.log" for tag in
                ("batch8.g1", "batch8.g3", "batch5.g1", "batch5.g3", "batch7.g2")]
    runs = []
    for a in args:
        label, path = a.split("=", 1) if "=" in a else (os.path.basename(a), a)
        if not os.path.exists(path):
            print("skip (missing):", path); continue
        T, vib, rk = parse(path)
        if T: runs.append((label, T, vib, rk))
    if not runs:
        print("no parseable logs"); return

    import matplotlib
    matplotlib.use("Agg")
    import matplotlib.pyplot as plt

    # 1. Vibranium vs the 400 factory cost
    fig, ax = plt.subplots(figsize=(11, 5))
    peak = 0
    for label, T, vib, rk in runs:
        ax.plot(T, vib, linewidth=1.6, label=f"{label} (peak {max(vib)})")
        peak = max(peak, max(vib))
    ax.axhline(FACTORY_VIB_COST, color="r", ls="--", lw=2,
               label=f"factory cost = {FACTORY_VIB_COST} Vib")
    ax.set(title="Assembler Vibranium vs the 2nd-factory price\n"
                 "(the chain eats ~3 Vib/Rocket, so it never reaches 400 = no natural surplus)",
           xlabel="seconds", ylabel="Vibranium held")
    ax.set_ylim(0, max(FACTORY_VIB_COST*1.1, peak*1.1))
    ax.legend(fontsize=8); ax.grid(alpha=.3)
    fig.tight_layout(); fig.savefig(f"{OUT}/endgame_01_vibranium_vs_cost.png", dpi=90)
    plt.close(fig)

    # 2. The Rocket-Part crunch
    fig, ax = plt.subplots(figsize=(11, 5))
    for label, T, vib, rk in runs:
        # time of first and 20th rocket for the annotation
        ax.plot(T, rk, linewidth=1.8, label=label)
    ax.axhline(20, color="g", ls="--", alpha=.5, label="win = 20")
    ax.set(title="Rocket Parts over time — the endgame crafting crunch (~150s, 1→20)\n"
                 "this is the window a parallel 2nd factory would shorten",
           xlabel="seconds", ylabel="Rocket Parts held")
    ax.legend(fontsize=8); ax.grid(alpha=.3)
    fig.tight_layout(); fig.savefig(f"{OUT}/endgame_02_rocket_crunch.png", dpi=90)
    plt.close(fig)

    print("wrote:")
    print(f"  {OUT}/endgame_01_vibranium_vs_cost.png")
    print(f"  {OUT}/endgame_02_rocket_crunch.png")
    for label, T, vib, rk in runs:
        print(f"  {label}: peakVib={max(vib)} finalRocket={rk[-1]} dur={T[-1]:.0f}s")

if __name__ == "__main__":
    main()
