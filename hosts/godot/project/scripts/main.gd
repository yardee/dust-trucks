# Connects the simulation to the scene: keys in, latest frame out.
#
# Arguments after "--":
#   --data=<folder>     data folder instead of the one in the repository
#   --replay=<file>     plays a recording instead of listening to the keys
#   --measure=<s>       prints frame times after this long and quits
#   --shot=<png> --seconds=<s> [--view=<name>]    see shot.gd
#   --check=holes --replay=<file> --seconds=<s>   see hole_check.gd
extends Node3D

const WORLD := "test_area"
const VEHICLE := "race_truck"
const SEED := 1
const HELD_KEYS := {
	KEY_Q: DtHost.BUTTON_LOW_RANGE,
	KEY_E: DtHost.BUTTON_DIFF_LOCK,
	KEY_C: DtHost.BUTTON_CAMERA,
	KEY_R: DtHost.BUTTON_RESET,
}

@onready var host: DtHost = $Host
@onready var terrain: DtTerrain = $Terrain
@onready var clods: DtClods = $Clods
@onready var camera: Camera3D = $Camera
@onready var sound: AudioStreamPlayer = $Sound

var options := {}
var running := false
var focused := true


func _ready() -> void:
	for argument in OS.get_cmdline_user_args():
		var parts := argument.trim_prefix("--").split("=", true, 1)
		options[parts[0]] = parts[1] if parts.size() > 1 else ""
	var data: String = options.get("data", ProjectSettings.globalize_path("res://").path_join("../../../data").simplify_path())
	host.failed.connect(_fail)
	if not host.open(data, WORLD, VEHICLE, SEED):
		_fail(host.get_last_error())
		return
	$Truck.build(host, _read_json(data.path_join("vehicles/%s.json" % VEHICLE)))
	$Hud.watch(host)
	if options.has("replay") and not host.replay(options["replay"]):
		_fail(host.get_last_error())
		return
	_place_rocks()
	var area := _read_json(data.path_join("worlds/%s.json" % WORLD))
	terrain.setup(host, Vector2(area["width_m"], area["length_m"]))
	_remember_ground()
	show_frame()

	if options.has("shot"):
		_add_tool("res://scripts/shot.gd")
	elif options.has("check"):
		_add_tool("res://tests/hole_check.gd")
	else:
		if options.has("measure"):
			_add_tool("res://scripts/measure.gd")
		sound.stream = host.make_sound()
		sound.play()
		if host.start():
			running = true
		else:
			_fail(host.get_last_error())


func _process(_delta: float) -> void:
	if running:
		send_input()
		show_frame()


func _notification(what: int) -> void:
	if what == NOTIFICATION_APPLICATION_FOCUS_OUT:
		focused = false
	elif what == NOTIFICATION_APPLICATION_FOCUS_IN:
		focused = true


func _unhandled_key_input(event: InputEvent) -> void:
	if event.is_pressed() and (event as InputEventKey).physical_keycode == KEY_ESCAPE:
		get_tree().quit()


func _exit_tree() -> void:
	sound.stop()
	host.close()


func send_input() -> void:
	var held := 0
	if focused:
		for key: Key in HELD_KEYS:
			if Input.is_physical_key_pressed(key):
				held |= HELD_KEYS[key]
	host.set_input(_key(KEY_W, KEY_UP), _key(KEY_S, KEY_DOWN), _key(KEY_D, KEY_RIGHT) - _key(KEY_A, KEY_LEFT),
			_key(KEY_SPACE, KEY_SPACE), Vector2.ZERO, held, true)


# Brings the scene to the latest state of the simulation.
func show_frame() -> void:
	host.refresh()
	camera.transform = host.get_camera()
	camera.fov = host.get_camera_fov()
	terrain.update(host, camera.position)
	clods.update(host)


func _key(one: Key, other: Key) -> float:
	return 1.0 if focused and (Input.is_physical_key_pressed(one) or Input.is_physical_key_pressed(other)) else 0.0


func _place_rocks() -> void:
	var rocks := host.get_rocks()
	var mesh: MultiMesh = $Rocks.multimesh
	mesh.instance_count = rocks.size()
	for i in rocks.size():
		mesh.set_instance_transform(i, rocks[i])


# The shaders fray the borders of the materials and need to know them as they were at the start.
func _remember_ground() -> void:
	var far_material := terrain.far_material as ShaderMaterial
	var map := RenderingServer.texture_2d_get(far_material.get_shader_parameter("far_surfaces"))
	if map == null or map.is_empty():
		return
	map.clear_mipmaps()
	terrain.set_look("untouched", ImageTexture.create_from_image(map))
	terrain.set_look("map_origin", far_material.get_shader_parameter("map_origin"))
	terrain.set_look("map_cell", float(far_material.get_shader_parameter("tile_size"))
			/ int(far_material.get_shader_parameter("tile_cells")))


func _add_tool(path: String) -> void:
	var tool_node := Node.new()
	tool_node.set_script(load(path))
	add_child(tool_node)


func _read_json(path: String) -> Dictionary:
	return JSON.parse_string(FileAccess.get_file_as_string(path))


func _fail(message: String) -> void:
	running = false
	printerr("Dust Trucks: ", message)
	$Hud.show_error(message)
	if options.has("shot") or options.has("check") or options.has("measure"):
		get_tree().quit(1)
