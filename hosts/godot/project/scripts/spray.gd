# Draws the spray and the dust from DtSpray.
extends Node3D

const MUD := preload("res://shaders/spray_mud.gdshader")
const DUST := preload("res://shaders/spray_dust.gdshader")
const TORN_MUD := preload("res://textures/spray.png")
const SOIL_NOISE := preload("res://textures/soil_noise.png")
const MOST_MUD := 12000
const MOST_DUST := 1200

var spray := DtSpray.new()

var _host: DtHost
var _dirt: DtDirt
var _materials: Array[ShaderMaterial] = []
var _mud: ShaderMaterial


func setup(host: DtHost, dirt: DtDirt, noise: ImageTexture3D) -> void:
	_host = host
	_dirt = dirt
	spray.setup(_cloud(MUD, MOST_MUD, noise), _cloud(DUST, MOST_DUST, noise))
	_mud = _materials[0]
	spray.set_noise(SOIL_NOISE.get_image())


# The light of the scene, because the engine does not light the spray.
func light(sun: DirectionalLight3D) -> void:
	var color := sun.light_color.srgb_to_linear() * sun.light_energy
	for material in _materials:
		material.set_shader_parameter("to_sun", sun.global_basis.z)
		material.set_shader_parameter("sun_light", Vector3(color.r, color.g, color.b))


# `angle` in rad that one pixel of the picture covers, see picture.gd.
func set_pixel(angle: float) -> void:
	_mud.set_shader_parameter("pixel", angle)


func update() -> void:
	spray.update(_host, _dirt)
	var to_body := _host.get_body().affine_inverse()
	for material in _materials:
		material.set_shader_parameter("now", spray.get_time())
		material.set_shader_parameter("carrier", _host.get_velocity())
		material.set_shader_parameter("to_body", to_body)


func _cloud(shader: Shader, most: int, noise: ImageTexture3D) -> MultiMesh:
	var material := ShaderMaterial.new()
	material.shader = shader
	material.set_shader_parameter("noise_map", noise)
	material.set_shader_parameter("torn_mud", TORN_MUD)
	_materials.append(material)
	# After the dirt on the truck and its blurred wheels, which are see-through as well.
	material.render_priority = 2
	var pieces := MultiMesh.new()
	pieces.transform_format = MultiMesh.TRANSFORM_3D
	pieces.use_colors = true
	pieces.mesh = _card(6 if shader == DUST else 4, material)
	pieces.instance_count = most
	pieces.visible_instance_count = 0
	var node := MultiMeshInstance3D.new()
	node.multimesh = pieces
	node.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
	# The transforms hold no places the engine could measure.
	node.custom_aabb = AABB(Vector3.ONE * -10000, Vector3.ONE * 20000)
	add_child(node)
	return pieces


# A flat polygon around the unit circle, or with four corners the square around it. Fewer empty corners cost less.
func _card(corners: int, material: Material) -> ArrayMesh:
	var points := PackedVector3Array()
	var places := PackedVector2Array()
	var indices := PackedInt32Array()
	for i in corners:
		var to := Vector2.from_angle(TAU * (i + 0.5) / corners) / cos(PI / corners)
		points.append(Vector3(to.x, to.y, 0))
		places.append((to + Vector2.ONE) / 2)
		if i > 1:
			indices.append_array([0, i, i - 1])
	var arrays := []
	arrays.resize(Mesh.ARRAY_MAX)
	arrays[Mesh.ARRAY_VERTEX] = points
	arrays[Mesh.ARRAY_TEX_UV] = places
	arrays[Mesh.ARRAY_INDEX] = indices
	var mesh := ArrayMesh.new()
	mesh.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, arrays)
	mesh.surface_set_material(0, material)
	return mesh
