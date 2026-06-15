#!/usr/bin/env bash
# Hardening harness: run N games to confirm the 20/20 win is reliable, not a
# lucky single run. Each game: restart -> launch bot -> stall-check at 45s
# (retry if the flaky server stops ticking) -> let a healthy game run RUNSECS
# -> kill -> analyze -> record max Rocket Parts.
set -u
cd "/media/hp/New Volume4/Programming/LearnCpp/miningbots-group4/client-template"
HOST=trainers.tnkr.be; PORT=35004
BIN=build-dir/mb-client
RUNSECS=${RUNSECS:-600}     # healthy run length
GAMES=${GAMES:-3}
RESULT=/tmp/mb_harden.txt
: > "$RESULT"

launch() {  # -> logfile
  local log=$1
  : > "$log"
  setsid "$BIN" --allow-double-specify --disable-tls \
    --player-config=config/player_config.json \
    --server-config=config/server_config.json \
    --player-key=922612440 --player-name=solo >"$log" 2>&1 &
  echo $!
}
kill_bot() { pkill -9 -f "mb-client" 2>/dev/null; sleep 2; }

healthy_game() {  # logfile -> 0 if ticking well, launches+checks with retries
  local log=$1 try
  for try in 1 2 3 4; do
    kill_bot
    GID=$(curl -s "http://$HOST:$PORT/games" | python3 -c "import json,sys;d=json.load(sys.stdin);print(d[0]['game_id'])" 2>/dev/null)
    curl -s -X POST "http://$HOST:$PORT/restart_game?game_id=$GID" >/dev/null 2>&1
    sleep 1
    launch "$log" >/dev/null
    sleep 45
    local ticks=$(grep -c kTickUpdate "$log" 2>/dev/null)
    echo "  attempt $try game=$GID ticks@45s=$ticks" | tee -a "$RESULT"
    if [ "${ticks:-0}" -ge 400 ]; then return 0; fi
  done
  return 1
}

for g in $(seq 1 "$GAMES"); do
  log=/tmp/mb_harden_$g.log
  echo "=== GAME $g ===" | tee -a "$RESULT"
  if healthy_game "$log"; then
    echo "  healthy; running ${RUNSECS}s..." | tee -a "$RESULT"
    sleep "$RUNSECS"
    kill_bot
    summary=$(python3 tools/analyze.py "$log" "/tmp/mb_harden_an_$g" 2>&1)
    maxr=$(echo "$summary" | grep -o 'max Rocket Parts held = [0-9]*' | grep -o '[0-9]*' | head -1)
    dur=$(echo "$summary"  | grep -o 'duration=[0-9]*s' | head -1)
    adv=$(python3 - "$log" <<'PY'
import json,sys
adv=set()
for line in open(sys.argv[1],errors='ignore'):
    i=line.find('received ws:{')
    if i<0: continue
    try: u=json.loads(line[line.find('{',i):].strip())
    except: continue
    for b in u.get('bot_updates',[]):
        if b.get('variant')=='kAdvancedMinerBot': adv.add(b['id'])
print(len(adv))
PY
)
    echo "  RESULT game $g: max_rockets=${maxr:-?}/20  $dur  advanced_miners=$adv" | tee -a "$RESULT"
  else
    echo "  RESULT game $g: SERVER STALLED (could not get a ticking game in 4 tries)" | tee -a "$RESULT"
  fi
done
kill_bot
echo "=== DONE ===" | tee -a "$RESULT"
grep "RESULT game" "$RESULT"
