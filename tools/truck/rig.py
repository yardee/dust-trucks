# Where the moving parts of the truck are for given hubs, as described for rig.json in the plan of the truck.
# A part moves from its place at rest by the affine transform (matrix, offset): p -> matrix @ p + offset.
import math

import numpy as np

HUBS = ("hub_fl", "hub_fr", "hub_rl", "hub_rr")


def turn(axis, angle):
    x, y, z = axis = np.asarray(axis, float) / np.linalg.norm(axis)
    cross = np.array([[0, -z, y], [z, 0, -x], [-y, x, 0]])
    return np.eye(3) + math.sin(angle) * cross + (1 - math.cos(angle)) * cross @ cross


def between(a, b):
    """The smallest turn that brings the direction a to b."""
    a, b = a / np.linalg.norm(a), b / np.linalg.norm(b)
    cross, along = np.cross(a, b), a @ b
    k = np.array([[0, -cross[2], cross[1]], [cross[2], 0, -cross[0]], [-cross[1], cross[0], 0]])
    return np.eye(3) + k + k @ k / (1 + along)


def stretch(direction, factor):
    d = direction / np.linalg.norm(direction)
    return np.eye(3) + (factor - 1) * np.outer(d, d)


def about(point, matrix, moved=(0, 0, 0)):
    return matrix, point - matrix @ point + np.asarray(moved, float)


def aim(origin, end, new_origin, new_end, scaled):
    """Moves a link from origin-end to new_origin-new_end, scaled along its length only or not at all."""
    before, after = end - origin, new_end - new_origin
    matrix = between(before, after)
    if scaled:
        matrix = matrix @ stretch(before, np.linalg.norm(after) / np.linalg.norm(before))
    return matrix, new_origin - matrix @ origin


def hubs_at(rest, compression, steer_deg, at_rest):
    """Hubs as (offset, turn about y) for the compression of each wheel in metres and the steering in degrees, + = right."""
    out = {}
    for i, name in enumerate(HUBS):
        steered = math.radians(-steer_deg) if i < 2 else 0.0
        out[name] = (rest[name], np.array([0, compression[i] - at_rest, 0]), steered)
    return out


def place(movers, origins, hubs):
    """The affine transform of every mover. `origins` are the places of the nodes at rest."""
    out = {}
    for mover in movers:
        name, kind = mover["part"], mover["kind"]
        end, at = np.array(mover["end"], float), np.array(mover["at"], float)
        origin = np.array(origins[name], float)
        if kind == "hub":
            rest, moved, steered = hubs[mover["to"]]
            out[name] = about(rest, turn((0, 1, 0), steered), moved)
        elif kind == "upright":
            _, moved, steered = hubs[mover["to"]]
            out[name] = about(at, turn(end - at, steered), moved)
        elif kind == "axle":
            left, right = hubs["hub_rl"], hubs["hub_rr"]
            a, b = left[0] + left[1], right[0] + right[1]
            middle = (left[0] + right[0]) / 2
            out[name] = about(middle, between(right[0] - left[0], b - a), (a + b) / 2 - middle)
        else:
            if mover["to"] in hubs:
                rest, moved, steered = hubs[mover["to"]]
                matrix, offset = about(rest, turn((0, 1, 0), steered), moved)
            else:
                matrix, offset = out[mover["to"]]
            joint = matrix @ at + offset
            if kind == "slide" and np.linalg.norm(origin - at) < 1e-4:
                # The rod of a damper hangs on the joint and points at the fixed end of its tube.
                out[name] = aim(origin, end, joint, end, False)
            else:
                out[name] = aim(origin, end, origin, joint, kind != "slide")
    return out


def lengths(mover, origin, transform):
    """How much longer than at rest an arm or a spring is, as a share."""
    end = np.array(mover["end"], float)
    along = (end - origin) / np.linalg.norm(end - origin)
    return np.linalg.norm(transform[0] @ along) - 1
