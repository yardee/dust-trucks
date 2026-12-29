# blender --background --factory-startup --python build.py -- <unpacked archive> <vehicle file> <output folder>
# Turns the downloaded truck into truck.glb and rig.json. All lengths are metres in truck axes: -Z forward, +X right,
# +Y up, origin in the centre of mass.
import hashlib
import json
import math
import os
import sys

import bmesh
import bpy
import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
sys.dont_write_bytecode = True
sys.path.insert(0, HERE)
import rig  # noqa: E402
import shapes  # noqa: E402
import source  # noqa: E402

SMOOTH = math.radians(35)
SHEET = 0.005           # thickness of the panels, which have none in the source
TYRE_AIR = 0.02         # between a tyre and the body in every position
# How far the panels over the wheels are drawn outwards, by z: nose, front wheel, door, bed, rear wheel, tail.
FLARE = [(-2.10, 0.03), (-1.75, 0.175), (-1.36, 0.175), (-0.78, 0), (0.68, 0), (1.10, 0.15), (1.80, 0.15), (2.18, 0.05)]
PANELS = {0, 1, 2, 287, 288, 289, 290, 292, 294, 299, 300}
STEPS = 9               # positions of travel and steering that are looked at
PALETTE = {
    "paint": {"color": [0.86, 0.30, 0.04], "roughness": 0.42, "metallic": 0, "clearcoat": 1},
    "dark": {"color": [0.03, 0.032, 0.036], "roughness": 0.45, "metallic": 0.2, "clearcoat": 0.6},
    "metal": {"color": [0.42, 0.42, 0.43], "roughness": 0.38, "metallic": 0.9, "clearcoat": 0},
    "rubber": {"color": [0.027, 0.026, 0.026], "roughness": 0.88, "metallic": 0, "clearcoat": 0},
    "plastic": {"color": [0.028, 0.028, 0.03], "roughness": 0.8, "metallic": 0, "clearcoat": 0},
    "spring": {"color": [0.62, 0.05, 0.03], "roughness": 0.4, "metallic": 0.1, "clearcoat": 0.6},
    "lamp_red": {"color": [0.55, 0.012, 0.01], "roughness": 0.2, "metallic": 0, "clearcoat": 1},
}

archive, vehicle_file, out_folder = sys.argv[sys.argv.index("--") + 1:]
with open(vehicle_file, encoding="utf-8") as file:
    vehicle = json.load(file)
with open(os.path.join(HERE, "parts.json"), encoding="utf-8") as file:
    assignment = json.load(file)

RADIUS = vehicle["wheel"]["diameter_m"] / 2
WIDTH = vehicle["wheel"]["width_m"]
GROUND = -vehicle["center_of_mass_height_m"]
HUB_Y = GROUND + RADIUS
FRONT = -vehicle["wheelbase_m"] * (1 - vehicle["front_weight_share"])
REAR = FRONT + vehicle["wheelbase_m"]
TRACK = vehicle["width_m"] / 2 - WIDTH / 2
TRAVEL = vehicle["suspension"]["travel_m"]
BELOW_REST = 0.13       # travel used up by the weight of the truck
LOCK = vehicle["steer_angle_deg"]

# Measured on the meshes of the source, in its own axes scaled to metres.
SOURCE_WHEEL = np.array([-1.007, 0.32, -1.5565])
SOURCE_REAR_AXLE = np.array([0.0, 0.3512, 1.392 - 0.0225])
MOVED = np.array([0.0, HUB_Y - SOURCE_WHEEL[1], FRONT - SOURCE_WHEEL[2]])
OUTWARD = np.array([-TRACK - SOURCE_WHEEL[0], 0, 0])   # of what sits on a front hub
AXLE_MOVED = np.array([0, HUB_Y, REAR]) - (SOURCE_REAR_AXLE + MOVED)

meshes = []
for points, triangles in source.read(archive):
    meshes.append(source.weld(points + MOVED, triangles))


def numbers(entry):
    """("74.1-2") -> [(74, 1), (74, 2)], ("7-9") -> [(7, None), (8, None), (9, None)]"""
    mesh, _, piece = str(entry).partition(".")
    first, _, last = (piece or mesh).partition("-")
    span = range(int(first), int(last or first) + 1)
    return [(int(mesh), k) for k in span] if piece else [(k, None) for k in span]


def take(number, piece):
    points, triangles = meshes[number]
    if piece is not None:
        triangles = triangles[source.pieces(len(points), triangles) == piece]
    used, triangles = np.unique(triangles, return_inverse=True)
    return points[used], triangles.reshape(-1, 3)


