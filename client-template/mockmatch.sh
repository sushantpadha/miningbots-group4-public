#!/bin/sh
# Run one full match on the local mock server and print results.
# Usage: mockmatch.sh <binA> <binB> <binC> [seed] [timeout_s]
# Logs: /tmp/mb_{a,b,c}.log, /tmp/mock_server.log
set -u
DIR="$(cd "$(dirname "$0")" && pwd)"
PC="$DIR/config/player_config.json"
SC="$DIR/config/server_config.json"
SEED="${4:-42}"
TMAX="${5:-180}"
DENSITY="${6:-dense}"

pkill -f mock_server.py >/dev/null 2>&1
pkill -9 -f 'allow-double-specify' >/dev/null 2>&1
sleep 1
PYTHONUNBUFFERED=1 /tmp/mbenv/bin/python "$DIR/mock_server.py" 9003 "$SEED" "$DENSITY" > /tmp/mock_server.log 2>&1 &
MOCKPID=$!
sleep 2

i=0
for kn in "1993199023:a" "3456024520:b" "3679553313:c"; do
  k=${kn%%:*}; n=${kn##*:}
  i=$((i+1))
  eval "BIN=\$$i"
  "$BIN" --allow-double-specify --disable-tls --player-config="$PC" \
    --server-config="$SC" --server-hostname=127.0.0.1 --server-port=9003 \
    --player-key="$k" --player-name="$n" > "/tmp/mb_$n.log" 2>&1 &
done

START=$(date +%s)
while :; do
  sleep 3
  if grep -q kEndInWin /tmp/mb_a.log /tmp/mb_b.log /tmp/mb_c.log 2>/dev/null; then break; fi
  NOW=$(date +%s)
  if [ $((NOW - START)) -ge "$TMAX" ]; then echo "TIMEOUT after ${TMAX}s (no winner)"; break; fi
done
ELAPSED=$(( $(date +%s) - START ))

pkill -9 -f 'allow-double-specify' >/dev/null 2>&1
kill -9 "$MOCKPID" >/dev/null 2>&1

for n in a b c; do
  f="/tmp/mb_$n.log"
  end=$(grep -oE 'kEndIn[A-Za-z]+' "$f" | tail -1)
  cargo=$(grep -oE '"variant": "kFactoryBot"[^]]*"cargo": \[[^]]*\]' "$f" | tail -1 \
          | grep -oE '"id": [0-9]+, "amount": [0-9]+' | tr '\n' ' ')
  builds=$(grep -c '"action": "kBuildBot", "status": "kCompleted"' "$f")
  crash=$(grep -cE 'terminate|Aborted' "$f")
  printf '%s end=%-10s builds=%s crash=%s factory=[%s]\n' "$n" "${end:-none}" "$builds" "$crash" "$cargo"
done
echo "match wall time: ${ELAPSED}s (seed $SEED)"
