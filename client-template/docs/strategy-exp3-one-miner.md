# Experiment 3 — one plain miner (NEW BEST, recommend as default)

Follow-on from exp2 (2 miners beat the 3-5 default). If fewer is faster, push to 1.

**Metric:** ticks-to-N (`kN`), rate-invariant. Clean games only (no `watchdog`,
no early `kEndInDraw`).

## Miner-count sweep (current server)

| basic miners | clean wins | k10 | k20 | binding raw at end |
|---|---|---|---|---|
| 3-5 (baseline) | 3/3 | 3150 / 3706 / 4628 | 4825 / 5460 / 5915 (med **5460**) | Unob surplus |
| 2 | 1 (+1 draw) | 2299 / 2808 | 4096 | Unob 8 |
| **1** | **4/4** | 2216 / 2768 / 2829 / 3414 | **3459 / 3884 / 4232 / 4377** (med **4058**) | Unob **0-4** (not starved) |

**1 miner is the new best:** 4/4 clean games won (100% vs baseline 3/3), k20
median 4058 = **~26 % fewer ticks than baseline (5460)**, fastest single game 3459.
Beats the 2-miner win (4096) too. Raws still NOT starved — Unobtanium 0-4 left.
Monotonic: 1 < 2 < 3-5.
Plot: `analysis/exp2c_miner_count_sweep_ticks.png`.

## Why

Confirms the exp2 mechanism, stronger. The rocket chain is crafting-energy bound,
not raw bound (exp1). Every extra plain miner (a) spends 50 Vib to build and (b)
hauls intermediates that `production.h` counts as InFlight, distorting NetDemand
so the assembler mis-prioritises. One miner supplies enough tier-1 bulk +
Unobtanium to never pin a raw, while keeping the demand signal clean → assembler
crafts the right next part continuously. The curves diverge after ~k5 (the crunch),
exactly where mis-prioritisation costs ticks.

## Floor

Don't go to 0: the lone advanced miner can't cover all tier-1 raws (Granite/Adam/
Copper/Vib) **plus** Silicon. 1 plain miner is the optimum.

## Committed

`target_basic_miners = 1` set in `StrategyParams::Derive` (was area-scaled 3-5).
46 tests pass. This is the **new baseline** (k20 median 4058, was 5460).
Confidence: n=4 clean wins, all faster than baseline, monotonic across 3 settings,
no raw starvation.
