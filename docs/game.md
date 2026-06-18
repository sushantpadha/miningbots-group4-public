# MiningBots Game Handoff

Read this with [map_config.md](map_config.md) and [trade_config.md](trade_config.md).
Together they are the handoff set:

- `game.md`: stable rules, lifecycle, and strategy state.
- `map_config.md`: latest pulled map, recipe, bot, action, and win-condition numbers.
- `trade_config.md`: latest pulled market, price, and holding-tax numbers.

Source of truth order:

1. Live server responses: `/games`, `/map_config`, `/trade_config`, websocket updates.
2. [map_config.md](map_config.md) and [trade_config.md](trade_config.md): stale-safe snapshots from one pull.
3. This file: stable rules, gotchas, and handoff reminders.

Do not hardcode map size, resource rates, recipes, bot costs, win condition, prices, tax, or trade ladder values in strategy code. Read server config and merge websocket state.

## Current Project State

Repo contains participant docs, console client, and C++ starter client under `client-template/`. Current useful handoff docs are this file, [map_config.md](map_config.md), and [trade_config.md](trade_config.md). Older docs may help for endpoint details, but can be redundant or stale.

Current config note from snapshot pull: `client-template/config/server_config.json` points at `trainers.tnkr.be:35024`, but that port refused connection during the earlier snapshot pull. `client-template/config/server_config_comp.json` points at live `trainers.tnkr.be:35004` and supplied the current snapshots.

## Goal

Win by holding the full `win_condition` quota inside one factory bot. Cargo across factories does not pool. If multiple players satisfy the quota on the same server tick, all are winners; otherwise first detected winner ends the game.

Current snapshot goal is in [map_config.md](map_config.md#game), and raw cost is in [map_config.md](map_config.md#craft). As of the latest pull, one factory must hold 20 Rocket Parts (`id=10`). Rocket Parts are crafted, not mined.

## Board

Map is hidden, zero-based, bounded by `max_x` and `max_y` from `/map_config`.

Each tile has:

- `terrain_id`: index into `terrain_configs`
- `is_traversable`: false while tile still has resources
- `resources`: zero or more resource chunks

Resource tiles block movement until mined empty. Movement follows a Bresenham line toward target and can fail mid-path with `kCancelledPathBlocked` if next tile is blocked.

## Bots

Treat `bot_updates` as truth for actual starting bots, positions, energy, cargo, and job state.

- `kFactoryBot`: infinite cargo, crafts, builds, trades, can move.
- `kMiningBot`: mines tier 1, cargo 50.
- `kAdvancedMinerBot`: mines tier 1 and tier 2, cargo 50.
- `kHaulerBot`: cargo 2000, transport only.
- `kScoutBot`: fast scanner, buffs nearby miner speed within radius 5.
- `kDisruptorBot`: fast, explodes with blast radius 5, zeroes nearby energy, then dies.

Only factory bots build. Builds consume resources and energy on accept. Current bot costs and variant overrides are in [map_config.md](map_config.md#bots).

Usual starting fleet: 1 factory + 2 miners on one traversable tile with full energy. Still trust websocket updates over this assumption.

## Resources And Crafting

Resource IDs index `resource_configs` from `/map_config`; see [map_config.md](map_config.md#resources). Crafted resources cannot be mined.

Only factory bots craft. Use recipe index from `craft_recipes`.

Current snapshot chain:

```text
Steel -> Circuit + Composite -> Reactor Core -> Rocket Part
```

Strategy should compute recipe requirements from `/map_config` when possible. Human-readable current raw totals are in [map_config.md](map_config.md#craft).

## Energy And Jobs

Game is real-time, not turn-based. HTTP action acceptance creates a job; completion arrives later by websocket.

Rules that matter:

- One job per bot.
- Do not issue another action while `current_job_id != 0`.
- Energy is paid on accept and interval checkpoints, not continuously.
- Insufficient checkpoint energy cancels job with `kCancelledInsufficientEnergy`.
- After a terminal `job_update`, still wait for `bot_updates` showing `current_job_id: 0`.
- Websocket updates are partial. Missing object means unchanged, not deleted.

Job statuses to treat as non-terminal: `kNotStarted`, `kInProgress`, `kBlocked`, `kReachedInterval`.

Terminal statuses: `kCompleted`, `kCancelledInsufficientEnergy`, `kCancelledPathBlocked`, `kCancelledBotMovedTooFar`, `kCancelled`.

## Actions

All actions are HTTP requests with JSON in the `request` query parameter unless endpoint docs say otherwise. Each accepted action returns `{ "job_id": <id> }`.

- Move: any bot; target must be inside map and not current tile.
- Scan: any bot; reveals square around target and enemy bots inside.
- Mine: mining bots only; target within mine distance and containing requested resource.
- Transfer: own source and destination bots within transfer distance.
- Build Bot: factory only; creates variant at factory position.
- Craft: factory only; consumes recipe inputs, later produces output.
- Explode: Disruptor only; affects friend and foe within blast radius.

Core lifecycle:

1. `GET /games` and choose a joinable game.
2. `GET /map_config?game_id=<id>`.
3. `PUT /join_game?request=<JoinGameRequest JSON>`.
4. Subscribe to `/update` websocket with `game_id`, `player_id`, `player_key`.
5. Drive strategy from `bot_updates`, `job_updates`, and `land_updates`.

## Trading

Granite (`id=0`) is currency. Other resources can be bought or sold by factory bots. Granite itself cannot be traded.

Read `GET /trade_config`; do not hardcode prices, tax, ladder size, or refresh timing. Current values are in [trade_config.md](trade_config.md).

Important behavior:

- `/buy` fills cheapest asks up to limit price.
- `/sell` fills highest bids down to limit price.
- Unfilled remainder rests as order.
- Resting buy escrows Granite immediately.
- Resting sell escrows resource immediately.
- Cancel order refunds escrow to owning factory.
- `/trades` websocket gives public market snapshots plus order create/cancel and fill events.
- Holdings tax counts all cargo plus escrowed resources. Cap and tax math are in [trade_config.md](trade_config.md#holding-tax).
- Factory bots do not increase holding cap.

## Game Start And End

Game starts when `min_players_to_start_game` players subscribe to `/update`. Practice servers may start with one player.

When any player wins, winners receive `kEndInWin`; others receive `kEndInLoss`; game ends and sockets close.

## Strategy State To Keep

Minimum useful local state:

- Own bots by `bot_id`.
- Factory, miner, advanced miner, hauler, scout ids.
- Known tiles by `(x, y)`.
- Known resource tiles by resource id and amount.
- Jobs by `job_id` and owning bot.
- Factory cargo and needed raw/crafted deficits.
- Resting trade order ids and escrow assumptions.

These tables are working memory only. Server updates remain authoritative.

## Common Errors

Handle these as normal strategy cases:

- `kBotAlreadyHasJob`
- `kNotEnoughEnergy`
- `kNotEnoughResources`
- `kResourceIdNotFound`
- `kTargetPositionNotWithinRange`
- `kInvalidMoveBotPathBlocked`
- `kCannotMoveBotWhileResourcesAreTransferring`
- `kCannotCreateBotLimitReached`
- `kInvalidTradeResource`
- `kTradeLimitPriceNotMet`
- `kInvalidOrderId`

Auth/game errors usually mean config or lifecycle bug: `kInvalidGameId`, `kInvalidPlayerId`, `kInvalidPlayerKey`, `kInvalidActionNotSubscribedToWebsocket`.
