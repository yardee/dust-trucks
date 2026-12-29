# A truck made in code, which drives when there is no model.
extends RefCounted

const Dirt := preload("res://scripts/dirt.gd")
const Rig := preload("res://scripts/rig.gd")
const TruckParts := preload("res://scripts/truck_parts.gd")
const CORNERS: Array[String] = ["fl", "fr", "rl", "rr"]
const LUGS := 22
const SPOKES := 8
const GROOVE := 0.018  # m
const RINGS: Array[float] = [0.070, 0.105, 0.116, 0.172]  # m from the tread inwards, see dirt_wheel.gdshader

var parts := TruckParts.new()
var body := Node3D.new()

var _paint := ShaderMaterial.new()
var _accent := _material(Color(0.78, 0.76, 0.71), 0.4, 0.1)
var _frame := _coated(TruckParts.DARK, 0.45, 0.2)
var _plastic := _material(Color(0.028, 0.028, 0.03), 0.8, 0.0)
var _glass := _coated(Color(0.006, 0.008, 0.01), 0.05, 0.0)
var _rubber := _material(TruckParts.RUBBER, 0.88, 0.0)
var _metal := _material(Color(0.42, 0.42, 0.43), 0.38, 0.9)
var _spring := _coated(Color(0.62, 0.05, 0.03), 0.4, 0.1)


# `vehicle` is the content of the vehicle file, which gives the sizes.
static func build(vehicle: Dictionary) -> TruckParts:
	return new()._build(vehicle)


func _build(vehicle: Dictionary) -> TruckParts:
	var radius: float = vehicle["wheel"]["diameter_m"] / 2.0
	var width: float = vehicle["wheel"]["width_m"]
	var ground: float = -vehicle["center_of_mass_height_m"]
	var front: float = -vehicle["wheelbase_m"] * (1.0 - vehicle["front_weight_share"])
	var rear: float = front + vehicle["wheelbase_m"]
	var track: float = vehicle["width_m"] / 2.0 - width / 2.0
	parts.body = body
	parts.wheel = {"radius": radius, "width": width, "lugs": LUGS, "spokes": SPOKES, "groove": GROOVE, "rings": RINGS}
	_build_body(front, rear, ground + vehicle["clearance_m"], ground + radius, radius, vehicle["width_m"] / 2.0)
	for i in 4:
		var side := -1.0 if i % 2 == 0 else 1.0
		var blurred := []
		var wheel := _build_wheel(radius, width, side, blurred)
		wheel.name = "wheel_" + CORNERS[i]
		wheel.position = Vector3(side * track, ground + radius, front if i < 2 else rear)
		parts.wheels.append(wheel)
		parts.blurred.append(blurred)
		_build_links(CORNERS[i], side, wheel.position, track - width / 2.0)
	Rig.settle(parts.movers, parts.hubs())
	return parts


# The links end in points that only move up and down, as if they were ball joints.
func _build_links(corner: String, side: float, hub: Vector3, inside: float) -> void:
	var axle := hub.z
	var height := hub.y
	var joint := hub - Vector3(side * 0.24, 0, 0)
	var low := joint + Vector3(0, -0.13, 0)
	var high := joint + Vector3(0, 0.15, 0)
	var foot := joint + Vector3(-side * 0.03, -0.08, 0.13)
	_carrier("upright_" + corner, corner, low, high)
	_carrier("clamp_" + corner, corner, foot, foot + Vector3.UP)
	for z: float in [-0.3, 0.3]:
		var place := ("_ahead_" if z < 0 else "_behind_") + corner
		_link("arm_low" + place, &"arm", _rod(0.032, _frame), Vector3(side * 0.34, height - 0.06, axle + z), low, "upright_" + corner)
		_link("arm_high" + place, &"arm", _rod(0.024, _frame), Vector3(side * 0.42, height + 0.2, axle + z * 0.7), high, "upright_" + corner)
	_link("shaft_" + corner, &"arm", _rod(0.03, _metal), Vector3(side * 0.25, height + 0.02, axle), joint, "upright_" + corner)
	# Rod and tube are one unit long and stretched like the spring, so the rod always reaches the arm.
	var top := Vector3(side * (inside - 0.2), height + 0.68, axle + 0.13)
	_link("damper_rod_" + corner, &"spring", _rod(0.024, _metal), top, foot, "clamp_" + corner)
	_link("damper_tube_" + corner, &"spring", _tube(0.045, 0.5, _frame), top, foot, "clamp_" + corner)
	_link("spring_" + corner, &"spring", _coil(0.075, 0.011, 8), top, foot, "clamp_" + corner)


