#!/usr/bin/env python3
"""MiningBots server emulator — full Run-2 (craft/build) + Run-3 (market).

Implements the documented protocol from apiary.md as faithfully as a local
sim can: the HTTP action endpoints (move/scan/mine/transfer/build_bot/craft/
explode), the /update websocket stream, the full supply chain (raws -> Steel/
Circuit/Composite/Reactor Core -> Rocket Part, win = 20 Rocket Parts), AND the
Run-3 market (/trade_config, /buy, /sell, /cancel_order) with an NPC market
maker, price drift, resting client orders + escrow, and the HOLDING TAX.

The real competition server's market BEHAVIOUR is not published — only the
config field names (trade_config.h). The mechanics below are a best-effort
reconstruction from those names + the client's own MaybeTrade expectations
(commander.h). Treat market-tuned results as directional, not gospel: anything
that wins here by abusing a guessed constant must also be sane on mining alone.

Money is Granite (id 0). Crafted-good ids: 6 Steel, 7 Circuit, 8 Composite,
9 Reactor Core, 10 Rocket Part. Raw ids: 0 Granite, 1 Vibranium, 2 Adamantite,
3 Unobtanium, 4 Copper, 5 Silicon (tier-2: advanced miner only).

Run: /tmp/mbenv/bin/python mock_server.py [port] [seed] [density]
Env knobs (market):
  MOCK_TAX=0          disable the holding tax entirely
  MOCK_TAX_BASIS=granite   tax only granite held (default: total cargo units)
  MOCK_MM=0           disable the NPC market maker (no asks/bids to cross)
  MOCK_START_DELAY_US=N    override market_maker_start_delay (default 5e6 here)
"""
import asyncio, json, os, random, sys, time
from aiohttp import web, WSMsgType

PORT = int(sys.argv[1]) if len(sys.argv) > 1 else 9003
random.seed(int(sys.argv[2]) if len(sys.argv) > 2 else 42)
DENSITY = sys.argv[3] if len(sys.argv) > 3 else "dense"

US = 1_000_000
NOW = lambda: int(time.time() * US)

TAX_ON = os.environ.get("MOCK_TAX", "1") != "0"
TAX_BASIS = os.environ.get("MOCK_TAX_BASIS", "total")  # "total" | "granite"
MM_ON = os.environ.get("MOCK_MM", "1") != "0"
# Wall-clock speedup. Every microsecond interval AND the sim-loop sleep are
# divided by this, so games finish 1/SCALE as fast while the TICK count (and
# hence k20) is preserved — ratios are unchanged. Keep modest (<=6); too high
# and un-scaled HTTP/asyncio latency starts to distort results.
TIME_SCALE = float(os.environ.get("MOCK_TIME_SCALE", "1"))

