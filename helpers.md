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

The bot is an event-driven controller. `client_main.cc` joins a game, opens the
player websocket, turns every server update into local `Bot` actors, then calls
`Strategy::OnUpdate`. Strategy keeps the learned world state and asks Commander
to decide one small action per idle bot.

```text
server websocket
      |
      v
client_main.cc
      |
      v
Strategy::OnUpdate(update, bots)
      |
      +--> World::Ingest(update)
      |
      +--> Commander::Tick(world, bots)
                 |
                 +--> PickGoal(...)
                 +--> ExecuteIntent(...)
                          |
                          v
                    Bot HTTP action
                    move/scan/mine/transfer/build
```

`client_main.cc` owns process setup: parse config, choose game, load map config,
join player, subscribe websocket, and maintain the live `Bot` actor list. It
does not choose strategy; it only feeds updates into Strategy.

`Strategy` is the thin orchestrator. It has two fields: `World` and `Commander`.
On each update it refreshes world state, runs commander once, and logs a compact
snapshot.

```text
Strategy
  World      = facts learned from server
  Commander  = decisions and per-bot control state
```

`World` is source of truth. It stores our bots, visible enemy bots, factory
cargo, resource tiles, known terrain, blocked cells, job updates, and quota
remaining. It does no planning.

`Commander` owns decisions. It computes mode (`Survey`, `Snowball`, `Harvest`),
keeps reservations for mines/scans, skips busy bots, executes current intents,
and assigns new intents to idle bots.

```text
busy bot -> leave alone
idle bot -> keep intent if waiting
idle bot with done/no intent -> PickGoal -> ExecuteIntent
```

`Intent` is the per-bot task. Examples: scout, move to mine, mine, deliver, build.
The executor sends at most one HTTP action, records the returned job id, and
returns `Issued`, `Waiting`, or `Done`.

```text
IntentScouting      -> move until scan range -> scan
IntentMovingToMine  -> path to approach tile
IntentMining        -> mine tile once
IntentDelivering    -> move adjacent -> transfer
IntentBuildingBot   -> build miner when affordable
```

`Pathing` is shared support. Commander uses BFS from bot/factory positions to
pick reachable goals. Intent execution marks blocked cells when the server
rejects a move, so later paths learn from failures.
