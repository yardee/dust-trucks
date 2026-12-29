# godot --headless --path hosts/godot/project --script res://tests/test_picture.gd -- --settings=<file> --out=<folder>
# The options for the picture, what the engine says about them and the report of a measured run.
extends SceneTree

const Picture := preload("res://scripts/picture.gd")
const Sheet := preload("res://scripts/sheet.gd")
const Measure := preload("res://scripts/measure.gd")
# The words of the engine, see _configure_3d_render_buffers in renderer_viewport.cpp.
const OTHER_UPSCALER := "MetalFX temporal upscaling scale is outside limits; scale must be between 0.333333 and 1.000000. Falling back to FSR 2 3D resolution scaling."

var failures := 0
var settings := ""
var out := ""


# Stands for main.gd. Its time is the number of the picture, so a row that is missing or written twice is seen.
class Counter extends Node3D:
	signal left
	var options := {}
	var host := self
	var terrain := self

	func get_time() -> float:
		return Engine.get_process_frames()

	func get_drawn_tiles() -> int:
		return 0

	func leave(_exit_code := 0) -> void:
		left.emit()


func _initialize() -> void:
	for argument in OS.get_cmdline_user_args():
		if argument.begins_with("--settings="):
			settings = argument.trim_prefix("--settings=")
		elif argument.begins_with("--out="):
			out = argument.trim_prefix("--out=")
	unknown_mode_is_refused_and_named()
	scale_outside_limits_is_refused()
	options_reach_the_viewport()
	engine_warning_becomes_complaint()
	other_use_becomes_complaint()
	await csv_has_one_row_per_picture()
	ten_slowest_are_the_slowest()
	missed_refreshes_are_counted()
	sheet_puts_crops_side_by_side()
	await pixel_follows_the_field_of_view()
	await complaint_ends_a_measured_run()
	await drive_is_recorded()
	Picture.release()
	print("test_picture: %s" % ("all passed" if failures == 0 else "%d failed" % failures))
	quit(1 if failures else 0)


func unknown_mode_is_refused_and_named() -> void:
	var view := SubViewport.new()
	for wrong: Array in [["upscale", "dlss"], ["upscale", ""], ["aa", "fxaa"], ["vsync", "maybe"]]:
		var said := Picture.apply(view, {wrong[0]: wrong[1], "scale": "0.5"})
		expect(said == Picture.refusal({wrong[0]: wrong[1]}), "%s=%s is refused: %s" % [wrong[0], wrong[1], said])
		expect(said.contains("--%s=%s" % wrong), "the refusal names %s: %s" % [wrong, said])
	expect(Picture.refusal({"upscale": "dlss"}).contains("mfx_temporal"), "the refusal names what there is")
	expect(view.scaling_3d_scale == 1, "a refused choice changes nothing")
	view.free()


func scale_outside_limits_is_refused() -> void:
	for wrong: String in ["0.2", "0.32", "1.01", "-0.5", "nan", "half", ""]:
		expect(Picture.refusal({"upscale": "mfx_temporal", "scale": wrong}).contains("--scale=" + wrong), "scale %s is refused" % wrong)
	for right: String in ["0.33", "0.67", "1"]:
		expect(Picture.refusal({"upscale": "mfx_temporal", "scale": right}) == "", "scale %s is taken" % right)
	expect(Picture.refusal({}) == "", "nothing has to be chosen")


func options_reach_the_viewport() -> void:
	var view := SubViewport.new()
	root.add_child(view)
	for wanted: Array in [["off", Viewport.SCALING_3D_MODE_BILINEAR], ["mfx_temporal", Viewport.SCALING_3D_MODE_METALFX_TEMPORAL],
			["mfx_spatial", Viewport.SCALING_3D_MODE_METALFX_SPATIAL], ["fsr2", Viewport.SCALING_3D_MODE_FSR2]]:
		var said := Picture.apply(view, {"upscale": wanted[0], "scale": "0.77", "aa": "smaa"})
		expect(view.scaling_3d_mode == wanted[1], "%s is mode %d, not %d" % [wanted[0], wanted[1], view.scaling_3d_mode])
		expect(is_equal_approx(view.scaling_3d_scale, 0.77), "the scale is %f" % view.scaling_3d_scale)
		expect(view.screen_space_aa == Viewport.SCREEN_SPACE_AA_SMAA, "SMAA is on")
		expect(said.contains(wanted[0]) and said.contains("0.77") and said.contains("smaa"), "it says what was asked for: " + said)
	Picture.apply(view, {})
	expect(view.scaling_3d_mode == Viewport.SCALING_3D_MODE_BILINEAR and view.scaling_3d_scale == 1
			and view.screen_space_aa == Viewport.SCREEN_SPACE_AA_DISABLED, "without options the picture is as before")
	view.free()