def check_assignment():
    seen = {}
    lists = [group for part in assignment["parts"].values() for group in part.values()]
    for entry in sum(lists + [drop["meshes"] for drop in assignment["dropped"]], []):
        for number, piece in numbers(entry):
            count = source.pieces(len(meshes[number][0]), meshes[number][1]).max() + 1
            for one in range(count) if piece is None else [piece]:
                if (number, one) in seen or one >= count:
                    raise SystemExit("mesh %d.%d is assigned twice or does not exist" % (number, one))
                seen[number, one] = True
    for number, (points, triangles) in enumerate(meshes):
        for one in range(source.pieces(len(points), triangles).max() + 1):
            if (number, one) not in seen:
                raise SystemExit("mesh %d.%d has no part" % (number, one))


def edited(mesh, change):
    """Lets `change` work on the mesh as a bmesh."""
    work = bmesh.new()
    points = [work.verts.new(p) for p in mesh[0].tolist()]
    for corners in mesh[1].tolist():
        work.faces.new([points[k] for k in corners])
    change(work)
    work.verts.index_update()
    bmesh.ops.triangulate(work, faces=work.faces[:])
    out = np.array([v.co for v in work.verts]), np.array([[v.index for v in f.verts] for f in work.faces])
    work.free()
    return out


def outside_out(mesh):
    points, triangles = edited(mesh, lambda work: bmesh.ops.recalc_face_normals(work, faces=work.faces[:]))
    kinds = source.pieces(len(points), triangles)
    for one in range(kinds.max() + 1):
        if shapes.volume((points, triangles[kinds == one])) < 0:
            triangles[kinds == one] = triangles[kinds == one][:, ::-1]
    return points, triangles


def closed(mesh):
    """Closes the open undersides of the lugs and the open backs of the spokes."""
    return edited(mesh, lambda work: bmesh.ops.holes_fill(work, edges=[e for e in work.edges if e.is_boundary], sides=0))


def solid(mesh):
    """Gives a sheet a thickness inwards, so that it can be seen from both sides."""
    data = bpy.data.meshes.new("sheet")
    data.from_pydata(mesh[0].tolist(), [], mesh[1].tolist())
    thing = bpy.data.objects.new("sheet", data)
    bpy.context.scene.collection.objects.link(thing)
    modifier = thing.modifiers.new("thick", "SOLIDIFY")
    modifier.thickness, modifier.offset = SHEET, -1
    done = thing.evaluated_get(bpy.context.evaluated_depsgraph_get()).to_mesh()
    done.calc_loop_triangles()
    points = np.array([v.co for v in done.vertices])
    triangles = np.array([t.vertices for t in done.loop_triangles])
    bpy.data.objects.remove(thing)
    return points, triangles


class Part:
    """Meshes by material. Every method returns the part itself."""

    def __init__(self, groups=None):
        self.groups = groups or {}

    def add(self, material, mesh):
        self.groups.setdefault(material, []).append(mesh)
        return self

    def change(self, function):
        self.groups = {m: [(function(p), t) for p, t in group] for m, group in self.groups.items()}
        return self

    def move(self, by):
        return self.change(lambda p: p + by)

    def fit(self, origin, end, new_origin, new_end, scaled=False):
        matrix, offset = rig.aim(*(np.asarray(v, float) for v in (origin, end, new_origin, new_end)), scaled)
        return self.change(lambda p: p @ matrix.T + offset)

    def recolor(self, old, new, chosen):
        """Gives the triangles whose middle is chosen to another material."""
        kept = []
        for points, triangles in self.groups.pop(old):
            picked = chosen(points[triangles].mean(1))
            kept.append((points, triangles[~picked]))
            self.add(new, (points, triangles[picked]))
        return self.__iadd__(Part({old: kept}))

    def __iadd__(self, other):
        for material, group in other.groups.items():
            self.groups.setdefault(material, []).extend(group)
        return self

    def mirrored(self):
        return Part({m: [shapes.mirror(mesh) for mesh in group] for m, group in self.groups.items()})

    def whole(self):
        return shapes.join([mesh for group in self.groups.values() for mesh in group])

    def merged(self):
        out = {}
        for material, group in self.groups.items():
            points, triangles = shapes.join(group)
            used, triangles = np.unique(triangles, return_inverse=True)
            if len(used):
                out[material] = points[used], triangles.reshape(-1, 3)
        return out


check_assignment()
sheets = set(assignment["sheets"])
part = {}
for name, groups in assignment["parts"].items():
    if name == "body":
        continue
    part[name] = Part()
    for material, entries in groups.items():
        for number, piece in sum(map(numbers, entries), []):
            mesh = take(number, piece)
            # A rim is a sheet that is seen from the axle, so its volume counts as negative.
            part[name].add(material, solid(mesh) if number in sheets else outside_out(mesh))


# --- Wheels ---------------------------------------------------------------------------------------------------------

WHEEL_PARTS = ("wheel", "lugs", "spokes", "bolts")


def around(points):
    return np.hypot(points[:, 1], points[:, 2])


for name in WHEEL_PARTS:
    part[name].move(-SOURCE_WHEEL - MOVED)
