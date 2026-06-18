# MiningBots group4 — LLM Handoff

Deep context for an LLM picking up this codebase. Read this, then `docs/OVERVIEW.md`,
then `docs/game.md`, `docs/map_config.md`, and `docs/trade_config.md` (the authoritative
handoff specs). Treat `apiary.md` as **stale**.

---

## 1. The problem

Real-time multiplayer resource race on a shared grid (real map **100×100**, up to 16
players). You control bots via an HTTP API; the world streams back over a `/update`
websocket. **Win = first player to hold 20 Rocket Parts (resource id 10).**

This is a *throughput + logistics* problem, not a combat one. The whole game reduces to:
mine raws → craft a 5-level supply chain → assemble 20 rockets faster than rivals.

### Resources (ids)
`0 Granite, 1 Vibranium, 2 Adamantite, 3 Unobtanium, 4 Copper, 5 Silicon(tier-2),`
`6 Steel, 7 Circuit, 8 Composite, 9 Reactor Core, 10 Rocket Part.`
Granite is also the trading currency. Silicon is **tier-2**: only `kAdvancedMinerBot`
can mine it. Everything 6–10 is crafted (factory only).

### Recipes (real — from game.md / live `/map_config`, NOT apiary.md)
| Output | Inputs | craft_energy / time(µs) |
|---|---|---|
| Steel (6) | 6 Granite + 2 Adamantite + 10 Copper | 200 / 200000 |
| Circuit (7) | 3 Granite + 10 Vibranium + 10 Silicon | 200 / 400000 |
| Composite (8) | 5 Vibranium + 2 Steel | 300 / 200000 |
| Reactor Core (9) | 2 Adamantite + 4 Unobtanium + 10 Silicon | 500 / 1200000 |
| Rocket Part (10) | 2 Steel + 1 Composite + 1 Circuit + 1 Reactor Core | 800 / 2000000 |

**Per-20-rocket raw demand ≈ Copper 800, Silicon 400, Granite 540, Vib 300, Adam 200, Unob 80** (~2320 units). Copper and tier-2 Silicon are the big sinks.

### Bots / build costs
Factory (assembler, crafts+builds+holds win), MiningBot (50 Vib, cargo 50),
AdvancedMinerBot (10 Steel + 10 Composite; mines tier-2, cargo 50), Hauler
(6 Steel + 2 Circuit), Scout (2 Steel; cargo 5; buff radius 5), Disruptor
(2 Steel + 1 Circuit; blast radius 5). Spawn = 1 factory + 2 mining bots.

### Holding tax (key economic mechanic, game.md §Holding tax)
- `cap = 200 + 150 × (your NON-factory bot count)` — factory bots don't raise it.
- Total holdings = **all** resources (incl. granite) across **all** your bots + escrow.
- Over cap → every bot's **energy regen** is cut: −`tax_energy_per_step`(20) per
  `tax_step_pct`(20%) over, → **0 regen at 400% over** (a death spiral once you can't
  craft your way back under). Read live values from `/trade_config`.

### Market (Run-3, game.md) — exists but is a trap
HTTP `/buy` `/sell` `/cancel_order`, params from `/trade_config`, snapshots via a
`/trades` ws. NPC market-maker posts a 5-tier ask/bid ladder around a drifting fair
price (starts ~30s in, refreshes ~10s). `/trades` now publishes order create/cancel
and fill events. Seed prices: Vib 7, Adam 11, Unob 24, Copper 8, Silicon 16;
**intermediates expensive (Steel 140, Circuit 160, Composite 180, Reactor 280).**
See §5 for why we don't use it.

---

## 2. Architecture

C++ client. Strategy is header-only fragments `#include`d **inside `class Commander`**
(the `.inc` files are textual fragments, not standalone TUs).

- `src/client_main.cc` — boot: find game, GET `/map_config` + `/trade_config`, open ws,
  run the tick loop on the ws callback thread. Has a **stall watchdog** (reconnect if
  the server goes silent >12s — it does that a lot).
