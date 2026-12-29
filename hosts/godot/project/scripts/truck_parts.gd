# What the builders of a truck return: its nodes, standing at rest in truck axes, and what is known about them.
extends RefCounted

const Rig := preload("res://scripts/rig.gd")
const BLUR := preload("res://shaders/wheel_blur.gdshader")
const PAINT := preload("res://shaders/paint.gdshader")
const RUBBER := Color(0.027, 0.026, 0.026)
const DARK := Color(0.03, 0.032, 0.036)
const KEYS := 48    # places in a map of `cover` across the tyre or along the radius
const PHASES := 32  # and within the distance of two lugs or spokes

var body: Node3D                     # origin in the centre of mass
var wheels: Array[Node3D] = []       # front left, front right, rear left, rear right
var movers: Array[Rig.Mover] = []    # their nodes are children of the body
var blurred: Array[Array] = []       # per wheel: the parts that cannot be told apart when it spins fast
var smeared: Array[Array] = []       # per wheel: what is drawn in their place, see add_blur
var wheel := {}                      # radius, width, groove and rings (inwards from the tread) in m, lugs, spokes
var spoke_face: Array = []           # pairs of x outwards and radius that the smeared spokes follow, see outline
var tread_face: Array = []           # pairs of x outwards and distance inwards from the tread that the smeared lugs follow
var bolt_face: Array = []            # as spoke_face for the bolts of rim and hub; empty: they are not smeared
var spoke_look: ShaderMaterial       # null: dark spokes
var covers := {}                     # Image by kind of blurred part, see cover
var spans := {}                      # and what its columns reach over
var mud: Mesh                        # null: no mud with volume


func hubs() -> Array[Transform3D]:
	var out: Array[Transform3D] = []
	for node in wheels:
		out.append(node.transform)
	return out


# The spokes as a cone, the lugs as a ring and the bolts as rings of their own, see wheel_blur.gdshader. After the dirt
# has covered the wheels: what is smeared draws its own.
func add_blur(noise: Texture3D) -> void:
	var kinds := ["spokes", "lugs", "bolts"]
	if bolt_face.is_empty():
		kinds.pop_back()
	var maps := {}
	for kind: String in kinds:
		_measure_cover(kind)
		maps[kind] = ImageTexture.create_from_image(covers[kind])
	for i in wheels.size():
		var side := -1.0 if i % 2 == 0 else 1.0
		smeared.append([])
		for kind: String in kinds:
			var material := _blur_look(kind)
			material.set_shader_parameter("noise_map", noise)
			material.set_shader_parameter("cover_map", maps[kind])
			material.set_shader_parameter("side", side)
			var part := instance(_blur_mesh(kind, side), material)
			part.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
			smeared[i].append(part)
			wheels[i].add_child(part)


func _blur_mesh(kind: String, side: float) -> ArrayMesh:
	var radius: float = wheel["radius"]
	var h: float = wheel["width"] / 2.0
	if kind != "lugs":
		var lean := tan(0.18)
		var face := bolt_face if kind == "bolts" else spoke_face
		if face.is_empty():
			face = [[h * 0.42 + 0.085 * lean, 0.045], [h * 0.42 - 0.085 * lean, 0.215]]
		return revolved(face.map(func(point: Array) -> Array: return [side * point[0], point[1]]), 48)
	var half := _tread_side()
	var around := half.map(func(point: Array) -> Array: return [-point[0], point[1]])
	around.reverse()
	return revolved(around + half, 96)


# Pairs of x and radius of the smeared lugs from the middle of the tread outwards.
func _tread_side() -> Array:
	var radius: float = wheel["radius"]
	var h: float = wheel["width"] / 2.0
	if tread_face.is_empty():
		return [[h * 0.84, radius + 0.004], [h * 0.95, radius - 0.012], [h, radius - 0.045], [h * 0.99, radius - 0.10]]
	return tread_face.map(func(point: Array) -> Array: return [point[0], radius + 0.004 - point[1]])


func _repeats(kind: String) -> int:
	return wheel["lugs"] if kind == "lugs" else wheel["spokes"]


func _measure_cover(kind: String) -> void:
	var solid := kind == "lugs"
	var faces := turning(kind)
	var span := Vector2(INF, -INF)
	for point in faces:
		var key := point.x if solid else Vector2(point.y, point.z).length()
		span = Vector2(minf(span.x, key), maxf(span.y, key))
	spans[kind] = span
	covers[kind] = cover(faces, _repeats(kind), span, not solid, 0.5 * float(wheel["groove"]) if solid else INF)


