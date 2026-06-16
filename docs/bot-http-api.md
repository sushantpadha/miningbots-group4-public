# Bot HTTP API

Your bot client is the program you write to play MiningBots. It connects to the game server, joins a game as a player, receives game-state updates, and sends commands for your in-game bots. This reference covers the HTTP requests your bot client sends to discover a game, join it, read match information, and submit actions.

## Request Conventions

Your instructors will give you the server host, port, and whether to use HTTP or HTTPS. The examples in this document use this placeholder base URL:

```text
http://<host>:<port>
```

Most endpoints return JSON. Error responses also come back as JSON. Parse the JSON response instead of relying only on the HTTP status code:

```json
{
  "error": "kInvalidGameId",
  "error_message": "Error code \"kInvalidGameId\", invalid map_config request"
}
```

For endpoints that take a structured request, put the JSON in a query parameter named `request`. Do not send that JSON as a request body. For readability, examples below show the JSON unescaped; real clients should URL-encode the query value.

```text
POST /scan?request=<url-encoded ActionScanRequest JSON>
```

`/map_config` is the exception: it takes `game_id` directly as a query parameter.

```text
GET /map_config?game_id=<GameId>
```

## Lifecycle Overview

The bot client lifecycle is:

1. List available games with `GET /games`.
2. Choose a game and read its configuration with `GET /map_config`.
3. Join the game with `PUT /join_game`.
4. Open the player websocket and subscribe to updates.
5. Send action requests over HTTP.
6. Read job, bot, and land results from websocket updates.

The action endpoints below will reject requests until the player has successfully subscribed to the player websocket. Starter clients may automate parts of this lifecycle, but your bot should still be written as if the server updates are the authority.

## 1. List Games

```text
GET /games
```

Use this to find games that are available to join.

Example response:

```json
[
  {
    "game_id": 1477870032,
    "game_status": "kNotStarted",
    "current_players": 0,
    "max_players": 4,
    "game_name": "Test Game 1"
  }
]
```

Useful fields:

- `game_id`: pass this to later endpoints.
- `game_status`: joinable games are reported as `kNotStarted` or `kOpen`.
- `current_players` and `max_players`: useful when selecting a practice game.

If the server returns more than one game, your bot client should choose a joinable game. For an official match, your instructors may tell you the exact `game_id` to use; if so, use that one. For practice, a simple starter client can choose the first game whose `game_status` is `kNotStarted` or `kOpen` and whose `current_players` is less than `max_players`.

## 2. Read Match Configuration

```text
GET /map_config?game_id=<GameId>
```

Use this after choosing a game. It tells your bot the map bounds, win condition, energy rules, action timings, terrain rules, resource rules, and build costs for the match.

Example:

```text
GET /map_config?game_id=1477870032
```

Annotated example response, grouped for readability.

