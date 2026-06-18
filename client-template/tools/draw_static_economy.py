#!/usr/bin/env python3
"""Draw static Run 3 economy graphs from docs/game.md numbers."""

from __future__ import annotations

import html
import subprocess
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / "results" / "economy_graphs"
DOT = ROOT / ".local" / "graphviz" / "root" / "usr" / "bin" / "dot"
LIB = ROOT / ".local" / "graphviz" / "root" / "usr" / "lib" / "aarch64-linux-gnu"
GVBINDIR = LIB / "graphviz"

raw_price = {
    "Granite": 1,
    "Vibranium": 7,
    "Adamantite": 9,
    "Unobtanium": 12,
    "Copper": 6,
    "Silicon": 12,
}

market = {
    "Steel": 140,
    "Circuit": 160,
    "Composite": 180,
    "Reactor Core": 280,
    "Rocket Part": 600_000,
}

recipes = {
    "Steel": {"Granite": 6, "Adamantite": 2, "Copper": 10},
    "Circuit": {"Vibranium": 10, "Granite": 2, "Silicon": 10},
    "Composite": {"Steel": 2, "Vibranium": 5},
    "Reactor Core": {"Adamantite": 2, "Unobtanium": 4, "Silicon": 10},
    "Rocket Part": {"Steel": 2, "Composite": 1, "Circuit": 1, "Reactor Core": 1},
}

bots = {
    "Mining Bot": {"Vibranium": 50},
    "Advanced Miner": {"Steel": 10, "Composite": 10},
    "Hauler": {"Steel": 10, "Circuit": 5},
    "Scout": {"Steel": 4},
    "Disruptor": {"Steel": 4, "Circuit": 2},
    "Factory": {"Vibranium": 400, "Adamantite": 50},
}


def fair_value(name: str) -> int:
    if name in raw_price:
        return raw_price[name]
    return sum(count * fair_value(dep) for dep, count in recipes[name].items())


def node(name: str, kind: str) -> str:
    fair = fair_value(name) if kind != "bot" else sum(c * fair_value(d) for d, c in bots[name].items())
    m = market.get(name)
    if kind == "raw":
        extra = f"price {fair}"
        color = "#eef7ff"
    elif kind == "bot":
        extra = f"fair cost {fair}"
        color = "#f7f7f7"
    else:
        arrow = "▲" if fair > m else "▼"
        verdict = "craft" if fair > m else "buy"
        color = "#e9f7ec" if fair > m else "#fdecec"
        extra = f"fair {fair}<br/>market {m}<br/><font color='{ '#0a7a2f' if fair > m else '#b00020'}'>{arrow} {verdict}</font>"
    return f'"{name}" [label=< <b>{html.escape(name)}</b><br/>{extra} >, fillcolor="{color}"];'


def edge(src: str, dst: str, count: int) -> str:
    unit = fair_value(src)
    return f'"{src}" -> "{dst}" [label="{count} x {unit} = {count * unit}"];'


def graph(include_bots: bool) -> str:
    lines = [
        "digraph G {",
        "rankdir=LR;",
        'graph [fontname="Helvetica", bgcolor="white", pad="0.25"];',
        'node [shape=box, style="rounded,filled", fontname="Helvetica", fontsize=12, margin="0.10,0.07"];',
        'edge [fontname="Helvetica", fontsize=10, color="#555555", arrowsize=0.7];',
    ]
    for r in raw_price:
        lines.append(node(r, "raw"))
    for item in recipes:
        lines.append(node(item, "intermediate"))
    for dst, deps in recipes.items():
        for src, count in deps.items():
            lines.append(edge(src, dst, count))
    if include_bots:
        for b in bots:
            lines.append(node(b, "bot"))
        for dst, deps in bots.items():
            for src, count in deps.items():
                lines.append(edge(src, dst, count))
    lines.append("}")
    return "\n".join(lines) + "\n"


def render(name: str, dot_text: str) -> None:
    OUT.mkdir(parents=True, exist_ok=True)
    dot_path = OUT / f"{name}.dot"
    svg_path = OUT / f"{name}.svg"
    dot_path.write_text(dot_text)
    subprocess.run(
        [str(DOT), "-Tsvg", str(dot_path), "-o", str(svg_path)],
        check=True,
        env={"LD_LIBRARY_PATH": str(LIB), "GVBINDIR": str(GVBINDIR)},
    )
    print(svg_path)


def main() -> None:
    render("raw_intermediate", graph(False))
    render("raw_intermediate_bots", graph(True))


if __name__ == "__main__":
    main()