# ---------------- config (apiary.md, verbatim semantics) ----------------
CFG = {
    "max_x": 30, "max_y": 30,
    "min_players_to_start_game": int(os.environ.get("MOCK_MIN_PLAYERS", "1")),
    "max_players": 4,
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
    "action_explode_interval": 32000, "action_explode_minimum_energy": 200,
    "action_explode_energy_per_radius": 300,
    "tick_interval": 32,
    "terrain_configs": [
        {"name": "Grasslands", "move_interval": 200000, "move_energy_per_interval": 40},
        {"name": "Hills", "move_interval": 200000, "move_energy_per_interval": 80},
        {"name": "Mountains", "move_interval": 200000, "move_energy_per_interval": 120},
    ],
    "resource_configs": [
        {"name": "Granite",      "mine_interval": 400000, "mine_energy_per_interval": 200, "mine_amount_per_interval": 20, "rarity": 0.7, "mine_tier": 1},
        {"name": "Vibranium",    "mine_interval": 400000, "mine_energy_per_interval": 200, "mine_amount_per_interval": 20, "rarity": 0.2, "mine_tier": 1},
        {"name": "Adamantite",   "mine_interval": 800000, "mine_energy_per_interval": 400, "mine_amount_per_interval": 20, "rarity": 0.2, "mine_tier": 1},
        {"name": "Unobtanium",   "mine_interval": 400000, "mine_energy_per_interval": 200, "mine_amount_per_interval": 20, "rarity": 0.1, "mine_tier": 1},
        {"name": "Copper",       "mine_interval": 400000, "mine_energy_per_interval": 200, "mine_amount_per_interval": 20, "rarity": 0.3, "mine_tier": 1},
        {"name": "Silicon",      "mine_interval": 800000, "mine_energy_per_interval": 400, "mine_amount_per_interval": 20, "rarity": 0.3, "mine_tier": 2},
        {"name": "Steel",        "mine_interval": 0, "mine_energy_per_interval": 0, "mine_amount_per_interval": 0, "rarity": 0, "mine_tier": 0},
        {"name": "Circuit",      "mine_interval": 0, "mine_energy_per_interval": 0, "mine_amount_per_interval": 0, "rarity": 0, "mine_tier": 0},
        {"name": "Composite",    "mine_interval": 0, "mine_energy_per_interval": 0, "mine_amount_per_interval": 0, "rarity": 0, "mine_tier": 0},
        {"name": "Reactor Core", "mine_interval": 0, "mine_energy_per_interval": 0, "mine_amount_per_interval": 0, "rarity": 0, "mine_tier": 0},
        {"name": "Rocket Part",  "mine_interval": 0, "mine_energy_per_interval": 0, "mine_amount_per_interval": 0, "rarity": 0, "mine_tier": 0},
    ],
    "win_condition": [{"id": 10, "amount": 20}],
    "craft_recipes": [
        {"name": "Steel",        "output_id": 6,  "output_amount": 1, "craft_energy": 200, "craft_time": 200000,
         "inputs": [{"id": 0, "amount": 3}, {"id": 2, "amount": 1}, {"id": 4, "amount": 1}]},
        {"name": "Circuit",      "output_id": 7,  "output_amount": 1, "craft_energy": 200, "craft_time": 400000,
         "inputs": [{"id": 1, "amount": 2}, {"id": 0, "amount": 1}, {"id": 5, "amount": 1}]},
        {"name": "Composite",    "output_id": 8,  "output_amount": 1, "craft_energy": 300, "craft_time": 200000,
         "inputs": [{"id": 6, "amount": 2}, {"id": 1, "amount": 1}]},
        {"name": "Reactor Core", "output_id": 9,  "output_amount": 1, "craft_energy": 500, "craft_time": 1200000,
         "inputs": [{"id": 2, "amount": 1}, {"id": 3, "amount": 1}, {"id": 5, "amount": 1}]},
        {"name": "Rocket Part",  "output_id": 10, "output_amount": 1, "craft_energy": 800, "craft_time": 2000000,
         "inputs": [{"id": 6, "amount": 2}, {"id": 8, "amount": 1}, {"id": 7, "amount": 1}, {"id": 9, "amount": 1}]},
    ],
    "action_buildbot_resource_cost": {
        "kMiningBot":        [{"id": 1, "amount": 50}],
        "kFactoryBot":       [{"id": 1, "amount": 400}, {"id": 2, "amount": 50}],
        "kAdvancedMinerBot": [{"id": 6, "amount": 10}, {"id": 8, "amount": 10}],
        "kHaulerBot":        [{"id": 6, "amount": 10}, {"id": 7, "amount": 5}],
        "kScoutBot":         [{"id": 6, "amount": 4}],
        "kDisruptorBot":     [{"id": 6, "amount": 4}, {"id": 7, "amount": 2}],
    },
    "variant_configs": [
        {"variant": "kFactoryBot",       "cargo_capacity": -1,   "speed_multiplier": 1.0, "can_mine": False, "can_mine_tier2": False, "scan_radius": 0, "scan_max_distance": 0,  "buff_radius": 0, "mine_speed_multiplier": 1.0, "blast_radius": 0, "aim_radius": 0, "build_energy": 0,    "build_time": 0},
        {"variant": "kMiningBot",        "cargo_capacity": 100,  "speed_multiplier": 1.0, "can_mine": True,  "can_mine_tier2": False, "scan_radius": 2, "scan_max_distance": 7,  "buff_radius": 0, "mine_speed_multiplier": 1.0, "blast_radius": 0, "aim_radius": 0, "build_energy": 0,    "build_time": 0},
        {"variant": "kAdvancedMinerBot", "cargo_capacity": 100,  "speed_multiplier": 1.0, "can_mine": True,  "can_mine_tier2": True,  "scan_radius": 2, "scan_max_distance": 7,  "buff_radius": 0, "mine_speed_multiplier": 1.0, "blast_radius": 0, "aim_radius": 0, "build_energy": 1000, "build_time": 1024000},
        {"variant": "kHaulerBot",        "cargo_capacity": 2000, "speed_multiplier": 1.0, "can_mine": False, "can_mine_tier2": False, "scan_radius": 0, "scan_max_distance": 0,  "buff_radius": 0, "mine_speed_multiplier": 1.0, "blast_radius": 0, "aim_radius": 0, "build_energy": 1500, "build_time": 1500000},
        {"variant": "kScoutBot",         "cargo_capacity": 0,    "speed_multiplier": 2.0, "can_mine": False, "can_mine_tier2": False, "scan_radius": 4, "scan_max_distance": 15, "buff_radius": 2, "mine_speed_multiplier": 2.0, "blast_radius": 0, "aim_radius": 0, "build_energy": 500,  "build_time": 800000},
        {"variant": "kDisruptorBot",     "cargo_capacity": 0,    "speed_multiplier": 2.0, "can_mine": False, "can_mine_tier2": False, "scan_radius": 0, "scan_max_distance": 0,  "buff_radius": 0, "mine_speed_multiplier": 1.0, "blast_radius": 3, "aim_radius": 3, "build_energy": 400,  "build_time": 1000000},
    ],
}
VCFG = {v["variant"]: v for v in CFG["variant_configs"]}

