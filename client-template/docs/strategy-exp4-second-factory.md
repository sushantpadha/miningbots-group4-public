# Experiment 4 — forced 2nd factory under 1-miner base (REJECTED)

**Hypothesis:** the crunch is crafting-energy bound; a 2nd factory parallelises it.
Re-test under the new 1-miner base (`MB_EXTRA_FACTORIES=1`), since the old
rejection predated the 1-miner default.

## Result — worse, rejected

| game | factories built | k20 |
|---|---|---|
| g1 | 1 (never afforded the 400 Vib) | 4151 |
| g2 | **2** | **5041** (slowest) |
| g3 | 1 | 4664 |
| 1-miner baseline | 1 | **4058** (median) |

The one game that actually built the 2nd factory (g2) was the **slowest**. The
games that couldn't afford it still ran slower than baseline.

## Why (two independent killers)

1. **Can't afford it.** `OpportunisticFactoryAffordable` needs the assembler to
   hold `400 + 3·remaining` Vib (RawPerUnit(Rocket,Vib)=3: 1 via Composite + 2 via
   Circuit). At 10 remaining that's 430 Vib; Vib peaks ~265. It can never fire on
   real maps.
2. **Funding diverts the lone miner.** With `target_basic_miners=1`, the factory
   funder logic (`kMaxFunders=2`) puts the only plain miner on Vibranium instead
   of the rocket chain → mild starve even when the factory never gets built.
   When it IS built, it diverts AND its raws never come back → slowest.

## Verdict

2nd factory is a structural dead end: its 400-Vib price exceeds achievable Vib,
and any banking/funding starves the single-miner chain. The crunch speedup must
come from **reducing assembler idle/mis-craft waste**, not parallel factories.
Keep `target_extra_factories = 0`.
