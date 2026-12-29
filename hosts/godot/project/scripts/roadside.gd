# Grass, stones and marker stakes beside the lane and the field, which show how fast the ground passes. The simulation
# does not know them.
extends Node3D

const SHADER := preload("res://shaders/roadside.gdshader")
const SHADOW := preload("res://shaders/roadside_shadow.gdshader")
const DRAWN_TO := 80.0  # m
const SHADOWS_TO := 45.0  # m
const BLADES := 15
const TIP := Color(0.85, 0.16, 0.03)

enum { GRASS, STONES, STAKES }

var tufts := 0
var stones := 0
var stakes := 0

var _host: DtHost
var _materials: Array[ShaderMaterial] = []
var _shadow := ShaderMaterial.new()


# `area` is the content of the world file. Call it while the simulation stands, because it asks for many heights.
func setup(host: DtHost, area: Dictionary, terrain: DtTerrain) -> void:
	_host = host
	var far := terrain.far_material as ShaderMaterial
	for kind in 3:
		var material := ShaderMaterial.new()
		material.shader = SHADER
		material.set_shader_parameter("kind", kind)
		material.set_shader_parameter("drawn_to", DRAWN_TO)
		material.set_shader_parameter("surfaces", far.get_shader_parameter("far_surfaces"))
		material.set_shader_parameter("map_origin", far.get_shader_parameter("map_origin"))
		material.set_shader_parameter("map_cell", float(far.get_shader_parameter("tile_size")) / int(far.get_shader_parameter("tile_cells")))
		_materials.append(material)
	_shadow.shader = SHADOW
	_shadow.set_shader_parameter("drawn_to", SHADOWS_TO)
	for sun: DirectionalLight3D in get_parent().find_children("*", "DirectionalLight3D", true, false):
		_shadow.set_shader_parameter("to_sun", sun.global_basis.z)
	var found := DtRoadside.scatter(host, area)
	var tuft := _tuft()
	var stone := SphereMesh.new()
	stone.radius = 1.0
	stone.height = 2.0
	stone.radial_segments = 9
	stone.rings = 4
	# The shadow map would have to draw every blade again for each of its parts.
	var flat := QuadMesh.new()
	for chunk: Dictionary in found["chunks"]:
		tufts += _add_chunk(chunk["origin"], chunk["tufts"], tuft, _materials[GRASS], DRAWN_TO)
		stones += _add_chunk(chunk["origin"], chunk["stones"], stone, _materials[STONES], DRAWN_TO)
		_add_chunk(chunk["origin"], chunk["tufts"], flat, _shadow, SHADOWS_TO)
	var places: Array = found["stakes"]
	stakes = places.size()
	var pieces := MultiMesh.new()
	pieces.transform_format = MultiMesh.TRANSFORM_3D
	pieces.mesh = _stake()
	pieces.instance_count = stakes
	for i in stakes:
		pieces.set_instance_transform(i, places[i])
	var node := MultiMeshInstance3D.new()
	node.multimesh = pieces
	node.material_override = _materials[STAKES]
	add_child(node)
	host.frame_updated.connect(_update)
	_update()


# `angle` in rad that one pixel of the picture covers, see picture.gd.
func set_pixel(angle: float) -> void:
	for material in _materials:
		material.set_shader_parameter("pixel", angle)


func _update() -> void:
	var to_body := _host.get_body().affine_inverse()
	for material in _materials:
		material.set_shader_parameter("to_body", to_body)
	_shadow.set_shader_parameter("to_body", to_body)


func _add_chunk(origin: Vector3, buffer: PackedFloat32Array, mesh: Mesh, material: Material, drawn_to: float) -> int:
	if buffer.is_empty():
		return 0
	var pieces := MultiMesh.new()
	pieces.transform_format = MultiMesh.TRANSFORM_3D
	pieces.use_custom_data = true
	pieces.mesh = mesh
	pieces.instance_count = buffer.size() / 16
	pieces.buffer = buffer
	var node := MultiMeshInstance3D.new()
	node.multimesh = pieces
	node.material_override = material
	node.position = origin
	# Measured to the middle of the chunk, which is 27 m wide.
	node.visibility_range_end = drawn_to + 20
	node.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
	add_child(node)
	return pieces.instance_count


# Blades 1 high that lean outwards. See the shader for what the arrays hold.
func _tuft() -> ArrayMesh:
	const STEPS := 3
	var random := RandomNumberGenerator.new()
	random.seed = 5
	var points := PackedVector3Array()
	var sides := PackedVector3Array()
	var places := PackedVector2Array()
	var widths := PackedVector2Array()
	var indices := PackedInt32Array()
	for i in BLADES:
		var out := Vector3.FORWARD.rotated(Vector3.UP, TAU * (i + random.randf_range(-0.4, 0.4)) / BLADES)
		var high := random.randf_range(0.55, 1.0)
		var lean := random.randf_range(0.15, 0.75)
		var from := out * random.randf_range(0.02, 0.30)
		var side := out.cross(Vector3.UP).rotated(Vector3.UP, random.randf_range(-0.8, 0.8))
		var width := random.randf_range(0.05, 0.085)
		var first := points.size()
		for k in STEPS + 1:
			var share := float(k) / STEPS
			var at := from + Vector3.UP * high * (share - 0.25 * lean * share * share) + out * lean * high * share * share
			for edge: float in [0.0, 1.0]:
				points.append(at)
				sides.append(side)
				places.append(Vector2(edge, share))
				widths.append(Vector2(width, 0))
			if k < STEPS:
				var a := first + 2 * k
				indices.append_array([a, a + 1, a + 2, a + 1, a + 3, a + 2])
	var arrays := []
	arrays.resize(Mesh.ARRAY_MAX)
	arrays[Mesh.ARRAY_VERTEX] = points
	arrays[Mesh.ARRAY_NORMAL] = sides
	arrays[Mesh.ARRAY_TEX_UV] = places
	arrays[Mesh.ARRAY_TEX_UV2] = widths
	arrays[Mesh.ARRAY_INDEX] = indices
	var mesh := ArrayMesh.new()
	mesh.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, arrays)
	return mesh


func _stake() -> ArrayMesh:
	const HALF := 0.018
	var wood := Color(0.62, 0.58, 0.50)
	var tool := SurfaceTool.new()
	tool.begin(Mesh.PRIMITIVE_TRIANGLES)
	for part: Array in [[-0.1, 0.72, wood], [0.72, 1.0, TIP]]:
		for i in 4:
			var out := Vector3.RIGHT.rotated(Vector3.UP, PI / 2 * i)
			var side := out.cross(Vector3.UP)
			var corners: Array[Vector3] = []
			for corner: Vector2 in [Vector2(-1, part[0]), Vector2(1, part[0]), Vector2(1, part[1]), Vector2(-1, part[1])]:
				corners.append((out + side * corner.x) * HALF + Vector3.UP * corner.y)
			for k: int in [0, 1, 2, 0, 2, 3]:
				tool.set_color((part[2] as Color).srgb_to_linear())
				tool.set_normal(out)
				tool.add_vertex(corners[k])
	return tool.commit()
