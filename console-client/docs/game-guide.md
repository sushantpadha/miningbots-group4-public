# MiningBots Scenario And Rules

MiningBots is a real-time resource race. Each team controls a fleet of bots on a hidden grid map. Teams explore the map, mine valuable resources, move those resources back to a factory bot, and win when a factory bot holds the required resource quota.

Actions consume energy, and bots recover energy over time, so strong bots balance exploration, mining, movement, and waiting for recharge.

## The Board

Each match takes place on a hidden, zero-based grid. You control a fleet of bots on that grid. Your bots can scan, move, mine resources, transfer cargo between your own bots, and build new mining bots from a factory bot.

MiningBots is real-time rather than turn-based. Actions take time, consume energy, and complete through updates from the game server. At the start of a match, your bot learns the current board size and its starting bots; during play, it gradually discovers tiles, resources, and visible opponent bots through updates.

## Goal

Win by collecting the match's required resources in any one of your factory bots. Your bot reads the active quota from `win_condition` in `/map_config` after selecting a game, and should treat that quota as fixed for the duration of the match.

If you have multiple factory bots, the required resources are not added together across them; any one factory bot must hold the full quota.

Example match quota:

| Resource ID | Resource name | Required amount |
| ----------- | ------------- | --------------: |
| 1           | Vibranium     |             400 |
| 2           | Adamantite    |             100 |
| 3           | Unobtanium    |              40 |

Resource IDs are the ID used in action requests and updates.

There is no score counter and no time-limit tiebreaker in the current game. If multiple players satisfy the quota on the same server tick, each matching player is treated as a winner. Otherwise, the first player or players found with a winning factory bot end the game.

## Starting State

Each player joins with a numeric player key. After your bot has selected a game and subscribed for updates, the server tells you the initial truth for that game. Treat this server-provided state as the source of truth for the match.

From `/map_config`, your bot receives the map bounds as `max_x` and `max_y`. Use those values for all bounds checks. For this ruleset, you can assume trainers will keep maps within a reasonable size for starter clients; a first starter bot can reasonably pre-size internal arrays for maps up to at least `100 x 100`, while still using the actual `max_x` and `max_y` values from the server.

The full `/map_config` response includes more fields than this, but a trimmed example looks like:

```json
{
  "max_x": 30,
  "max_y": 30,
  "max_bot_energy": 1000,
  "energy_recharge_interval": 640000,
  "energy_recharge_per_interval": 200,
  "action_scan_interval": 64000,
  "action_scan_energy": 400,
  "action_scan_radius": 2,
  "action_scan_max_distance": 10,
  "action_mine_max_distance": 1,
  "action_transfer_interval": 128000,
  "action_transfer_energy_per_interval": 100,
  "action_transfer_amount_per_interval": 60,
  "action_transfer_max_distance": 1,
  "resource_configs": [
    { "name": "Granite", "mine_interval": 400000, "mine_energy_per_interval": 200, "mine_amount_per_interval": 20, "rarity": 0.7 },
    { "name": "Vibranium", "mine_interval": 400000, "mine_energy_per_interval": 200, "mine_amount_per_interval": 20, "rarity": 0.2 },
    { "name": "Adamantite", "mine_interval": 800000, "mine_energy_per_interval": 400, "mine_amount_per_interval": 20, "rarity": 0.2 },
    { "name": "Unobtanium", "mine_interval": 400000, "mine_energy_per_interval": 200, "mine_amount_per_interval": 20, "rarity": 0.1 }
  ],
  "win_condition": [
    { "id": 1, "amount": 400 },
    { "id": 2, "amount": 100 },
    { "id": 3, "amount": 40 }
  ]
}
```

From websocket `bot_updates`, your bot discovers its actual starting fleet. The standard setup is one factory bot and two mining bots, but your code should track whatever bots the server gives you. For this ruleset, a valid match should give each player at least one factory bot, and normal matches should also give each player mining capacity at the start.

An initial update for a standard starting fleet may look like this. The ids, timestamp, and position are examples:

```json
{
  "update_type": "kTickUpdate",
  "player_id": 1001,
  "time_stamp": 123456789,
  "bot_updates": [
    {
      "id": 501,
      "player_id": 1001,
      "position": { "x": 12, "y": 7 },
      "variant": "kFactoryBot",
      "current_energy": 1000,
      "current_job_id": 0,
      "cargo": []
    },
    {
      "id": 502,
      "player_id": 1001,
      "position": { "x": 12, "y": 7 },
      "variant": "kMiningBot",
      "current_energy": 1000,
      "current_job_id": 0,
      "cargo": []
    },
    {
      "id": 503,
      "player_id": 1001,
      "position": { "x": 12, "y": 7 },
      "variant": "kMiningBot",
      "current_energy": 1000,
      "current_job_id": 0,
      "cargo": []
    }
  ],
  "job_updates": [],
  "land_updates": []
}
```

All starting bots for one player spawn together on the same traversable tile and begin with maximum energy. The coordinates of that shared starting tile are part of the server-provided initial state.

The rest of the map is discovered through updates during play. Your bot should learn where resources appear, which resource tiles block movement, what terrain has been revealed, and where other visible bots are from `land_updates` and `bot_updates`. Other players' decisions and timing are live game behavior, not values you can know before the game starts.

## Map

The map is a zero-based grid:

- Valid `x`: `0 <= x < max_x`
- Valid `y`: `0 <= y < max_y`

Your bot receives `max_x` and `max_y` from `/map_config` after selecting a game. Use those values for bounds checks.

Each land tile has:

- `terrain_id`
- `is_traversable`
- `resources`

Resource tiles are not traversable until they have been mined empty.

Example terrains:

| Terrain id | Name       | Move interval | Move energy |
| ---------- | ---------- | ------------: | ----------: |
| 0          | Grasslands |     200000 us |          40 |
| 1          | Hills      |     200000 us |          80 |
| 2          | Mountains  |     200000 us |         120 |

Example resources:

| Resource id | Name | Mine interval | Mine energy | Mine amount | Rarity |
| --- | --- | --: | --: | --: | --: |
| 0 | Granite | 400000 us | 200 | 20 | 0.7 |
| 1 | Vibranium | 400000 us | 200 | 20 | 0.2 |
| 2 | Adamantite | 800000 us | 400 | 20 | 0.2 |
| 3 | Unobtanium | 400000 us | 200 | 20 | 0.1 |

## Bots

There are two bot variants:

- `kFactoryBot`: stores win-condition resources and can build new mining bots.
- `kMiningBot`: mines resources from map tiles.

Both variants can move and scan. Only mining bots can mine. Only factory bots can build. Transfers can happen between your own bots.

Each bot update contains:

- `id`
- `player_id`
- `position`
- `variant`
- `current_energy`
- `current_job_id`
- `cargo`

## Energy

Energy rules come from `/map_config`. The main recharge and cap fields are:

- `max_bot_energy`: the maximum energy a bot can hold.
- `energy_recharge_interval`: how often bots recharge.
- `energy_recharge_per_interval`: how much energy is restored each recharge.

Action energy costs also come from `/map_config`:

- `action_scan_energy`: one-time energy cost for a scan job.
- `action_buildbot_energy`: one-time energy cost for a build job.
- `action_transfer_energy_per_interval`: energy cost per transfer interval.
- `move_energy_per_interval`: energy cost per movement interval, found inside each terrain config.
- `mine_energy_per_interval`: energy cost per mining interval, found inside each resource config.

Example energy values are maximum bot energy `1000`, recharge interval `640000 us`, and recharge amount `200`.

Energy recharges over time and is capped at `max_bot_energy`. Energy is not deducted evenly on every server tick. Instead, jobs are divided into action intervals or checkpoints. For move, mine, and transfer jobs, the bot pays the first interval's energy cost when the server accepts the job. When the job reaches a later checkpoint and still needs to continue, the server checks whether the bot can pay the next interval's energy cost. If it cannot, the job is cancelled with `kCancelledInsufficientEnergy`. Scan and build jobs currently pay their energy cost once when the job is accepted.