```js
{
  "max_x": 30,                         // Map width
  "max_y": 30,                         // Map height
  "min_players_to_start_game": 1,      // Number of subscribed players required before the game can start.
  "max_players": 4,

  "max_bot_energy": 1000,              // Maximum energy a bot can hold.
  "energy_recharge_interval": 640000,  // Time between energy recharge events, in microseconds.
  "energy_recharge_per_interval": 200, // Energy restored at each recharge event

  "action_scan_interval": 64000,       // How long a scan takes, in microseconds.
  "action_scan_energy": 400,           // Energy paid when a scan job is accepted.
  "action_scan_radius": 2,             // Radius of the square revealed around the scan target.
  "action_scan_max_distance": 10,      // Maximum distance from the scanning bot to the scan target coordinate.

  "action_mine_max_distance": 1,       // Maximum distance from a mining bot to the resource tile it mines.

  "action_transfer_interval": 128000,             // Time between transfer steps, in microseconds.
  "action_transfer_energy_per_interval": 100,     // Energy paid by the source bot for each transfer step.
  "action_transfer_amount_per_interval": 60,      // Maximum amount moved at each transfer step.
  "action_transfer_max_distance": 1,              // Maximum distance between source and destination bots.

  "max_bots_per_player": 200,          // Bot-count limit for a player.
  "action_buildbot_interval": 1024000, // How long building a bot takes, in microseconds.
  "action_buildbot_energy": 1000,      // Energy paid when a build job is accepted.

  "tick_interval": 32,                 // Server tick interval, in milliseconds. This is not a websocket heartbeat.

  "terrain_configs": [                 // Movement rules. terrain_id values in land_updates are indexes into this list.
    {
      "name": "Grasslands",            // Human-readable terrain name.
      "move_interval": 200000,         // Time to move one path step into this terrain, in microseconds.
      "move_energy_per_interval": 40   // Energy paid to move one path step into this terrain.
    },
    {
      "name": "Hills",
      "move_interval": 200000,
      "move_energy_per_interval": 80
    },
    {
      "name": "Mountains",
      "move_interval": 200000,
      "move_energy_per_interval": 120
    }
  ],
  "resource_configs": [                // Resource rules. Resource ids in requests and updates are indexes into this list.
    {
      "name": "Granite",               // Human-readable resource name.
      "mine_interval": 400000,         // Time per mining interval for this resource, in microseconds.
      "mine_energy_per_interval": 200, // Energy paid for each mining interval.
      "mine_amount_per_interval": 20,  // Maximum amount mined at each mining interval.
      "rarity": 0.7                    // Map-generation rarity; useful for search expectations.
    },
    {
      "name": "Vibranium",
      "mine_interval": 400000,
      "mine_energy_per_interval": 200,
      "mine_amount_per_interval": 20,
      "rarity": 0.2
    },
    {
      "name": "Adamantite",
      "mine_interval": 800000,
      "mine_energy_per_interval": 400,
      "mine_amount_per_interval": 20,
      "rarity": 0.2
    },
    {
      "name": "Unobtanium",
      "mine_interval": 400000,
      "mine_energy_per_interval": 200,
      "mine_amount_per_interval": 20,
      "rarity": 0.1
    }
  ],
  "win_condition": [                   // Resources required in any one single factory bot to win.
    { "id": 1, "amount": 400 },        // Resource id 1, amount 400.
    { "id": 2, "amount": 100 },
    { "id": 3, "amount": 40 }
  ],
  "action_buildbot_resource_cost": {   // Build costs by bot variant.
    "kMiningBot": [{ "id": 1, "amount": 50 }]
  },
  "initial_resources": [1, 2]          // Starting bot counts by variant: kFactoryBot, then kMiningBot.
}
```

Treat this response as match-specific. Read the values that your bot needs from the server response.

Use `initial_resources` as match information, but treat websocket `bot_updates` as the authoritative list of your actual starting bots. Do not treat websocket messages as a fixed heartbeat; react to the updates you receive.

## 3. Join Game

```text
PUT /join_game?request=<JoinGameRequest JSON>
```

Use this to register your team as a player in the selected game.

Request shape:

```json
{
  "game_id": 1477870032,
  "player_name": "Team Name",
  "player_key": 716811849
}
```

Example response:

```json
{
  "player_id": 959957498
}
```

Keep the returned `player_id`. You need it for websocket subscription and for every action request.

## 4. Subscribe For Updates

This step is not HTTP, but it is required before action requests work. After joining, open the player websocket at `/update` and send a player subscription message. The server rejects actions with `kInvalidActionNotSubscribedToWebsocket` until the player has an active websocket subscription.

The starter client may handle this step for you. If you write your own protocol client, or if you modify the starter, make sure it subscribes before sending actions. See the [Bot Websocket API](bot-websocket-api.md) for the full `/update` protocol and update-message fields.

## 5. Send Actions

All action endpoints:

