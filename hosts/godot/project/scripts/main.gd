# Connects the simulation to the scene: keys in, latest frame out.
#
# Arguments after "--":
#   --data=<folder>     data folder instead of the one in the repository
#   --replay=<file>     plays a recording instead of listening to the keys
#   --measure=<s>       prints frame times after this long and quits
#   --shot=<png> --seconds=<s> [--view=<name>]    see shot.gd
#   --check=hole|old_ground --replay=<file> --seconds=<s>   see tests/<name>_check.gd
#   --settings=<file>   keeps the changes made in the tuning panel there instead of in user://
#   --truck=model|standin|<folder>    the model beside the data, the truck made in code or a model elsewhere
#   --smear=off         leaves the ground sharp at speed, as F3 does
#   --upscale=off|mfx_temporal|mfx_spatial|fsr2 --scale=<0.33..1> --aa=none|smaa --vsync=on|off    see picture.gd
#   --csv=<file>        with --measure, one row per picture
#   --record=<file>     writes the drive as a recording
#   --show=panel,graph,hint     opens these parts of the display at the start
extends Node3D

const WORLD := "test_area"
const VEHICLE := "race_truck"
const SEED := 1
# Of a picture in s, short because the smear should be felt and not seen.
const EXPOSURE := 1.0 / 280
# In s, before a run that needs pictures and that nobody watches gives up.
const LONGEST_WITHOUT_PICTURE := 10.0
const LONGEST_FADE_MS := 1000
const Controls := preload("res://scripts/controls.gd")
const Tuning := preload("res://scripts/tuning.gd")
const Picture := preload("res://scripts/picture.gd")

@onready var host: DtHost = $Host
@onready var terrain: DtTerrain = $Terrain
@onready var clods: DtClods = $Clods
@onready var camera: Camera3D = $Camera
@onready var sound: AudioStreamPlayer = $Sound

var options := {}
var running := false
var smear := true  # whether fast ground is blurred
var controls: Controls
var waits_for_pictures := DisplayServer.get_name() != "headless"

var _next: Callable  # the step of the start that waits for a picture
var _seen := 0       # pictures when it began to wait
var _pictures := 0
var _without_picture := 0.0
var _complained := false
var _leaving := false
var _exit_code := 0
var _fading: WeakRef  # what plays the sound, until Godot has let go of it
var _fading_since := 0


func _ready() -> void:
	get_tree().auto_accept_quit = false
	for argument in OS.get_cmdline_user_args():
		var parts := argument.trim_prefix("--").split("=", true, 1)
		options[parts[0]] = parts[1] if parts.size() > 1 else ""
	smear = options.get("smear", "on") != "off"
	host.failed.connect(_fail)
	var refused := Picture.refusal(options)
	if options.has("csv") and not options.has("measure"):
		refused = "--csv needs --measure"
	if refused:
		_fail(refused)
		return
	Picture.apply(get_viewport(), options)
	Picture.watch(camera)
	if options.has("shot") or options.has("check"):
		_load()
		return
	$Hud.show_loading()
	# The text needs no new shaders, so it is there while those of the scene are made.
	get_viewport().disable_3d = true
	_after_picture(_load)


func _after_picture(step: Callable) -> void:
	if waits_for_pictures:
		_seen = Engine.get_frames_drawn()
		_next = step
	else:
		step.call()


func _load() -> void:
	get_viewport().disable_3d = false
	var data: String = options.get("data", ProjectSettings.globalize_path("res://").path_join("../../../data").simplify_path())
	if not host.open(data, WORLD, VEHICLE, SEED):
		_fail(host.get_last_error())
		return
	var vehicle := _read_json(data.path_join("vehicles/%s.json" % VEHICLE))
	$Truck.build(host, vehicle, truck_folder(options.get("truck", "model"), data))
	_build_tools(vehicle)
	if options.has("replay") and not host.replay(options["replay"]):
		_fail(host.get_last_error())
		return
	if options.has("record") and not host.record(options["record"]):
		_fail(host.get_last_error())
		return
	_place_rocks()
	var area := _read_json(data.path_join("worlds/%s.json" % WORLD))
	terrain.setup(host, Vector2(area["width_m"], area["length_m"]))
	_remember_ground()
	$Roadside.setup(host, area, terrain)
	show_frame()

	if options.has("shot"):
		_add_tool("res://scripts/shot.gd")
	elif options.has("check"):
		_add_tool("res://tests/%s_check.gd" % options["check"])
	else:
		_after_picture(_start)


# Empty for the truck that is made in code.
static func truck_folder(choice: String, data: String) -> String:
	match choice:
		"model":
			return data.path_join("../assets/vehicles").path_join(VEHICLE).simplify_path()
		"standin":
			return ""
	return choice


