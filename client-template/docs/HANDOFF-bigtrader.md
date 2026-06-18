# bigtrader — session handoff

Branch `bigtrader` (off `Akshat/winner`). **All work is uncommitted WIP** — nothing
committed yet. Pair this with [DESIGN-bigtrader.md](DESIGN-bigtrader.md) (the strategy)
and [game.md](game.md)/[map_config.md](map_config.md)/[trade_config.md](trade_config.md).

The bot wins by **arbitraging the market maker**: craft 1 Rocket Part (~900 granite of
bought intermediates) → sell it for ~545k granite → rebuy intermediates for 20 RP →
dump the leftover granite (it zeroes regen via holding tax) → craft 20 RP → win.

---

## ⚠️ Newer handoff
Session 2 (2026-06-18) findings — FIRST_RP unblocked, reaches the RP sale, then
freezes on a **16-bit (int16) holding ceiling of 32767**: see
[HANDOFF-bigtrader-int16.md](HANDOFF-bigtrader-int16.md). Read that first.

## Current status (one line)
Builds clean; mining + `/trades` book + escrow control all work. **FIRST_RP stall ROOT-
CAUSED + fixed** (2026-06-18): `/trade_config` parsed with raw `glz::read_json`, which
errors on the server's unknown `market_price_ratio` key → `trade_config` silently kept
defaults (`market_price_max=100`) → `BuyLimit` clamped below every live ask → factory
could sell raws but never buy inputs. Fixed to use the tolerant `ReadJson<>` helper. Needs
a live run to confirm FIRST_RP → SELL → … phase progression.

---

## What works (verified in trainer logs)
- **`/trades` ws**: connect → greeting → subscribe (subscribe sent from main thread
  *after* connect — fixes a race where the greeting arrived before the conn ptr was set).
- **Market** (`include/core/market.h`): event-driven order book from `order_add`/
  `order_remove` (by `order_id`); `BestBid/BestAsk/AskQtyUpTo/BidQtyDownTo/HasOrder`.
- **Mining**: miners driven by the proven `ExecuteIntent` executor (commit-and-wait,
  real job-id, Euclidean mine range). Confirmed mining + delivering granite/copper.
- **Phase machine** RAMP → FIRST_RP transition (market-open detection).
- **Escrow control**: orders sized to live book liquidity so nothing rests; stray
  resting orders tracked + cancelled.

## The current bug (TODO #1)
In FIRST_RP the factory was **idle (job 0), 1000 energy, 1087 granite**, the book was
healthy (every resource 5 bids+5 asks, 150 qty/side incl. Steel), yet it issued **0
buys/sells/crafts, no rejects, no crash** for 60s / 815 ticks. On paper it should buy
Steel (2×~154). So a decision in `FactoryFirstRp` silently evaluates to "do nothing"
and nothing logs why. Two unconfirmed causes:
1. `CheapestAffordableInput` returns an input but `FillableBuyQty`==0, then the code
   `return`s **without falling through to sell** → permanent no-op.
2. The strategy thread reads an empty book despite `/trades` populating `Market`
   (wiring/threading) — but `MarketOpen` tripped once, which argues against this.

**Cannot be told apart without instrumentation.** Do NOT keep guessing — add the trace.

---

