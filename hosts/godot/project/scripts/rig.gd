# Where the moving parts of a truck are for given hubs. Everything is in truck axes: metres, -z ahead, +x right, +y up,
# origin in the centre of mass. The kinds, which other engines have to follow as well:
#
#   hub      moves with a hub, steering included, without its spin
#   upright  moves up and down with a hub and turns by its steering about the line from `at` to `end`, the lower and the
#            upper ball joint, so that the arms do not swing
#   axle     moves to the middle of the rear hubs and rolls by their difference in height
#   arm      turns about its origin and stretches along its length until `end` meets the joint
#   spring   the same
#   slide    turns the same way and keeps its length
#
# A part of the last three kinds whose origin is at the joint, such as the rod of a damper, rides on the joint and points
# at its `end`, which stays on the body.
extends RefCounted

const HUBS: Array[StringName] = [&"hub_fl", &"hub_fr", &"hub_rl", &"hub_rr"]


class Mover:
	var node: Node3D
	var kind: StringName
	var end: Vector3     # at rest
	var to: StringName   # a hub or the name of an earlier mover
	var at: Vector3      # the joint on `to` at rest
	var rest: Transform3D
	var hubs_at_rest: Array[Transform3D]

	func _init(node_: Node3D, kind_: StringName, end_: Vector3, to_: StringName, at_: Vector3) -> void:
		node = node_
		kind = kind_
		end = end_
		to = to_
		at = at_


# Call this once while every part stands at rest, before the first `place`.
static func settle(movers: Array[Mover], hubs: Array[Transform3D]) -> void:
	for mover in movers:
		mover.rest = mover.node.transform
		mover.hubs_at_rest = hubs


# `hubs` are the wheels in truck axes, turned only by their steering: front left, front right, rear left, rear right.
static func place(movers: Array[Mover], hubs: Array[Transform3D]) -> void:
	if movers.is_empty():
		return
	# By name: what carries a point of the part from its place at rest to its place now.
	var motions := {}
	for i in HUBS.size():
		motions[HUBS[i]] = hubs[i] * movers[0].hubs_at_rest[i].affine_inverse()
	for mover in movers:
		var motion: Transform3D
		match mover.kind:
			&"hub":
				motion = motions[mover.to]
			&"upright":
				motion = _upright(mover, motions[mover.to])
			&"axle":
				motion = _axle(mover.hubs_at_rest, hubs)
			_:
				motion = _link(mover, motions[mover.to] * mover.at)
		motions[mover.node.name] = motion
		mover.node.transform = motion * mover.rest


static func _upright(mover: Mover, hub: Transform3D) -> Transform3D:
	var steering := atan2(hub.basis.z.x, hub.basis.z.z)
	var turn := Basis((mover.end - mover.at).normalized(), steering)
	var center: Vector3 = mover.hubs_at_rest[HUBS.find(mover.to)].origin
	var up := (hub * center).y - center.y
	return Transform3D(turn, mover.at + Vector3(0, up, 0) - turn * mover.at)


static func _axle(before: Array[Transform3D], now: Array[Transform3D]) -> Transform3D:
	var turn := Basis(Vector3.BACK, _roll(now) - _roll(before))
	return Transform3D(turn, (now[2].origin + now[3].origin) / 2 - turn * ((before[2].origin + before[3].origin) / 2))


static func _roll(hubs: Array[Transform3D]) -> float:
	var across := hubs[3].origin - hubs[2].origin
	return atan2(across.y, across.x)


static func _link(mover: Mover, joint: Vector3) -> Transform3D:
	var origin := mover.rest.origin
	var from := origin
	var to := joint
	if mover.at.distance_squared_to(origin) < mover.at.distance_squared_to(mover.end):
		from = joint
		to = mover.end
	var before := mover.end - origin
	var now := to - from
	var along := before.normalized()
	var turn := Basis(Quaternion(along, now.normalized()))
	if mover.kind != &"slide":
		var longer := now.length() / before.length() - 1.0
		turn *= Basis(Vector3.RIGHT + longer * along.x * along, Vector3.UP + longer * along.y * along, Vector3.BACK + longer * along.z * along)
	return Transform3D(turn, from - turn * origin)
