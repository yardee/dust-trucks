#!/opt/homebrew/bin/python3.13
"""tools/make_soil_textures.py [output folder]   Makes the ground textures of the Godot shell. Same result every time.

soil_detail.png  four squares, 2 x 2, one per material in the order of data/materials.json; each repeats every 1.6 m
soil_noise.png   clouds of noise that repeat, for everything larger than a stone

Red and green hold the slope of the relief along x and y, blue its height, alpha a shade that is independent of it.
"""
import math
import random
import struct
import sys
import zlib
from multiprocessing import Pool
from pathlib import Path

SIDE = 768           # samples of one square
NOISE_SIDE = 512
TILE = 1.6           # m
STEEPEST = 1.5       # slope stored as full red or green
DIRECTIONS = [(math.cos(a * math.tau / 32), math.sin(a * math.tau / 32)) for a in range(32)]
SHUFFLED = list(range(256))
random.Random(7).shuffle(SHUFFLED)


def noise(u, v, rate, seed):
    """About -0.7 to 0.7, repeats when u or v grows by one."""
    x, y = u * rate, v * rate
    ix, iy = math.floor(x), math.floor(y)
    fx, fy = x - ix, y - iy
    x0, x1, y0, y1 = ix % rate, (ix + 1) % rate, iy % rate, (iy + 1) % rate
    row0, row1 = SHUFFLED[(y0 + seed) & 255], SHUFFLED[(y1 + seed) & 255]
    a = DIRECTIONS[SHUFFLED[(x0 + row0) & 255] & 31]
    b = DIRECTIONS[SHUFFLED[(x1 + row0) & 255] & 31]
    c = DIRECTIONS[SHUFFLED[(x0 + row1) & 255] & 31]
    d = DIRECTIONS[SHUFFLED[(x1 + row1) & 255] & 31]
    sx, sy = fx * fx * fx * (fx * (fx * 6 - 15) + 10), fy * fy * fy * (fy * (fy * 6 - 15) + 10)
    top = a[0] * fx + a[1] * fy
    top += sx * (b[0] * (fx - 1) + b[1] * fy - top)
    low = c[0] * fx + c[1] * (fy - 1)
    low += sx * (d[0] * (fx - 1) + d[1] * (fy - 1) - low)
    return top + sy * (low - top)


def smooth(low, high, x):
    t = min(max((x - low) / (high - low), 0.0), 1.0)
    return t * t * (3 - 2 * t)


def nearest_two(u, v, rate, seed):
    x, y = u * rate, v * rate
    ix, iy = math.floor(x), math.floor(y)
    first = second = 9.0
    for cy in (iy - 1, iy, iy + 1):
        for cx in (ix - 1, ix, ix + 1):
            pick = SHUFFLED[(cx % rate + SHUFFLED[(cy % rate + seed) & 255]) & 255]
            dx = cx + 0.5 + 0.98 * (pick / 255 - 0.5) - x
            dy = cy + 0.5 + 0.98 * (SHUFFLED[pick ^ 85] / 255 - 0.5) - y
            d = dx * dx + dy * dy
            if d < first:
                first, second = d, first
            elif d < second:
                second = d
    return math.sqrt(first), math.sqrt(second)


# Every layer returns the height in metres and the shade 0..1 at a point of its square.

def sand(u, v):
    bend = 0.55 * noise(u, v, 3, 11) + 0.22 * noise(u, v, 7, 12) + 0.05 * noise(u, v, 21, 13)
    phase = (v * 18 + 2.4 * bend + 0.35 * math.sin(math.tau * u)) % 1.0
    # Long on the windward side and short in the lee.
    crest = smooth(0, 1, phase / 0.68) if phase < 0.68 else smooth(0, 1, (1 - phase) / 0.32)
    strength = 0.45 + 0.75 * smooth(-0.35, 0.35, noise(u, v, 4, 14))
    fine = 0.0016 * noise(u, v, 97, 15) + 0.0013 * noise(u, v, 211, 16)
    shade = 0.5 + 0.55 * noise(u, v, 239, 17) + 0.35 * noise(u, v, 83, 18) + 0.12 * (crest - 0.5)
    return 0.013 * strength * crest + fine, shade