# ---------------- trade config (Run 3) ----------------
# Seed fair prices (granite/unit). Raws cheap; intermediates priced ~ their
# crafting cost so buying a sub-assembly vs crafting it is a real trade-off.
SEED_PRICES = {
    1: 4,    # Vibranium
    2: 6,    # Adamantite
    3: 10,   # Unobtanium
    4: 3,    # Copper
    5: 12,   # Silicon
    6: 8,    # Steel
    7: 16,   # Circuit
    8: 14,   # Composite
    9: 30,   # Reactor Core
}
TRADE_CFG = {
    "market_maker_start_delay": int(os.environ.get("MOCK_START_DELAY_US", 5_000_000)),
    "market_refresh_interval": 2_000_000,
    "market_tiers": 5,
    "market_tier_base_qty": 10,
    "market_tier_qty_step": 10,
    "market_spread": 2,
    "market_tier_price_step": 1,
    "market_price_drift_factor": 0.05,
    "market_price_min": 1,
    "market_price_max": 100,
    "market_initial_prices": [{"id": k, "price": v} for k, v in SEED_PRICES.items()],
    "market_holding_cap_base": 200,
    "market_holding_cap_per_bot": 150,
    "market_tax_step_pct": 20,
    "market_tax_energy_per_step": 20,
    "market_tax_max_pct": 400,
}

# ---------------- load GROUND-TRUTH config from the live server ----------------
# config/live_map_config.json and config/live_trade_config.json are pulled
# verbatim from trainers.tnkr.be (GET /map_config, /trade_config) so the mock's
# recipes, build costs, seed prices and tax curve EXACTLY match Friday's server.
# The built-in CFG/TRADE_CFG above are only a fallback if the files are absent.
# (The live map is 100x100; override with MOCK_W/MOCK_H to iterate fast — only
# the dimensions change, the resource layout is still generated locally.)
_HERE = os.path.dirname(os.path.abspath(__file__))
def _load_json(name):
    for path in (os.path.join(_HERE, "config", name), os.path.join(_HERE, name)):
        try:
            with open(path) as fh:
                return json.load(fh)
        except Exception:
            continue
    return None
_live = _load_json("live_map_config.json")
if _live:
    CFG.update(_live)
    print("[mock] loaded live_map_config.json (real recipes/costs/map)")
_livetc = _load_json("live_trade_config.json")
if _livetc:
    TRADE_CFG.update(_livetc)
    SEED_PRICES = {p["id"]: p["price"] for p in TRADE_CFG.get("market_initial_prices", [])}
    print("[mock] loaded live_trade_config.json (real seed prices/tax)")
if os.environ.get("MOCK_W"): CFG["max_x"] = int(os.environ["MOCK_W"])
if os.environ.get("MOCK_H"): CFG["max_y"] = int(os.environ["MOCK_H"])
CFG["min_players_to_start_game"] = int(os.environ.get("MOCK_MIN_PLAYERS", "1"))
VCFG = {v["variant"]: v for v in CFG["variant_configs"]}

# Apply the wall-clock speedup. ONLY true duration fields (microseconds) are
# divided — never per-interval rates (energy/amount per interval) or counts.
# tick_interval (the reported cadence) is left intact; the sim-loop sleep is
# scaled separately below so the tick COUNT per job stays constant.
def _scale_times():
    if TIME_SCALE == 1.0:
        return
    s = TIME_SCALE
    for k in ("energy_recharge_interval", "action_scan_interval",
              "action_transfer_interval", "action_buildbot_interval",
              "action_explode_interval"):
        CFG[k] = max(1, int(CFG[k] / s))
    for t in CFG["terrain_configs"]:
        t["move_interval"] = max(1, int(t["move_interval"] / s))
    for r in CFG["resource_configs"]:
        if r["mine_interval"]:
            r["mine_interval"] = max(1, int(r["mine_interval"] / s))
    for r in CFG["craft_recipes"]:
        r["craft_time"] = max(1, int(r["craft_time"] / s))
    for v in CFG["variant_configs"]:
        if v["build_time"]:
            v["build_time"] = max(1, int(v["build_time"] / s))
    for k in ("market_maker_start_delay", "market_refresh_interval"):
        TRADE_CFG[k] = max(1, int(TRADE_CFG[k] / s))
_scale_times()
SIM_SLEEP = (CFG["tick_interval"] / 1000.0) / TIME_SCALE  # sleep also scaled

