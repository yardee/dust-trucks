# blender --background --factory-startup --python contact_sheet.py -- <unpacked archive> <output folder>
# Writes a table of all meshes and numbered pictures of them.
import math
import os
import sys

import bpy
import numpy as np
from mathutils import Euler, Matrix, Vector

sys.dont_write_bytecode = True
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import source  # noqa: E402

COLUMNS, ROWS = 12, 8

folder, out = sys.argv[-2:]
os.makedirs(out, exist_ok=True)
bpy.ops.wm.read_factory_settings(use_empty=True)
scene = bpy.context.scene
meshes = source.read(folder)

with open(os.path.join(out, "meshes.txt"), "w", encoding="utf-8") as table:
    table.write("mesh triangles welded pieces | smallest x y z | largest x y z, metres, truck axes\n")
    for number, (points, triangles) in enumerate(meshes):
        welded, kept = source.weld(points, triangles)
        count = source.pieces(len(welded), kept).max() + 1
        table.write("%4d %6d %6d %4d | %s | %s\n" % (
            number, len(triangles), len(kept), count,
            " ".join("%7.3f" % v for v in points.min(0)), " ".join("%7.3f" % v for v in points.max(0))))


def material(name, color):
    made = bpy.data.materials.new(name)
    made.use_nodes = True
    made.node_tree.nodes["Principled BSDF"].inputs["Base Color"].default_value = (*color, 1)
    return made


clay = material("clay", (0.75, 0.42, 0.18))
ink = material("ink", (0.01, 0.01, 0.01))
# x right, y up in the picture, seen from ahead, from the right and from above.
view = (Euler((math.radians(25), 0, 0)).to_matrix() @ Euler((0, math.radians(145), 0)).to_matrix()).to_4x4()

scene.render.engine = "CYCLES"
scene.cycles.samples = 12
scene.cycles.use_denoising = True
scene.render.resolution_x, scene.render.resolution_y = COLUMNS * 160, ROWS * 160
scene.view_settings.view_transform = "Standard"
world = scene.world = bpy.data.worlds.new("world")
world.use_nodes = True
world.node_tree.nodes["Background"].inputs[0].default_value = (0.8, 0.8, 0.8, 1)
sun = bpy.data.objects.new("sun", bpy.data.lights.new("sun", "SUN"))
sun.data.energy = 2.5
sun.rotation_euler = (-0.6, 0.5, 0)
scene.collection.objects.link(sun)
camera = bpy.data.objects.new("camera", bpy.data.cameras.new("camera"))
camera.data.type = "ORTHO"
camera.data.ortho_scale = COLUMNS
camera.location = (COLUMNS / 2 - 0.5, -(ROWS / 2 - 0.5), 20)
scene.collection.objects.link(camera)
scene.camera = camera

per_sheet = COLUMNS * ROWS
for sheet in range((len(meshes) + per_sheet - 1) // per_sheet):
    made = []
    for place, number in enumerate(range(sheet * per_sheet, min(len(meshes), (sheet + 1) * per_sheet))):
        at = Vector((place % COLUMNS, -(place // COLUMNS), 0))
        points, triangles = meshes[number]
        middle = (points.min(0) + points.max(0)) / 2
        size = np.linalg.norm(points - middle, axis=1).max()
        mesh = bpy.data.meshes.new("mesh")
        mesh.from_pydata((points - middle).tolist(), [], triangles.tolist())
        mesh.materials.append(clay)
        part = bpy.data.objects.new("mesh", mesh)
        part.matrix_world = Matrix.Translation(at) @ Matrix.Scale(0.43 / size, 4) @ view
        text = bpy.data.curves.new("text", "FONT")
        text.body = str(number)
        text.size = 0.2
        text.materials.append(ink)
        label = bpy.data.objects.new("label", text)
        label.location = at + Vector((-0.47, 0.32, 2))
        label.visible_shadow = False
        for thing in (part, label):
            scene.collection.objects.link(thing)
            made.append(thing)
    scene.render.filepath = os.path.join(out, "sheet_%d.png" % sheet)
    bpy.ops.render.render(write_still=True)
    for thing in made:
        bpy.data.objects.remove(thing)
