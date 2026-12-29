# python3 -I tools/truck/test_check.py <asset folder> <vehicle file>
# Damages copies of the truck and expects check.py to name the damage.
import hashlib
import json
import pathlib
import struct
import subprocess
import sys
import tempfile

folder, vehicle = pathlib.Path(sys.argv[1]), sys.argv[2]
CHECK = pathlib.Path(__file__).with_name("check.py")
glb = (folder / "truck.glb").read_bytes()
rig = json.loads((folder / "rig.json").read_text())
size = struct.unpack_from("<I", glb, 12)[0]
scene, rest = json.loads(glb[20:20 + size]), glb[20 + size:]


def mover(description, part):
    return next(m for m in description["movers"] if m["part"] == part)


def shift(gltf, name, by):
    node = next(n for n in gltf["nodes"] if n["name"] == name)
    node["translation"] = [a + b for a, b in zip(node.get("translation", [0, 0, 0]), by)]


def rename(gltf, name, to):
    next(n for n in gltf["nodes"] if n["name"] == name)["name"] = to


def narrow(gltf, by):
    next(n for n in gltf["nodes"] if n["name"] == "body")["scale"] = [by, 1, 1]


def wrong_joint(description):
    mover(description, "arm_low_fl")["end"][1] -= 0.2
    mover(description, "arm_low_fl")["at"][1] -= 0.2


DAMAGE = {
    "nothing": (None, lambda gltf, description: None),
    "file of another truck": ("sha256", lambda gltf, description: description.update(glb_sha256="0" * 64)),
    "missing part": ("parts_exist", lambda gltf, description: rename(gltf, "tie_rod_fl", "something")),
    "wheel 5 mm off": ("hubs", lambda gltf, description: shift(gltf, "wheel_fl", (0.005, 0, 0))),
    "body 4 cm lower": ("belly", lambda gltf, description: shift(gltf, "body", (0, -0.04, 0))),
    "body 12 cm behind": ("tyre_free_of_body", lambda gltf, description: shift(gltf, "body", (0, 0, 0.12))),
    "body as narrow as in the source": ("fender_over_fl", lambda gltf, description: narrow(gltf, 0.84)),
    "wrong joint of an arm": ("length_arm_low", lambda gltf, description: wrong_joint(description)),
    "short damper rod": ("overlap_damper_tube_rl", lambda gltf, description: shift(gltf, "damper_rod_rl", (0, -0.2, 0))),
}

failed = 0
for title, (expected, damage) in DAMAGE.items():
    gltf, description = json.loads(json.dumps(scene)), json.loads(json.dumps(rig))
    chunk = lambda: (lambda text: text + b" " * (-len(text) % 4))(json.dumps(gltf, separators=(",", ":")).encode())
    changed = description["glb_sha256"]
    damage(gltf, description)
    text = chunk()
    out = struct.pack("<4sII", b"glTF", 2, 20 + len(text) + len(rest)) + struct.pack("<I4s", len(text), b"JSON") + text + rest
    if description["glb_sha256"] == changed:
        description["glb_sha256"] = hashlib.sha256(out).hexdigest()
    with tempfile.TemporaryDirectory() as place:
        pathlib.Path(place, "truck.glb").write_bytes(out)
        pathlib.Path(place, "rig.json").write_text(json.dumps(description))
        run = subprocess.run(["blender", "--background", "--factory-startup", "--python-exit-code", "1", "--python", str(CHECK),
                              "--", place, vehicle], capture_output=True, text=True)
    found = [line.split()[1] for line in run.stdout.splitlines() if line.startswith("FAIL")]
    good = (run.returncode == 0 and not found) if expected is None else (run.returncode != 0 and expected in found)
    failed += not good
    print("%-6s%-34s%s" % ("ok" if good else "FAIL", title, ", ".join(found) or "no complaint"))
sys.exit(failed > 0)
