# godot [--headless] --path hosts/godot/project --script res://tests/test_loading.gd -- --settings=<file>
# The simulation and the sound wait for the first picture of the scene, which takes seconds when the shaders are new.
extends SceneTree

var failures := 0
var main: Node3D
var pictures: Array[Dictionary] = []


func _initialize() -> void:
	main = (load("res://scenes/main.tscn") as PackedScene).instantiate()
	if DisplayServer.get_name() == "headless":
		await without_pictures()
	else:
		await with_pictures()
	print("test_loading: %s" % ("all passed" if failures == 0 else "%d failed" % failures))
	main.leave(1 if failures else 0)


func without_pictures() -> void:
	main.waits_for_pictures = true
	root.add_child(main)
	await create_timer(0.5).timeout
	expect(not main.running and not main.sound.playing, "nothing starts before a picture was drawn")
	expect(main.get_node("Hud").loading.visible, "a text tells that the game loads")
	main.free()

	main = (load("res://scenes/main.tscn") as PackedScene).instantiate()
	root.add_child(main)
	await process_frame
	expect(main.running and not main.get_node("Hud").loading.visible, "without a window nothing waits for a picture")


func with_pictures() -> void:
	RenderingServer.frame_post_draw.connect(func() -> void:
		pictures.append({"loading": main.get_node("Hud").loading.visible, "scene": not root.disable_3d,
				"running": main.running, "sound": main.sound.playing, "at": Time.get_ticks_msec()}))
	root.add_child(main)
	while not main.running and pictures.size() < 200:
		await process_frame
	expect(not pictures.is_empty() and pictures[0]["loading"] and not pictures[0]["scene"], "the first picture is the text")
	var scene := pictures.filter(func(p: Dictionary) -> bool: return p["scene"])
	expect(not scene.is_empty() and scene[0]["loading"] and not scene[0]["running"] and not scene[0]["sound"],
			"nothing runs before the scene was drawn")
	await create_timer(0.5).timeout
	expect(not main.get_node("Hud").loading.visible and main.sound.playing, "then the text goes and the sound plays")
	if not scene.is_empty():
		var shown := (Time.get_ticks_msec() - int(scene[0]["at"])) / 1000.0
		expect(main.host.get_time() > 0.2 and main.host.get_time() <= shown,
				"%.2f s simulated in %.2f s since the first picture" % [main.host.get_time(), shown])


func expect(condition: bool, what: String) -> void:
	if not condition:
		failures += 1
		print("failed: ", what)