# Holds links and is not seen itself.
func _carrier(name: String, corner: String, low: Vector3, high: Vector3) -> void:
	var node := Node3D.new()
	node.name = name
	node.position = low
	body.add_child(node)
	parts.movers.append(Rig.Mover.new(node, &"upright", high, StringName("hub_" + corner), low))


func _link(name: String, kind: StringName, node: Node3D, from: Vector3, to: Vector3, holder: String) -> void:
	node.name = name
	_stretch(node, from, to)
	parts.movers.append(Rig.Mover.new(node, kind, to, StringName(holder), to))


# Links are unit long along Y.
func _stretch(node: Node3D, from: Vector3, to: Vector3) -> void:
	var along := to - from
	var y := along.normalized()
	var x := y.cross(Vector3.BACK).normalized()
	node.transform = Transform3D(Basis(x, along, x.cross(y)), from)


func _build_wheel(radius: float, width: float, side: float, blurred: Array) -> Node3D:
	var node := Node3D.new()
	var h := width / 2.0
	var carcass := radius - GROOVE
	# Pairs of x (outwards) and radius around the tyre and the rim.
	node.add_child(TruckParts.instance(TruckParts.revolved([[-h * 0.78, 0.235], [-h * 0.94, 0.27], [-h * 1.01, 0.32], [-h, carcass - 0.07], [-h * 0.94, carcass - 0.03],
			[-h * 0.80, carcass - 0.008], [0, carcass], [h * 0.80, carcass - 0.008], [h * 0.94, carcass - 0.03], [h, carcass - 0.07],
			[h * 1.01, 0.32], [h * 0.94, 0.27], [h * 0.78, 0.235]], 64), _rubber))
	var lugs := TruckParts.instance(_lugs(radius, width), _rubber)
	blurred.append(lugs)
	node.add_child(lugs)
	var out := side
	node.add_child(TruckParts.instance(TruckParts.revolved([[-h * 0.8, 0.2], [-h * 0.8, 0.245], [-h * 0.6, 0.225], [h * 0.6, 0.225], [h * 0.8, 0.245],
			[h * 0.8, 0.2]], 48), _frame))
	# The ring that clamps the tyre, with its bolts.
	node.add_child(TruckParts.instance(TruckParts.revolved([[out * h * 0.78, 0.203], [out * h * 0.86, 0.206], [out * h * 0.86, 0.244], [out * h * 0.78, 0.250]], 48), _accent))
	for i in 18:
		var bolt := _box(Vector3(0.012, 0.013, 0.013), _metal)
		bolt.position = Basis(Vector3.RIGHT, TAU * i / 18.0) * Vector3(out * h * 0.88, 0.225, 0)
		blurred.append(bolt)
		node.add_child(bolt)
	for i in SPOKES:
		var spoke := _box(Vector3(0.03, 0.17, 0.045), _frame)
		spoke.basis = Basis(Vector3.RIGHT, TAU * i / SPOKES) * Basis(Vector3.BACK, out * 0.18)
		spoke.position = Basis(Vector3.RIGHT, TAU * i / SPOKES) * Vector3(out * h * 0.42, 0.13, 0)
		blurred.append(spoke)
		node.add_child(spoke)
	node.add_child(TruckParts.instance(TruckParts.revolved([[out * h * 0.20, 0.0], [out * h * 0.20, 0.075], [out * h * 0.55, 0.070], [out * h * 0.66, 0.045],
			[out * h * 0.68, 0.0]], 24), _metal))
	node.add_child(TruckParts.instance(TruckParts.revolved([[-0.012 - out * h * 0.2, 0.0], [-0.012 - out * h * 0.2, 0.17], [0.012 - out * h * 0.2, 0.17],
			[0.012 - out * h * 0.2, 0.0]], 32), _metal))
	return node