## TODO (priority order)
1. **[BUG] FIXED in code (2026-06-18, uncommitted) — confirm on a live run.**
   - Done: `FactoryFirstRp` now loops **all** missing inputs and picks the cheapest with
     a live `FillableBuyQty>0`; if none buyable it falls through to **selling** a raw; it
     only `wait`s when nothing is buyable AND nothing is sellable. The old code returned
     after the cheapest-affordable pick even when its fillable qty was 0 → the no-op stall.
   - Done: rate-limited `Trace()` (logs only when the reason string changes) at every
     FIRST_RP exit, incl. a wait-line dumping `granite, steel ask, askqty`. A healthy
     `/trades` book but `askqty<=0` here ⇒ the strategy thread reads an empty book
     (wiring/threading, cause #2), not the dead-end.
   - **Next:** run the trainer, grep `bigtrader: FIRST_RP` in `/tmp/bt.log`, confirm it
     buys/sells instead of stalling.
2. Verify FIRST_RP crafts 1 RP (`craft first RP` in log).
3. Verify SELL: sell 1 RP into the live RP bid (fills ~545k, granite jumps).
4. Verify BUY_INPUTS → DUMP → FINAL → win. **The DUMP maker-cross mechanic is
   UNVERIFIED on live** — watch that the resting bid actually fills at our price on the
   next requote and granite collapses to ~0 (regen restored).
5. Future increments (post-MVP): 2nd factory + parallel assembly + `Transfer` finished
   RP to the assembler (win = 20 in ONE factory, not pooled); relocate factories to a
   safe tile before trading; scout disruptor-alert; Path B (craft Steel/Composite from
   mined raws to cut the granite needed for the first RP); haulers/relocation to cut
   miner trip energy.

---

## Confirmed server facts (from live `/trades` + `/update` captures this session)
- **`/trades` schema**: greeting `{"message":...}` → reply `{"game_id":<id>}`.
  Snapshot `{"type":"snapshot","books":[...]}` (empty at connect; book is built from
  events). Events `{"type":"order_add"|"order_remove","order_id","resource_id",
  "side":"kBuy"|"kSell","quantity","price_per_unit","time_stamp","maker_order_id",
  "reason"}`. **No `fair_price`, no owner tag.** MM requote ≈ every 10s after the 30s
  start = remove-all then re-add (reason `"requote"`); the book is briefly empty between.
- **MM liquidity**: posts all 10 resources (ids 1-10), 5 tiers/side, qty 10/20/30/40/50
  = 150/side, tier price ratio 1.1.
- **Rocket Part (id10)**: two-sided. Best bid ~545455, ask ~660000. Sell 1 RP → ~545k.
- **Intermediate asks** (best): Steel(6)≈154, Circuit(7)≈176, Composite(8)≈198,
  Reactor(9)≈308. → ~900–990 granite buys one RP's 5 inputs.
- **Recipes** (live): Steel(6)=6Granite+2Adam+10Copper; Circuit(7)=3Granite+10Vib+10Si;
  Composite(8)=5Vib+2Steel; Reactor(9)=2Adam+4Unob+10Si; **RP(10)=2 Steel+1 Composite+
  1 Circuit+1 Reactor**. Win = 20× RP(id10) in one factory.
- **Trades**: `/buy` fills cheapest asks ≤ limit, `/sell` fills highest bids ≥ limit;
  unfilled remainder RESTS and returns `{"job_id": order_id}` (0 = fully filled).
  **Escrow (resting buy granite / resting sell resource) counts toward holding tax.**
- **Mining range** = Euclidean `dx²+dy²≤1` (orthogonal only; diagonals are out of range).
- **Holding cap** = 200 + 150·(non-factory bots). Tax: every 20% over → −20 regen;
  max 400% over → −400 (regen floored at 0). Cargo + granite + escrow all count.
- **Builds** instant (Run 3); trades cost **no energy** (run during paralysis).
- **DUMP mechanic** (per teammate, not yet re-verified by us): clear all vib asks, then
  rest a huge vib bid; the next MM requote's fresh ask crosses our resting bid at OUR
  (maker) price → granite leaves for 1 vib. Escrow keeps us taxed until it fills (~1
  refresh ≤10s).

---

## Code map
- `include/core/market.h` — `Market`: thread-safe event-driven order book (`/trades`).
- `include/strategy/trade_commander.h` — `TradeCommander`: 6-phase machine, factory
  trade logic, miners via `ExecuteIntent`, escrow control. Knobs read from env.
- `include/strategy/strategy.h` — switches to `TradeCommander` when `BIGTRADER` set.
- `src/client_main.cc` — opens the 2nd `/trades` ws (gated on `BIGTRADER`), builds the
  shared `Market`, passes it to `Strategy`.
- Reused unchanged: `core/world.h`, `base_client/bot.h`, `strategy/intent/bot_intent.h`
  (the proven `ExecuteIntent` executor + intent types), `strategy/production.h` (recipe
  DAG), `core/pathing.h` (BFS/movement).
- `docs/DESIGN-bigtrader.md` — strategy rationale, phases, math, linchpins.

## Build & run
```sh
# serial build (1.8GB box OOMs on parallel -j)
cmake --build /home/user/miningbots-group4/client-template/build-dir -j1

# run against the live trainer (port 35004 = server_config_comp.json)
BIGTRADER=1 build-dir/mb-client --allow-double-specify --disable-tls \
  --player-config=config/player_config.json \
  --server-config=config/server_config_comp.json \
  --player-key=<key> --player-name=group4 2>&1 | tee /tmp/bt.log
```
- Log always at `/tmp/bt.log`. Useful greps: `bigtrader: phase`, `received trades:`,
  `bot mine`, `bigtrader: (buy|sell|craft|build)`.
- **Env knobs**: `BIGTRADER=1` (enable bigtrader brain + `/trades` ws);
  `BT_INPUT_MULTIPLE` (default 1 = buy exactly the quota; 2 = inputs for 40 RP /
  theft redundancy); `BT_TARGET_MINERS` (default 3).

## Watch-outs / known issues
- Miners range ~8-13 tiles → ~125 `kNotEnoughEnergy` deliver-moves (self-recovers via
  recharge; haulers/relocation are post-MVP).
- Cached `job_id`: set locally on `IssueJob`; cleared by `bot_updates`. Partial updates
  mean it can persist until a factory update arrives (usually refreshed by deliveries).
- DUMP `dump_posted_` latch prevents double-posting the big bid if escrow doesn't drop
  cargo granite immediately (unverified whether it does).
- Process lesson from this session: build all 6 phases before validating each → every
  layer hid the next bug. Verify one phase at a time with logging.

## Design principles (keep)
- Reuse the proven `ExecuteIntent` executor for any bot motion/mining — never hand-roll.
- All trade decisions read the **live book**; **size by quantity, not price**
  (price-time priority means a generous limit still fills at the best price — oversizing
  past liquidity is what creates escrow and the holding-tax stall).
- One shared `Market`, mutex-guarded, written by the `/trades` thread, read by strategy.
