#!/usr/bin/env python3
"""Run BIGTRADER once and render presentation cargo plots.

Outputs:
  presentation/trade_run.log
  presentation/trade_cargo.csv
  presentation/trade_01_rockets_finals.png
  presentation/trade_02_raw_bins.png

Use an existing log:
  python3 presentation/trade_metrics.py --no-run --log /tmp/bt.log
"""

import argparse
import csv
import json
import os
import re
import signal
import subprocess
import sys
import time
import urllib.request
from pathlib import Path

import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt


ROOT = Path(__file__).resolve().parents[1]
CLIENT = ROOT / "client-template"
OUT = ROOT / "presentation"

RES = {
    0: "Granite",
    1: "Vibranium",
    2: "Adamantite",
    3: "Unobtanium",
    4: "Copper",
    5: "Silicon",
    6: "Steel",
    7: "Circuit",
    8: "Composite",
    9: "Reactor",
    10: "Rocket",
}


def timestamp(line):
    m = re.match(r"\[(\d\d)/(\d\d)/(\d\d) (\d\d):(\d\d):(\d\d)\.(\d+)\]", line)
    if not m:
        return None
    return int(m[4]) * 3600 + int(m[5]) * 60 + int(m[6]) + int(m[7]) / 1e9


def load_server(config_path):
    with open(config_path) as f:
        c = json.load(f)
    return c["hostname"], int(c["port"])


def restart_game(server_config):
    host, port = load_server(server_config)
    games = json.load(urllib.request.urlopen(f"http://{host}:{port}/games", timeout=5))
    gid = games[0]["game_id"]
    urllib.request.urlopen(
        urllib.request.Request(
            f"http://{host}:{port}/restart_game?game_id={gid}", method="POST"
        ),
        timeout=10,
    ).read()
    return gid


def observer_key(player_config):
    with open(player_config) as f:
        return json.load(f).get("observer_key")


def current_game_id(server_config):
    host, port = load_server(server_config)
    games = json.load(urllib.request.urlopen(f"http://{host}:{port}/games", timeout=5))
    return games[0]["game_id"]


def start_game(server_config, player_config):
    host, port = load_server(server_config)
    gid = current_game_id(server_config)
    key = observer_key(player_config)
    if not key:
        raise SystemExit("player config has no observer_key; cannot call /start_game")
    import urllib.parse

    q = urllib.parse.urlencode({"request": json.dumps({"game_id": gid, "observer_key": key})})
    data = urllib.request.urlopen(
        urllib.request.Request(f"http://{host}:{port}/start_game?{q}", method="POST"),
        timeout=10,
    ).read().decode()
    return gid, data


def run_bot(args):
    OUT.mkdir(exist_ok=True)
    if args.build:
        subprocess.run(
            ["cmake", "--build", str(CLIENT / "build-dir"), "--target", "mb-client", "-j1"],
            check=True,
            cwd=CLIENT,
        )
    if args.restart:
        gid = restart_game(args.server_config)
        print(f"restarted game {gid}")
        time.sleep(1)

    env = os.environ.copy()
    env["BIGTRADER"] = "1"
    if args.input_multiple:
        env["BT_INPUT_MULTIPLE"] = str(args.input_multiple)
    if args.target_miners is not None:
        env["BT_TARGET_MINERS"] = str(args.target_miners)
    if args.cap_bots is not None:
        env["BT_CAP_BOTS"] = str(args.cap_bots)

    cmd = [
        str(args.binary),
        "--allow-double-specify",
        "--disable-tls",
        f"--player-config={args.player_config}",
        f"--server-config={args.server_config}",
        f"--player-key={args.player_key}",
        f"--player-name={args.player_name}",
    ]
    print("running:", " ".join(cmd))
    with open(args.log, "w") as log:
        p = subprocess.Popen(cmd, cwd=CLIENT, env=env, stdout=log, stderr=subprocess.STDOUT)
        start = time.time()
        started = False
        try:
            while time.time() - start < args.duration:
                time.sleep(1)
                if (args.start_game or args.restart) and not started:
                    try:
                        gid, data = start_game(args.server_config, args.player_config)
                        print(f"start_game {gid}: {data}")
                    except Exception as e:
                        print(f"start_game failed: {e}")
                    started = True
                if not p.poll() is None:
                    break
                if Path(args.log).exists():
                    tail = Path(args.log).read_text(errors="ignore")[-20000:]
                    if "kEndInWin" in tail or "kEndInLoss" in tail or "kEndInDraw" in tail:
                        break
        finally:
            if p.poll() is None:
                p.send_signal(signal.SIGINT)
                try:
                    p.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    p.kill()
    print(f"log written: {args.log}")


