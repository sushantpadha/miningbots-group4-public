# Playing On A Practice Server

You can test your code with a practice server before an official match. Use this to confirm your client can connect, try individual actions, reproduce bugs, compare strategy changes, and build small maps that exercise one behavior at a time.

## What Practice Controls Do

Practice controls sit alongside the normal bot API. Your bot still uses the same flow described in the [Bot HTTP API](bot-http-api.md) and [Bot Websocket API](bot-websocket-api.md): list games, read match configuration, join, subscribe, and send actions.

The extra practice controls are:

- Restart a practice game to get a clean run.
- Restart with a custom map, if that workflow is enabled for your practice server.

There is currently no participant API for changing the core rules of a running server, such as win condition, action timings, resource rarity, starting bot counts, energy recharge, or build costs. Read those values from `/map_config`. If you want a practice server with different rules for a specific experiment, ask an instructor.

## Monitor the Practice Game

Your instructors may provide a frontend URL for watching a practice or competition game in a browser. Open that URL to observe the map, bots, resources, and live updates while your client is running.

The frontend is an observer. It does not start games, stop games, restart games, join as your bot, or send actions for you. Use your bot client or console client for game actions, and use the practice controls below for restart workflows when they are enabled.

## Restart A Practice Game

Restart ends the selected game and creates a fresh game on the same practice server.

Use restart only on your own team practice server, or on a shared server where instructors have said restart is allowed. Restarting a shared practice game can interrupt other teams.

The console client exposes restart as:

```text
sudo_mode
restart_game
```

The raw HTTP shape is:

```http
POST /restart_game?game_id=<json-number>
```

After a restart succeeds, list games again with `GET /games`, choose the new game, join it, and open a fresh websocket subscription. Do not keep using the old `game_id`, old `player_id`, or old websocket connection.

If restart returns an error such as `debug mode disabled`, that server does not allow restart. Use the practice server assigned by your instructors.

## Restart With A Custom Map

Some practice servers allow restart with a custom map:

```http
POST /restart_game?game_id=<json-number>&create_map_request=<json>
```

Custom maps are useful when you want to:

- Test pathing around blocked tiles.
- Reproduce a bug from a previous run.
- Compare two strategy versions from the same starting scenario.
- Build a small map for testing scan, mine, transfer, and build loops.

The `create_map_request` JSON contains:

```json
{
  "map_max_x": 10,
  "map_max_y": 10,
  "start_positions": [{ "x": 0, "y": 0 }],
  "map": [
    "          ",
    "   XXX    ",
    "          ",
    "          ",
    "          ",
    "          ",
    "          ",
    "          ",
    "          ",
    "          "
  ]
}
```

Request rules:

- `map_max_x` is the map width.
- `map_max_y` is the map height.
- `map` must contain exactly `map_max_y` rows.
- Each row must contain exactly `map_max_x` characters.
- `start_positions` must contain at least one valid map position.
- The JSON must be URL-encoded when sent as a query parameter.

Map characters:

| Character | Meaning |
| --- | --- |
| Space | Empty traversable land. |
| `X` | Generated resource land. |
| `G` | Special granite resource land. |
| `1` | Special Vibranium resource land. |

The raw endpoint is low-level. It restarts the whole game, takes a large JSON object in a query parameter, and has limited validation. If your instructors provide a helper script or practice portal, prefer that over hand-building the URL yourself.

Your actual starting bots and starting position are still reported by websocket `bot_updates` after you join. Do not assume a custom map removes the need to read server updates.

## Good Practice Habits

Use practice servers to build confidence in one layer at a time:

- First, confirm your client can list games, read `/map_config`, join, and subscribe.
- Then, use the console client to try scan, move, mine, transfer, and build requests by hand.
- Next, encode those actions in your bot and test them on a clean restart.
- Use custom maps for focused scenarios, but also run against generated maps so your strategy does not overfit.
- Before an official match, switch to the competition endpoint your instructors provide and confirm your client is not still pointed at practice.

Practice servers are for learning and debugging. Official matches should be treated as unknown unless instructors announce a specific map or rule change.
