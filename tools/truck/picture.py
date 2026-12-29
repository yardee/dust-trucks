# blender --background --factory-startup --python picture.py -- <asset folder> <output folder> [name=value ...]
# Pictures of the finished truck in plain materials, without a window. compression=<m, or four of them with commas>,
# air=<m under the wheels>, steer=<degrees>, views=<names with commas>, backs=1 marks surfaces that are seen from behind, hide=<parts with commas>
import json
import math
import os
import sys

import bpy
import numpy as np
from mathutils import Matrix, Vector

sys.dont_write_bytecode = True
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import rig  # noqa: E402

# Place of the camera, the point it looks at and the focal length, in truck axes.
VIEWS = {
    "side": ((-9.0, 0.35, 0.05), (0, 0.12, 0.05), 62),
    "front": ((-3.6, 0.75, -4.9), (0, 0.05, -0.35), 42),
    "rear": ((-3.4, 1.0, 5.0), (0, 0.1, 0.3), 42),
    "ahead": ((0, 0.35, -8.0), (0, 0.15, 0), 80),
    "behind": ((0, 0.35, 8.0), (0, 0.15, 0), 80),
    "top": ((-0.01, 9.0, 0), (0, 0, 0), 60),
    "wheel": ((-2.7, 0.15, -0.35), (-0.85, -0.12, -1.5), 40),
    "wheel_rear": ((-2.5, 0.25, 0.1), (-0.75, 0.0, 1.35), 38),
    "upright": ((0.15, 0.25, -0.75), (-0.85, -0.15, -1.55), 50),
    "upright_ahead": ((-0.75, 0.0, -2.9), (-0.8, -0.12, -1.53), 48),
    "upright_above": ((-0.85, 1.6, -1.4), (-0.85, -0.2, -1.53), 50),
    "axle": ((-1.0, 0.1, 3.0), (-0.1, -0.05, 1.2), 40),
    "belly": ((-2.6, -0.55, -3.2), (0, -0.2, -0.4), 40),
    "grille": ((-0.9, 0.75, -3.6), (-0.15, 0.45, -1.95), 50),
    "inside": ((-1.9, 1.0, 0.3), (0.2, 0.3, -0.2), 30),
    "pillar": ((-2.2, 0.35, 0.9), (-0.85, 0.25, 0.65), 50),
    "bay": ((-0.7, 1.6, -0.6), (0.05, 0.2, -1.5), 40),
    "links_front": ((-2.3, 0.5, -3.4), (-0.45, 0.1, -1.5), 46),
    "links_rear": ((-2.6, 0.7, 2.2), (-0.35, 0.15, 0.8), 38),
    "bonnet": ((0, 0.8, -0.75), (0, 0.8, -3), 28),
}
C = Matrix(((1, 0, 0, 0), (0, 0, -1, 0), (0, 1, 0, 0), (0, 0, 0, 1)))
GROUND = -0.65

arguments = sys.argv[sys.argv.index("--") + 1:]
folder, out = arguments[:2]
options = dict(a.split("=", 1) for a in arguments[2:])
with open(os.path.join(folder, "rig.json"), encoding="utf-8") as file:
    description = json.load(file)

bpy.ops.wm.read_factory_settings(use_empty=True)
bpy.ops.import_scene.gltf(filepath=os.path.join(folder, "truck.glb"))
scene = bpy.context.scene
things = {o.name: o for o in scene.objects}
bpy.context.view_layer.update()
start = {name: thing.matrix_world.copy() for name, thing in things.items()}


def origin(name):
    place = C.inverted() @ start[name].translation
    return np.array(place)


