# MiningBots group4 — Quick Overview

What the bot does right now, in one page.

## Goal
First team to **20 Rocket Parts** (resource id 10) wins. Real map is **100×100**, shared by all players.

## The supply chain (real recipes — from game.md / live `/map_config`)
Raws → intermediates → Rocket Part. Per 20 rockets you need roughly:
**Copper ~800, Silicon ~400, Granite ~540, Vibranium ~300, Adamantite ~200, Unobtanium ~80.**
- Steel = 6 Granite + 2 Adamantite + 10 Copper
- Circuit = 3 Granite + 10 Vibranium + 10 Silicon
- Composite = 5 Vibranium + 2 Steel
- Reactor Core = 2 Adamantite + 4 Unobtanium + 10 Silicon
- Rocket Part = 2 Steel + 1 Composite + 1 Circuit + 1 Reactor Core
- **Silicon is tier-2** → only the *advanced miner* can mine it.

## The strategy (default, proven best)

### Fleet
- **One factory** ("the assembler") — crafts everything and holds the win. No 2nd factory (its 400-Vib price is unfundable mid-crunch and it tanked the run; an *opportunistic* 2nd factory only builds from pure surplus, which never appears).
- **1 advanced miner + 1 basic miner.** Advanced miner = the sole Silicon (tier-2) source; basic miner hauls bulk raws. More of either is *slower* (over-mining balloons holdings + build cost diverts the chain). Counts live in `Derive()`, overridable by `MB_ADV_MINERS`/`MB_BASIC_MINERS`.
- **Ramp-help**: `RampScaleMiners` auto-adds a 2nd basic miner (cap +1, monotonic) only when a bad/boxed spawn starves the haul — i.e. the factory wants to craft, has energy, but is blocked on a raw for a sustained window past a grace deadline. Compact spawns never trip it (stay at 1).
- Haulers/scouts/disruptors: off by default.

### Phases (monotonic — only advance)
Bootstrap → Expand → Converge. Drives the per-bot ladder ordering; never regresses (kills the oscillation from net-demand briefly hitting 0 as cargo moves).

### Factory (the assembler)
Priority each tick: **build the next bot → craft → else idle/recharge** (production owns its energy).
- **Crafting is driven top-down** via `CraftToProduce(RocketPart)` so Circuit *and* Reactor Core build in lockstep (a naive greedy scheduler always picked Reactor and starved Circuit → 0 rockets).
- Crafts the **consumer before the feedstock** (e.g. Composite before banking Steel) so the advanced-miner bill (10 Steel + 10 Composite) is actually held *at once* — fixed an oscillation that left it never affordable.
- **19→20 / endgame stall fix**: the final craft branch is gated on ground-truth `RemainingFinals > 0` (held finals < 20), not netted demand, which could falsely zero out at the last unit and idle forever at 19.
- **Relocation**: moves toward the demand centroid when idle and near-full energy (anti-thrash cooldown). Already follows the resource field, so it rarely needs to move far.

### Miners (per-bot ladder, by phase)
deliver-if-laden → mine **tier-2 (Silicon)** → mine **scarce** → mine **priority/most-needed** → mine **any needed** → **dig** to a walled deposit → **scout/explore** → **stockpile** → regroup.
- **Mine-target reservations** stop two miners racing the same tile.
- **Stockpile = balance mode**: when nothing is demand-driven, top up the *lowest-held* needed raw (not the nearest) — stopped one raw ballooning to 300–500 while others starved.
- **Delivery** routes the laden miner to the factory (or to the least-loaded bot, to balance feeds).

### Scanning
`BestScanCenter` scores candidates by `unknown_tiles − dist + cluster-density + closeness-to-scarce-frontier`, and never re-picks a center the server rejected. Biases scans toward unexplored ground next to known resource clusters (where more deposits hide).

### Anti-stall (always on, last-resort)
A per-bot watchdog: a non-factory bot that is idle, stationary, and jobless for ~16 updates is **force-unstuck** — walk to the factory, else `DigEscape` (dig out toward the factory), else move to the farthest reachable tile. Dormant on healthy games.

### Trading
**Off.** The market is a trap (see below).

## Robustness fixes that are ON (kept this round)
1. **Tier-2 dig fix** — a basic miner no longer tries to dig through a Silicon (tier-2) wall it can't mine (was 224 rejected actions per big-map game; it just re-stalled the bot).
2. **Hard-block exploration** — if the chain *never starts* (never crafts a single intermediate) well past the ramp because a needed raw was never found, miners stop piling useless commons and **go scan for the missing raw**. Progress-gated on a `chain_started_` latch → provably inert in any game the bot wins (the chain starts ~tick 500); only rescues otherwise-dead spawns. Kill-switch `MB_HARDBLOCK=0`.

## The holding tax (important live mechanic)
Holding too much triggers an energy-regen penalty: cap = `200 + 150 × (your non-factory bots)`; for every 20% over cap, every bot loses 20 regen/interval, hitting **zero regen at 400% over**. On a properly-resourced map the lean strategy never over-holds, so this rarely bites — but it's why hoarding granite to trade backfires.

## What was tried and rejected (all flag-gated OFF)
- **Market / buy Silicon / buy intermediates** — buying is too slow (ladder ~150/refresh vs 400 Silicon needed), intermediates are expensive (Steel 140g), and the granite you hoard to trade trips the holding tax. The advanced miner out-supplies the market. *Net: always slower or 0 rockets.*
- **Holding-aware throttle** — idling miners at the cap costs more than the tax. *+26–41% slower.*
- **Scouts-for-buff, early factory relocation** — no-ops (scout never gets surplus steel; the existing relocation already follows the resources).

## Run it
```sh
./comp.sh          # launches the competition bot (host/port/key in comp.sh)
```
Build: `cmake --build build-dir --target mb-client mb-tests` · Tests: `./build-dir/mb-tests` (53).

## Test offline (server is flaky)
- `tools/mock_server.py` — faithful local server (loads the real config from `config/live_map_config.json`).
- `tools/mock_lab.sh [seed] [layout] [scale] [mapsize]` — A/B configs in isolated games.
- `tools/mock_arena.sh` — shared-map self-play (contention).
- `tools/wintime.py <log>` — reports **k20** (tick of the 20th rocket; the real metric — wall-clock varies with server tick rate).
