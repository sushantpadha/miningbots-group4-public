# MiningBots — Complete Game Rules

This document is the single source of truth for the current ruleset, combining the base game guide, all bot variants, the crafting supply chain, the trading system, and all modifications applied as of Run 3.

## Goal

Be the first player to hold the win-condition quota inside any one of your factory bots.

Current quota (read live from `win_condition` in `/map_config`):

| Resource | ID | Amount |
| --- | --- | --- |
| Rocket Part | 10 | 20 |

Rocket Parts must be crafted — they cannot be mined. See [Supply Chain](#supply-chain) below.

If you have multiple factory bots the quota is **not** pooled across them; any single factory bot must hold all 20. If two players satisfy the quota on the same server tick both are winners; otherwise the first player found with a winning factory bot ends the game.

## The Board

A hidden, zero-based grid. Valid positions: `0 <= x < max_x`, `0 <= y < max_y`. Read `max_x`/`max_y` from `/map_config`; do not hardcode them. Pre-sizing internal arrays for up to 100 × 100 is safe.

Each tile has:

- `terrain_id` — index into `terrain_configs`
- `is_traversable` — false for any tile that still holds resources
- `resources` — zero or more resource chunks

Resource tiles block movement until mined empty, at which point they become traversable.

### Terrain

| ID | Name | Move interval | Move energy |
| --- | --- | ---: | ---: |
| 0 | Grasslands | 200 000 µs | 40 |
| 1 | Hills | 200 000 µs | 80 |
| 2 | Mountains | 200 000 µs | 120 |

## Resources

Resources are identified by integer IDs that index into `resource_configs` from `/map_config`. Read all rates from the server.

### Mineable raw materials (tier 1 unless noted)

| ID | Name | Mine interval | Mine energy/interval | Mine amount/interval | Rarity | Tier |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| 0 | Granite | 400 000 µs | 200 | 20 | 0.7 | 1 |
| 1 | Vibranium | 400 000 µs | 200 | 20 | 0.2 | 1 |
| 2 | Adamantite | 800 000 µs | 400 | 20 | 0.2 | 1 |
| 3 | Unobtanium | 400 000 µs | 200 | 20 | 0.1 | 1 |
| 4 | Copper | 400 000 µs | 200 | **10** | 0.3 | 1 |
| 5 | Silicon | 800 000 µs | 400 | **10** | 0.3 | **2** |

> **Modification (Run 3):** Copper and Silicon mine at 10 units per interval, not 20.

> **Silicon note:** Silicon is tier 2 — only Advanced Miners can mine it. Silicon feeds both the Circuit and Reactor Core recipes, so every Rocket Part requires Silicon. Advanced Miners are the fleet bottleneck.

### Crafted intermediates and final product

| ID | Name | Notes |
| --- | --- | --- |
| 6 | Steel | Crafted |
| 7 | Circuit | Crafted |
| 8 | Composite | Crafted |
| 9 | Reactor Core | Crafted |
| 10 | Rocket Part | Crafted — win condition |

These cannot be mined. `mine_interval`, `mine_energy_per_interval`, `mine_amount_per_interval`, and `rarity` are all 0 for these IDs.

## Supply Chain

All crafting is done by factory bots via `POST /craft`. Read recipes from `craft_recipes` in `/map_config`. Resource amounts below reflect the **Run 3 multipliers** applied to each raw material in every recipe.

### Multipliers applied (Run 3)

| Raw material | Multiplier |
| --- | ---: |
| Granite | 2× |
| Vibranium | 5× |
| Adamantite | 2× |
| Unobtanium | 4× |
| Copper | 10× |
| Silicon | 10× |

### Updated recipes

| Output | Output ID | Inputs (post-multiplier) | Craft energy | Craft time |
| --- | --- | --- | ---: | ---: |
| Steel | 6 | 6 Granite + 2 Adamantite + 10 Copper | 200 | 200 000 µs |
| Circuit | 7 | 3 Granite + 10 Vibranium + 10 Silicon | 200 | 400 000 µs |
| Composite | 8 | 2 Steel + 5 Vibranium | 300 | 200 000 µs |
| Reactor Core | 9 | 2 Adamantite + 4 Unobtanium + 10 Silicon | 500 | 1 200 000 µs |
| Rocket Part | 10 | 2 Steel + 1 Composite + 1 Circuit + 1 Reactor Core | 800 | 2 000 000 µs |

Build order: Steel → Circuit + Composite → Reactor Core → Rocket Part.

### Full raw-material cost per Rocket Part (flat exploded, post-multiplier)

```
1 Rocket Part =
  2 Steel         = 12 Granite + 4 Adamantite + 20 Copper
  1 Composite     = 2 Steel + 5 Vibranium
                  = 12 Granite + 4 Adamantite + 20 Copper + 5 Vibranium
  1 Circuit       = 3 Granite + 10 Vibranium + 10 Silicon
  1 Reactor Core  = 2 Adamantite + 4 Unobtanium + 10 Silicon

Total per Rocket Part:
  Granite:    27
  Vibranium:  15
  Adamantite: 10
  Unobtanium:  4
  Copper:     40
  Silicon:    20
```

For 20 Rocket Parts multiply each by 20.

## Bots

### Variants

| Variant | Cargo | Can mine tier 1 | Can mine tier 2 | Scan radius | Scan max dist | Speed mult | Buff radius | Mine speed mult | Blast radius |
| --- | ---: | --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| `kFactoryBot` | ∞ | — | — | 0 | 0 | 1.0 | 0 | 1.0 | 0 |
| `kMiningBot` | 100 | yes | no | 2 | 7 | 1.0 | 0 | 1.0 | 0 |
| `kAdvancedMinerBot` | 100 | yes | yes | 2 | 7 | 1.0 | 0 | 1.0 | 0 |
| `kHaulerBot` | 2000 | no | no | 0 | 0 | 1.0 | 0 | 1.0 | 0 |
| `kScoutBot` | 0 | no | no | 4 | 15 | 2.0 | 2 | **2.0** | 0 |
| `kDisruptorBot` | 0 | no | no | 0 | 0 | 2.0 | 0 | 1.0 | 3 |

- Factory bots craft, build bots, trade, and can relocate.
- Only `kMiningBot` and `kAdvancedMinerBot` can mine. Only `kAdvancedMinerBot` can mine tier-2 resources.
- Scouts double the mining speed of adjacent miners (buff radius 2, `mine_speed_multiplier` 2.0).
- Disruptors explode to zero the energy of all bots within blast radius 3, then are destroyed.
- Haulers are high-capacity mobile depots.

### Build costs

> **Modification (Run 3):** Bot build time is removed (instant). Energy costs updated.

| Variant | Resource cost | Build energy |
| --- | --- | ---: |
| `kMiningBot` | 50 Vibranium | **1000** |
| `kFactoryBot` | 400 Vibranium + 50 Adamantite | **1000** |
| `kAdvancedMinerBot` | 10 Steel + 10 Composite | **1000** |
| `kHaulerBot` | 10 Steel + 5 Circuit | **1000** |
| `kScoutBot` | 4 Steel | **500** |
| `kDisruptorBot` | 4 Steel + 2 Circuit | **500** |

Only factory bots can build. The factory bot's cargo must hold the listed resource cost when the build action is accepted. Build energy is paid immediately on acceptance.

### Starting fleet

Standard: 1 `kFactoryBot` + 2 `kMiningBot`. All start on the same traversable tile with maximum energy. Treat `bot_updates` as the authoritative source for actual starting bots.

### Bot state (per bot update)

| Field | Meaning |
| --- | --- |
| `id` | Unique bot ID |
| `player_id` | Owner |
| `position` | Current grid position |
| `variant` | Bot type |
| `current_energy` | Energy after costs and recharge at update time |
| `current_job_id` | Active job ID; `0` means idle |
| `cargo` | Resources currently carried |

## Energy

Read all energy values from `/map_config`.

| Parameter | Value |
| --- | --- |
| `max_bot_energy` | 1000 |
| `energy_recharge_interval` | 640 000 µs |
| `energy_recharge_per_interval` | 200 |
| `max_bots_per_player` | 200 |
| `tick_interval` | 32 ms |

### Action parameters (from `/map_config`)

| Action | Parameter | Value |
| --- | --- | --- |
| Scan | `action_scan_energy` | 400 |
| Scan | `action_scan_interval` | 64 000 µs |
| Scan | `action_scan_radius` | 2 |
| Scan | `action_scan_max_distance` | 10 |
| Mine | `action_mine_max_distance` | 1 |
| Transfer | `action_transfer_interval` | 128 000 µs |
| Transfer | `action_transfer_energy_per_interval` | 100 |
| Transfer | `action_transfer_amount_per_interval` | 60 |
| Transfer | `action_transfer_max_distance` | 1 |
| Build | `action_buildbot_energy` | 1000 |
| Explode | `action_explode_minimum_energy` | 200 |
| Explode | `action_explode_energy_per_radius` | 300 |
| Explode | `action_explode_interval` | 32 000 µs |

Energy is not deducted continuously. Jobs divide into intervals. The first interval's cost is paid on accept; each subsequent interval is paid at its checkpoint. If a bot cannot pay at a checkpoint the job cancels with `kCancelledInsufficientEnergy`.

## Actions

All actions are HTTP POST requests. Each returns an `ActionResponse` with a `job_id`; the server creates the job and completes it asynchronously. Track outcomes through websocket `job_updates` and `bot_updates`.

Only one job per bot at a time. Do not issue another action for a bot while `current_job_id` is non-zero.

### Move

Any bot can move. Path is a Bresenham line from current position to target, stepped one tile at a time. Cost per step depends on the destination tile's terrain. Target must be inside the map and not the bot's current position.

Cancellation codes: `kCancelledPathBlocked` (next step blocked), `kCancelledInsufficientEnergy`.

### Scan

Any bot can scan. Reveals a square region of radius `action_scan_radius` (from `/map_config`) centered on the target coordinate. Also reveals enemy bots inside the region. Target must be within `action_scan_max_distance` of the scanning bot.

Cost: `action_scan_energy` (paid once on accept). Duration: `action_scan_interval`.

### Mine

Only `kMiningBot` and `kAdvancedMinerBot` can mine. Target tile must be within `action_mine_max_distance` (typically 1) and must contain the requested resource. Resource amounts and energy costs come from `resource_configs` in `/map_config`. When a tile is mined empty it becomes traversable.

### Transfer

Move resources from one of your bots to another. Source and destination must both be yours and within `action_transfer_max_distance`. Cost: `action_transfer_energy_per_interval` per interval. Amount per interval: `action_transfer_amount_per_interval`.

### Build Bot

Only factory bots can build. Creates the requested variant at the factory's current position. Resource cost must be in the factory's cargo; build energy is paid on accept. Build completes instantly (build time removed in Run 3). See [Bots](#bots) for build costs.

### Craft

Only factory bots can craft. Issues a crafting job consuming input resources from the factory's cargo and producing output resources. Read `craft_recipes` from `/map_config` for recipe IDs, inputs, outputs, energy, and craft time. Issue by recipe index.

```text
POST /craft?request=<ActionCraftRequest JSON>
```

```json
{
  "game_id": 1477870032,
  "player_id": 959957498,
  "player_key": 716811849,
  "bot_id": 1312536966,
  "recipe_id": 0
}
```

### Explode

Only `kDisruptorBot` can explode. Detonates the Disruptor, zeroing the energy of all bots (friend and foe) within blast radius. The Disruptor is destroyed. `action_explode_minimum_energy` and `action_explode_energy_per_radius` come from `/map_config`.

```text
POST /explode?request=<ActionExplodeRequest JSON>
```

```json
{
  "game_id": 1477870032,
  "player_id": 959957498,
  "player_key": 716811849,
  "bot_id": 1312536966
}
```

## Trading (Run 3)

### Granite is currency

Granite (resource id `0`) is the **trading currency**. Every other resource can be bought or sold for granite. Granite itself cannot be traded.

Only **factory bots** can trade. Read all trading parameters from `GET /trade_config` — do not hardcode prices, ladder sizes, or tax values.

### Market

Each resource has an order book with **asks** (sell orders) and **bids** (buy orders). Two participants:

1. **NPC market maker** — silent for the first ~30 seconds, then posts a ladder around each resource's fair price and refreshes every ~10 seconds.
2. **Other teams** — unfilled order remainders rest on the book.

Fair prices drift: heavy buying raises a price; heavy selling lowers it.

### Buy

```text
POST /buy?request=<ActionTradeRequest JSON>
```

```json
{
  "game_id": 1477870032,
  "player_id": 959957498,
  "player_key": 716811849,
  "bot_id": 1312536966,
  "resource_id": 1,
  "quantity": 30,
  "limit_price": 11
}
```

Buys up to `quantity` of `resource_id` at no more than `limit_price` granite each, filling against the cheapest asks. Unfilled remainder rests as a buy order; its granite is **escrowed immediately**.

### Sell

Same request shape as `/buy`. Sells up to `quantity` of `resource_id` from the factory's cargo for at least `limit_price` granite each. Unfilled remainder rests as a sell order; the resource is **escrowed immediately**.

### Trade response

Returns `{ "job_id": <order_id> }` where `order_id` is the resting order id, or `0` if fully filled.

### Cancel Order

```text
POST /cancel_order?request=<ActionCancelTradeRequest JSON>
```

```json
{
  "game_id": 1477870032,
  "player_id": 959957498,
  "player_key": 716811849,
  "order_id": 4210
}
```

Cancels your resting order and **refunds the escrow** (reserved granite for a buy; reserved resource for a sell) to the owning factory bot.

### Market data websocket (`/trades`)

Connect to `/trades` and send `{ "game_id": <id> }`. You receive:

- **Market snapshot** on subscribe and each NPC refresh: current `fair_price` plus `bids` and `asks` per resource (each entry has `id`, `resource_id`, `side`, `quantity`, `price_per_unit`).
- **Trade events** on each fill: `resource_id`, `side`, `quantity`, `price_per_unit`, `time_stamp`. The feed is public; it does not reveal which team owns an order.

### Trade config (`GET /trade_config`)

Returns all trading balance parameters: NPC start delay and refresh interval, ladder shape, price drift and clamp, seed fair prices, holding cap and tax curve. Always read these from the server.

| Parameter | Value | Notes |
| --- | --- | --- |
| `market_maker_start_delay` | 30 000 000 µs | NPC silent for first ~30 s |
| `market_refresh_interval` | 10 000 000 µs | NPC refreshes every ~10 s |
| `market_tiers` | 5 | Ladder depth |
| `market_tier_base_qty` | 10 | Qty at best price |
| `market_tier_qty_step` | 10 | Qty added per tier |
| `market_spread` | 2 | Granite spread around fair price |
| `market_tier_price_step` | 1 | Price step per tier |
| `market_price_drift_factor` | 0.05 | Fair price drift per fill |
| `market_price_min` | 1 | Fair price floor |
| `market_price_max` | 100 | Fair price ceiling (except Rocket Part) |
| `market_holding_cap_base` | 200 | Base holding cap |
| `market_holding_cap_per_bot` | 150 | Per non-factory bot |
| `market_tax_step_pct` | 20 | % over cap per tax step |
| `market_tax_energy_per_step` | 20 | Energy regen lost per step |
| `market_tax_max_pct` | 400 | % over cap at zero regen |

#### Seed fair prices (granite per unit)

| Resource | ID | Seed price |
| --- | ---: | ---: |
| Vibranium | 1 | 7 |
| Adamantite | 2 | 9 |
| Unobtanium | 3 | 12 |
| Copper | 4 | 6 |
| Silicon | 5 | 12 |
| Steel | 6 | 140 |
| Circuit | 7 | 160 |
| Composite | 8 | 180 |
| Reactor Core | 9 | 280 |
| Rocket Part | 10 | 600 000 |

### Holding tax

Each team has a pre-tax holding cap:

```
cap = market_holding_cap_base + market_holding_cap_per_bot × (non-factory bot count)
```

**Total holdings** = all resources (including granite) across all your bots + all escrowed resources in resting orders.

If holdings exceed the cap, energy regeneration is reduced. For every `market_tax_step_pct` over the cap, each bot regenerates `market_tax_energy_per_step` less per interval, down to zero at `market_tax_max_pct` over cap. Factory bots do **not** raise the cap. Escrowed resources count toward holdings.

## Jobs and Updates

### Job lifecycle

1. Send an HTTP action request.
2. Server accepts it and returns `{ "job_id": <id> }`.
3. Job progresses over time via server ticks.
4. Websocket sends `job_updates`, `bot_updates`, and sometimes `land_updates` when state changes.

### Job statuses

| Status | Meaning |
| --- | --- |
| `kNotStarted` | Job accepted, no checkpoint reached yet |
| `kInProgress` | Reserved/intermediate — treat as not complete |
| `kBlocked` | Reserved — treat as not complete |
| `kReachedInterval` | Completed one interval; will continue |
| `kCompleted` | Finished successfully |
| `kCancelledInsufficientEnergy` | Could not pay energy for next interval |
| `kCancelledPathBlocked` | Move step blocked by non-traversable tile |
| `kCancelledBotMovedTooFar` | Distance-sensitive job failure |
| `kCancelled` | Cancelled for another reason |

After any terminal status wait for `current_job_id: 0` before issuing the next action for that bot.

### Websocket update fields

| Field | Meaning |
| --- | --- |
| `bot_updates` | Latest state of bots visible to you |
| `job_updates` | Latest state of your jobs |
| `land_updates` | Newly revealed or refreshed map tiles |

Updates are partial — merge into local state. Missing objects mean no change, not deletion.

### Update types

| Value | Meaning |
| --- | --- |
| `kTickUpdate` | Normal state update |
| `kEndInWin` | You won |
| `kEndInLoss` | Another player won |
| `kEndInDraw` | Game ended without a winner (e.g. practice restart) |

## Game Start and End

The game starts when `min_players_to_start_game` players have subscribed to `/update`. Practice servers may start with one player; official matches vary — ask your instructors.

When any player wins: winners receive `kEndInWin`; others receive `kEndInLoss`; the game status becomes ended and player sockets are closed.

## Action Request Errors

| Error | Meaning |
| --- | --- |
| `kReadJsonError` | Invalid JSON in `request` parameter |
| `kInvalidGameId` | Unknown game id |
| `kInvalidActionGameNotInProgress` | Game not started or already ended |
| `kInvalidPlayerId` | Player id not valid, or bot does not belong to this player |
| `kInvalidPlayerKey` | Player key mismatch |
| `kInvalidBotId` | Bot id does not exist |
| `kInvalidActionNotSubscribedToWebsocket` | Player not subscribed to `/update` |
| `kBotAlreadyHasJob` | Bot already has a running job |
| `kNotEnoughEnergy` | Bot cannot pay the action's upfront cost |
| `kNotEnoughResources` | Bot lacks required cargo resources |
| `kResourceIdNotFound` | Requested resource not on the tile or bot |
| `kTargetPositionNotWithinRange` | Target outside map or beyond action range |
| `kInvalidMoveBotAlreadyAtTargetPosition` | Move target is bot's current position |
| `kInvalidMoveBotPathBlocked` | First move step is immediately blocked |
| `kCannotMoveBotWhileResourcesAreTransferring` | Bot is receiving a transfer and cannot move |
| `kInvalidActionForThisBotVariant` | Bot variant cannot perform this action |
| `kCannotCreateBotLimitReached` | Bot limit reached (including in-flight builds) |
| `kInvalidTradeResource` | Tried to trade granite, or non-positive quantity |
| `kTradeLimitPriceNotMet` | `limit_price` must be positive |
| `kNotYourOrder` | Cancel attempted on another team's order |
| `kInvalidOrderId` | Order id does not exist or already filled |
