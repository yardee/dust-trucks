# Covers a truck of any meshes with the dirt from DtDirt: a film over every material and mud with volume above it.
extends Node

const TruckParts := preload("res://scripts/truck_parts.gd")
const FILM := preload("res://shaders/dirt_body.gdshader")
const SHELL := preload("res://shaders/dirt_shell.gdshader")
const WHEEL := preload("res://shaders/dirt_wheel.gdshader")
const TREAD := preload("res://shaders/dirt_tread.gdshader")
# Parts of the body in this group get the film only.
const THIN := "thin_part"
const SHELL_EDGE := 0.05

var dirt := DtDirt.new()
var noise: ImageTexture3D

var _host: DtHost
var _body: Node3D
var _wheels: Array[Node3D] = []
var _film := ShaderMaterial.new()
var _on_wheels: Array[ShaderMaterial] = []
var _treads: Array[ShaderMaterial] = []


# The moving parts get the film only: nothing sticks to where they stood at first.
func cover(host: DtHost, parts: TruckParts) -> void:
	_host = host
	_body = parts.body
	_wheels = parts.wheels
	var radius: float = parts.wheel["radius"]
	var moving := {}
	for mover in parts.movers:
		for part in _meshes(mover.node):
			moving[part] = true
	noise = DtDirt.make_noise()
	for part in _meshes(_body):
		part.material_overlay = _film
		if not moving.has(part):
			dirt.add_mesh(part.mesh, _within(part, _body), not part.is_in_group(THIN))
	dirt.finish()
	var shell := ShaderMaterial.new()
	shell.shader = SHELL
	_film.shader = FILM
	for material: ShaderMaterial in [_film, shell]:
		material.set_shader_parameter("noise_map", noise)
		material.set_shader_parameter("dirt_map", dirt.get_texture())
		material.set_shader_parameter("box_position", dirt.get_box_position())
		material.set_shader_parameter("box_size", dirt.get_box_size())
	var volume := MeshInstance3D.new()
	volume.mesh = dirt.make_shell(SHELL_EDGE)
	volume.material_override = shell
	_body.add_child(volume)

	var ring := _tread_ring(radius, parts.wheel["width"])
	for wheel in _wheels:
		var film := ShaderMaterial.new()
		film.shader = WHEEL
		film.set_shader_parameter("noise_map", noise)
		film.set_shader_parameter("radius", radius)
		film.set_shader_parameter("rim", radius - float(parts.wheel["rings"][-1]))
		for part in _meshes(wheel):
			part.material_overlay = film
		_on_wheels.append(film)
		var tread := ShaderMaterial.new()
		tread.shader = TREAD
		tread.set_shader_parameter("noise_map", noise)
		var mud := MeshInstance3D.new()
		mud.mesh = ring
		mud.material_override = tread
		wheel.add_child(mud)
		_treads.append(tread)


# After the truck was placed. `turned` is how far each wheel turns in one exposure, in radians.
func update(turned: PackedFloat32Array) -> void:
	dirt.update(_host)
	_film.set_shader_parameter("to_body", _body.transform.affine_inverse())
	for i in _wheels.size():
		var amounts := dirt.get_wheel_dirt(i)
		_on_wheels[i].set_shader_parameter("to_wheel", _wheels[i].transform.affine_inverse())
		_on_wheels[i].set_shader_parameter("dirt", amounts)
		_on_wheels[i].set_shader_parameter("depth", dirt.get_wheel_depth(i))
		_on_wheels[i].set_shader_parameter("turned", turned[i])
		_treads[i].set_shader_parameter("dirt", amounts)
		_treads[i].set_shader_parameter("turned", turned[i])


func _meshes(node: Node) -> Array[MeshInstance3D]:
	var out: Array[MeshInstance3D] = []
	if node is MeshInstance3D:
		out.append(node)
	for part: MeshInstance3D in node.find_children("*", "MeshInstance3D", true, false):
		out.append(part)
	return out


func _within(part: Node3D, root: Node3D) -> Transform3D:
	var out := part.transform
	var parent := part.get_parent() as Node3D
	while parent != root:
		out = parent.transform * out
		parent = parent.get_parent() as Node3D
	return out


# The bottom of the grooves around the tread and over the shoulders.
func _tread_ring(radius: float, width: float) -> ArrayMesh:
	const AROUND := 144
	const ACROSS := 14
	var bottom := radius - 0.018
	var points := PackedVector3Array()
	var normals := PackedVector3Array()
	var indices := PackedInt32Array()
	for i in AROUND + 1:
		var turn := Basis(Vector3.RIGHT, TAU * i / AROUND)
		for k in ACROSS + 1:
			var share := 2.0 * k / ACROSS - 1.0
			var over := maxf(absf(share) - 0.72, 0.0) / 0.28
			var x := signf(share) * width / 2.0 * (minf(absf(share), 0.72) / 0.72 * 0.86 + 0.14 * sin(over * PI / 2))
			points.append(turn * Vector3(x, bottom - 0.10 * over * over, 0))
			normals.append(turn * Vector3(signf(share) * over, 1.0 - 0.8 * over, 0).normalized())
			if i < AROUND and k < ACROSS:
				var a := i * (ACROSS + 1) + k
				var b := a + ACROSS + 1
				indices.append_array([a, b, a + 1, a + 1, b, b + 1])
	var arrays := []
	arrays.resize(Mesh.ARRAY_MAX)
	arrays[Mesh.ARRAY_VERTEX] = points
	arrays[Mesh.ARRAY_NORMAL] = normals
	arrays[Mesh.ARRAY_INDEX] = indices
	var mesh := ArrayMesh.new()
	mesh.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, arrays)
	return mesh