func _build_body(front: float, rear: float, floor_y: float, axle_y: float, radius: float, half_width: float) -> void:
	var nose := front - 0.80
	var tail := rear + 0.62
	var arch := radius + 0.13
	var arch_y := axle_y + 0.12
	# Lines along the truck as pairs of z and value: half width, height of the shoulder, of the middle, of the lower edge.
	var wide := [[nose, 0.74], [nose + 0.12, 0.93], [front - 0.42, half_width - 0.02], [front, half_width + 0.04], [front + 0.42, half_width],
			[front + 0.85, half_width - 0.15], [rear - 0.85, half_width - 0.15], [rear - 0.45, half_width], [rear, half_width + 0.05],
			[rear + 0.35, half_width + 0.01], [tail, half_width - 0.12]]
	var shoulder := [[nose, 0.14], [nose + 0.10, 0.23], [front - 0.45, 0.44], [front, 0.62], [front + 0.45, 0.60], [front + 0.9, 0.55],
			[rear - 0.9, 0.56], [rear - 0.4, 0.62], [rear, 0.67], [tail, 0.58]]
	var middle := [[nose, 0.16], [nose + 0.10, 0.23], [front - 0.45, 0.36], [front, 0.46], [front + 0.6, 0.545], [rear - 0.8, 0.53],
			[rear - 0.55, 0.40], [tail, 0.40]]
	var lower := [[nose, -0.06], [front - arch, -0.06], [front + arch, floor_y], [rear - arch, floor_y], [rear + arch, 0.02], [tail, 0.12]]
	var under := [[nose, -0.04], [front - 0.35, floor_y + 0.04], [front, floor_y], [rear, floor_y], [tail, 0.05]]

	var stations := PackedFloat32Array([nose, nose + 0.04, nose + 0.10, tail])
	for axle: float in [front, rear]:
		for i in 25:
			stations.append(axle - cos(PI * i / 24.0) * arch)
		stations.append_array([axle - arch - 0.002, axle + arch + 0.002])
	var z := nose + 0.15
	while z < tail:
		if absf(z - front) > arch + 0.03 and absf(z - rear) > arch + 0.03:
			stations.append(z)
		z += 0.07
	stations.sort()

	const INNER := 0.60
	var skin: Array[PackedVector3Array] = []
	var liner: Array[PackedVector3Array] = []
	for at in stations:
		var w := _line(wide, at)
		var high := _line(shoulder, at)
		var low := _line(lower, at)
		var center := _line(middle, at)
		for axle: float in [front, rear]:
			var off := absf(at - axle)
			if off <= arch + 0.0001:
				low = maxf(low, arch_y + sqrt(maxf(arch * arch - off * off, 0)))
		var knots := PackedVector2Array([Vector2(w - 0.035, low), Vector2(w, lerpf(low, high, 0.4)), Vector2(w - 0.015, lerpf(low, high, 0.78)),
				Vector2(w - 0.10, high), Vector2(w * 0.70, lerpf(high, center, 0.55)), Vector2(w * 0.45, lerpf(high, center, 0.95)), Vector2(0, center)])
		var half := _smooth(knots, 4)
		var ring := PackedVector3Array()
		for p in half:
			ring.append(Vector3(p.x, p.y, at))
		for i in range(half.size() - 2, -1, -1):
			ring.append(Vector3(-half[i].x, half[i].y, at))
		skin.append(ring)
		var bottom := minf(_line(under, at), low - 0.001)
		var edge := w - 0.035
		# The roof of the arch stays under the skin where that dips towards the middle.
		var deep := low
		for i in half.size() - 1:
			if half[i + 1].x <= INNER and half[i].x > INNER:
				deep = minf(low, half[i + 1].y - 0.035)
		var inner := minf(INNER, edge)
		liner.append(PackedVector3Array([Vector3(-edge, low, at), Vector3(-inner, deep, at), Vector3(-inner, bottom, at),
				Vector3(inner, bottom, at), Vector3(inner, deep, at), Vector3(edge, low, at)]))
	_paint.shader = preload("res://shaders/paint.gdshader")
	_paint.set_shader_parameter("door", Vector3(front + 0.80, rear - 0.80, floor_y + 0.10))
	_paint.set_shader_parameter("number_at", (front + rear) / 2.0 + 0.06)
	body.add_child(TruckParts.instance(_loft(skin, false, true), _paint))
	body.add_child(TruckParts.instance(_loft(liner, false, false), _plastic))
	for last: int in [0, -1]:
		var outline := skin[last].duplicate()
		var below := liner[last]
		outline.append_array([below[1], below[2], below[3], below[4]])
		body.add_child(TruckParts.instance(_fan(outline, last == 0), _plastic if last == 0 else _paint))

	_build_cabin(front, rear)
	for side: float in [-1.0, 1.0]:
		_bar(Vector3(side * 0.64, floor_y + 0.03, front + arch - 0.05), Vector3(side * (half_width - 0.17), floor_y + 0.02, front + arch + 0.14), 0.035, _frame)
		_bar(Vector3(side * (half_width - 0.17), floor_y + 0.02, front + arch + 0.14), Vector3(side * (half_width - 0.17), floor_y + 0.02, rear - arch - 0.14), 0.042, _frame)
		_bar(Vector3(side * (half_width - 0.17), floor_y + 0.02, rear - arch - 0.14), Vector3(side * 0.64, floor_y + 0.03, rear - arch + 0.05), 0.035, _frame)
		_lamp(Vector3(side * 0.50, 0.055, nose + 0.01), Vector3(0.145, 0.055, 0.05), Color(1.0, 0.95, 0.85), 1.2)
		_lamp(Vector3(side * 0.80, 0.34, tail + 0.0), Vector3(0.055, 0.12, 0.03), Color(0.75, 0.015, 0.01), 0.7)
		_bar(Vector3(side * 0.42, floor_y + 0.10, front - 0.55), Vector3(side * 0.42, -0.02, nose - 0.10), 0.03, _frame)
		_bar(Vector3(side * 0.42, 0.10, tail - 0.05), Vector3(side * 0.42, 0.08, tail + 0.10), 0.03, _frame)
	_bar(Vector3(-0.66, -0.02, nose - 0.10), Vector3(0.66, -0.02, nose - 0.10), 0.04, _frame)
	_bar(Vector3(-0.42, 0.20, nose - 0.08), Vector3(0.42, 0.20, nose - 0.08), 0.025, _frame)
	for side: float in [-1.0, 1.0]:
		_bar(Vector3(side * 0.42, -0.02, nose - 0.10), Vector3(side * 0.42, 0.20, nose - 0.08), 0.025, _frame)
		_bar(Vector3(side * 0.66, -0.02, nose - 0.10), Vector3(side * 0.78, 0.02, nose + 0.08), 0.035, _frame)
	_bar(Vector3(-0.72, 0.08, tail + 0.10), Vector3(0.72, 0.08, tail + 0.10), 0.038, _frame)
	var skid := _box(Vector3(0.95, 0.012, 0.62), _metal)
	skid.position = Vector3(0, floor_y + 0.055, front - 0.52)
	skid.rotation.x = 0.30
	body.add_child(skid)
	var spare := _build_wheel(radius * 0.96, 0.28, 1.0, [])
	spare.basis = Basis(Vector3.RIGHT, -0.12) * Basis(Vector3.BACK, PI / 2)
	spare.position = Vector3(0, 0.58, rear + 0.05)
	body.add_child(spare)