- `include/strategy/commander.h` — the brain. `Tick()` builds a production plan, derives
  a phase (Bootstrap→Expand→Converge, monotonic), then per bot calls `PickGoal` →
  `PickMinerGoal` / `PickFactoryGoal` / `PickScoutGoal`. Goals are **intents**; an intent
  state machine (`Issued`/`Waiting`/`Done`) drives one HTTP action at a time per bot.
- `production.h` — MRP netting from the win condition: `NetDemand(id)` = what's still
  worth mining/crafting (nets against factory cargo + cargo in flight).
- `planning/build_order.inc` — `WantBuild` (build order), opportunistic-factory logic.
- `crafting/craft_scheduler.inc` — `CraftToProduce(FinalGoodId())` drives crafting
  bottom-up so Circuit AND Reactor build in lockstep (greedy first-feasible starved one).
- `mining/mine_select.inc` — `FindMineTarget` / `TryMine` / `TryDig` (+ reservations).
- `scanning/scan_score.inc` — `BestScanCenter` (unknown-biased + cluster-density + scarce-frontier).
- `strategy_params.h` — every knob + all `MB_*` env overrides, computed in `Derive()`.
- `core/world.h` — parsed world state; `FactoryHolding`, `KnownMass`, `ResourceTier`,
  `CanMineTier2`, etc.

Metric: **k20 = the server-tick number of the 20th rocket** (`tools/wintime.py`).
Use ticks, never wall-clock — server tick rate swings 9–22/s run to run.

---

## 3. The current strategy (default, empirically best)

- **Single factory.** A 2nd factory collapsed the run (400-Vib price unfundable mid-crunch
  + diverts mining). Single assembler is crafting-**energy**-bound (~the hard floor).
- **1 advanced miner + 1 basic miner.** Verified optimal even on the raw-hungry real
  recipes: the advanced miner paces Silicon to the energy-bound craft rate; a 2nd adv
  miner just over-mines and balloons holdings. Build order: adv miner → basic miner →
  (adv-fleet target). `targets_.basic_miners` auto-bumps +1 via `RampScaleMiners` only on
  a starved spawn (ramp-help), else stays 1.
- **No trading.** All market flags off.
- Per-bot ladder: deliver-if-laden → mine tier-2 (Silicon) → scarce → priority → any →
  dig → **scout** → stockpile → regroup. Factory: build → craft toward 20 rockets → idle/recharge.

### Robustness fixes that are ON by default
1. **Tier-2 dig fix** (`TryDig`/`DigEscape`): never dig a wall whose blocker is tier-2
   when the bot can't mine tier-2 (server rejects `kInvalidActionForThisBotVariant`).
2. **Hard-block exploration** (`HardBlockedRaw` + `chain_started_` latch in commander.h):
   if the chain **never started** (no intermediate ever crafted) past tick 1200 AND a
   needed raw was never seen (`KnownMass==0`), miners abandon common-stockpiling and
   **scan the frontier** to find it. Progress-gated → provably inert in any winnable game
   (the chain starts ~tick 500), only rescues otherwise-dead spawns. Kill-switch `MB_HARDBLOCK=0`.

---

## 4. Flags (all in `strategy_params.h::Derive`, env `MB_*`)

| Env | Default | Effect | Verdict |
|---|---|---|---|
| `MB_HARDBLOCK` | **1 (on)** | hard-block exploration | **keep** (safe, rescues dead spawns) |
| `MB_HOLDING_AWARE` | 0 | throttle bulk mining over cap | reject (+26–41%) |
| `MB_SI_ASSIST` | 0 | keep adv miner + buy only Silicon | reject (market too slow) |
| `MB_BUY_SILICON` | 0 | drop adv miner, buy Silicon | reject (0 rockets) |
| `MB_TRADE` / `MB_BUY_INTERMEDIATES` / `MB_MARKET_PUMP` / `MB_PARALLEL_ASM` | 0 | various market exploits | reject (market is a trap) |
| `MB_SCOUT_BUFF` | 0 | build a scout when surplus Steel | no-op (never surplus) |
| `MB_RELOCATE_EARLY` | 0 | relocate factory earlier | no-op (existing relocation suffices) |
| `MB_ADV_MINERS` / `MB_BASIC_MINERS` | 1 / 1 | fleet counts | 1+1 optimal |