for name in ("lugs", "spokes"):
    part[name].groups = {material: [closed(mesh) for mesh in group] for material, group in part[name].groups.items()}
tyre = np.concatenate([part["wheel"].groups["rubber"][0][0], part["lugs"].whole()[0]])
fitted = np.array([WIDTH / 2 / abs(tyre[:, 0]).max(), RADIUS / around(tyre).max(), RADIUS / around(tyre).max()])
for name in WHEEL_PARTS:
    part[name].change(lambda p: p * fitted)
# The cap of the hub and the ring that clamps the tyre stay when the spokes and the bolts blur.
HUBCAP, CLAMP = 0.04 * fitted[1], 0.217 * fitted[1]
part["spokes"].recolor("metal", "kept", lambda middle: (around(middle) < HUBCAP) | (around(middle) > CLAMP))
part["wheel"].groups["metal"] = part["spokes"].groups.pop("kept")


def repeats(points, most=60):
    """How often a pattern repeats around the axle."""
    angles = np.arctan2(points[:, 1], points[:, 2])
    strength = [abs(np.exp(1j * k * angles).mean()) for k in range(1, most + 1)]
    return 1 + int(np.argmax(strength))


def gaps(points):
    """How many gaps there are between what stands around the axle."""
    angles = np.arctan2(points[:, 1], points[:, 2])
    filled = np.histogram(angles, 720, (-math.pi, math.pi))[0] > 0
    return int((filled & ~np.roll(filled, 1)).sum())


lug_points = shapes.spread(part["lugs"].whole(), 200000)
carcass = part["wheel"].groups["rubber"][0][0]
rim = part["wheel"].groups["dark"][0][0]
lugs_mesh = part["lugs"].whole()
spoke_points = shapes.spread(part["spokes"].whole(), 200000)
wheel_numbers = {
    "radius": RADIUS,
    "width": WIDTH,
    "lugs": repeats(lug_points[(lug_points[:, 0] < -0.02) & (around(lug_points) > 0.94 * RADIUS)]),
    "spokes": gaps(spoke_points[abs(around(spoke_points) - 0.17) < 0.01]),
    "groove": round(float(RADIUS - around(carcass).max()), 4),
    # Where the lugs end on the side of the tyre and where the tyre meets the rim.
    "rings": [round(float(RADIUS - around(lugs_mesh[0]).min()), 4), round(float(RADIUS - around(rim).max()), 4)],
}


# --- Joints of the left side ----------------------------------------------------------------------------------------

def joint(*place):
    return np.array(place, float)


BALL_LOW = joint(-0.740, -0.283, -1.557)
BALL_UP = joint(-0.740, 0.085, -1.492)
STEER_ARM = joint(-0.838, -0.086, -1.634)
ball_low, ball_up, steer_arm = BALL_LOW + OUTWARD, BALL_UP + OUTWARD, STEER_ARM + OUTWARD
# On the line of the bushes, level with the ball joint: the arm then turns about its bushes.
arm_low = joint(-0.2190, 0.023, ball_low[2])
arm_up = joint(-0.2475, 0.279, ball_up[2])
tie_rod = joint(-0.327, 0.0645, -1.778)
shaft_in = joint(-0.225, 0.098, -1.583)
# The outer joint of the shaft sits on the line of the ball joints, so steering does not pull at it.
shaft_out = ball_low + (ball_up - ball_low) * 0.348

shock_top_f, shock_end_f = joint(-0.2195, 0.7505, -1.482), joint(-0.5645, -0.1865, -1.486)
damper_top_f, damper_end_f = joint(-0.2195, 0.7505, -1.348), joint(-0.5645, -0.1865, -1.374)

TRAIL_END = joint(-0.645, -0.2595, 1.3845)
LINK_END = joint(-0.065, 0.0305, 1.401)
PINION = joint(0.001, -0.112, 1.152)
trail = joint(-0.340, 0.131, 0.0895)
trail_end = TRAIL_END + AXLE_MOVED
link = joint(-0.1655, 0.150, 0.087)
link_end = LINK_END + AXLE_MOVED
prop = joint(-0.007, 0.2265, 0.092)
pinion = PINION + AXLE_MOVED

SHOCK_END_R, DAMPER_END_R = joint(-0.449, -0.0595, 0.8235), joint(-0.482, -0.097, 0.9445)
shock_top_r, damper_top_r = joint(-0.451, 0.9385, 0.7385), joint(-0.455, 0.8775, 0.8705)
BAR_END = joint(-0.4095, 0.0725, 0.5965)
trail_moved, trail_offset = rig.aim(trail, TRAIL_END, trail, trail_end, True)
shock_end_r, damper_end_r, bar_end = (trail_moved @ p + trail_offset for p in (SHOCK_END_R, DAMPER_END_R, BAR_END))
bar = joint(-0.391, 0.2485, 1.075)
lever_end = joint(-0.4425, 0.3615, 0.610)


# --- Front suspension -----------------------------------------------------------------------------------------------

