# MiningBots Mumbai 2026 Participant Pack

Welcome to MiningBots. You are writing a bot client that connects to a practice or competition server, receives live game updates, and sends actions for your bots. The server hosts the game; your code decides how to explore, mine, move resources, build more bots, and race other teams to the match goal.

This repository contains the participant docs, the interactive console client, and the C++ starter client template.

## Start Here

Read these in order:

1. [Game guide](docs/game-guide.md): the rules of the game, what your bots can do, how energy works, how jobs progress, and how wins are decided.
1. [Console client](console-client/README.md): use the console as a practice tool for connecting to your server, inspecting the game, trying actions by hand, and reproducing small custom-map scenarios before writing the same logic in code. The console client is a helper, not the source of truth for the competition rules; prefer the live server response and these participant docs when behavior differs.
1. [Client template](client-template/README.md): this is starter scaffolding for your competition bot; confirm it can connect, join, subscribe, and receive updates before you change strategy code. The template is meant to get you moving faster, but your team still owns bot state tracking, strategy correctness, and any fixes or changes you make to the starter code.
1. [Bot HTTP API](docs/bot-http-api.md): the request lifecycle for listing games, reading match configuration, joining, and sending actions.
1. [Bot Websocket API](docs/bot-websocket-api.md): the `/update` stream your bot uses to receive bot, job, and map updates.
1. [Playing on a practice server](docs/practice-server.md): watching, restarting, and custom-map workflows that may be available on practice servers.

## Server Information

For the shared test server, edit the console client and starter client config files to use:

```json
{
  "hostname": "trainers.tnkr.be",
  "port": 35000,
  "security": false
}
```

The shared test server uses plain HTTP and websockets, so run the provided C++ clients with `--disable-tls`.

Your instructors will give you the player name and player key to put in `player_config.json`. If your instructors provide an observer key for a practice session, put that in the same config file for tools that need observer access.

Team practice servers may use different ports and different keys. Use the hostname, port, and keys your instructors give you for your assigned team practice server.

## First Bot Milestone

A first bot does not need to be clever. It should prove that your client can complete the basic game loop:

1. Find a game.
1. Join with your player key.
1. Subscribe to websocket updates.
1. Track your own bots from `bot_updates`.
1. Scan nearby unknown tiles.
1. Move toward a known useful resource.
1. Mine that resource.
1. Transfer cargo to a factory bot.

Start with a strategy that avoids building new bots until the scan/move/mine/transfer loop works reliably. The first useful pattern is:

- If a bot has a non-zero `current_job_id`, wait for updates instead of issuing another idle-only action.
- If a mining bot has cargo, move it toward a factory bot and transfer when close enough.
- If a mining bot has no cargo and knows a needed resource tile, move toward it or mine it when close enough.
- If there is no known resource target, scan around the frontier of what you know.
- Treat websocket updates as the source of truth for bot position, energy, cargo, job state, and revealed map tiles.

Once that works, improve one piece at a time: frontier scanning, pathing around blocked resource tiles, resource priority from the win condition, better return-to-factory thresholds, and eventually building extra mining bots when the cost is likely to pay back.

## Strategy State To Track

Most bots become easier to reason about if you keep local tables for:

- Your bots by `bot_id`.
- Factory bot ids and mining bot ids.
- Known land by `(x, y)` position.
- Known resource tiles by resource id and amount.
- Current jobs by `job_id`.
- Which bot owns each job.

These tables do not replace server state. They are your local working memory, updated from `/map_config`, HTTP action responses, and websocket updates.

## Information You Will Need

Your team should receive or confirm the following information from your instructors before connecting a client:

| Item | What It Is For | Notes |
| --- | --- | --- |
| Server hostname and port | The host your practice clients connect to. | Each team should receive its own practice server endpoint so you can restart games without affecting other teams. |
| Frontend URL | The browser page for watching the game. | This may be a shared observer frontend or a team-specific frontend configured for your practice server. |
| Player key | Your private key for joining as a player, subscribing to `/update`, and sending actions. | Keep this to your team. |
| Server security mode and certificate (if needed) | Whether the practice server uses plain `http`/`ws` or secure `https`/`wss`. | In the provided C++ clients this maps to `security: false` or `security: true`. |

The provided client template and console client expect these values to be populated in their respective config files. Treat those clients as editable tools: they may include simplifying assumptions or rough edges, and robust competition bots should validate important behavior against server updates.

## What To Expect

MiningBots is real-time, not turn-based. Your bot sends HTTP action requests, and the server reports progress later through websocket updates. A request being accepted means the server created a job; it does not mean the job has already finished.

Do not hard-code match details such as map size, starting bots, energy settings, resource ids, or win quota. Read the active game state and match configuration from the server, then keep your local state updated from websocket messages.

Official matches will disable practice controls such as restart and custom maps. Use those tools to learn and debug, but make sure your strategy can handle unknown maps and live opponents.
