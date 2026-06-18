# Run-3 Market: local server + strategy findings

The real competition server's **market** (Run 3) is undocumented in `apiary.md`
— only the *config field names* exist (`include/json/trade_config.h`). In live
Run-3 games the market never filled our orders and **any trade froze the bot**.
So we (a) rebuilt a faithful local server that DOES implement the market, to
test market-exploit strategies offline, and (b) hardened the client so a dead
market can't freeze us on Friday.

## The mock server — `mock_server.py`

A full Run-2 + Run-3 emulator (`aiohttp`). Implements every documented endpoint
plus the market. Run it:

```sh
/tmp/mbenv/bin/python mock_server.py [port] [seed] [density]
# env knobs:
#   MOCK_TIME_SCALE=4   run 4x faster wall-clock; TICK COUNT (k20) is preserved
#   MOCK_TAX=0          disable the holding tax
#   MOCK_TAX_BASIS=granite   tax only granite held (default: total cargo)
#   MOCK_MM=0           no NPC market maker (nothing to cross)
#   MOCK_MIN_PLAYERS=3  for the 3-client arena (default 1 = solo)
```

Harnesses: `tools/run1.sh <label> [port] [timeout]` runs one solo client
(kills strays, restarts the game, prints wintime). `tools/solo.sh` is the
all-in-one (boots its own mock).

### What it models
- Full chain: raws → Steel/Circuit/Composite/Reactor Core → **Rocket Part**
  (`craft_recipes` verbatim from `apiary.md`), win = 20 Rocket Parts.
- Tier-2 mining gate (Silicon → advanced miner only), cargo caps, per-variant
  build costs/energy/time, energy recharge, Bresenham movement with blocked
  tiles, scan reveal, transfer, build, **craft**, explode.
- **Market**: `/trade_config`, `/buy`, `/sell`, `/cancel_order`. Granite (id 0)
  is money. An NPC market-maker posts a tiered ask/bid ladder around a drifting
  fair price (`market_tiers`/`market_spread`/`market_tier_*`); buys cross the
  ladder cheapest-first and lift the price (`market_price_drift_factor`), sells
  drop it. Unfilled remainder rests as a client order with escrow; `/cancel_order`
  refunds it. Resting orders re-match each `market_refresh_interval`.
- **Holding tax**: each refresh, a factory holding over its cap
  (`market_holding_cap_base + per_bot*nbots`) pays an ENERGY tax scaling with how
  far over cap it sits (`market_tax_step_pct` steps × `market_tax_energy_per_step`,
  capped at `market_tax_max_pct`). Win = Rocket Parts summed across the player's
  factory bots (so splitting holdings can dodge the tax).

### ⚠️ Caveat
The market *mechanics* are a best-effort reconstruction from the config field
names + the client's own `MaybeTrade` expectations. The real server may differ.
**Anything that wins here only by abusing a guessed constant is NOT trustworthy
for Friday.** The mock is for finding *directional* effects and for regression,
not for tuning to a magic number.

## Findings (seed 42, MOCK_TIME_SCALE=4; metric = k20 ticks, lower better)

| strategy | result | k1 (1st rocket) | k20 (win) | note |
|---|---|---|---|---|
| **baseline (no trade)** | win | 662 | **1280** | best win-time |
| MB_TRADE (buy scarce raws) | win | 552 | 1401 | slightly worse |
| MB_MARKET_PUMP (buy all 4 rocket inputs) | win | **389** | 1410 | ~40% faster RAMP, same win |
| MB_MARKET_PUMP + MB_TRADE | win | 629 | 1657 | worse |
| MB_MARKET_PUMP + 2 colocated factories | stall@2 | — | — | refineries starve |
| MB_BUY_SILICON (skip adv miner) | stall@9 | 387 | — | market can't sustain Si |

**Conclusion:** on a faithful *single*-assembler model the market does NOT beat
the no-trade baseline on win-time — it only speeds the early ramp (`k1`). The
ceiling is the **serial final Rocket-Part craft** (2,000,000 us each, one job at
a time on the assembler): 20 of them dominate, and buying inputs can't shorten
them. `MB_MARKET_PUMP` already buys ALL FOUR rocket inputs (Steel, Composite,
Circuit, Reactor Core — it loops the whole rocket recipe), so "buy everything but
the final craft" is already what pump does.

## Parallel-assembly exploit (`MB_PARALLEL_ASM`) — built, flag-gated, NEGATIVE

The serial final craft is the ceiling, so the obvious exploit is to spread it
across N extra factories, each buying its own rocket inputs (granite → market)
and crafting Rocket Parts in parallel; finished finals ship to the assembler.
Built and flag-gated (`MB_PARALLEL_ASM=1`, `MB_PARALLEL_FACTORIES=N`); refineries
buy from their own cargo (`MaybeTradeCargo`) and craft finals. Two funding
models tried (refineries stationed out near miners; refineries co-located with
balance-fed granite).

**Result: does NOT win.** Mid-game ramp is genuinely faster (k10 949–963 vs
baseline 989), but every config stalls at **16–18 rockets** and never closes.
Root cause: each extra factory costs **400 Vibranium** to build (800–1200 for
2–3), and Vibranium is also a Composite input — building the factories starves
the very chain they're meant to accelerate. This is the same "extra factories
tank the run" seen in no-trade play (`docs/strategy-exp4-second-factory.md`),
and buying inputs doesn't recover the build cost. Kept in the tree as a
documented experiment; **off by default**. To make it viable you'd need to BUY
the Vibranium for the factory builds too and prove the market has that liquidity
— unverified, so not pursued for Friday.

## Friday hardening (shipped, not flag-gated)

Two layers, both validated on the mock with a deliberately hanging `/buy`
(`MOCK_BUY_HANG=1`):

1. **HTTP timeout** — `/buy /sell /cancel_order /trade_config` use a hard
   `cpr::Timeout` (1.5–2 s). They run on the websocket callback thread; a Run-3
   endpoint that hangs/404s would otherwise block it forever — the "any trade
   freezes the bot" we saw live. *Timeout alone is NOT enough*: the strategy
   re-issues a buy every tick (the raw never fills), so each tick burns 1.5 s on
   a failing trade → still an effective freeze (validated: peak 0).
2. **Circuit breaker** (`include/base_client/trade_breaker.h`) — after 3
   consecutive failed trades the breaker trips: the HTTP layer fails buys/sells
   instantly and `MaybeTrade` stops generating any trade, so the bot reverts
   cleanly to mining/crafting. **Validated:** `MB_TRADE=1` vs a hanging market
   now WINS at k20=1298 (≈ baseline 1280; the gap is just the 3 probe buys),
   versus peak=0/frozen without it.

Net: trading is now SAFE to flip on Friday — if the market is alive we trade; if
it's dead we lose ~3 ticks discovering that and then run as the no-trade bot.

## Recommendation
- **Default = no-trade** (`comp.sh`): proven fastest and robust.
- Trading flags are safe to flip on Friday IF the market proves live (watch the
  factory's granite actually convert to bought goods in the logs).