def shorter_outside(points):
    """At full lock the end of the upright passes behind the brake disc instead of through it."""
    inner, longest, allowed = -0.86, -0.955, -0.872
    out = points.copy()
    beyond = out[:, 0] < inner
    out[beyond, 0] = inner + (out[beyond, 0] - inner) * (allowed - inner) / (longest - inner)
    return out




def slimmer(points):
    """Draws the upper half of the upright and its steering arm towards the ball joints, so that they stay out of the tyre."""
    x, y, z = points.T
    share = (y - ball_low[1]) / (ball_up[1] - ball_low[1])
    line = ball_low + np.clip(share, 0, 1)[:, None] * (ball_up - ball_low)
    ahead = np.clip((line[:, 2] - z - 0.045) / 0.05, 0, 1)
    above = np.clip((y + 0.10) / 0.10, 0, 1)
    pull = np.maximum(ahead, above)
    out = points.copy()
    out[:, 0] = line[:, 0] + (x - line[:, 0]) * (1 - 0.55 * pull)
    out[:, 2] = line[:, 2] + (z - line[:, 2]) * (1 - 0.62 * pull)
    return out


part["upright"].change(shorter_outside).move(OUTWARD).change(slimmer)
steer_arm = slimmer(steer_arm[None])[0]
part["brake_f"].move(OUTWARD)
hub_fl = joint(-TRACK, HUB_Y, FRONT)
DISC = 0.179
part["brake_f"].add("metal", shapes.lathe(hub_fl, (1, 0, 0), [(0.0725, DISC), (0.1035, DISC)], 40))
# A housing wide enough that the upright, which turns about the ball joints and not about the hub, always ends in it.
part["brake_f"].add("dark", shapes.lathe(hub_fl, (1, 0, 0), [(0.02, 0.05), (0.107, 0.05), (0.108, 0.165), (0.116, 0.165), (0.128, 0.135),
                                                             (0.150, 0.110), (0.165, 0.080), (0.168, 0.040)]))
part["arm_low"].fit(arm_low, BALL_LOW, arm_low, ball_low, True)
part["arm_up"].fit(arm_up, BALL_UP, arm_up, ball_up, True)
part["tie_rod"].fit(tie_rod, STEER_ARM, tie_rod, steer_arm, True)
SHAFT_AXIS_END = joint(-0.700, -0.140, -1.517)
part["shaft"].fit(shaft_in, SHAFT_AXIS_END, shaft_in, shaft_out, True)


def along(origin, end):
    way = (end - origin) / np.linalg.norm(end - origin)
    return lambda p: (p - origin) @ way


def off_line(origin, end):
    way = (end - origin) / np.linalg.norm(end - origin)
    return lambda p: np.linalg.norm(np.cross(p - origin, way), axis=1)


reach, off = along(shaft_in, shaft_out), off_line(shaft_in, shaft_out)
part["shaft"].recolor("metal", "rubber", lambda m: (reach(m) > -0.03) & (reach(m) < 0.12) & (off(m) > 0.02))


# --- Dampers --------------------------------------------------------------------------------------------------------

def split_damper(tube, rod, top, end, cut, rod_radius, rod_from, seats=None):
    """The source has tube and rod in one mesh. The rod gets the length that it hides in the tube."""
    reach = along(top, end)
    kept = []
    for points, triangles in part[tube].groups["metal"]:
        lower = reach(points[triangles]).mean(1) > cut
        part[rod].add("metal", (points, triangles[lower]))
        kept.append((points, triangles[~lower]))
    part[tube].groups["metal"] = kept
    way = (end - top) / np.linalg.norm(end - top)
    part[rod].add("metal", shapes.tube([top + way * rod_from, top + way * (cut + 0.02)], rod_radius))


def refit_spring(name, top, end, first, last):
    """Lets a spring reach from seat to seat, given as distances from the upper joint."""
    reach = along(top, end)
    way = (end - top) / np.linalg.norm(end - top)
    points = part[name].whole()[0]
    low, high = reach(points).min(), reach(points).max()
    part[name].change(lambda p: p + np.outer((reach(p) - low) * (last - first) / (high - low) + first - reach(p), way))
    return top + way * first, top + way * last


split_damper("coil_tube_f", "coil_rod_f", shock_top_f, shock_end_f, 0.566, 0.0225, 0.35)
split_damper("damper_tube_f", "damper_rod_f", damper_top_f, damper_end_f, 0.4915, 0.0205, 0.30)
split_damper("coil_tube_r", "coil_rod_r", shock_top_r, SHOCK_END_R, 0.4935, 0.0225, 0.29)
split_damper("damper_tube_r", "damper_rod_r", damper_top_r, DAMPER_END_R, 0.494, 0.0195, 0.29)
spring_top_f, spring_end_f = refit_spring("spring_f", shock_top_f, shock_end_f, 0.303, 0.888)
spring_top_r, SPRING_END_R = refit_spring("spring_r", shock_top_r, SHOCK_END_R, 0.316, 0.862)


