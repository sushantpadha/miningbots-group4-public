# Strategy Helper Data

Helper math for explaining trade/craft value. This is rough granite-equivalent
math, not simulator truth.

Source checked: `trainers.tnkr.be:35010`, game `2812931484`, on 2026-06-18.
Assumed presentation map: `60x60`.

## Energy Exchange Rate

Old quick model used:

```text
1 Granite-equivalent = 10 energy
```

Updated model includes expected travel on a `60x60` map and one transfer into the
factory:

```text
expected_one_way_distance(rarity) = min(30, 1 / (2 * sqrt(rarity)))
travel_energy_per_unit = 2 * distance * avg_move_energy / miner_cargo

Granite distance = 1 / (2 * sqrt(0.7)) = 0.598
Granite travel energy/unit = 2 * 0.598 * 80 / 50 = 1.913
Granite transfer energy/unit = 100 / 60 = 1.667
Granite mine energy/unit = 200 / 20 = 10

1 Granite-equivalent of energy = 10 + 1.913 + 1.667 = 13.579 energy
```

Assumptions:

```text
avg_move_energy = 80
miner_cargo = 50
transfer_energy_per_unit = 100 / 60 = 1.667
granite_energy_per_unit = 13.579
granite_rarity = 0.7
```

## Fair Price Model

Granite is the unit of value. Raw fair prices are not copied from market prices;
they are estimated from rarity and energy.

```text
raw_energy_per_unit = mine_energy_per_unit + transfer_energy_per_unit + travel_energy_per_unit
raw_fair_price = (raw_energy_per_unit / 13.579) * (granite_rarity / raw_rarity)
```

Crafted fair price:

```text
crafted_fair_price = sum(input_qty * input_fair_price) + craft_energy / 13.579
```

Bot fair price:

```text
bot_fair_price = sum(component_qty * component_fair_price) + build_energy / 13.579
```

Market delta:

```text
market delta % = (market - fair) / fair * 100
```

Positive delta means market is expensive versus this model. Negative means market
is cheap.

## Raw Fair Prices

| id | resource | rarity | expected dist | energy/unit | fair | market | market delta |
| ---: | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 0 | Granite | 0.7 | 0.598 | 13.579 | 1.00 | 1 | 0.0% |
| 1 | Vibranium | 0.2 | 1.118 | 15.244 | 3.93 | 7 | +78.2% |
| 2 | Adamantite | 0.2 | 1.118 | 25.244 | 6.51 | 11 | +69.1% |
| 3 | Unobtanium | 0.1 | 1.581 | 16.726 | 8.62 | 24 | +178.3% |
| 4 | Copper | 0.3 | 0.913 | 24.588 | 4.23 | 8 | +89.3% |
| 5 | Silicon | 0.3 | 0.913 | 44.588 | 7.66 | 16 | +108.8% |

Read: market prices value rare/slow raws above this simple energy+rarity model,
especially Unobtanium and Silicon.

## Intermediates And Rocket Part

| id | item | recipe | craft energy eq | fair | market | market delta |
| ---: | --- | --- | ---: | ---: | ---: | ---: |
| 6 | Steel | 6 Granite + 2 Adamantite + 10 Copper | 14.73 | 75.99 | 140 | +84.2% |
| 7 | Circuit | 3 Granite + 10 Vibranium + 10 Silicon | 14.73 | 133.64 | 160 | +19.7% |
| 8 | Composite | 5 Vibranium + 2 Steel | 22.09 | 193.72 | 180 | -7.1% |
| 9 | Reactor Core | 2 Adamantite + 4 Unobtanium + 10 Silicon | 36.82 | 160.94 | 280 | +74.0% |
| 10 | Rocket Part | 2 Steel + 1 Composite + 1 Circuit + 1 Reactor Core | 58.91 | 699.20 | 600000 | +85712.1% |

Read: Composite is slightly cheap on market in this model. Rocket Part market
price is absurdly high versus production fair value.

## Bot Build Fair Prices

No market price exists for bots; this is internal opportunity cost.

| bot | components | component fair | build energy eq | fair |
| --- | --- | ---: | ---: | ---: |
| kFactoryBot | 400 Vibranium + 50 Adamantite | 1897.03 | 73.64 | 1970.68 |
| kMiningBot | 50 Vibranium | 196.46 | 73.64 | 270.11 |
| kAdvancedMinerBot | 10 Steel + 10 Composite | 2697.16 | 73.64 | 2770.80 |
| kHaulerBot | 6 Steel + 2 Circuit | 723.23 | 73.64 | 796.87 |
| kScoutBot | 2 Steel | 151.98 | 29.46 | 181.44 |
| kDisruptorBot | 2 Steel + 1 Circuit | 285.62 | 29.46 | 315.08 |

## Takeaways

- Raw market asks are high versus this model, but they may still be worth paying
  because time and scarcity are under-modeled.
- Selling Rocket Parts is huge value if it fills.
- Buying Composite is plausible; buying Steel/Reactor/Unobtanium looks expensive
  unless speed matters more than granite.
- Silicon deserves extra manual premium: only advanced miners can mine tier 2.
