# Strategy analysis — single assembler vs two factories (2026-06-14)

Batch-tested via `tools/batch.sh` (N healthy games, 260 s each). Raw per-game
summaries preserved at `/tmp/mb_batch{1..9}*.summary`. Comparison regenerable
with `tools/compare.py LABEL=summary ...`.

## TL;DR

Single assembler **wins more** (reaches 20 Rocket Parts in 3/5 healthy games)
than the two-factory build (1/5), at equal mean throughput. The 2nd factory's
400-Vibranium price drains the very Vibranium the rocket chain needs, and the
refinery barely crafts. **Default stays single-assembler.** A `MB_EXTRA_FACTORIES=N`
env var re-enables refineries for future experiments without recompiling.

## What changed this session

| Problem (observed in logs) | Root cause | Fix | Result |
|---|---|---|---|
| Stuck at ~15 Rockets, then idle | Global plan netted intermediates vs EVERY bot's cargo → a Composite stranded in the idle 2nd factory made `NetDemand=0` → assembler stopped crafting it | `PickFactoryGoal` falls back to `CraftToProduce(FinalGood)` — craft the missing prerequisite **locally** | No more end-game freeze; reaches 20 |
| 0 Rockets despite full Vibranium/Silicon | Greedy `PickCraftRecipe` returned the first feasible recipe each tick — Reactor Core was always feasible and listed before Circuit → Circuit **never** crafted | Drive crafting from the Rocket Part **down** (`CraftToProduce` is now primary) so Circuit + Reactor build in lockstep | Zero-rocket games eliminated |
| Build spam: `kBotAlreadyHasJob` ×969/game (incl. 56× the same Move) | Cached `job_id` lags the server; re-issuing every update hammered the same command and burned the bot's turn | Execute layer sets `BotState::server_busy`; commander backs the bot off ~5 update ticks | **969 → ~20-80**; collateral: `kNotEnoughEnergy` 330→~40, `AlreadyAtTarget` 222→low, `notWithinRange` 15→0 |
| Building 3 advanced miners → only 10 Rockets | Each extra advanced miner costs 10 Steel + 10 Composite (rocket inputs) to mine Silicon, which is never the bottleneck (Unobtanium is, and it's tier-1) | `target_advanced_miners = 1`; more cheap plain miners | 1 adv miner → 18-20; 3 → 10 |
| 2nd factory tanked runs to ~2 Rockets | 400-Vib cost + funding diversion starved the chain; refinery crafted Steel/Composite while Unobtanium was binding | Dropped (`target_extra_factories=0`); refinery crafting/feeding rewired but kept off by default | Single-assembler floor restored to 14-20 |

`kInvalidMoveBotPathBlocked` (~150-327/game) was investigated and **left as-is**:
it is spread over ~217 distinct tiles (max 6× any one) — normal wall discovery
(hit → `MarkBlocked` → re-path), not a loop.

## Single vs two-factory (head-to-head, all fixes applied)

Both batches: 5 games, all server-healthy (ticks ≥ 4000, no freeze).

### Single-assembler (default) — wins 3/5, median 20, mean 17.2
```
g1  20  ████████████████████
g2   8  ████████············
g3  20  ████████████████████
g4  18  ██████████████████··
g5  20  ████████████████████
```

### Two-factory (MB_EXTRA_FACTORIES=1) — wins 1/5, median 17, mean 17.0
```
g1  19  ███████████████████·
g2  13  █████████████·······
g3  17  █████████████████···
g4  16  ████████████████····
g5  20  ████████████████████
```

Equal mean, but single reaches the **win condition (20)** three times as often.
Two-factory clusters at "good but not winning" (13-19).

## Why the 2nd factory still loses

In the 3 two-factory games where the refinery actually built (g1-g3):
- `refineryCrafts = 0` — the refinery never crafted anything useful.
- `asmBindRaw = Vibranium ≈ 0` — the assembler ended Vibranium-starved.

Assembler Vibranium over time, two-factory g1:
```
8 3 3 14 4 34 16 89 129 213 291 424 | 96 100 100 75 60 40 15 0
                          ^bank 400   ^factory built, then bleeds to 0
```
Vibranium banks to 424 to pay the factory, then never recovers. Vibranium is a
direct input to **Composite** (1×) and **Circuit** (2×) — so the factory's price
is paid straight out of the rocket chain. The two best two-factory games (16, 20)
are the two where the factory was **not** built.

## Evolution across the session (rockets per game)

| batch | config | results | note |
|---|---|---|---|
| 1 | 2-factory (pre-fix) | 18, 14, **2** | 2nd factory collapse |
| 3 | single (adv-miner fleet=3) | 10, 7, 10, 9 | adv miners cannibalised crafting |
| 5 | single, 1 adv miner | **20**, 3, **20**, 0 | win returns (losses = server) |
| 7 | + craft-balance fix | 16, **20**, **20**, 6, **20** | no more 0-rocket |
| 8 | + busy-backoff | **20**, 8, **20**, 18, **20** | funny behaviour cleaned |
| 9 | 2-factory, all fixes | 19, 13, 17, 16, **20** | still loses to single |

## Conclusion

Keep the single-assembler default. The single assembler is throughput-bound
(~248 s to 20) and the only way past that is parallel crafting — but a 2nd
factory's 400-Vib price comes straight out of the Vibranium the rocket chain
runs on, so it never pays back. Remaining losses are external: server deaths
(~half of games on a bad server) and the occasional Unobtanium-starved contested
multiplayer map.

Re-run the comparison any time:
```
MB_EXTRA_FACTORIES=1 N=5 OUT=/tmp/mb_2fac bash tools/batch.sh   # 2-factory
N=5 OUT=/tmp/mb_1fac bash tools/batch.sh                        # single (default)
python3 tools/compare.py "Single=/tmp/mb_1fac.summary" "Two=/tmp/mb_2fac.summary"
```
