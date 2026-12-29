# Moves the parts of any truck through all positions of its wheels and measures how far they are from their joints.
extends RefCounted

const Rig := preload("res://scripts/rig.gd")
const TruckParts := preload("res://scripts/truck_parts.gd")
const REST := 0.13  # m of compression
const COMPRESSIONS: Array[float] = [0.0, 0.13, 0.35]
const STEERINGS: Array[float] = [-32.0, 0.0, 32.0]


# Hubs in all positions of the wheels. Left and right differ, and so do front and rear.
static func positions(parts: TruckParts) -> Array[Array]:
	var out: Array[Array] = []
	for left in COMPRESSIONS:
		for right in COMPRESSIONS:
			for steering in STEERINGS:
				var hubs: Array[Transform3D] = []
				for i in 4:
					var up: float = [left, right, right, left][i] - REST
					hubs.append(hub(parts.wheels[i].position + Vector3(0, up, 0), deg_to_rad(steering) if i < 2 else 0.0))
				out.append(hubs)
	return out


static func hub(at: Vector3, steer_angle: float) -> Transform3D:
	return Transform3D(Basis(Vector3.UP, -steer_angle), at)


# Where the joint of a part is now, on the hub or the other part that holds it.
static func joint(parts: TruckParts, mover: Rig.Mover, hubs: Array[Transform3D]) -> Vector3:
	var i := Rig.HUBS.find(mover.to)
	if i >= 0:
		return hubs[i] * (parts.wheels[i].transform.affine_inverse() * mover.at)
	for other in parts.movers:
		if other.node.name == mover.to:
			return other.node.transform * (other.rest.affine_inverse() * mover.at)
	return Vector3.INF


static func stretched(parts: TruckParts) -> Array[Rig.Mover]:
	return parts.movers.filter(func(mover: Rig.Mover) -> bool: return mover.kind in [&"arm", &"spring"])


# The greatest distance of the end of a stretched part from its joint, and of its origin from its place on the body.
static func gaps(parts: TruckParts) -> Array[float]:
	var end := 0.0
	var origin := 0.0
	for hubs: Array[Transform3D] in positions(parts):
		Rig.place(parts.movers, hubs)
		for mover in stretched(parts):
			var now := mover.node.transform * (mover.rest.affine_inverse() * mover.end)
			end = maxf(end, now.distance_to(joint(parts, mover, hubs)))
			origin = maxf(origin, mover.node.position.distance_to(mover.rest.origin))
	return [end, origin]


# The same for the parts of dampers that ride on their joint and keep their length.
static func riding_gap(parts: TruckParts) -> float:
	var out := 0.0
	for hubs: Array[Transform3D] in positions(parts):
		Rig.place(parts.movers, hubs)
		for mover in parts.movers:
			if mover.kind == &"slide" and mover.rest.origin.distance_to(mover.at) < mover.rest.origin.distance_to(mover.end):
				var now := mover.node.transform * (mover.rest.affine_inverse() * mover.at)
				out = maxf(out, now.distance_to(joint(parts, mover, hubs)))
	return out
