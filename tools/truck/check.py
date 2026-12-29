# blender --background --factory-startup --python-exit-code 1 --python check.py -- <asset folder> <vehicle file>
# Measures the finished truck.glb and rig.json and fails when a limit is broken.
import hashlib
import itertools
import json
import math
import os
import struct
import sys

import bpy
import numpy as np
from mathutils import Vector
from mathutils.bvhtree import BVHTree

sys.dont_write_bytecode = True
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import rig  # noqa: E402

LONGER = {"arm_trail": 0.08, "link_up": 0.08, "propshaft": 0.08, "bar_lever": 0.08, "arm_low": 0.14, "arm_up": 0.14,
          "shaft": 0.16, "tie_rod": 0.22}
COMPRESSIONS, STEERS = (0, 0.13, 0.25, 0.35), (-32, 0, 32)
REST = 0.13
COVERED = 0.75  # of the tread of a wheel, seen from above
CAMERA, FIELD, ASPECT = (0, 0.8, -0.75), 78, 3024 / 1834
MATERIALS = {"paint", "dark", "metal", "rubber", "plastic", "interior", "spring", "glass", "lamp_white", "lamp_red"}
MEANT_BY_GODOT = ("wheel", "col", "rigid", "vehicle", "occ")

folder, vehicle_file = sys.argv[sys.argv.index("--") + 1:]
with open(vehicle_file, encoding="utf-8") as file:
    vehicle = json.load(file)
with open(os.path.join(folder, "rig.json"), encoding="utf-8") as file:
    description = json.load(file)
with open(os.path.join(folder, "truck.glb"), "rb") as file:
    glb = file.read()
failed = []


def check(name, good, measured):
    print("%-6s%-23s %s" % ("ok" if good else "FAIL", name, measured))
    if not good:
        failed.append(name)


def finish():
    print("all checks of the truck passed" if not failed else "failed: " + ", ".join(failed))
    sys.exit(1 if failed else 0)


# --- The files themselves