GAME_ID = random.randrange(1, 2**31)
# Mock keys (mockmatch.sh) + the real comp keys (so comp configs work locally).
PLAYER_KEYS = {1993199023, 3456024520, 3679553313, 3804055351,
               922612440, 3128012265, 3811805398}

# ---------------- world gen ----------------
W, H = CFG["max_x"], CFG["max_y"]
SPAWNS = [(2, 2), (27, 2), (2, 27), (27, 27)]

class Tile:
    __slots__ = ("terrain", "res")
    def __init__(s, terrain=0, res=None):
        s.terrain, s.res = terrain, (res or {})
    @property
    def traversable(s):
        # crafted-good ids never block; only un-mined raw deposits are walls
        return sum(a for r, a in s.res.items() if a > 0) == 0

grid = [[Tile(0) for _ in range(H)] for _ in range(W)]

def near_spawn(x, y):
    return any(abs(x - sx) <= 2 and abs(y - sy) <= 2 for sx, sy in SPAWNS)

def place_mass(rid, target_mass, lo, hi, terrain):
    """Scatter tiles of `rid` until cumulative mass >= target_mass. Mass-based so
    the map is guaranteed to hold enough raw to actually CRAFT 20 rockets — a
    tile-count map silently starved Silicon/Copper and capped every strategy at
    ~14 (a map artifact, not a strategy result)."""
    placed = 0
    tries = 0
    cap_tries = max(2000, int(target_mass / max(1, lo)) * 200)
    while placed < target_mass and tries < cap_tries:
        tries += 1
        x, y = random.randrange(W), random.randrange(H)
        t = grid[x][y]
        if near_spawn(x, y) or t.res:
            continue
        t.terrain = terrain
        amt = random.randint(lo, hi)
        t.res[rid] = amt
        placed += amt
        if rid != 0 and random.random() < 0.5:
            t.res[0] = random.randint(40, 150)  # granite mixed in (free money)

# Mass needed to CRAFT 20 rockets (real recipes): Granite~540 Adam~200 Copper~800
# Vib~300 Unob~80 Silicon~400. Provision a buffer over that so mining alone can
# win — and SCALE by player count, since all players share ONE resource pool (a
# 4-player arena on a 1-player map starves everyone to 0 rockets — a contention
# artifact, not a strategy result).
MASS = (1.25 if DENSITY == "sparse" else 1.7) * max(1, CFG["min_players_to_start_game"])
place_mass(1, int(300 * MASS), 80, 200, 1)   # Vibranium
place_mass(2, int(200 * MASS), 40, 90,  2)   # Adamantite
place_mass(3, int(80  * MASS), 25, 60,  2)   # Unobtanium
place_mass(4, int(800 * MASS), 60, 140, 1)   # Copper   (biggest sink: 10/Steel)
_si_mass = int(os.environ.get("MOCK_SI_MASS", str(int(400 * MASS))))
place_mass(5, _si_mass, 30, 70,  2)          # Silicon  (tier 2: 10/Circuit+10/Reactor)
place_mass(0, int(900 * MASS), 60, 220, 1)   # Granite walls (money + Steel/Circuit)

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
        s.job = None
        s.cargo = {}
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

players = {}
bots = {}
orders = {}          # order_id -> resting client order dict
started = False
game_over = False
game_start_us = 0
last_mm_refresh = 0
# NPC ladders, regenerated each refresh: fair[rid], npc_ask[rid]=[[price,qty]], npc_bid[rid]
fair = dict(SEED_PRICES)
npc_ask, npc_bid = {}, {}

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
    players[pid].out_jobs.append(
        {"id": job["id"], "action": job["action"], "status": status,
         "target_position": job.get("target_position", {"x": 0, "y": 0}),
         "target_id": job.get("target_id", 0),
         "target_chunk": job.get("target_chunk", {"id": 0, "amount": 0}),
         "job_start_time": job.get("start", 0),
         "time_when_checkpoint": job.get("chk", 0)})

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

# ---------------- HTTP: info ----------------
async def h_games(req):
    status = "kEnded" if game_over else "kOpen"
    return web.json_response([{"game_id": GAME_ID, "game_status": status,
        "current_players": len(players), "max_players": CFG["max_players"],
        "game_name": "mock game"}])

async def h_map_config(req):
    return web.json_response(CFG)

async def h_trade_config(req):
    return web.json_response(TRADE_CFG)

def qjson(req):
    return json.loads(req.query["request"])

async def h_players(req):
    return web.json_response([{"player_id": p.id, "player_name": p.name}
                              for p in players.values()])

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

# ---------------- HTTP: actions ----------------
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
    rad = VCFG.get(b.variant, {}).get("scan_radius") or CFG["action_scan_radius"]
    j = new_job(b, "kScan", target_position={"x": tx, "y": ty},
                scan_rad=rad, chk=NOW() + CFG["action_scan_interval"])
    push_bot(b); push_job(p.id, j, "kNotStarted")
    return web.json_response({"job_id": j["id"]})