# --- Rear suspension ------------------------------------------------------------------------------------------------

part["axle"].move(AXLE_MOVED)


def axle_brakes_out(points):
    """The brakes move to the hubs, which stand closer together than those of the source."""
    out = points.copy()
    outer = abs(out[:, 0]) > 0.85
    out[outer, 0] -= np.sign(out[outer, 0]) * OUTWARD[0]
    return out


part["axle"].change(axle_brakes_out)
for side in (-1, 1):
    part["axle"].add("metal", shapes.lathe((side * TRACK, HUB_Y, REAR), (-side, 0, 0), [(0.0845, DISC), (0.1155, DISC)], 40))
part["arm_trail"].fit(trail, TRAIL_END, trail, trail_end, True)
part["link_up"].fit(link, LINK_END, link, link_end, True)
part["propshaft"].fit(prop, PINION, prop, pinion, True)
part["coil_tube_r"].fit(shock_top_r, SHOCK_END_R, shock_top_r, shock_end_r)
part["damper_tube_r"].fit(damper_top_r, DAMPER_END_R, damper_top_r, damper_end_r)
part["coil_rod_r"].fit(SHOCK_END_R, shock_top_r, shock_end_r, shock_top_r)
part["damper_rod_r"].fit(DAMPER_END_R, damper_top_r, damper_end_r, damper_top_r)
rod_moved, rod_offset = rig.aim(SHOCK_END_R, shock_top_r, shock_end_r, shock_top_r, False)
spring_end_r = rod_moved @ SPRING_END_R + rod_offset
way = (shock_end_r - shock_top_r) / np.linalg.norm(shock_end_r - shock_top_r)
new_spring_top_r = shock_top_r + way * 0.316
part["spring_r"].fit(spring_top_r, SPRING_END_R, new_spring_top_r, spring_end_r, True)
spring_top_r = new_spring_top_r
part["bar_link"].fit(BAR_END, lever_end, bar_end, lever_end)
link_way = (lever_end - bar_end) / np.linalg.norm(lever_end - bar_end)
lever_joint = bar_end + link_way * np.linalg.norm(lever_end - BAR_END)
part["bar_lever"].fit(bar, lever_end, bar, lever_joint, True)


# --- Body -----------------------------------------------------------------------------------------------------------

def lower_cage(points):
    """Tubes that cross the view of the camera on the bonnet at (0, 0.8, -0.75) pass below it."""
    x, y, z = points.T
    ahead = np.clip((z + 1.36) / 0.46, 0, 1)
    drop = 0.13 * np.clip(1 - (x / 0.549) ** 2, 0, 1) * ahead ** 2 * (3 - 2 * ahead)
    return np.stack([x, y - drop, z], 1)


def plain_grille(mesh):
    """Replaces the middle of the upper bar, which is shaped to hold the mark of a manufacturer."""
    points, triangles = mesh
    half, low, high = 0.27, 0.46, 0.585
    middle = points[triangles]
    marked = ((abs(middle[..., 0]) < half + 0.03) & (middle[..., 1] > low) & (middle[..., 1] < high)).all(1)
    # Height and depth of the bar where it is still plain, at x = 0.28.
    section = [(0.489, -2.056), (0.545, -2.050), (0.552, -2.046), (0.548, -2.001), (0.487, -2.001)]
    rings = []
    for x in np.linspace(-0.30, 0.30, 13):
        bulge = 0.010 * (1 - (x / 0.30) ** 2)
        rings.append([(x, y, z - bulge) for y, z in section])
    return shapes.join([(points, triangles[~marked]), shapes.loft(rings)])


def flared(points):
    """Draws fenders and bedsides outwards over the wheels. Bonnet, doors, nose and tail keep their place, all that lies
    between them follows, so that no gap opens between two panels."""
    x, y, z = points.T
    place, wide = np.array(FLARE).T
    after = np.clip(np.searchsorted(place, z), 1, len(place) - 1)
    share = np.clip((z - place[after - 1]) / (place[after] - place[after - 1]), 0, 1)
    by = wide[after - 1] + (wide[after] - wide[after - 1]) * share ** 2 * (3 - 2 * share)
    side = np.clip((abs(x) - 0.70) / 0.19, 0, 1)
    return np.stack([x + np.sign(x) * by * side ** 2 * (3 - 2 * side), y, z], 1)