`comp.sh` exports the safe set explicitly so a stray env can't sabotage a match.

---

## 5. What's been tried and REJECTED (don't re-litigate without new evidence)

- **The market never improves win time.** Tested with real prices/recipes/tax on the
  faithful mock: `buy_silicon`→0 rockets; `silicon_assist` on a Silicon-scarce map →
  only +1 rocket; buying tier-1 raws wastes granite (mineable cheaper); hoarding granite
  to trade trips the holding tax. Ladder fills ~150/refresh vs 400 Silicon needed, and
  fair price drifts up 5%/fill. The advanced miner out-supplies the market.
- **Holding-aware throttle**: once over cap, only *crafting* reduces holdings (idling
  miners can't), and crafting is regen-bound regardless — so throttling just wastes
  miner time (+26–41%). By the time regen hits 0 (≈2× cap) the spawn is already deadlocked.
- **2nd factory / extra advanced miners / more basic miners**: all slower.
- **Scouts-for-cap, early relocation**: no measurable effect.

The one *kept* new win is hard-block exploration (and the dig fix). Everything else this
arc confirmed the lean single-assembler default is the robust optimum.

---

## 6. Testing rig (the server is flaky — test offline)

- `mock_server.py` — faithful local server. Loads **real** config from
  `config/live_map_config.json` + `config/live_trade_config.json` (pulled from the live
  server). Models tier-gated mining, the full craft chain, build of all variants, scout
  buff, the **real holding tax** (`player_regen`), and the market. Env: `MOCK_TIME_SCALE`
  (speed up wall-clock, ticks preserved — use 5–8), `MOCK_W`/`MOCK_H` (map size),
  `MOCK_TAX`, `MOCK_SI_MASS`, `MOCK_MIN_PLAYERS`; arg `dense|sparse`. Resource MASS is
  provisioned to actually craft 20 rockets and scales with player count.
- `tools/mock_lab.sh [seed] [layout] [scale] [mapsize]` — config-driven A/B in **isolated**
  games (set `CONFIGS='name|ENV=v\n...'`).
- `tools/mock_arena.sh` — **shared-map** self-play (contention; surfaces underperformers).
- `tools/wintime.py <log>` — k1/k10/k20.

### CRITICAL testing gotchas
- **k20 swings wildly (2400–4500) between *separate* mock runs** — HTTP/asyncio timing
  noise. **Only a concurrent same-map A/B is a valid comparison.** Never conclude from
  two separate single runs.
- Run harnesses **one at a time, wait for the task-completion notification** before the
  next — overlapping runs' `pkill` nuke each other's clients/mocks.
- The shell has `set -e`-like behavior: `pkill` returning nonzero (no match) **aborts the
  script**. Guard with `|| true` or `set +e`.
- `/tmp/mbenv` (python venv with aiohttp) gets wiped periodically — recreate:
  `python3 -m venv /tmp/mbenv && /tmp/mbenv/bin/pip install aiohttp`.
- Background processes started with bare `&` die when the Bash call returns — use the
  tool's `run_in_background`, or launch via a persistent task.

---

## 7. Live server reality
`trainers.tnkr.be` (host/port in `comp.sh`; plain ws, `--disable-tls`). **The update feed
stalls hard** — clients log 40–66 watchdog reconnects and often die at 0–6 rockets. A
healthy window gives a clean win (~k20 4359, t20 ~331s, ~13 ticks/s). This flakiness, not
the strategy, caps live reliability — which is exactly why the faithful mock exists.

---

## 8. Open questions / where to look next
- **Live 100×100 validation** of the default + the two kept fixes (needs a healthy server
  window — none available recently).
- On the true 100×100 the 1-basic-miner margin over 3-basic narrows (~2.5% at 50×50) —
  worth a live check; ramp-help already adds a 2nd basic miner adaptively when starved.
- Hard-block exploration currently just scouts the frontier; a *directed* long-range sweep
  toward the largest unscanned region could convert more 0-rocket spawns into finishes.
- Persistent memory of all findings: the session memory file
  `miningbots_group4_strategy.md` (project memory) has the full experiment history.
