# bigtrader — session handoff (2026-06-18): the int16 holding ceiling

Pairs with [HANDOFF-bigtrader.md](HANDOFF-bigtrader.md) and
[DESIGN-bigtrader.md](DESIGN-bigtrader.md). Branch `bigtrader`, all WIP uncommitted.
This doc records where the *second* session ended: FIRST_RP is unblocked and we
reach the RP sale, but the run freezes right after — root-caused to a 16-bit
holding cap on the server, which forces a rethink of the windfall premise.

---

## What got fixed this session (works in trainer logs)

1. **`/trade_config` parse bug.** `client_main.cc` loaded it with raw
   `glz::read_json`, which errors on the server's unknown `market_price_ratio`
   key → parse silently failed → `trade_config` kept its struct defaults
   (`market_price_max=100`). That clamped `BuyLimit` below every live ask, so the
   factory could sell raws but never buy inputs (the FIRST_RP stall). Fixed to use
   the tolerant `ReadJson<>` helper (`error_on_unknown_keys=false`) like every
   other config; now logs `(max=...)`.
2. **FIRST_RP dead-end.** `FactoryFirstRp` rewritten to loop ALL missing inputs,
   pick the cheapest with a live `FillableBuyQty>0`, else sell a raw, else wait —
   plus a rate-limited `Trace()`. Confirmed in log: buys inputs, crafts the RP,
   advances FIRST_RP → SELL, sells the Rocket Part. The `/sell` request fired
   correctly (`resource_id:10, quantity:1, limit_price:436364`) and filled.

## Where it breaks: the run freezes immediately after the RP sale

Confirmed from `/tmp/bt.log`:

- Pre-sale factory cargo: `{granite(0):33, RP(10):1}`. RP best bid 545455.
- Post-sale factory cargo: `{granite(0):32767}`, RP gone.
- After that, **zero `bigtrader:` ticks**. The `/update` ws goes silent; the stall
  watchdog (`client_main.cc:513`) fires every ~12 s — reconnect, one tick, idle,
  repeat — for the rest of the log. Bot fully frozen, never wins.

## Root cause: holdings are 16-bit, server-side

- `core/base_types.h:28` → `using Kilogram = int16_t` (max 32767). This **mirrors
  the server's own field width** — it is not a client parse bug.
- The raw server ws text (logged pre-parse at `client_main.cc:321`) literally
  contains `"amount":32767`. **No `amount` field anywhere in the whole log ever
  exceeds 32767.** Granite jumps `33 → 32767` on the sale and never shows 545455.
- Selling 1 RP should credit ~545455 granite (`33 + 545455 = 545488`); the server
  forces that into int16. We received `+32767` (saturated) over the ws; the
  **frontend showed `-32k`** (the value overflowed the other way). Either way,
  **any holding > 32767 is corrupted** — sign undefined. ~512k granite vanishes.

### The freeze chain (why one bad number stops everything)

1. `AdvancePhase` leaves SELL → BUY_INPUTS only when `granite >= kWindfallThreshold`
   (`= 100000`, `trade_commander.h:746`). Granite can never exceed 32767 →
   **phase is pinned in SELL forever.**
2. In SELL, `FactorySell` acts only if `FactoryHolding(rp) >= 1`; the RP is already
   sold (rp=0) → factory issues nothing.
3. `DriveMiners` runs only in Ramp/FirstRp (`Tick`, lines ~83-84) → in SELL the
   miners aren't driven either. All bots idle, all `job_id=0`.
4. Zero actions issued → server has nothing to push → ws goes quiet → stall
   watchdog reconnect loop.

---

## The reframe (this is the important part)

**We never needed the 545k windfall.** Win = 20 RP in one factory. The granite cost
of a full 20-RP input kit (40 Steel + 20 Composite + 20 Circuit + 20 Reactor),
sweeping the MM ask tiers, is **~21,000 granite** — comfortably under the 32767
ceiling. One RP sale already yields enough granite (the capped 32767) to buy the
entire win kit, *if* that granite is spendable.

So the design's `kWindfallThreshold=100000`, "buy inputs for 40 RP", and the
"dump 600k granite" were all built on a number the protocol cannot represent. The
*reachable* 32767 is sufficient. The strategy needs to be rebuilt around the 32767
ceiling, not the 545k fantasy.

## The trading mechanic we are designing around

**On the real server, a crossing trade always fills at the MAKER's (resting
order's) price.** (Do NOT trust `mock_server.py` on this — its matcher fills at the
NPC-ask price and refunds the excess escrow, which is wrong vs the real server. The
mock is also pure-Python ints, so it does NOT reproduce the int16 cap either. Use
the mock for message *shapes* only, not for fill-price or holding semantics.)

The intended acquisition plan (maker-cross, per the team):

1. Clear the MM asks for resource X (take them off the book).
2. Rest our own buy order for X at a price set from remaining granite — with no
   asks left it rests, so we are the **maker**.
3. The next MM refresh posts fresh X asks that cross our resting bid → the trade
   executes at **our maker price** → we end holding X.

This is the same clear-then-rest shape as the DUMP, repurposed to acquire the
inputs we need. Trades cost no energy, so this runs during holding-tax paralysis.

---

## Open questions / next steps (priority order)

1. **Is the post-sale granite actually spendable?** The ws reported `+32767` but the
   frontend showed `-32k`. The frozen run never attempted a buy, so we don't know
   whether the authoritative holding is usable (+32767) or wrapped negative
   (unusable). **Settle this first** — everything downstream depends on it.
2. **Drop the impossible gate.** `kWindfallThreshold=100000` can never trip. Rework
   `AdvancePhase` to leave SELL once the sale has landed (rp went 1→0 and granite
   jumped), using the reachable ~32767, not 100000.
3. **Keep bots alive in every phase.** SELL/BUY/DUMP currently drive neither the
   factory (once rp=0) nor the miners → no actions → stall-watchdog reconnect loop.
   The factory must always have a next action, or the game loop dies.
4. **Quantity vs escrow under the maker-cross.** A resting buy escrows
   `quantity × price`. With price set to ~all remaining granite, escrow caps the
   affordable quantity — work out how to acquire the *bulk* input kit (40 Steel,
   etc.) across the maker-cross / multiple refreshes without the escrow wall, and
   re-verify on a live run.
5. **Energy is the real ceiling, not granite.** Holding ~21k of inputs is still
   ~30× the holding cap (~650 with 3 bots) → max holding tax → **regen floored at
   0**. 20 crafts need ~16k energy; the factory has ~800 and won't regenerate while
   overloaded. Throughput is governed by the tax-paralysis window — design the
   buy → craft → (partial dump to restore regen) sequence around this.

## Build & run (unchanged)

```sh
cmake --build build-dir -j1          # serial; parallel -j OOMs the box
BIGTRADER=1 build-dir/mb-client --allow-double-specify --disable-tls \
  --player-config=config/player_config.json \
  --server-config=config/server_config_comp.json \
  --player-key=<key> --player-name=group4 2>&1 | tee /tmp/bt.log
```
Useful greps: `bigtrader: (phase|FIRST_RP)`, `stall watchdog`, `"amount":` (to spot
the 32767 cap), `sell rocket part`.
