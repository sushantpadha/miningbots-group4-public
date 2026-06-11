# MiningBots Client Template

This repository is the C++ starter client for MiningBots participants. It builds an `mb-client` executable that reads a server config, reads a player config, joins an open game, subscribes to websocket updates, and provides a small place to start writing bot strategy.

Use the config pack or server details provided for your game. If you are running against a local MiningBots server with the default config, use `localhost:9003` with plain HTTP.

## Repository Layout

- `config/server_config.template.json`: placeholder server host, port, and TLS setting. Copy this to `server_config.json`.
- `config/player_config.template.json`: placeholder player and observer identity. Copy this to `player_config.json`.
- `config/server_config.json` and `config/player_config.json`: ignored working config files created from a provided config pack or from the templates.
- `startup.sh`: runs `build-dir/mb-client` with the working config files in `config/`.
- `src/` and `include/`: starter strategy code plus the shared HTTP/websocket client wrappers.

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
  zlib
```

Check:

```bash
cmake --version
clang++ --version
```

## Build

This repo uses `build-dir` rather than `build` because `startup.sh` expects that directory.

From the repository root on Ubuntu:

```bash
cmake -S . -B build-dir -DCMAKE_BUILD_TYPE=Release
cmake --build build-dir --target mb-client -j"$(nproc)"
```

From the repository root on macOS:

```bash
cmake -S . -B build-dir -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_PREFIX_PATH="$(brew --prefix)" \
  -DOPENSSL_ROOT_DIR="$(brew --prefix openssl@3)"
cmake --build build-dir --target mb-client -j"$(sysctl -n hw.ncpu)"
```

If CMake 4 reports compatibility warnings from vendored dependencies, the project already sets a compatibility floor when needed. If you still need to pass it explicitly, add:

```bash
-DCMAKE_POLICY_VERSION_MINIMUM=3.5
```

## Configure

`startup.sh` expects live working config files at `config/server_config.json` and `config/player_config.json`. Copy your provided config pack into `config/`, or copy the templates first and edit the values:

```bash
cp config/server_config.template.json config/server_config.json
cp config/player_config.template.json config/player_config.json
```

For a local server using the default MiningBots port, edit `config/server_config.json` to:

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

Replace the placeholder keys in `config/player_config.json` with the values assigned for your game. A player key lets this client join as a player; an observer key lets the client subscribe to observer data. Some config packs may omit observer access depending on the session rules.

## Run

Use the working config files:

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

Specify options as `--long-name=value` or `-short value`.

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

## First Smoke Test

Before changing strategy code, confirm the client can reach the server:

```bash
curl -sS http://localhost:9003/games
```

Then run the client with the matching config. A successful start should find an open game, join it, subscribe to updates, and begin printing client logs.

## Strategy Work

Use this repository as a base for your bot strategy. Keep config values and private keys out of strategy logic; prefer config files or command-line overrides so the same code can run locally, on the shared practice server, and during the official match.

The server is real-time. Accepted action requests create jobs; they do not mean the job has already finished. Read websocket updates before deciding what to do next.

## Troubleshooting

If configure fails to find dependencies, confirm the OS packages above are installed. On macOS, rerun CMake with `-DOPENSSL_ROOT_DIR="$(brew --prefix openssl@3)"`.

If `./startup.sh` says the executable is missing, build into `build-dir` rather than `build`.

If the client cannot connect, make sure the server host, port, and TLS flag match the config pack. Plain HTTP servers use `--disable-tls`; HTTPS/WSS servers use `--enable-tls`.

If joining fails, confirm the `player_key` exists in the target server's `player_keys.json`. If observer setup fails, confirm the `observer_key` exists in the target server's `observer_keys.json`, or ask trainers whether participants are supposed to have observer access.
