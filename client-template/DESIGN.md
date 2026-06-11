# Centralised strategy — design (v3, competition overhaul)

Architecture **and strategy** spec for the bot on the `centralised` branch.
Supersedes v2. v3 is a complete overhaul tuned to this week's fixed competition
parameters, folding the architectural cleanups (v2) together with a redesigned
game strategy and three signed-off strategic decisions (§0).

**Status:** v3 draft for sign-off. No code changes until approved. This is the
only plan of record on this branch.

---

## 0. Competition parameters & signed-off decisions

### Fixed parameters (this week)

| Param | Value | Strategic consequence |
| --- | --- | --- |
| Map size | ≤ 30 × 30 | Tiny board; corner-to-corner ≤ ~29 moves (8-connected). Travel is short → **factory relocation is not worth it**. |
| Players / match | 3, shared map | Resources are **contested and finite**. Speed + capture beat efficiency-perfection. |
| Starting fleet | 1 factory + 2 miners | Expansion (building) is how you out-harvest opponents. |
| Scan max distance | 10 | A central bot can radar most of the board without moving. |
| Scan radius | 2 (reveals 5×5 = 25) | ~36 non-overlapping centers cover the whole map. |
| Mine / transfer distance | 1 | Must be orthogonally/diagonally adjacent to mine or deliver. |
| Max energy | 1000 | A miner mines ~100 kg (5×200-energy intervals) before empty. |
| Recharge | 200 per 640 000 µs | Can't sustain continuous mining; **energy is the master constraint**. At 0 energy a bot can't even move. |

Runtime-variable (read from `/map_config`, never hard-coded): `win_condition`
quota, `resource_configs` (rarity, mine rate/energy), `terrain_configs`,
`action_buildbot_*` (cost/energy/interval). The strategy adapts to these.

### Strategic decisions (signed off)

| # | Decision | Rationale |
| --- | --- | --- |
| S1 | **Build aggressively, EV-gated.** Build the moment the factory is flush during Survey/Snowball; stop in Harvest. Cap is derived from remaining harvest work (§ build), with a hard ceiling for stability. | On a contested map, more miners capture more of the finite resource before opponents. Building trades a *common* resource (e.g. Vibranium) for harvest speed — a good early trade, a bad late one. |
| S2 | **The factory never moves** (this competition). It only scans and builds. v1's relocation machinery (`WaitingForFleetDrain`, `Relocating`, relocate trigger, `factory_dest`) is **removed from the hot path**, but factory mobility is treated as a *pluggable policy* (E4) — v3 ships only the `Static` policy, and the seam to add a `Mobile` policy later is preserved. | On ≤30×30 the max haul saving from moving is ~14 tiles; relocation drains the fleet for almost nothing. On 100×100 (≤~50-tile savings) it may pay off — so we keep the *option* cheap to re-enable without resurrecting v1's complex, untuned code. |
| S3 | **Greedy survey.** Begin harvesting the instant enough needed tiles are known; never fully survey first. The factory keeps scanning opportunistically. | On a contested board, resources vanish fast — time spent fully surveying is resource ceded to opponents. |
| S4 | **Fleet cap scales with map area** (`clamp(area/300, 2, 8)` → 3 on 30×30), overriding S1's hard ceiling. | Observed on the live server: flooding a small map deadlocks it — too many bots pile around the single factory tile (4 exits) and no one completes. Fewer, working bots beat many gridlocked ones. |
| S5 | **Dig-through enclosures.** Every non-traversable tile is a mineable resource, so when a needed resource is walled in by granite the bot mines the wall to reach it. | The live server has granite pockets; v1 BFS treated all non-traversable tiles as permanent walls, leaving enclosed resources (and thus the quota) unreachable → no winner. |

### The contested-map thesis (drives priority)

The **scarcest needed resource is the whole game.** It is the hardest to *find*
and — because the map is shared and finite — there may not be enough for all
three players. Securing it first can lock opponents out of ever completing their
quota. So discovery and capture of the scarce resource is prioritised over
grinding common resources (§ priority).

### Forward-compatibility (scaling to ≤100×100 later)

We must keep this week's small-map advantage **and** be able to extend to ≤100×100 by
retuning, not rewriting. Principle: **size-invariant mechanism, size-derived policy.**

