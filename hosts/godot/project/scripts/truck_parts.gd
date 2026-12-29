# What the builders of a truck return: its nodes, standing at rest in truck axes, and what is known about them.
extends RefCounted

const Rig := preload("res://scripts/rig.gd")
const BLUR := preload("res://shaders/wheel_blur.gdshader")
const PAINT := preload("res://shaders/paint.gdshader")
const RUBBER := Color(0.027, 0.026, 0.026)
const DARK := Color(0.03, 0.032, 0.036)

var body: Node3D                     # origin in the centre of mass
var wheels: Array[Node3D] = []       # front left, front right, rear left, rear right
var movers: Array[Rig.Mover] = []    # their nodes are children of the body
var blurred: Array[Array] = []       # per wheel: the parts that cannot be told apart when it spins fast
var smeared: Array[Array] = []       # per wheel: what is drawn in their place, see add_blur
var wheel := {}                      # radius, width, groove and rings (inwards from the tread) in m, lugs, spokes
var mud: Mesh                        # null: no mud with volume


func hubs() -> Array[Transform3D]:
	var out: Array[Transform3D] = []
	for node in wheels:
		out.append(node.transform)
	return out


# The spokes as a cone and the lugs as a ring, see wheel_blur.gdshader. After the dirt has covered the wheels: what is
# smeared draws its own.
func add_blur(noise: Texture3D) -> void:
	for i in wheels.size():
		smeared.append(_blur(-1.0 if i % 2 == 0 else 1.0, noise))
		for part: MeshInstance3D in smeared[i]:
			wheels[i].add_child(part)


func _blur(side: float, noise: Texture3D) -> Array:
	var radius: float = wheel["radius"]
	var h: float = wheel["width"] / 2.0
	var lean := tan(0.18)
	var spokes := revolved([[side * (h * 0.42 + 0.085 * lean), 0.045], [side * (h * 0.42 - 0.085 * lean), 0.215]], 48)
	var top := radius + 0.004
	var tread := revolved([[-h * 0.99, radius - 0.10], [-h, radius - 0.045], [-h * 0.95, radius - 0.012], [-h * 0.84, top], [h * 0.84, top],
			[h * 0.95, radius - 0.012], [h, radius - 0.045], [h * 0.99, radius - 0.10]], 96)
	var out := []
	for solid: bool in [false, true]:
		var material := ShaderMaterial.new()
		material.shader = BLUR
		material.render_priority = 1
		material.set_shader_parameter("noise_map", noise)
		material.set_shader_parameter("solid", solid)
		material.set_shader_parameter("count", float(wheel["lugs"] if solid else wheel["spokes"]))
		material.set_shader_parameter("thick", 0.052 if solid else 0.045)
		material.set_shader_parameter("color", RUBBER if solid else DARK)
		var part := instance(tread if solid else spokes, material)
		part.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
		out.append(part)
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
