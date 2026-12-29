# godot --headless --path hosts/godot/project --script res://tests/test_tools.gd -- --settings=<file that may be replaced>
# The display, the tuning panel, the keyboard and a gamepad in the real scene. The gamepad is made of simulated
# events, so this says nothing about how a real one is recognised.
extends SceneTree

const PAD := 0
const CZECH_LETTERS := "áčďéěíňóřšťúůýžÁČĎÉĚÍŇÓŘŠŤÚŮÝŽ"

var failures := 0
var settings := ""
var main: Node3D
var hud: CanvasLayer


func _initialize() -> void:
	settings = OS.get_cmdline_user_args()[0].trim_prefix("--settings=")
	# The window of a headless run stays at 64 x 64, which leaves no room to click on anything.
	root.content_scale_mode = Window.CONTENT_SCALE_MODE_CANVAS_ITEMS
	root.content_scale_size = Vector2i(1600, 900)
	DirAccess.remove_absolute(settings)
	DirAccess.remove_absolute(settings + ".bad")
	await start()
	await display()
	await panel()
	await typing()
	await key_held_before_typing()
	await focus()
	await gamepad()
	await saved_values()
	await saved_values_after_a_replay()
	if failures:
		print("test_tools: %d failed" % failures)
		quit(1)
		return
	print("test_tools: all passed")
	tap(KEY_ESCAPE)
	await wait(1)
	print("failed: Esc quits")
	quit(1)


func start(replay := "") -> void:
	if main:
		main.free()
	main = (load("res://scenes/main.tscn") as PackedScene).instantiate()
	if replay:
		main.options["replay"] = replay
	root.add_child(main)
	hud = main.get_node("Hud")
	await wait(0.3)


func display() -> void:
	var host: DtHost = main.host
	for font: Font in [hud._text_font, hud._number_font]:
		for letter in CZECH_LETTERS:
			expect(font.has_char(letter.unicode_at(0)), "%s has %s" % [font.get_font_name(), letter])
	expect(hud.hint.get_parent().modulate.a == 1, "the keys are shown at the start")
	hud._process(hud.HINT_SECONDS)
	expect(hud.hint.get_parent().modulate.a == 0, "the keys fade")
	tap(KEY_F1)
	await wait(0.1)
	expect(hud.hint.get_parent().modulate.a == 1, "F1 shows the keys")
	expect("uzávěrka" in hud.hint.text, "the keys are explained in Czech")

	expect(not hud.graph.is_visible_in_tree(), "the graph is hidden at the start")
	tap(KEY_F2)
	key(KEY_W, true)
	await wait(1.5)
	expect(hud.graph.is_visible_in_tree(), "F2 shows the graph")
	expect(hud.graph.speed.size() > 20 and hud.graph.speed[-1] > 5, "the graph has the speed")
	expect(hud.speed.text.to_int() > 5 and hud.gear.text.to_int() > 0, "speed %s, gear %s" % [hud.speed.text, hud.gear.text])
	expect(hud.rpm.text.ends_with("ot/min"), hud.rpm.text)
	key(KEY_W, false)

	tap(KEY_Q)
	await wait(0.1)
	expect(main.controls.low_range and hud.low_range.get_meta("on"), "Q shows low range")
	expect(not hud.diff_lock.get_meta("on"), "Q leaves the lock alone")
	tap(KEY_Q)
	tap(KEY_E)
	await wait(0.1)
	expect(not main.controls.low_range and main.controls.diff_lock, "Q again takes it back, E locks")
	tap(KEY_E)
	await wait(0.1)