def wet_mud(u, v):
    # Bent twice, or the creases would follow the squares of the noise.
    u2 = u + 0.045 * noise(u, v, 5, 21) + 0.016 * noise(u, v, 17, 34)
    v2 = v + 0.045 * noise(u, v, 5, 22) + 0.016 * noise(u, v, 17, 35)
    u3, v3 = u2 + 0.004 * noise(u, v, 61, 36), v2 + 0.004 * noise(u, v, 61, 37)
    torn = smooth(-0.28, 0.25, noise(u, v, 3, 23) + 0.35 * noise(u, v, 9, 24))
    lumps = 0.052 * abs(noise(u2, v2, 5, 25)) + 0.036 * abs(noise(u2, v2, 11, 26))
    crumbs = 0.026 * abs(noise(u3, v3, 23, 27)) + 0.015 * abs(noise(u3, v3, 47, 28)) + 0.005 * abs(noise(u3, v3, 101, 29))
    shade = 0.5 + 0.45 * noise(u, v, 53, 30) + 0.4 * noise(u, v, 151, 31) + 0.3 * noise(u, v, 13, 32)
    return lumps * (0.5 + 0.5 * torn) + crumbs * (0.18 + 0.82 * torn) + 0.0012 * noise(u, v, 223, 33), shade


def firm_mud(u, v):
    u2 = u + 0.05 * noise(u, v, 6, 41) + 0.012 * noise(u, v, 31, 52)
    v2 = v + 0.05 * noise(u, v, 6, 42) + 0.012 * noise(u, v, 31, 53)
    first, second = nearest_two(u2, v2, 8, 43)
    plate = smooth(0.0, 0.16, second - first)
    first, second = nearest_two(u2, v2, 37, 44)
    broken = smooth(-0.1, 0.3, noise(u, v, 4, 45))
    crumbs = smooth(0.0, 0.5, second - first) * broken
    rough = 0.012 * abs(noise(u, v, 29, 46)) + 0.007 * abs(noise(u, v, 67, 47)) + 0.003 * noise(u, v, 181, 48)
    shade = 0.5 + 0.4 * noise(u, v, 41, 49) + 0.35 * noise(u, v, 163, 50) + 0.15 * (plate - 1)
    return 0.012 * plate * (0.4 + 0.6 * broken) + 0.009 * crumbs + rough + 0.02 * noise(u, v, 5, 51), shade


def gravel():
    """Crushed stones thrown on top of each other, the large ones first."""
    pick = random.Random(3)
    bed = [0.004 * noise(x / SIDE, y / SIDE, 61, 61) + 0.0025 * noise(x / SIDE, y / SIDE, 171, 62)
           for y in range(SIDE) for x in range(SIDE)]
    heights = list(bed)
    shades = [0.36 + 0.3 * noise(x / SIDE, y / SIDE, 131, 63) for y in range(SIDE) for x in range(SIDE)]
    step = TILE / SIDE
    for count, small, large in ((70, 0.020, 0.036), (520, 0.011, 0.020), (4500, 0.005, 0.011), (9000, 0.003, 0.005)):
        for _ in range(count):
            half = pick.uniform(small, large)
            px, py = pick.randrange(SIDE), pick.randrange(SIDE)
            turn, long = pick.uniform(0, math.pi), pick.uniform(1.0, 1.55)
            cos, sin = math.cos(turn), math.sin(turn)
            facets = []
            sides = pick.randint(5, 8)
            for i in range(sides):
                a = (i + pick.uniform(-0.3, 0.3)) * math.tau / sides
                steep = pick.uniform(0.9, 2.2)
                facets.append((math.cos(a) * steep, math.sin(a) * steep, half * steep * pick.uniform(0.75, 1.0)))
            lid = half * pick.uniform(0.45, 0.8)
            tilt_x, tilt_y = pick.uniform(-0.25, 0.25), pick.uniform(-0.25, 0.25)
            ground = bed[py * SIDE + px] - half * pick.uniform(0.0, 0.35)
            shade = min(max(pick.gauss(0.62, 0.17), 0.12), 1.0)
            reach = int(half * long * 1.1 / step) + 2
            for dy in range(-reach, reach + 1):
                row = ((py + dy) % SIDE) * SIDE
                for dx in range(-reach, reach + 1):
                    x, y = dx * step, dy * step
                    a, b = (cos * x + sin * y) / long, cos * y - sin * x
                    top = lid + tilt_x * a + tilt_y * b
                    for fx, fy, c in facets:
                        side = c - fx * a - fy * b
                        # Worn edges.
                        gap = max(half * 0.22 - abs(side - top), 0.0)
                        top = min(side, top) - gap * gap / (half * 0.88)
                    if top <= 0:
                        continue
                    at = row + (px + dx) % SIDE
                    if ground + top > heights[at]:
                        heights[at] = ground + top
                        shades[at] = shade
    return heights, shades


