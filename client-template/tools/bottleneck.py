#!/usr/bin/env python3
"""Bottleneck analysis across preserved game logs -> analysis/bottleneck_*.png.
Tick-indexed (rate-invariant). Usage: bottleneck.py LABEL=log LABEL=log ...
Emits: 01 rocket pace, 02 per-rocket marginal cost, 03 assembler energy,
       04 resource holdings (first log), 05 ramp-vs-crunch split.
"""
import json, sys, os
OUT = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "analysis")
import matplotlib; matplotlib.use("Agg"); import matplotlib.pyplot as plt

NAMES = {0:"Granite",1:"Vibranium",2:"Adamantite",3:"Unobtanium",4:"Copper",
         5:"Silicon",6:"Steel",7:"Circuit",8:"Composite",9:"Reactor",10:"Rocket"}

def parse(path):
    """Return per-tick series: ticks list, and dict id->[(tick,amount)], energy, rockets."""
    tick=0; rk_at={}; energy=[]; hold={i:[] for i in range(11)}; emax=1
    for line in open(path, errors="ignore"):
        if not line.startswith("["): continue
        if "kTickUpdate" in line: tick+=1
        i=line.find("received ws:{")
        if i<0: continue
        try: u=json.loads(line[line.find("{",i):].strip())
        except: continue
        facs=[b for b in u.get("bot_updates",[]) if b.get("variant")=="kFactoryBot"]
        if not facs: continue
        # assembler = factory with the most rockets (tie-break: first)
        f=max(facs, key=lambda b: max((c["amount"] for c in b.get("cargo",[]) if c["id"]==10),default=0))
        cargo={c["id"]:c["amount"] for c in f.get("cargo",[])}
        e=f.get("current_energy",0); emax=max(emax,e); energy.append((tick,e))
        for i2 in range(11): hold[i2].append((tick,cargo.get(i2,0)))
        rk=cargo.get(10,0)
        for n in range(1,rk+1): rk_at.setdefault(n,tick)
    return dict(rk_at=rk_at, energy=energy, hold=hold, emax=emax, ticks=tick)

runs=[]
for a in sys.argv[1:]:
    label,path=a.split("=",1)
    if not os.path.exists(path): print("skip",path); continue
    runs.append((label, parse(path)))
if not runs: sys.exit("no logs")

# 01 rocket pace (rockets vs ticks)
fig,ax=plt.subplots(figsize=(11,5))
for label,r in runs:
    xs=sorted(r["rk_at"]); ax.step([r["rk_at"][n] for n in xs], xs, where="post", lw=1.5, label=label)
ax.axhline(20,color="g",ls="--",alpha=.5); ax.set(title="bottleneck_01: rocket pace (tick-invariant)",
    xlabel="server ticks", ylabel="rockets made"); ax.legend(fontsize=7); ax.grid(alpha=.3)
fig.tight_layout(); fig.savefig(f"{OUT}/bottleneck_01_rocket_pace.png",dpi=90); plt.close(fig)

# 02 per-rocket marginal cost (ticks to make rocket n, from n-1)
fig,ax=plt.subplots(figsize=(11,5))
for label,r in runs:
    xs=sorted(r["rk_at"]); marg=[(n, r["rk_at"][n]-r["rk_at"].get(n-1, r["rk_at"][xs[0]] if n>1 else 0)) for n in xs if n>1]
    if marg: ax.plot([n for n,_ in marg],[d for _,d in marg], lw=1.3, marker=".", ms=3, label=label)
ax.set(title="bottleneck_02: marginal ticks per rocket (ramp vs crunch)",
    xlabel="rocket #", ylabel="ticks since previous rocket"); ax.legend(fontsize=7); ax.grid(alpha=.3)
fig.tight_layout(); fig.savefig(f"{OUT}/bottleneck_02_per_rocket_cost.png",dpi=90); plt.close(fig)

# 03 assembler energy (saturation evidence) — one panel per run
fig,ax=plt.subplots(figsize=(11,5))
for label,r in runs:
    if r["energy"]: ax.plot([t for t,_ in r["energy"]],[e for _,e in r["energy"]], lw=.7, alpha=.8, label=label)
ax.set(title="bottleneck_03: assembler energy over game (low=crafting-saturated)",
    xlabel="server ticks", ylabel="factory energy"); ax.legend(fontsize=7); ax.grid(alpha=.3)
fig.tight_layout(); fig.savefig(f"{OUT}/bottleneck_03_assembler_energy.png",dpi=90); plt.close(fig)

# 04 resource holdings over time (first run) — which input is binding
label,r=runs[0]
fig,ax=plt.subplots(figsize=(11,5))
for i in (2,3,1,4,6,8,7,9):  # Adam,Unob,Vib,Copper,Steel,Composite,Circuit,Reactor
    s=r["hold"][i]
    if s and max(a for _,a in s)>0: ax.plot([t for t,_ in s],[a for _,a in s], lw=1, label=NAMES[i])
ax.set(title=f"bottleneck_04: factory holdings over game ({label}) — flatlines at 0 = binding",
    xlabel="server ticks", ylabel="kg held at assembler"); ax.legend(fontsize=7,ncol=2); ax.grid(alpha=.3)
ax.set_ylim(0,60)
fig.tight_layout(); fig.savefig(f"{OUT}/bottleneck_04_holdings.png",dpi=90); plt.close(fig)

# 05 ramp vs crunch split (bar)
fig,ax=plt.subplots(figsize=(11,5))
labels=[l for l,_ in runs]
ramp=[r["rk_at"].get(1,0) for _,r in runs]
crunch=[(r["rk_at"].get(20,r["ticks"]) - r["rk_at"].get(1,0)) for _,r in runs]
x=range(len(labels))
ax.bar(x,ramp,label="ramp (→1st rocket)",color="#4c72b0")
ax.bar(x,crunch,bottom=ramp,label="crunch (1st→20th)",color="#dd8452")
ax.set_xticks(list(x)); ax.set_xticklabels(labels,rotation=30,ha="right",fontsize=7)
ax.set(title="bottleneck_05: ramp vs crunch ticks", ylabel="server ticks"); ax.legend()
fig.tight_layout(); fig.savefig(f"{OUT}/bottleneck_05_ramp_vs_crunch.png",dpi=90); plt.close(fig)

print("wrote bottleneck_01..05 to", OUT)
for label,r in runs:
    k1=r["rk_at"].get(1); k20=r["rk_at"].get(20); pk=max(r["rk_at"]) if r["rk_at"] else 0
    print(f"  {label:16s} peak={pk:2d} k1={k1} k20={k20} ticks={r['ticks']}")
