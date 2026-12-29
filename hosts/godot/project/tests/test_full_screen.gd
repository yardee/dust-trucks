# godot --path hosts/godot/project --resolution 960x540 --script res://tests/test_full_screen.gd -- --settings=<file>
extends SceneTree

var failures := 0


func _initialize() -> void:
	root.add_child((load("res://scenes/main.tscn") as PackedScene).instantiate())
	await create_timer(0.5).timeout
	var before := root.size
	await press_f11()
	var screen := DisplayServer.screen_get_size()
	expect(root.mode == Window.MODE_FULLSCREEN, "F11 switches to the full screen")
	# The strip beside the camera housing of a MacBook stays black.
	expect(root.size.x == screen.x and root.size.y > screen.y * 0.95, "%s of %s are used" % [root.size, screen])
	expect(drawn() == root.size, "%s are drawn in a window of %s" % [drawn(), root.size])
	var full := drawn()
	await press_f11()
	expect(root.mode == Window.MODE_WINDOWED and root.size == before, "F11 returns to %s, now %s" % [before, root.size])
	expect(drawn() == before, "%s are drawn in a window of %s" % [drawn(), before])
	print("test_full_screen: %s, %s drawn of %s" % ["all passed" if failures == 0 else "%d failed" % failures, full, screen])
	quit(1 if failures else 0)


func press_f11() -> void:
	var event := InputEventKey.new()
	event.physical_keycode = KEY_F11
	event.pressed = true
	Input.parse_input_event(event)
	await create_timer(1.0).timeout


func drawn() -> Vector2i:
	return root.get_texture().get_image().get_size()


func expect(condition: bool, what: String) -> void:
	if not condition:
		failures += 1
		print("failed: ", what)
