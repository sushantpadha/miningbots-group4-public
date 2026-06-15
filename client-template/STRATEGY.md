# MiningBots — Bot Strategy (current)

This is the **as-built** strategy for the group4 client (`mb-client`), reflecting the Run‑2 supply‑chain engine plus the Run‑3 fleet‑first redesign. It supersedes the parts of [`DESIGN.md`](DESIGN.md) that describe the older harvester behaviour (e.g. "no relocation", hauler‑centric fleet). Where this doc and DESIGN.md disagree, **this doc matches the code**.

All bot logic lives in `include/` (header‑only): the orchestrator is `strategy.h`, the brain is `commander.h`, world state is `world.h`, the supply‑chain planner is `production.h`, per‑bot execution is `bot_intent.h`, and every tunable is in `strategy_params.h`.

---

## 1. The game we're playing

- **Real‑time, not turn‑based.** We send HTTP action requests; the server reports progress later over the `/update` websocket. An accepted request creates a *job*; the job finishes ticks later. Websocket updates are the source of truth.
- **Win condition:** be the first factory to hold the full **Rocket‑Part quota** (20× Rocket Part, id 10). Everyone else gets `kEndInLoss`.
- **Nothing is hard‑coded.** Map size, resources, recipes, costs, and quota are all read from `/map_config` at startup. The numbers below are this season's values, but the code derives from config.

### The supply chain (read from `craft_recipes`)

```
                 Rocket Part (10)  ← WIN: need 20
                 = 2 Steel + 1 Composite + 1 Circuit + 1 Reactor Core
   Steel (6)      = 3 Granite(0) + 1 Adamantite(2) + 1 Copper(4)
   Circuit (7)    = 2 Vibranium(1) + 1 Granite(0) + 1 Silicon(5)
   Composite (8)  = 2 Steel(6) + 1 Vibranium(1)
   Reactor Core(9)= 1 Adamantite(2) + 1 Unobtanium(3) + 1 Silicon(5)
```

**Raws:** Granite(0), Vibranium(1), Adamantite(2), Unobtanium(3), Copper(4) are **tier‑1**; **Silicon(5) is tier‑2**.

> ⚠️ **Silicon is the binding constraint.** It feeds *both* Circuit and Reactor Core, and every Rocket Part needs both — so no Silicon means no win, full stop. And Silicon is **tier‑2**, so **only Advanced Miners can mine it**. Steering advanced miners onto Silicon is the single most important mining decision (see §4).

---

## 2. Bot roster & roles

| Bot | Mines | Cargo | Notable | Our use |
|-----|-------|-------|---------|---------|
| **Factory** | — | ∞ | Crafts & builds; mobile | The economy hub; see §5 |
| **Mining bot** | tier‑1 only | 100 | cheap (50 Vibranium) | Early raw throughput |
| **Advanced miner** | tier‑1 **+ tier‑2** | 100 | costs 10 Steel + 10 Composite | The fleet that unlocks Silicon |
| **Scout** | — | 0 | speed ×2, scan range 15, **buff radius 2 (×2 mine speed)** | Reveal map + buff miner clusters |
| **Hauler** | — | 2000 | mobile depot | **DISABLED for now** (`target_haulers = 0`) |
| **Disruptor** | — | 0 | blast radius 3 | Not built |

---

## 3. Phase machine (monotonic)

Phases **only ever advance** — `Bootstrap → Expand → Converge`, never backward (`phase_floor_`). This kills the old oscillation where net‑demand briefly hitting zero flipped the phase every few ticks.

| Phase | Entered when | Behaviour |
|-------|--------------|-----------|
| **Bootstrap** | start | Build the fleet (§4) and mine the raws that feed it. |
| **Expand** | advanced‑miner fleet is at target (`adv ≥ target_advanced_miners`) | Mine full net‑demand; factory crafts up the chain; keep building. |
| **Converge** | fleet is up **and** no raws are still worth mining | Stop building; craft out the remaining Rocket Parts; only mine a genuine shortfall. |

