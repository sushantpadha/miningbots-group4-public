# Experiment 5 — ramp blocker-first mining (REJECTED, reverted)

**Hypothesis (evidence-backed):** the assembler idles 12-17 % of the ramp because
Steel can't craft — Copper/Adamantite sit at 0 while Granite (the bulk input)
overstocks (see `strategy-floor-analysis.md`). Steer the lone miner at the
**least-held** in-demand input (the recipe blocker) instead of the nearest scarce
tile, so every Steel input stays fed → adv miner built sooner → earlier first Rocket.

**Change:** env-gated `MB_RAMP_BALANCE=1`, a `pred_blocker` rung above `pred_scarce`
in `PickMinerGoal` targeting `argmin FactoryHolding` over in-demand raws.

## Result — worse, reverted

| run | k1 (ramp) | k20 |
|---|---|---|
| 1-miner baseline | ~1822 | **4058** |
| exp5 g2 | 2370 | 4709 |
| exp5 g3 | 3545 | 5297 |

Both clean games were **slower in ramp AND total**. Reverted (code removed, not
just gated off); 46 tests pass on the restored baseline.

## Why it backfired

`argmin FactoryHolding` recomputes every tick, so the single miner **thrashes**:
it runs to whichever raw is momentarily lowest — often a far tile — delivers a bit,
and the lowest flips to another raw across the map. The travel cost of chasing the
blocker exceeds the idle it saves. The existing **nearest-scarce** rung is already
better: it tops up low inputs *without* abandoning a nearby deposit mid-trip.

## Takeaway

The 12-17 % ramp idle is NOT cheaply recoverable — naive blocker-priority trades
idle for travel and loses. With the crunch at the energy floor (exp4/floor-analysis)
and this the only evidence-based ramp lever, **1-miner (k20≈4058) stands as the
single-factory optimum.** Further gains would need a smarter spatial mining policy
(blocker-priority weighted by distance, with hysteresis) — high effort, ≤3-5 %
ceiling, not worth the regression risk.
