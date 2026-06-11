# Running MiningBots Matches (group1)

How to build our bot, run matches on our team server, watch them in the
browser, and use the test harness. Everything lives under `client-template/`.

## 0. One-time setup

### Connection details

| What | Value |
| --- | --- |
| Team server host | `trainers.tnkr.be` |
| Team server port | `35001` (plain HTTP/WS, no TLS) |
| Shared comp server port | `35000` |
| Observer frontend | `http://trainers.tnkr.be:35080/` |
| Observer key | `379056979` |
| Player keys (4) | `1993199023`, `3456024520`, `3679553313`, `3804055351` |

A match **starts once 3 players join**, so to run a game yourself you launch
**3 client instances**, each with a different player key.

### Config files

These are gitignored (they hold keys), so create them once:

```bash
cd client-template
cp config/server_config.template.json config/server_config.json
cp config/player_config.template.json config/player_config.json
```

Edit `config/server_config.json`:

```json
{ "hostname": "trainers.tnkr.be", "port": 35001, "security": false }
```

`config/player_config.json` (any one player key is the default; the launch
commands below override the key per instance):

```json
{
  "player_name": "group1",
  "player_key": 1993199023,
  "observer_name": "group1-observer",
  "observer_key": 379056979
}
```

## 1. Build

Dependencies (Arch): `boost openssl nlohmann-json zlib cmake gcc` — already
installed on this machine. First configure downloads several libs and takes a
few minutes.

```bash
cd client-template
cmake -S . -B build-dir -DCMAKE_BUILD_TYPE=Release -DCMAKE_POLICY_VERSION_MINIMUM=3.5
cmake --build build-dir --target mb-client -j"$(nproc)"
```

The binary is `client-template/build-dir/mb-client`. Rebuild after editing
strategy with just the second command.

## 2. Run a match

### Easiest: the arena script

`arena.sh` restarts the team game and launches 3 labelled clients (`a`, `b`,
`c`), each logging to `/tmp/mb_<name>.log`. Pass three binaries — same binary
three times for self-play, or mix versions for A/B testing:

```bash
cd client-template
./arena.sh ./build-dir/mb-client ./build-dir/mb-client ./build-dir/mb-client
```

Check progress any time with the scoreboard:

```bash
./score.sh
```

Columns: `ticks` (updates processed), `miners` (⚠ counts enemy bots seen in
scans too — use `builds` for our real fleet growth), `builds` (extra mining
bots we built), `pathblk` (path-block events; should stay low), `end`
(`running` / `kEndInWin` / `kEndInLoss`), and `factory` (resources delivered —
this is win progress).

Win quota is read live from the server. Typical: Vibranium (id 1) 400,
Adamantite (id 2) 100, Unobtanium (id 3) 40. First factory to hold all of it
wins; everyone else gets `kEndInLoss` and their client exits.

### Manual launch (one terminal each, or backgrounded)

```bash
cd client-template
PC="$PWD/config/player_config.json"; SC="$PWD/config/server_config.json"
./build-dir/mb-client --disable-tls --player-config="$PC" --server-config="$SC" \
  --player-key=1993199023 --player-name=a
# ...repeat in two more terminals with keys 3456024520 and 3679553313
```

### Stop all running clients

```bash
pkill -9 -f 'allow-double-specify'   # arena.sh launches with this flag
# or, for the manual launch above:
pkill -9 -f mb-client
```

## 3. Watch in the browser

1. Open `http://trainers.tnkr.be:35080/` (plain `http`, **not** https).
2. Click the **gear / Settings** icon (top right). Set:
   - **Testing Port** = `35001`
   - **Observer key** = `379056979`
   - Click the **✓ checkmark** (top-right of the Settings panel) to save —
     a ↺ icon next to a field means it is unsaved.
3. Back on the game page, open the **"Server: …"** dropdown (top left) and pick
   **"Front-end Host"**. (There is no "Testing" entry; "Front-end Host" is the
   one that uses the Testing-Port value, i.e. our `35001` team server.
   "Shared Server" is hardcoded to `35000` and won't show our team games.)

You should see the grid populate with the three factories and their mining
bots. **If the grid is blank, the match has already ended** — restart it
(arena script) and watch from the start.

> Self-play note: all three players run the *same* bot on one shared map, so one
> fleet usually snowballs and starves the others — that's expected. In a real
> match we are only **one** of the three players, competing against other teams.

## 4. Restart a clean game

The team server allows restarts (don't do this on the shared `35000` server
during others' matches):

```bash
GID=$(curl -s http://trainers.tnkr.be:35001/games | grep -oE '"game_id":[0-9]+' | head -1 | grep -oE '[0-9]+')
curl -s -X POST "http://trainers.tnkr.be:35001/restart_game?game_id=$GID"
```

`arena.sh` already does this for you each run.

## 5. Custom maps (focused testing)

Restart with a hand-built map to test specific scenarios (dense resources,
choke points, etc). Map characters: space = traversable, `X` = generated
resource, `G` = granite, `1` = Vibranium. `map` must be exactly `map_max_y`
rows of `map_max_x` chars; `start_positions` must be traversable tiles.

```bash
python3 - <<'PY'
import json, urllib.parse, urllib.request
W=H=24
rows=[("1 "*(W//2)) if y%2==0 else " "*W for y in range(H)]   # Vibranium grid
req={"map_max_x":W,"map_max_y":H,
     "start_positions":[{"x":1,"y":1},{"x":21,"y":1},{"x":1,"y":21}],
     "map":rows}
gid=json.load(urllib.request.urlopen("http://trainers.tnkr.be:35001/games"))[0]["game_id"]
q=urllib.parse.urlencode({"game_id":gid,"create_map_request":json.dumps(req)})
url=f"http://trainers.tnkr.be:35001/restart_game?{q}"
print(urllib.request.urlopen(urllib.request.Request(url,method="POST")).read().decode())
PY
```

Then launch the three clients as in step 2. Official matches disable custom
maps and restarts, so don't overfit to them — also test on generated maps.

## 6. Iterating on strategy

- All bot logic is in `client-template/include/strategy.h` (header-only). Edit,
  rebuild (step 1), then A/B test with `arena.sh` against a saved older binary.
- To A/B test, keep an old binary around before a big change:
  `cp build-dir/mb-client /tmp/mb-prev`, then
  `./arena.sh ./build-dir/mb-client ./build-dir/mb-client /tmp/mb-prev`.
- Commit progress on the `bot-dev` branch.