func engine_warning_becomes_complaint() -> void:
	Picture.apply(root, {})
	expect(Picture.complaint() == "", "no complaint at first: " + Picture.complaint())
	push_warning("Something else.")
	expect(Picture.complaint() == "", "other warnings are not meant")
	var thread := Thread.new()
	thread.start(func() -> void: push_warning(OTHER_UPSCALER))
	thread.wait_to_finish()
	expect(Picture.complaint() == OTHER_UPSCALER, "the warning is kept: " + Picture.complaint())
	Picture.apply(root, {})
	expect(Picture.complaint() == "", "a new choice starts without a complaint")


# The engine warns only once and leaves out a spatial upscaler at full size without a word.
func other_use_becomes_complaint() -> void:
	Picture.apply(root, {"upscale": "mfx_spatial", "scale": "0.5"})
	var size := Vector2i(1600, 900)
	Picture.note_use(Viewport.SCALING_3D_MODE_METALFX_SPATIAL, size / 2, size, Viewport.SCREEN_SPACE_AA_DISABLED)
	expect(Picture.complaint() == "" and Picture.used().contains("mfx_spatial, 800x450 to 1600x900"), "it uses what it should: " + Picture.used())
	Picture.note_use(Viewport.SCALING_3D_MODE_FSR, size / 2, size, Viewport.SCREEN_SPACE_AA_DISABLED)
	expect(Picture.complaint().contains("mfx_spatial") and Picture.complaint().contains("fsr1"), "another upscaler: " + Picture.complaint())
	Picture.note_use(Viewport.SCALING_3D_MODE_METALFX_SPATIAL, size, size, Viewport.SCREEN_SPACE_AA_DISABLED)
	expect(Picture.complaint() != "", "another size")
	Picture.note_use(Viewport.SCALING_3D_MODE_METALFX_SPATIAL, size / 2, size, Viewport.SCREEN_SPACE_AA_SMAA)
	expect(Picture.complaint() != "", "another smoothing")
	Picture.apply(root, {})
	expect(Picture.used() == "", "nothing is known about a new choice")
	Picture.note_use(Picture.NO_SCALING, size, size, Viewport.SCREEN_SPACE_AA_DISABLED)
	expect(Picture.complaint() == "", "no upscaler was asked for: " + Picture.complaint())


func csv_has_one_row_per_picture() -> void:
	var path := out.path_join("pictures.csv")
	DirAccess.remove_absolute(path)
	var main := Counter.new()
	main.options = {"measure": "0.3", "csv": path}
	root.add_child(main)
	var node := Measure.new()
	main.add_child(node)
	await main.left
	await process_frame
	var rows := FileAccess.get_file_as_string(path).strip_edges().split("\n")
	expect(rows[0] == "time_s,between_ms,cpu_ms,gpu_ms", "the first row names the columns: " + rows[0])
	rows.remove_at(0)
	expect(rows.size() > 10 and rows.size() == node.frames.size(), "%d rows for %d pictures" % [rows.size(), node.frames.size()])
	var wrong := 0
	for i in rows.size():
		var values := rows[i].split_floats(",")
		if values.size() != 4 or values[0] != rows[0].to_float() + i or absf(values[1] - node.frames[i]) > 0.001:
			wrong += 1
	var sorted := node.frames.duplicate()
	sorted.sort()
	expect(node.frames != sorted, "the pictures stay in their order")
	expect(wrong == 0, "%d rows are missing, twice or of another picture" % wrong)
	main.free()


