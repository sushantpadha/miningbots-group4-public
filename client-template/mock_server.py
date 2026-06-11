#!/usr/bin/env python3
"""Minimal MiningBots server emulator for LOCAL strategy testing.

Implements the documented protocol (games/map_config/join_game/actions over
HTTP, /update websocket stream) with a small real-time game simulation:
Bresenham movement with blocked-tile cancellation, energy charging per
interval, scan reveals (incl. enemy bots), mining with per-interval chunks,
transfers, build_bot, and the first-to-quota win.

NOT the real server - semantics are best-effort from docs/game-guide.md.
Run: /tmp/mbenv/bin/python mock_server.py [port]
"""
import asyncio, json, random, sys, time
from aiohttp import web, WSMsgType

PORT = int(sys.argv[1]) if len(sys.argv) > 1 else 9003
random.seed(int(sys.argv[2]) if len(sys.argv) > 2 else 42)
DENSITY = sys.argv[3] if len(sys.argv) > 3 else "dense"

US = 1_000_000
NOW = lambda: int(time.time() * US)

CFG = {
    "max_x": 30, "max_y": 30,
    "min_players_to_start_game": 3, "max_players": 4,
    "max_bots_per_player": 200,
    "max_bot_energy": 1000,
    "energy_recharge_interval": 640000, "energy_recharge_per_interval": 200,
    "action_scan_interval": 64000, "action_scan_energy": 400,
    "action_scan_radius": 2, "action_scan_max_distance": 10,
    "action_mine_max_distance": 1,
    "action_transfer_interval": 128000,
    "action_transfer_energy_per_interval": 100,
    "action_transfer_amount_per_interval": 60,
    "action_transfer_max_distance": 1,
    "action_buildbot_interval": 1024000, "action_buildbot_energy": 1000,
    "tick_interval": 32,
    "terrain_configs": [
        {"name": "Grasslands", "move_interval": 200000, "move_energy_per_interval": 40},
        {"name": "Hills", "move_interval": 200000, "move_energy_per_interval": 80},
        {"name": "Mountains", "move_interval": 200000, "move_energy_per_interval": 120},
    ],
    "resource_configs": [
        {"name": "Granite", "mine_interval": 400000, "mine_energy_per_interval": 200, "mine_amount_per_interval": 20, "rarity": 0.7},
        {"name": "Vibranium", "mine_interval": 400000, "mine_energy_per_interval": 200, "mine_amount_per_interval": 20, "rarity": 0.2},
        {"name": "Adamantite", "mine_interval": 800000, "mine_energy_per_interval": 400, "mine_amount_per_interval": 20, "rarity": 0.2},
        {"name": "Unobtanium", "mine_interval": 400000, "mine_energy_per_interval": 20, "mine_amount_per_interval": 20, "rarity": 0.1},
    ],
    "win_condition": [{"id": 1, "amount": 400}, {"id": 2, "amount": 100}, {"id": 3, "amount": 40}],
    "action_buildbot_resource_cost": {"kMiningBot": [{"id": 1, "amount": 50}]},
    "initial_resources": [1, 2],
}
CFG["resource_configs"][3]["mine_energy_per_interval"] = 200  # keep doc value

GAME_ID = random.randrange(1, 2**31)
PLAYER_KEYS = {1993199023, 3456024520, 3679553313, 3804055351}

# ---------------- world gen ----------------
W, H = CFG["max_x"], CFG["max_y"]
SPAWNS = [(2, 2), (27, 2), (2, 27)]

class Tile:
    __slots__ = ("terrain", "res")
    def __init__(s, terrain=0, res=None):
        s.terrain, s.res = terrain, (res or {})
    @property
    def traversable(s): return sum(s.res.values()) == 0

grid = [[Tile(0) for _ in range(H)] for _ in range(W)]

def near_spawn(x, y):
    return any(abs(x - sx) <= 2 and abs(y - sy) <= 2 for sx, sy in SPAWNS)

