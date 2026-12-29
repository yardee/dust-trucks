# Placeholder truck of separate parts: body, wheels, arms, dampers. Every part is placed from the latest frame.
extends Node3D

const PAINT := Color(0.72, 0.16, 0.07)
const ACCENT := Color(0.85, 0.83, 0.78)

var host: DtHost
var body: Node3D
var wheels: Array[Node3D] = []
var links: Array[Array] = []  # per wheel: node, end on the body, end on the hub (both in the axes of the body)

# Whether neighbouring triangles share their normals in what is built next.
var _round := false

var _paint := _material(PAINT, 0.35, 0.1)
var _accent := _material(ACCENT, 0.4, 0.1)
var _frame := _material(Color(0.045, 0.045, 0.05), 0.6, 0.3)
var _glass := _material(Color(0.02, 0.025, 0.03), 0.08, 0.4)
var _rubber := _material(Color(0.035, 0.034, 0.033), 0.9, 0.0)
var _metal := _material(Color(0.42, 0.42, 0.43), 0.35, 0.9)
var _spring := _material(Color(0.75, 0.55, 0.05), 0.45, 0.2)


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
	_build_body(front, rear, ground + vehicle["clearance_m"], ground + radius, radius)
	for i in 4:
		var side := -1.0 if i % 2 == 0 else 1.0
		var node := _build_wheel(radius, width, side)
		add_child(node)
		wheels.append(node)
		links.append(_build_links(side, track - width / 2.0, front if i < 2 else rear, ground + radius))
	host.frame_updated.connect(_update)
	_update()


func _update() -> void:
	body.transform = host.get_body()
	var to_body := body.transform.affine_inverse()
	for i in 4:
		var wheel := host.get_wheel(i)
		wheels[i].transform = wheel
		var hub := to_body * wheel.origin
		for link: Array in links[i]:
			_stretch(link[0], link[1], hub + link[2])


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
	var top := Vector3(side * (inside - 0.2), height + 0.78, axle + 0.13)
	out.append([_rod(0.024, _metal), top, Vector3(hub - side * 0.03, -0.08, 0.13)])
	out.append([_tube(0.045, 0.5, _frame), top, Vector3(hub - side * 0.03, -0.08, 0.13)])
	out.append([_coil(0.075, 0.011, 8), top, Vector3(hub - side * 0.03, -0.08, 0.13)])
	return out


func _build_wheel(radius: float, width: float, side: float) -> Node3D:
	var node := Node3D.new()
	var h := width / 2.0
	var carcass := radius - 0.018
	# Pairs of x (outwards) and radius around the tyre and the rim.
	node.add_child(_mesh(_revolved([[-h * 0.78, 0.235], [-h * 0.98, 0.30], [-h, carcass - 0.08], [-h * 0.84, carcass - 0.012],
			[0, carcass], [h * 0.84, carcass - 0.012], [h, carcass - 0.08], [h * 0.98, 0.30], [h * 0.78, 0.235]], 48), _rubber))
	node.add_child(_mesh(_lugs(radius, width), _rubber))
	var out := side
	node.add_child(_mesh(_revolved([[-h * 0.8, 0.2], [-h * 0.8, 0.245], [-h * 0.6, 0.225], [h * 0.6, 0.225], [h * 0.8, 0.245],
			[h * 0.8, 0.2]], 40), _accent))
	for i in 6:
		var spoke := _box(Vector3(0.035, 0.19, 0.06), _accent)
		spoke.basis = Basis(Vector3.RIGHT, TAU * i / 6.0)
		spoke.position = spoke.basis.y * 0.125 + Vector3(out * h * 0.45, 0, 0)
		node.add_child(spoke)
	var hub := _box(Vector3(0.1, 0.1, 0.1), _metal)
	hub.position.x = out * h * 0.4
	node.add_child(hub)
	var disc := _mesh(_revolved([[-0.012, 0.0], [-0.012, 0.17], [0.012, 0.17], [0.012, 0.0]], 32), _metal)
	disc.position.x = -out * h * 0.2
	node.add_child(disc)
	return node


