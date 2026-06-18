#!/usr/bin/env python3
"""
Trade GUI — order book via /trades WS, manual buy/sell.

Usage:
    sudo python3 trade_ui.py --host trainers.tnkr.be --port 35004 \
                        --player-key <key> --player-id <id> \
                        --bot-id <factory_bot_id>

"""

import argparse, json, threading, time, urllib.parse, urllib.request, urllib.error
import websocket
from flask import Flask, jsonify, render_template_string, request

STATE_LOCK = threading.Lock()
STATE = {
    "game_id": None,
    "player_id": None,
    "player_key": None,
    "bot_id": None,
    "server": None,
    "order_book": {},     # int resource_id -> {fair_price, bids, asks}
    "resource_names": {}, # int resource_id -> name
    "last_trades": [],
    "raw_msgs": [],
    "ws_status": "disconnected",
    "errors": [],
}

app = Flask(__name__)

def server_url():  return f"http://{STATE['server']}"
def server_ws():   return f"ws://{STATE['server']}/trades"

def http_get(path):
    with urllib.request.urlopen(server_url() + path, timeout=5) as r:
        return json.loads(r.read())

def http_post(path, params):
    q = urllib.parse.quote(json.dumps(params))
    req = urllib.request.Request(f"{server_url()}{path}?request={q}", method="POST")
    try:
        with urllib.request.urlopen(req, timeout=5) as r:
            return {"ok": True, "data": json.loads(r.read())}
    except urllib.error.HTTPError as e:
        body = e.read().decode()
        try:    return {"ok": False, "data": json.loads(body)}
        except: return {"ok": False, "data": {"error": body}}

def push_error(msg):
    with STATE_LOCK:
        STATE["errors"].append(msg)
        STATE["errors"] = STATE["errors"][-10:]


# ---------------------------------------------------------------------------
# Bootstrap
# ---------------------------------------------------------------------------

def bootstrap(args):
    with STATE_LOCK:
        STATE["server"]     = f"{args.host}:{args.port}"
        STATE["player_key"] = args.player_key
        STATE["player_id"]  = args.player_id
        STATE["bot_id"]     = args.bot_id

    try:
        games = http_get("/games")
        gid = games[0]["game_id"]
        with STATE_LOCK: STATE["game_id"] = gid
        print(f"game_id: {gid}")
    except Exception as e:
        print(f"list games failed: {e}"); return

    try:
        mc = http_get(f"/map_config?game_id={STATE['game_id']}")
        names = {i: r["name"] for i, r in enumerate(mc.get("resource_configs", []))}
        with STATE_LOCK: STATE["resource_names"] = names
        print(f"resources: {names}")
    except Exception as e:
        print(f"map_config failed: {e}")

    if not args.player_id:
        try:
            body = {"game_id": STATE["game_id"], "player_name": args.player_name,
                    "player_key": args.player_key}
            req = urllib.request.Request(
                f"{server_url()}/join_game?request={urllib.parse.quote(json.dumps(body))}",
                method="PUT")
            with urllib.request.urlopen(req, timeout=5) as r:
                resp = json.loads(r.read())
            pid = resp.get("player_id")
            if pid:
                with STATE_LOCK: STATE["player_id"] = pid
                print(f"player_id: {pid}")
        except Exception as e:
            print(f"join_game failed: {e}")


# ---------------------------------------------------------------------------
# /trades WebSocket
# ---------------------------------------------------------------------------