func _build_cabin(front: float, rear: float) -> void:
	var from := front + 0.52
	var to := rear - 0.62
	var roof := from + 0.66
	var end := to - 0.32
	var top := 1.10
	# z, half width below, height below, half width above, height above
	_shell([[from, 0.80, 0.42, 0.77, 0.55], [from + 0.04, 0.81, 0.42, 0.76, 0.585], [roof - 0.03, 0.83, 0.42, 0.645, top - 0.045], [roof + 0.04, 0.83, 0.42, 0.63, top - 0.015],
			[end, 0.83, 0.42, 0.63, top - 0.005], [end + 0.05, 0.83, 0.42, 0.645, top - 0.045], [to, 0.80, 0.42, 0.74, 0.56]], _glass)
	_shell([[roof - 0.06, 0.660, top - 0.045, 0.60, top - 0.025], [roof, 0.672, top - 0.05, 0.625, top + 0.02], [(roof + end) / 2, 0.676, top - 0.05, 0.63, top + 0.04],
			[end, 0.672, top - 0.05, 0.625, top + 0.03], [end + 0.10, 0.660, top - 0.05, 0.60, top - 0.015]], _paint)
	var hoop := end + 0.10
	for side: float in [-1.0, 1.0]:
		_bar(Vector3(side * 0.80, 0.50, from - 0.03), Vector3(side * 0.655, top - 0.03, roof - 0.04), 0.030, _paint)
		_bar(Vector3(side * 0.838, 0.50, (from + to) / 2 + 0.10), Vector3(side * 0.665, top - 0.03, (from + to) / 2 + 0.10), 0.030, _paint)
		_bar(Vector3(side * 0.825, 0.50, to - 0.06), Vector3(side * 0.665, top - 0.03, end + 0.04), 0.036, _paint)
		_bar(Vector3(side * 0.65, top - 0.03, hoop), Vector3(side * 0.72, 0.50, rear + 0.50), 0.028, _frame)
		# Mirror.
		_bar(Vector3(side * 0.80, 0.60, from + 0.12), Vector3(side * 0.98, 0.68, from + 0.10), 0.012, _frame)
		_ball(Vector3(side * 1.01, 0.70, from + 0.10), Vector3(0.085, 0.055, 0.035), _plastic)
	_bar(Vector3(-0.65, top - 0.03, hoop), Vector3(0.65, top - 0.03, hoop), 0.028, _frame)
	_bar(Vector3(-0.50, top + 0.06, roof + 0.02), Vector3(0.50, top + 0.06, roof + 0.02), 0.016, _frame)
	for i in 4:
		var x := (i - 1.5) * 0.27
		_ball(Vector3(x, top + 0.075, roof + 0.03), Vector3(0.085, 0.085, 0.055), _plastic)
		_lamp(Vector3(x, top + 0.075, roof - 0.005), Vector3(0.072, 0.072, 0.03), Color(0.95, 0.95, 0.9), 0.25)