## Jobs And Updates

An action is the HTTP request your client sends when it wants a bot to do something, such as move, scan, mine, transfer, or build. If the server accepts the action, it usually creates a job. The HTTP response tells you whether the action was accepted and, if so, which job was created; it does not mean the work has already finished.

A job is the server-side work created by an accepted action. Jobs progress over time as the server ticks. The server advances jobs, recharges energy, applies completed work, and sends websocket updates when there are relevant changes for your player, such as bot state, job state, or newly revealed land. MiningBots is real-time, not turn-based: do not treat websocket messages as a fixed heartbeat or assume one command produces exactly one update. The next update reflects the current server state, not a replay of every internal tick.

Each bot can run one job at a time. A player can have many bots working in parallel, but your client should not issue a new action for an individual bot while that bot’s current_job_id is non-zero. Wait for that bot’s job to complete, fail, or be cleared before issuing its next action.

Job status values include:

- `kNotStarted`
- `kInProgress`
- `kReachedInterval`
- `kCompleted`
- `kCancelledInsufficientEnergy`
- `kCancelledPathBlocked`
- `kCancelledBotMovedTooFar`
- `kCancelled`

Clients receive websocket updates with:

- `bot_updates`
- `job_updates`
- `land_updates`

The normal loop for a bot is:

1. Receive updates.
2. Update local state.
3. Decide which idle bot should act.
4. Send an HTTP action request.
5. Wait for job and bot updates before issuing the next job for that bot.

The websocket is a live update stream, not a direct response channel for only your own commands. The server decides what state each player is allowed to see and sends those changes over the websocket. Treat updates, including `land_updates`, as authoritative whenever they arrive.

## Actions

### Move

Any bot can move. Moving sends a bot from its current position toward a target coordinate. Bots move so they can explore new parts of the map, reach resource tiles, bring mined resources back to a factory bot, position factories, or avoid getting stuck behind blocked terrain.

A move creates a job: the bot advances along the computed path over time rather than teleporting immediately.

Rules:

- Target must be inside the map.
- Target cannot be the bot's current tile.
- Bot must have no current job.
- Bot cannot move while another bot is transferring resources into it.
- Target does not need to have been scanned or revealed.
- The path is a straight Bresenham line from current position to target, followed one path step at a time.
- Moves into blocked tiles are rejected or cancelled.
- Move time and energy are based on the next tile's terrain.

Moving into unexplored territory is allowed. Your client may not know whether every tile along the path is traversable, but the server does.

Each movement checkpoint advances the bot by one tile along the computed path. The path is not Manhattan-only: a diagonal path step, such as from `(10, 10)` to `(11, 11)`, is one movement checkpoint rather than two separate orthogonal moves.

When the move request is accepted, the server checks the first tile on the path and charges the energy cost for entering that tile. If that first tile is blocked, the request is rejected and the bot does not move. As the bot reaches later movement checkpoints, the server checks the next tile before continuing. If the next tile is traversable and the bot has enough energy, the server charges the energy cost for entering that next tile and schedules the next movement interval, and so on.

Move cost and duration depend on the terrain of the tile the bot is about to enter, not the tile it is leaving. If the next tile is blocked, such as a resource tile that has not been mined empty, the move is cancelled with `kCancelledPathBlocked`. If the bot does not have enough energy to continue, the move is cancelled with `kCancelledInsufficientEnergy`.

In either cancellation case, the bot remains at the last position it successfully reached, and your client should use the resulting `bot_updates` and `job_updates` to update local state before choosing the next action.

### Scan

Any bot can scan. Scanning is the normal action players use to reveal map tiles. A scan does not move the bot. Your client chooses a target coordinate, and when the scan completes, the server reveals a square region centered on that coordinate, clipped to map boundaries, along with any enemy bots inside the revealed square. The target is the center of the area you want to reveal; it is not necessarily the bot's own position.

