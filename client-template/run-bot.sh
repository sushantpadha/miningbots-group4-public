#!/usr/bin/env bash
# Build + deploy harness for the Run-2 bot.
#
#   ./run-bot.sh test    [--restart] [--runs N] [--watch] [--analyze] [--plot]
#   ./run-bot.sh real    [--watch] [--analyze] [--plot]
#   ./run-bot.sh sushil1 [--watch] [--analyze] [--plot]
#
# Modes:
#   test    → practice server port 35004, a test player key. Safe to --restart.
#           Restarts use the STANDARD server-generated RANDOM map (no custom
#           map) so the strategy is exercised against real discovery on the
#           full 100x100 board — not a hand-built easy field. --runs N plays N
#           fresh random-map matches back-to-back and prints an aggregate
#           summary, which reduces the map-to-map variance of a single run.
#   real    → match server port 35010, the LAST provided player key. NEVER
#           restarts the game or touches the map — it just builds and connects.
#   sushil1 → metrics/analysis run: ONE instance named "sushil1" on the team
#           server (port 35004). Single instance only and NEVER restarts the
#           game or touches the map — it just builds, connects, and (with
#           --analyze) reports metrics on the live game. Use for observing the
#           SUSHIL strategy without disturbing a shared game.
#
# Flags:
#   --runs N    play N matches back-to-back, each on a fresh STANDARD random
#               map, then print an aggregate (test only; default 1). Implies
#               --restart and --watch.
#   --restart   restart the practice game (fresh standard random map) before a
#               run (test only). Implied by --runs.
#   --watch     after launch, tail the log until the game ends (per run).
#   --analyze   run analyze.py on each run's log at game end (see METRICS.md).
#               Implies --watch.
#   --plot      like --analyze, and also write charts to <log>.png. Implies
#               --analyze. Needs python3 + matplotlib (degrades gracefully).
#
# Examples:
#   ./run-bot.sh test --runs 3 --analyze   # 3 random-map matches + metrics
#   ./run-bot.sh test --restart --watch    # one random-map match, watch it
#   ./run-bot.sh real  --watch             # competition: connect + watch
#
# The bot binary, server/player config, and log path are all derived here; the
# gitignored config/*.json files are (re)written per mode so the two never get
# crossed.
set -euo pipefail

DIR="$(cd "$(dirname "$0")" && pwd)"
cd "$DIR"

HOST="trainers.tnkr.be"
OBSERVER_KEY=997762011
PER_RUN_TIMEOUT="${PER_RUN_TIMEOUT:-900}"   # seconds to wait for a match to end

# --- mode -------------------------------------------------------------------
MODE="${1:-}"
case "$MODE" in
  test)    PORT=35004; KEY=922612440;  PLAYER_NAME="group4-test" ;;
  real)    PORT=35010; KEY=3992889886; PLAYER_NAME="group4-1" ;;   # last key, match server
  sushil1) PORT=35P; KEY=3811805398;  PLAYER_NAME="sushil1" ;;  # single metrics run, never restarts
  *) echo "usage: $0 {test|real|sushil1} [--restart] [--runs N] [--watch] [--analyze] [--plot]" >&2; exit 2 ;;
esac
shift || true

DO_RESTART=0; DO_WATCH=0; DO_ANALYZE=0; DO_PLOT=0; RUNS=1
while [ $# -gt 0 ]; do
  case "$1" in
    --restart) DO_RESTART=1 ;;
    --runs)    RUNS="${2:?--runs needs N}"; shift ;;
    --runs=*)  RUNS="${1#*=}" ;;
    --watch)   DO_WATCH=1 ;;
    --analyze) DO_ANALYZE=1; DO_WATCH=1 ;;            # must wait for the end
    --plot)    DO_PLOT=1; DO_ANALYZE=1; DO_WATCH=1 ;; # plot ⊃ analyze ⊃ watch
    *) echo "unknown flag: $1" >&2; exit 2 ;;
  esac
  shift
done

case "$RUNS" in ''|*[!0-9]*) echo "--runs must be a positive integer" >&2; exit 2 ;; esac
[ "$RUNS" -ge 1 ] || { echo "--runs must be >= 1" >&2; exit 2; }

if [ "$MODE" = "real" ] || [ "$MODE" = "sushil1" ]; then
  # Single instance, never restarts the game or touches the map.
  if [ "$DO_RESTART" = 1 ] || [ "$RUNS" -gt 1 ]; then
    echo "refusing to restart / multi-run in '$MODE' mode (port $PORT)" >&2
    exit 2
  fi
else
  # test: multiple runs need a fresh map each time, and we must see the end.
  if [ "$RUNS" -gt 1 ]; then DO_RESTART=1; DO_WATCH=1; fi
fi

# BIN="$DIR/build-dir/mb-client"
BIN="$DIR/mb-v4a1"
SC="$DIR/config/server_config.json"
PC="$DIR/config/player_config.json"

# --- 1. config (gitignored; rewritten per mode) -----------------------------
cat > "$SC" <<JSON
{ "hostname": "$HOST", "port": $PORT, "security": false }
JSON
cat > "$PC" <<JSON
{
  "player_name": "$PLAYER_NAME",
  "player_key": $KEY,
  "observer_name": "group4-observer",
  "observer_key": $OBSERVER_KEY
}
JSON