# The value of a line through pairs of z and value, without overshooting.
func _line(points: Array, at: float) -> float:
	for i in points.size() - 1:
		var a: Array = points[i]
		var b: Array = points[i + 1]
		if at <= b[0]:
			var before: float = points[maxi(i - 1, 0)][1]
			var after: float = points[mini(i + 2, points.size() - 1)][1]
			var value := cubic_interpolate(a[1], b[1], before, after, clampf((at - a[0]) / (b[0] - a[0]), 0, 1))
			return clampf(value, minf(a[1], b[1]), maxf(a[1], b[1]))
	return points[-1][1]


func _smooth(knots: PackedVector2Array, steps: int) -> PackedVector2Array:
	var out := PackedVector2Array()
	for i in knots.size() - 1:
		for k in steps:
			out.append(knots[i].cubic_interpolate(knots[i + 1], knots[maxi(i - 1, 0)], knots[mini(i + 2, knots.size() - 1)], float(k) / steps))
	out.append(knots[-1])
	return out


# Joins rows of points, the first of which lies ahead of the next.
func _loft(rows: Array[PackedVector3Array], closed: bool, smooth: bool) -> ArrayMesh:
	var tool := TruckParts.start(smooth)
	for i in rows.size() - 1:
		var count := rows[i].size()
		for k in (count if closed else count - 1):
			var n := (k + 1) % count
			TruckParts.quad(tool, rows[i][k], rows[i][n], rows[i + 1][n], rows[i + 1][k], true)
	return TruckParts.finish(tool)


