#!/bin/bash
# Shared-map self-play arena on the faithful mock (real config + tax). ONE mock,
# N same-binary clients contending for the SAME resource pool (unlike mock_lab's
# isolated games) — so contention exposes the underperforming spawn/instance.
# Reports each instance's peak + k20 and flags the laggard for log analysis.
#
# Usage: tools/mock_arena.sh [seed] [layout] [scale] [mapsize] [nplayers]
set +e
DIR="$(cd "$(dirname "$0")/.." && pwd)"
PY=/tmp/mbenv/bin/python
BIN="$DIR/build-dir/mb-client"
PC="$DIR/config/player_config.json"; SC="$DIR/config/server_config.json"
SEED="${1:-42}"; LAYOUT="${2:-dense}"; SCALE="${3:-6}"; MAPSZ="${4:-50}"; NP="${5:-4}"
export MOCK_TAX="${MOCK_TAX:-1}" MOCK_W="$MAPSZ" MOCK_H="$MAPSZ" MOCK_MIN_PLAYERS="$NP"
KEYS=(1993199023 3456024520 3679553313 3804055351)
NAMES=(a b c d)
PORT=9400

pkill -9 -f mock_server.py 2>/dev/null; pkill -9 -x mb-client 2>/dev/null; sleep 1
MOCK_TIME_SCALE=$SCALE PYTHONUNBUFFERED=1 "$PY" "$DIR/mock_server.py" $PORT "$SEED" "$LAYOUT" >/tmp/arena_mock.log 2>&1 &
sleep 2
for i in $(seq 0 $((NP-1))); do
  "$BIN" --allow-double-specify --disable-tls --player-config="$PC" --server-config="$SC" \
    --server-hostname=127.0.0.1 --server-port=$PORT \
    --player-key=${KEYS[$i]} --player-name=${NAMES[$i]} >/tmp/arena_${NAMES[$i]}.log 2>&1 &
done

START=$(date +%s)
while :; do
  sleep 4
  grep -lq kEndInWin /tmp/arena_*.log 2>/dev/null && break
  [ $(( $(date +%s)-START )) -ge "${TMAX:-300}" ] && { echo "TIMEOUT"; break; }
done
echo "=== mock_arena (seed $SEED, $LAYOUT, scale $SCALE, ${MAPSZ}x${MAPSZ}, $NP players, tax=$MOCK_TAX) wall $(( $(date +%s)-START ))s ==="
for i in $(seq 0 $((NP-1))); do
  n=${NAMES[$i]}; f=/tmp/arena_$n.log
  end=$(grep -oE 'kEndIn[A-Za-z]+' "$f" | tail -1)
  peak=$(grep -oE '"id": ?10, ?"amount": ?[0-9]+' "$f" | grep -oE '[0-9]+$' | sort -n | tail -1)
  k=$(python3 "$DIR/tools/wintime.py" "$f" 2>/dev/null | grep -oE 'k1=[0-9]+ k10=[0-9—]+ k20=[0-9—]+')
  held=$(grep -oE '"variant": ?"kFactoryBot"[^]]*"cargo": ?\[[^]]*\]' "$f" | tail -1 | grep -oE '"amount": ?[0-9]+' | grep -oE '[0-9]+' | paste -sd+ | bc 2>/dev/null)
  printf '%s end=%-10s peak=%-3s %s held=%s\n' "$n" "${end:-RUN}" "${peak:-0}" "${k:-?}" "${held:-?}"
done
pkill -9 -f mock_server.py 2>/dev/null; pkill -9 -x mb-client 2>/dev/null; true