def place(rid, tiles, lo, hi, terrain):
    placed = 0
    while placed < tiles:
        x, y = random.randrange(W), random.randrange(H)
        t = grid[x][y]
        if near_spawn(x, y) or t.res: continue
        t.terrain = terrain
        t.res[rid] = random.randint(lo, hi)
        if random.random() < 0.5: t.res[0] = random.randint(40, 150)  # granite mixed in
        placed += 1

if DENSITY == "sparse":
    # Sparse/slow regime: few distant nodes -> long hauls, 1-3 minute matches
    # (mirrors the real practice-server games, unlike the 21s dense sprints).
    place(1, 9, 60, 160, 1)   # Vibranium: barely above quota total
    place(2, 4, 30, 60, 2)    # Adamantite
    place(3, 3, 15, 40, 2)    # Unobtanium
    place(0, 40, 60, 220, 1)  # more granite walls
else:
    place(1, 24, 80, 200, 1)   # Vibranium ~ 24 tiles
    place(2, 8, 40, 90, 2)     # Adamantite
    place(3, 6, 25, 60, 2)     # Unobtanium
    place(0, 25, 60, 220, 1)   # pure granite walls

# Traversable terrain variation: patches of hills/mountains (no resources)
# that cost more energy to cross, so terrain-aware pathing is testable.
for _ in range(18):
    cx, cy = random.randrange(W), random.randrange(H)
    terr = random.choice([1, 1, 2])
    for dx in range(-2, 3):
        for dy in range(-2, 3):
            x, y = cx + dx, cy + dy
            if 0 <= x < W and 0 <= y < H and not grid[x][y].res and not near_spawn(x, y):
                if random.random() < 0.7:
                    grid[x][y].terrain = terr

# ---------------- state ----------------
class Bot:
    def __init__(s, bid, pid, x, y, variant):
        s.id, s.player_id, s.x, s.y = bid, pid, x, y
        s.variant = variant
        s.energy = CFG["max_bot_energy"]
        s.job = None           # dict or None
        s.cargo = {}           # rid -> amt
    def view(s):
        return {"id": s.id, "player_id": s.player_id,
                "position": {"x": s.x, "y": s.y}, "variant": s.variant,
                "current_energy": s.energy,
                "current_job_id": s.job["id"] if s.job else 0,
                "cargo": [{"id": r, "amount": a} for r, a in s.cargo.items() if a > 0]}

class Player:
    def __init__(s, pid, key, name, spawn):
        s.id, s.key, s.name, s.spawn = pid, key, name, spawn
        s.ws = None
        s.revealed = set()
        s.out_bots, s.out_jobs, s.out_land = {}, [], {}
        s.ended = False

players = {}          # pid -> Player
bots = {}             # bid -> Bot
started = False
game_over = False

def land_view(x, y):
    t = grid[x][y]
    return {"position": {"x": x, "y": y}, "terrain_id": t.terrain,
            "is_traversable": t.traversable,
            "resources": [{"id": r, "amount": a} for r, a in t.res.items() if a > 0]}

def reveal(p, cx, cy, rad, include_enemies):
    for x in range(max(0, cx - rad), min(W, cx + rad + 1)):
        for y in range(max(0, cy - rad), min(H, cy + rad + 1)):
            p.revealed.add((x, y))
            p.out_land[(x, y)] = land_view(x, y)
    if include_enemies:
        for b in bots.values():
            if b.player_id != p.id and abs(b.x - cx) <= rad and abs(b.y - cy) <= rad:
                p.out_bots[b.id] = b.view()

def push_bot(b):
    p = players.get(b.player_id)
    if p: p.out_bots[b.id] = b.view()

def push_land_all(x, y):
    for p in players.values():
        if (x, y) in p.revealed:
            p.out_land[(x, y)] = land_view(x, y)