func _start() -> void:
	$Hud.hide_loading()
	if options.has("measure"):
		_add_tool("res://scripts/measure.gd")
	sound.stream = host.make_sound()
	sound.play()
	if host.start():
		running = true
	else:
		_fail(host.get_last_error())


func _process(delta: float) -> void:
	if options.has("shot") or options.has("check") or (options.has("measure") and waits_for_pictures):
		_expect_pictures(delta)
	if _leaving:
		if _fading == null or _fading.get_ref() == null or Time.get_ticks_msec() - _fading_since > LONGEST_FADE_MS:
			get_tree().quit(_exit_code)
		return
	_check_picture()
	if _leaving:
		return
	if _next.is_valid() and Engine.get_frames_drawn() > _seen:
		var step := _next
		_next = Callable()
		step.call()
	if running:
		controls.send(host)
		show_frame()
		controls.vibrate(host.get_rumble())


func _unhandled_key_input(event: InputEvent) -> void:
	if not event.is_pressed() or event.is_echo():
		return
	match (event as InputEventKey).physical_keycode:
		KEY_ESCAPE:
			leave()
		KEY_F3:
			smear = not smear
			$Hud.show_note("Rozmazání země je %s." % ("zapnuté" if smear else "vypnuté"))


func _notification(what: int) -> void:
	if what == NOTIFICATION_WM_CLOSE_REQUEST:
		leave()


# Ends the game once the sound has faded out. Only the audio thread lets go of a stopped sound, so what it still holds
# when Godot ends is never freed.
func leave(exit_code := 0) -> void:
	if _leaving:
		return
	_leaving = true
	_exit_code = exit_code
	if sound.has_stream_playback():
		_fading = weakref(sound.get_stream_playback())
		_fading_since = Time.get_ticks_msec()
		sound.stop()


func _exit_tree() -> void:
	Picture.release()
	sound.stop()
	host.close()
	if not _leaving:
		# Something else ends the game, and the audio thread may still fade the sound out.
		OS.delay_msec(80)


# Brings the scene to the latest state of the simulation.
func show_frame() -> void:
	host.refresh()
	camera.transform = host.get_camera()
	camera.fov = host.get_camera_fov()
	set_pixel()
	var strength := smoothstep(40, 100, absf(host.get_speed_kmh())) if smear else 0.0
	terrain.set_look("smear", host.get_velocity() * EXPOSURE * strength)
	terrain.update(host, camera.position)
	clods.update(host)


# Tells everything that keeps a least width in the picture how much one drawn pixel covers. Call it when the field of
# view has changed.
func set_pixel() -> void:
	var angle := Picture.pixel_angle(camera.fov, get_window().size.y, get_viewport().scaling_3d_scale)
	$Roadside.set_pixel(angle)
	$Truck.spray.set_pixel(angle)


# A comparison must not go on with another upscaler than the one it is meant to show.
func _check_picture() -> void:
	if camera.compositor and Picture.used():
		Picture.unwatch(camera)
	if _complained or not Picture.complaint():
		return
	_complained = true
	if options.has("shot") or options.has("check") or options.has("measure"):
		_fail(Picture.complaint())
	else:
		$Hud.show_note(Picture.complaint())


# A hidden window is not drawn, and waiting for its picture would never end.
func _expect_pictures(delta: float) -> void:
	# One long step is a busy simulation and not a hidden window.
	_without_picture += minf(delta, 0.1)
	if Engine.get_frames_drawn() != _pictures:
		_pictures = Engine.get_frames_drawn()
		_without_picture = 0
	elif _without_picture > LONGEST_WITHOUT_PICTURE:
		_without_picture = 0
		_fail("no picture could be drawn, is the window hidden?")


func _build_tools(vehicle: Dictionary) -> void:
	controls = Controls.new()
	add_child(controls)
	var tuning := Tuning.new(host, options.get("settings", Tuning.FILE))
	var played := not (options.has("replay") or options.has("shot") or options.has("check"))
	if played:
		tuning.load_file()
	$Hud.watch(host, controls, tuning, vehicle["drivetrain"]["limit_rpm"], played)
	var shown: PackedStringArray = options.get("show", "hint" if played else "").split(",")
	if "panel" in shown:
		$Hud.toggle_panel()
	if "graph" in shown:
		$Hud.toggle_graph()
	if "hint" in shown:
		$Hud.show_hint()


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
	var cell := float(far_material.get_shader_parameter("tile_size")) / int(far_material.get_shader_parameter("tile_cells"))
	terrain.set_look("map_cell", cell)
	$Truck.spray.spray.set_ground(map, far_material.get_shader_parameter("map_origin"), cell)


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
		leave(1)
