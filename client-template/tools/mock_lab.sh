#!/bin/bash
# Config-driven A/B on the local mock with REAL server config (live_map_config +
# live_trade_config) and the holding tax ON. Each config runs in its OWN isolated
# mock (same seed => same map, no cross-player contention), one solo client, in
# parallel. Reports k20 (tick of 20th Rocket Part) + final factory holdings.
#
# Usage: tools/mock_lab.sh [seed] [layout] [scale] [mapsize]
# Configs: set CONFIGS env to newline-separated "name|ENV=v ENV=v" lines.
#   Default sweeps basic-miner counts (cap-raise + haul throughput test).
# Tax: MOCK_TAX defaults 1 here (pass MOCK_TAX=0 to disable for a no-tax control).
set +e
DIR="$(cd "$(dirname "$0")/.." && pwd)"
PY=/tmp/mbenv/bin/python
BIN="$DIR/build-dir/mb-client"
PC="$DIR/config/player_config.json"; SC="$DIR/config/server_config.json"
SEED="${1:-42}"; LAYOUT="${2:-dense}"; SCALE="${3:-6}"; MAPSZ="${4:-50}"
KEY=1993199023
export MOCK_TAX="${MOCK_TAX:-1}"
export MOCK_W="$MAPSZ" MOCK_H="$MAPSZ"

CONFIGS="${CONFIGS:-$(cat <<'EOF'
m1|MB_BASIC_MINERS=1
m3|MB_BASIC_MINERS=3
m5|MB_BASIC_MINERS=5
m8|MB_BASIC_MINERS=8
EOF
)}"
mapfile -t rows <<<"$CONFIGS"
n=${#rows[@]}

pkill -9 -f mock_server.py 2>/dev/null; pkill -9 -x mb-client 2>/dev/null; sleep 1
i=0
for row in "${rows[@]}"; do
  name="${row%%|*}"; envs="${row#*|}"; port=$((9300+i))
  MOCK_TIME_SCALE=$SCALE PYTHONUNBUFFERED=1 \
    "$PY" "$DIR/mock_server.py" $port "$SEED" "$LAYOUT" >/tmp/lab_mock_$name.log 2>&1 &
  i=$((i+1))
done
sleep 2
i=0
for row in "${rows[@]}"; do
  name="${row%%|*}"; envs="${row#*|}"; port=$((9300+i))
  env $envs "$BIN" --allow-double-specify --disable-tls \
    --player-config="$PC" --server-config="$SC" \
    --server-hostname=127.0.0.1 --server-port=$port \
    --player-key=$KEY --player-name=$name >/tmp/lab_$name.log 2>&1 &
  i=$((i+1))
done

START=$(date +%s)
while :; do
  sleep 4
  done=1
  for row in "${rows[@]}"; do n2="${row%%|*}"; grep -lq 'kEndIn' /tmp/lab_$n2.log 2>/dev/null || done=0; done
  [ $done -eq 1 ] && break
  [ $(( $(date +%s)-START )) -ge "${TMAX:-360}" ] && { echo "TIMEOUT"; break; }
done
echo "=== mock_lab (seed $SEED, $LAYOUT, scale $SCALE, ${MAPSZ}x${MAPSZ}, tax=$MOCK_TAX), wall $(( $(date +%s)-START ))s ==="
for row in "${rows[@]}"; do
  name="${row%%|*}"; envs="${row#*|}"; f=/tmp/lab_$name.log
  end=$(grep -oE 'kEndIn[A-Za-z]+' "$f" | tail -1)
  peak=$(grep -oE '"id": ?10, ?"amount": ?[0-9]+' "$f" | grep -oE '[0-9]+$' | sort -n | tail -1)
  held=$(grep -oE '"variant": ?"kFactoryBot"[^]]*"cargo": ?\[[^]]*\]' "$f" | tail -1 | grep -oE '"amount": ?[0-9]+' | grep -oE '[0-9]+' | paste -sd+ | bc 2>/dev/null)
  wt=$(python3 "$DIR/tools/wintime.py" "$f" 2>/dev/null | grep -oE 'k20=[0-9]+|k20=—' | head -1)
  printf '%-6s [%-28s] end=%-10s peak=%-3s %s held=%s\n' "$name" "$envs" "${end:-RUN}" "${peak:-0}" "${wt:-k20=?}" "${held:-?}"
done
# Clean up THIS run's mocks/clients so nothing lingers (37-min zombies once ate a
# whole session). Safe because runs are launched one-at-a-time (wait for the task
# notification before starting the next) — no overlap to nuke.
pkill -9 -f mock_server.py 2>/dev/null; pkill -9 -x mb-client 2>/dev/null; true
