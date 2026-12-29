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

	host.close()
	print("test_dirt: %s" % ("all passed" if failures == 0 else "%d failed" % failures))
	quit(1 if failures else 0)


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