func panel() -> void:
	expect(not hud.panel.visible, "the panel is hidden at the start")
	tap(KEY_TAB)
	await wait(0.1)
	expect(hud.panel.visible, "Tab opens the panel")
	expect(hud.panel.rows.size() == main.host.get_tunables().size(), "every tunable has a slider")
	for id: String in hud.panel.MAIN:
		expect(hud.panel.rows.has(id), "the core still has " + id)
	for item: Dictionary in main.host.get_tunables():
		expect(hud.panel.GROUP_TITLES.has(item["group"]), "the group %s has a Czech title" % item["group"])
		expect(is_equal_approx(hud.panel.rows[item["id"]]["slider"].value, item["value"]), "the slider shows " + item["id"])

	key(KEY_W, true)
	key(KEY_RIGHT, true)
	await wait(0.6)
	expect(await works(0.4), "the truck drives while the panel is open")
	expect(main.host.get_wheel_state(0)["steer_angle"] > 0.05, "the arrows steer and do not move a slider")
	expect(main.host.get_tunables().all(func(item: Dictionary) -> bool: return not hud.panel.tuning.is_changed(item["id"])),
			"driving changes no value")
	key(KEY_W, false)
	key(KEY_RIGHT, false)

	hud.panel.rows["audio.engine"]["slider"].value = 0.5
	expect(is_equal_approx(core_value("audio.engine"), 0.5), "a slider changes the core")
	expect("1 hodnota se liší" in hud.panel.state.text, hud.panel.state.text)
	hud.panel.rows["camera.distance"]["slider"].value = 9
	hud.panel.rows["camera.distance"]["reset"].pressed.emit()
	expect(is_equal_approx(core_value("camera.distance"), 5.9), "one value can be reset")
	hud.panel.rows["camera.distance"]["slider"].value = 9
	hud.panel.reset_all.pressed.emit()
	expect(is_equal_approx(core_value("camera.distance"), 5.9) and is_equal_approx(core_value("audio.engine"), 1),
			"all values can be reset")
	expect(hud.panel.reset_all.disabled, "nothing is left to reset")


func typing() -> void:
	await click(hud.panel.search)
	expect(hud.panel.search.is_editing(), "a click starts typing")
	for letter: String in "wsad":
		key(OS.find_keycode_from_string(letter.to_upper()), true, letter)
	await wait(0.8)
	expect(hud.panel.search.text == "wsad", "the letters are typed: " + hud.panel.search.text)
	expect(main.host.get_engine_load() < 0.1, "typing W does not drive")
	expect(absf(main.host.get_wheel_state(0)["steer_angle"]) < 0.02, "typing D does not steer")
	for letter: String in "wsad":
		key(OS.find_keycode_from_string(letter.to_upper()), false, letter)
	expect(hud.panel._nothing.visible, "nothing is called wsad")
	motion(JOY_AXIS_TRIGGER_RIGHT, 1)
	expect(await works(0.5), "a gamepad drives while a name is typed")
	motion(JOY_AXIS_TRIGGER_RIGHT, 0)

	hud.panel.search.text = "BRZDA prednosti"
	hud.panel.search.text_changed.emit("SILA brzd")
	expect(hud.panel.rows["vehicle.brake_torque_nm"]["root"].is_visible_in_tree(), "the search ignores accents and case")
	expect(not hud.panel.rows["audio.engine"]["root"].visible, "the search hides the rest")
	hud.panel.search.text_changed.emit("viscosity")
	expect(hud.panel.rows["wet_mud.viscosity_pa_s"]["root"].is_visible_in_tree(), "the search opens the groups")
	hud.panel.search.text_changed.emit("")

	tap(KEY_ESCAPE)
	await wait(0.2)
	expect(not main.controls.is_typing(), "Esc ends typing and not the game")

	var field: LineEdit = hud.panel.rows["camera.distance"]["field"]
	await click(field)
	field.text = "7,5"
	tap(KEY_ENTER)
	await wait(0.1)
	expect(is_equal_approx(core_value("camera.distance"), 7.5), "a value can be typed with a comma: %s" % core_value("camera.distance"))
	expect(not main.controls.is_typing(), "Enter ends typing")
	await click(field)
	field.text = "nesmysl"
	tap(KEY_TAB)
	await wait(0.1)
	expect(not hud.panel.visible and not main.controls.is_typing(), "Tab closes the panel while typing")
	expect(is_equal_approx(core_value("camera.distance"), 7.5) and field.text == "7,5", "nonsense is refused")
	hud.panel.tuning.reset_all()


