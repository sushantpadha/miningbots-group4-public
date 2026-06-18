# bigtrader — trade-arbitrage win strategy

Branch `bigtrader`. Goal: win (20 Rocket Parts in one factory) under ~2 min by
**arbitraging the market maker** instead of mining the whole rocket chain.

Read with [game.md](game.md), [map_config.md](map_config.md),
[trade_config.md](trade_config.md). All numbers below are illustrative — strat
code reads live `/map_config` + `/trade_config`, never hardcodes.

## The arbitrage

One Rocket Part's crafted inputs cost **~900 granite** at seed prices
(2 Steel 280 + Composite 180 + Circuit 160 + Reactor Core 280). The MM is
**two-sided** on Rocket Part (`id=10`) with a seed fair price of **600000** and
a live best bid observed around **545455**.

So: craft 1 RP for ~900 granite of bought inputs → sell it for ~545k granite →
rebuy inputs for **40** RP (40 × 900 = 36k) with granite to spare. ~600× leverage.
The leftover granite is then *dumped* (it kills energy regen via holding tax)
and the 40-RP inputs are crafted to 20-in-one-factory for the win.

This is exactly the lever `docs/run3-market-mock.md` flagged as unverified
("buy the Vibranium for the factory builds too, if the market has liquidity").
Those mock findings are **stale**; bigtrader supersedes them.

## Linchpins (confirmed)

- **Trades cost no energy.** `/buy /sell /cancel` are not in the energy table
  (only move/mine/build/craft/scan/transfer/explode are). So the whole
  sell→buy→dump sequence runs during full holding-tax paralysis (regen 0).
- **MM is two-sided on Rocket Part.** We can actually cash out a crafted RP.
- **Dump = clear-then-rest (no timing window).**
  1. `/buy` all of MM's resting Vibranium asks (take them out). Book now has no
     Vib asks.
  2. Rest a big bid: buy 1 Vib @ ~all-remaining-granite. Nothing crosses it →
     it rests; we are the maker.
  3. Next MM refresh posts fresh Vib asks (~7) that cross our bid → fills at
     **our** (maker) price → the granite leaves for 1 Vib. Regen restored.
- **Escrowed granite counts toward holding tax.** So we stay paralysed from the
  moment we rest the dump bid until it fills (~1 refresh ≤ 10 s). Unavoidable,
  accepted.
- **Holding tax is capped at +400% over cap** → max −400 energy regen, but regen
  is only 200, so it floors at 0. 600k granite blows past 400% no matter how
  many bots exist → the 600k window is **un-relievable** (and brief). Extra bots
  only help the *stage-1* pile and the *final* 650-resource hold.
- **Silicon dodge:** buying Circuit + Reactor Core means we never mine tier-2
  Silicon → **no advanced miner**.

## Holding-cap math

Cap = `market_holding_cap_base + per_bot × (#non-factory bots)` = 200 + 150·n.
Factory bots do not raise the cap. Final hold ≈ 200 (inputs for 40 RP) + spare;
n = 3 → cap 650 → zero tax during the final stretch. Stage 1's pre-first-RP pile
(~900 granite + raw) exceeds the 200 base, so the 3 build-early bots relieve that
too. (The 600k window is the only one bots can't touch.)

## Phases (state machine; one factory = the assembler)

| P | name | enter when | actions |
|---|------|-----------|---------|
| 0 | RAMP | t=0, market shut (<30 s) | Reuse existing `Commander` mining/routing/assignment. Scan near factory; 2 start miners → nearest granite/vib/copper/adamantite. Factory builds **3 mining bots** (50 Vib ea) → cap 650 + parallel mining. Accumulate granite + raw. |
| 1 | FIRST_RP | first `/buy` succeeds (market open) | **Adaptive**: (A) granite ≥ ~900 → buy all 5 inputs, craft RP (recipe 4, 2 s). (B) enough mined adamantite/copper/vib → craft Steel×2 + Composite from raw, buy only Circuit + Reactor (~440 g), craft RP. Pick cheaper-by-time given cargo at 30 s. |
| 2 | SELL | hold ≥ 1 RP | `/sell` 1 RP, limit ~400k (blind; fills best bid ~545k). Hold → ~545k granite → paralysis. |
| 3 | BUY_INPUTS | granite in hand | buy 40-RP inputs (80 Steel, 40 Composite, 40 Circuit, 40 Reactor — each < 150/refresh tier cap). Buy Vib for 2nd factory (150–300, knob; keep some mined Vib). High limit = guaranteed fill. |
| 4 | DUMP | inputs bought | clear-then-rest (above) → granite → ~0 → regen restored. |
| 5 | RELOCATE+BUILD2 | regen back | move both factories to a remote safe tile (adjacent pair, for RP transfer); build 2nd factory (400 Vib + 50 Adam). |
| 6 | FINAL | inputs split across 2 factories | both craft RP (recipe 4) in parallel; 2nd factory `Transfer`s finished RP → assembler (adjacent, 60/interval = 1 shot). Assembler hits **20** → win. 40-RP inputs = theft redundancy. |

Deferred: scout-alert relocate vs approaching disruptors (scope = "later").

## Win/energy checkpoints

- Win = 20 RP in **one** factory; cargo not pooled → 2nd factory must `Transfer`
  its finals to the assembler.
- Final craft is the ceiling: 20 RP × 2 s serial = 40 s on one factory; 2
  factories halve it. Energy: 20×800 = 16000 e; ~312 e/s per factory regen, 2
  factories ≈ 624 e/s → energy-bound ~26 s. Final stretch ≈ 40–50 s.

## Code structure

- `include/strategy/trade_commander.h` — the phase machine (new). Reuses `World`,
  `Bot::{Mine,Move,Craft,BuildBot,Buy,Sell,CancelOrder,Transfer,Scan}`, the
  `production.h` recipe DAG, and `Commander` for the RAMP mining.
- `include/core/market.h` — Market state from `/trades` (best bid/ask per
  resource, refresh detection, our resting order ids + escrow).
- `/trades` websocket — 2nd `Connection` in `client_main.cc`, subscribe
  `{"game_id": <id>}`, route to Market. Tolerant `nlohmann` parse (schema
  confirmed against a live sample; logs raw until then).
- `include/strategy/strategy.h` — branch to `TradeCommander` when env
  `BIGTRADER=1`, else the existing `Commander`. Existing brain untouched.

## Open / to confirm on a trainer run

- **`/trades` message schema** — field names for bids/asks/fills/refresh.
  Captured by raw-logging the ws on the next run, then the parser is finalized.
- Whether `/buy` of 0 available qty (market shut < 30 s) errors cleanly so
  FIRST_RP can poll for "market open".
- 2nd-factory Vib split: how much to mine vs buy (150 / 300) — tune by run.