def parse_log(log_path):
    t0 = None
    samples = []
    phase_events = []
    end_state = None

    with open(log_path, errors="ignore") as f:
        for line in f:
            t = timestamp(line)
            if t is None:
                continue
            if t0 is None:
                t0 = t
            rel = t - t0

            m = re.search(r"bigtrader: phase = ([A-Za-z]+)", line)
            if m:
                phase_events.append((rel, m.group(1)))

            i = line.find("received ws:{")
            if i < 0:
                continue
            try:
                u = json.loads(line[line.find("{", i) :].strip())
            except Exception:
                continue
            if str(u.get("update_type", "")).startswith("kEnd"):
                end_state = u.get("update_type")
            for b in u.get("bot_updates", []):
                if b.get("variant") != "kFactoryBot":
                    continue
                cargo = {c["id"]: c["amount"] for c in b.get("cargo", [])}
                samples.append(
                    {
                        "t": rel,
                        "factory": b.get("id"),
                        "energy": b.get("current_energy", 0),
                        "cargo": cargo,
                    }
                )
    if not samples:
        raise SystemExit(f"no factory cargo samples found in {log_path}")

    # Single-factory strategy, but choose the most informative factory defensively.
    by_factory = {}
    for s in samples:
        by_factory.setdefault(s["factory"], []).append(s)
    factory, asm = max(
        by_factory.items(),
        key=lambda kv: (max(x["cargo"].get(10, 0) for x in kv[1]), len(kv[1])),
    )
    return factory, asm, phase_events, end_state


def write_csv(path, samples):
    with open(path, "w", newline="") as f:
        w = csv.writer(f)
        w.writerow(["seconds", "factory", "energy"] + [RES[i] for i in range(11)])
        for s in samples:
            w.writerow(
                [f"{s['t']:.3f}", s["factory"], s["energy"]]
                + [s["cargo"].get(i, 0) for i in range(11)]
            )


def series(samples, rid):
    return [s["cargo"].get(rid, 0) for s in samples]


def add_phase_lines(ax, phase_events):
    seen = set()
    for t, name in phase_events:
        if name in seen:
            continue
        seen.add(name)
        ax.axvline(t, color="0.75", lw=0.8, ls=":")
        ax.text(t, 0.98, name, transform=ax.get_xaxis_transform(), rotation=90,
                va="top", ha="right", fontsize=7, color="0.35")


def plot_rockets(samples, phase_events, out):
    t = [s["t"] for s in samples]
    fig, ax = plt.subplots(figsize=(12, 5.4))
    for rid in (10, 7, 9, 8):
        lw = 2.6 if rid == 10 else 1.3
        ax.step(t, series(samples, rid), where="post", label=RES[rid], lw=lw)
    ax.axhline(20, color="crimson", ls="--", lw=1.2, alpha=0.6, label="win quota = 20")
    add_phase_lines(ax, phase_events)
    ax.set_title("Trade bot: Rocket Parts and final intermediates")
    ax.set_xlabel("seconds since bot start")
    ax.set_ylabel("held in factory")
    ax.grid(alpha=0.25)
    ax.legend(loc="best")
    fig.tight_layout()
    fig.savefig(out, dpi=150)
    plt.close(fig)


def break_marks(ax_top, ax_bottom):
    kwargs = dict(marker=[(-1, -0.5), (1, 0.5)], markersize=9,
                  linestyle="none", color="k", mec="k", mew=1, clip_on=False)
    ax_top.plot([0, 1], [0, 0], transform=ax_top.transAxes, **kwargs)
    ax_bottom.plot([0, 1], [1, 1], transform=ax_bottom.transAxes, **kwargs)