async def h_mine(req):
    d = qjson(req); p = auth(d)
    if not p: return ERR("kInvalidPlayer")
    b = get_bot(d, p)
    if not b or b.job: return ERR("kInvalidBotOrBusy")
    v = VCFG.get(b.variant, {})
    if not v.get("can_mine"): return ERR("kInvalidMineCannotMine")
    tx, ty = d["target_position"]["x"], d["target_position"]["y"]
    rid, amt = d["target_chunk"]["id"], d["target_chunk"]["amount"]
    if not (0 <= tx < W and 0 <= ty < H): return ERR("kInvalidMine")
    if abs(tx-b.x) > 1 or abs(ty-b.y) > 1: return ERR("kInvalidMineTooFar")
    if grid[tx][ty].res.get(rid, 0) <= 0: return ERR("kInvalidMineNoResource")
    rc = CFG["resource_configs"][rid]
    if rc["mine_tier"] >= 2 and not v.get("can_mine_tier2"):
        return ERR("kInvalidMineTierTooHigh")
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
    variant = d.get("variant", "kMiningBot")
    cost = CFG["action_buildbot_resource_cost"].get(variant)
    if cost is None: return ERR("kInvalidBuildVariant")
    vc = VCFG.get(variant, {})
    energy = vc.get("build_energy") or CFG["action_buildbot_energy"]
    btime = vc.get("build_time") or CFG["action_buildbot_interval"]
    if b.energy < energy: return ERR("kInsufficientEnergy")
    for c in cost:
        if b.cargo.get(c["id"], 0) < c["amount"]:
            return ERR("kInsufficientResources")
    for c in cost:
        b.cargo[c["id"]] -= c["amount"]
    b.energy -= energy
    j = new_job(b, "kBuildBot", build_variant=variant,
                target_position={"x": b.x, "y": b.y}, chk=NOW() + btime)
    push_bot(b); push_job(p.id, j, "kNotStarted")
    return web.json_response({"job_id": j["id"]})

async def h_craft(req):
    d = qjson(req); p = auth(d)
    if not p: return ERR("kInvalidPlayer")
    b = get_bot(d, p)
    if not b or b.job or b.variant != "kFactoryBot": return ERR("kInvalidBotOrBusy")
    rid = d.get("recipe_id")
    if rid is None or rid < 0 or rid >= len(CFG["craft_recipes"]):
        return ERR("kInvalidRecipe")
    r = CFG["craft_recipes"][rid]
    if b.energy < r["craft_energy"]: return ERR("kInsufficientEnergy")
    for inp in r["inputs"]:
        if b.cargo.get(inp["id"], 0) < inp["amount"]:
            return ERR("kInsufficientResources")
    for inp in r["inputs"]:
        b.cargo[inp["id"]] -= inp["amount"]
    b.energy -= r["craft_energy"]
    j = new_job(b, "kCraft", recipe_id=rid,
                target_position={"x": b.x, "y": b.y},
                target_chunk={"id": r["output_id"], "amount": r["output_amount"]},
                chk=NOW() + r["craft_time"])
    push_bot(b); push_job(p.id, j, "kNotStarted")
    return web.json_response({"job_id": j["id"]})

async def h_explode(req):
    d = qjson(req); p = auth(d)
    if not p: return ERR("kInvalidPlayer")
    b = get_bot(d, p)
    if not b or b.variant != "kDisruptorBot": return ERR("kInvalidBotOrBusy")
    if b.energy < CFG["action_explode_minimum_energy"]: return ERR("kInsufficientEnergy")
    rad = VCFG["kDisruptorBot"]["blast_radius"]
    for o in bots.values():
        if o.id != b.id and abs(o.x - b.x) <= rad and abs(o.y - b.y) <= rad:
            o.energy = 0; push_bot(o)
    bots.pop(b.id, None)
    return web.json_response({"job_id": 0, "result": "kSuccess"})

def reset_game():
    """Wipe all match state for a fresh game (keeps the generated map)."""
    global started, game_over, game_start_us, last_mm_refresh
    players.clear(); bots.clear(); orders.clear()
    started = False; game_over = False; game_start_us = 0; last_mm_refresh = 0
    fair.clear(); fair.update(SEED_PRICES)
    npc_ask.clear(); npc_bid.clear()
    print("[mock] game reset")

async def h_restart(req):
    reset_game()
    return web.json_response("kSuccess")