func _fan(outline: PackedVector3Array, ahead: bool) -> ArrayMesh:
	var tool := TruckParts.start(false)
	var box := AABB(outline[0], Vector3.ZERO)
	for p in outline:
		box = box.expand(p)
	var center := box.get_center() - Vector3(0, 0.12 * box.size.y, 0)
	for i in outline.size():
		var a := outline[i]
		var b := outline[(i + 1) % outline.size()]
		if ahead:
			TruckParts.triangle(tool, center, a, b)
		else:
			TruckParts.triangle(tool, center, b, a)
	return TruckParts.finish(tool)


# A closed shell with rounded corners through cross-sections: z, half width below, y below, half width above, y above.
func _shell(sections: Array, material: Material) -> void:
	var rows: Array[PackedVector3Array] = []
	for s: Array in sections:
		var corner: float = minf(0.07, (s[4] - s[2]) * 0.45)
		var side := (Vector2(s[1], s[2]) - Vector2(s[3], s[4])).normalized() * corner
		var half := PackedVector2Array([Vector2(s[1], s[2]), Vector2(s[3], s[4]) + side])
		for i in range(1, 6):
			var t := i / 6.0
			half.append((Vector2(s[3], s[4]) + side).lerp(Vector2(s[3], s[4]), t).lerp(Vector2(s[3], s[4]).lerp(Vector2(s[3] - corner, s[4]), t), t))
		half.append_array([Vector2(s[3] - corner, s[4]), Vector2(s[3] * 0.4, s[4] + 0.008)])
		var row := PackedVector3Array()
		for p in half:
			row.append(Vector3(p.x, p.y, s[0]))
		for i in range(half.size() - 1, -1, -1):
			row.append(Vector3(-half[i].x, half[i].y, s[0]))
		rows.append(row)
	body.add_child(TruckParts.instance(_loft(rows, true, true), material))
	body.add_child(TruckParts.instance(_fan(rows[0], true), material))
	body.add_child(TruckParts.instance(_fan(rows[-1], false), material))


func _lugs(radius: float, width: float) -> ArrayMesh:
	var tool := TruckParts.start(false)
	var count := LUGS
	for i in count:
		for side: float in [-1.0, 1.0]:
			var turn := Basis(Vector3.RIGHT, TAU * (i + (0.25 if side > 0 else -0.25)) / count)
			var tilt := Basis(Vector3.UP, side * 0.4)
			_block(tool, turn * tilt, turn * Vector3(side * width * 0.27, radius - 0.012, 0), Vector3(width * 0.44, 0.034, 0.052))
			var shoulder := turn * Basis(Vector3.BACK, -side * 1.25)
			_block(tool, shoulder, turn * Vector3(side * width * 0.485, radius - 0.052, side * 0.028), Vector3(0.075, 0.022, 0.05))
	return TruckParts.finish(tool)