def trades_ws_thread():
    def on_open(ws):
        with STATE_LOCK: STATE["ws_status"] = "connected"
        print("[trades] open")

    def on_message(ws, msg):
        if isinstance(msg, bytes):
            msg = msg.decode("utf-8", errors="replace")
        print(f"[trades] {msg[:200]}")
        try: data = json.loads(msg)
        except Exception as e:
            push_error(f"json: {e}"); return

        if "message" in data:          # greeting — send subscription
            with STATE_LOCK: gid = STATE["game_id"]
            sub = json.dumps({"game_id": gid})
            print(f"[trades] greeting -> sub {sub}")
            ws.send(sub)
            return

        with STATE_LOCK:
            STATE["raw_msgs"].append(msg[:500])
            STATE["raw_msgs"] = STATE["raw_msgs"][-5:]
            if "resources" in data:
                for e in data["resources"]:
                    rid = e["resource_id"]
                    STATE["order_book"][rid] = {
                        "fair_price": e.get("fair_price", 0),
                        "bids": sorted(e.get("bids", []), key=lambda o: -o["price_per_unit"]),
                        "asks": sorted(e.get("asks", []), key=lambda o:  o["price_per_unit"]),
                    }
            if "resource_id" in data and "quantity" in data and "price_per_unit" in data:
                STATE["last_trades"].append({
                    "resource_id": data["resource_id"],
                    "side": data.get("side", "?"),
                    "qty": data["quantity"],
                    "price": data["price_per_unit"],
                })
                STATE["last_trades"] = STATE["last_trades"][-50:]

    def on_error(ws, err):
        print(f"[trades] error: {err}")
        with STATE_LOCK: STATE["ws_status"] = f"error: {err}"
        push_error(str(err))

    def on_close(ws, *_):
        print("[trades] closed")
        with STATE_LOCK: STATE["ws_status"] = "disconnected"

    while True:
        with STATE_LOCK: gid = STATE["game_id"]
        if not gid: time.sleep(2); continue
        try:
            websocket.WebSocketApp(
                server_ws(),
                on_open=on_open, on_message=on_message,
                on_error=on_error, on_close=on_close,
            ).run_forever()
        except Exception as e:
            push_error(str(e)); print(f"[trades] reconnect err: {e}")
        time.sleep(3)


# ---------------------------------------------------------------------------
# Routes
# ---------------------------------------------------------------------------

@app.route("/api/state")
def api_state():
    with STATE_LOCK:
        return jsonify({
            "game_id":        STATE["game_id"],
            "player_id":      STATE["player_id"],
            "bot_id":         STATE["bot_id"],
            "ws_status":      STATE["ws_status"],
            "resource_names": STATE["resource_names"],
            "order_book":     STATE["order_book"],
            "last_trades":    STATE["last_trades"][-20:],
            "raw_msgs":       STATE["raw_msgs"],
            "errors":         STATE["errors"],
        })

@app.route("/api/trade", methods=["POST"])
def api_trade():
    body = request.get_json(force=True)
    side = body.get("side")
    with STATE_LOCK:
        gid, pid, pkey = STATE["game_id"], STATE["player_id"], STATE["player_key"]

    if side not in ("buy", "sell"):
        return jsonify({"ok": False, "error": "side must be buy or sell"}), 400
    try:
        bot_id      = int(body["bot_id"])
        resource_id = int(body["resource_id"])
        quantity    = int(body["quantity"])
        limit_price = int(body["limit_price"])
    except (KeyError, ValueError) as e:
        return jsonify({"ok": False, "error": f"bad params: {e}"}), 400

    if resource_id == 0: return jsonify({"ok": False, "error": "cannot trade granite"}), 400
    if quantity    <= 0: return jsonify({"ok": False, "error": "quantity must be > 0"}), 400
    if limit_price <= 0: return jsonify({"ok": False, "error": "limit_price must be > 0"}), 400

    result = http_post(f"/{side}", {
        "game_id": gid, "player_id": pid, "player_key": pkey,
        "bot_id": bot_id, "resource_id": resource_id,
        "quantity": quantity, "limit_price": limit_price,
    })
    print(f"[{side}] {result}")
    return jsonify(result)

@app.route("/api/cancel", methods=["POST"])
def api_cancel():
    body = request.get_json(force=True)
    with STATE_LOCK:
        gid, pid, pkey = STATE["game_id"], STATE["player_id"], STATE["player_key"]
    try:    order_id = int(body["order_id"])
    except: return jsonify({"ok": False, "error": "bad order_id"}), 400
    result = http_post("/cancel_order",
        {"game_id": gid, "player_id": pid, "player_key": pkey, "order_id": order_id})
    print(f"[cancel] {result}")
    return jsonify(result)