func _build_body(front: float, rear: float, floor_y: float, axle_y: float, radius: float) -> void:
	# z, half width below, y below, half width above, y above
	_hull([[front - 0.72, 0.55, floor_y + 0.22, 0.55, 0.22], [front - 0.62, 0.68, floor_y + 0.12, 0.66, 0.33],
			[front, 0.70, floor_y + 0.10, 0.70, 0.47], [front + 0.62, 0.80, floor_y + 0.06, 0.76, 0.55]], _paint)
	_hull([[front + 0.62, 0.86, floor_y, 0.80, 0.55], [front + 0.9, 0.93, floor_y, 0.82, 0.57], [rear - 0.72, 0.93, floor_y, 0.82, 0.57],
			[rear - 0.6, 0.74, floor_y, 0.76, 0.57]], _paint)
	_hull([[rear - 0.6, 0.70, floor_y + 0.12, 0.74, 0.50], [rear, 0.70, floor_y + 0.18, 0.74, 0.50],
			[rear + 0.55, 0.62, floor_y + 0.30, 0.72, 0.47]], _paint)
	var cabin_front := front + 0.66
	_hull([[cabin_front, 0.74, 0.52, 0.73, 0.56], [cabin_front + 0.58, 0.79, 0.52, 0.62, 1.06], [rear - 1.05, 0.79, 0.52, 0.62, 1.09],
			[rear - 0.62, 0.76, 0.52, 0.66, 0.60]], _glass)
	_hull([[cabin_front + 0.53, 0.60, 1.04, 0.56, 1.09], [cabin_front + 0.75, 0.66, 1.06, 0.60, 1.14], [rear - 1.1, 0.66, 1.08, 0.60, 1.15],
			[rear - 0.96, 0.64, 1.05, 0.58, 1.10]], _paint)
	for side: float in [-1.0, 1.0]:
		_bar(Vector3(side * 0.745, 0.55, cabin_front + 0.02), Vector3(side * 0.625, 1.08, cabin_front + 0.60), 0.035, _paint)
		_bar(Vector3(side * 0.80, 0.54, rear - 1.35), Vector3(side * 0.63, 1.09, rear - 1.35), 0.04, _paint)
		_bar(Vector3(side * 0.63, 1.09, rear - 1.06), Vector3(side * 0.70, 0.52, rear + 0.35), 0.03, _frame)
		_bar(Vector3(side * 0.60, floor_y + 0.02, front - 0.2), Vector3(side * 0.90, floor_y + 0.02, front + 0.8), 0.035, _frame)
		_bar(Vector3(side * 0.93, floor_y + 0.03, front + 0.8), Vector3(side * 0.93, floor_y + 0.03, rear - 0.7), 0.045, _frame)
		var stripe := _box(Vector3(0.012, 0.13, rear - front - 1.75), _accent)
		stripe.position = Vector3(side * 0.905, 0.24, (front + rear) / 2.0 + 0.05)
		stripe.rotation.z = side * 0.12
		body.add_child(stripe)
		for axle: float in [front, rear]:
			_fender(side, axle, axle_y + 0.13, radius + 0.13)
		var lamp := _box(Vector3(0.24, 0.09, 0.05), _glow(Color(1.0, 0.95, 0.85), 1.5))
		lamp.position = Vector3(side * 0.42, 0.16, front - 0.71)
		body.add_child(lamp)
		var tail := _box(Vector3(0.10, 0.14, 0.04), _glow(Color(0.9, 0.03, 0.02), 0.9))
		tail.position = Vector3(side * 0.58, 0.32, rear + 0.56)
		body.add_child(tail)
	_bar(Vector3(-0.63, 1.09, rear - 1.06), Vector3(0.63, 1.09, rear - 1.06), 0.03, _frame)
	_bar(Vector3(-0.62, floor_y + 0.2, front - 0.8), Vector3(0.62, floor_y + 0.2, front - 0.8), 0.045, _frame)
	_bar(Vector3(-0.60, floor_y + 0.32, rear + 0.62), Vector3(0.60, floor_y + 0.32, rear + 0.62), 0.04, _frame)
	var grille := _box(Vector3(0.62, 0.13, 0.04), _frame)
	grille.position = Vector3(0, 0.13, front - 0.71)
	body.add_child(grille)
	var skid := _box(Vector3(1.05, 0.03, rear - front + 0.6), _metal)
	skid.position = Vector3(0, floor_y + 0.015, (front + rear) / 2.0)
	body.add_child(skid)
	var spare := _build_wheel(radius * 0.96, 0.28, 1.0)
	spare.basis = Basis(Vector3.BACK, PI / 2)
	spare.position = Vector3(0, 0.60, rear - 0.08)
	body.add_child(spare)


