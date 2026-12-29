# Looks at the ground after a drive from many places in front of a glaring background and counts the pixels that
# show it. Every gap between two tiles or two rings lets it through.
extends Node

const GLARE := Color(1, 0, 1)
# The far mesh ends about 1000 m away.
const FARTHEST := 900.0

var main: Node3D
var camera: Camera3D
var worst := 0


func _ready() -> void:
	main = get_parent()
	camera = main.camera
	main.get_node("Hud").visible = false
	for node: String in ["Truck", "Clods", "Rocks", "Roadside"]:
		main.get_node(node).visible = false
	var environment: Environment = main.get_node("Environment").environment
	environment.background_mode = Environment.BG_COLOR
	environment.background_color = GLARE
	environment.ambient_light_source = Environment.AMBIENT_SOURCE_COLOR
	environment.ambient_light_color = Color.WHITE
	environment.reflected_light_source = Environment.REFLECTION_SOURCE_DISABLED
	environment.tonemap_mode = Environment.TONE_MAPPER_LINEAR
	environment.fog_enabled = false
	DisplayServer.window_set_vsync_mode(DisplayServer.VSYNC_DISABLED)

	var host: DtHost = main.host
	host.step(roundi(float(main.options["seconds"]) * 240))
	host.refresh()
	var truck := host.get_body().origin
	var total := 0
	var views := 0
	# Ruts cross the borders of the rings at 15, 30, 60 and 120 m behind the truck.
	for place: Vector3 in [Vector3(0, 1.8, 3), Vector3(0.7, 1.2, 14.3), Vector3(-0.6, 1.5, 47), Vector3(2, 6, 95),
			Vector3(63, 1.6, 30), Vector3(-55, 3, 20)]:
		for direction in 4:
			var from := Vector3(truck.x, 0, truck.z) + place
			camera.position = from
			camera.rotation = Vector3(deg_to_rad(-14), TAU * direction / 4.0 + 0.1, 0)
			camera.fov = 75
			total += await _count(true)
			views += 1
	camera.position = truck + Vector3(0, 90, 60)
	camera.look_at(truck)
	total += await _count(true)
	# 170 km/h at 60 pictures per second. The rings have to keep up although a picture takes only so many tiles.
	camera.position = Vector3(-60, 3, 200)
	camera.rotation = Vector3(deg_to_rad(-20), 0.3, 0)
	main.terrain.update(host, camera.position)
	var slowest := 1000
	for i in 150:
		camera.position += Vector3(0, 0, -0.79)
		if i % 15 == 14:
			total += await _count(true)
			views += 1
		else:
			main.terrain.update(host, camera.position)
			slowest = mini(slowest, 64 - main.terrain.get_received_tiles())
	print("holes: %d pixels in %d views, %d at most in one; room for %d more tiles at 170 km/h" % [total, views + 1, worst, slowest])

	# Pulls the far mesh away from the rings to prove that a gap would be found.
	main.terrain.set_look("near_radius", 135.0)
	camera.position = truck + Vector3(0, 90, 60)
	camera.look_at(truck + Vector3(0, 0, -60))
	var control := await _count(false)
	if control == 0:
		print("the check does not see a gap that is there")
	get_tree().quit(0 if total == 0 and control > 0 else 1)


func _count(keep_worst: bool) -> int:
	main.terrain.update(main.host, camera.position)
	await RenderingServer.frame_post_draw
	await RenderingServer.frame_post_draw
	var image := get_viewport().get_texture().get_image()
	image.convert(Image.FORMAT_RGBA8)
	var bytes := image.get_data()
	var size := image.get_size()
	var count := 0
	var last := Vector2i()
	for y in size.y:
		# A row is level when the camera is not tilted sideways; its middle lies lowest.
		var ray := camera.project_ray_normal(Vector2(0, y + 0.5))
		if ray.y >= 0 or camera.position.y / -ray.y > FARTHEST:
			continue
		for x in size.x:
			if bytes.decode_u32((y * size.x + x) * 4) == 0xffff00ff:
				count += 1
				last = Vector2i(x, y)
	if keep_worst and count > 0:
		print("%d pixels at %s looking to %s, the last at %s towards %s" % [count, camera.position, camera.rotation_degrees,
				last, camera.project_position(last, 1) - camera.position])
	if keep_worst and count > worst:
		worst = count
		if main.options.has("save"):
			image.save_png(main.options["save"])
	return count
