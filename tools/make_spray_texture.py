#!/opt/homebrew/bin/python3.13
"""tools/make_spray_texture.py [output folder]   Makes the mud in the air of the Godot shell. Same result every time.

spray.png  16 pictures, 4 x 4, of torn mud that flies to the right

Red holds how long a spot of a drop lasts while the mud thins out, green and blue the way its surface looks (right and
up), alpha the haze of drops too fine to be seen one by one.
"""
import math
import random
import struct
import sys
import zlib
from multiprocessing import Pool
from pathlib import Path

WIDE, HIGH = 512, 256
SIDE = 4


class Picture:
    def __init__(self):
        self.last = [0.0] * (WIDE * HIGH)
        self.right = [0.0] * (WIDE * HIGH)
        self.up = [0.0] * (WIDE * HIGH)

    def drop(self, x, y, radius, longer, angle, life):
        """x and y from -1 to 1, radius in samples across the flight."""
        inside = (abs(x) ** 2.4 + abs(y) ** 2.4)
        if inside > 0.86:
            return
        life *= min(1.0, 2.2 * (0.90 - inside))
        px, py = (x * 0.5 + 0.5) * WIDE, (y * 0.5 + 0.5) * HIGH
        c, s = math.cos(angle), math.sin(angle)
        # Smaller than a sample it would be missed.
        size = max(radius, 0.85)
        life *= min(1.0, (radius / size) ** 2 + 0.15)
        reach = int(size * longer + 2)
        for iy in range(max(int(py) - reach, 0), min(int(py) + reach + 1, HIGH)):
            for ix in range(max(int(px) - reach, 0), min(int(px) + reach + 1, WIDE)):
                dx, dy = ix + 0.5 - px, iy + 0.5 - py
                along, across = (dx * c + dy * s) / (size * longer), (dy * c - dx * s) / size
                # Blunt in front and drawn out behind.
                if along < 0:
                    across *= 1 - 0.55 * along
                far = along * along + across * across
                if far >= 1:
                    continue
                value = life * (1 - far)
                at = iy * WIDE + ix
                if value > self.last[at]:
                    self.last[at] = value
                    self.right[at] = along * c - across * s
                    self.up[at] = -(along * s + across * c)


def blurred(values, reach):
    for _ in range(3):
        for step, count, lines, across in ((1, WIDE, HIGH, WIDE), (WIDE, HIGH, WIDE, 1)):
            out = [0.0] * len(values)
            for line in range(lines):
                first = line * across
                total = sum(values[first + step * i] for i in range(reach + 1))
                for i in range(count):
                    out[first + step * i] = total / (2 * reach + 1)
                    if i + reach + 1 < count:
                        total += values[first + step * (i + reach + 1)]
                    if i - reach >= 0:
                        total -= values[first + step * (i - reach)]
            values = out
    return values


def torn_mud(number):
    r = random.Random(1000 + number)
    picture = Picture()
    # Even pictures are dense, odd ones are strings that already come apart.
    dense = number % 2 == 0
    strands = []
    for _ in range(r.randint(9, 13) if dense else r.randint(5, 8)):
        strands.append((r.uniform(-0.85, -0.1), r.gauss(0, 0.30), r.gauss(0, 0.16), r.gauss(0, 0.22), r.uniform(0.7, 1.6),
                        r.uniform(0.03, 0.10)))

    def on_strand(strand, share):
        x, y, slope, bend, length, _ = strand
        return x + share * length, y + slope * share * length + bend * share * share * length

    for _ in range(8000 if dense else 4200):
        strand = r.choice(strands)
        share = r.random() ** 0.8
        x, y = on_strand(strand, share)
        spread = strand[5] * (0.25 + 1.6 * share)
        x, y = x + r.gauss(0, 0.05), y + r.gauss(0, 2 * spread)
        radius = 0.42 * r.random() ** (-1 / 2.4)
        if radius > 5:
            continue
        picture.drop(x, y, radius, r.uniform(1.0, 2.4), r.gauss(strand[2] * 0.5, 0.25), min(1.0, 0.30 + 0.10 * radius + 0.35 * r.random()))
    # Torn lumps, each with a few strings that tear last.
    for _ in range(r.randint(14, 22) if dense else r.randint(6, 10)):
        strand = r.choice(strands)
        x, y = on_strand(strand, r.uniform(0.02, 0.9))
        size, life = 1.5 * r.random() ** (-1 / 2.2), r.uniform(0.7, 1.0)
        size = min(size, 7.0)
        way = r.gauss(strand[2], 0.3)
        for _ in range(int(6 + 2 * size)):
            along, aside = r.gauss(0, 1.1) * size, r.gauss(0, 0.55) * size
            picture.drop(x + (along * math.cos(way) - aside * math.sin(way)) * 2 / WIDE,
                         y + (along * math.sin(way) + aside * math.cos(way)) * 2 / HIGH,
                         size * r.uniform(0.35, 0.95), r.uniform(1.0, 1.5), way + r.gauss(0, 0.5), life)
        for _ in range(r.randint(0, 2)):
            px, py, angle, thick = x, y, way + r.choice((0, math.pi)) + r.gauss(0, 0.5), 0.6 * size
            while thick > 0.7:
                picture.drop(px, py, thick * r.uniform(0.8, 1.15), 1.4, angle, life)
                px += math.cos(angle) * thick * 2 / WIDE
                py += math.sin(angle) * thick * 2 / HIGH
                angle += r.gauss(0, 0.25)
                thick *= 0.90

    haze = blurred([min(1.0, 2.0 * v) for v in picture.last], 7)
    wide = blurred(haze, 12)
    rows = []
    for y in range(HIGH):
        row = bytearray()
        for x in range(WIDE):
            at = y * WIDE + x
            row += bytes((round(255 * picture.last[at]), round(127.5 + 127 * picture.right[at]), round(127.5 + 127 * picture.up[at]),
                          round(255 * min(1.0, 0.55 * haze[at] + 0.75 * wide[at]))))
        rows.append(bytes(row))
    return rows


def write_png(path, width, height, rows):
    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))
    raw = b"".join(b"\0" + row for row in rows)
    path.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0))
                     + chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))


def main():
    folder = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parent.parent / "hosts/godot/project/textures"
    with Pool(6) as pool:
        pictures = pool.map(torn_mud, range(SIDE * SIDE))
    rows = [b"".join(pictures[SIDE * k + i][y] for i in range(SIDE)) for k in range(SIDE) for y in range(HIGH)]
    write_png(folder / "spray.png", SIDE * WIDE, SIDE * HIGH, rows)


if __name__ == "__main__":
    main()
