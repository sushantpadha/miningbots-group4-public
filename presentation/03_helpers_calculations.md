# Strategy Helper Data

Rough granite-equivalent math for explaining trade/craft value. Source:
`trainers.tnkr.be:35010`, game `2812931484`, 2026-06-18. Assumed map: `60x60`.

```text
expected_one_way_distance(rarity) = min(30, 1 / (2 * sqrt(rarity)))
travel_energy_per_unit = 2 * distance * avg_move_energy / miner_cargo
1 Granite-equivalent of energy = 13.579 energy
raw_energy_per_unit = mine_energy_per_unit + transfer_energy_per_unit + travel_energy_per_unit
raw_fair_price = (raw_energy_per_unit / 13.579) * (granite_rarity / raw_rarity)
crafted_fair_price = sum(input_qty * input_fair_price) + craft_energy / 13.579
bot_fair_price = sum(component_qty * component_fair_price) + build_energy / 13.579
market delta % = (market - fair) / fair * 100
```

Key assumptions: `avg_move_energy=80`, `miner_cargo=50`,
`transfer_energy_per_unit=1.667`, `granite_rarity=0.7`. Positive market delta
means market is expensive versus this model; negative means cheap.

## Raw Fair Prices

| id | resource | rarity | expected dist | energy/unit | fair | market | market delta |
| ---: | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 0 | Granite | 0.7 | 0.598 | 13.579 | 1.00 | 1 | 0.0% |
| 1 | Vibranium | 0.2 | 1.118 | 15.244 | 3.93 | 7 | +78.2% |
| 2 | Adamantite | 0.2 | 1.118 | 25.244 | 6.51 | 11 | +69.1% |
| 3 | Unobtanium | 0.1 | 1.581 | 16.726 | 8.62 | 24 | +178.3% |
| 4 | Copper | 0.3 | 0.913 | 24.588 | 4.23 | 8 | +89.3% |
| 5 | Silicon | 0.3 | 0.913 | 44.588 | 7.66 | 16 | +108.8% |

## Intermediates And Rocket Part

| id | item | recipe | craft energy eq | fair | market | market delta |
| ---: | --- | --- | ---: | ---: | ---: | ---: |
| 6 | Steel | 6 Granite + 2 Adamantite + 10 Copper | 14.73 | 75.99 | 140 | +84.2% |
| 7 | Circuit | 3 Granite + 10 Vibranium + 10 Silicon | 14.73 | 133.64 | 160 | +19.7% |
| 8 | Composite | 5 Vibranium + 2 Steel | 22.09 | 193.72 | 180 | -7.1% |
| 9 | Reactor Core | 2 Adamantite + 4 Unobtanium + 10 Silicon | 36.82 | 160.94 | 280 | +74.0% |
| 10 | Rocket Part | 2 Steel + 1 Composite + 1 Circuit + 1 Reactor Core | 58.91 | 699.20 | 600000 | +85712.1% |

## Bot Build Fair Prices

| bot | components | component fair | build energy eq | fair |
| --- | --- | ---: | ---: | ---: |
| kFactoryBot | 400 Vibranium + 50 Adamantite | 1897.03 | 73.64 | 1970.68 |
| kMiningBot | 50 Vibranium | 196.46 | 73.64 | 270.11 |
| kAdvancedMinerBot | 10 Steel + 10 Composite | 2697.16 | 73.64 | 2770.80 |
| kHaulerBot | 6 Steel + 2 Circuit | 723.23 | 73.64 | 796.87 |
| kScoutBot | 2 Steel | 151.98 | 29.46 | 181.44 |
| kDisruptorBot | 2 Steel + 1 Circuit | 285.62 | 29.46 | 315.08 |

## Takeaways

- Raw market asks are high versus this model; speed/scarcity can still justify buying.
- Rocket Part sell price is enormous if it fills.
- Composite is the only intermediate priced slightly below model fair.
- Silicon deserves extra manual premium: only advanced miners can mine tier 2.

## Bot Architecture

Bigtrader is an event-driven trading strategy layered on the normal bot loop.
`client_main.cc` joins the game, opens `/update`, opens `/trades` when
`BIGTRADER` is set, then calls `Strategy::OnUpdate`. `Strategy` always refreshes
`World`; bigtrader mode delegates decisions to `TradeCommander` instead of the
default `Commander`.

```text
/update ws                      /trades ws
    |                               |
    v                               v
client_main.cc                 Market::Ingest
    |                               |
    v                               |
Strategy::OnUpdate(update, bots) <--+
    |
    +--> World::Ingest(update)
    |
    +--> BIGTRADER ? TradeCommander::Tick : Commander::Tick
                         |
                         v
                  Bot HTTP actions
                  mine/build/craft/buy/sell
```

`client_main.cc` owns process setup: parse config, choose game, load map config,
load trade config, join player, subscribe websockets, and maintain the live
`Bot` actor list. It also has a short stall watchdog; trade phases can produce
no normal bot jobs, so reconnects force fresh snapshots.

`Strategy` is the switchboard. It owns `World`, the default `Commander`, and an
optional `TradeCommander`. `BIGTRADER` creates the trade commander; otherwise
the baseline supply-chain commander runs.

```text
Strategy
  World           = server facts
  Commander       = normal rocket-chain bot
  TradeCommander  = bigtrader phase machine, only if BIGTRADER
  Market*         = live order book from /trades
```

`World` is authoritative for holdings and bot state: factory cargo, bot
positions/jobs, known resources, terrain, blocked cells, enemies, and quota.
Market fills are trusted only after they appear in `/update` cargo.

`Market` is the live order book. The `/trades` websocket sends `order_add` and
`order_remove`; `Market` stores resting orders by id and exposes best bid/ask
plus fillable quantities. It is mutex-guarded because `/trades` and `/update`
run on different callback threads.

```text
/trades event
    |
    +--> order_add    -> Market.orders[id] = order
    +--> order_remove -> erase order
    +--> strategy reads BestAsk / BestBid / fillable qty
```

`TradeCommander` is the bigtrader brain. It wins by mining early tier-1 raws,
using those raws and Granite to buy inputs for one Rocket Part, selling that
Rocket Part, buying the final input kit, dumping excess Granite, then crafting
the win.

```text
Ramp -> FirstRp -> Sell -> BuyInputs -> Dump -> Final
  |        |        |         |          |        |
  mine     buy      sell RP   buy kit    clear    craft
  raws     inputs   for 600k  inputs     granite  win
```

Factory behavior is phase-specific. Ramp builds miners. FirstRp sells mined raws
for Granite and buys missing intermediates only when live asks can fill. Sell
sells the first Rocket Part into a live bid. BuyInputs batches the full kit.
Dump clears asks and rests a huge bid so the market maker crosses it. Final
builds cap scouts if safe and crafts Rocket Parts.

Miners stay simple. TradeCommander reuses the proven `Intent` executor for
move, mine, deliver, and scout. Its miner picker targets reachable tier-1 raws,
prefers Granite, avoids duplicate claimed tiles, delivers when full, and scouts
when nothing useful is known.

```text
mining bot idle
    |
    +--> cargo full      -> deliver to factory
    +--> reachable raw   -> move/mine tier-1 tile
    +--> cargo nonempty  -> deliver
    +--> no raw known    -> scout
```

`Intent` is the action boundary. It sends one HTTP action, records the real job
id, handles energy waiting, and learns blocked paths from rejected moves. This
keeps market logic in `TradeCommander` and bot mechanics in one executor.