# ---------------- market engine ----------------
def regen_ladders():
    """Rebuild the NPC maker ladders from current fair prices."""
    if not MM_ON:
        npc_ask.clear(); npc_bid.clear(); return
    tiers = TRADE_CFG["market_tiers"]
    base = TRADE_CFG["market_tier_base_qty"]
    qstep = TRADE_CFG["market_tier_qty_step"]
    pstep = TRADE_CFG["market_tier_price_step"]
    spread = TRADE_CFG["market_spread"]
    pmin, pmax = TRADE_CFG["market_price_min"], TRADE_CFG["market_price_max"]
    for rid, f in fair.items():
        asks, bids = [], []
        for k in range(tiers):
            ap = min(pmax, f + spread + k * pstep)
            bp = max(pmin, f - spread - k * pstep)
            q = base + k * qstep
            asks.append([ap, q]); bids.append([bp, q])
        npc_ask[rid] = asks
        npc_bid[rid] = bids

def drift(rid, signed_units):
    """Trades move the fair price: net buying lifts it, net selling drops it."""
    f = fair.get(rid)
    if f is None: return
    df = TRADE_CFG["market_price_drift_factor"]
    f += df * signed_units
    fair[rid] = max(TRADE_CFG["market_price_min"],
                    min(TRADE_CFG["market_price_max"], round(f)))

async def h_buy(req):
    # MOCK_BUY_HANG: simulate the real server's dead market — never respond.
    # The client's cpr::Timeout must turn this into a no-op, not a freeze.
    if os.environ.get("MOCK_BUY_HANG"):
        await asyncio.sleep(600)
    d = qjson(req); p = auth(d)
    if not p: return ERR("kInvalidPlayer")
    b = get_bot(d, p)
    if not b or b.variant != "kFactoryBot": return ERR("kInvalidBotOrBusy")
    if NOW() - game_start_us < TRADE_CFG["market_maker_start_delay"]:
        return ERR("kMarketNotOpen")
    rid = d["resource_id"]; qty = d["quantity"]; limit = d["limit_price"]
    if rid not in fair: return ERR("kInvalidTradeResource")
    if qty <= 0 or limit <= 0: return ERR("kInvalidTrade")
    asks = npc_ask.get(rid, [])
    filled = 0; spent = 0
    # cross the NPC ask ladder cheapest-first, paying the resting ask price
    for tier in asks:
        if filled >= qty: break
        ap, aq = tier
        if ap > limit or aq <= 0: continue
        can_afford = b.cargo.get(0, 0) // ap if ap > 0 else 0
        take = min(qty - filled, aq, can_afford)
        if take <= 0: continue
        b.cargo[0] = b.cargo.get(0, 0) - take * ap
        b.cargo[rid] = b.cargo.get(rid, 0) + take
        tier[1] -= take
        filled += take; spent += take * ap
    if filled:
        drift(rid, filled)  # buying pressure lifts the price
        push_bot(b)
    remainder = qty - filled
    oid = 0
    # rest the unfilled remainder as a bid order, escrowing granite at the limit
    if remainder > 0 and b.cargo.get(0, 0) >= remainder * limit:
        oid = random.randrange(1, 2**31)
        b.cargo[0] -= remainder * limit
        orders[oid] = {"order_id": oid, "player_id": p.id, "bot_id": b.id,
                       "side": "buy", "resource_id": rid, "qty": remainder,
                       "price": limit, "escrow": remainder * limit}
        push_bot(b)
    return web.json_response({"order_id": oid, "filled": filled,
                              "spent": spent, "resting": remainder if oid else 0})

async def h_sell(req):
    d = qjson(req); p = auth(d)
    if not p: return ERR("kInvalidPlayer")
    b = get_bot(d, p)
    if not b or b.variant != "kFactoryBot": return ERR("kInvalidBotOrBusy")
    if NOW() - game_start_us < TRADE_CFG["market_maker_start_delay"]:
        return ERR("kMarketNotOpen")
    rid = d["resource_id"]; qty = d["quantity"]; limit = d["limit_price"]
    if rid not in fair: return ERR("kInvalidTradeResource")
    if qty <= 0: return ERR("kInvalidTrade")
    if b.cargo.get(rid, 0) < qty: return ERR("kInsufficientResources")
    bids = npc_bid.get(rid, [])
    filled = 0; got = 0
    for tier in bids:
        if filled >= qty: break
        bp, bq = tier
        if bp < limit or bq <= 0: continue
        take = min(qty - filled, bq, b.cargo.get(rid, 0))
        if take <= 0: continue
        b.cargo[rid] -= take
        b.cargo[0] = b.cargo.get(0, 0) + take * bp
        tier[1] -= take
        filled += take; got += take * bp
    if filled:
        drift(rid, -filled)  # selling pressure drops the price
        push_bot(b)
    remainder = qty - filled
    oid = 0
    if remainder > 0:  # rest the unfilled remainder as an ask (escrow the goods)
        oid = random.randrange(1, 2**31)
        b.cargo[rid] -= remainder
        orders[oid] = {"order_id": oid, "player_id": p.id, "bot_id": b.id,
                       "side": "sell", "resource_id": rid, "qty": remainder,
                       "price": limit, "escrow_res": remainder}
        push_bot(b)
    return web.json_response({"order_id": oid, "filled": filled,
                              "received": got, "resting": remainder if oid else 0})

