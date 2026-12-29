# Placeholder truck of separate parts: body, wheels, arms, dampers. Every part is placed from the latest frame.
extends Node3D

const Dirt := preload("res://scripts/dirt.gd")
const Spray := preload("res://scripts/spray.gd")
const BLUR := preload("res://shaders/wheel_blur.gdshader")
# Parts of a wheel in this group cannot be told apart when it spins fast.
const BLURRED := "blurred_part"
const EXPOSURE := 1.0 / 60  # s
const BLUR_FROM := 0.25     # rad turned in one exposure
const BLUR_FULL := 0.55
const LUGS := 22
const FOLLOWED := 0.25      # of the distance of two lugs, the most the eye follows from picture to picture
const SPOKES := 8
const MOST_RUBBLE := 2000

var host: DtHost
var body: Node3D
var wheels: Array[Node3D] = []
var links: Array[Array] = []  # per wheel: node, end on the body, end on the hub (both in the axes of the body)
var dirt := Dirt.new()
var spray := Spray.new()
var rubble: DtRubble
var turned := PackedFloat32Array([0, 0, 0, 0])  # rad per wheel in one exposure

var _angles := PackedFloat32Array([0, 0, 0, 0])
var _turns := PackedFloat32Array([0, 0, 0, 0])   # rad, of the wheels as they are drawn
var _ahead := PackedFloat32Array([0, 0, 0, 0])   # rad, see _follow_lugs
var _shown := -1.0
var _sharp: Array[Array] = []    # per wheel: the parts that blur
var _smeared: Array[Array] = []  # per wheel: what is drawn in their place

# Whether neighbouring triangles share their normals in what is built next.
var _round := false

var _paint := ShaderMaterial.new()
var _accent := _material(Color(0.78, 0.76, 0.71), 0.4, 0.1)
var _frame := _coated(Color(0.03, 0.032, 0.036), 0.45, 0.2)
var _plastic := _material(Color(0.028, 0.028, 0.03), 0.8, 0.0)
var _glass := _coated(Color(0.006, 0.008, 0.01), 0.05, 0.0)
var _rubber := _material(Color(0.027, 0.026, 0.026), 0.88, 0.0)
var _metal := _material(Color(0.42, 0.42, 0.43), 0.38, 0.9)
var _spring := _coated(Color(0.62, 0.05, 0.03), 0.4, 0.1)


func _exit_tree() -> void:
	# The game may end before the truck is built.
	for part: Node in [dirt, spray]:
		if part.get_parent() == null:
			part.free()


# `vehicle` is the content of the vehicle file, which gives the sizes. The origin of the body is the centre of mass.
func build(source: DtHost, vehicle: Dictionary) -> void:
	host = source
	var wheel: Dictionary = vehicle["wheel"]
	var radius: float = wheel["diameter_m"] / 2.0
	var width: float = wheel["width_m"]
	var ground: float = -vehicle["center_of_mass_height_m"]
	var front: float = -vehicle["wheelbase_m"] * (1.0 - vehicle["front_weight_share"])
	var rear: float = front + vehicle["wheelbase_m"]
	var track: float = vehicle["width_m"] / 2.0 - width / 2.0
	body = Node3D.new()
	add_child(body)
	_build_body(front, rear, ground + vehicle["clearance_m"], ground + radius, radius, vehicle["width_m"] / 2.0)
	for i in 4:
		var side := -1.0 if i % 2 == 0 else 1.0
		var node := _build_wheel(radius, width, side)
		add_child(node)
		wheels.append(node)
		links.append(_build_links(side, track - width / 2.0, front if i < 2 else rear, ground + radius))
	add_child(dirt)
	dirt.cover(host, body, wheels, radius, width)
	for i in 4:
		_sharp.append(wheels[i].get_children().filter(func(part: Node) -> bool: return part.is_in_group(BLURRED)))
		_smeared.append(_build_blur(radius, width, -1.0 if i % 2 == 0 else 1.0))
		for part: MeshInstance3D in _smeared[i]:
			wheels[i].add_child(part)
	add_child(spray)
	spray.setup(host, dirt.dirt, dirt.noise)
	for sun: DirectionalLight3D in get_parent().find_children("*", "DirectionalLight3D", true, false):
		spray.light(sun)
	for clods: DtClods in get_parent().find_children("*", "DtClods", true, false):
		clods.set_dirt(dirt.dirt)
		_add_rubble(clods.multimesh.mesh.surface_get_material(0).duplicate())
	host.frame_updated.connect(_update)
	_update()


