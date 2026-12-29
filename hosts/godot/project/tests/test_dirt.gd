# godot --headless --path hosts/godot/project --script res://tests/test_dirt.gd -- <data folder>
# Drives the truck through the mud and looks at what sticks to it and what flies around it.
extends SceneTree

const TICKS := 4

var failures := 0


func _initialize() -> void:
	var data := OS.get_cmdline_user_args()[0]
	var host := DtHost.new()
	root.add_child(host)
	expect(host.open(data, "test_area", "race_truck", 1), "the test area opens " + host.get_last_error())
	host.refresh()
	var truck := Node3D.new()
	truck.set_script(load("res://scripts/truck.gd"))
	root.add_child(truck)
	truck.build(host, JSON.parse_string(FileAccess.get_file_as_string(data.path_join("vehicles/race_truck.json"))))
	var dirt: DtDirt = truck.dirt.dirt
	var spray: DtSpray = truck.spray.spray
	var box := AABB(dirt.get_box_position(), dirt.get_box_size())
	expect(box.has_point(Vector3(0, 0, -2)) and box.has_point(Vector3(1, 0, 1.4)), "the box holds the body: %s" % box)
	expect(dirt.get_mean_thickness() == 0 and spray.get_count() == 0, "the truck is clean at the start")

	drive(host, 105, 1500)
	expect(dirt.get_mean_thickness() < 0.002, "gravel leaves no mud: %.4f" % dirt.get_mean_thickness())
	expect(spray.get_count() > 50, "gravel gives off dust: %d pieces" % spray.get_count())
	drive(host, 85, 300)
	expect(spray.get_count() > 1000, "mud flies: %d pieces" % spray.get_count())
	drive(host, 60, 300)
	var thickness := dirt.get_mean_thickness()
	expect(thickness > 0.02, "mud sticks to the body: %.4f" % thickness)
	for i in 4:
		var wheel := dirt.get_wheel_dirt(i)
		expect(wheel.x > 0.4 and wheel.y > 0.4, "wheel %d is covered with wet mud: %s" % [i, wheel])
		expect(absf(wheel.w - host.get_wheel_state(i)["tread_fill"]) < 0.05, "the tread is as full as in the core: %s" % wheel)
	drive(host, -60, 600)
	expect(dirt.get_mean_thickness() > 0.3 * thickness, "mud stays on: %.4f" % dirt.get_mean_thickness())

	for press in 2:
		host.set_input(0, 0, 0, 0, Vector2.ZERO, DtHost.BUTTON_RESET, false)
		step(host, 5)
		host.set_input(0, 0, 0, 0, Vector2.ZERO, 0, false)
		step(host, 5)
	expect(host.get_body().origin.distance_to(Vector3(0, 0.65, 250)) < 1, "the truck is back at the start: %s" % host.get_body().origin)
	expect(dirt.get_mean_thickness() < 0.0001 and dirt.get_wheel_dirt(0).x < 0.01, "the start cleans the truck")

	dust_after_rain(host, truck)

	host.close()
	print("test_dirt: %s" % ("all passed" if failures == 0 else "%d failed" % failures))
	quit(1 if failures else 0)


# The picture shows damp ground and puddles, so the dust has to follow the picture.
func dust_after_rain(host: DtHost, truck: Node3D) -> void:
	var spray: DtSpray = truck.spray.spray
	var shader := FileAccess.get_file_as_string("res://shaders/soil.gdshaderinc") \
			+ FileAccess.get_file_as_string("res://shaders/ground.gdshaderinc")
	for line: String in ["PUDDLES = vec4(0.0, 0.42, 0.34, 0.33);", "TURNED = mat2(vec2(0.788, 0.616), vec2(-0.616, 0.788));",
			"float hollow = 0.45 * patches.b + 0.25 * regions.b + 0.2 * lumps.b + 0.1 * shape.x;",
			"smoothstep(0.62, 0.38, patches.b)", "smoothstep(0.0, 0.035, filling - hollow)"]:
		expect(shader.contains(line), "DtSpray.wetness computes what the shader draws: " + line)
	var wet := 0
	var dry := 0
	for i in 1000:
		var found := spray.wetness(Vector3(fmod(i * 0.37, 12.0) - 6, 0, 110 + 0.14 * i), 3)
		wet += int(found.x > 0.5)
		dry += int(found.x < 0.2)
	expect(wet > 100 and dry > 100, "the lane is wet in places and dry in others: %d, %d of 1000" % [wet, dry])

	var clouds := {}
	for hollow: float in [1.0, 0.0]:
		var noise := Image.create(4, 4, false, Image.FORMAT_RGBA8)
		noise.fill(Color(0.5, 0.5, hollow, 0.5))
		spray.set_noise(noise)
		for press in 2:
			host.set_input(0, 0, 0, 0, Vector2.ZERO, DtHost.BUTTON_RESET, false)
			step(host, 5)
			host.set_input(0, 0, 0, 0, Vector2.ZERO, 0, false)
			step(host, 5)
		drive(host, 130, 1500)
		clouds[hollow] = [spray.get_count_of(2), spray.get_count_of(0)]
	print("dust and drops on dry gravel %s, in puddles %s" % [clouds[1.0], clouds[0.0]])
	expect(clouds[1.0][0] > 50, "dry gravel gives off dust")
	expect(clouds[0.0][0] == 0, "puddles give off none")
	expect(clouds[0.0][1] > clouds[1.0][1] + 100, "but water")


# Full throttle until the truck has passed `until`.
func drive(host: DtHost, until: float, most_frames: int) -> void:
	for i in most_frames:
		if host.get_body().origin.z < until:
			return
		host.set_input(1, 0, 0, 0, Vector2.ZERO, 0, false)
		step(host, 1)
	expect(false, "the truck reaches z = %.0f: %s" % [until, host.get_body().origin])


func step(host: DtHost, frames: int) -> void:
	for i in frames:
		host.step(TICKS)
		host.refresh()


func expect(condition: bool, what: String) -> void:
	if not condition:
		failures += 1
		print("failed: ", what)