# A wheel arch: part of a ring that reaches out from the body.
func _fender(side: float, axle: float, center_y: float, radius: float) -> void:
	var inner := side * 0.66
	var outer := side * 1.16
	var points: Array[PackedVector3Array] = []
	for i in 17:
		var angle := lerpf(deg_to_rad(12), deg_to_rad(168), i / 16.0)
		var at := Vector3(0, center_y + sin(angle) * radius, axle - cos(angle) * radius)
		var up := Vector3(0, sin(angle), -cos(angle)) * 0.035
		var lip := Vector3(0, -sin(angle), cos(angle)) * 0.05
		points.append(PackedVector3Array([at + Vector3(inner, 0, 0), at + up + Vector3(inner, 0, 0),
				at + up + Vector3(outer - side * 0.05, 0, 0), at + lip + Vector3(outer, 0, 0)]))
	var tool := SurfaceTool.new()
	tool.begin(Mesh.PRIMITIVE_TRIANGLES)
	for i in 16:
		for k in 4:
			var n := (k + 1) % 4
			_quad(tool, points[i][k], points[i + 1][k], points[i + 1][n], points[i][n], side > 0)
	for i: int in [0, 16]:
		_quad(tool, points[i][0], points[i][1], points[i][2], points[i][3], (i == 0) == (side > 0))
	tool.generate_normals()
	body.add_child(_mesh(tool.commit(), _paint))


# Joins cross-sections along z into a closed shell.
func _hull(sections: Array, material: Material) -> void:
	var tool := SurfaceTool.new()
	tool.begin(Mesh.PRIMITIVE_TRIANGLES)
	var rings: Array[PackedVector3Array] = []
	for s: Array in sections:
		var bevel: float = minf(0.06, (s[4] - s[2]) * 0.3)
		rings.append(PackedVector3Array([Vector3(-s[1], s[2], s[0]), Vector3(-s[3], s[4] - bevel, s[0]),
				Vector3(-s[3] + bevel, s[4], s[0]), Vector3(s[3] - bevel, s[4], s[0]), Vector3(s[3], s[4] - bevel, s[0]),
				Vector3(s[1], s[2], s[0])]))
	for i in rings.size() - 1:
		for k in 6:
			var n := (k + 1) % 6
			_quad(tool, rings[i][k], rings[i][n], rings[i + 1][n], rings[i + 1][k], false)
	for k in range(1, 5):
		_triangle(tool, rings[0][0], rings[0][k + 1], rings[0][k])
		_triangle(tool, rings[-1][0], rings[-1][k], rings[-1][k + 1])
	tool.generate_normals()
	body.add_child(_mesh(tool.commit(), material))


func _lugs(radius: float, width: float) -> ArrayMesh:
	var tool := SurfaceTool.new()
	tool.begin(Mesh.PRIMITIVE_TRIANGLES)
	var count := 22
	for i in count:
		for side: float in [-1.0, 1.0]:
			var turn := Basis(Vector3.RIGHT, TAU * (i + (0.25 if side > 0 else -0.25)) / count)
			var tilt := Basis(Vector3.UP, side * 0.4)
			_block(tool, turn * tilt, turn * Vector3(side * width * 0.27, radius - 0.012, 0), Vector3(width * 0.44, 0.034, 0.052))
			var shoulder := turn * Basis(Vector3.BACK, -side * 1.25)
			_block(tool, shoulder, turn * Vector3(side * width * 0.485, radius - 0.052, side * 0.028), Vector3(0.075, 0.022, 0.05))
	tool.generate_normals()
	return tool.commit()


func _block(tool: SurfaceTool, turn: Basis, center: Vector3, size: Vector3) -> void:
	var p: Array[Vector3] = []
	for i in 8:
		p.append(center + turn * ((Vector3(i & 1, (i >> 1) & 1, (i >> 2) & 1) - Vector3.ONE * 0.5) * size))
	for face: Array in [[0, 2, 3, 1], [4, 5, 7, 6], [0, 1, 5, 4], [2, 6, 7, 3], [0, 4, 6, 2], [1, 3, 7, 5]]:
		_quad(tool, p[face[0]], p[face[1]], p[face[2]], p[face[3]], true)


func _revolved(profile: Array, segments: int) -> ArrayMesh:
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


func _glow(color: Color, energy: float) -> StandardMaterial3D:
	var material := _material(color, 0.3, 0.0)
	material.emission_enabled = true
	material.emission = color
	material.emission_energy_multiplier = energy
	return material