def push_job(pid, job, status):
    j = dict(job); j["status"] = status
    players[pid].out_jobs.append(
        {"id": j["id"], "action": j["action"], "status": status,
         "target_position": j.get("target_position", {"x": 0, "y": 0}),
         "target_id": j.get("target_id", 0),
         "target_chunk": j.get("target_chunk", {"id": 0, "amount": 0}),
         "job_start_time": j.get("start", 0), "time_when_checkpoint": j.get("chk", 0)})

def bres(x0, y0, x1, y1):
    pts = []
    dx, sx = abs(x1 - x0), 1 if x0 < x1 else -1
    dy, sy = -abs(y1 - y0), 1 if y0 < y1 else -1
    err = dx + dy
    while not (x0 == x1 and y0 == y1):
        e2 = 2 * err
        if e2 >= dy: err += dy; x0 += sx
        if e2 <= dx: err += dx; y0 += sy
        pts.append((x0, y0))
    return pts

ERR = lambda code, msg="invalid request": web.json_response(
    {"error": code, "error_message": msg})

# ---------------- HTTP ----------------
async def h_games(req):
    status = "kOpen" if not started else ("kEnded" if game_over else "kOpen")
    return web.json_response([{"game_id": GAME_ID, "game_status": status,
        "current_players": len(players), "max_players": CFG["max_players"],
        "game_name": "mock game"}])

async def h_map_config(req):
    return web.json_response(CFG)

def qjson(req):
    return json.loads(req.query["request"])

async def h_join(req):
    d = qjson(req)
    if d.get("player_key") not in PLAYER_KEYS:
        return ERR("kCannotJoinGameInvalidPlayerKey")
    for p in players.values():
        if p.key == d["player_key"]:
            return web.json_response({"player_id": p.id})
    pid = random.randrange(1, 2**31)
    players[pid] = Player(pid, d["player_key"], d.get("player_name", "?"),
                          SPAWNS[len(players) % len(SPAWNS)])
    print(f"[mock] join: {d.get('player_name')} -> player_id {pid}")
    return web.json_response({"player_id": pid})

def auth(d):
    p = players.get(d.get("player_id"))
    if not p or p.key != d.get("player_key"): return None
    return p

def get_bot(d, p):
    b = bots.get(d.get("bot_id"))
    if not b or b.player_id != p.id: return None
    return b

def new_job(b, action, **kw):
    j = {"id": random.randrange(1, 2**31), "action": action, "start": NOW(), **kw}
    b.job = j
    return j

async def h_move(req):
    d = qjson(req); p = auth(d)
    if not p: return ERR("kInvalidPlayer")
    b = get_bot(d, p)
    if not b or b.job: return ERR("kInvalidBotOrBusy")
    tx, ty = d["target_position"]["x"], d["target_position"]["y"]
    if not (0 <= tx < W and 0 <= ty < H) or (tx, ty) == (b.x, b.y):
        return ERR("kInvalidMoveRequest")
    path = bres(b.x, b.y, tx, ty)
    if not path: return ERR("kInvalidMoveRequest")
    nx, ny = path[0]
    if not grid[nx][ny].traversable:
        return ERR("kInvalidMoveBotPathBlocked", "Invalid move request")
    cost = CFG["terrain_configs"][grid[nx][ny].terrain]["move_energy_per_interval"]
    if b.energy < cost: return ERR("kInsufficientEnergy")
    b.energy -= cost
    j = new_job(b, "kMove", path=path, idx=0,
                target_position={"x": tx, "y": ty},
                chk=NOW() + CFG["terrain_configs"][grid[nx][ny].terrain]["move_interval"])
    push_bot(b); push_job(p.id, j, "kNotStarted")
    return web.json_response({"job_id": j["id"]})

