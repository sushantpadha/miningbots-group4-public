# Baseline strategy — the 233 s win (frozen known-good)

The reproducible reference: single assembler, **median time-to-20 ≈ 233 s**,
~3/5 server-healthy games won (losses are server deaths ~180-220 s). Every
experiment is measured against this. Run with **default config (no env vars)**.

## Exact knobs (`StrategyParams::Derive`)

| knob | value | why |
|---|---|---|
| factories | **1** (assembler) | 2nd factory's 400-Vib price collapsed runs 14-20 → ~2 |
| `target_extra_factories` | 0 | opportunistic-only (fires from genuine Vib surplus; never on tested maps, Vib peaks ~265 < 400) |
| `target_advanced_miners` | **1** | only Silicon source; 2 → no win (build cost cannibalises crafting — exp1) |
| `target_basic_miners` | 3-5 (area-scaled) | cheap (50 Vib), carry Unobtanium + raw bulk |
| haulers, scouts | 0 | off |

## Build order

`1 AdvMiner → plain-miner fleet → craft`. AdvMiner isn't affordable until ~90 s
(needs 10 Steel + 10 Composite crafted first); plain miners build in parallel
early (cheap, Vib-paid). Silicon flows ~90 s → first Rocket ~100-110 s.

## Crafting (the fix that made it win)

`CraftToProduce(RocketPart)` is **primary**: craft the deepest MISSING
prerequisite, so Circuit + Reactor build in lockstep. (The old greedy "first
feasible recipe" drained Reactor, never made Circuit → 0 rockets.)
`PickCraftRecipe` is fallback only when raw-starved.

## Robustness fixes folded in

- `kBotAlreadyHasJob` backoff (~5 updates) — killed a 969×/game move-reissue loop.
- Stall watchdog: 12 s ws silence → reconnect.
- Per-tile mine reservations (no two bots one tile).

## Measured (server-healthy games)

| metric | value |
|---|---|
| time to 1st Rocket | ~85-109 s |
| time to 10th | ~150-190 s |
| time to 20th (win) | **231 / 232 / 233 / 245 / 247 s** → median **233** |
| Silicon-starved samples | 41% (a symptom, NOT the binding constraint — see exp1) |
| binding constraint | single-factory **crafting energy** (ramp + crunch are energy floors) |

## Reproduce / verify

```
cmake --build build-dir --target mb-client
N=3 RUNSECS=260 OUT=/tmp/mb_base bash tools/run_healthy.sh   # or tools/batch.sh
python3 tools/wintime.py /tmp/mb_base.log        # -> t1 / t10 / t20
```
No env overrides = this baseline. `MB_ADV_MINERS` / `MB_BASIC_MINERS` /
`MB_EXTRA_FACTORIES` change it for A/B only.

> Supersedes the stale `STRATEGY.md` (Jun 13) on two points: it is single-assembler
> (not multi-factory), and the binding constraint is crafting energy, not Silicon.
