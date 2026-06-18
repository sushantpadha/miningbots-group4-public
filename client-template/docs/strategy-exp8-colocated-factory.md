# Experiment 8 — co-located 2nd factory (IMPLEMENTED, but unfundable-when-useful)

User idea: stack a 2nd factory ON the assembler (instant transfer, 0 haul), have
it craft Steel/Composite in parallel and hand off, freeing the assembler's energy
for the Silicon-gated finals. Directly targets the proven bottleneck (single-factory
crafting energy — see `strategy-floor-analysis.md`, `bottleneck_01..05`).

## What was built (env `MB_COLOCATE=1`)

- Refinery **stays stacked** on the assembler (`RefineryStation` returns nullopt) —
  no more stationing out (the exp4 bug where it starved → `refCraft=0`).
- Plain miners **balance-feed** both stacked factories (deliver to the one holding
  least cargo) so both keep crafting.
- Refinery ships finished intermediates to the assembler instantly (co-located).

Build clean, 46 tests pass. Gated off by default.

## Result — the factory never builds when it would help

`MB_EXTRA_FACTORIES=1 MB_COLOCATE=1`, 3 games: **all stayed `factories=1`** — the
2nd factory was never built, so co-location never engaged (`refCraft=0`).

**Why (the real bottleneck for a 2nd factory):** it costs **400 Vibranium + 50
Adamantite held at once**. But the rocket chain *consumes* Vibranium continuously
(1 per Composite, 2 per Circuit), so Vib oscillates 0-250 the whole game and only
banks past 400 **after the chain stops** — both raws were simultaneously affordable
only at **tick ~3856, rocket 19** (game won at 3917). Plot:
`analysis/bottleneck_06_vib_vs_factory_cost.png`. (This corrects the old
"Vib peaks ~265" note — it does reach 415, but only at endgame.)

## Verdict

Co-location is mechanically sound and would help **if** the factory existed during
the crunch — but it can't be funded then:
- Build it **mid-crunch**: impossible — the chain eats Vib faster than it banks.
- Build it **early ("starter")**: must bank 400 Vib during the ramp *before* any
  rocket → delays the adv miner ~1000-1500 ticks. The crunch saving from parallel
  crafting is ~1300 ticks (halving a ~2600 crunch). Cost ≈ benefit, high variance —
  and exp4's forced early build was the **slowest** run (5041). Net: not worth it.

The 400-Vib price vs a Vib-consuming chain is the wall, not haul distance. Kept the
co-locate code (gated, correct) for a future Vib-abundant map where the
opportunistic path could fund it without diverting. Not enabled by default.
