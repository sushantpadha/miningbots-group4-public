# MiningBots Console Client

The MiningBots console client is an interactive client for joining a MiningBots server, inspecting game state, and sending player actions without hand-writing HTTP requests.

The checked-in config points at `localhost:9003` with plain HTTP. If you are connecting to another server, use the hostname, port, TLS setting, player key, and observer key provided for that server.

## Repository Layout

- `config/server_config.json`: default server host, port, and TLS setting.
- `config/player_config.json`: placeholder player and observer identity. Replace the keys before connecting to a real server.
- `startup.sh`: runs `build/mb-client` with the checked-in config files.
- `src/` and `include/`: console command handling plus the shared HTTP/websocket client wrappers.

## Dependencies

The project requires a C++20 compiler, CMake `3.28` or newer, and internet access during CMake configure because several C++ libraries are downloaded with `FetchContent`.

On Ubuntu 24.04:

```bash
sudo apt update
sudo apt install -y \
  build-essential \
  ca-certificates \
  cmake \
  git \
  libboost-program-options-dev \
  libreadline-dev \
  libssl-dev \
  nlohmann-json3-dev \
  zlib1g-dev
```

Check:

```bash
cmake --version
g++ --version
```

On macOS with Homebrew:

```bash
brew install \
  boost \
  cmake \
  nlohmann-json \
  openssl@3 \
  readline \
  zlib
```

Check:

```bash
cmake --version
clang++ --version
```

## Build

From the repository root on Ubuntu:

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --target mb-client -j"$(nproc)"
```

From the repository root on macOS:

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_PREFIX_PATH="$(brew --prefix)" \
  -DOPENSSL_ROOT_DIR="$(brew --prefix openssl@3)"
cmake --build build --target mb-client -j"$(sysctl -n hw.ncpu)"
```

If CMake 4 reports compatibility warnings from vendored dependencies, the project already sets a compatibility floor when needed. If you still need to pass it explicitly, add:

```bash
-DCMAKE_POLICY_VERSION_MINIMUM=3.5
```

## Configure

Set `config/server_config.json` to the server you want to connect to. For a local server using the default MiningBots port:

```json
{
  "hostname": "localhost",
  "port": 9003,
  "security": false
}
```

For a TLS-enabled server on the same host and port:

```json
{
  "hostname": "localhost",
  "port": 9003,
  "security": true
}
```

Replace the placeholder keys in `config/player_config.json` with values from the server-side `player_keys.json` and `observer_keys.json`. Do not use observer keys in participant handouts unless the participant is supposed to have observer access.

## Run

Use the checked-in config files:

```bash
./startup.sh --disable-tls
```

Or override the connection details without editing files:

```bash
./startup.sh \
  --disable-tls \
  --server-hostname=localhost \
  --server-port=9003 \
  --player-name=TeamName \
  --observer-name=TeamNameObserver \
  --player-key=<player-key> \
  --observer-key=<observer-key>
```

Use `--enable-tls` instead of `--disable-tls` only when the target server is actually reachable over HTTPS/WSS.

## Arguments

Specify options as `--long-name=value` or `-short value`. Short names cannot be grouped together.

| Long name | Short name | Description |
| --- | --- | --- |
| `--player-key` | `-kp` | Player key, overriding `player_config.json`. |
| `--observer-key` | `-ko` | Observer key, overriding `player_config.json`. |
| `--player-name` | `-np` | Player name, overriding `player_config.json`. |
| `--observer-name` | `-no` | Observer name, overriding `player_config.json`. |
| `--server-hostname` | `-s` | Server hostname, overriding `server_config.json`. |
| `--server-port` | `-p` | Server port, overriding `server_config.json`. |
| `--server-config` | `-cs` | Path to another `server_config.json`. |
| `--player-config` | `-cp` | Path to another `player_config.json`. |
| `--enable-tls` | | Use HTTPS/WSS. |
| `--disable-tls` | | Use HTTP/WS. |

## First Manual Game Loop

Once the console client starts, it should find an open game, join it, subscribe to updates, and show a prompt. Start by inspecting the game state:

```text
show game current
show map_config
show bot all
show player current
```

Look for a current game id, the active map configuration, one factory bot, and your mining bots. Bot ids and positions are the main details you need for manual actions. If no bots appear yet, wait a few seconds and run `show bot all` again. Some games start only after enough joined players subscribe.

Pick one mining bot id from `show bot all` and set it as the active bot:

```text
bot_id <BOT_ID>
```

Check the active bot's current position:

```text
show bot active
```

Then scan that position. For example, if the active bot's position is `{"x": 29, "y": 19}`, run:

```text
scan 29 19
```

Scanning does not move the bot. It asks the bot to scan an area centered on the target square. The target square must be within scan range of the bot, but it does not have to be the bot's current position. For example, if your bot is at `(29, 19)`, both `scan 29 19` and `scan 28 19` can be valid; the second command scans an area centered one tile to the left.