func key_held_before_typing() -> void:
	tap(KEY_TAB)
	hud.panel.search.text = ""
	await wait(0.1)
	key(KEY_W, true, "w")
	await click(hud.panel.search)
	expect(hud.panel.search.is_editing(), "a click starts typing while W is held")
	for i in 4:
		key(KEY_W, true, "w", true)
	expect(hud.panel.search.text == "", "W held since before is not typed: " + hud.panel.search.text)
	key(KEY_W, false, "w")
	key(KEY_W, true, "w")
	key(KEY_W, true, "w", true)
	expect(hud.panel.search.text == "ww", "W pressed again is typed and repeats: " + hud.panel.search.text)
	hud.panel.search.text = ""
	hud.panel.search.text_changed.emit("")
	await wait(0.1)
	var field: LineEdit = hud.panel.rows["audio.engine"]["field"]
	await click(field)
	expect(field.is_editing(), "a click moves on to another field")
	var before := field.text
	key(KEY_W, true, "w", true)
	expect(field.text == before, "a key held in one field is not typed into the next: " + field.text)
	key(KEY_W, false, "w")
	tap(KEY_TAB)
	await wait(0.1)


func focus() -> void:
	for code: Key in [KEY_W, KEY_D, KEY_SPACE]:
		key(code, true)
	await wait(0.6)
	expect(await works(0.3) and main.host.get_wheel_state(0)["steer_angle"] > 0.05, "W and D work")
	main.propagate_notification(Node.NOTIFICATION_APPLICATION_FOCUS_OUT)
	await wait(0.8)
	expect(main.host.get_engine_load() < 0.1, "losing the focus lets go of the throttle")
	expect(absf(main.host.get_wheel_state(0)["steer_angle"]) < 0.02, "losing the focus lets go of the steering")
	for code: Key in [KEY_W, KEY_D, KEY_SPACE]:
		key(code, false)
	main.propagate_notification(Node.NOTIFICATION_APPLICATION_FOCUS_IN)

	motion(JOY_AXIS_TRIGGER_RIGHT, 1)
	motion(JOY_AXIS_LEFT_X, 1)
	expect(await works(0.5), "the trigger drives")
	main.controls.vibrate(Vector2(0.6, 0.3))
	main.propagate_notification(Node.NOTIFICATION_APPLICATION_FOCUS_OUT)
	expect(Input.get_joy_vibration_strength(PAD) == Vector2.ZERO, "losing the focus stops the vibration")
	await wait(0.5)
	expect(main.host.get_engine_load() < 0.1, "losing the focus lets go of the trigger")
	expect(absf(main.host.get_wheel_state(0)["steer_angle"]) < 0.02, "losing the focus lets go of the stick")
	main.propagate_notification(Node.NOTIFICATION_APPLICATION_FOCUS_IN)
	motion(JOY_AXIS_TRIGGER_RIGHT, 0)
	motion(JOY_AXIS_LEFT_X, 0)