def clouds(u, v, seed):
    u, v = (u + 0.07 * noise(u, v, 3, seed + 10) + 0.02 * noise(u, v, 11, seed + 11),
            v + 0.07 * noise(u, v, 3, seed + 12) + 0.02 * noise(u, v, 11, seed + 13))
    total, amount = 0.0, 1.0
    for octave, rate in enumerate((4, 8, 16, 32, 64, 128)):
        total += amount * noise(u, v, rate, seed + octave)
        amount *= 0.52
    return total


def cloud_pair(u, v):
    return clouds(u, v, 71), 0.5 + 0.62 * clouds(u, v, 91)


LAYERS = {"sand": sand, "wet_mud": wet_mud, "firm_mud": firm_mud, "noise": cloud_pair}


def row_of(task):
    name, y, side = task
    layer = LAYERS[name]
    return [layer(x / side, y / side) for x in range(side)]


def pack(heights, shades, side, step, steepest):
    """Turns heights into slopes and the range of heights that is really used into 0..1."""
    ordered = sorted(heights)
    low, high = ordered[len(ordered) // 200], ordered[-len(ordered) // 200]
    byte = lambda x: min(max(int(x * 255 + 0.5), 0), 255)
    rows = []
    for y in range(side):
        row, above, below = y * side, ((y - 1) % side) * side, ((y + 1) % side) * side
        out = bytearray()
        for x in range(side):
            along = (heights[row + (x + 1) % side] - heights[row + x - 1 + (side if x == 0 else 0)]) / (2 * step)
            across = (heights[below + x] - heights[above + x]) / (2 * step)
            out += bytes((byte(0.5 + along / (2 * steepest)), byte(0.5 + across / (2 * steepest)),
                          byte((heights[row + x] - low) / (high - low)), byte(shades[row + x])))
        rows.append(bytes(out))
    return rows


def write_png(path, rows, width):
    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))

    filtered = bytearray()
    before = bytes(width * 4)
    for row in rows:
        filtered.append(2)
        filtered += bytes((a - b) & 255 for a, b in zip(row, before))
        before = row
    path.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, len(rows), 8, 6, 0, 0, 0))
                     + chunk(b"IDAT", zlib.compress(bytes(filtered), 9)) + chunk(b"IEND", b""))


def main():
    out = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).parent.parent / "hosts/godot/project/textures"
    squares = {}
    with Pool() as pool:
        stones = pool.apply_async(gravel)
        for name in LAYERS:
            side = NOISE_SIDE if name == "noise" else SIDE
            points = [p for row in pool.map(row_of, [(name, y, side) for y in range(side)], 8) for p in row]
            heights, shades = [p[0] for p in points], [p[1] for p in points]
            if name == "noise":
                # Slopes for a square of 1 m and heights of 0.05 m; whoever reads them scales them.
                write_png(out / "soil_noise.png", pack([h * 0.05 for h in heights], shades, side, 1 / side, 1), side)
            else:
                squares[name] = pack(heights, shades, side, TILE / side, STEEPEST)
        squares["gravel"] = pack(*stones.get(), SIDE, TILE / SIDE, STEEPEST)
    rows = [a + b for a, b in zip(squares["sand"], squares["wet_mud"])]
    rows += [a + b for a, b in zip(squares["firm_mud"], squares["gravel"])]
    write_png(out / "soil_detail.png", rows, 2 * SIDE)


if __name__ == "__main__":
    main()