func ten_slowest_are_the_slowest() -> void:
	var gpu := PackedFloat32Array()
	var times := PackedFloat64Array()
	for i in 200:
		times.append(i * 0.5)
		gpu.append((i * 37) % 200)
	var found := Measure.slowest(times, gpu, 10)
	expect(found.size() == 10, "%d are named" % found.size())
	for k in found.size():
		var i := roundi(found[k] / 0.5)
		expect(gpu[i] == 199 - k, "number %d took %.0f" % [k, gpu[i]])
	expect(Measure.slowest(times.slice(0, 3), gpu.slice(0, 3), 10).size() == 3, "a short run has fewer")


func missed_refreshes_are_counted() -> void:
	var share := Measure.missed(PackedFloat32Array([16.7, 16.7, 24.9, 25.1, 33.4, 8.0, 16.7, 16.7, 16.7, 16.7]), 60)
	expect(is_equal_approx(share, 0.2), "2 of 10 are longer than 1.5 refreshes, not %f" % share)


func sheet_puts_crops_side_by_side() -> void:
	var pictures: Array[Image] = []
	for color: Color in [Color.RED, Color.BLUE]:
		var picture := Image.create(100, 80, false, Image.FORMAT_RGB8)
		picture.fill_rect(Rect2i(20, 10, 30, 25), color)
		pictures.append(picture)
	var area := Rect2i(20, 10, 30, 25)
	var sheet := Sheet.build(pictures, ["first", "second"], area, 4)
	expect(sheet.get_size() == Vector2i(2 * 120 + Sheet.GAP, Sheet.HEAD + 100), "the sheet is %s" % sheet.get_size())
	for i in 2:
		var left := i * (120 + Sheet.GAP)
		var color: Color = [Color.RED, Color.BLUE][i]
		expect(sheet.get_pixel(left, Sheet.HEAD) == color and sheet.get_pixel(left + 119, Sheet.HEAD + 99) == color, "crop %d is in its place" % i)
		var ink := 0
		for x in 120:
			for y in Sheet.HEAD:
				ink += int(sheet.get_pixel(left + x, y).v < 0.5)
		expect(ink > 20, "crop %d has its name, %d dark pixels" % [i, ink])


func pixel_follows_the_field_of_view() -> void:
	var main := await start({"upscale": "fsr2", "scale": "0.5"})
	for fov: float in [62.0, 78.0]:
		main.camera.fov = fov
		main.set_pixel()
		var wanted := Picture.pixel_angle(fov, root.size.y, 0.5)
		for material: ShaderMaterial in [main.get_node("Roadside")._materials[0], main.get_node("Truck").spray._mud]:
			var pixel: float = material.get_shader_parameter("pixel")
			expect(is_equal_approx(pixel, wanted), "a pixel is %f and not %f at %.0f°" % [wanted, pixel, fov])
	main.free()


func complaint_ends_a_measured_run() -> void:
	var main := await start({"measure": "60"})
	expect(main.running, "the measured run starts")
	push_warning(OTHER_UPSCALER)
	main._process(0.01)
	expect(main._leaving and main._exit_code == 1, "a measured run ends when the engine takes another upscaler")
	main.free()
	main = await start({"measure": "60"})
	var steps: Array[String] = []
	main._next = func() -> void: steps.append("started")
	main._seen = -1
	push_warning(OTHER_UPSCALER)
	main._process(0.01)
	expect(main._leaving and steps.is_empty(), "a run that ends does not start any more")
	main.free()
	main = await start({})
	push_warning(OTHER_UPSCALER)
	main._process(0.01)
	expect(main.running and not main._leaving, "a game goes on")
	main.free()


func drive_is_recorded() -> void:
	var path := out.path_join("driven.rec")
	DirAccess.remove_absolute(path)
	var main := await start({"record": path})
	await create_timer(1.2).timeout
	main.free()
	var host := DtHost.new()
	host.open(ProjectSettings.globalize_path("res://").path_join("../../../data").simplify_path(), "test_area", "race_truck", 1)
	expect(host.replay(path), "the drive can be played again: " + host.get_last_error())
	host.free()


func start(options: Dictionary) -> Node3D:
	var main: Node3D = (load("res://scenes/main.tscn") as PackedScene).instantiate()
	main.options = options
	main.options["settings"] = settings
	root.add_child(main)
	await process_frame
	return main


func expect(condition: bool, what: String) -> void:
	if not condition:
		failures += 1
		print("failed: ", what)