func gamepad() -> void:
	var controls: Node = main.controls
	tap(KEY_W)
	expect(controls.device == controls.KEYBOARD, "a key makes the keyboard active")
	motion(JOY_AXIS_LEFT_X, 0.1)
	Input.flush_buffered_events()
	expect(controls.device == controls.KEYBOARD, "a stick that is off its centre does not take over")
	motion(JOY_AXIS_TRIGGER_RIGHT, 0.5)
	motion(JOY_AXIS_LEFT_X, 0.05)
	await wait(0.4)
	expect(controls.device == PAD, "the trigger makes the gamepad active")
	expect("R2" in hud.hint.text, "the keys shown are those of the gamepad")
	expect(absf(main.host.get_engine_load() - 0.48) < 0.03, "half a trigger is half the throttle: %.2f" % main.host.get_engine_load())
	expect(absf(main.host.get_wheel_state(0)["steer_angle"]) < 0.01, "the dead zone holds the wheels straight")
	expect(controls.shaped(1, 0.08, 1.6) == 1 and controls.shaped(-1, 0.08, 1.6) == -1, "the ends of the stick are full lock")
	expect(controls.shaped(0.5, 0.08, 1.6) < 0.35, "the curve is gentle around the centre")
	motion(JOY_AXIS_LEFT_X, -1)
	await wait(0.2)
	expect(main.host.get_wheel_state(0)["steer_angle"] < -0.3, "the stick to the left turns to the left")
	motion(JOY_AXIS_LEFT_X, 0)
	motion(JOY_AXIS_TRIGGER_RIGHT, 0)
	motion(JOY_AXIS_TRIGGER_LEFT, 1)
	await wait(2.5)
	expect(absf(main.host.get_speed_kmh()) < 2, "the left trigger stops the truck and does not back up: %.1f" % main.host.get_speed_kmh())
	motion(JOY_AXIS_TRIGGER_LEFT, 0)
	button(JOY_BUTTON_LEFT_SHOULDER, true)
	motion(JOY_AXIS_TRIGGER_RIGHT, 0.6)
	await wait(1.0)
	expect(main.host.get_gear() == -1 and hud.gear.text == "R", "L1 backs up")
	button(JOY_BUTTON_LEFT_SHOULDER, false)
	motion(JOY_AXIS_TRIGGER_RIGHT, 0)
	for pair: Array in [[JOY_BUTTON_X, "low_range"], [JOY_BUTTON_B, "diff_lock"]]:
		button(pair[0], true)
		await wait(0.1)
		button(pair[0], false)
		await wait(0.1)
		expect(controls.get(pair[1]), "a button switches " + pair[1])
	var before: float = main.camera.position.distance_to(main.host.get_body().origin)
	button(JOY_BUTTON_Y, true)
	await wait(0.3)
	button(JOY_BUTTON_Y, false)
	expect(main.camera.position.distance_to(main.host.get_body().origin) < before - 2, "a button changes the camera")

	controls.set_process(false)
	main.set_process(false)
	controls._next_rumble = 0
	controls.vibrate(Vector2(0.6, 0.3))
	expect(Input.get_joy_vibration_strength(PAD).is_equal_approx(Vector2(0.3, 0.6)),
			"the slow motor is the strong one: %s" % Input.get_joy_vibration_strength(PAD))
	controls.vibrate(Vector2.ZERO)
	expect(Input.get_joy_vibration_strength(PAD) == Vector2.ZERO, "the vibration stops")
	main.set_process(true)
	motion(JOY_AXIS_TRIGGER_RIGHT, 1)
	await wait(0.2)
	Input.joy_connection_changed.emit(PAD, false)
	await wait(0.5)
	expect(controls.device == controls.KEYBOARD and main.host.get_engine_load() < 0.1, "a gamepad that disconnects lets go")
	motion(JOY_AXIS_TRIGGER_RIGHT, 0)


func saved_values() -> void:
	hud.panel.rows["tire.wet_grip"]["slider"].value = 5
	await wait(0.9)
	expect("wet_grip" in FileAccess.get_file_as_string(settings), "a change is saved by itself")
	hud.panel.rows["camera.fov_slow"]["slider"].value = 70
	await start()
	expect(is_equal_approx(core_value("tire.wet_grip"), 5), "the saved value returns at the next start")
	expect(is_equal_approx(core_value("camera.fov_slow"), 70), "a change right before the end is saved too")
	expect("2 hodnoty se liší" in hud.note.text, "a note tells about it: " + hud.note.text)
	hud.panel.tuning.reset_all()
	await start()
	expect(is_equal_approx(core_value("tire.wet_grip"), 2.9) and hud.note.text == "", "a reset is saved too")

	write('{"values": {"tire.wet_grip": 1e9, "no.such": 1, "tire.lift": "x", "tire.suction": null}}')
	await start()
	expect(is_equal_approx(core_value("tire.wet_grip"), 8), "a value outside the range is limited")
	expect("3 hodnoty" in hud.note.text, "what cannot be used is reported: " + hud.note.text)
	for damaged: String in ["{", "[]", "", '{"values": 3}']:
		write(damaged)
		await start()
		expect("nejde přečíst" in hud.note.text, "a damaged file is reported: " + damaged)
		expect(FileAccess.file_exists(settings + ".bad"), "a damaged file is kept aside")
		expect(is_equal_approx(core_value("tire.wet_grip"), 2.9), "the game starts with the defaults")


