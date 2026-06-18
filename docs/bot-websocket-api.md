# Bot Websocket API

Your bot client uses HTTP for one-off requests and the player websocket for live state. HTTP is how your bot lists games, reads match configuration, joins a game, and sends action requests. The websocket is how the server tells your bot what changed afterwards.

The starter client may handle this for you, but it is still useful to understand what is going on behind the scenes. Treat the starter as editable scaffolding, not as a guarantee that every strategy-state problem has already been solved. If you are writing your own protocol client, use this document together with the [Bot HTTP API](bot-http-api.md).

## Endpoint

```text
ws://<host>:<port>/update
```

Use the same host and port your instructors assign for the HTTP API. If your instructors provide a TLS-enabled server URL, use `wss://` instead of `ws://`.

The only participant websocket endpoint your bot needs is `/update`. Observer/front-end streams use a different endpoint and key, and are not part of the bot protocol.

## Connection Lifecycle

1. Use HTTP `GET /games` to choose a game.
1. Use HTTP `GET /map_config?game_id=<game_id>` to read the match configuration.
1. Use HTTP `PUT /join_game?request=<JoinGameRequest JSON>` to join the game and receive your `player_id`.
1. Open a websocket connection to `/update`.
1. The server may immediately send a greeting object. You can log or ignore it.
1. Send a player subscription message containing your `game_id`, `player_id`, and `player_key`.
1. Keep the websocket open and process update objects as they arrive.
1. Send game actions through the HTTP action endpoints. Do not send move, scan, mine, transfer, or build requests through the websocket.

The server rejects HTTP action requests with `kInvalidActionNotSubscribedToWebsocket` until your player has an active `/update` websocket subscription.

## Messages Your Bot Sends

After opening `/update`, send exactly one subscription object as a text websocket message:

```json
{
  "game_id": 1477870032,
  "player_id": 959957498,
  "player_key": 716811849
}
```

| Field | Type | Meaning |
| --- | --- | --- |
| `game_id` | unsigned integer | The game selected from `GET /games`. |
| `player_id` | unsigned integer | The player id returned by `PUT /join_game`. |
| `player_key` | unsigned integer | Your assigned player key. This is the same key used to join the game and send actions. |

The server does not send a dedicated success acknowledgement for a valid subscription. Treat the connection as subscribed if you do not receive an error and later receive normal update messages.

Your bot should keep exactly one active websocket connection per joined game. If you need to reconnect, close the old socket before opening and subscribing a new one.

## Messages Your Bot Receives

Your bot can receive three kinds of websocket text message:

| Message | Shape | Meaning |
| --- | --- | --- |
| Greeting | `{ "message": string }` | Sent when the websocket opens. This is informational and can be ignored. |
| Error response | `{ "error": string, "error_message": string }` | Sent when the subscribe message is invalid or cannot be accepted. |
| Update | `{ "update_type": string, "player_id": integer, "time_stamp": integer, ... }` | The normal game-state message. This is the message your strategy should process. |

Send websocket messages as text frames containing JSON.

## Error Responses

Example:

```json
{
  "error": "kCannotSubscribeGameInvalidPlayerKey",
  "error_message": "Cannot subscribe."
}
```

| Field | Type | Meaning |
| --- | --- | --- |
| `error` | string enum | Machine-readable error code. |
| `error_message` | string | Human-readable diagnostic text. |

Subscribe-time errors you may see include:

| Error | Meaning |
| --- | --- |
| `kReadJsonError` | The websocket message was not valid JSON for a player subscription request. |
| `kInvalidGameId` | The `game_id` does not refer to a known game on this server. |
| `kCannotSubscribeGameInvalidPlayerId` | The `player_id` is not a player in that game. |
| `kCannotSubscribeGameInvalidPlayerKey` | The `player_key` does not match that player. |

Action-request errors are returned by the HTTP action endpoints, not by the websocket.

## Update Messages

Most websocket messages after subscription are `Update` objects. Each update describes the changes the server is revealing to your player at that moment.