body = Part()
for material, entries in assignment["parts"]["body"].items():
    for number, piece in sum(map(numbers, entries), []):
        if number == 37:
            # The strut from the roof to the bonnet stands right in front of that camera.
            points, triangles = take(37, None)
            kinds = source.pieces(len(points), triangles)
            for one in range(kinds.max() + 1):
                strut = points[triangles[kinds == one]].reshape(-1, 3)
                if strut[:, 2].min() > -0.6:
                    body.add(material, (points, triangles[kinds == one]))
            continue
        mesh = take(number, piece)
        if number == 3:
            mesh = plain_grille(mesh)
        mesh = outside_out(mesh)
        if number in PANELS:
            mesh = flared(mesh[0]), mesh[1]
        if number in sheets:
            mesh = solid(mesh)
        if number == 291:
            count = source.pieces(len(mesh[0]), mesh[1])
            lowered = lower_cage(mesh[0])
            for one in range(count.max() + 1):
                corners = mesh[0][mesh[1][count == one]].reshape(-1, 3)
                body.add(material, (lowered if corners[:, 1].min() > 0.6 else mesh[0], mesh[1][count == one]))
            continue
        body.add(material, mesh)


class Tyre:
    """Says how deep points are in any position of a tyre, negative outside."""

    def __init__(self, mesh, hub, locks):
        points = np.concatenate([mesh[0], shapes.spread(mesh, 100000)])
        self.edges = np.linspace(0.2, RADIUS, 40)
        far = around(points)
        self.half = np.array([abs(points[(far >= a - 0.008) & (far <= b + 0.008), 0]).max(initial=0)
                              for a, b in zip(self.edges[:-1], self.edges[1:])])
        self.poses = [(hub + (0, c - BELOW_REST, 0), math.radians(s)) for c in np.linspace(0, TRAVEL, STEPS) for s in locks]

    def depth(self, points):
        worst = np.full(len(points), -1.0)
        for hub, steer in self.poses:
            rest = (points - hub) @ rig.turn((0, 1, 0), steer)
            far = around(rest)
            place = np.clip(np.searchsorted(self.edges, far) - 1, 0, len(self.half) - 1)
            worst = np.maximum(worst, np.minimum(self.half[place] - abs(rest[:, 0]), RADIUS - far))
        return worst


whole_tyre = shapes.join([part["wheel"].merged()["rubber"], lugs_mesh])
tyres = {FRONT: Tyre(whole_tyre, hub_fl, np.linspace(-LOCK, LOCK, STEPS)),
         REAR: Tyre(whole_tyre, joint(-TRACK, HUB_Y, REAR), [0])}


def open_arch(axle):
    """Pushes the edge of an arch outwards along the radius until the tyre is free, and lets the push fade over 25 cm."""
    middle = np.array([HUB_Y + TRAVEL - BELOW_REST, axle])
    tyre = tyres[axle]
    seen = shapes.spread(shapes.join(sum(body.groups.values(), [])), 400000)
    seen = np.concatenate([shapes.join(sum(body.groups.values(), []))[0], seen])
    seen[:, 0] = -abs(seen[:, 0])
    seen = seen[(seen[:, 0] < -0.6) & (np.hypot(*(seen[:, 1:] - middle).T) < 0.8)]

    def angle(points):
        return np.arctan2(points[:, 1] - middle[0], points[:, 2] - middle[1])

    def moved(points, push):
        ways = points[:, 1:] - middle
        far = np.hypot(*ways.T)
        inside = np.clip((abs(points[:, 0]) - 0.6) / 0.08, 0, 1)
        by = np.interp(angle(points), centres, push) * inside * np.clip(1 - (far - RADIUS) / 0.25, 0, 1)
        out = points.copy()
        out[:, 1:] += ways / np.maximum(far, 0.1)[:, None] * by[:, None]
        return out

    centres = np.linspace(-math.pi, math.pi, 73)
    push = np.zeros(73)
    for _ in range(60):
        short = tyre.depth(moved(seen, push)) + TYRE_AIR
        if short.max() <= 0:
            break
        place = np.clip(np.round((angle(seen) + math.pi) / (2 * math.pi) * 72).astype(int), 0, 72)
        need = np.zeros(73)
        np.maximum.at(need, place, np.clip(short, 0, 0.01))
        need = np.maximum.reduce([np.roll(need, k) for k in (-1, 0, 1)])
        push += np.convolve(np.pad(need, 2, mode="wrap"), [0.1, 0.2, 0.4, 0.2, 0.1], "valid") * 1.2
    body.change(lambda p: moved(p, push))
    return push.max(), tyre.depth(moved(seen, push)).max()


for axle in (FRONT, REAR):
    print("arch at %.2f pushed by up to %.3f m, tyre is %.3f m away" % (axle, *(lambda a, b: (a, -b))(*open_arch(axle))))

