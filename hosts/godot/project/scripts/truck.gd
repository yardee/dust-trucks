# Places the parts of the truck from the latest frame and draws what comes with its motion: blur, dirt and spray.
extends Node3D

const Dirt := preload("res://scripts/dirt.gd")
const Spray := preload("res://scripts/spray.gd")
const Rig := preload("res://scripts/rig.gd")
const TruckModel := preload("res://scripts/truck_model.gd")
const TruckParts := preload("res://scripts/truck_parts.gd")
const TruckStandin := preload("res://scripts/truck_standin.gd")
const EXPOSURE := 1.0 / 60  # s
const BLUR_FROM := 0.25     # rad turned in one exposure
const BLUR_FULL := 0.55
const FOLLOWED := 0.25      # of the distance of two lugs, the most the eye follows from picture to picture
const MOST_RUBBLE := 2000

var host: DtHost
var parts: TruckParts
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


func _exit_tree() -> void:
	# The game may end before the truck is built.
	for part: Node in [dirt, spray]:
		if part.get_parent() == null:
			part.free()


# `vehicle` is the content of the vehicle file, `folder` holds the model. The stand-in is built without a folder and
# when anything is wrong with the model.
func build(source: DtHost, vehicle: Dictionary, folder := "") -> void:
	host = source
	if not folder.is_empty():
		parts = TruckModel.load(folder, vehicle)
		if parts == null:
			printerr("Dust Trucks: the stand-in drives, because ", TruckModel.reason)
	if parts == null:
		parts = TruckStandin.build(vehicle)
	add_child(parts.body)
	for wheel in parts.wheels:
		add_child(wheel)
	add_child(dirt)
	dirt.cover(host, parts)
	parts.add_blur(dirt.noise)
	_sharp = parts.blurred
	_smeared = parts.smeared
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
	parts.body.transform = host.get_body()
	for i in 4:
		parts.wheels[i].transform = host.get_wheel(i)
	Rig.place(parts.movers, hubs())
	_blur_wheels()
	dirt.update(turned)
	spray.update()
	if rubble:
		rubble.update(host)


# The wheels in the axes of the body, turned only by their steering.
func hubs() -> Array[Transform3D]:
	var to_body := host.get_body().affine_inverse()
	var out: Array[Transform3D] = []
	for i in 4:
		var steer_angle: float = host.get_wheel_state(i)["steer_angle"]
		out.append(Transform3D(Basis(Vector3.UP, -steer_angle), to_body * host.get_wheel(i).origin))
	return out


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
			material.set_shader_parameter("depth", dirt.dirt.get_wheel_depth(i))


# Lugs that move by more than half their distance from picture to picture seem to run backwards or to jump. What is left
# of them on a smeared wheel turns the right way, only slower.
func _follow_lugs(i: int) -> void:
	var up := (parts.body.transform.basis.inverse() * parts.wheels[i].transform.basis).y
	var turn := atan2(up.z, up.y)
	var moved := angle_difference(_turns[i], turn)
	_turns[i] = turn
	var distance: float = TAU / parts.wheel["lugs"]
	var most := FOLLOWED * distance
	_ahead[i] = fposmod(_ahead[i] + moved - clampf(moved, -most, most), distance)