(Haulers were removed from the fleet‑ready test — it's now purely the advanced‑miner count.)

---

## 4. Mining strategy

Per idle miner, the commander walks a **priority ladder** and takes the first option that yields work (`PickMinerGoal`):

1. **Deliver** if cargo ≥ one transfer's worth.
2. **Tier‑2 first** — mine in‑demand tier‑2 (Silicon). Only advanced miners pass the tier gate, so this reserves their unique ability for the bottleneck instead of letting them grab nearby common ore.
3. **Scarce** — resources we can't yet see enough of to meet demand.
4. **Priority** — the single highest completion‑risk resource (scarcity × mine‑cost).
5. **Any** in‑demand resource.
6. Scout / deliver leftovers / dig through walls to enclosed resources.

**Commit‑and‑wait:** once a miner picks a target it stays on it — if it can't afford an interval yet it recharges *in place* rather than abandoning the tile (prevents the ping‑pong/starvation livelock). On a path‑block it **re‑routes to the same target** around the newly‑discovered wall instead of dropping the goal.

Mine amount adapts to current energy at issue time (`MineWant`): expensive resources just mine fewer intervals per visit, capped by remaining need, free cargo, and a reserve to haul home.

---

## 5. Factory behaviour

Priority order each tick (`PickFactoryGoal`) — **production before movement**:

1. **Build** the next bot in order — **Scouts → a few plain miners → advanced‑miner fleet** — gated on its (intermediate) cost being on hand. *Fleet‑first: we build the whole advanced fleet before mass‑crafting Rocket Parts.*
2. **Craft** the next recipe in dependency order (producer‑before‑consumer), gated on net‑demand, energy, and inputs on hand.
3. **Relocate** toward the demand centroid **only if** there's nothing to build/craft this tick **and** energy ≥ 90% of max — so a move never steals energy the next craft needs (spending build/craft energy on moves was causing stalls).
4. Otherwise scout to reveal map (except in Converge).

> Plain miners get built before scouts in practice because miners cost raw Vibranium (available immediately) while scouts cost Steel (must be crafted first) — building cheap miners while Steel accrues beats idling.

---

## 6. Robustness / movement

- **No zero‑length moves.** We never command a bot to the tile it's on, and if the server rejects a move with `kInvalidMoveBotAlreadyAtTargetPosition` we trust it and snap our cached position to the truth. (This fixed a livelock where a lagging cached position made bots re‑issue the same rejected move every tick — once ~14× more rejected no‑op moves than real ones.)
- **Path‑blocks** mark the offending wall in the world and trigger a re‑route; sloped Bresenham moves that clip unseen walls are normal fog‑discovery, not errors.
- One BFS per bot per tick; routes are waypoint lists advanced as the bot reaches each.

---

## 7. Production planning (`production.h`)

Classic MRP netting from the win condition + fleet build costs: explode each craftable into its inputs in consumer‑before‑producer order, netting every level against what we already hold (factory cargo + cargo in flight). Outputs `net_demand` (raws still worth mining / intermediates still worth crafting) and `craft_target` (remaining batches). This is what makes mining priority and the crafting scheduler demand‑driven rather than blind.

---

## 8. Tunables (`strategy_params.h`, derived from map size)

| Knob | Current | Meaning |
|------|---------|---------|
| `target_scouts` | 1–3 by area | Map‑revealers + mining buffers |
| `target_basic_miners` | 2–4 by area | Early tier‑1 throughput |
| `target_advanced_miners` | 2–8 by area (~6 on 100×100) | The Silicon‑capable fleet; gates Expand |
| `target_haulers` | **0** | Disabled |
| `relocate_energy_frac` | 90 | Min factory energy % to allow a relocate |
| `relocate_min_gain` / `relocate_cooldown` | derived / 40 | Anti‑thrash on factory moves |

---

## 9. Known limitations / next levers

- **First Rocket Part comes late** by design (fleet‑first). If you want it sooner, lower `target_advanced_miners`.
- **Residual move rejections (~2.7:1)** are the inherent one‑update async lag — self‑correcting now (one rejected move per arrival, not a loop), but tightenable if it matters.
- **Haulers off** means miners haul their own 100‑cargo loads; re‑enabling haulers (mobile 2000‑cargo depots) is the obvious throughput lever for big maps.
- **No combat** (Disruptors unbuilt); we don't contest opponents directly.

---

## 10. Build & run

```bash
cd client-template
cmake --build build-dir --target mb-client -j"$(nproc)"          # rebuild after edits
./arena.sh ./build-dir/mb-client ./build-dir/mb-client ./build-dir/mb-client  # 3-bot self-play
./score.sh                                                        # scoreboard
./build-dir/mb-tests                                              # 46 unit tests
```

See [`RUNNING.md`](../RUNNING.md) for server/observer details.
