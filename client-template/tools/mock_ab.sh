#!/bin/bash
# Clean A/B on the local mock: one ISOLATED mock per config (same seed => same
# map, no inter-player resource contention), one solo client each, in parallel.
# Reports k20 (tick of the 20th Rocket Part) per config via wintime.py.
#
# Usage: tools/mock_ab.sh [seed] [layout] [scale]
# Configs are the (name, env) pairs below — edit to taste.
set +e
DIR="$(cd "$(dirname "$0")/.." && pwd)"
PY=/tmp/mbenv/bin/python
BIN="$DIR/build-dir/mb-client"
PC="$DIR/config/player_config.json"; SC="$DIR/config/server_config.json"
SEED="${1:-42}"; LAYOUT="${2:-dense}"; SCALE="${3:-5}"
KEY=1993199023   # any valid mock key; each game is its own server so reuse is fine

names=(base scout reloc both)
envs=("" "MB_SCOUT_BUFF=1" "MB_RELOCATE_EARLY=1" "MB_SCOUT_BUFF=1 MB_RELOCATE_EARLY=1")
ports=(9101 9102 9103 9104)

pkill -9 -f mock_server.py 2>/dev/null; pkill -9 -x mb-client 2>/dev/null; sleep 1
for i in 0 1 2 3; do
  MOCK_TIME_SCALE=$SCALE MOCK_MIN_PLAYERS=1 PYTHONUNBUFFERED=1 \
    "$PY" "$DIR/mock_server.py" ${ports[$i]} "$SEED" "$LAYOUT" >/tmp/mockab_${names[$i]}.log 2>&1 &
done
sleep 2
for i in 0 1 2 3; do
  env ${envs[$i]} "$BIN" --allow-double-specify --disable-tls \
    --player-config="$PC" --server-config="$SC" \
    --server-hostname=127.0.0.1 --server-port=${ports[$i]} \
    --player-key=$KEY --player-name=${names[$i]} >/tmp/mbab_${names[$i]}.log 2>&1 &
done

START=$(date +%s)
while :; do
  sleep 4
  done=1
  for n in "${names[@]}"; do grep -lq 'kEndIn' /tmp/mbab_$n.log 2>/dev/null || done=0; done
  [ $done -eq 1 ] && break
  [ $(( $(date +%s)-START )) -ge "${TMAX:-300}" ] && { echo "TIMEOUT"; break; }
done
echo "=== A/B results (seed $SEED, $LAYOUT, scale $SCALE), wall $(( $(date +%s)-START ))s ==="
for i in 0 1 2 3; do
  n=${names[$i]}; f=/tmp/mbab_$n.log
  end=$(grep -oE 'kEndIn[A-Za-z]+' "$f" | tail -1)
  wt=$(python3 "$DIR/tools/wintime.py" "$f" 2>/dev/null | tail -1)
  printf '%-6s env=[%-32s] end=%-10s %s\n' "$n" "${envs[$i]}" "${end:-none}" "$wt"
done
pkill -9 -f mock_server.py 2>/dev/null; pkill -9 -x mb-client 2>/dev/null