func _add_rubble(material: ShaderMaterial) -> void:
	material.set_shader_parameter("flying", false)
	var ball := SphereMesh.new()
	ball.radius = 1.0
	ball.height = 2.0
	ball.radial_segments = 10
	ball.rings = 5
	ball.material = material
	rubble = DtRubble.new()
	rubble.multimesh = MultiMesh.new()
	rubble.multimesh.transform_format = MultiMesh.TRANSFORM_3D
	rubble.multimesh.use_colors = true
	rubble.multimesh.use_custom_data = true
	rubble.multimesh.mesh = ball
	rubble.multimesh.instance_count = MOST_RUBBLE
	rubble.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
	add_child(rubble)


func _update() -> void:
	body.transform = host.get_body()
	var to_body := body.transform.affine_inverse()
	for i in 4:
		var wheel := host.get_wheel(i)
		wheels[i].transform = wheel
		var hub := to_body * wheel.origin
		for link: Array in links[i]:
			_stretch(link[0], link[1], hub + link[2])
	_blur_wheels()
	dirt.update(turned)
	spray.update()
	if rubble:
		rubble.update(host)


# A picture shows a moment. The eye expects what turns by many degrees meanwhile to be smeared, and without that the
# spokes seem to stand still or to turn backwards.
func _blur_wheels() -> void:
	var now := host.get_time()
	var passed := now - _shown
	_shown = now
	for i in 4:
		var angle: float = host.get_wheel_state(i)["spin_angle"]
		if passed > 0:
			turned[i] = absf(angle_difference(_angles[i], angle)) / passed * EXPOSURE if passed < 0.05 else 0.0
			_angles[i] = angle
			_follow_lugs(i)
		for part: MeshInstance3D in _sharp[i]:
			part.visible = turned[i] < BLUR_FULL
		for part: MeshInstance3D in _smeared[i]:
			part.visible = turned[i] > BLUR_FROM
			var material := part.material_override as ShaderMaterial
			material.set_shader_parameter("turned", turned[i])
			material.set_shader_parameter("shown", smoothstep(BLUR_FROM, BLUR_FULL, turned[i]))
			material.set_shader_parameter("ahead", _ahead[i])
			material.set_shader_parameter("dirt", dirt.dirt.get_wheel_dirt(i))


# Lugs that move by more than half their distance from picture to picture seem to run backwards or to jump. What is left
# of them on a smeared wheel turns the right way, only slower.
func _follow_lugs(i: int) -> void:
	var up := (body.transform.basis.inverse() * wheels[i].transform.basis).y
	var turn := atan2(up.z, up.y)
	var moved := angle_difference(_turns[i], turn)
	_turns[i] = turn
	var most := FOLLOWED * TAU / LUGS
	_ahead[i] = fposmod(_ahead[i] + moved - clampf(moved, -most, most), TAU / LUGS)


# Links are unit long along Y.
func _stretch(node: Node3D, from: Vector3, to: Vector3) -> void:
	var along := to - from
	var y := along.normalized()
	var x := y.cross(Vector3.BACK).normalized()
	node.transform = Transform3D(Basis(x, along, x.cross(y)), from)