func saved_values_after_a_replay() -> void:
	var recording := settings.get_base_dir().path_join("short.rec")
	var host := DtHost.new()
	expect(host.open(ProjectSettings.globalize_path("res://").path_join("../../../data").simplify_path(), "test_area", "race_truck", 1)
			and host.record(recording), "a recording can be made " + host.get_last_error())
	host.step(24)
	host.record("")
	host.free()
	var saved := '{"values": {"tire.wet_grip": 5.0, "camera.fov_slow": 70.0}}'
	write(saved)
	await start(recording)
	await wait(0.3)
	expect(is_equal_approx(core_value("tire.wet_grip"), 2.9), "a replay does not use the saved values")
	hud.panel.rows["audio.engine"]["slider"].value = 0.5
	expect(is_equal_approx(core_value("audio.engine"), 0.5), "sliders work after a replay")
	hud.panel.rows["camera.fov_slow"]["slider"].value = 60
	hud.panel.rows["camera.fov_slow"]["reset"].pressed.emit()
	await wait(0.9)
	await start()
	expect(is_equal_approx(core_value("tire.wet_grip"), 5), "a change after a replay keeps the values saved before")
	expect(is_equal_approx(core_value("audio.engine"), 0.5), "a change after a replay is saved")
	expect(not hud.panel.tuning.is_changed("camera.fov_slow"), "a reset after a replay is saved")

	write("{")
	await start(recording)
	await wait(0.3)
	hud.panel.rows["audio.engine"]["slider"].value = 0.5
	await wait(0.9)
	expect(FileAccess.get_file_as_string(settings + ".bad") == "{", "a damaged file is kept aside after a replay too")
	hud.panel.tuning.reset_all()


# The engine has no load for a moment while the gearbox shifts.
func works(load: float) -> bool:
	for i in 100:
		if main.host.get_engine_load() > load:
			return true
		await wait(0.01)
	return false


func write(text: String) -> void:
	hud.panel.tuning.unsaved = false
	var file := FileAccess.open(settings, FileAccess.WRITE)
	file.store_string(text)


func core_value(id: String) -> float:
	for item: Dictionary in main.host.get_tunables():
		if item["id"] == id:
			return item["value"]
	return NAN


func click(control: Control) -> void:
	var event := InputEventMouseButton.new()
	event.position = control.get_viewport().get_screen_transform() * control.get_global_rect().get_center()
	event.global_position = event.position
	event.button_index = MOUSE_BUTTON_LEFT
	for pressed: bool in [true, false]:
		event.pressed = pressed
		Input.parse_input_event(event.duplicate())
	await wait(0.1)


func tap(code: Key) -> void:
	key(code, true)
	key(code, false)


func key(code: Key, pressed: bool, letter := "", repeated := false) -> void:
	var event := InputEventKey.new()
	event.physical_keycode = code
	event.keycode = code
	event.unicode = letter.unicode_at(0) if letter else 0
	event.pressed = pressed
	event.echo = repeated
	Input.parse_input_event(event)
	Input.flush_buffered_events()


func button(index: JoyButton, pressed: bool) -> void:
	var event := InputEventJoypadButton.new()
	event.device = PAD
	event.button_index = index
	event.pressed = pressed
	Input.parse_input_event(event)


func motion(axis: JoyAxis, value: float) -> void:
	var event := InputEventJoypadMotion.new()
	event.device = PAD
	event.axis = axis
	event.axis_value = value
	Input.parse_input_event(event)


func wait(seconds: float) -> void:
	await create_timer(seconds).timeout


func expect(condition: bool, what: String) -> void:
	if not condition:
		failures += 1
		print("failed: ", what)
