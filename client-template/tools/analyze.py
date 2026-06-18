#!/usr/bin/env python3
"""Bottleneck analysis for a MiningBots client log.

Parses a client log (the `received ws:{...}` update stream plus the commander's
`Craft recipe N` / `Mining ... r=N` decision lines) and renders graphs that make
the supply-chain bottleneck obvious:

  1. Rocket Parts held at the assembler over time (progress toward the win).
  2. Assembler raw/intermediate bin levels over time  -> which bin hits 0 = wall.
  3. Cumulative crafts per recipe over time           -> what the factory spends time on.
  4. Cumulative mining per resource over time         -> what miners actually fetch.

Usage:  python3 tools/analyze.py [logfile] [out_dir] [prefix]
  default logfile = /tmp/mb_solo.log, out_dir = analysis/, prefix = ""
  prefix keeps older plots intact: e.g. prefix "v2_" -> analysis/v2_01_*.png
"""
import json, re, sys, os, collections

LOG = sys.argv[1] if len(sys.argv) > 1 else "/tmp/mb_solo.log"
OUT = sys.argv[2] if len(sys.argv) > 2 else os.path.join(
    os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "analysis")
PREFIX = sys.argv[3] if len(sys.argv) > 3 else ""  # filename prefix (keep old plots)
os.makedirs(OUT, exist_ok=True)

RES = {0: "Granite", 1: "Vibranium", 2: "Adamantite", 3: "Unobtanium",
       4: "Copper", 5: "Silicon", 6: "Steel", 7: "Circuit", 8: "Composite",
       9: "Reactor", 10: "Rocket"}
RECIPE = {0: "Steel", 1: "Circuit", 2: "Composite", 3: "Reactor", 4: "Rocket"}

# ---- parse ----------------------------------------------------------------
t0 = None
def ts(line):
    m = re.match(r"\[(\d\d)/(\d\d)/(\d\d) (\d\d):(\d\d):(\d\d)\.(\d+)\]", line)
    if not m:
        return None
    h, mi, s, us = int(m.group(4)), int(m.group(5)), int(m.group(6)), int(m.group(7))
    return h * 3600 + mi * 60 + s + us / 1e9

# assembler = stable: the factory id that appears first / most.
fac_seen = collections.Counter()
samples = []          # (t, factory_id, {resource_id: amount})
craft_events = []     # (t, recipe_id)
mine_events = []      # (t, resource_id)

for line in open(LOG, errors="ignore"):
    t = ts(line)
    if t is None:
        continue
    if t0 is None:
        t0 = t
    rel = t - t0
    mc = re.search(r"Craft recipe (\d+)", line)
    if mc:
        craft_events.append((rel, int(mc.group(1))))
    mm = re.search(r"Mining \(\d+,\d+\) r=(\d+)", line)
    if mm:
        mine_events.append((rel, int(mm.group(1))))
    i = line.find("received ws:{")
    if i < 0:
        continue
    try:
        u = json.loads(line[line.find("{", i):].strip())
    except Exception:
        continue
    for b in u.get("bot_updates", []):
        if b.get("variant") == "kFactoryBot":
            fid = b["id"]
            fac_seen[fid] += 1
            cargo = {c["id"]: c["amount"] for c in b.get("cargo", [])}
            samples.append((rel, fid, cargo))

if not samples:
    print("no factory samples in", LOG)
    sys.exit(0)

assembler = fac_seen.most_common(1)[0][0]   # most-seen factory = the assembler
asm = [(t, cg) for (t, fid, cg) in samples if fid == assembler]
T = [t for t, _ in asm]
dur = T[-1] if T else 1

try:
    import matplotlib
    matplotlib.use("Agg")
    import matplotlib.pyplot as plt
except Exception as e:
    print("matplotlib unavailable:", e); sys.exit(0)

# ---- 1. Rocket parts + key intermediates over time ------------------------
fig, ax = plt.subplots(figsize=(11, 5))
for rid in (10, 7, 9, 8):  # Rocket, Circuit, Reactor, Composite
    ax.plot(T, [cg.get(rid, 0) for _, cg in asm], label=RES[rid], linewidth=2 if rid == 10 else 1)
ax.axhline(20, color="r", ls="--", alpha=.4, label="win quota (20 Rocket)")
ax.set(title="Assembler: Rocket Parts & finals over time", xlabel="seconds", ylabel="held")
ax.legend(); ax.grid(alpha=.3)
fig.tight_layout(); fig.savefig(f"{OUT}/{PREFIX}01_rockets_finals.png", dpi=90); plt.close(fig)

# ---- 2. Raw bin levels (which hits 0 = the wall) --------------------------
fig, ax = plt.subplots(figsize=(11, 5))
for rid in (1, 2, 3, 5, 6):  # Vibranium, Adamantite, Unobtanium, Silicon, Steel
    ax.plot(T, [cg.get(rid, 0) for _, cg in asm], label=RES[rid])
ax.set(title="Assembler raw/Steel bins (a bin pinned at 0 = bottleneck)",
       xlabel="seconds", ylabel="held")
ax.legend(); ax.grid(alpha=.3)
fig.tight_layout(); fig.savefig(f"{OUT}/{PREFIX}02_raw_bins.png", dpi=90); plt.close(fig)

# ---- 3. cumulative crafts per recipe --------------------------------------
fig, ax = plt.subplots(figsize=(11, 5))
for rec in sorted(RECIPE):
    ev = sorted(t for t, r in craft_events if r == rec)
    if ev:
        ax.plot(ev, range(1, len(ev) + 1), label=RECIPE[rec])
ax.set(title="Cumulative craft decisions per recipe", xlabel="seconds", ylabel="count")
ax.legend(); ax.grid(alpha=.3)
fig.tight_layout(); fig.savefig(f"{OUT}/{PREFIX}03_crafts.png", dpi=90); plt.close(fig)

# ---- 4. cumulative mining per resource ------------------------------------
fig, ax = plt.subplots(figsize=(11, 5))
for rid in (0, 1, 2, 3, 4, 5):
    ev = sorted(t for t, r in mine_events if r == rid)
    if ev:
        ax.plot(ev, range(1, len(ev) + 1), label=RES[rid])
ax.set(title="Cumulative mining decisions per resource", xlabel="seconds", ylabel="count")
ax.legend(); ax.grid(alpha=.3)
fig.tight_layout(); fig.savefig(f"{OUT}/{PREFIX}04_mining.png", dpi=90); plt.close(fig)

# ---- text summary ---------------------------------------------------------
last = asm[-1][1]
max_rocket = max(cg.get(10, 0) for _, cg in asm)
print(f"log={LOG}  duration={dur:.0f}s  assembler={assembler}  samples={len(asm)}")
print(f"max Rocket Parts held = {max_rocket}/20")
print("final assembler cargo:", {RES.get(k, k): v for k, v in sorted(last.items())})
# fraction of time each raw bin sat empty (<=2) => starvation signal
print("raw-bin starvation (% of samples a bin was <=2):")
for rid in (1, 2, 3, 5):
    empty = sum(1 for _, cg in asm if cg.get(rid, 0) <= 2)
    print(f"  {RES[rid]:11s}: {100*empty//len(asm)}%")
print("craft decision counts:", {RECIPE[r]: sum(1 for _, x in craft_events if x == r) for r in RECIPE})
print(f"graphs written to {OUT}/")