| # | Decision | Now (≤30×30) | Later (≤100×100) |
| --- | --- | --- | --- |
| E1 | **No raw spatial literals.** Every size-dependent threshold is a function of `max_x`/`max_y` (or `/map_config`), centralised in one `StrategyParams` struct derived once at startup. | The values in §10 are the small-map *instantiation*. | The same formulas evaluated on bigger dims — no code change. |
| E2 | **Grid stored as flat arrays** sized `max_x·max_y` (the guide explicitly allows pre-sizing for 100×100), not `Position`-keyed hash maps. O(1) access, cache-friendly, scales linearly. | 900 cells. | 10 000 cells — still trivial; access pattern unchanged. |
| E3 | **One BFS per bot per tick**, computed once and threaded through all finders/goal logic (never re-run per candidate). | Cheap either way. | BFS is ~11× bigger at 100×100; recomputing per candidate would not scale, so we don't. |
| E4 | **Factory mobility is a policy behind the factory goal-picker**, not inlined. `Static` is the only policy in v3. | `Static`: zero overhead, full S2 advantage. | Add a `Mobile` policy (early reposition / throttled relocate) as an additive module — the FSM already supports a `Relocating`-shaped intent. |
| E5 | **Survey/scout investment scales with area.** The greedy mode logic and scarce-direction `γ` are size-invariant; only the *budget* (how many bots scout, how long) is a derived param. | Broad cheap scanning is affordable. | Full survey is infeasible (~400 scans); the same greedy/directed logic leans harder on `γ` and dedicated scouts. |

These cost nothing today (flat arrays and single-BFS are *simpler and faster* than v1's
hash-map + per-call-BFS code), so extensibility is not a tax on the small-map build.

---

## 1. Architectural contracts (carried from v2)

| # | Decision |
| --- | --- |
| A1 | **The commander owns every top-level transition.** Intents are pure executors: read `World` + own data, return a `Step`. They never reassign themselves or mutate their own storage. |
| A2 | **Execution contract is `Step ∈ {Issued, Waiting, Done}`**, not an overloaded bool. `Done` → commander clears to `Idle` (§4). |
| A3 | **Per-bot control state = `intents_` + `bot_active_job_`**, separate from server facts in `World::our_bots`. No `job_id==1` sentinel: a successful action POST returns the real `ActionResponse.job_id`, which we store on the bot's `BotState`, so the busy-gate and cancellation detection both run off the true server id. Actor pointers are **rebuilt each tick** from the `bots` vector (it reallocates as bots are built — caching a `Bot*` would dangle), which also removes the per-bot `FindActor` scan. *(Refinement of the v2 `action_in_flight` flag: the real job id is strictly better — it's server truth, not a heuristic.)* |
| A4 | **Reservations released only by the prune pass**, never by a per-tick Idle bounce. A reservation lives while a live intent references it AND the world fact justifying it holds. Keeps the `MovingToMine → Mining` hand-off churn-free. |
| A5 | **A `kCancelled` on a Mine is authoritative evidence** the resource is gone from that tile → erase it from `resource_tiles` (same as the `kResourceIdNotFound` HTTP path). No retry-counters or blacklists. |
| A6 | **`action_explode_*` is out of scope.** |
| A7 | **5-header split** along the dependency direction (§2). |

---

## 2. Modules

| Header | Owns | Depends on |
| --- | --- | --- |
| `world.h` | Pure data + ingestion. **Grid as flat arrays sized `max_x·max_y`** (E2): `known`/`traversable`/`blocked` bitsets, `resource_tiles` indexed by `y·W+x`; plus factory state, quota, `enemy_bots`, `our_bots` (server facts only). Helpers: `Remaining`, `KnownMass`, `KnownReachableMass`, `IsBlocked`, `NextStepMoveEnergy`, `MineEnergyOf`, scarcity/priority queries. **No decisions.** | (none) |
| `pathing.h` | Pure pathfinding: `Bfs`, `BuildMovementPlan` (unknown-hop cap), `BresenhamLine`, `ReconstructPath`. **Stateless.** | world.h |
| `bot_intent.h` | Per-bot FSM: intent union + pure `Execute(intent, state, world, actor) → Step`. One action/tick, advances own sub-state, **never mutates own storage**. | world.h, pathing.h |
| `commander.h` | Decisions: `fleet_`, reservations, mode, goal selection, build EV, scan scoring, energy/load policy, the tick loop, **all transitions**. | world.h, bot_intent.h |
| `strategy.h` | Thin top-level: owns `World` + `Commander`. `OnUpdate` = ingest → `commander.Tick`. | everything |

