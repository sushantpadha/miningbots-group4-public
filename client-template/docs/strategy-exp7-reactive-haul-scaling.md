# Experiment 7 — reactive haul scaling (ADOPTED, committed)

**Problem found (live, no-restart game):** the flat `target_basic_miners=1` wins
on compact maps but on a **boxed-corner spawn with distant Unobtanium** the lone
miner can't keep the rocket chain's binding tier-1 raw (Unobtanium, 1 per Reactor
Core) supplied → assembler jams at 14 (Unob=0, Reactor=0, Granite overstocked 531,
Silicon 100). A regression batch also showed chronic Unob=1-4 dragging k10 to 6380.

**Idea:** keep 1 miner normally (the speed win), but add a plain miner when the
chain is *actually* starving — for haul redundancy on bad spawns.

## Trigger (the key design choice)

NOT "a raw == 0" (healthy crunches flicker through 0 just-in-time — v1 used this
and **never fired**, even on the struggling games). The precise signal: the
assembler **wants the next Rocket, has the energy, but `CraftToProduce` is blocked
on a missing RAW** → returns `nullopt` with `bank==false`. When that holds
continuously for **200 server ticks** past the ramp, bump `target_basic_miners`
by 1 (monotonic, capped at `min(3, max_miners_hard)`), then require another full
window before the next bump. `MaybeScaleHaulers()` in `commander.h`, called each
Tick after the production plan.

## Result — 4/4 wins, no regression

| game | bumps | miners | k20 | map |
|---|---|---|---|---|
| g1 | 0 | 1 | **3873** | healthy — lean + fast |
| g4 | 0 | 1 | 4007 | healthy — lean + fast |
| g2 | 2 | 3 | 6357 | hard (Vib-starved) — **won** |
| g3 | 2 | 3 | 4693 | hard — **won** |

Healthy maps: scaler dormant, stays at 1 miner, ~3900-4000 (== baseline, no speed
loss). Hard maps that previously stalled (14/16/18): scaler fires → 2-3 miners →
**converts losses into wins**. Reliability up with zero cost to the fast path.

## Why it's safe

Self-limiting: only grows, only on sustained raw-block, capped at 3, and the build
only happens if affordable. When the assembler is happily crafting (`recipe !=
nullopt`) or merely energy-banking (`bank==true`) it never fires → no healthy-map
over-build (the 1↔2↔3 miner cost that made flat 3-5 slower).

## Limitation

If the binding raw is genuinely **unreachable** (factory walled in, no dig path to
Unobtanium), more miners can't help — they'll stockpile nearby commons too. The
remaining fix for that case is dig-aware factory relocation (deferred — higher
risk; reactive scaling covers the far-but-reachable case, which is the common one).