func _build_links(side: float, inside: float, axle: float, height: float) -> Array:
	var out := []
	var hub := -side * 0.24
	for z: float in [-0.3, 0.3]:
		out.append([_rod(0.032, _frame), Vector3(side * 0.34, height - 0.06, axle + z), Vector3(hub, -0.13, 0)])
		out.append([_rod(0.024, _frame), Vector3(side * 0.42, height + 0.2, axle + z * 0.7), Vector3(hub, 0.15, 0)])
	out.append([_rod(0.03, _metal), Vector3(side * 0.25, height + 0.02, axle), Vector3(hub, 0, 0)])
	# The rod slides in the tube: the tube hangs on the body with a fixed length, the rod reaches down to the arm.
	var top := Vector3(side * (inside - 0.2), height + 0.68, axle + 0.13)
	out.append([_rod(0.024, _metal), top, Vector3(hub - side * 0.03, -0.08, 0.13)])
	out.append([_tube(0.045, 0.5, _frame), top, Vector3(hub - side * 0.03, -0.08, 0.13)])
	out.append([_coil(0.075, 0.011, 8), top, Vector3(hub - side * 0.03, -0.08, 0.13)])
	for link: Array in out:
		link[0].add_to_group(Dirt.MOVING)
	return out


# The spokes as a cone and the lugs as a ring, see wheel_blur.gdshader.
func _build_blur(radius: float, width: float, side: float) -> Array:
	var h := width / 2.0
	var lean := tan(0.18)
	var spokes := _revolved([[side * (h * 0.42 + 0.085 * lean), 0.045], [side * (h * 0.42 - 0.085 * lean), 0.215]], 48)
	var top := radius + 0.004
	var tread := _revolved([[-h * 0.99, radius - 0.10], [-h, radius - 0.045], [-h * 0.95, radius - 0.012], [-h * 0.84, top], [h * 0.84, top],
			[h * 0.95, radius - 0.012], [h, radius - 0.045], [h * 0.99, radius - 0.10]], 96)
	var out := []
	for solid: bool in [false, true]:
		var material := ShaderMaterial.new()
		material.shader = BLUR
		material.render_priority = 1
		material.set_shader_parameter("noise_map", dirt.noise)
		material.set_shader_parameter("solid", solid)
		material.set_shader_parameter("count", float(LUGS if solid else SPOKES))
		material.set_shader_parameter("thick", 0.052 if solid else 0.045)
		material.set_shader_parameter("color", (_rubber if solid else _frame).albedo_color)
		var part := _mesh(tread if solid else spokes, material)
		part.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
		out.append(part)
	return out


