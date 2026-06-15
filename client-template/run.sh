cd "/media/hp/New Volume4/Programming/LearnCpp/miningbots-group4/client-template"
pkill -9 -x mb-client; sleep 2
GID=$(curl -s "http://trainers.tnkr.be:35004/games" | python3 -c "import json,sys;print(json.load(sys.stdin)[0]['game_id'])")
curl -s -X POST "http://trainers.tnkr.be:35004/restart_game?game_id=$GID" >/dev/null; sleep 1
echo "restarted game $GID"
timeout 460 build-dir/mb-client --allow-double-specify --disable-tls \
  --player-config=config/player_config.json \
  --server-config=config/server_config.json \
  --player-key=922612440 --player-name=group4 > /tmp/mb_run.log 2>&1
python3 tools/wintime.py /tmp/mb_run.log



cd "/media/hp/New Volume4/Programming/LearnCpp/miningbots-group4/client-template"
timeout 460 build-dir/mb-client --allow-double-specify --disable-tls \
  --player-config=config/player_config.json \
  --server-config=config/server_config.json \
  --player-key=922612440 --player-name=group4 > /tmp/mb_run.log 2>&1