Whether a scan request is accepted depends on the bot, the target, and the match's scan configuration. The bot must have enough energy, the target must be inside the map, and the target must be within the configured max target distance from the bot's current position. The scan radius controls how far the revealed square extends around the target. The scan cost, duration, reveal radius, and max target distance come from `/map_config`.

Example scan rules:

- Cost: `400` energy
- Duration: `64000 us`
- Scan radius: `2`
- Max target distance: `10`

For example, if your bot is at `(29, 19)`, any in-bounds target coordinate within the configured max target distance may be valid. `scan 29 19` would scan an area centered on the bot's current tile, while `scan 28 19` would scan an area centered one tile to the left.

The HTTP response only confirms that the server accepted the scan and created a job. The revealed tiles and enemy bot sightings arrive later through websocket updates.

### Mine

Only `kMiningBot` can mine. Mining extracts resources from a resource tile into the mining bot's cargo. You mine because the win quota must eventually be collected in a factory bot.

Mine distance comes from the match configuration as `action_mine_max_distance` in `/map_config`. A typical mine distance may be `1`. Mining speed (`mine_interval`), energy cost (`mine_energy_per_interval`), and amount mined per interval (`mine_amount_per_interval`) come from the matching entry in `resource_configs`, also within the `/map_config` response.

Rules:

- Target tile must be inside the map.
- Target tile must be within mine distance of the bot.
- Requested resource id must exist on the target tile.
- Energy, interval, and amount per interval come from that resource's rules.
- Mining moves resources from land cargo to bot cargo.
- If a tile's resources are exhausted, it becomes traversable.

The request includes a `target_chunk` with the resource id and the amount the bot is trying to mine. Mining happens over one or more intervals. When the mine action is accepted, the bot pays the first interval's energy cost and the first mining checkpoint is scheduled `mine_interval` later. At each mining checkpoint, the server transfers up to `mine_amount_per_interval` from the target tile into the bot's cargo. If there is still more requested amount to mine and the source tile still contains that resource, the bot must pay another `mine_energy_per_interval` before the next interval is scheduled. The job completes when the requested amount has been mined or the source chunk is exhausted, so the total time is based on how many mining intervals are needed, and it can end earlier if the tile runs out.

### Transfer

Transfers move resources from one of your bots to another.

Transfer distance, interval, amount per interval, and energy per interval come from `/map_config` as `action_transfer_max_distance`, `action_transfer_interval`, `action_transfer_amount_per_interval`, and `action_transfer_energy_per_interval`.

Rules:

- Source bot must have no current job.
- Source and destination bots must both belong to you.
- Target position must be inside the map.
- Destination must be within transfer distance of the source.
- Example transfer distance is `1`.
- Source cargo must contain the requested resource id.
- Example transfer interval is `128000 us`.
- Example transfer amount is `60` per interval.
- Example transfer energy is `100` per interval.

For winning, mining bots usually transfer resources to a factory bot.

### Build Bot

Only `kFactoryBot` can build. Building lets a factory bot create an extra mining bot at the factory bot's current position. Extra mining bots can explore, mine, and transfer in parallel, which can make it much faster to collect the win quota once you can afford them.

Build duration, build energy, player bot limit, and build resource costs come from `/map_config` as `action_buildbot_interval`, `action_buildbot_energy`, `max_bots_per_player`, and `action_buildbot_resource_cost`.

Example build rules:

- Build creates a mining bot.
- Build energy: `1000`
- Build duration: `1024000 us`
- Maximum bots per player: `200`
- Mining-bot build cost: 50 Vibranium

## How The Game Starts And Ends

Players join the game and subscribe to updates. The game starts when enough players have subscribed. For local practice, a single subscribed player is enough; official matches may require more players depending on trainer setup.

When any player wins:

- Winners receive `kEndInWin`.
- Other players receive `kEndInLoss`.
- The game status becomes ended.
- Player sockets are closed.