- Use `POST`.
- Put the action JSON in the `request` query parameter.
- Include `game_id`, `player_id`, `player_key`, and `bot_id`.
- Return an `ActionResponse` on success.
- Create a server-side job rather than completing the action immediately.

Success response shape:

```json
{
  "job_id": 4095636978
}
```

The job result arrives later through websocket `job_updates`, `bot_updates`, and sometimes `land_updates`.

Action-request errors you may see include:

| Error | Meaning |
| --- | --- |
| `kReadJsonError` | The `request` query value was not valid JSON for that action request type. |
| `kInvalidGameId` | The `game_id` does not refer to a known game on this server. |
| `kInvalidActionGameNotInProgress` | The game has not started or is no longer running. |
| `kInvalidPlayerId` | The `player_id` is not valid for the game, or the requested `bot_id` does not belong to that player. |
| `kInvalidPlayerKey` | The `player_key` does not match the requesting player. |
| `kInvalidBotId` | The requested bot id does not exist. |
| `kInvalidActionNotSubscribedToWebsocket` | The player has not subscribed to `/update` yet. |
| `kBotAlreadyHasJob` | The bot already has a job running and cannot accept this action yet. |
| `kNotEnoughEnergy` | The bot does not have enough energy to pay the action's upfront cost. |
| `kNotEnoughResources` | The bot does not have enough cargo resources for the requested build action. |
| `kResourceIdNotFound` | The requested resource id is not present in the source tile or source bot. |
| `kTargetPositionNotWithinRange` | The target position is outside the map or beyond the configured action range. |
| `kInvalidMoveBotAlreadyAtTargetPosition` | The move target is the bot's current position. |
| `kInvalidMoveBotPathBlocked` | The next move step is blocked by non-traversable land. |
| `kCannotMoveBotWhileResourcesAreTransferring` | The bot is receiving resources from an active transfer job and cannot move yet. |
| `kInvalidActionForThisBotVariant` | The selected bot variant cannot perform this action, such as a non-factory bot trying to build or a non-mining bot trying to mine. |
| `kCannotCreateBotLimitReached` | The player is already at the configured bot limit, including accepted build jobs that have not completed yet. |

### Scan

```text
POST /scan?request=<ActionScanRequest JSON>
```

Request shape:

```json
{
  "game_id": 1477870032,
  "player_id": 959957498,
  "player_key": 716811849,
  "bot_id": 972769850,
  "target_position": { "x": 27, "y": 31 }
}
```

`target_position` is the center of the scan area. It must be inside the map and within the configured max target distance from the bot's current position.

### Move

```text
POST /move?request=<ActionMoveRequest JSON>
```

Request shape:

```json
{
  "game_id": 1477870032,
  "player_id": 959957498,
  "player_key": 716811849,
  "bot_id": 840476357,
  "target_position": { "x": 25, "y": 25 }
}
```

`target_position` must be inside the map and cannot be the bot's current tile. The target does not need to have been scanned.

### Mine

```text
POST /mine?request=<ActionMineRequest JSON>
```

Request shape:

```json
{
  "game_id": 1477870032,
  "player_id": 959957498,
  "player_key": 716811849,
  "bot_id": 972769850,
  "target_position": { "x": 34, "y": 38 },
  "target_chunk": { "id": 1, "amount": 84 }
}
```

`target_chunk.id` is the resource id to mine. `target_chunk.amount` is the requested amount. A tile may contain more than one resource type, so the request must say which resource on the tile you want to mine. The target tile must contain that resource and be within configured mine distance.

### Transfer

```text
POST /transfer?request=<ActionTransferRequest JSON>
```

Request shape:

```json
{
  "game_id": 1477870032,
  "player_id": 959957498,
  "player_key": 716811849,
  "bot_id": 3458995051,
  "target_position": { "x": 25, "y": 25 },
  "target_id": 1312536966,
  "target_chunk": { "id": 1, "amount": 139 }
}
```

`bot_id` is the source bot. `target_id` is the destination bot. `target_position` is the destination bot's position and must be within configured transfer distance from the source.

