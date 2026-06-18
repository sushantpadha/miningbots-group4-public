# Current strategy (baseline) — 2026-06-14

Single assembler, batch-verified. Wins 20 Rocket Parts in ~230-250 s when the
server stays healthy. This is the baseline every experiment is measured against.

## Win condition

One factory must hold **20 Rocket Parts** (id 10). Chain (from map_config):
- Steel = 3 Granite + 1 Adamantite + 1 Copper
- Composite = 2 Steel + 1 Vibranium
- Circuit = 2 Vibranium + 1 Granite + 1 Silicon
- Reactor Core = 1 Adamantite + 1 Unobtanium + 1 Silicon
- Rocket Part = 2 Steel + 1 Composite + 1 Circuit + 1 Reactor Core

## Fleet (StrategyParams::Derive)

- **1 Factory** (the assembler) — no 2nd factory: its 400-Vib price collapsed runs
  14-20 → ~2. Exception: an opportunistic 2nd factory builds ONLY from genuine
  Vib surplus (never banks); on tested maps Vib peaks ~265 < 400 so it stays off.
- **1 Advanced miner** — the only Silicon source. More (3) cannibalises rocket
  crafting (each costs 10 Steel + 10 Composite) for Silicon that... see below.
- **3-5 plain miners** (area-scaled) — cheap (50 Vib, no crafted inputs), carry
  the Unobtanium + raw bulk.
- Haulers, scouts: off.

## Build order

`1 AdvMiner → plain-miner fleet → (full adv fleet, now just the 1) → craft`.
Fleet first so Silicon flows before the rocket chain starts.

## Crafting (the key fix)

`CraftToProduce(RocketPart)` drives crafting from the final good DOWN: it makes
the deepest MISSING prerequisite, so Circuit and Reactor build in **lockstep**.
The old greedy "first feasible recipe" drained Reactor and never made Circuit →
0 rockets. Fallback `PickCraftRecipe` only when raw-starved.

## Mining / movement

- Per-tile reservations (no two bots on one tile).
- Advanced miners prioritise tier-2 (Silicon); plain miners chase scarce raws,
  then priority, then any; stockpile when idle.
- `kBotAlreadyHasJob` backoff: a server-busy bot waits ~5 updates (was a 969×
  re-issue loop).

## Known bottleneck (evidence)

`analysis/new_02_raw_bins.png` + analyze.py: **Silicon starved 41% of samples**;
Vibranium/Adamantite/Unobtanium never pinned. Silicon (1 advanced miner) is the
binding constraint on win time. `analysis/new_03_crafts.png` shows Circuit =
Reactor = Rocket in lockstep (craft balance healthy).

## Numbers to beat

- Time to 20 Rockets: ~230-250 s (server-healthy games).
- First Rocket: ~100 s (adv miner built ~62 s → Silicon → chain).
- Win rate: ~3/5 server-healthy; losses are server deaths (~180-220 s) — so
  **winning faster directly lifts win rate**. That is the optimisation target.