async def h_scan(req):
    d = qjson(req); p = auth(d)
    if not p: return ERR("kInvalidPlayer")
    b = get_bot(d, p)
    if not b or b.job: return ERR("kInvalidBotOrBusy")
    tx, ty = d["target_position"]["x"], d["target_position"]["y"]
    if not (0 <= tx < W and 0 <= ty < H): return ERR("kInvalidScan")
    if (tx-b.x)**2 + (ty-b.y)**2 > CFG["action_scan_max_distance"]**2:
        return ERR("kInvalidScanTooFar")
    if b.energy < CFG["action_scan_energy"]: return ERR("kInsufficientEnergy")
    b.energy -= CFG["action_scan_energy"]
    j = new_job(b, "kScan", target_position={"x": tx, "y": ty},
                chk=NOW() + CFG["action_scan_interval"])
    push_bot(b); push_job(p.id, j, "kNotStarted")
    return web.json_response({"job_id": j["id"]})

async def h_mine(req):
    d = qjson(req); p = auth(d)
    if not p: return ERR("kInvalidPlayer")
    b = get_bot(d, p)
    if not b or b.job or b.variant != "kMiningBot": return ERR("kInvalidBotOrBusy")
    tx, ty = d["target_position"]["x"], d["target_position"]["y"]
    rid, amt = d["target_chunk"]["id"], d["target_chunk"]["amount"]
    if not (0 <= tx < W and 0 <= ty < H): return ERR("kInvalidMine")
    if abs(tx-b.x) > 1 or abs(ty-b.y) > 1: return ERR("kInvalidMineTooFar")
    if grid[tx][ty].res.get(rid, 0) <= 0: return ERR("kInvalidMineNoResource")
    rc = CFG["resource_configs"][rid]
    if b.energy < rc["mine_energy_per_interval"]: return ERR("kInsufficientEnergy")
    b.energy -= rc["mine_energy_per_interval"]
    j = new_job(b, "kMine", target_position={"x": tx, "y": ty},
                target_chunk={"id": rid, "amount": amt}, mined=0,
                chk=NOW() + rc["mine_interval"])
    push_bot(b); push_job(p.id, j, "kNotStarted")
    return web.json_response({"job_id": j["id"]})

async def h_transfer(req):
    d = qjson(req); p = auth(d)
    if not p: return ERR("kInvalidPlayer")
    b = get_bot(d, p)
    if not b or b.job: return ERR("kInvalidBotOrBusy")
    tgt = bots.get(d.get("target_id"))
    rid, amt = d["target_chunk"]["id"], d["target_chunk"]["amount"]
    if not tgt or tgt.player_id != p.id: return ERR("kInvalidTransferTarget")
    if abs(tgt.x-b.x) > 1 or abs(tgt.y-b.y) > 1: return ERR("kInvalidTransferTooFar")
    if b.cargo.get(rid, 0) <= 0: return ERR("kInvalidTransferNoCargo")
    if b.energy < CFG["action_transfer_energy_per_interval"]:
        return ERR("kInsufficientEnergy")
    b.energy -= CFG["action_transfer_energy_per_interval"]
    j = new_job(b, "kTransfer", target_id=tgt.id,
                target_position={"x": tgt.x, "y": tgt.y},
                target_chunk={"id": rid, "amount": amt}, moved=0,
                chk=NOW() + CFG["action_transfer_interval"])
    push_bot(b); push_job(p.id, j, "kNotStarted")
    return web.json_response({"job_id": j["id"]})

async def h_build(req):
    d = qjson(req); p = auth(d)
    if not p: return ERR("kInvalidPlayer")
    b = get_bot(d, p)
    if not b or b.job or b.variant != "kFactoryBot": return ERR("kInvalidBotOrBusy")
    if b.energy < CFG["action_buildbot_energy"]: return ERR("kInsufficientEnergy")
    for cost in CFG["action_buildbot_resource_cost"]["kMiningBot"]:
        if b.cargo.get(cost["id"], 0) < cost["amount"]:
            return ERR("kInsufficientResources")
    for cost in CFG["action_buildbot_resource_cost"]["kMiningBot"]:
        b.cargo[cost["id"]] -= cost["amount"]
    b.energy -= CFG["action_buildbot_energy"]
    j = new_job(b, "kBuildBot", target_position={"x": b.x, "y": b.y},
                chk=NOW() + CFG["action_buildbot_interval"])
    push_bot(b); push_job(p.id, j, "kNotStarted")
    return web.json_response({"job_id": j["id"]})

