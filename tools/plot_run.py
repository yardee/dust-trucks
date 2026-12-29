#!/usr/bin/env python3
"""Draws the CSV of a dt_run drive as an SVG picture. Needs only the standard library.

  plot_run.py run.csv [run.svg] [--over z] [--title "..."]
"""
import argparse
import csv
import html
import math
from pathlib import Path

INK, QUIET, GRID, SHADE, SURFACE = "#191919", "#666666", "#e4e4e4", "#f1f1f1", "#ffffff"
FIRST, SECOND = "#257de0", "#f47230"
MATERIALS = ["sand", "wet mud", "firm mud", "gravel"]
LEFT, RIGHT, WIDTH, PANEL, GAP, TOP = 64, 24, 1000, 96, 34, 74


def axle(name, scale=1.0):
    def pair(side):
        return lambda r: scale * (r[f"{name}_{side}l"] + r[f"{name}_{side}r"]) / 2
    return [("front wheels", FIRST, pair("f")), ("rear wheels", SECOND, pair("r"))]


def one(function):
    return [("", FIRST, function)]


PANELS = [
    ("Speed, km/h", one(lambda r: r["speed_kmh"])),
    ("Pedals, %", [("throttle", FIRST, lambda r: 100 * r["throttle"]), ("brake", SECOND, lambda r: 100 * r["brake"])]),
    ("Slip of the tread, m/s", axle("slip")),
    ("Sinkage, cm", axle("sinkage", 100)),
    ("Load on a wheel, kN", axle("load", 0.001)),
    ("Belly in the soil, cm", one(lambda r: 100 * r["underbody_depth"])),
    ("Centre of mass, m", one(lambda r: r["y"])),
    ("Cost of a tick, ms", one(lambda r: r["tick_ms"])),
]


def steps(low, high, count):
    """Round tick values that cover low to high."""
    raw = max(high - low, 1e-6) / count
    power = 10 ** math.floor(math.log10(raw))
    step = next(power * m for m in (1, 2, 5, 10) if power * m >= raw)
    first = math.floor(low / step + 1e-9)
    last = max(math.ceil(high / step - 1e-9), first + 1)
    return [i * step for i in range(first, last + 1)]


def label(value):
    return f"{value:.6g}".replace("-", "\N{MINUS SIGN}")


def thin(points):
    """Keeps the lowest and the highest point of every half pixel, so short peaks stay visible."""
    columns = {}
    for order, (x, y) in enumerate(points):
        low, high = columns.get(round(2 * x), ((y, order, x), (y, order, x)))
        columns[round(2 * x)] = (min(low, (y, order, x)), max(high, (y, order, x)))
    kept = sorted({p for pair in columns.values() for p in pair}, key=lambda p: p[1])
    return " ".join(f"{x:.1f},{y:.1f}" for y, _, x in kept)


def stretches(rows, key):
    """Runs of rows with the same material under the rear left wheel."""
    start = 0
    for i in range(1, len(rows) + 1):
        if i == len(rows) or rows[i]["material_rl"] != rows[start]["material_rl"]:
            yield int(rows[start]["material_rl"]), key(rows[start]), key(rows[min(i, len(rows) - 1)])
            start = i


def draw(rows, over, title):
    # Along z the truck drives towards smaller values, so the axis runs backwards.
    position = (lambda r: -r["z"]) if over == "z" else (lambda r: r["time"])
    low, high = min(map(position, rows)), max(map(position, rows))
    x_of = lambda v: LEFT + (v - low) / max(high - low, 1e-6) * (WIDTH - LEFT - RIGHT)
    height = TOP + len(PANELS) * (PANEL + GAP) + 20
    bottom = height - GAP - 20
    out = [f'<svg xmlns="http://www.w3.org/2000/svg" width="{WIDTH}" height="{height}" viewBox="0 0 {WIDTH} {height}" '
           f'font-family="Helvetica, Arial, sans-serif" font-size="12" fill="{QUIET}">',
           f'<rect width="100%" height="100%" fill="{SURFACE}"/>',
           f'<text x="{LEFT}" y="26" font-size="17" fill="{INK}">{html.escape(title)}</text>']

    for material, begin, end in stretches(rows, position):
        a, b = sorted((x_of(begin), x_of(end)))
        if MATERIALS[material] == "gravel" or b - a < 1:
            continue
        out.append(f'<rect x="{a:.1f}" y="{TOP - 18}" width="{b - a:.1f}" height="{bottom - TOP + 18}" fill="{SHADE}"/>')
        if b - a > 50:
            out.append(f'<text x="{(a + b) / 2:.1f}" y="{TOP - 24}" text-anchor="middle">{MATERIALS[material]}</text>')

    marks = [v for v in steps(low, high, 9) if low - 1e-9 <= v <= high + 1e-9]
    for index, (name, series) in enumerate(PANELS):
        top = TOP + index * (PANEL + GAP)
        values = [[f(r) for r in rows] for _, _, f in series]
        low_value, high_value = min(0.0, *map(min, values)), max(map(max, values))
        ticks = steps(low_value, high_value if high_value - low_value > 1e-6 else low_value + 1, 3)
        y_of = lambda v: top + PANEL - (v - ticks[0]) / (ticks[-1] - ticks[0]) * PANEL
        out.append(f'<text x="{LEFT}" y="{top - 7}" fill="{INK}">{name}</text>')
        if len(series) > 1:
            for k, (text, color, _) in enumerate(series):
                x = LEFT + 190 + 120 * k
                out.append(f'<line x1="{x}" x2="{x + 16}" y1="{top - 11}" y2="{top - 11}" stroke="{color}" stroke-width="2"/>'
                           f'<text x="{x + 22}" y="{top - 7}">{text}</text>')
        for v in ticks:
            out.append(f'<line x1="{LEFT}" x2="{WIDTH - RIGHT}" y1="{y_of(v):.1f}" y2="{y_of(v):.1f}" stroke="{GRID}"/>'
                       f'<text x="{LEFT - 8}" y="{y_of(v) + 4:.1f}" text-anchor="end">{label(v)}</text>')
        for v in marks:
            out.append(f'<line x1="{x_of(v):.1f}" x2="{x_of(v):.1f}" y1="{top}" y2="{top + PANEL}" stroke="{GRID}"/>')
        for (_, color, _), line in zip(series, values):
            points = thin([(x_of(position(r)), y_of(v)) for r, v in zip(rows, line)])
            out.append(f'<polyline points="{points}" fill="none" stroke="{color}" stroke-width="2" stroke-linejoin="round"/>')
    for v in marks:
        out.append(f'<text x="{x_of(v):.1f}" y="{bottom + 16}" text-anchor="middle">{label(-v if over == "z" else v)}</text>')
    axis = "position z, m (driving to the right)" if over == "z" else "time, s"
    out.append(f'<text x="{WIDTH - RIGHT}" y="{bottom + 34}" text-anchor="end">{axis}</text></svg>')
    return "\n".join(out)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("csv", type=Path)
    parser.add_argument("svg", type=Path, nargs="?")
    parser.add_argument("--over", choices=("time", "z"), default="time", help="quantity on the horizontal axis")
    parser.add_argument("--title")
    options = parser.parse_args()
    with options.csv.open(newline="") as file:
        rows = [{k: float(v) for k, v in row.items()} for row in csv.DictReader(file)]
    if len(rows) < 2:
        parser.error(f"{options.csv} holds fewer than two rows")
    svg = options.svg or options.csv.with_suffix(".svg")
    svg.write_text(draw(rows, options.over, options.title or options.csv.stem))
    print(svg)


if __name__ == "__main__":
    main()
