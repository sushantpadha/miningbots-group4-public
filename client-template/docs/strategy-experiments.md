# Strategy experiments — index

Goal: minimise **median time-to-20-Rockets** (faster win → beats the ~180-220 s
server-stall window → higher win rate). Metric via `tools/wintime.py`. Each run
A/B'd with env vars (`MB_ADV_MINERS`, `MB_BASIC_MINERS`, `MB_EXTRA_FACTORIES`) —
no recompile. Plots via `tools/exp_plot.py` (never overwrites).

Baseline (current strategy): **median t20 ≈ 233 s**, win ~3/5 healthy games.
Silicon starved 41% of samples; Vib/Adam/Unob never pinned.

## Metric note (2026-06-15)

Switched to **ticks-to-N** (`wintime.py` `kN`), not wall seconds: server tick rate
swings 9-22/s run-to-run, so wall-clock t20 is not comparable across runs. Baseline
clean k20 ≈ **5460** (median of 3). `run_healthy` gate relaxed to accept any
sustained-advancing game.

## Results

| # | change | result | finding |
|---|---|---|---|
| 1 | 2 advanced miners | **REJECTED** — 10/4/12 rockets, no win | 2nd adv miner's 10 Steel+10 Composite delays the ramp more than extra Silicon helps. **Crafting energy is the binding constraint**, not raw supply. |
| 2 | 2 plain miners | **PROMISING** — k10 < baseline min (2/2), 1 win k20=4096<4825 | Overturns the old "low upside" call. Fewer miners = less InFlight stranding in NetDemand → cleaner crunch crafting. See `strategy-exp2-fewer-miners.md`. |
| 3 | **1 plain miner** | **NEW BEST (committed)** — 4/4 clean wins, k20 ~4058 (−26% vs 5460), raws not starved | Monotonic 1<2<3-5. `target_basic_miners=1`. See `strategy-exp3-one-miner.md`. |
| 4 | forced 2nd factory | **REJECTED** — k20 4151/5041/4664, built-it game slowest | 400-Vib price unaffordable (need 430, Vib peaks ~265); funding diverts lone miner. Crunch speedup must come from less assembler idle, not factories. See `strategy-exp4-second-factory.md`. |
| 5 | ramp blocker-first mining | **REJECTED** — k20 4709/5297 (worse), reverted | Chasing argmin-held raw makes the lone miner thrash to far tiles; travel cost > idle saved. Nearest-scarce already better. See `strategy-exp5-ramp-balance.md` + `strategy-floor-analysis.md`. |

| 6 | end-game craft gate | **BUG FIX** — gate on `RemainingFinals()>0` not netted demand | Falsely-zero `NetDemand(Rocket)` at the last unit stalled wins at 19; ground-truth gate closes it. Verified live `kEndInWin`. |
| 7 | reactive haul scaling | **ADOPTED** — 4/4 wins, healthy maps stay 1 miner (~3900-4000), hard maps scale to 3 and **win instead of stalling** | Flat 1-miner stalls on boxed/distant-Unob spawns. Add a miner after 200 ticks of sustained raw-block (CraftToProduce nullopt + !bank). See `strategy-exp7-reactive-haul-scaling.md`. |
| 8 | co-located 2nd factory | **IMPLEMENTED (gated MB_COLOCATE), can't fund when useful** | Stacked refinery + balance-feed fixes the exp4 refCraft=0 bug, but the chain consumes Vib continuously so 400 Vib only banks at endgame (rocket 19). Building it early costs more ramp delay than the crunch saving. See `strategy-exp8-colocated-factory.md` + `bottleneck_06`. |

## Bottleneck plots (analysis/bottleneck_01..06, 2026-06-15)

`01` rocket pace · `02` per-rocket marginal cost (flat ~130-160 tk = single-factory
energy floor; red spikes = raw-starve stalls) · `03` assembler energy (churns 0-600,
never idle = saturated) · `04` factory holdings (intermediates JIT, raws fine on
healthy maps) · `05` ramp(~1300) vs crunch(~2600) split · `06` Vib-held vs the 400
factory cost (only crosses at endgame → 2nd factory unfundable mid-game).

## Conclusion (2026-06-15)

**Speed:** 1-miner (k20≈4058, −26 % vs the old 5460) is the single-factory speed
optimum on healthy maps. The crunch is at the assembler energy floor; 2nd-factory
unaffordable; ramp blocker-priority backfires.

**Reliability (the bigger real-world win):** the 19→20 craft-gate fix (exp6) +
reactive haul scaling (exp7) convert intermittent stalls (stuck at 14/16/18/19)
into wins, while leaving the fast healthy-map path untouched (scaler dormant → 1
miner → ~4000). Remaining unfixable case: factory walled-in with Unobtanium
behind undug walls (would need dig-aware factory relocation — deferred).

## Established constraint

Both halves of win time are single-factory crafting-**energy** floors:
ramp (~110 s, craft the adv miner's 10 Steel+10 Composite → first Silicon finals)
+ crunch (~130 s, the 20-Rocket chain). Neither is raw-limited. The one
structural speedup is **parallel crafting (2nd factory)** — blocked by its
400-Vib price (Vib peaks ~265 < 400; banking for it starved runs to ~2).

## Queue (promising, evidence-based — run when server healthy)

- **E2 retry:** `MB_BASIC_MINERS=2/4` — confirm/deny the low-upside prediction.
- **E3 aggressive opportunistic factory:** keep the surplus-only safety but have
  endgame spare miners stockpile Vib harder so the 2nd factory actually fires and
  parallelises the crunch (the only real shot at sub-200 s). Risk: must not delay
  the chain — gate strictly to spare capacity. Evidence: crunch is energy-bound,
  and a 2nd factory ~halves it IF funded without diverting.
- **E4 (speculative, lower priority):** defer plain-miner builds until the adv
  miner is up, to give 100% early energy to its inputs — BUT plain miners supply
  the raws those crafts need, so likely a wash. Test only if E2/E3 stall.

Rejected / avoid: ≥2 advanced miners (E1); banking for a planned 2nd factory
(collapses runs); big advanced-miner fleets.
