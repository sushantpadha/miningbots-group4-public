# Live Map Config Snapshot

Created: 2026-06-18 08:00:17 UTC.

Source: `GET http://trainers.tnkr.be:35004/map_config?game_id=4219588661`.

Cred check: `client-template/config/server_config.json` points `35024`, but that port refused connection. `client-template/config/server_config_comp.json` points `35004`, live. No player key needed for `/map_config`.

This snapshot is the current authoritative handoff data. Regenerate when server restarts or config changes. Trust live `/map_config` over this snapshot. Pair with [game.md](game.md) for rules/strategy semantics and [trade_config.md](trade_config.md) for market values.

## Game

- Map: 100 x 100.
- Starts with: 1 player.
- Max players: 16.
- Max bots/player: 200.
- Tick: 32 ms (`tick_interval=32`).
- Win: factory holds 20 Rocket Part (`id=10`). Not pooled.

## Energy

- Max bot energy: 1000.
- Recharge: 200 every 640000 us.
- Scan: 400 energy, 64000 us, radius 2, max distance 10.
- Mine max distance: 1.
- Transfer: 60 amount every 128000 us, 100 energy/interval, max distance 1.
- Build bot: 1000 energy, `action_buildbot_interval=1024000`; variant build times are 0, so Run 3 builds are instant.
- Explode: 32000 us, min energy 200, 300 energy/radius.

## Terrain

| id | name | move us | move energy |
| --- | --- | ---: | ---: |
| 0 | Grasslands | 200000 | 40 |
| 1 | Hills | 200000 | 80 |
| 2 | Mountains | 200000 | 120 |

## Resources

| id | name | mine us | energy | amount | rarity | tier |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| 0 | Granite | 400000 | 200 | 20 | 0.7 | 1 |
| 1 | Vibranium | 400000 | 200 | 20 | 0.2 | 1 |
| 2 | Adamantite | 800000 | 400 | 20 | 0.2 | 1 |
| 3 | Unobtanium | 400000 | 200 | 20 | 0.1 | 1 |
| 4 | Copper | 400000 | 200 | 10 | 0.3 | 1 |
| 5 | Silicon | 800000 | 400 | 10 | 0.3 | 2 |
| 6 | Steel | 0 | 0 | 0 | 0 | 1 |
| 7 | Circuit | 0 | 0 | 0 | 0 | 1 |
| 8 | Composite | 0 | 0 | 0 | 0 | 1 |
| 9 | Reactor Core | 0 | 0 | 0 | 0 | 1 |
| 10 | Rocket Part | 0 | 0 | 0 | 0 | 1 |

Silicon bottleneck: only `kAdvancedMinerBot` mines tier 2.

## Craft

| id | output | inputs | energy | time us |
| --- | --- | --- | ---: | ---: |
| 0 | Steel | 6 Granite + 2 Adamantite + 10 Copper | 200 | 200000 |
| 1 | Circuit | 3 Granite + 10 Vibranium + 10 Silicon | 200 | 400000 |
| 2 | Composite | 5 Vibranium + 2 Steel | 300 | 200000 |
| 3 | Reactor Core | 2 Adamantite + 4 Unobtanium + 10 Silicon | 500 | 1200000 |
| 4 | Rocket Part | 2 Steel + 1 Composite + 1 Circuit + 1 Reactor Core | 800 | 2000000 |

Raw per Rocket Part: 27 Granite, 15 Vibranium, 10 Adamantite, 4 Unobtanium, 40 Copper, 20 Silicon.

Raw for win: 540 Granite, 300 Vibranium, 200 Adamantite, 80 Unobtanium, 800 Copper, 400 Silicon.

## Bots

| variant | cargo | mine t1 | mine t2 | scan | speed | special | build | changed from previous |
| --- | ---: | --- | --- | --- | ---: | --- | --- | --- |
| `kFactoryBot` | infinite | no | no | none | 1 | none | 400 Vibranium + 50 Adamantite | - |
| `kMiningBot` | 50 | yes | no | r2/d7 | 1 | none | 50 Vibranium | cargo was 100 |
| `kAdvancedMinerBot` | 50 | yes | yes | r2/d7 | 1 | none | 10 Steel + 10 Composite | cargo was 100 |
| `kHaulerBot` | 2000 | no | no | none | 1 | none | 6 Steel + 2 Circuit | build was 10 Steel + 5 Circuit |
| `kScoutBot` | 5 | no | no | r4/d15 | 2 | buff radius 5, mine x2 | 2 Steel | cargo was 0; buff radius was 2; build was 4 Steel |
| `kDisruptorBot` | 0 | no | no | none | 2 | blast radius 5 | 2 Steel + 1 Circuit | blast radius was 3; build was 4 Steel + 2 Circuit |

Build energy: global 1000, except Scout and Disruptor 400 (was 500). Build time: instant for variants with override 0.

Note: current live map data says Hauler costs `6 Steel + 2 Circuit` (`id=7`). If a balance note says Copper, that conflicts with `/map_config`; trust `/map_config`.

Initial resources in config: ids `1`, `2`.
