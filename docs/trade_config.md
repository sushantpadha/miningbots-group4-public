# Live Trade Config Snapshot

Created: 2026-06-18 08:00:17 UTC.

Source: `GET http://trainers.tnkr.be:35004/trade_config`.

Current game list at pull time: `GET http://trainers.tnkr.be:35004/games` returned game `4219588661` as `kOpen` with 0 players.

This snapshot is the current authoritative handoff data. Regenerate when server restarts or market balance changes. Trust live `/trade_config` over this snapshot. Pair with [game.md](game.md) for trading rules and [map_config.md](map_config.md) for resource ids.

## Market Maker

- Starts after: 30000000 us.
- Refresh interval: 10000000 us.
- Tiers: 5.
- Tier base quantity: 10.
- Tier quantity step: 10.
- Spread: 2 granite/unit.
- Tier price ratio: 1.1.
- Drift factor: 0.05.
- Price clamp: min 1, max 1000000.

## Seed Prices

Prices are granite per unit. Granite (`id=0`) is currency and is not tradable.

| id | resource | seed price |
| --- | --- | ---: |
| 1 | Vibranium | 7 |
| 2 | Adamantite | 11 |
| 3 | Unobtanium | 24 |
| 4 | Copper | 8 |
| 5 | Silicon | 16 |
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

## Trades Websocket

`/trades` publishes public market snapshots and market events. In the current server behavior, events are published when orders are created, cancelled, and filled. Create/cancel events identify the public order, not the owning team. Use `/update` bot cargo as the authority for your own holdings.

## Raw JSON

```json
{"market_maker_start_delay":30000000,"market_refresh_interval":10000000,"market_tiers":5,"market_tier_base_qty":10,"market_tier_qty_step":10,"market_spread":2,"market_price_ratio":1.1,"market_price_drift_factor":0.05,"market_price_min":1,"market_price_max":1000000,"market_initial_prices":[{"id":1,"price":7},{"id":2,"price":11},{"id":3,"price":24},{"id":4,"price":8},{"id":5,"price":16},{"id":6,"price":140},{"id":7,"price":160},{"id":8,"price":180},{"id":9,"price":280},{"id":10,"price":600000}],"market_holding_cap_base":200,"market_holding_cap_per_bot":150,"market_tax_step_pct":20,"market_tax_energy_per_step":20,"market_tax_max_pct":400}
```