func _build_wheel(radius: float, width: float, side: float) -> Node3D:
	var node := Node3D.new()
	var h := width / 2.0
	var carcass := radius - 0.018
	# Pairs of x (outwards) and radius around the tyre and the rim.
	node.add_child(_mesh(_revolved([[-h * 0.78, 0.235], [-h * 0.94, 0.27], [-h * 1.01, 0.32], [-h, carcass - 0.07], [-h * 0.94, carcass - 0.03],
			[-h * 0.80, carcass - 0.008], [0, carcass], [h * 0.80, carcass - 0.008], [h * 0.94, carcass - 0.03], [h, carcass - 0.07],
			[h * 1.01, 0.32], [h * 0.94, 0.27], [h * 0.78, 0.235]], 64), _rubber))
	var lugs := _mesh(_lugs(radius, width), _rubber)
	lugs.add_to_group(BLURRED)
	node.add_child(lugs)
	var out := side
	node.add_child(_mesh(_revolved([[-h * 0.8, 0.2], [-h * 0.8, 0.245], [-h * 0.6, 0.225], [h * 0.6, 0.225], [h * 0.8, 0.245],
			[h * 0.8, 0.2]], 48), _frame))
	# The ring that clamps the tyre, with its bolts.
	node.add_child(_mesh(_revolved([[out * h * 0.78, 0.203], [out * h * 0.86, 0.206], [out * h * 0.86, 0.244], [out * h * 0.78, 0.250]], 48), _accent))
	for i in 18:
		var bolt := _box(Vector3(0.012, 0.013, 0.013), _metal)
		bolt.position = Basis(Vector3.RIGHT, TAU * i / 18.0) * Vector3(out * h * 0.88, 0.225, 0)
		bolt.add_to_group(BLURRED)
		node.add_child(bolt)
	for i in SPOKES:
		var spoke := _box(Vector3(0.03, 0.17, 0.045), _frame)
		spoke.basis = Basis(Vector3.RIGHT, TAU * i / SPOKES) * Basis(Vector3.BACK, out * 0.18)
		spoke.position = Basis(Vector3.RIGHT, TAU * i / SPOKES) * Vector3(out * h * 0.42, 0.13, 0)
		spoke.add_to_group(BLURRED)
		node.add_child(spoke)
	node.add_child(_mesh(_revolved([[out * h * 0.20, 0.0], [out * h * 0.20, 0.075], [out * h * 0.55, 0.070], [out * h * 0.66, 0.045],
			[out * h * 0.68, 0.0]], 24), _metal))
	node.add_child(_mesh(_revolved([[-0.012 - out * h * 0.2, 0.0], [-0.012 - out * h * 0.2, 0.17], [0.012 - out * h * 0.2, 0.17],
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
	body.add_child(_mesh(_loft(skin, false, true), _paint))
	_round = false
	body.add_child(_mesh(_loft(liner, false, false), _plastic))
	for last: int in [0, -1]:
		var outline := skin[last].duplicate()
		var below := liner[last]
		outline.append_array([below[1], below[2], below[3], below[4]])
		body.add_child(_mesh(_fan(outline, last == 0), _plastic if last == 0 else _paint))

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
	var spare := _build_wheel(radius * 0.96, 0.28, 1.0)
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
	_round = smooth
	var tool := SurfaceTool.new()
	tool.begin(Mesh.PRIMITIVE_TRIANGLES)
	for i in rows.size() - 1:
		var count := rows[i].size()
		for k in (count if closed else count - 1):
			var n := (k + 1) % count
			_quad(tool, rows[i][k], rows[i][n], rows[i + 1][n], rows[i + 1][k], true)
	_round = false
	tool.generate_normals()
	return tool.commit()


func _fan(outline: PackedVector3Array, ahead: bool) -> ArrayMesh:
	var tool := SurfaceTool.new()
	tool.begin(Mesh.PRIMITIVE_TRIANGLES)
	var box := AABB(outline[0], Vector3.ZERO)
	for p in outline:
		box = box.expand(p)
	var center := box.get_center() - Vector3(0, 0.12 * box.size.y, 0)
	for i in outline.size():
		var a := outline[i]
		var b := outline[(i + 1) % outline.size()]
		if ahead:
			_triangle(tool, center, a, b)
		else:
			_triangle(tool, center, b, a)
	tool.generate_normals()
	return tool.commit()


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
	body.add_child(_mesh(_loft(rows, true, true), material))
	body.add_child(_mesh(_fan(rows[0], true), material))
	body.add_child(_mesh(_fan(rows[-1], false), material))


func _lugs(radius: float, width: float) -> ArrayMesh:
	var tool := SurfaceTool.new()
	tool.begin(Mesh.PRIMITIVE_TRIANGLES)
	var count := LUGS
	for i in count:
		for side: float in [-1.0, 1.0]:
			var turn := Basis(Vector3.RIGHT, TAU * (i + (0.25 if side > 0 else -0.25)) / count)
			var tilt := Basis(Vector3.UP, side * 0.4)
			_block(tool, turn * tilt, turn * Vector3(side * width * 0.27, radius - 0.012, 0), Vector3(width * 0.44, 0.034, 0.052))
			var shoulder := turn * Basis(Vector3.BACK, -side * 1.25)
			_block(tool, shoulder, turn * Vector3(side * width * 0.485, radius - 0.052, side * 0.028), Vector3(0.075, 0.022, 0.05))
	tool.generate_normals()
	return tool.commit()


# Narrower on top, like a lug that has to let go of the mud.
func _block(tool: SurfaceTool, turn: Basis, center: Vector3, size: Vector3) -> void:
	var p: Array[Vector3] = []
	for i in 8:
		var corner := (Vector3(i & 1, (i >> 1) & 1, (i >> 2) & 1) - Vector3.ONE * 0.5) * size
		if corner.y > 0:
			corner *= Vector3(0.94, 1, 0.78)
		p.append(center + turn * corner)
	for face: Array in [[0, 2, 3, 1], [4, 5, 7, 6], [0, 1, 5, 4], [2, 6, 7, 3], [0, 4, 6, 2], [1, 3, 7, 5]]:
		_quad(tool, p[face[0]], p[face[1]], p[face[2]], p[face[3]], true)


func _revolved(profile: Array, segments: int) -> ArrayMesh:
	# The profile has to run towards +x to have its outside out.
	if profile[-1][0] < profile[0][0]:
		profile.reverse()
	_round = true
	var tool := SurfaceTool.new()
	tool.begin(Mesh.PRIMITIVE_TRIANGLES)
	for i in segments:
		var a := Basis(Vector3.RIGHT, TAU * i / segments)
		var b := Basis(Vector3.RIGHT, TAU * (i + 1) / segments)
		for k in profile.size() - 1:
			var p := Vector3(profile[k][0], profile[k][1], 0)
			var q := Vector3(profile[k + 1][0], profile[k + 1][1], 0)
			_quad(tool, a * p, a * q, b * q, b * p, false)
	_round = false
	tool.generate_normals()
	return tool.commit()


func _coil(radius: float, wire: float, turns: int) -> MeshInstance3D:
	_round = true
	var tool := SurfaceTool.new()
	tool.begin(Mesh.PRIMITIVE_TRIANGLES)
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
			_quad(tool, ring[0][k], ring[0][(k + 1) % 6], ring[1][(k + 1) % 6], ring[1][k], true)
	_round = false
	tool.generate_normals()
	var node := _mesh(tool.commit(), _spring)
	body.add_child(node)
	return node


func _rod(radius: float, material: Material) -> MeshInstance3D:
	return _tube(radius, 1.0, material)


# From the origin up to `share` of the unit length.
func _tube(radius: float, share: float, material: Material) -> MeshInstance3D:
	_round = true
	var tool := SurfaceTool.new()
	tool.begin(Mesh.PRIMITIVE_TRIANGLES)
	for i in 12:
		var a := Vector3(cos(TAU * i / 12.0), 0, sin(TAU * i / 12.0)) * radius
		var b := Vector3(cos(TAU * (i + 1) / 12.0), 0, sin(TAU * (i + 1) / 12.0)) * radius
		var up := Vector3.UP * share
		_quad(tool, a, b, b + up, a + up, true)
		_triangle(tool, up, a + up, b + up)
		_triangle(tool, Vector3.ZERO, b, a)
	_round = false
	tool.generate_normals()
	var node := _mesh(tool.commit(), material)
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
	var node := _mesh(mesh, material)
	node.transform = Transform3D(Basis.from_scale(radii), at)
	node.add_to_group(Dirt.THIN)
	body.add_child(node)


func _lamp(at: Vector3, radii: Vector3, color: Color, energy: float) -> void:
	_ball(at, radii, _glow(color, energy))


func _box(size: Vector3, material: Material) -> MeshInstance3D:
	var mesh := BoxMesh.new()
	mesh.size = size
	return _mesh(mesh, material)


func _mesh(mesh: Mesh, material: Material) -> MeshInstance3D:
	var node := MeshInstance3D.new()
	node.mesh = mesh
	node.material_override = material
	return node


func _quad(tool: SurfaceTool, a: Vector3, b: Vector3, c: Vector3, d: Vector3, flip: bool) -> void:
	if flip:
		_triangle(tool, a, c, b)
		_triangle(tool, a, d, c)
	else:
		_triangle(tool, a, b, c)
		_triangle(tool, a, c, d)


func _triangle(tool: SurfaceTool, a: Vector3, b: Vector3, c: Vector3) -> void:
	for p: Vector3 in [a, b, c]:
		tool.set_smooth_group(0 if _round else 0xffffffff)
		tool.add_vertex(p)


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
