#!/bin/sh
# Run ONE solo match against the local mock and print wintime + wall seconds.
# Usage: solo.sh <label> [seed] [scale] [timeout_s] [density]
# Strategy env (MB_TRADE, MB_MARKET_PUMP, ...) and mock env (MOCK_TAX, ...)
# are inherited from the caller's environment.
set -u
DIR="$(cd "$(dirname "$0")/.." && pwd)"
LABEL="${1:-solo}"; SEED="${2:-42}"; SCALE="${3:-4}"; TMAX="${4:-240}"; DENS="${5:-dense}"
PORT=$((9100 + (SEED % 300)))
LOG="/tmp/mb_${LABEL}.log"; MLOG="/tmp/mock_${LABEL}.log"

pkill -9 -f "mock_server.py $PORT" >/dev/null 2>&1; sleep 0.3
MOCK_TIME_SCALE="$SCALE" PYTHONUNBUFFERED=1 /tmp/mbenv/bin/python "$DIR/mock_server.py" "$PORT" "$SEED" "$DENS" > "$MLOG" 2>&1 &
MP=$!; sleep 2
START=$(date +%s)
timeout "$TMAX" "$DIR/build-dir/mb-client" --allow-double-specify --disable-tls \
  --player-config="$DIR/config/player_config.json" \
  --server-config="$DIR/config/server_config.json" \
  --server-hostname=127.0.0.1 --server-port="$PORT" \
  --player-key=922612440 --player-name=group4 > "$LOG" 2>&1
EC=$?
ELAPSED=$(( $(date +%s) - START ))
kill -9 $MP >/dev/null 2>&1
WIN=$(grep -oE 'kEndIn[A-Za-z]+' "$LOG" | tail -1)
WT=$(python3 "$DIR/tools/wintime.py" "$LOG" 2>/dev/null | tail -1)
printf '%-16s %-11s wall=%ss exit=%s | %s\n' "$LABEL" "${WIN:-none}" "$ELAPSED" "$EC" "$WT"
