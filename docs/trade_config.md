# Live Trade Config Snapshot

Created: 2026-06-18 06:24:23 UTC.

Source: `GET http://trainers.tnkr.be:35004/trade_config`.

Current game list at pull time: `GET http://trainers.tnkr.be:35004/games` returned game `3194926758` as `kOpen`.

Regenerate when server restarts or market balance changes. Trust live `/trade_config` over this snapshot. Pair with [game.md](game.md) for trading rules and [map_config.md](map_config.md) for resource ids.

## Market Maker

- Starts after: 30000000 us.
- Refresh interval: 10000000 us.
- Tiers: 5.
- Tier base quantity: 10.
- Tier quantity step: 10.
- Spread: 2 granite/unit.
- Tier price step: 1 granite/unit.
- Drift factor: 0.05.
- Price clamp fields: min 1, max 100. The server also lists seed prices below.

## Seed Prices

Prices are granite per unit. Granite (`id=0`) is currency and is not tradable.

| id | resource | seed price |
| --- | --- | ---: |
| 1 | Vibranium | 7 |
| 2 | Adamantite | 9 |
| 3 | Unobtanium | 12 |
| 4 | Copper | 6 |
| 5 | Silicon | 12 |
| 6 | Steel | 140 |
| 7 | Circuit | 160 |
| 8 | Composite | 180 |
| 9 | Reactor Core | 280 |
| 10 | Rocket Part | 600000 |

## Holding Tax

- Base holding cap: 200.
- Extra cap per non-factory bot: 150.
- Tax step: every 20% over cap.
- Energy regen reduction per step: 20.
- Max over-cap percentage: 400%.

Holdings include all team cargo, including granite, plus escrowed resources in resting orders. Factory bots do not increase the cap.

## Raw JSON

```json
{"market_maker_start_delay":30000000,"market_refresh_interval":10000000,"market_tiers":5,"market_tier_base_qty":10,"market_tier_qty_step":10,"market_spread":2,"market_tier_price_step":1,"market_price_drift_factor":0.05,"market_price_min":1,"market_price_max":100,"market_initial_prices":[{"id":1,"price":7},{"id":2,"price":9},{"id":3,"price":12},{"id":4,"price":6},{"id":5,"price":12},{"id":6,"price":140},{"id":7,"price":160},{"id":8,"price":180},{"id":9,"price":280},{"id":10,"price":600000}],"market_holding_cap_base":200,"market_holding_cap_per_bot":150,"market_tax_step_pct":20,"market_tax_energy_per_step":20,"market_tax_max_pct":400}
```