After you submit `scan`, the HTTP request only confirms that the server accepted the action and created a job. The result of the scan arrives later through websocket updates.

MiningBots is real-time, not turn-based: the server ticks regularly, advances jobs and energy recharge, and sends a `kTickUpdate` only when there are relevant changes for your player, such as bot state, job state, or newly revealed land. Do not treat websocket messages as a fixed heartbeat or assume one command produces exactly one update. A `kTickUpdate` could arrive even without any command issued. Each update reflects the current server state, not a replay of every internal tick.

The important lines after a scan look like this:

```text
Request: {"game_id":...,"bot_id":605564521,"target_position":{"x":28,"y":19}}
```

The console sent a scan request for bot `605564521`, centered on `(28, 19)`.

```json
{ "job_id": 4095636978 }
```

The server accepted the action and created job `4095636978`.

```json
{
  "update_type": "kTickUpdate",
  "bot_updates": [
    {
      "position": { "x": 29, "y": 19 },
      "current_energy": 600,
      "current_job_id": 4095636978
    }
  ],
  "job_updates": [
    {
      "id": 4095636978,
      "action": "kScan",
      "status": "kNotStarted",
      "target_position": { "x": 28, "y": 19 }
    }
  ],
  "land_updates": []
}
```

This tick shows the bot still at `(29, 19)`, with energy spent and the scan job attached. The job may appear as `kNotStarted` briefly before it completes.

```json
{
  "update_type": "kTickUpdate",
  "bot_updates": [
    {
      "position": { "x": 29, "y": 19 },
      "current_energy": 600,
      "current_job_id": 4095636978
    }
  ],
  "job_updates": [
    { "id": 4095636978, "action": "kScan", "status": "kCompleted" }
  ],
  "land_updates": [
    {
      "position": { "x": 28, "y": 19 },
      "terrain_id": 0,
      "is_traversable": true
    }
  ]
}
```

This is the useful scan result: `land_updates` contains newly revealed map tiles. Scanning is the normal player action for revealing tiles, but clients should treat `land_updates` as authoritative whenever they arrive. The server owns visibility and can queue land updates for reasons other than a scan, such as a mined resource tile changing.

```json
{
  "update_type": "kTickUpdate",
  "bot_updates": [
    {
      "position": { "x": 29, "y": 19 },
      "current_energy": 1000,
      "current_job_id": 0
    }
  ],
  "job_updates": [],
  "land_updates": []
}
```

Later ticks may have no job or land updates. They still matter: here `current_job_id: 0` means the bot is idle, and `current_energy` shows the bot has recharged. These later websocket updates can arrive even when you did not send another request, because server ticks continue to advance jobs, clear completed jobs, recharge energy, and publish any queued state changes.

Run `show bot active` again after the scan completes. The active bot should briefly have a current job, then become idle again. If you are watching the game in the frontend, the map should update to show the newly revealed area around the scan target.

After a scan, try a nearby move:

```text
move <NEARBY_X> <NEARBY_Y>
```

Use the same pattern for other actions: inspect the relevant bot and map state, send one action for an idle active bot, then read the following websocket updates before deciding what to do next.

## Command Reference

The walkthrough above uses the most common inspection and action commands. This section collects the prompt commands for quick reference after you have completed the first manual loop.

Useful inspection commands:

```text
show game current
show map_config
show bot all
show player current
show bot active
```

Action commands use the active bot. Set it with `bot_id` before sending actions:

```text
bot_id <bot_id>
move <x> <y>
scan <x> <y>
mine <x> <y> <resource> <amount>
transfer <target_bot> <target_x> <target_y> <resource> <amount>
build_bot <type>
```

`build_bot <type>` uses `0` for a factory bot and `1` for a mining bot. The active bot must be a factory bot.

Protected commands require `sudo_mode` so they are not run accidentally:

```text
sudo_mode
restart_game
```

`restart_game` will cause the console client to quit. On competition servers, restart is normally disabled by server config.

## Exiting

Type `quit`, `exit`, or press `Ctrl+D`. If `sudo_mode` is enabled, `exit` leaves sudo mode first; use `exit force` to quit immediately. Press `Ctrl+C` to clear the current input buffer, similar to a shell.

## Troubleshooting

If configure fails to find dependencies, confirm the OS packages above are installed. On macOS, rerun CMake with `-DOPENSSL_ROOT_DIR="$(brew --prefix openssl@3)"`.

If the client cannot connect, confirm the server is reachable:

```bash
curl -sS http://localhost:9003/games
```

Use exactly one of `--disable-tls` or `--enable-tls` to match the server. Plain HTTP servers use `--disable-tls`; HTTPS/WSS servers use `--enable-tls`.

If joining fails, confirm the `player_key` exists in the target server's `player_keys.json`. If observer websocket setup fails, confirm the `observer_key` exists in the target server's `observer_keys.json`.
