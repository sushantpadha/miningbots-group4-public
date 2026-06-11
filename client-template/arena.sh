#!/bin/sh
# Test harness: restart the team game and launch 3 labeled clients.
# Usage: arena.sh <binA> <binB> <binC>
# Each bin runs with a fixed player key/name and logs to /tmp/mb_<name>.log.
# Names: a, b, c. Pass the same binary for self-play or different for A/B.
set -e
HOST=trainers.tnkr.be
PORT=35001
DIR="$(cd "$(dirname "$0")" && pwd)"
PC="$DIR/config/player_config.json"
SC="$DIR/config/server_config.json"
KEYS_a=1993199023
KEYS_b=3456024520
KEYS_c=3679553313

# Match a flag only the running clients carry (not this script's own args).
pkill -9 -f 'allow-double-specify' 2>/dev/null || true
sleep 1
GID=$(curl -sS -m5 "http://$HOST:$PORT/games" | grep -oE '"game_id":[0-9]+' | head -1 | grep -oE '[0-9]+')
echo "restarting game $GID ..."
curl -sS -m5 -X POST "http://$HOST:$PORT/restart_game?game_id=$GID" >/dev/null
sleep 1
NEW=$(curl -sS -m5 "http://$HOST:$PORT/games")
echo "new game: $NEW"

run() { # bin name key
  "$1" --allow-double-specify --disable-tls --player-config="$PC" \
       --server-config="$SC" --player-key="$3" --player-name="$2" \
       > "/tmp/mb_$2.log" 2>&1 &
  echo "launched $2 ($1) pid $!"
}
run "$1" a "$KEYS_a"
run "$2" b "$KEYS_b"
run "$3" c "$KEYS_c"
echo "running."
