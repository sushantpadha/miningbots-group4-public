#!/usr/bin/env python3
"""Compare batch runs and emit a markdown report with ASCII visuals.

Usage: compare.py LABEL1=/path/to.summary LABEL2=/path/to.summary ...
Reads the `game N: rockets=.. factories=.. ...` lines batch.sh writes.
Prints markdown to stdout (redirect to a docs/ file). Old logs untouched.
"""
import sys, re, statistics

def load(path):
    games = []
    for line in open(path):
        m = re.search(r'rockets=(\d+).*?factories=(\d+).*?ticks=(\d+).*?watchdog=(\d+)', line)
        if m:
            games.append(dict(rockets=int(m[1]), factories=int(m[2]),
                              ticks=int(m[3]), watchdog=int(m[4])))
    return games

def bar(n, lo=0, hi=20, width=20):
    filled = round((n - lo) / (hi - lo) * width) if hi > lo else 0
    filled = max(0, min(width, filled))
    return '█' * filled + '·' * (width - filled)

def summarize(label, games):
    if not games:
        return f"**{label}**: no games\n"
    r = [g['rockets'] for g in games]
    wins = sum(1 for x in r if x >= 20)
    # "server-healthy" = ran long without freezing; rough proxy: ticks>=4000 & watchdog==0
    healthy = [g for g in games if g['ticks'] >= 4000 and g['watchdog'] == 0]
    out = [f"### {label}",
           f"- games: {len(games)} | wins(=20): {wins} | median rockets: {statistics.median(r):.0f} | mean: {statistics.mean(r):.1f}",
           f"- server-healthy games (ticks≥4000, no freeze): {len(healthy)}/{len(games)}",
           "", "| game | rockets | ticks | wd | chart |", "|---|---|---|---|---|"]
    for i, g in enumerate(games, 1):
        flag = '' if (g['ticks'] >= 4000 and g['watchdog'] == 0) else ' ⚠server'
        out.append(f"| {i} | {g['rockets']} | {g['ticks']} | {g['watchdog']} | `{bar(g['rockets'])}`{flag} |")
    out.append("")
    return "\n".join(out)

def main():
    runs = []
    for arg in sys.argv[1:]:
        label, path = arg.split('=', 1)
        runs.append((label, load(path)))
    print("# Batch comparison\n")
    for label, games in runs:
        print(summarize(label, games))
    # head-to-head on healthy games only (fair: server flakiness removed)
    print("## Healthy-games-only mean rockets\n")
    print("| run | healthy games | mean rockets (healthy) |")
    print("|---|---|---|")
    for label, games in runs:
        h = [g['rockets'] for g in games if g['ticks'] >= 4000 and g['watchdog'] == 0]
        m = f"{statistics.mean(h):.1f}" if h else "—"
        print(f"| {label} | {len(h)} | {m} |")

if __name__ == '__main__':
    main()