---

## 3. Per-bot state machines

Commander issues *tasks*; the bot's FSM executes *actions*. One intent per bot, persists across updates. Commander re-engages on `Done`, cancellation (T4–T6), or explicit preempt.

### Mining-bot states

| State | Data | Each tick | `Done` when |
| --- | --- | --- | --- |
| `Idle` | — | nothing (returns `Waiting`) | — |
| `Scouting { center, route, sub }` | center; route; `sub ∈ {Moving, Scanning}` | `Moving`: advance route; on arrival **or entering scan range** → `Scanning`. `Scanning`: issue `Scan(center)`. | scan issued |
| `MovingToMine { tile, approach, resource_id, want, route }` | resource tile; adjacent `approach`; resource; load target; route | advance route | in mine range of `tile` |
| `Mining { tile, resource_id, want }` | tile; resource; energy-bounded load (§ load policy) | issue `Mine(tile, resource_id, want)` | mine issued |
| `Delivering { factory_id, factory_pos, route, sub, cur_id, cur_amt }` | factory; route to an adjacent tile; `sub ∈ {Moving, NeedToPick, Transferring}` | `Moving`→adjacency→`NeedToPick`→pick still-needed cargo→`Transferring`→issue `Transfer`→`NeedToPick` | no still-needed resource left in cargo |

`MovingToMine` and `Mining` stay separate (A1): the commander re-confirms the target on arrival, so a tile mined out by an opponent in transit is re-picked. The mine reservation survives the hand-off (A4).

### Factory-bot states (no relocation — S2)

| State | Data | Each tick | `Done` when |
| --- | --- | --- | --- |
| `Idle` | — | nothing | — |
| `Scouting { center, route, sub }` | as miner; `route` empty when already in range | as miner | scan issued |
| `BuildingBot` | — | if `energy ≥ action_buildbot_energy` AND factory cargo covers build cost: issue `BuildBot()`; else `Waiting` (recharge) | build issued |

### Transition rules (commander-applied)

| Rule | Trigger | Action |
| --- | --- | --- |
| T1 | server `job_id==0`, intent `Idle`, `!action_in_flight` | `PickGoal` + assign |
| T2 | `Execute` → `Issued` | set `action_in_flight`; done this tick |
| T3 | `Execute` → `Done` | clear to `Idle` (reassign via T1, same tick allowed §4). Reservation cleanup is the prune pass's job (A4) |
| T4 | `kCancelledPathBlocked` on a `Move` | infer wall from Bresenham(curr → target), insert into `World.blocked`; drop to `Idle` (re-plan next) |
| T5 | `kCancelledInsufficientEnergy` | drop to `Idle`; retry after recharge (§4 energy gate). With the return-energy reserve (§ load policy) this should be rare |
| T6 | generic `kCancelled` on a Mine | A5: erase `resource_id` from `resource_tiles[tile]`; drop to `Idle`. Other generic `kCancelled`: drop to `Idle` |
| T7 | a successful action POST returns `ActionResponse.job_id` | store it on `BotState.job_id` so the busy-gate holds until the server reports completion (no sentinel) |

---

## 4. Per-tick loop & execution contract

`Step ∈ {Issued, Waiting, Done}` — `Issued`: action POSTed (set `action_in_flight`); `Waiting`: nothing to do (recharging / Idle); `Done`: task complete.

```
Commander::Tick(world, bots):
  RegisterNewBots(bots)             // cache actor ptrs once
  ReconcileCancellations(world)     // T4–T7 from job_updates
  PruneReservations(world)          // A4: ONLY place reservations are freed
  mode := DeriveMode(world)
  for each bot with server job_id==0 and !action_in_flight:
    step := Execute(intent, world.our_bots[id], world, *actor)
    if step==Issued:  action_in_flight = true
    if step==Done:    intent = Idle           // then fall through
    if intent==Idle:  intent = PickGoal(id, mode, world)   // T1
                      if intent != Idle: Execute once more  // arrive→mine in one tick
```

`Done` issues nothing, so `Done`-then-`Issued` is still ≤1 action/bot/tick.

**One BFS per bot per tick (E3):** when a bot needs pathing, the commander runs `Bfs(bot.pos)` once and threads the resulting `Nav` through every finder (mine targets, scan stops, delivery approach). No finder re-runs BFS per candidate — that is what keeps the goal logic O(cells) once, not O(cells · candidates), as the map grows to 100×100.