# Narrower on top, like a lug that has to let go of the mud.
func _block(tool: SurfaceTool, turn: Basis, center: Vector3, size: Vector3) -> void:
	var p: Array[Vector3] = []
	for i in 8:
		var corner := (Vector3(i & 1, (i >> 1) & 1, (i >> 2) & 1) - Vector3.ONE * 0.5) * size
		if corner.y > 0:
			corner *= Vector3(0.94, 1, 0.78)
		p.append(center + turn * corner)
	for face: Array in [[0, 2, 3, 1], [4, 5, 7, 6], [0, 1, 5, 4], [2, 6, 7, 3], [0, 4, 6, 2], [1, 3, 7, 5]]:
		TruckParts.quad(tool, p[face[0]], p[face[1]], p[face[2]], p[face[3]], true)


func _coil(radius: float, wire: float, turns: int) -> MeshInstance3D:
	var tool := TruckParts.start(true)
	var steps := turns * 14
	for i in steps:
		var ring := [[], []]
		for end in 2:
			var share := float(i + end) / steps
			var out := Vector3(cos(share * TAU * turns), 0, sin(share * TAU * turns))
			for k in 6:
				var angle := TAU * k / 6.0
				# Flat rings, because the length of the part is stretched to that of the damper.
				ring[end].append(out * (radius + wire * cos(angle)) + Vector3.UP * (0.12 + 0.6 * share + wire * 1.6 * sin(angle)))
		for k in 6:
			TruckParts.quad(tool, ring[0][k], ring[0][(k + 1) % 6], ring[1][(k + 1) % 6], ring[1][k], true)
	var node := TruckParts.instance(TruckParts.finish(tool), _spring)
	body.add_child(node)
	return node


func _rod(radius: float, material: Material) -> MeshInstance3D:
	return _tube(radius, 1.0, material)


# From the origin up to `share` of the unit length.
func _tube(radius: float, share: float, material: Material) -> MeshInstance3D:
	var tool := TruckParts.start(true)
	for i in 12:
		var a := Vector3(cos(TAU * i / 12.0), 0, sin(TAU * i / 12.0)) * radius
		var b := Vector3(cos(TAU * (i + 1) / 12.0), 0, sin(TAU * (i + 1) / 12.0)) * radius
		var up := Vector3.UP * share
		TruckParts.quad(tool, a, b, b + up, a + up, true)
		TruckParts.triangle(tool, up, a + up, b + up)
		TruckParts.triangle(tool, Vector3.ZERO, b, a)
	var node := TruckParts.instance(TruckParts.finish(tool), material)
	body.add_child(node)
	return node


func _bar(from: Vector3, to: Vector3, radius: float, material: Material) -> void:
	_stretch(_rod(radius, material), from, to)


func _ball(at: Vector3, radii: Vector3, material: Material) -> void:
	var mesh := SphereMesh.new()
	mesh.radius = 1.0
	mesh.height = 2.0
	mesh.radial_segments = 24
	mesh.rings = 10
	var node := TruckParts.instance(mesh, material)
	node.transform = Transform3D(Basis.from_scale(radii), at)
	node.add_to_group(Dirt.THIN)
	body.add_child(node)


func _lamp(at: Vector3, radii: Vector3, color: Color, energy: float) -> void:
	_ball(at, radii, _glow(color, energy))


func _box(size: Vector3, material: Material) -> MeshInstance3D:
	var mesh := BoxMesh.new()
	mesh.size = size
	return TruckParts.instance(mesh, material)


func _material(color: Color, roughness: float, metallic: float) -> StandardMaterial3D:
	var material := StandardMaterial3D.new()
	material.albedo_color = color
	material.roughness = roughness
	material.metallic = metallic
	return material


func _coated(color: Color, roughness: float, metallic: float) -> StandardMaterial3D:
	var material := _material(color, roughness, metallic)
	material.clearcoat_enabled = true
	material.clearcoat = 0.6
	material.clearcoat_roughness = 0.1
	return material


func _glow(color: Color, energy: float) -> StandardMaterial3D:
	var material := _material(color, 0.3, 0.0)
	material.emission_enabled = true
	material.emission = color
	material.emission_energy_multiplier = energy
	return material
