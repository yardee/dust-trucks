# The viewer follows the truck into the mud, is put back to the start with it and returns to its ruts. The ground must
# look the same as in a shell that has just started at that moment, also on the far map while the viewer is away.
extends Node

const TICKS_PER_FRAME := 4
# The ruts lie between z = 100 and z = 60. From these places the rings of 30 and 60 m end in them.
const PLACES: Array[float] = [150, 145, 140, 137.5, 135.6, 133, 130, 127, 122, 118, 112, 108, 106.4, 105, 103, 101, 98.5, 96, 93, 90]
# Shading at the edges of tiles depends a little on whether the neighbour has arrived.
const FAINT := 6
const MOST_DIFFERENT := 2000  # of 1.5 million bytes; one row at the edge of a tile is 1300, old ruts are 14000

var main: Node3D
var camera: Camera3D


func _ready() -> void:
	main = get_parent()
	camera = main.camera
	for node: String in ["Hud", "Truck", "Clods", "Rocks", "Roadside"]:
		main.get_node(node).visible = false
	DisplayServer.window_set_vsync_mode(DisplayServer.VSYNC_DISABLED)
	var host: DtHost = main.host
	var ticks := roundi(float(main.options["seconds"]) * 240)
	while host.get_tick() < ticks:
		host.step(mini(TICKS_PER_FRAME, ticks - host.get_tick()))
		main.show_frame()
	# The far map goes to the GPU only twice a second. A timer of the scene would count the long replay as waiting.
	OS.delay_msec(600)
	main.show_frame()
	var far := _far_ruts()
	var hash_before := host.get_state_hash()
	var returned := await _pictures()

	# A replay makes the core send all tiles again.
	if not host.replay(main.options["replay"]):
		printerr(host.get_last_error())
	host.step(ticks)
	host.refresh()
	var untouched: Texture2D = main.terrain.far_material.get_shader_parameter("untouched")
	main.terrain.setup(host, Vector2(240, 900))
	main._remember_ground()
	main.terrain.set_look("untouched", untouched)
	var fresh_far := _far_ruts()
	var lost := 0
	var ruts := 0
	for i in fresh_far.size():
		ruts += int(fresh_far[i] > 50)
		# No closer comparison, because the mud goes on settling where the viewer no longer sees it.
		lost += int(fresh_far[i] > 50 and far[i] <= FAINT)
	var fresh := await _pictures()

	var worst := 0
	var worst_place := 0.0
	for i in PLACES.size():
		var different := _count_different(returned[i], fresh[i])
		if different > MOST_DIFFERENT:
			print("from z = %.1f: %d bytes differ" % [PLACES[i], different])
		if different > worst:
			worst = different
			worst_place = PLACES[i]
			if main.options.has("save"):
				returned[i].save_png(main.options["save"] + "_returned.png")
				fresh[i].save_png(main.options["save"] + "_fresh.png")
	var same_moment: bool = hash_before == host.get_state_hash()
	print("far map: %d of %d cells with ruts are missing" % [lost, ruts])
	print("old ground: at most %d differing bytes in %d views, from z = %.1f%s" % [worst, PLACES.size(), worst_place,
			"" if same_moment else "; the moments differ"])
	get_tree().quit(0 if worst <= MOST_DIFFERENT and same_moment and lost == 0 and ruts > 20 else 1)


# How deep the cells of the far map lie below the untouched ground.
func _far_ruts() -> PackedByteArray:
	var map := RenderingServer.texture_2d_get(main.terrain.far_material.get_shader_parameter("far_surfaces"))
	map.clear_mipmaps()
	var bytes := map.get_data()
	var ruts := PackedByteArray()
	for i in range(3, bytes.size(), 4):
		ruts.append(bytes[i])
	return ruts


func _pictures() -> Array[Image]:
	var pictures: Array[Image] = []
	for z in PLACES:
		camera.look_at_from_position(Vector3(0, 7, z), Vector3(0, 0, z - 67.6))
		camera.fov = 12
		# A picture takes only so many tiles.
		for i in 40:
			main.terrain.update(main.host, camera.position)
		await RenderingServer.frame_post_draw
		await RenderingServer.frame_post_draw
		var picture := get_viewport().get_texture().get_image()
		picture.convert(Image.FORMAT_RGB8)
		pictures.append(picture)
	return pictures


func _count_different(a: Image, b: Image) -> int:
	var one := a.get_data()
	var other := b.get_data()
	var count := 0
	for i in one.size():
		if absi(one[i] - other[i]) > FAINT:
			count += 1
	return count