# The core drives with this much air below the truck, the belly of the source is 0.2 m higher.
LOWEST = GROUND + vehicle["clearance_m"] + 0.01
pan = []
for z, bottom, half_flat, half, side in (
        (-1.735, -0.050, 0.17, 0.235, -0.015), (-1.60, -0.105, 0.17, 0.25, -0.060), (-1.35, -0.190, 0.18, 0.27, -0.135),
        (-1.12, LOWEST, 0.24, 0.36, -0.185), (-0.92, LOWEST, 0.50, 0.66, -0.195), (-0.80, LOWEST, 0.62, 0.76, -0.200),
        (0.12, LOWEST, 0.62, 0.76, -0.200), (0.30, -0.170, 0.60, 0.74, -0.130)):
    outer = [(-half, side), (-half_flat, bottom), (half_flat, bottom), (half, side)]
    inner = [(x * 0.99, y + 0.008) for x, y in outer[::-1]]
    pan.append([(x, y, z) for x, y in outer + inner])
body.add("metal", shapes.loft(pan))
for side in (-1, 1):
    skirt = []
    for z, shrink in ((-0.90, 0.6), (-0.80, 1.0), (0.60, 1.0), (0.70, 0.6)):
        bottom = 0.115 - 0.315 * shrink
        line = [(0.812, 0.135), (0.822, 0.085), (0.806, 0.085 + (bottom - 0.085) * 0.6), (0.780, bottom)]
        back = [(x - 0.03, y) for x, y in line[::-1]]
        skirt.append([(side * x, y, z) for x, y in line + back])
    body.add("paint", shapes.loft(skirt))
    # Behind the gap between fender and door, through which one would look at the other side.
    gap = [(0.795, 0.13), (0.832, 0.22), (0.850, 0.40), (0.845, 0.55), (0.775, 0.71)]
    gap += [(x - 0.01, y) for x, y in gap[::-1]]
    body.add("dark", shapes.loft([[(side * x, y, z) for x, y in gap] for z in (-0.95, -0.80)]))
    slider = [(0.62, -0.02, -0.97), (0.76, LOWEST + 0.062, -0.86), (0.785, LOWEST + 0.04, -0.78), (0.785, LOWEST + 0.04, 0.56),
              (0.765, LOWEST + 0.06, 0.64), (0.62, 0.0, 0.74)]
    body.add("dark", shapes.tube([(side * x, y, z) for x, y, z in slider], 0.04, 16))
    for z in (-0.60, 0.02):
        body.add("dark", shapes.tube([(side * 0.44, 0.10, z), (side * 0.785, LOWEST + 0.04, z)], 0.022))
    for z, x in ((-1.40, 0.16), (-0.95, 0.42)):
        body.add("dark", shapes.tube([(side * x, 0.0 if z < -1 else 0.10, z), (side * x * 0.9, -0.15 if z < -1 else LOWEST + 0.03, z)], 0.018))

# --- What moves how -------------------------------------------------------------------------------------------------

movers, origins, moving = [], {}, {}


def mover(name, side, kind, origin, end, to, at, geometry):
    origins[name + side] = np.asarray(origin, float)
    moving[name + side] = geometry
    movers.append({"part": name + side, "kind": kind, "end": end, "to": to, "at": at})


for right in (False, True):
    def flip(place):
        return np.asarray(place) * ([-1, 1, 1] if right else [1, 1, 1])

    def geometry(name):
        return part[name].mirrored() if right else part[name]

    f, r = ("_fr", "_rr") if right else ("_fl", "_rl")

    def front(name, kind, origin, end, to, at, mesh=None):
        mover(name, f, kind, flip(origin), flip(end), to + f, flip(at), geometry(mesh or name))

    def rear(name, kind, origin, end, to, at, mesh=None):
        mover(name, r, kind, flip(origin), flip(end), to if to == "axle" else to + r, flip(at), geometry(mesh or name))

    front("brake", "hub", hub_fl, hub_fl, "hub", hub_fl, "brake_f")
    front("upright", "upright", ball_low, ball_up, "hub", ball_low)
    front("arm_low", "arm", arm_low, ball_low, "upright", ball_low)
    front("arm_up", "arm", arm_up, ball_up, "upright", ball_up)
    front("tie_rod", "arm", tie_rod, steer_arm, "upright", steer_arm)
    front("shaft", "arm", shaft_in, shaft_out, "upright", shaft_out)
    front("coil_tube", "slide", shock_top_f, shock_end_f, "arm_low", shock_end_f, "coil_tube_f")
    front("coil_rod", "slide", shock_end_f, shock_top_f, "arm_low", shock_end_f, "coil_rod_f")
    front("coil", "spring", spring_top_f, spring_end_f, "coil_rod", spring_end_f, "spring_f")
    front("damper_tube", "slide", damper_top_f, damper_end_f, "arm_low", damper_end_f, "damper_tube_f")
    front("damper_rod", "slide", damper_end_f, damper_top_f, "arm_low", damper_end_f, "damper_rod_f")
    if not right:
        middle = joint(0, HUB_Y, REAR)
        mover("axle", "", "axle", middle, middle, "hub_rl", middle, part["axle"])
        mover("propshaft", "", "arm", prop, pinion, "axle", pinion, part["propshaft"])
    rear("arm_trail", "arm", trail, trail_end, "axle", trail_end)
    rear("link_up", "arm", link, link_end, "axle", link_end)
    rear("coil_tube", "slide", shock_top_r, shock_end_r, "arm_trail", shock_end_r, "coil_tube_r")
    rear("coil_rod", "slide", shock_end_r, shock_top_r, "arm_trail", shock_end_r, "coil_rod_r")
    rear("coil", "spring", spring_top_r, spring_end_r, "coil_rod", spring_end_r, "spring_r")
    rear("damper_tube", "slide", damper_top_r, damper_end_r, "arm_trail", damper_end_r, "damper_tube_r")
    rear("damper_rod", "slide", damper_end_r, damper_top_r, "arm_trail", damper_end_r, "damper_rod_r")
    rear("bar_link", "slide", bar_end, lever_joint, "arm_trail", bar_end)
    rear("bar_lever", "arm", bar, lever_joint, "bar_link", lever_joint)


