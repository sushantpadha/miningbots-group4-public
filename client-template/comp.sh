#!/usr/bin/env bash
# COMPETITION runner. Plays whatever game is live and NEVER gives up:
#  - NEVER restarts the game (organisers control it — we just compete).
#  - A slow server is fine; we keep playing (slow != stop).
#  - If the client ever exits (crash / disconnect / game cycle), relaunch it
#    immediately so we're always in the match.
# Stop with: pkill -9 -x mb-client   (or Ctrl-C this script).
#
# Comp defaults: key 3992889886, port 35010. Override via env:
#   KEY=... PORT=... HOST=... NAME=... bash comp.sh
set -u
cd "/media/hp/New Volume4/Programming/LearnCpp/miningbots-group4/client-template"
BIN=build-dir/mb-client
LOG=${LOG:-/dev/null}   # no log file by default; set LOG=/path to keep one
KEY=${KEY:-3992889886}
NAME=${NAME:-"The Rizzler"}
HOST=${HOST:-trainers.tnkr.be}
PORT=${PORT:-35010}

# Silence the terminal: ALL output (status + client) goes to $LOG, which is
# /dev/null by default. Set LOG=/path to capture it instead.
exec >>"$LOG" 2>&1

# SINGLETON: kill any mb-client already running so launches can't STACK. Multiple
# clients on one player key fire conflicting commands at the same bots (the adv
# miner never gets built, etc). Only ONE client may control our key at a time.
if pgrep -x mb-client >/dev/null; then
  echo "killing existing mb-client (singleton) ..."
  pkill -9 -x mb-client; sleep 2
fi

# PROVEN CONFIG: the no-trade baseline. Issuing ANY market trade freezes the game
# (2026-06-17 controlled A/B: no-trade won 8/8 clean k20~4170; every trade game
# froze after 25-49 buys — see docs/strategies.md). Force trading OFF here so a
# stray shell env var (MB_BUY_SILICON=1 etc.) can't sabotage the match.
export MB_TRADE=0 MB_BUY_SILICON=0 MB_BUY_INTERMEDIATES=0 MB_MARKET_PUMP=0 MB_PARALLEL_ASM=0
# scout_buff / relocate_early: mock A/B (2026-06-18) showed both are safe no-ops
# — scout never gets surplus Steel to fire, and the factory's existing demand-
# centroid relocation already closes the haul (k20 flat 30x30 -> 60x60-far). Off.
export MB_SCOUT_BUFF=0 MB_RELOCATE_EARLY=0
# holding_aware / silicon_assist: mock A/B on REAL recipes+prices+tax (2026-06-18)
# — holding-aware throttle is +41% slower on a winnable map; buying Silicon never
# beats the advanced miner (market too slow, trips the holding tax). Both off.
export MB_HOLDING_AWARE=0 MB_SI_ASSIST=0

# Write a comp-specific server config (keeps the test config on its own port).
SC=config/server_config_comp.json
printf '{ "hostname": "%s", "port": %s, "security": false }\n' "$HOST" "$PORT" > "$SC"
echo "COMP runner: name=$NAME key=$KEY server=$HOST:$PORT — playing until killed. log=$LOG"

i=0
while true; do
  i=$((i+1))
  echo "[$(date '+%H:%M:%S')] launch #$i"
  "$BIN" --allow-double-specify --disable-tls \
    --player-config=config/player_config.json \
    --server-config="$SC" \
    --player-key="$KEY" --player-name="$NAME" >>"$LOG" 2>&1
  echo "[$(date '+%H:%M:%S')] client exited (code $?) — relaunching in 2s"
  sleep 2
done