contents = json.loads(glb[20:20 + struct.unpack("<I", glb[12:16])[0]])
used = [contents["meshes"][n["mesh"]] for n in contents["nodes"] if "mesh" in n]
names = [n["name"] for n in contents["nodes"]]
surfaces = [p for mesh in used for p in mesh["primitives"]]
triangles = sum(contents["accessors"][p["indices"]]["count"] // 3 for p in surfaces)
check("sha256", description["glb_sha256"] == hashlib.sha256(glb).hexdigest(), description["glb_sha256"][:16])
check("version", description["version"] == 1 and description["vehicle"] == vehicle["name"], description["vehicle"])
wanted = {"body"} | {"wheel" + hub[3:] for hub in rig.HUBS} | {m["part"] for m in description["movers"]}
check("parts_exist", wanted <= set(names), "%d nodes, missing %s" % (len(names), sorted(wanted - set(names))))
check("names", len(set(names)) == len(names) and not [n for n in names if n.endswith(MEANT_BY_GODOT)], "none has a meaning to Godot")
kinds = {contents["materials"][p["material"]]["name"] for p in surfaces}
check("materials", kinds <= MATERIALS and kinds == set(description["materials"]), sorted(kinds))
check("size_of_file", len(glb) <= 15e6, "%.1f MB" % (len(glb) / 1e6))
check("triangles", triangles <= 150000, triangles)
check("surfaces", len(surfaces) <= 90, len(surfaces))
if failed:
    finish()

# --- The parts

bpy.ops.wm.read_factory_settings(use_empty=True)
bpy.ops.import_scene.gltf(filepath=os.path.join(folder, "truck.glb"))
bpy.context.view_layer.update()
geometry, origins = {}, {}


def owner(thing):
    while thing.parent:
        thing = thing.parent
    return thing.name


for thing in bpy.context.scene.objects:
    if not thing.parent:
        x, y, z = thing.matrix_world.translation
        origins[thing.name] = np.array([x, z, -y])
    if thing.type == "MESH":
        thing.data.calc_loop_triangles()
        points = np.array([thing.matrix_world @ v.co for v in thing.data.vertices])
        points = np.stack([points[:, 0], points[:, 2], -points[:, 1]], 1)
        corners = np.array([t.vertices for t in thing.data.loop_triangles])
        geometry.setdefault(owner(thing), {})[thing.name] = points, corners


def whole(name, starting=""):
    points, corners, count = [], [], 0
    for part, (p, t) in geometry[name].items():
        if part.startswith(starting):
            points.append(p)
            corners.append(t + count)
            count += len(p)
    return np.concatenate(points), np.concatenate(corners)


radius, width = vehicle["wheel"]["diameter_m"] / 2, vehicle["wheel"]["width_m"]
ground = -vehicle["center_of_mass_height_m"]
front = -vehicle["wheelbase_m"] * (1 - vehicle["front_weight_share"])
half_track = vehicle["width_m"] / 2 - width / 2
rest, tyres, off = {}, {}, 0.0
for i, hub in enumerate(rig.HUBS):
    name = "wheel" + hub[3:]
    rest[hub] = origins[name]
    place = (half_track * (1 if i % 2 else -1), ground + radius, front + (vehicle["wheelbase_m"] if i > 1 else 0))
    off = max(off, abs(origins[name] - place).max())
    pieces = [geometry[name][part] for part in geometry[name] if part.startswith(("tyre", "lugs"))]
    tyres[hub] = (np.concatenate([pieces[0][0], pieces[1][0]]), np.concatenate([pieces[0][1], pieces[1][1] + len(pieces[0][0])]))
    turned = tyres[hub][0] - rest[hub]
    size = 2 * np.hypot(turned[:, 1], turned[:, 2]).max(), np.ptp(turned[:, 0])
    check("tyre" + hub[3:], abs(size[0] - 2 * radius) < 0.002 and abs(size[1] - width) < 0.002, "%.4f x %.4f m" % size)
    count = sum(len(t) for _, t in geometry[name].values())
    check("triangles" + hub[3:], count <= 14000, count)
check("hubs", off < 0.002, "%.4f m from where the core has them" % off)

body = whole("body")
check("nose_ahead", body[0][:, 2].min() < -1.9 and whole("body", "body_lamp_red")[0][:, 2].min() > 1.5
      and origins["upright_fl"][2] < 0 and origins["upright_fl"][0] < 0,
      "from %.2f to %.2f m" % (body[0][:, 2].min(), body[0][:, 2].max()))
lowest = body[0][:, 1].min() - ground
check("belly", 0.40 <= lowest <= 0.43, "%.3f m above the ground" % lowest)
finite = all(np.isfinite(m[key]).all() for m in description["movers"] for key in ("end", "at"))
check("numbers", finite and all(np.isfinite(p).all() for part in geometry.values() for p, _ in part.values()), "all finite")

# --- Travel and steering

movers = description["movers"]


def placed(compression, steer):
    return rig.place(movers, origins, rig.hubs_at(rest, compression, steer, REST))


def moved(points, transform):
    return points @ transform[0].T + transform[1]


still = max(abs(moved(whole(m["part"])[0], t) - whole(m["part"])[0]).max()
            for m, t in zip(movers, placed([REST] * 4, 0).values()))
check("nothing_moves_at_rest", still < 1e-3, "%.5f m" % still)

longest = {}
for left, right, steer in itertools.product((0, 0.0625, REST, 0.19, 0.25, 0.30, 0.35), (0, REST, 0.35), (-32, -16, 0, 16, 32)):
    now = placed([left, right, left, right], steer)
    for m in movers:
        kind = m["part"].rsplit("_", 1)[0] if m["part"] != "propshaft" else m["part"]
        if m["kind"] == "arm":
            by = rig.lengths(m, origins[m["part"]], now[m["part"]])
            low, high = longest.get(kind, (0, 0))
            longest[kind] = min(low, by), max(high, by)
for kind, (low, high) in sorted(longest.items()):
    check("length_" + kind, max(-low, high) <= LONGER[kind], "%+.1f to %+.1f %%, limit %d %%" % (100 * low, 100 * high, 100 * LONGER[kind]))

for name in ("coil", "damper"):
    for side in ("fl", "fr", "rl", "rr"):
        tube, rod = "%s_tube_%s" % (name, side), "%s_rod_%s" % (name, side)
        mover = next(m for m in movers if m["part"] == tube)
        overlap, room = 9.0, 9.0
        for own, other in itertools.product((0, 0.35), (0, 0.35)):
            compression = [own, other, own, other] if side[1] == "l" else [other, own, other, own]
            now = placed(compression, 0)
            top = origins[tube]
            joint = moved(np.array([origins[rod]]), now[rod])[0]
            way = (joint - top) / np.linalg.norm(joint - top)
            tube_points, rod_points = (moved(whole(n)[0], now[n]) for n in (tube, rod))
            overlap = min(overlap, ((tube_points - top) @ way).max() - ((rod_points - top) @ way).min())
            room = min(room, ((rod_points - top) @ way).min())
        check("overlap_" + tube, overlap >= 0.04 and room > 0.02, "%.3f m at full droop, %.3f m left at full bump" % (overlap, room))


def tree(points, corners):
    return BVHTree.FromPolygons([Vector(p) for p in points], corners.tolist())


body_tree = tree(*body)
for hub in rig.HUBS:
    x, y, z = rest[hub]
    across = [x + width * ((k + 0.5) / 40 - 0.5) for k in range(40)]
    above = [[bool(body_tree.ray_cast(Vector((a, y + radius, z + b)), Vector((0, 1, 0)))[0]) for a in across]
             for b in np.linspace(-0.25, 0.25, 11)]
    check("fender_over" + hub[3:], np.mean(above) >= COVERED, "%.0f %% of the tyre below bodywork" % (100 * np.mean(above)))
half_body = abs(body[0][:, 0]).max()
check("body_width", half_body <= vehicle["width_m"] / 2, "%.3f m on each side of the middle" % half_body)
touching = {}
for hub, compression, steer in itertools.product(rig.HUBS, COMPRESSIONS, STEERS):
    if hub[4] == "r" and steer:
        continue
    place, by, steered = rig.hubs_at(rest, [compression] * 4, steer, REST)[hub]
    turning = tree(moved(tyres[hub][0], rig.about(place, rig.turn((0, 1, 0), steered), by)), tyres[hub][1])
    hits = len(body_tree.overlap(turning))
    if hits:
        touching["%s %.2f m %d deg" % (hub, compression, steer)] = hits
    now = placed([compression] * 4, steer)
    for m in movers:
        if m["part"].endswith(hub[3:]) and m["kind"] != "hub":
            cut = tree(moved(whole(m["part"])[0], now[m["part"]]), whole(m["part"])[1]).overlap(turning)
            if cut:
                print("note  %s cuts the tyre at %.2f m, %d degrees" % (m["part"], compression, steer))
check("tyre_free_of_body", not touching, touching or "in %d positions of each wheel" % (len(COMPRESSIONS) * len(STEERS)))

everything = [body_tree] + [tree(*whole(name)) for name in geometry if name != "body"]
seen = behind = 0
for k, height in itertools.product(range(12), (-0.3, 0.6, 2.0)):
    angle = k * math.pi / 6 + 0.2
    eye = Vector((5 * math.sin(angle), height, 5 * math.cos(angle)))
    ahead = (Vector((0, 0.2, 0)) - eye).normalized()
    aside = ahead.cross(Vector((0, 1, 0))).normalized()
    above = aside.cross(ahead)
    for i, j in itertools.product(range(80), range(40)):
        way = (ahead + aside * (i / 40 - 1) * 0.5 + above * (j / 20 - 1) * 0.25).normalized()
        hits = [hit for hit in (t.ray_cast(eye, way) for t in everything) if hit[0]]
        if hits:
            nearest = min(hits, key=lambda hit: hit[3])
            seen += 1
            behind += nearest[1].dot(way) > 0
check("seen_from_outside", behind / seen <= 0.002, "%.2f %% of the surface seen from behind" % (100 * behind / seen))

high = math.tan(math.radians(FIELD / 2))
free = total = 0
for row, column in itertools.product(range(40), range(120)):
    way = Vector(((2 * (column + 0.5) / 120 - 1) * high * ASPECT, (row + 0.5) / 40 * high, -1)).normalized()
    total += 1
    free += not any(t.ray_cast(Vector(CAMERA), way)[0] for t in everything)
check("bonnet_view", free / total >= 0.85, "%.1f %% of the upper half free" % (100 * free / total))
finish()