def plot_raw_bins(samples, phase_events, out):
    t = [s["t"] for s in samples]
    rids = (0, 1, 2, 3, 5, 6)
    max_y = max(max(series(samples, rid) or [0]) for rid in rids)
    low_top = 60
    high_bottom = 100 if max_y > 180 else low_top

    if max_y <= 120:
        fig, ax = plt.subplots(figsize=(12, 5.4))
        axes = [ax]
    else:
        fig, (ax_high, ax_low) = plt.subplots(
            2, 1, sharex=True, figsize=(12, 5.8),
            gridspec_kw={"height_ratios": [1.1, 1.4], "hspace": 0.06},
        )
        ax_high.set_ylim(high_bottom, max_y * 1.06)
        ax_low.set_ylim(0, low_top)
        ax_high.spines["bottom"].set_visible(False)
        ax_low.spines["top"].set_visible(False)
        ax_high.tick_params(labeltop=False, bottom=False)
        break_marks(ax_high, ax_low)
        axes = [ax_high, ax_low]

    for ax in axes:
        for rid in rids:
            lw = 1.8 if rid == 0 else 1.2
            alpha = 0.75 if rid == 0 else 1.0
            ax.step(t, series(samples, rid), where="post", label=RES[rid], lw=lw, alpha=alpha)
        add_phase_lines(ax, phase_events)
        ax.grid(alpha=0.25)

    axes[0].set_title("Trade bot: raw/cash bins (linear scale with axis gap)")
    axes[-1].set_xlabel("seconds since bot start")
    fig.supylabel("held in factory")
    axes[0].legend(loc="best", ncol=2)
    if max_y <= 120:
        fig.tight_layout()
    else:
        fig.subplots_adjust(left=0.08, right=0.985, top=0.86, bottom=0.12, hspace=0.06)
    fig.savefig(out, dpi=150)
    plt.close(fig)


def summarize(samples, phase_events, end_state):
    max_rp = max(series(samples, 10))
    first_20 = next((s["t"] for s in samples if s["cargo"].get(10, 0) >= 20), None)
    print(f"end={end_state or 'none'} max_rocket={max_rp}")
    if first_20 is not None:
        print(f"first_20_rocket_seconds={first_20:.1f}")
    if phase_events:
        print("phases:", ", ".join(f"{name}@{t:.1f}s" for t, name in phase_events))


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--no-run", action="store_true", help="parse an existing log only")
    p.add_argument("--build", action="store_true", help="build mb-client before running")
    p.add_argument("--restart", action="store_true", help="restart first game on configured server")
    p.add_argument("--start-game", action="store_true", help="POST /start_game after subscribing")
    p.add_argument("--duration", type=int, default=180)
    p.add_argument("--binary", type=Path, default=CLIENT / "build-dir" / "mb-client")
    p.add_argument("--server-config", type=Path, default=CLIENT / "config" / "server_config_comp.json")
    p.add_argument("--player-config", type=Path, default=CLIENT / "config" / "player_config.json")
    p.add_argument("--player-key", default=os.environ.get("MB_PLAYER_KEY", "922612440"))
    p.add_argument("--player-name", default="group4-presentation")
    p.add_argument("--input-multiple", type=int, default=None)
    p.add_argument("--target-miners", type=int, default=None)
    p.add_argument("--cap-bots", type=int, default=None)
    p.add_argument("--log", type=Path, default=OUT / "trade_run.log")
    p.add_argument("--out-dir", type=Path, default=OUT)
    args = p.parse_args()

    args.log = args.log.resolve()
    args.out_dir.mkdir(exist_ok=True)
    if not args.no_run:
        run_bot(args)

    factory, samples, phase_events, end_state = parse_log(args.log)
    print(f"factory={factory} samples={len(samples)}")
    write_csv(args.out_dir / "trade_cargo.csv", samples)
    plot_rockets(samples, phase_events, args.out_dir / "trade_01_rockets_finals.png")
    plot_raw_bins(samples, phase_events, args.out_dir / "trade_02_raw_bins.png")
    summarize(samples, phase_events, end_state)
    print(f"wrote {args.out_dir / 'trade_01_rockets_finals.png'}")
    print(f"wrote {args.out_dir / 'trade_02_raw_bins.png'}")
    print(f"wrote {args.out_dir / 'trade_cargo.csv'}")


if __name__ == "__main__":
    main()