### Build Bot

```text
POST /build_bot?request=<ActionBuildBotRequest JSON>
```

Request shape:

```json
{
  "game_id": 1477870032,
  "player_id": 959957498,
  "player_key": 716811849,
  "bot_id": 1312536966,
  "variant": "kMiningBot"
}
```

Only factory bots can build. The `variant` field selects the bot type to build. Available variants and their resource costs come from `action_buildbot_resource_cost` in `/map_config`. Build energy costs and build times come from `variant_configs` in `/map_config`.

**Run 3 modification:** Bot build time is removed (instant). Energy costs:

| Variant | Build energy |
| --- | ---: |
| `kMiningBot` | 1000 |
| `kFactoryBot` | 1000 |
| `kAdvancedMinerBot` | 1000 |
| `kHaulerBot` | 1000 |
| `kScoutBot` | 500 |
| `kDisruptorBot` | 500 |

### Craft

```text
POST /craft?request=<ActionCraftRequest JSON>
```

Request shape:

```json
{
  "game_id": 1477870032,
  "player_id": 959957498,
  "player_key": 716811849,
  "bot_id": 1312536966,
  "recipe_id": 0
}
```

Only factory bots can craft. `recipe_id` is a zero-based index into `craft_recipes` from `/map_config`. The factory bot's cargo must contain the required input resources. On accept the inputs are consumed; on completion the output resource is added to the factory's cargo. Read craft energy and craft time from the matching recipe entry.

### Explode

```text
POST /explode?request=<ActionExplodeRequest JSON>
```

Request shape:

```json
{
  "game_id": 1477870032,
  "player_id": 959957498,
  "player_key": 716811849,
  "bot_id": 1312536966
}
```

Only `kDisruptorBot` can explode. Detonates the Disruptor, zeroing the energy of every bot within the configured blast radius (friend and foe). The Disruptor bot is destroyed after the explosion. `action_explode_interval`, `action_explode_minimum_energy`, and `action_explode_energy_per_radius` come from `/map_config`.

### Buy

```text
POST /buy?request=<ActionTradeRequest JSON>
```

Request shape:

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

Only factory bots can trade. Buys up to `quantity` units of `resource_id` for at most `limit_price` granite each, filling against the cheapest available asks. Granite for any unfilled remainder is escrowed immediately. Returns `{ "job_id": <order_id> }` where `order_id` is the resting order id, or `0` if fully filled.

Granite (id `0`) cannot be the trade resource. `limit_price` must be positive.

### Sell

```text
POST /sell?request=<ActionTradeRequest JSON>
```

Same request shape as `/buy`. Sells up to `quantity` units of `resource_id` from the factory's cargo for at least `limit_price` granite each. Resources for any unfilled remainder are escrowed immediately.

### Cancel Order

```text
POST /cancel_order?request=<ActionCancelTradeRequest JSON>
```

Request shape:

```json
{
  "game_id": 1477870032,
  "player_id": 959957498,
  "player_key": 716811849,
  "order_id": 4210
}
```

Cancels your resting order and refunds its escrow (reserved granite for a buy; reserved resource for a sell) back to the owning factory bot. You can only cancel your own orders.

### Trade Config

```text
GET /trade_config
```

Returns all trading balance parameters: NPC start delay and refresh interval, ladder shape (tiers, quantities, spread, price step), price drift and clamp, seed fair prices, and the holding-cap and tax numbers. Always read these from the server; do not hardcode them.

Additional trade-related errors:

| Error | Meaning |
| --- | --- |
| `kInvalidTradeResource` | Tried to trade granite (id 0), or quantity is non-positive. |
| `kTradeLimitPriceNotMet` | `limit_price` must be positive. |
| `kNotYourOrder` | Cancel requested on another team's order. |
| `kInvalidOrderId` | Order id does not exist or has already been fully filled or cancelled. |
