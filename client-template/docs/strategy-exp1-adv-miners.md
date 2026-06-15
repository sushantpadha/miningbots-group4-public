# Experiment 1 — 2 advanced miners (REJECTED)

**Hypothesis:** baseline Silicon is starved 41% of the time (1 advanced miner), so
a 2nd advanced miner → more Silicon → faster Circuit/Reactor → faster win.

**Setup:** `MB_ADV_MINERS=2`, 3 games, vs baseline (1 adv miner, median t20 233s).

## Result — worse, rejected

| run | rockets | t1 | t20 |
|---|---|---|---|
| baseline (1 adv) | 20 | ~85 s | **233 s median** |
| 2adv g1 | 10 | 110 s | — (never) |
| 2adv g2 | 4 | 215 s | — |
| 2adv g3 | 12 | 145 s | — |

None reached 20. Plot: `analysis/exp1_adv2_vs_baseline.png`.

## Why (the real finding)

`asmBindRaw` with 2 adv miners = **Unobtanium 44 left over** (g1), Vib 10 (g2) —
i.e. Silicon was NOT starved anymore, yet the run got worse. The 2nd advanced
miner costs **10 Steel + 10 Composite**, paid out of the same assembler crafting
energy the rocket chain needs. That delayed the first Rocket (t1 110-215 s vs
85 s) and the run never caught up.

**Conclusion:** Silicon starvation is a symptom, not the binding constraint. The
binding constraint on win time is **assembler crafting throughput / ramp**, not
raw supply. Keep `target_advanced_miners = 1`. Redirect optimisation to the ramp
(less upfront work before the rocket chain starts).