async def h_cancel(req):
    d = qjson(req); p = auth(d)
    if not p: return ERR("kInvalidPlayer")
    oid = d.get("order_id")
    o = orders.get(oid)
    if not o or o["player_id"] != p.id: return ERR("kInvalidOrder")
    b = bots.get(o["bot_id"])
    if b:  # refund escrow to the owning factory
        if o["side"] == "buy":
            b.cargo[0] = b.cargo.get(0, 0) + o["escrow"]
        else:
            b.cargo[o["resource_id"]] = b.cargo.get(o["resource_id"], 0) + o["escrow_res"]
        push_bot(b)
    orders.pop(oid, None)
    return web.json_response({"result": "kSuccess"})

def match_resting():
    """At each refresh, try to fill resting client orders against fresh NPC ladders."""
    for oid in list(orders.keys()):
        o = orders.get(oid)
        if not o: continue
        b = bots.get(o["bot_id"])
        if not b: orders.pop(oid, None); continue
        rid = o["resource_id"]
        if o["side"] == "buy":
            for tier in npc_ask.get(rid, []):
                if o["qty"] <= 0: break
                ap, aq = tier
                if ap > o["price"] or aq <= 0: continue
                take = min(o["qty"], aq)
                b.cargo[rid] = b.cargo.get(rid, 0) + take
                refund = take * (o["price"] - ap)  # paid escrow at limit; rebate diff
                if refund > 0: b.cargo[0] = b.cargo.get(0, 0) + refund
                o["escrow"] -= take * o["price"]
                o["qty"] -= take; tier[1] -= take; drift(rid, take); push_bot(b)
        else:
            for tier in npc_bid.get(rid, []):
                if o["qty"] <= 0: break
                bp, bq = tier
                if bp < o["price"] or bq <= 0: continue
                take = min(o["qty"], bq)
                b.cargo[0] = b.cargo.get(0, 0) + take * bp
                o["escrow_res"] -= take
                o["qty"] -= take; tier[1] -= take; drift(rid, -take); push_bot(b)
        if o["qty"] <= 0:
            orders.pop(oid, None)

def player_holding_cap(pid):
    # cap = base + per_bot * (NON-factory bot count). Factory bots do NOT raise it.
    nbots = sum(1 for x in bots.values()
                if x.player_id == pid and x.variant != "kFactoryBot")
    return TRADE_CFG["market_holding_cap_base"] + TRADE_CFG["market_holding_cap_per_bot"] * nbots

def player_holdings(pid):
    # Total holdings = ALL resources (incl. granite id 0) across ALL the player's
    # bots, PLUS resources escrowed in this player's resting orders (buy escrows
    # granite, sell escrows the goods).
    total = 0
    for b in bots.values():
        if b.player_id == pid:
            total += sum(a for a in b.cargo.values() if a > 0)
    for o in orders.values():
        if o.get("pid") == pid:
            total += o.get("escrow", 0) + o.get("escrow_res", 0)
    return total

