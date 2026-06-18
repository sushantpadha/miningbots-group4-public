#!/usr/bin/env bash
# Launch the bot and let it play RUNSECS. JOIN-FIRST policy: we do NOT restart the
# game just to start — we join whatever game is live. We only restart_game when the
# game we joined is STALE (ticks not advancing, i.e. a frozen leftover from a dead
# run). A fresh/live game is never disrupted. Tick rate varies 9-22/s server-side;
# strategy metrics are normalised by TICKS (wintime k20), so any advancing game is
# usable. "Advancing" = the robust health signal.
set -u
cd "/media/hp/New Volume4/Programming/LearnCpp/miningbots-group4/client-template"
HOST=trainers.tnkr.be; PORT=35004; BIN=build-dir/mb-client
LOG=${LOG:-/tmp/mb_run.log}
RUNSECS=${RUNSECS:-600}
# Kill ONLY test bots (solo key 922612440), never the comp bot (key 3992889886).
kill_bot() { pkill -9 -f 'player-key=922612440' 2>/dev/null; sleep 2; }
gid() { curl -s "http://$HOST:$PORT/games" | python3 -c "import json,sys;print(json.load(sys.stdin)[0]['game_id'])" 2>/dev/null; }

# FORCE_RESTART=1 → always restart up front (for clean from-tick-0 strategy
# measurements). Default (unset) = join-first, restart only on stale.
FORCE_RESTART=${FORCE_RESTART:-0}

for try in 1 2 3 4 5 6 7 8; do
  kill_bot
  GID=$(gid)
  if [ "$FORCE_RESTART" = "1" ]; then
    echo "  FORCE_RESTART — restarting game=$GID for a clean start"
    curl -s -X POST "http://$HOST:$PORT/restart_game?game_id=$GID" >/dev/null 2>&1
    sleep 1
  fi
  # Otherwise: no restart here — we JOIN the existing game as-is.
  : > "$LOG"
  timeout "$RUNSECS" "$BIN" --allow-double-specify --disable-tls \
    --player-config=config/player_config.json \
    --server-config=config/server_config.json \
    --player-key=922612440 --player-name=solo >"$LOG" 2>&1 &
  BOTPID=$!
  sleep 25; a=$(grep -c kTickUpdate "$LOG" 2>/dev/null)
  sleep 15; b=$(grep -c kTickUpdate "$LOG" 2>/dev/null)
  adv=$(( ${b:-0}-${a:-0} ))
  rate=$(( adv / 15 ))
  echo "attempt $try game=$GID ticks@25s=${a:-0} ticks@40s=${b:-0} rate=${rate}/s"
  # LIVE = ticks still advancing AT ALL. A slow server (even ~2/s) is still live and
  # must NOT be restarted — only a FROZEN game (≈0 advance over 15s) is stale. So
  # the bar is "not frozen", not "fast enough": >=20 ticks/15s (~1.3/s) = live.
  if [ "$adv" -ge 20 ]; then
    echo "LIVE game=$GID (joined, no restart, ${rate}/s) — letting it run ${RUNSECS}s"
    wait $BOTPID 2>/dev/null
    echo "RUN COMPLETE game=$GID"
    exit 0
  fi
  # STALE/FROZEN (essentially no tick advance) → NOW restart it; next attempt
  # joins the freshly-reset game.
  echo "  STALE game=$GID (advancing=$adv/15s ≈ frozen) — restarting it"
  kill_bot
  curl -s -X POST "http://$HOST:$PORT/restart_game?game_id=$GID" >/dev/null 2>&1
  sleep 1
done
kill_bot
echo "GAVE UP after retries — server persistently flaky"
exit 1
