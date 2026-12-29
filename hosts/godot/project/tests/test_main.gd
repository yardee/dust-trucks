# godot --headless --path hosts/godot/project --script res://tests/test_main.gd
# Plays the real scene with pressed keys for a few seconds.
extends SceneTree

var failures := 0


func _initialize() -> void:
	var main: Node3D = (load("res://scenes/main.tscn") as PackedScene).instantiate()
	root.add_child(main)
	await process_frame
	var host: DtHost = main.host
	expect(main.running, "the game runs")
	expect(main.terrain.get_drawn_tiles() > 500, "the ground is drawn")
	expect(main.get_node("Sound").playing, "the sound plays")
	expect(main.get_node("Truck").parts.body.find_child("body_paint", true, false) != null, "the truck comes from its model")

	key(KEY_W, true)
	await wait(1.5)
	expect(host.get_speed_kmh() > 10, "W drives: %.1f km/h" % host.get_speed_kmh())
	expect(host.get_engine_load() > 0.5, "the engine works")

	var before := camera_distance(main)
	key(KEY_C, true)
	await wait(0.2)
	key(KEY_C, false)
	await wait(0.3)
	expect(camera_distance(main) < before - 2, "C changes to the camera on the bonnet")

	# The key stays down, as it does when another window comes to the front.
	main.propagate_notification(Node.NOTIFICATION_APPLICATION_FOCUS_OUT)
	await wait(0.8)
	expect(host.get_engine_load() < 0.1, "losing the focus lets go of W, engine load %.2f" % host.get_engine_load())
	main.propagate_notification(Node.NOTIFICATION_APPLICATION_FOCUS_IN)
	await wait(0.8)
	expect(host.get_engine_load() > 0.5, "with the focus W works again")

	expect(main.get_node("Roadside").tufts > 1000, "grass stands beside the lane")
	expect(main.smear, "fast ground is blurred")
	key(KEY_F3, true)
	await wait(0.1)
	key(KEY_F3, false)
	expect(not main.smear, "F3 switches that off")
	await wait(0.1)
	var smear: Vector3 = main.terrain.far_material.get_shader_parameter("smear")
	expect(smear == Vector3.ZERO, "the ground is sharp then: %s" % smear)

	main.free()
	print("test_main: %s" % ("all passed" if failures == 0 else "%d failed" % failures))
	quit(1 if failures else 0)


func camera_distance(main: Node3D) -> float:
	return main.camera.position.distance_to(main.host.get_body().origin)


func key(code: Key, pressed: bool) -> void:
	var event := InputEventKey.new()
	event.physical_keycode = code
	event.pressed = pressed
	Input.parse_input_event(event)


func wait(seconds: float) -> void:
	await create_timer(seconds).timeout


func expect(condition: bool, what: String) -> void:
	if not condition:
		failures += 1
		print("failed: ", what)
