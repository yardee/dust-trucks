# Draws the spray and the dust from DtSpray.
extends Node3D

const MUD := preload("res://shaders/spray_mud.gdshader")
const DUST := preload("res://shaders/spray_dust.gdshader")
const MOST_MUD := 12000
const MOST_DUST := 700

var spray := DtSpray.new()

var _host: DtHost
var _dirt: DtDirt
var _materials: Array[ShaderMaterial] = []


func setup(host: DtHost, dirt: DtDirt, noise: ImageTexture3D) -> void:
	_host = host
	_dirt = dirt
	spray.setup(_cloud(MUD, MOST_MUD, noise), _cloud(DUST, MOST_DUST, noise))


# The light of the scene for the dust, which is not lit by the engine.
func light(sun: DirectionalLight3D) -> void:
	var color := sun.light_color.srgb_to_linear() * sun.light_energy
	for material in _materials:
		material.set_shader_parameter("to_sun", sun.global_basis.z)
		material.set_shader_parameter("sun_light", Vector3(color.r, color.g, color.b))


func update() -> void:
	spray.update(_host, _dirt)
	for material in _materials:
		material.set_shader_parameter("now", spray.get_time())
		material.set_shader_parameter("carrier", _host.get_velocity())


func _cloud(shader: Shader, most: int, noise: ImageTexture3D) -> MultiMesh:
	var material := ShaderMaterial.new()
	material.shader = shader
	material.set_shader_parameter("noise_map", noise)
	_materials.append(material)
	var quad := QuadMesh.new()
	quad.material = material
	var pieces := MultiMesh.new()
	pieces.transform_format = MultiMesh.TRANSFORM_3D
	pieces.use_colors = true
	pieces.mesh = quad
	pieces.instance_count = most
	pieces.visible_instance_count = 0
	var node := MultiMeshInstance3D.new()
	node.multimesh = pieces
	node.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
	# The transforms hold no places the engine could measure.
	node.custom_aabb = AABB(Vector3.ONE * -10000, Vector3.ONE * 20000)
	add_child(node)
	return pieces