# --- 2. build ---------------------------------------------------------------
echo "[harness] building mb-client ..."
if [ ! -d "$DIR/build-dir" ]; then
  cmake -S "$DIR" -B "$DIR/build-dir" -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_POLICY_VERSION_MINIMUM=3.5 >/dev/null
fi
cmake --build "$DIR/build-dir" --target mb-client -j"$(nproc)" >/dev/null
echo "[harness] build OK"

gid() { curl -sS -m5 "http://$HOST:$PORT/games" \
          | grep -oE '"game_id":[0-9]+' | head -1 | grep -oE '[0-9]+'; }

# --- run helpers ------------------------------------------------------------
# one_run <log>: optional restart (standard random map), launch, optional watch.
# Human logs go to fd 3; the single summary line "result|parts|seconds" is the
# only thing written to stdout so callers can capture it cleanly.
one_run() {
  local LOG="$1" end_marker parts secs G t0 PID

  if [ "$DO_RESTART" = 1 ]; then
    G="$(gid)"; echo "[harness] restart game $G on $PORT (standard random map) ..." >&3
    # No create_map_request -> the server generates its standard random map.
    curl -sS -m5 -X POST "http://$HOST:$PORT/restart_game?game_id=$G" >/dev/null
    sleep 1
  fi

  pkill -9 -f "player-name=$PLAYER_NAME" 2>/dev/null || true
  sleep 1
  echo "[harness] launching $MODE bot → $HOST:$PORT (key $KEY), log $LOG" >&3
  nohup "$BIN" --allow-double-specify --disable-tls \
        --player-config="$PC" --server-config="$SC" \
        --player-key="$KEY" --player-name="$PLAYER_NAME" > "$LOG" 2>&1 &
  PID=$!
  echo "[harness] pid $PID" >&3

  if [ "$DO_WATCH" != 1 ]; then echo "running|-|-"; return 0; fi

  t0=$(date +%s)
  echo "[harness] watching (timeout ${PER_RUN_TIMEOUT}s) ..." >&3
  while :; do
    if grep -aqE "kEndInWin|kEndInLoss|kEndInDraw" "$LOG"; then break; fi
    if ! pgrep -f "player-name=$PLAYER_NAME" >/dev/null; then break; fi
    if [ $(( $(date +%s) - t0 )) -ge "$PER_RUN_TIMEOUT" ]; then
      echo "[harness] timeout — stopping run" >&3
      pkill -9 -f "player-name=$PLAYER_NAME" 2>/dev/null || true
      break
    fi
    sleep 3
  done
  secs=$(( $(date +%s) - t0 ))

  end_marker=$(grep -aoE 'kEndInWin|kEndInLoss|kEndInDraw' "$LOG" | tail -1 || true)
  [ -n "$end_marker" ] || end_marker="(no-end/timeout)"
  parts=$(grep -aoE '"id":10,"amount":[0-9]+' "$LOG" | grep -oE '[0-9]+$' | tail -1 || true)
  [ -n "$parts" ] || parts="?"
  echo "[harness] === result === $end_marker  rocket_parts=$parts  ${secs}s" >&3

  if [ "$DO_ANALYZE" = 1 ]; then
    echo "[harness] === metrics (analyze.py) ===" >&3
    if [ "$DO_PLOT" = 1 ]; then
      python3 "$DIR/analyze.py" "$LOG" --plot "${LOG%.log}.png" >&3 2>&1 || true
    else
      python3 "$DIR/analyze.py" "$LOG" >&3 2>&1 || true
    fi
  fi
  echo "${end_marker}|${parts}|${secs}"
}

# --- 3. execute -------------------------------------------------------------
exec 3>&1   # fd 3 = human log channel; one_run's stdout summary stays separate
results=()
if [ "$MODE" = "real" ] || [ "$RUNS" -le 1 ]; then
  results+=( "$(one_run "/tmp/mb_${MODE}.log")" )
else
  for i in $(seq 1 "$RUNS"); do
    echo "[harness] ===================== run $i / $RUNS =====================" >&3
    results+=( "$(one_run "/tmp/mb_${MODE}_run${i}.log")" )
  done
fi

# --- 4. aggregate summary ---------------------------------------------------
if [ "$DO_WATCH" = 1 ]; then
  echo "[harness] ============== summary over ${#results[@]} run(s) =============="
  printf '  %-4s %-22s %-12s %-8s\n' "run" "result" "rocket_parts" "seconds"
  wins=0; sum=0; nwin=0; i=0
  for r in "${results[@]}"; do
    i=$((i+1))
    res="${r%%|*}"; rest="${r#*|}"; parts="${rest%%|*}"; secs="${rest##*|}"
    printf '  %-4s %-22s %-12s %-8s\n' "$i" "$res" "$parts" "$secs"
    case "$res" in *kEndInWin*) wins=$((wins+1)); sum=$((sum+secs)); nwin=$((nwin+1)) ;; esac
  done
  echo "  ----------------------------------------------------------"
  if [ "$nwin" -gt 0 ]; then
    echo "  wins: $wins/${#results[@]}   avg win wall-time: $(( sum / nwin ))s"
  else
    echo "  wins: 0/${#results[@]}"
  fi
fi
