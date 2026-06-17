#!/bin/sh
# Restart the local mock then run ONE solo client (foreground). MB_* strategy
# env is inherited. Usage: run1.sh <label> [port] [timeout_s]
set -u
DIR="$(cd "$(dirname "$0")/.." && pwd)"
LABEL="${1:-run}"; PORT="${2:-9300}"; TMAX="${3:-220}"
# Kill any stray client first: a lingering client shares our player-key, so it
# joins as the SAME player_id and fights over the same bots -> gridlock (peak 0).
pkill -9 -x mb-client >/dev/null 2>&1; sleep 1
curl -s -X POST "localhost:$PORT/restart_game?game_id=1" >/dev/null 2>&1
sleep 0.5
START=$(date +%s)
timeout "$TMAX" "$DIR/build-dir/mb-client" --allow-double-specify --disable-tls \
  --player-config="$DIR/config/player_config.json" \
  --server-config="$DIR/config/server_config.json" \
  --server-hostname=127.0.0.1 --server-port="$PORT" \
  --player-key=922612440 --player-name=group4 > "/tmp/mb_$LABEL.log" 2>&1
EC=$?; W=$(( $(date +%s) - START ))
WIN=$(grep -oE 'kEndIn[A-Za-z]+' "/tmp/mb_$LABEL.log" | tail -1)
printf '%-14s %-11s wall=%ss exit=%s | ' "$LABEL" "${WIN:-none}" "$W" "$EC"
python3 "$DIR/tools/wintime.py" "/tmp/mb_$LABEL.log" 2>/dev/null | tail -1