def player_regen(pid):
    # Effective energy regen PER INTERVAL for every one of this player's bots.
    # For each market_tax_step_pct over the holding cap, lose market_tax_energy_
    # per_step of regen, down to ZERO at market_tax_max_pct over cap.
    full = CFG["energy_recharge_per_interval"]
    if not TAX_ON:
        return full
    cap = player_holding_cap(pid)
    held = player_holdings(pid)
    if held <= cap or cap <= 0:
        return full
    over_pct = (held - cap) * 100 // cap
    steps = min(over_pct // TRADE_CFG["market_tax_step_pct"],
                TRADE_CFG["market_tax_max_pct"] // TRADE_CFG["market_tax_step_pct"])
    return max(0, full - steps * TRADE_CFG["market_tax_energy_per_step"])

# ---------------- websocket ----------------
async def h_ws(req):
    ws = web.WebSocketResponse()
    await ws.prepare(req)
    await ws.send_str(json.dumps({"message": "Greetings to client?, please send subscribe request."}))
    p = None
    async for msg in ws:
        if msg.type != WSMsgType.TEXT: continue
        d = json.loads(msg.data)
        q = players.get(d.get("player_id"))
        if not q or q.key != d.get("player_key"): continue
        p = q; p.ws = ws
        print(f"[mock] subscribed: {p.name}")
        if all(x.ws for x in players.values()) and len(players) >= CFG["min_players_to_start_game"]:
            start_game()
        while not ws.closed and not p.ended:
            await asyncio.sleep(0.032)
        break
    return ws

def start_game():
    global started, game_start_us, last_mm_refresh
    if started: return
    started = True
    game_start_us = NOW()
    last_mm_refresh = game_start_us
    regen_ladders()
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
    winners = []
    for p in players.values():
        held = {}
        for b in bots.values():
            if b.player_id == p.id and b.variant == "kFactoryBot":
                for r, a in b.cargo.items():
                    held[r] = held.get(r, 0) + a
        if all(held.get(r, 0) >= a for r, a in quota.items()):
            winners.append(p.id)
    if winners:
        game_over = True
        print(f"[mock] WINNER player(s): {winners}")
        for p in players.values():
            p.end_type = "kEndInWin" if p.id in winners else "kEndInLoss"

async def sim():
    global last_mm_refresh
    last_recharge = NOW()
    while True:
        await asyncio.sleep(SIM_SLEEP)
        now = NOW()
        if not started: continue
        if now - last_recharge >= CFG["energy_recharge_interval"]:
            last_recharge = now
            regen_by_player = {pid: player_regen(pid) for pid in players}
            for b in bots.values():
                gain = regen_by_player.get(b.player_id, CFG["energy_recharge_per_interval"])
                if gain > 0 and b.energy < CFG["max_bot_energy"]:
                    b.energy = min(CFG["max_bot_energy"], b.energy + gain)
                    push_bot(b)
        # market refresh (holding tax is applied continuously via player_regen)
        if (now - game_start_us >= TRADE_CFG["market_maker_start_delay"] and
                now - last_mm_refresh >= TRADE_CFG["market_refresh_interval"]):
            last_mm_refresh = now
            regen_ladders()
            match_resting()
        for b in list(bots.values()):
            j = b.job
            if not j or now < j["chk"]: continue
            p = players[b.player_id]
            act = j["action"]
            if act == "kScan":
                tp = j["target_position"]
                reveal(p, tp["x"], tp["y"], j.get("scan_rad", CFG["action_scan_radius"]), True)
                finish_job(b, "kCompleted")
            elif act == "kMove":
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
            elif act == "kMine":
                tp, ch = j["target_position"], j["target_chunk"]
                tile = grid[tp["x"]][tp["y"]]
                rc = CFG["resource_configs"][ch["id"]]
                cap = VCFG.get(b.variant, {}).get("cargo_capacity", 100)
                room = 10**9 if cap < 0 else cap - sum(b.cargo.values())
                take = min(rc["mine_amount_per_interval"], tile.res.get(ch["id"], 0),
                           ch["amount"] - j["mined"], max(0, room))
                if take > 0:
                    tile.res[ch["id"]] = tile.res.get(ch["id"], 0) - take
                    b.cargo[ch["id"]] = b.cargo.get(ch["id"], 0) + take
                    j["mined"] += take
                    push_land_all(tp["x"], tp["y"])
                full = cap >= 0 and sum(b.cargo.values()) >= cap
                if j["mined"] >= ch["amount"] or tile.res.get(ch["id"], 0) <= 0 or full:
                    finish_job(b, "kCompleted")
                elif b.energy < rc["mine_energy_per_interval"]:
                    finish_job(b, "kCancelledInsufficientEnergy")
                else:
                    b.energy -= rc["mine_energy_per_interval"]
                    j["chk"] = now + rc["mine_interval"]
                    push_job(p.id, j, "kReachedInterval"); push_bot(b)
            elif act == "kTransfer":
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
            elif act == "kBuildBot":
                nb = Bot(random.randrange(1, 2**31), b.player_id, b.x, b.y,
                         j.get("build_variant", "kMiningBot"))
                bots[nb.id] = nb
                push_bot(nb)
                finish_job(b, "kCompleted")
            elif act == "kCraft":
                ch = j["target_chunk"]
                b.cargo[ch["id"]] = b.cargo.get(ch["id"], 0) + ch["amount"]
                finish_job(b, "kCompleted"); check_win()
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
app.router.add_route("GET", "/trade_config", h_trade_config)
app.router.add_get("/players", h_players)
app.router.add_put("/join_game", h_join)
app.router.add_post("/move", h_move)
app.router.add_post("/scan", h_scan)
app.router.add_post("/mine", h_mine)
app.router.add_post("/transfer", h_transfer)
app.router.add_post("/build_bot", h_build)
app.router.add_post("/craft", h_craft)
app.router.add_post("/explode", h_explode)
app.router.add_post("/buy", h_buy)
app.router.add_post("/sell", h_sell)
app.router.add_post("/cancel_order", h_cancel)
app.router.add_post("/restart_game", h_restart)
app.router.add_get("/update", h_ws)

async def main():
    runner = web.AppRunner(app)
    await runner.setup()
    site = web.TCPSite(runner, "127.0.0.1", PORT)
    await site.start()
    print(f"[mock] listening on 127.0.0.1:{PORT}, game_id={GAME_ID} "
          f"(tax={'on' if TAX_ON else 'off'}/{TAX_BASIS}, mm={'on' if MM_ON else 'off'})")
    await sim()

asyncio.run(main())
