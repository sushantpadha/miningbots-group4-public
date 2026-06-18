# MiningBots group4 — Strategy Playbook

Goal: assemble 20 Rocket Parts in the **fewest server ticks** (metric `k20`, tick-rate
invariant — see `tools/wintime.py`). Single assembler, throughput-bound.

## Resource ids
`0` Granite (money) · `1-5` raws (Vibranium, Adamantite, Unobtanium, Copper, Silicon —
exact map per server) · `6-9` crafted (Steel, Composite, Circuit, Reactor Core, Rocket Part).
Rocket Part = id 9, market price 600000 (the win is **not** buyable). Binding raw every
game = **Unobtanium** (rare, 1 per Reactor Core).

## Env knobs (`StrategyParams::Derive`)
| Env | Effect |
|-----|--------|
| `MB_ADV_MINERS=N` | advanced-miner target (default 1 — the optimum) |
| `MB_BASIC_MINERS=N` | plain-miner target (default 1; reactive scaling bumps to ≤3 on starvation) |
| `MB_TRADE=1` | master market enable: assembler buys scarce raws with granite |
| `MB_BUY_SILICON=1` | skip the adv miner, buy Silicon from market instead. **Implies `MB_TRADE`.** |
| `MB_BUY_INTERMEDIATES=1` | buy Steel/Composite to offload the crunch (needs `MB_TRADE`) |
| `MB_MARKET_PUMP=1` | **exploit:** buy the Rocket's direct inputs (Circuit+Reactor) outright at seed×3, bypassing the assembler crafting-energy ceiling + hiking prices to deny rivals. **Implies `MB_TRADE`.** |
| `MB_EXTRA_FACTORIES=1` | 2nd factory (REJECTED — unfundable mid-crunch, starves chain) |
| `MB_COLOCATE=1` | stack refinery on assembler (gated; for Vib-abundant maps) |

## Verified baseline (committed default)
- **1 advanced miner + 1 basic miner**, single assembler, no haulers, no extra factory.
- `k20 ≈ 4058` ticks, ~50-60% win rate (rest = server deaths). Wins 20 at ~248s when fast.
- Crafting driven from the Rocket Part DOWN (`CraftToProduce`) so Circuit & Reactor build
  in lockstep — greedy per-recipe picking starved Circuit → 0 rockets.
- Reactive haul scaling: +1 basic miner after 200 ticks of continuous raw-block (hard maps).

## Rejected levers (do not retry)
- 2nd factory / extra advanced miners (each costs the very intermediates rockets need).
- Ramp blocker-first mining (`MB_RAMP_BALANCE`) — miner thrashes to far tiles, net loss.
- `buy_silicon` ALONE without trading enable — was a footgun (no Silicon source, 0 rockets);
  now `buy_silicon` auto-enables trading.

## Open experiments (run via `tools/autoloop.sh`)
Cycles: `baseline · buy_silicon · basic2 · buy_interm · mkt_pump`. Results → `/tmp/mb_auto.results`.
Each line: `peak` (rockets), `k20` (tick of 20th), `ticks`, `rate`, `wd` (watchdog stalls = server health), `buys`.
- **buy_silicon**: trades adv-miner build cost for market Silicon. Viability vs baseline TBD.
- **mkt_pump**: hypothesis — buying sub-assemblies removes the energy ceiling → k20 < 4058.
- **basic2 / buy_interm**: haul vs craft-offload sweeps.

## ⚠️ MARKET IS A TRAP — do not trade in competition (2026-06-17)
Empirically, **issuing any market buy freezes the game.** Interleaved games on the same
server, minutes apart:
- **no-trade baseline (buys=0): 4/4 clean wins**, wd=0, k20 = 4176 / 5215 / 4052 / 4257.
- **trade games (buys 25-49): 5/5 frozen**, wd=9-27, peak 0-10. Frozen after 25-49 buys;
  the ws stream goes choppy then stalls (`no ws update ~12s`).

Time-confound ruled out (variants alternate). The only systematic difference is trading.
So `MB_BUY_SILICON`, `MB_BUY_INTERMEDIATES`, `MB_MARKET_PUMP` all **forfeit the game** —
the market exploit backfires. **Keep `MB_TRADE` OFF in competition.** The robust winner is
the no-trade baseline (k20 median ~4216, 100% clean). The trade code is kept (env-gated,
off) only in case a future server fixes its market handler. `autoloop.sh` is now baseline-only.

## Server health
~half of shared-server games freeze (client logs `stall watchdog: no ws update … reconnecting`,
identical frozen tick frames). Our request rate (~3.6/s) is not the cause. `autoloop.sh` retries
forever (join-first; restart only stale games). Metric is ticks, not wall-clock — server tick
rate swings 9-22/s and a frozen game caps at ~1500-1700 ticks (< the ~4000 a win needs).