rest = {hub: origin("wheel" + hub[3:]) for hub in rig.HUBS}
compression = [float(v) for v in options.get("compression", "0.13").split(",")]
hubs = rig.hubs_at(rest, compression * (4 // len(compression)), float(options.get("steer", 0)), 0.13)
moved = rig.place(description["movers"], {m["part"]: origin(m["part"]) for m in description["movers"]}, hubs)
for hub, (place, by, steered) in hubs.items():
    moved["wheel" + hub[3:]] = rig.about(place, rig.turn((0, 1, 0), steered), by)
for name, (matrix, offset) in moved.items():
    whole = Matrix.Translation(Vector(offset)) @ Matrix(matrix.tolist()).to_4x4()
    things[name].matrix_world = C @ whole @ C.inverted() @ start[name]
for name in options.get("hide", "").split(","):
    for other, thing in things.items():
        if name and other.startswith(name):
            thing.hide_render = True

for material in bpy.data.materials:
    tree = material.node_tree
    shader = next(n for n in tree.nodes if n.type == "BSDF_PRINCIPLED")
    look = description["materials"].get(material.name.split(".")[0], {})
    shader.inputs["Coat Weight"].default_value = look.get("clearcoat", 0)
    shader.inputs["Coat Roughness"].default_value = 0.05
    if material.name == "paint":
        # The livery of the game in short: dark blue below a slanted line, cream along it, orange above.
        place = tree.nodes.new("ShaderNodeNewGeometry")
        parts = tree.nodes.new("ShaderNodeSeparateXYZ")
        slope = tree.nodes.new("ShaderNodeMath")
        slope.operation, slope.inputs[1].default_value = "MULTIPLY_ADD", -0.22
        ramp = tree.nodes.new("ShaderNodeValToRGB")
        ramp.color_ramp.interpolation = "CONSTANT"
        low, high = description["livery"]["line"]
        ramp.color_ramp.elements[0].color = (0.05, 0.10, 0.17, 1)
        ramp.color_ramp.elements[1].position = (low + 1) / 2
        ramp.color_ramp.elements[1].color = (0.86, 0.84, 0.78, 1)
        top = ramp.color_ramp.elements.new((high + 1) / 2)
        top.color = (0.86, 0.30, 0.04, 1)
        scale = tree.nodes.new("ShaderNodeMapRange")
        scale.inputs["From Min"].default_value, scale.inputs["From Max"].default_value = -1, 1
        tree.links.new(place.outputs["Position"], parts.inputs[0])
        tree.links.new(parts.outputs["Y"], slope.inputs[0])
        tree.links.new(parts.outputs["Z"], slope.inputs[2])
        tree.links.new(slope.outputs[0], scale.inputs["Value"])
        tree.links.new(scale.outputs[0], ramp.inputs[0])
        tree.links.new(ramp.outputs[0], shader.inputs["Base Color"])
    if options.get("backs"):
        glow = tree.nodes.new("ShaderNodeEmission")
        glow.inputs[0].default_value = (1, 0, 1, 1)
        mix = tree.nodes.new("ShaderNodeMixShader")
        side = tree.nodes.new("ShaderNodeNewGeometry")
        output = next(n for n in tree.nodes if n.type == "OUTPUT_MATERIAL")
        tree.links.new(side.outputs["Backfacing"], mix.inputs[0])
        tree.links.new(shader.outputs[0], mix.inputs[1])
        tree.links.new(glow.outputs[0], mix.inputs[2])
        tree.links.new(mix.outputs[0], output.inputs["Surface"])

lowest = GROUND + min(compression) - 0.13 - float(options.get("air", 0))
bpy.ops.mesh.primitive_plane_add(size=60, location=(0, 0, lowest))
ground = bpy.context.object
sand = bpy.data.materials.new("sand")
sand.use_nodes = True
sand.node_tree.nodes["Principled BSDF"].inputs["Base Color"].default_value = (0.35, 0.30, 0.24, 1)
sand.node_tree.nodes["Principled BSDF"].inputs["Roughness"].default_value = 0.9
ground.data.materials.append(sand)

scene.render.engine = "CYCLES"
scene.view_settings.view_transform = "Standard"
scene.view_settings.exposure = -0.6
scene.cycles.samples = int(options.get("samples", 48))
scene.cycles.use_denoising = True
scene.render.resolution_x, scene.render.resolution_y = (int(v) for v in options.get("size", "1400x850").split("x"))
world = scene.world = bpy.data.worlds.new("world")
world.use_nodes = True
world.node_tree.nodes["Background"].inputs[0].default_value = (0.62, 0.74, 0.92, 1)
world.node_tree.nodes["Background"].inputs[1].default_value = 0.9
sun = bpy.data.objects.new("sun", bpy.data.lights.new("sun", "SUN"))
sun.data.energy, sun.data.angle = 3.5, 0.02
sun.rotation_euler = (math.radians(38), math.radians(-28), 0)
scene.collection.objects.link(sun)
camera = bpy.data.objects.new("camera", bpy.data.cameras.new("camera"))
camera.data.clip_start = 0.05
scene.collection.objects.link(camera)
scene.camera = camera
os.makedirs(out, exist_ok=True)
for name in options.get("views", "side,front,rear,wheel").split(","):
    at, aim, lens = VIEWS[name]
    at, aim = C @ Vector(at), C @ Vector(aim)
    camera.location, camera.data.lens = at, lens
    camera.rotation_euler = (aim - at).to_track_quat("-Z", "Y").to_euler()
    ground.hide_render = name == "belly"
    scene.render.filepath = os.path.join(out, options.get("prefix", "") + name + ".png")
    bpy.ops.render.render(write_still=True)