func _blur_look(kind: String) -> ShaderMaterial:
	var solid := kind == "lugs"
	var material := ShaderMaterial.new()
	material.shader = BLUR
	material.render_priority = 1
	material.set_shader_parameter("span", spans[kind])
	material.set_shader_parameter("solid", solid)
	material.set_shader_parameter("count", float(_repeats(kind)))
	material.set_shader_parameter("radius", wheel["radius"])
	material.set_shader_parameter("color", RUBBER if solid else DARK)
	if solid and not tread_face.is_empty():
		material.set_shader_parameter("inner", _tread_side()[-1][1])
	if spoke_look and not solid:
		material.set_shader_parameter("color", (spoke_look.get_shader_parameter("color") as Color).srgb_to_linear())
		material.set_shader_parameter("metallic", spoke_look.get_shader_parameter("metallic"))
	return material


# Faces of the blurred parts of the first wheel whose names begin with `kind`, in the axes of the wheel with x outwards.
func turning(kind: String) -> PackedVector3Array:
	var side := signf(wheels[0].position.x)
	var out := PackedVector3Array()
	for part: MeshInstance3D in blurred[0]:
		if part.name.begins_with(kind):
			var to_wheel := part.transform
			var above := part.get_parent() as Node3D
			while above != wheels[0]:
				to_wheel = above.transform * to_wheel
				above = above.get_parent() as Node3D
			for point in part.mesh.get_faces():
				point = to_wheel * point
				out.append(Vector3(side * point.x, point.y, point.z))
	return out


# How much of the turn is covered by what stands around the axle, averaged over its `count` repeats. A column belongs to a
# place between the ends of `span`: a radius, or x without `by_radius`. Its rows add up the share from the start of a
# repeat, so that the mean over any angle takes two samples. What lies deeper than `depth` below the highest of its column
# does not count.
static func cover(faces: PackedVector3Array, count: int, span: Vector2, by_radius: bool, depth: float) -> Image:
	var around := count * PHASES
	var heights := PackedFloat32Array()
	heights.resize(KEYS * around)
	heights.fill(-INF)
	var corners: Array[Vector3] = [Vector3.ZERO, Vector3.ZERO, Vector3.ZERO]  # column, row, height
	for i in range(0, faces.size(), 3):
		for k in 3:
			var point := faces[i + k]
			var radius := Vector2(point.y, point.z).length()
			var row := atan2(point.z, point.y) / TAU * around
			if k > 0:
				row += roundf((corners[0].y - row) / around) * around
			var key := inverse_lerp(span.x, span.y, radius if by_radius else point.x) * KEYS
			corners[k] = Vector3(key, row, point.x if by_radius else radius) - Vector3(0.5, 0.5, 0)
		var a := corners[0]
		var b := corners[1] - a
		var c := corners[2] - a
		var area := b.x * c.y - b.y * c.x
		if absf(area) < 1e-6:
			continue
		for column in range(maxi(ceili(a.x + minf(0, minf(b.x, c.x))), 0), mini(floori(a.x + maxf(0, maxf(b.x, c.x))), KEYS - 1) + 1):
			for row in range(ceili(a.y + minf(0, minf(b.y, c.y))), floori(a.y + maxf(0, maxf(b.y, c.y))) + 1):
				var u := ((column - a.x) * c.y - (row - a.y) * c.x) / area
				var v := (b.x * (row - a.y) - b.y * (column - a.x)) / area
				if u >= 0 and v >= 0 and u + v <= 1:
					var cell := posmod(row, around) * KEYS + column
					heights[cell] = maxf(heights[cell], a.z + u * b.z + v * c.z)
	var sums := PackedFloat32Array()
	sums.resize(KEYS * (PHASES + 1))
	for column in KEYS:
		var highest := -INF
		for row in around:
			highest = maxf(highest, heights[row * KEYS + column])
		var least := highest - depth if is_finite(depth) else -1e9
		for phase in PHASES:
			var hits := 0
			for repeat in count:
				hits += int(heights[(repeat * PHASES + phase) * KEYS + column] > least)
			sums[(phase + 1) * KEYS + column] = sums[phase * KEYS + column] + float(hits) / (count * PHASES)
	return Image.create_from_data(KEYS, PHASES + 1, false, Image.FORMAT_RF, sums.to_byte_array())


