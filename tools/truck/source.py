# Reads the downloaded glTF. The number of a mesh is its place in scene.gltf.
import json
import os

import numpy as np

SCALE = 0.0067915
COMPONENTS = {5121: np.uint8, 5123: np.uint16, 5125: np.uint32, 5126: np.float32}
WIDTH = {"SCALAR": 1, "VEC2": 2, "VEC3": 3}


def _matrix(node):
    if "matrix" in node:
        return np.array(node["matrix"], float).reshape(4, 4).T
    out = np.eye(4)
    x, y, z, w = node.get("rotation", (0, 0, 0, 1))
    out[:3, :3] = [[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                   [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                   [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]]
    out[:3, :3] *= np.array(node.get("scale", (1, 1, 1)))
    out[:3, 3] = node.get("translation", (0, 0, 0))
    return out


def read(folder):
    """Every mesh as (points, triangles) in metres and truck axes, not yet moved to the centre of mass."""
    with open(os.path.join(folder, "scene.gltf"), encoding="utf-8") as file:
        scene = json.load(file)
    with open(os.path.join(folder, "scene.bin"), "rb") as file:
        data = file.read()

    def values(index):
        accessor = scene["accessors"][index]
        view = scene["bufferViews"][accessor["bufferView"]]
        kind = np.dtype(COMPONENTS[accessor["componentType"]])
        width = WIDTH[accessor["type"]]
        start = view.get("byteOffset", 0) + accessor.get("byteOffset", 0)
        stride = view.get("byteStride", kind.itemsize * width)
        rows = np.lib.stride_tricks.as_strided(
            np.frombuffer(data, kind, offset=start), (accessor["count"], width), (stride, kind.itemsize), writeable=False)
        if start + stride * (accessor["count"] - 1) + kind.itemsize * width > len(data):
            raise ValueError("accessor %d reaches beyond the file" % index)
        return rows.copy()

    meshes = [None] * len(scene["meshes"])

    def walk(index, above):
        node = scene["nodes"][index]
        here = above @ _matrix(node)
        if "mesh" in node:
            primitive, = scene["meshes"][node["mesh"]]["primitives"]
            points = values(primitive["attributes"]["POSITION"]).astype(float) @ here[:3, :3].T + here[:3, 3]
            triangles = values(primitive["indices"]).reshape(-1, 3).astype(np.int64)
            if np.linalg.det(here[:3, :3]) < 0:
                triangles = triangles[:, ::-1]
            meshes[node["mesh"]] = (np.stack([-points[:, 2], points[:, 1], points[:, 0]], 1) * SCALE, triangles)
        for child in node.get("children", ()):
            walk(child, here)

    for root in scene["scenes"][scene.get("scene", 0)]["nodes"]:
        walk(root, np.eye(4))
    return meshes


def weld(points, triangles, distance=2e-5):
    """Joins points in one place and drops triangles that collapse or repeat."""
    keys = np.round(points / distance).astype(np.int64)
    _, first, place = np.unique(keys, axis=0, return_index=True, return_inverse=True)
    triangles = place.reshape(-1)[triangles]
    a, b, c = triangles.T
    triangles = triangles[(a != b) & (b != c) & (a != c)]
    _, keep = np.unique(np.sort(triangles, 1), axis=0, return_index=True)
    return points[first], triangles[np.sort(keep)]


def pieces(count, triangles):
    """The number of the connected piece of every triangle."""
    parent = list(range(count))

    def root(i):
        while parent[i] != i:
            parent[i] = parent[parent[i]]
            i = parent[i]
        return i

    for a, b, c in triangles.tolist():
        ra, rb, rc = root(a), root(b), root(c)
        parent[rb] = ra
        parent[rc] = ra
    roots = np.array([root(i) for i in triangles[:, 0].tolist()])
    return np.unique(roots, return_inverse=True)[1].reshape(-1)