Example:

```json
{
  "update_type": "kTickUpdate",
  "player_id": 959957498,
  "time_stamp": 1718269754567123,
  "bot_updates": [
    {
      "id": 972769850,
      "player_id": 959957498,
      "position": { "x": 29, "y": 19 },
      "variant": "kMiningBot",
      "current_energy": 84,
      "current_job_id": 4095636978,
      "cargo": [
        { "id": 0, "amount": 6 }
      ]
    }
  ],
  "job_updates": [
    {
      "id": 4095636978,
      "action": "kMine",
      "status": "kReachedInterval",
      "target_position": { "x": 28, "y": 19 },
      "target_id": 0,
      "target_chunk": { "id": 0, "amount": 14 },
      "job_start_time": 1718269753567123,
      "time_when_checkpoint": 1718269755567123
    }
  ],
  "land_updates": [
    {
      "position": { "x": 28, "y": 19 },
      "terrain_id": 2,
      "is_traversable": false,
      "resources": [
        { "id": 0, "amount": 80 }
      ]
    }
  ]
}
```

Websocket updates are not a fixed heartbeat. The server ticks regularly, advances jobs, updates energy, and sends a `kTickUpdate` only when there are relevant changes for your player, such as bot state, job state, or newly revealed land. Do not assume one HTTP action produces exactly one websocket update, and do not assume every server tick produces a websocket message. The next update reflects the current server state rather than replaying every internal tick.

Treat `bot_updates`, `job_updates`, and `land_updates` as partial state updates. Keep your own local state keyed by bot id, job id, and position, then merge each update into it.

## Common Data Types

| Type name | JSON type | Meaning |
| --- | --- | --- |
| `GameId`, `PlayerId`, `BotId`, `JobId`, `Key_t`, `Id` | integer | Unsigned ids. They are identifiers, not values to perform arithmetic on. |
| `TerrainId`, `ResourceId` | integer | Unsigned ids that refer to entries in `terrain_configs` and `resource_configs` from `/map_config`. |
| `TimeStamp_t` | integer | Server timestamp in microseconds since Unix epoch. Use it for ordering and elapsed-time calculations. |
| `Energy_t` | integer | Bot energy. Energy is spent by actions and recharged by the server over time. |
| `Position` | object | Grid position with integer fields `{ "x": number, "y": number }`. Coordinates are zero-based. |
| `ResourceChunk` | object | Resource quantity with integer fields `{ "id": number, "amount": number }`. The `id` refers to an entry in `resource_configs` from `/map_config`. |
| `Variant` | string enum | Bot type. Known values: `kFactoryBot`, `kMiningBot`, `kAdvancedMinerBot`, `kHaulerBot`, `kScoutBot`, `kDisruptorBot`. |
| `UpdateType`, `Action`, `JobStatus` | string enum | Named protocol enums. Compare them as strings if your language does not have generated enum support. |
| `boolean` | boolean | JSON `true` or `false`. |
| array | array | Ordered JSON list. Arrays may be empty. |

## Update Object