# --- Files ----------------------------------------------------------------------------------------------------------

bpy.ops.wm.read_factory_settings(use_empty=True)
scene = bpy.context.scene
materials = {}


def material(name):
    if name not in materials:
        made = materials[name] = bpy.data.materials.new(name)
        made.use_nodes = True
        shader = made.node_tree.nodes["Principled BSDF"]
        shader.inputs["Base Color"].default_value = (*PALETTE[name]["color"], 1)
        shader.inputs["Roughness"].default_value = PALETTE[name]["roughness"]
        shader.inputs["Metallic"].default_value = PALETTE[name]["metallic"]
        made.use_backface_culling = True
    return materials[name]


def to_blender(points):
    return np.stack([points[:, 0], -points[:, 2], points[:, 1]], 1)


def mesh_data(name, groups):
    """One mesh of Blender with a slot per material, its points relative to the origin of the node already."""
    points, triangles, slots, count = [], [], [], 0
    data = bpy.data.meshes.new(name)
    for slot, (kind, (p, t)) in enumerate(sorted(groups.items())):
        points.append(to_blender(p))
        triangles.append(t + count)
        slots += [slot] * len(t)
        count += len(p)
        data.materials.append(material(kind))
    data.from_pydata(np.concatenate(points).tolist(), [], np.concatenate(triangles).tolist())
    data.polygons.foreach_set("material_index", slots)
    data.polygons.foreach_set("use_smooth", [True] * len(slots))
    data.set_sharp_from_angle(angle=SMOOTH)
    data.validate()
    return data


def node(name, data, origin=(0, 0, 0), parent=None):
    thing = bpy.data.objects.new(name, data)
    thing.location = to_blender(np.array([origin], float))[0]
    thing.parent = parent
    scene.collection.objects.link(thing)
    return thing


body_node = node("body", None)
for kind, mesh in body.merged().items():
    node("body_" + kind, mesh_data("body_" + kind, {kind: mesh}), parent=body_node)
wheel_data = {}
for name in WHEEL_PARTS:
    for side, geometry in (("l", part[name]), ("r", part[name].mirrored())):
        wheel_data[name + side] = mesh_data("%s_%s" % ("tyre" if name == "wheel" else name, side), geometry.merged())
for i, hub in enumerate(rig.HUBS):
    place = (TRACK * (1 if i % 2 else -1), HUB_Y, FRONT if i < 2 else REAR)
    wheel_node = node("wheel" + hub[3:], None, place)
    for name in WHEEL_PARTS:
        node(("tyre" if name == "wheel" else name) + hub[3:], wheel_data[name + hub[-1]], parent=wheel_node)
for name, geometry in moving.items():
    shifted = {m: (p - origins[name], t) for m, (p, t) in geometry.merged().items()}
    node(name, mesh_data(name, shifted), origins[name])

os.makedirs(out_folder, exist_ok=True)
glb = os.path.join(out_folder, "truck.glb")
bpy.ops.export_scene.gltf(filepath=glb, export_format="GLB", export_yup=True, export_texcoords=False, export_normals=True,
                          export_apply=False, export_animations=False, export_skins=False, export_morph=False,
                          export_cameras=False, export_lights=False, export_extras=False)
with open(glb, "rb") as file:
    digest = hashlib.sha256(file.read()).hexdigest()


def rounded(place):
    return [round(float(v), 5) + 0.0 for v in place]


description = {
    "version": 1,
    "vehicle": vehicle["name"],
    "glb_sha256": digest,
    "wheel": wheel_numbers,
    "movers": [{**m, "end": rounded(m["end"]), "at": rounded(m["at"])} for m in movers],
    "materials": {name: PALETTE[name] for name in sorted(materials)},
    "livery": {"line": [0.175, 0.225], "number": [0.36, -0.42], "roof": 0.9, "gaps": False},
}
with open(os.path.join(out_folder, "rig.json"), "w", encoding="utf-8") as file:
    lines = json.dumps(description, indent=1)
    file.write(lines + "\n")
print("wheel", wheel_numbers)