### Energy gate & load policy (the throughput core)

Energy is the master constraint (§0). Two rules, both honouring "reserve enough to get home":

- **Move gate:** a bot moves only if `energy ≥ NextStepMoveEnergy(pos, next)` — the *actual* next tile's terrain cost (fall back to `MaxMoveEnergy()` only when that tile's terrain is unknown). No more refusing to cross grassland because a mountain might cost more.
- **Mine load (`want`):** request an energy-bounded amount that leaves enough to haul home:
  ```
  return_reserve = bfs_steps(tile, factory) · avg_move_energy + MARGIN
  energy_for_mining = max(0, current_energy − return_reserve)
  want = min( Remaining(resource),                      // never over-mine the quota
              tile_amount(resource),                    // never over-mine the tile
              floor(energy_for_mining / mine_energy_per_interval) · mine_amount_per_interval )
  ```
  This yields ~100 kg loads for a 200-energy resource (vs v1's fixed 60) and guarantees the bot can walk back. After the job completes the commander assigns `Delivering`.
- **Far-tile accumulation (refinement):** if `bfs_steps(tile, factory) > FAR_TILE_DIST`, the commander may keep the bot on the tile across recharges to accumulate up to `ACCUM_LOAD` before hauling — amortising the long walk. Baseline = single energy-burst then haul (cheaper to reason about, aligns with the contested/greedy posture S3). Off by default; enable per tuning.

---

## 5. Modes (greedy — S3)

Derived each tick. A bot mid-task is not preempted on a mode change.

Let `scarce = PriorityResource()` (§ priority). A **useful scan center** is unreserved with ≥1 unknown tile in its 5×5 box.

| Mode | Entry (re-evaluated each tick) | Behaviour |
| --- | --- | --- |
| `Survey` | Some needed `id` has `KnownReachableMass(id) == 0` (we don't yet know where to get it). | **Greedy:** miners with a reachable needed tile still mine it; only *idle* miners and the factory scout. Build suppressed. |
| `Snowball` | Default. Every needed `id` has some reachable known mass, but coverage is below the safety target and useful centers remain. | Miners mine (scarce-first); idle miners or the factory scout gaps. **Build active (S1).** |
| `Harvest` | For every needed `id`: `KnownReachableMass(id) ≥ Remaining(id) · SAFETY_FACTOR`; or total `Remaining ≤ HARVEST_THRESHOLD`; or no useful center exists. | All miners mine → deliver. Build + scouting suppressed; in-flight scouts finish and exit. |

`SAFETY_FACTOR` is kept low (≈ 1.0–1.2) so Harvest is entered greedily.

---

## 6. Priority & goal selection

### Priority resource (`PriorityResource`) — completion-risk, scarcity-weighted

Not "rarest" (v1). Target the needed resource with the highest **completion risk**:

```
risk(id) = Remaining(id) / max(1, KnownReachableMass(id))     // how far short our known supply is
         · rate_penalty(id)                                   // slow-to-mine resources cost more time
```

with a hard **capture-first override**: if a scarce resource (`KnownReachableMass(id) < Remaining(id)`, i.e. we can't yet see enough to finish it) has a freshly discovered reachable tile, a miner is sent to secure it **ahead of** common-resource harvesting — contention may exhaust it.

### `PickGoal` — mining bot (first match wins; last row always reachable)

| Mode | Order |
| --- | --- |
| `Survey` | (a) capture-first scarce tile if one exists → (b) mine `scarce`/any reachable needed tile → (c) scout best useful center → (d) deliver if cargo non-empty → (e) **dig** toward an enclosed needed tile → (f) `Idle` |
| `Snowball` | (a) deliver if `cargo` worth a trip (§ load) → (b) capture-first scarce → (c) mine `scarce` → (d) mine other needed → (e) scout best center → (f) deliver any cargo → (g) **dig** → (h) `Idle` |
| `Harvest` | (a) deliver if cargo worth a trip → (b) mine `scarce` → (c) mine other needed → (d) deliver any cargo → (e) **dig** → (f) **scout** → (g) `Idle` |

- **Adjacency is not a special case** — an adjacent needed tile wins via (b)/(c) naturally (BFS distance 1). Fixes v1's "near-full bot tops off 1 kg" quirk.
- **`Idle` is entered only when the quota is met OR nothing remains to do** — including no useful scan center. A bot must **never** idle while the quota is unmet and unexplored/unrevealed map exists: scouting is the fallback in *every* mode (Harvest included), because it both finds ore still hidden inside enclosures and turns walls we only bumped into (unknown contents → not yet diggable) into scanned, diggable ones. Dropping scouting in Harvest stalled late-game bots in front of enclosed ore they could neither reach nor dig.
- **Miners scan only when idle of mining work** (or in Survey) — the factory is the primary scanner so miners stay mining.

### Dig-through (S5) — reaching enclosed resources

`World.blockers` records, for every known non-traversable tile, the resource to
mine to clear it (terrain is always traversable, so a "wall" is always a
mineable resource). `Bfs(..., allow_dig=true)` treats those tiles as passable.

`TryDig(pred)` — the **last resort** in each ladder, fired only when a needed
resource matching `pred` has *no* normally-reachable orthogonal approach but
*is* dig-reachable:

1. dig-BFS from the bot; pick the nearest such enclosed needed tile `T`.
2. Walk the dig-path to `T`; take the first wall tile we can stand
   **orthogonally** beside (mining needs distance ≤ 1) with a normally-reachable
   approach.
3. Reserve it and reuse `MovingToMine`/`Mining` to clear it (`DigWant` =
   energy-capped, no return reserve).

Repeated calls peel the enclosure layer by layer; once a layer opens, normal
`TryMine` takes over. Mined granite lands in cargo (harmless — only needed
resources are ever transferred). If no dig-path exists (boundary-locked), the
bot falls through to `Idle` — no loop.

### `PickGoal` — factory bot (S1, S2)

1. build trigger fires (§ build) → `BuildingBot`.
2. mode ≠ `Harvest` and a useful center exists → `Scouting`.
3. else `Idle`.

(No relocation steps — removed per S2.)

### Build trigger (S1 — aggressive, EV-gated)

Fire when **all**:
- mode ≠ `Harvest`;
- factory cargo covers the build cost, with a margin so we don't spend the last of a quota resource: `Remaining(cost_id) > build_cost + BUILD_MARGIN`;
- `CountMiners() < MAX_MINERS_HARD` (stability ceiling);
- **EV check:** a new miner repays its cost in the time left.
  ```
  fleet_rate    = miners · per_miner_rate(world)            // kg/s the fleet harvests
  T_remaining   = total_remaining_quota / max(ε, fleet_rate)
  new_yield     = per_miner_rate · max(0, T_remaining − build_interval_s)
  build it iff  new_yield > build_cost_kg                   // mines back more than it costs
  ```
  As `T_remaining` shrinks toward the finish, `new_yield` falls below cost and building naturally stops — no fixed cap needed, but `MAX_MINERS_HARD` bounds it.

---

## 7. Scan plan & scoring (the survey brain — must be built)

Centers tile the map without overlap (`AxisCenters`: spaced 5, anchored at radius 2, edges snapped). Commander tracks the **unscanned** set; a center leaves it once its 5×5 box is fully `known`.

```
score(center, bot) = unknown_tile_count(center)            // 0..25, reward big reveals
                   − α · bfs_steps(bot.pos, center)         // prefer near
                   − β · reserved_by_other(center)          // hard block
                   + γ · direction_bonus(center, scarce_frontier)   // hunt the scarce resource
```

`scarce_frontier` = centroid of known tiles of the scarcest still-incomplete resource, or (if none known) the nearest large unexplored region. `argmax` over useful centers. v1 used distance only; v3 builds the full function — this is what turns up sparse Unobtanium-like resources fast (the contested-map thesis, §0).

Early exit: on `Harvest`, no new scouts; in-flight scouts finish their center and drop to `Idle`.

---

## 8. World ingestion

| Stream | Effect |
| --- | --- |
| `bot_updates` | our bots → reconcile `our_bots` (pos, energy, cargo, server `job_id`). Enemy bots → `enemy_bots` position only |
| `land_updates` | set `known[p]`; refresh `resource_tiles[p]` (needed, non-empty chunks); erase when reported empty/traversable |
| `job_updates` | drive T4–T7. Keep the **first terminal status** per job id (a trailing `kCompleted` after a cancellation must not erase the reason) |

Housekeeping each update: prune the scan-center pool; re-derive mode. `KnownReachableMass(id)` = known mass of `id` on tiles with a BFS-reachable adjacent approach tile (so unreachable-behind-walls supply doesn't fool the mode/priority logic).

---

## 9. Path planning

```
MovementPlan { segments; next_segment_idx }
```

1. 8-connected BFS from current pos. Walls = `blocked` ∪ `{known ∧ ¬traversable}` ∪ reserved mine targets. Unknown tiles walkable (optimistic frontier).
2. Reconstruct predecessor path.
3. Greedy segment decomposition: each segment ends at the farthest node whose Bresenham line from the segment start is fully clear (don't stop at the first failing `j`).
4. **Unknown-hop cap:** a segment crossing unknown tiles is capped at `MAX_UNKNOWN_HOP` Chebyshev steps.

Execution: one `Move(segment)` per tick; advance on confirmed arrival. Replan on `kCancelledPathBlocked` (T4), a wall-revealing `LandUpdate`, or reassignment.

---

## 10. `StrategyParams` (derived once at startup — E1)

All knobs live in one struct built from `/map_config` + `max_x`/`max_y`, so the ≤30×30
values below are an *instantiation*, not hard-coded behaviour. `diag = max_x + max_y`
(≈ worst-case 8-connected reach). Size-dependent rows show the **formula**, then the
value it yields at 30×30.

```
// size-DERIVED (E1) — formula → value at 30×30
FAR_TILE_DIST      = diag / 8                 → 7    // beyond this, far-tile accumulation may engage
ACCUM_LOAD         = grows with FAR_TILE_DIST → 200  // accumulation cap when accumulation is on
SCOUT_BUDGET       = f(area)                  → small // bots/time invested in surveying (E5)
MAX_MINERS_HARD    = clamp(area/300, 2, 8)    → 3    // fleet cap — see S4

// size-INVARIANT (config- or quota-driven; same at any scale)
BUILD_MARGIN       = 50       // keep this much Remaining of the cost resource beyond build cost
RETURN_MARGIN      = 80       // energy slack on top of the return-trip estimate
MAX_UNKNOWN_HOP    = 3
SAFETY_FACTOR      = 1.1      // low → greedy Harvest entry (S3)
HARVEST_THRESHOLD  = 80
SCAN_SCORE_ALPHA   = 0.5
SCAN_SCORE_BETA    = 100      // reserved-center hard block
SCAN_SCORE_GAMMA   = 2.0      // scarce-resource direction bonus
```

Scaling to 100×100 = re-evaluating the derived rows (e.g. `FAR_TILE_DIST → 25`) and
optionally swapping the factory policy to `Mobile` (E4); no mechanism changes.

Removed vs v1/v2: `TRIP_LOAD`, `MINE_CHUNK` (replaced by the energy-bounded load policy), all `RELOCATE_*`, `kMineKCancelLimit`, `COOLDOWN_US`.

---

## 11. Tests (payoff of the split)

- `pathing`: BFS reachability/distances; `BresenhamLine` symmetry + T4 wall inference; `BuildMovementPlan` segment count + unknown-hop cap; unreachable → empty.
- `world`: `Remaining`/`KnownMass`/`KnownReachableMass`; `PriorityResource` risk ordering; `IngestJobs` first-terminal retention; resource erase (A5); `NextStepMoveEnergy`.
- `commander`: `AxisCenters` edge-snap; `DeriveMode` boundaries; energy-bounded `want`; build EV gate; `score(center,bot)` ordering; reservation prune (A4).

---

## 12. Implementation order (after sign-off)

1. **Contracts + extensibility foundation, no behaviour change:** `Step`; pure intents (stop self-mutating); transitions into commander; `fleet_` + `action_in_flight`; delete `job_id` sentinel + dead code. Introduce the flat-array grid (E2), the `StrategyParams` struct (E1), and one-BFS-per-tick threading (E3) now, while the surface area is small. Parity-check vs current logs.
2. **Delete relocation (S2)** — remove the two intents, trigger, and helpers.
3. **A5:** mine-cancel → resource-erase (drop the blacklist).
4. **Energy gate + load policy (§4)** — `NextStepMoveEnergy`, energy-bounded `want`.
5. **Modes (§5) greedy + `KnownReachableMass`.**
6. **Priority + goal tables (§6)** — completion-risk priority, capture-first scarce, exhaustive `PickGoal` (drop catch-all scout).
7. **Build EV gate (§6, S1).**
8. **Scan scoring (§7).**
9. **Tests (§11), then tune constants.**