# The outermost of `faces` as [key, height] at `count` places between the least and the greatest key, without those in a
# straight line. x of a vertex is its key, y its height.
static func outline(faces: PackedVector2Array, count: int) -> Array:
	var least := INF
	var greatest := -INF
	for point in faces:
		least = minf(least, point.x)
		greatest = maxf(greatest, point.x)
	var step := (greatest - least) / (count - 1)
	var heights := PackedFloat32Array()
	heights.resize(count)
	heights.fill(-INF)
	for i in faces.size():
		var a := faces[i]
		var b := faces[i - 2 if i % 3 == 2 else i + 1]
		if a.x > b.x:
			var other := a
			a = b
			b = other
		for k in range(maxi(ceili((a.x - least) / step - 0.001), 0), mini(floori((b.x - least) / step + 0.001), count - 1) + 1):
			var share := clampf((least + k * step - a.x) / (b.x - a.x), 0, 1) if b.x > a.x else 0.0
			heights[k] = maxf(heights[k], maxf(a.y, b.y) if b.x == a.x else lerpf(a.y, b.y, share))
	var out := []
	for k in count:
		if is_finite(heights[k]):
			out.append([least + k * step, heights[k]])
	for k in range(out.size() - 2, 0, -1):
		var straight := lerpf(out[k - 1][1], out[k + 1][1], inverse_lerp(out[k - 1][0], out[k + 1][0], out[k][0]))
		if absf(out[k][1] - straight) < 0.0001:
			out.remove_at(k)
	return out


# As `livery` in rig.json: the height of the line and its rise ahead, height and z of the number on the doors, the height
# above which there is no line, and whether doors and bonnet have painted gaps.
static func usual_livery(vehicle: Dictionary) -> Dictionary:
	return {"line": [0.20, 0.22], "number": [0.17, _front(vehicle) + vehicle["wheelbase_m"] / 2.0 + 0.06], "roof": 0.9, "gaps": true}


static func paint(livery: Dictionary, vehicle: Dictionary) -> ShaderMaterial:
	var material := ShaderMaterial.new()
	material.shader = PAINT
	var front := _front(vehicle)
	var lower: float = vehicle["clearance_m"] - vehicle["center_of_mass_height_m"] + 0.10
	material.set_shader_parameter("door", Vector3(front + 0.80, front + vehicle["wheelbase_m"] - 0.80, lower))
	for key: String in ["line", "number"]:
		material.set_shader_parameter(key, Vector2(livery[key][0], livery[key][1]))
	for key: String in ["roof", "gaps"]:
		material.set_shader_parameter(key, livery[key])
	return material


# z of the front axle.
static func _front(vehicle: Dictionary) -> float:
	return -vehicle["wheelbase_m"] * (1.0 - vehicle["front_weight_share"])


static func instance(mesh: Mesh, material: Material) -> MeshInstance3D:
	var node := MeshInstance3D.new()
	node.mesh = mesh
	node.material_override = material
	return node


# Pairs of x and radius, turned about the axle.
static func revolved(profile: Array, segments: int) -> ArrayMesh:
	# The profile has to run towards +x to have its outside out.
	if profile[-1][0] < profile[0][0]:
		profile.reverse()
	var tool := start(true)
	for i in segments:
		var a := Basis(Vector3.RIGHT, TAU * i / segments)
		var b := Basis(Vector3.RIGHT, TAU * (i + 1) / segments)
		for k in profile.size() - 1:
			var p := Vector3(profile[k][0], profile[k][1], 0)
			var q := Vector3(profile[k + 1][0], profile[k + 1][1], 0)
			quad(tool, a * p, a * q, b * q, b * p, false)
	return finish(tool)


# `smooth`: whether neighbouring triangles share their normals.
static func start(smooth: bool) -> SurfaceTool:
	var tool := SurfaceTool.new()
	tool.begin(Mesh.PRIMITIVE_TRIANGLES)
	tool.set_smooth_group(0 if smooth else 0xffffffff)
	return tool


static func finish(tool: SurfaceTool) -> ArrayMesh:
	tool.generate_normals()
	return tool.commit()


static func quad(tool: SurfaceTool, a: Vector3, b: Vector3, c: Vector3, d: Vector3, flip: bool) -> void:
	if flip:
		triangle(tool, a, c, b)
		triangle(tool, a, d, c)
	else:
		triangle(tool, a, b, c)
		triangle(tool, a, c, d)


static func triangle(tool: SurfaceTool, a: Vector3, b: Vector3, c: Vector3) -> void:
	for p: Vector3 in [a, b, c]:
		tool.add_vertex(p)