# ---------------------------------------------------------------------------
# Frontend (Jinja2-safe: no {{ }} in JS, only ${} template literals)
# ---------------------------------------------------------------------------

HTML = """<!DOCTYPE html>
<html><head><meta charset="utf-8"><title>Trade UI</title>
<style>
*{box-sizing:border-box}
body{font-family:monospace;background:#111;color:#ddd;margin:0;padding:12px;font-size:13px}
h2{color:#fff;margin:0 0 8px;font-size:16px}
h3{color:#aaa;margin:8px 0 4px;font-size:13px;border-bottom:1px solid #333;padding-bottom:3px}
.grid{display:grid;grid-template-columns:1fr 1fr;gap:12px}
.panel{background:#1a1a1a;border:1px solid #333;border-radius:4px;padding:10px}
table{width:100%;border-collapse:collapse}
th{color:#888;font-weight:normal;text-align:left;padding:2px 6px;border-bottom:1px solid #333}
td{padding:2px 6px}
.bid{color:#4af}.ask{color:#f84}.fair{color:#8f8}.dim{color:#555}
input,select{background:#222;border:1px solid #444;color:#ddd;padding:4px 6px;border-radius:3px;font-family:monospace;font-size:13px;width:100%}
button{background:#333;border:1px solid #555;color:#ddd;padding:5px 12px;border-radius:3px;cursor:pointer;font-family:monospace;font-size:13px}
button:hover{background:#444}
.bbuy{border-color:#48f;color:#48f}.bsell{border-color:#f84;color:#f84}.bcancel{border-color:#f44;color:#f44}
.row{display:flex;gap:8px;align-items:center;margin:5px 0}
.row label{color:#888;min-width:90px;flex-shrink:0}
#st{font-size:11px;color:#666;margin-bottom:8px}
.ok{color:#4f4}.err{color:#f44}.errb{color:#f88}
#rb{margin-top:8px;padding:6px;border-radius:3px;min-height:22px;font-size:12px}
.rok{background:#1a3a1a;color:#8f8;border:1px solid #3a6a3a}
.rerr{background:#3a1a1a;color:#f88;border:1px solid #6a3a3a}
.tabs{display:flex;gap:4px;margin-bottom:8px;flex-wrap:wrap}
.tab{padding:3px 10px;cursor:pointer;border-radius:3px 3px 0 0;background:#222;border:1px solid #333}
.tab.on{background:#1a1a1a;color:#fff}
pre{background:#0a0a0a;padding:6px;border-radius:3px;font-size:10px;overflow-x:auto;white-space:pre-wrap;word-break:break-all;color:#666;margin:3px 0;max-height:60px;overflow-y:auto}
</style></head><body>
<h2>MiningBots Trade UI</h2>
<div id="st">loading...</div>
<div class="grid">
<div>
  <div class="panel" style="margin-bottom:12px">
    <h3>Order Book</h3>
    <div id="tabs" class="tabs"></div>
    <div id="ob"><span class="dim">waiting for /trades...</span></div>
  </div>
  <div class="panel" style="margin-bottom:12px">
    <h3>Recent Fills</h3>
    <div id="fills"><span class="dim">none yet</span></div>
  </div>
  <div class="panel">
    <h3>Raw WS (debug)</h3>
    <div id="raw"><span class="dim">none yet</span></div>
  </div>
</div>
<div>
  <div class="panel" style="margin-bottom:12px">
    <h3>Send Trade</h3>
    <div class="row"><label>Bot ID</label><input id="fbot" type="number" placeholder="factory bot id"></div>
    <div class="row"><label>Resource</label><select id="fres"></select></div>
    <div class="row"><label>Quantity</label><input id="fqty" type="number" min="1" value="10"></div>
    <div class="row"><label>Limit price</label><input id="fprice" type="number" min="1" value="10"><span id="ffair" class="fair" style="flex-shrink:0;margin-left:4px"></span></div>
    <div class="row" style="margin-top:10px">
      <button class="bbuy" onclick="trade('buy')">BUY</button>
      <button class="bsell" onclick="trade('sell')">SELL</button>
    </div>
    <div id="rb"></div>
  </div>
  <div class="panel">
    <h3>Cancel Order</h3>
    <div class="row"><label>Order ID</label><input id="cid" type="number" placeholder="order_id"></div>
    <div class="row"><button class="bcancel" onclick="doCancel()">CANCEL</button></div>
    <div id="cr"></div>
  </div>
</div>
</div>
<script>
var S={}, tab=null;
function cls(s){return s==='connected'?'ok':'err'}
async function poll(){
  try{ S=await(await fetch('api/state')).json(); draw(); }
  catch(e){ document.getElementById('st').textContent='fetch err: '+e; }
}
function draw(){
  var st=S.ws_status||'?', er=S.errors&&S.errors.length?' <span class="errb">'+S.errors[S.errors.length-1]+'</span>':'';
  document.getElementById('st').innerHTML=
    'game:<b>'+(S.game_id||'?')+'</b> player:<b>'+(S.player_id||'?')+'</b> '
    +'trades:<span class="'+cls(st)+'">'+st+'</span>'+er;
  drawOB(); drawFills(); drawRaw(); fillForm();
}
function drawOB(){
  var ob=S.order_book||{}, names=S.resource_names||{};
  var rids=Object.keys(ob).map(Number).sort(function(a,b){return a-b});
  var tabs=document.getElementById('tabs'), cont=document.getElementById('ob');
  if(!rids.length){tabs.innerHTML='';cont.innerHTML='<span class="dim">no data — game must run 30s+ for NPC orders</span>';return;}
  if(tab===null||rids.indexOf(tab)<0) tab=rids[0];
  tabs.innerHTML=rids.map(function(r){
    return '<div class="tab'+(r===tab?' on':'\')+'" onclick="setTab('+r+')">'+( names[r]||'res'+r)+'</div>';
  }).join('');
  var bk=ob[tab]||{}, bids=bk.bids||[], asks=bk.asks||[];
  var h='<span class="fair">fair: '+(bk.fair_price!=null?bk.fair_price:'?')+'</span>';
  h+='<table><tr><th>Side</th><th>Price</th><th>Qty</th><th>ID</th></tr>';
  asks.slice(0,8).reverse().forEach(function(o){
    h+='<tr><td class="ask">ASK</td><td class="ask">'+o.price_per_unit+'</td><td>'+o.quantity+'</td><td class="dim">'+(o.id||'')+'</td></tr>';
  });
  h+='<tr><td colspan="4" style="text-align:center;color:#444;padding:1px">─── spread ───</td></tr>';
  bids.slice(0,8).forEach(function(o){
    h+='<tr><td class="bid">BID</td><td class="bid">'+o.price_per_unit+'</td><td>'+o.quantity+'</td><td class="dim">'+(o.id||'')+'</td></tr>';
  });
  h+='</table>';
  cont.innerHTML=h;
}
function setTab(r){tab=r;drawOB();}
function drawFills(){
  var t=(S.last_trades||[]).slice().reverse(), names=S.resource_names||{};
  if(!t.length)return;
  var h='<table><tr><th>Resource</th><th>Side</th><th>Qty</th><th>Price</th></tr>';
  t.slice(0,10).forEach(function(x){
    var c=x.side==='ask'?'ask':'bid';
    h+='<tr><td>'+(names[x.resource_id]||'res'+x.resource_id)+'</td><td class="'+c+'">'+x.side+'</td><td>'+x.qty+'</td><td>'+x.price+'</td></tr>';
  });
  document.getElementById('fills').innerHTML=h+'</table>';
}
function drawRaw(){
  var msgs=S.raw_msgs||[];
  if(!msgs.length)return;
  document.getElementById('raw').innerHTML=msgs.slice().reverse().map(function(m){return '<pre>'+m+'</pre>';}).join('');
}
function fillForm(){
  var b=document.getElementById('fbot');
  if(!b.value){
    if(S.bot_id) b.value=S.bot_id;
  }
  var names=S.resource_names||{}, rids=Object.keys(names).map(Number).filter(function(r){return r!==0;}).sort(function(a,b){return a-b;});
  var sel=document.getElementById('fres');
  if(sel.dataset.r!==rids.join(',')){
    sel.innerHTML=rids.map(function(r){return '<option value="'+r+'">'+(names[r]||'res'+r)+'</option>';}).join('');
    sel.dataset.r=rids.join(',');
  }
  updFair();
}
function updFair(){
  var rid=parseInt(document.getElementById('fres').value);
  var ob=(S.order_book||{})[rid];
  document.getElementById('ffair').textContent=ob?'fair:'+ob.fair_price:'';
}
document.addEventListener('DOMContentLoaded',function(){document.getElementById('fres').addEventListener('change',updFair);});
async function trade(side){
  var box=document.getElementById('rb');
  var bot_id=parseInt(document.getElementById('fbot').value);
  var resource_id=parseInt(document.getElementById('fres').value);
  var quantity=parseInt(document.getElementById('fqty').value);
  var limit_price=parseInt(document.getElementById('fprice').value);
  if(!bot_id) return res(box,false,'enter bot id');
  if(!resource_id) return res(box,false,'select resource');
  if(quantity<=0) return res(box,false,'qty > 0');
  if(limit_price<=0) return res(box,false,'price > 0');
  box.className=''; box.textContent='sending '+side+'...';
  try{
    var d=await(await fetch('api/trade',{method:'POST',headers:{'Content-Type':'application/json'},
      body:JSON.stringify({side:side,bot_id:bot_id,resource_id:resource_id,quantity:quantity,limit_price:limit_price})})).json();
    if(d.ok) res(box,true,'OK order_id:'+(d.data&&d.data.job_id!=null?d.data.job_id:'?'));
    else res(box,false,d.error||(d.data&&(d.data.error||d.data.error_message))||JSON.stringify(d));
  }catch(e){res(box,false,''+e);}
}
async function doCancel(){
  var box=document.getElementById('cr');
  var order_id=parseInt(document.getElementById('cid').value);
  if(!order_id) return res(box,false,'enter order_id');
  box.className=''; box.textContent='cancelling...';
  try{
    var d=await(await fetch('api/cancel',{method:'POST',headers:{'Content-Type':'application/json'},
      body:JSON.stringify({order_id:order_id})})).json();
    if(d.ok) res(box,true,'cancelled');
    else res(box,false,d.error||(d.data&&(d.data.error||d.data.error_message))||JSON.stringify(d));
  }catch(e){res(box,false,''+e);}
}
function res(el,ok,msg){el.className=ok?'rok':'rerr';el.textContent=(ok?'OK: ':'ERR: ')+msg;}
poll(); setInterval(poll,1500);
</script>
</body></html>
"""

@app.route("/")
def index():
    return HTML   # plain string, skip Jinja2 entirely

if __name__ == "__main__":
    p = argparse.ArgumentParser()
    p.add_argument("--host",        default="trainers.tnkr.be")
    p.add_argument("--port",        type=int, default=35004)
    p.add_argument("--player-key",  type=int, default=922612440)
    p.add_argument("--player-name", default="group4")
    p.add_argument("--player-id",   type=int, default=None)
    p.add_argument("--bot-id",      type=int, default=None)
    p.add_argument("--ui-port",     type=int, default=8082)
    args = p.parse_args()

    bootstrap(args)
    threading.Thread(target=trades_ws_thread, daemon=True).start()
    print(f"\nTrade UI at http://0.0.0.0:{args.ui_port}/\n")
    app.run(host="0.0.0.0", port=args.ui_port, debug=False, threaded=True)
