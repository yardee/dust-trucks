# Small mesh helpers. A mesh is (points, triangles), counter-clockwise seen from outside.
import numpy as np


def join(meshes):
    points, triangles, count = [], [], 0
    for p, t in meshes:
        points.append(p)
        triangles.append(t + count)
        count += len(p)
    return np.concatenate(points), np.concatenate(triangles)


def loft(rings, closed=True, caps=True):
    """Joins rings of equally many points to a body that has its outside out."""
    n = len(rings[0])
    points = np.concatenate([np.asarray(r, float) for r in rings])
    triangles = []
    for i in range(len(rings) - 1):
        for k in range(n if closed else n - 1):
            a, b = i * n + k, i * n + (k + 1) % n
            triangles += [(a, b, b + n), (a, b + n, a + n)]
    if caps:
        last = (len(rings) - 1) * n
        for k in range((n - 1) // 2):
            # Strips between both halves of the ring, which also fit a bent sheet.
            a, b, c, d = k, k + 1, n - 2 - k, n - 1 - k
            for end, turn in ((0, -1), (last, 1)):
                triangles += [tuple(end + v for v in face[::turn]) for face in ((a, b, d), (b, c, d)) if len(set(face)) == 3]
    mesh = points, np.array(triangles)
    return mesh if volume(mesh) >= 0 else (points, mesh[1][:, ::-1])


def tube(line, radius, sides=12):
    """A tube along a line of points, closed at both ends. `radius` is one number or one for every point."""
    line = np.asarray(line, float)
    radii = np.broadcast_to(radius, len(line))
    ways = np.gradient(line, axis=0)
    ways /= np.linalg.norm(ways, axis=1)[:, None]
    up = np.array([0, 1, 0]) if abs(ways[0][1]) < 0.9 else np.array([1, 0, 0])
    rings = []
    for at, way, r in zip(line, ways, radii):
        side = np.cross(way, up)
        side /= np.linalg.norm(side)
        up = np.cross(side, way)
        angles = 2 * np.pi * np.arange(sides) / sides
        rings.append(at + r * (np.cos(angles)[:, None] * side + np.sin(angles)[:, None] * up))
    return loft(rings)


def lathe(axis_point, axis, profile, sides=32):
    """Turns pairs of (distance along the axis, radius), closed at both ends, around an axis."""
    axis = np.asarray(axis, float) / np.linalg.norm(axis)
    line = [np.asarray(axis_point, float) + axis * s for s, _ in profile]
    up = np.array([0, 1, 0]) if abs(axis[1]) < 0.9 else np.array([1, 0, 0])
    side = np.cross(axis, up)
    side /= np.linalg.norm(side)
    up = np.cross(side, axis)
    angles = 2 * np.pi * np.arange(sides) / sides
    round_ = np.cos(angles)[:, None] * side + np.sin(angles)[:, None] * up
    return loft([at + r * round_ for at, (_, r) in zip(line, profile)])


def mirror(mesh):
    points, triangles = mesh
    return points * [-1, 1, 1], triangles[:, ::-1]


def volume(mesh):
    p, t = mesh
    p = p - p.mean(0)
    return np.einsum("ij,ij->", p[t[:, 0]], np.cross(p[t[:, 1]], p[t[:, 2]])) / 6


def spread(mesh, count, seed=1):
    """Points spread evenly over the surface."""
    p, t = mesh
    a, b, c = p[t[:, 0]], p[t[:, 1]], p[t[:, 2]]
    area = np.linalg.norm(np.cross(b - a, c - a), axis=1)
    random = np.random.default_rng(seed)
    pick = random.choice(len(t), count, p=area / area.sum())
    u, v = random.random((2, count))
    over = u + v > 1
    u[over], v[over] = 1 - u[over], 1 - v[over]
    return a[pick] + (b[pick] - a[pick]) * u[:, None] + (c[pick] - a[pick]) * v[:, None]
