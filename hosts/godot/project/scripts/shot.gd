# Plays a recording up to a moment, saves a picture and prints the state hash.
#   --view=core (the camera of the game), side, wheel, front_wheel, rear, front, top, back (from ahead of the truck
#   to the ground behind it)
extends Node

const TICKS_PER_FRAME := 4
# Effects that need history, such as particles, get this many pictures before the one that is saved. The dirt on the
# truck needs more: --lead=<s> sets the time shown before.
const LEAD_FRAMES := 90
const Picture := preload("res://scripts/picture.gd")
const CORE := "core"
# Position of the camera and the point it looks at, in the axes of the truck without its tilt.
const VIEWS := {
	"side": [Vector3(5.5, 0.9, 0.3), Vector3(0, -0.1, 0)],
	"wheel": [Vector3(2.7, 0.55, 2.9), Vector3(0.9, -0.3, 1.4)],
	"front_wheel": [Vector3(-2.75, 0.35, -3.3), Vector3(-0.85, -0.2, -1.5)],
	"rear": [Vector3(-3.4, 0.9, 4.8), Vector3(0, 0, 0.4)],
	"back": [Vector3(2.5, 1.6, -9), Vector3(0, -0.6, 6)],
	"front": [Vector3(-3.4, 0.9, -4.6), Vector3(0, 0, -0.4)],
	"top": [Vector3(0, 26, 16), Vector3(0, 0, 4)],
}

var main: Node3D
var camera: Camera3D


func _ready() -> void:
	main = get_parent()
	camera = main.camera
	var view: String = main.options.get("view", CORE)
	if view != CORE and not VIEWS.has(view):
		main._fail("unknown view \"%s\", there are %s" % [view, ", ".join([CORE] + VIEWS.keys())])
		return
	DisplayServer.window_set_vsync_mode(DisplayServer.VSYNC_DISABLED)
	var host: DtHost = main.host
	var ticks := roundi(float(main.options.get("seconds", "0")) * 240)
	var wanted := roundi(float(main.options.get("lead", "0")) * 240 / TICKS_PER_FRAME)
	var lead := mini(maxi(LEAD_FRAMES, wanted), ticks / TICKS_PER_FRAME)
	host.step(ticks - lead * TICKS_PER_FRAME)
	for i in lead:
		host.step(TICKS_PER_FRAME)
		_show()
		await get_tree().process_frame
	_show()
	await RenderingServer.frame_post_draw
	await RenderingServer.frame_post_draw
	if Picture.complaint():
		# main.gd ends the run and says why.
		return
	print("drawn with ", Picture.used())
	var path: String = main.options["shot"]
	var result := get_viewport().get_texture().get_image().save_png(path)
	print("state hash %s at tick %d" % [host.get_state_hash(), host.get_tick()])
	if result != OK:
		printerr("cannot write ", path)
	get_tree().quit(0 if result == OK else 1)


func _show() -> void:
	main.show_frame()
	var view: String = main.options.get("view", CORE)
	if not VIEWS.has(view):
		return
	var body: Transform3D = main.host.get_body()
	var heading := Basis(Vector3.UP, atan2(body.basis.z.x, body.basis.z.z))
	var points: Array = VIEWS[view]
	camera.fov = 45
	camera.look_at_from_position(body.origin + heading * points[0], body.origin + heading * points[1])
	main.set_pixel()
	main.terrain.update(main.host, camera.position)
