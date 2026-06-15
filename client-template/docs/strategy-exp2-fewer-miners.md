# Experiment 2 — fewer plain miners (PROMISING, confirm-further)

**Hypothesis:** raws aren't binding (exp1: Unobtanium/Vib left over), and extra
miners add contention + intermediate-stranding noise, so **2 plain miners** (vs
the 3-5 default) → cleaner crafting → faster win.

**Metric (new):** ticks-to-N rockets (`k10`/`k20`), NOT wall seconds. Server tick
rate swings 9-22/s run-to-run, so wall-clock t20 is meaningless across runs; ticks
are rate-invariant. (Harness fix: `run_healthy` gate now accepts any advancing
game; `wintime.py` reports `kN`.)

## Result — faster to every milestone

`MB_BASIC_MINERS=2`, current server. Discarded games that died server-side
(`watchdog`>0 or `kEndInDraw` cutting the game short before 20).

| run | k1 | k10 | k20 |
|---|---|---|---|
| baseline g1 | 1559 | 3150 | 4825 |
| baseline g2 | 3311 | 4628 | 5915 |
| baseline g3 | 2355 | 3706 | 5460 |
| **baseline median** | — | **3706** | **5460** |
| 2-miners (full win) | 1677 | 2808 | **4096** |
| 2-miners (draw@15)* | 1165 | 2299 | — |

\*game ended `kEndInDraw` at tick 3079 (budget expired), rates healthy — not a
stall; k1/k10 valid, k20 never had the chance.

**Both clean 2-miner games reach 10 rockets in fewer ticks than ANY baseline game**
(k10 2299/2808 < baseline min 3150). The one full 2-miner win (k20=4096) beats
baseline's best (4825) by ~15% and the median (5460) by ~25%.
Plot: `analysis/exp2b_2miners_vs_baseline_ticks.png` (tick-axis — both 2-miner
curves sit left of all three baselines).

## Why (overturns exp1's prediction)

exp1 predicted low upside because the ramp is gated by crafting the adv miner's
10 Steel + 10 Composite, not by miner builds. That's still true for the **ramp**
(k1 overlaps baseline). The gain is in the **crunch**: fewer miners = fewer bots
holding intermediates that `production.h` counts as InFlight, so NetDemand stays
accurate and the assembler crafts the right next part instead of idling. Effect
shows up after ~k5, exactly where the curves diverge.

## Status / next

PROMISING but thin on full wins (1 clean k20). Server flakiness is eating games.
Confirm with 2-3 more clean 2-miner wins vs baseline before adopting as default.
If it holds, `target_basic_miners = 2` (drop the area-scaled 3-5).
Open question: is **1** plain miner even faster, or does it starve raws? Test next.