# ---------------- websocket ----------------
async def h_ws(req):
    ws = web.WebSocketResponse()
    await ws.prepare(req)
    await ws.send_str(json.dumps({"message": "Greetings to client?, please send subscribe request."}))
    pid = None
    async for msg in ws:
        if msg.type != WSMsgType.TEXT: continue
        d = json.loads(msg.data)
        p = players.get(d.get("player_id"))
        if not p or p.key != d.get("player_key"): continue
        pid = p.id
        p.ws = ws
        print(f"[mock] subscribed: {p.name}")
        if all(q.ws for q in players.values()) and len(players) >= CFG["min_players_to_start_game"]:
            start_game()
        while not ws.closed and not p.ended:
            await asyncio.sleep(0.032)
        break
    return ws

def start_game():
    global started
    if started: return
    started = True
    print(f"[mock] game started with {len(players)} players")
    for p in players.values():
        sx, sy = p.spawn
        fb = Bot(random.randrange(1, 2**31), p.id, sx, sy, "kFactoryBot")
        m1 = Bot(random.randrange(1, 2**31), p.id, sx, sy, "kMiningBot")
        m2 = Bot(random.randrange(1, 2**31), p.id, sx, sy, "kMiningBot")
        for b in (fb, m1, m2): bots[b.id] = b; push_bot(b)
        reveal(p, sx, sy, 2, False)

# ---------------- simulation ----------------
def finish_job(b, status):
    p = players[b.player_id]
    push_job(p.id, b.job, status)
    b.job = None
    push_bot(b)

def check_win():
    global game_over
    if game_over: return
    quota = {w["id"]: w["amount"] for w in CFG["win_condition"]}
    winners = [b.player_id for b in bots.values() if b.variant == "kFactoryBot"
               and all(b.cargo.get(r, 0) >= a for r, a in quota.items())]
    if winners:
        game_over = True
        print(f"[mock] WINNER player(s): {winners}")
        for p in players.values():
            p.end_type = "kEndInWin" if p.id in winners else "kEndInLoss"