| Field | Type | Meaning |
| --- | --- | --- |
| `update_type` | `UpdateType` | Why this update was sent. See [Update Types](#update-types). |
| `player_id` | `PlayerId` | The player this message is addressed to. For your bot websocket, this should be your player id. |
| `time_stamp` | `TimeStamp_t` | Server timestamp when the update was produced. |
| `bot_updates` | array of `BotUpdate` | Bots whose state changed or whose state is being revealed to you. |
| `job_updates` | array of `JobUpdate` | Jobs whose state changed or whose state is being revealed to you. |
| `land_updates` | array of `LandUpdate` | Map tiles whose state is being revealed or refreshed for you. |

### Update Types

| Value | Meaning |
| --- | --- |
| `kTickUpdate` | Normal state update. This is the main update type your bot should process during play. |
| `kEndInWin` | Your player has won the game. The server may close the websocket after sending this. |
| `kEndInLoss` | Another player has won the game. The server may close the websocket after sending this. |
| `kEndInDraw` | The game ended without a winner, for example because a practice game was restarted. The server may close the websocket after sending this. |
| `kGameStarted` | Reserved by the protocol. Do not rely on receiving this as a normal start signal. |
| `kError` | Reserved by the protocol. Subscribe errors are normally sent as error-response objects rather than as `Update` objects. |

## BotUpdate

`BotUpdate` gives the latest known state for a bot.

| Field | Type | Meaning |
| --- | --- | --- |
| `id` | `BotId` | Unique bot id. Use this as the key in your local bot table. |
| `player_id` | `PlayerId` | Owner of the bot. Most bot updates on your player websocket are your own bots, but scans can reveal opponent bots in scanned territory. |
| `position` | `Position` | Current known bot position. |
| `variant` | `Variant` | Bot type. Initial rules use `kFactoryBot` and `kMiningBot`. |
| `current_energy` | `Energy_t` | Current energy after costs and recharge have been applied up to this update. |
| `current_job_id` | `JobId` | The job id the server records for this bot. `0` means the bot is free for actions that require an idle bot. |
| `cargo` | array of `ResourceChunk` | Resources currently carried by the bot. Resource ids refer to `resource_configs` from `/map_config`. |

Do not assume every bot update includes every bot in the game. Your player websocket only tells you what your player is allowed to know.

Track jobs by `job_id` as well as by each bot's `current_job_id`.

## LandUpdate

`LandUpdate` gives the latest known state for one map tile.

| Field | Type | Meaning |
| --- | --- | --- |
| `position` | `Position` | Tile coordinate. Use this as the key in your local map table. |
| `terrain_id` | `TerrainId` integer | Terrain id for this tile. The id refers to an entry in `terrain_configs` from `/map_config`. |
| `is_traversable` | boolean | Whether bots can move through this tile at the time of the update. A resource tile may become traversable after its resources are mined empty. |
| `resources` | array of `ResourceChunk` | Resources currently known on this tile. A tile can contain zero, one, or more resource chunks. Resource ids refer to `resource_configs` from `/map_config`. |

Unrevealed tiles are simply absent from your local map until the server sends a `LandUpdate` for them.

## JobUpdate

`JobUpdate` gives the latest known state for one job. HTTP action requests return a `job_id`; use that id to match later websocket job updates to the action you started.

| Field | Type | Meaning |
| --- | --- | --- |
| `id` | `JobId` | Unique job id. This matches the `job_id` returned by a successful HTTP action request. |
| `action` | `Action` | Action being performed by the job. Known values: `kMove`, `kScan`, `kMine`, `kTransfer`, `kBuildBot`, `kCraft`, `kExplode`, `kBuy`, `kSell`. `kNoAction` is a default value and should not be treated as a useful job. Ignore unfamiliar action names. |
| `status` | `JobStatus` | Current job state. See [Job Statuses](#job-statuses). |
| `target_position` | `Position` | Action-dependent target position. For move this is the destination; for scan this is the scan center; for mine this is the resource tile. For transfer, use `target_id` as the destination bot and treat `target_position` as request context only. For jobs that do not use a map target, this field may be a default position and should be ignored. |
| `target_id` | `Id` | Extra target id used by some job types. For transfer it is the destination bot id. For build jobs, participants should treat it as server bookkeeping. For jobs that do not need an extra id, treat `0` as unused. |
| `target_chunk` | `ResourceChunk` | Resource chunk attached to mine or transfer jobs. The `id` is the resource id. During mine or transfer jobs, `amount` may decrease as intervals complete, so treat it as the job's remaining requested amount rather than the original requested amount. For jobs that do not use resources directly, ignore this field. |
| `job_start_time` | `TimeStamp_t` | Server timestamp when the job was accepted. |
| `time_when_checkpoint` | `TimeStamp_t` | Server timestamp of the next scheduled job checkpoint. At checkpoints the server may move the bot one step, complete a scan, mine or transfer another resource step, finish a build, or cancel the job. |

### Job Statuses

| Value | Meaning |
| --- | --- |
| `kNotStarted` | Initial job status before the first checkpoint is reached. You may see this soon after an action is accepted. |
| `kBlocked` | Reserved status. Treat it as not complete unless your instructors define a specific meaning for the match. |
| `kInProgress` | Reserved/intermediate status. Treat it as not complete. |
| `kReachedInterval` | The job completed one interval and is scheduled to continue at a later checkpoint. For example, a move may have advanced one step, or a mine/transfer job may have processed one resource step. |
| `kCompleted` | The job completed successfully. The bot should become free after the server sends the follow-up bot update with `current_job_id: 0`. |
| `kCancelledInsufficientEnergy` | The job was cancelled because the bot could not pay the energy cost needed to continue. |
| `kCancelledPathBlocked` | The move job hit a blocked next movement step. Treat this as a failed move and wait for later updates before issuing another idle-only action for that bot. |
| `kCancelledBotMovedTooFar` | Reserved cancellation status for distance-sensitive jobs. Treat it as a failed job. |
| `kCancelled` | The job was cancelled for another reason, such as an internal validation failure during job processing. |

When you see `kCompleted`, `kCancelledInsufficientEnergy`, or `kCancelled`, wait for the corresponding `BotUpdate` before assuming the bot is free. Your bot should not issue another idle-only action for that bot until it sees `current_job_id: 0`. Treat other cancellation-like statuses, including `kCancelledPathBlocked` and `kCancelledBotMovedTooFar`, as failed work from a strategy point of view, but still use `current_job_id: 0` as the source of truth for whether the bot can receive another idle-only action.

## Practical Parsing Advice

Keep three local tables:

| Table | Key | Updated by |
| --- | --- | --- |
| Bots | `BotId` | `bot_updates` |
| Jobs | `JobId` | `job_updates` and HTTP action responses |
| Map tiles | `(x, y)` | `land_updates` |

For each `kTickUpdate`, merge every received object into the matching table. Missing objects do not mean deletion; they only mean the server did not include that object in this update. Job statuses such as `kCompleted`, `kCancelledInsufficientEnergy`, and `kCancelled` mean the job has ended, but keeping a short-lived record of completed and cancelled jobs can make debugging easier.

Design your parser to ignore unknown object fields and unfamiliar enum values. Instructors may introduce rule extensions during the bootcamp, and robust clients should keep running when the server sends extra information they do not yet use.

## Market Data Websocket (`/trades`)

This is a separate public feed for market data. It is not the player `/update` stream.

### Endpoint

```text
ws://<host>:<port>/trades
```

### Subscription

After connecting, send a text frame containing:

```json
{ "game_id": 1477870032 }
```

### Messages received

**Market snapshot** — sent immediately on subscribe and again each time the NPC market maker refreshes (approximately every 10 seconds after the first ~30 seconds of the match):

```json
{
  "resources": [
    {
      "resource_id": 1,
      "fair_price": 7,
      "bids": [
        { "id": 4210, "resource_id": 1, "side": "bid", "quantity": 10, "price_per_unit": 6 }
      ],
      "asks": [
        { "id": 4211, "resource_id": 1, "side": "ask", "quantity": 10, "price_per_unit": 8 }
      ]
    }
  ]
}
```

**Market event** — sent when public market activity occurs. Current servers publish order creation, order cancellation, and fills. Create/cancel events identify the public order, not the owning team. Fill events look like:

```json
{
  "resource_id": 1,
  "side": "ask",
  "quantity": 5,
  "price_per_unit": 8,
  "time_stamp": 1718269754567123
}
```

The feed is public market data. It does not reveal which team owns any order.

### Usage notes

- Track `fair_price` per resource to calibrate `limit_price` on your buy/sell requests.
- Watch fill events to see which direction prices are drifting.
- Your factory bot's cargo on `/update` is the authoritative view of your own fills and holdings.