async def sim():
    last_recharge = NOW()
    while True:
        await asyncio.sleep(CFG["tick_interval"] / 1000)
        now = NOW()
        if not started: continue
        if now - last_recharge >= CFG["energy_recharge_interval"]:
            last_recharge = now
            for b in bots.values():
                if b.energy < CFG["max_bot_energy"]:
                    b.energy = min(CFG["max_bot_energy"],
                                   b.energy + CFG["energy_recharge_per_interval"])
                    push_bot(b)
        for b in list(bots.values()):
            j = b.job
            if not j or now < j["chk"]: continue
            p = players[b.player_id]
            if j["action"] == "kScan":
                tp = j["target_position"]
                reveal(p, tp["x"], tp["y"], CFG["action_scan_radius"], True)
                finish_job(b, "kCompleted")
            elif j["action"] == "kMove":
                nx, ny = j["path"][j["idx"]]
                b.x, b.y = nx, ny
                j["idx"] += 1
                if j["idx"] >= len(j["path"]):
                    finish_job(b, "kCompleted")
                else:
                    mx, my = j["path"][j["idx"]]
                    if not grid[mx][my].traversable:
                        finish_job(b, "kCancelledPathBlocked")
                    else:
                        tc = CFG["terrain_configs"][grid[mx][my].terrain]
                        if b.energy < tc["move_energy_per_interval"]:
                            finish_job(b, "kCancelledInsufficientEnergy")
                        else:
                            b.energy -= tc["move_energy_per_interval"]
                            j["chk"] = now + tc["move_interval"]
                            push_job(p.id, j, "kReachedInterval"); push_bot(b)
            elif j["action"] == "kMine":
                tp, ch = j["target_position"], j["target_chunk"]
                tile = grid[tp["x"]][tp["y"]]
                rc = CFG["resource_configs"][ch["id"]]
                take = min(rc["mine_amount_per_interval"], tile.res.get(ch["id"], 0),
                           ch["amount"] - j["mined"])
                if take > 0:
                    tile.res[ch["id"]] = tile.res.get(ch["id"], 0) - take
                    b.cargo[ch["id"]] = b.cargo.get(ch["id"], 0) + take
                    j["mined"] += take
                    push_land_all(tp["x"], tp["y"])
                if j["mined"] >= ch["amount"] or tile.res.get(ch["id"], 0) <= 0:
                    finish_job(b, "kCompleted")
                elif b.energy < rc["mine_energy_per_interval"]:
                    finish_job(b, "kCancelledInsufficientEnergy")
                else:
                    b.energy -= rc["mine_energy_per_interval"]
                    j["chk"] = now + rc["mine_interval"]
                    push_job(p.id, j, "kReachedInterval"); push_bot(b)
            elif j["action"] == "kTransfer":
                ch = j["target_chunk"]; tgt = bots.get(j["target_id"])
                if not tgt:
                    finish_job(b, "kCancelled"); continue
                mv = min(CFG["action_transfer_amount_per_interval"],
                         b.cargo.get(ch["id"], 0), ch["amount"] - j["moved"])
                if mv > 0:
                    b.cargo[ch["id"]] -= mv
                    tgt.cargo[ch["id"]] = tgt.cargo.get(ch["id"], 0) + mv
                    j["moved"] += mv
                    push_bot(tgt)
                if j["moved"] >= ch["amount"] or b.cargo.get(ch["id"], 0) <= 0:
                    finish_job(b, "kCompleted"); check_win()
                elif b.energy < CFG["action_transfer_energy_per_interval"]:
                    finish_job(b, "kCancelledInsufficientEnergy")
                else:
                    b.energy -= CFG["action_transfer_energy_per_interval"]
                    j["chk"] = now + CFG["action_transfer_interval"]
                    push_job(p.id, j, "kReachedInterval"); push_bot(b)
            elif j["action"] == "kBuildBot":
                nb = Bot(random.randrange(1, 2**31), b.player_id, b.x, b.y, "kMiningBot")
                bots[nb.id] = nb
                push_bot(nb)
                finish_job(b, "kCompleted")
        # flush updates
        for p in players.values():
            if not p.ws or p.ws.closed or p.ended: continue
            end = getattr(p, "end_type", None)
            if p.out_bots or p.out_jobs or p.out_land or end:
                upd = {"update_type": end or "kTickUpdate", "player_id": p.id,
                       "time_stamp": now,
                       "bot_updates": list(p.out_bots.values()),
                       "job_updates": p.out_jobs,
                       "land_updates": list(p.out_land.values())}
                p.out_bots, p.out_jobs, p.out_land = {}, [], {}
                try:
                    await p.ws.send_str(json.dumps(upd))
                except Exception:
                    pass
                if end:
                    p.ended = True
                    try: await p.ws.close()
                    except Exception: pass

app = web.Application()
app.router.add_get("/games", h_games)
app.router.add_route("GET", "/map_config", h_map_config)
app.router.add_put("/join_game", h_join)
app.router.add_post("/move", h_move)
app.router.add_post("/scan", h_scan)
app.router.add_post("/mine", h_mine)
app.router.add_post("/transfer", h_transfer)
app.router.add_post("/build_bot", h_build)
app.router.add_get("/update", h_ws)

async def main():
    runner = web.AppRunner(app)
    await runner.setup()
    site = web.TCPSite(runner, "127.0.0.1", PORT)
    await site.start()
    print(f"[mock] listening on 127.0.0.1:{PORT}, game_id={GAME_ID}")
    await sim()

asyncio.run(main())
