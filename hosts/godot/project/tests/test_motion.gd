# godot --headless --path hosts/godot/project --script res://tests/test_motion.gd -- <data folder>
# What temporal upscaling needs: the engine takes the motion of an instance from the place it had in the picture
# before, so nothing may take over the place of something else at full size.
extends SceneTree

const Picture := preload("res://scripts/picture.gd")
const Roadside := preload("res://scripts/roadside.gd")
const TICKS := 4
const FLOATS := 20
const PICTURES := 240
const KINK := 0.1  # m, more than gravity and air bend a flight between two pictures

var failures := 0
var data: String
var host := DtHost.new()
# One for each picture, by radius, which few share: [place, size, position]
var flown: Array[Dictionary] = []


func _initialize() -> void:
	data = OS.get_cmdline_user_args()[0]
	await process_frame
	root.add_child(host)
	expect(host.open(data, "test_area", "race_truck", 1), "the test area opens " + host.get_last_error())
	pixel_angle_values()
	every_new_tile_is_teleported()
	thin_things_know_the_pixel()
	_drive()
	clod_keeps_its_place()
	twins_do_not_swap_places()
	new_clod_starts_at_size_zero_where_it_is()
	host.close()
	print("test_motion: %s" % ("all passed" if failures == 0 else "%d failed" % failures))
	quit(1 if failures else 0)


func pixel_angle_values() -> void:
	for pair: Array in [[1.0, 0.000655], [0.67, 0.000978], [0.5, 0.001310]]:
		var angle := Picture.pixel_angle(62, 1834, pair[0])
		expect(absf(angle - pair[1]) <= 0.000001, "a pixel at scale %.2f is %.7f rad, not %.6f" % [pair[0], angle, pair[1]])


func every_new_tile_is_teleported() -> void:
	var area: Dictionary = JSON.parse_string(FileAccess.get_file_as_string(data.path_join("worlds/test_area.json")))
	var terrain := DtTerrain.new()
	terrain.tile_material = ShaderMaterial.new()
	terrain.tile_material.shader = load("res://shaders/ground_tile.gdshader")
	terrain.far_material = ShaderMaterial.new()
	terrain.far_material.shader = load("res://shaders/ground_far.gdshader")
	root.add_child(terrain)
	terrain.setup(host, Vector2(area["width_m"], area["length_m"]))
	var start := Vector3(0, 2, 250)
	terrain.update(host, start)
	var drawn := terrain.get_drawn_tiles()
	expect(drawn > 500 and terrain.get_teleported() == drawn, "%d of the first %d tiles" % [terrain.get_teleported(), drawn])
	terrain.update(host, start)
	expect(terrain.get_teleported() == 0, "%d tiles that stayed" % terrain.get_teleported())
	# Far enough for a new selection, too little for many new tiles.
	terrain.update(host, start + Vector3(0, 0, -0.5))
	var near := terrain.get_teleported()
	expect(near < drawn / 4, "%d of %d tiles after half a metre" % [near, terrain.get_drawn_tiles()])
	# 32 tiles of 1.6 m on, the same instances show other tiles.
	terrain.update(host, start + Vector3(0, 0, -51.2))
	var moved := terrain.get_teleported()
	expect(moved > drawn / 4 and moved < drawn, "%d of %d tiles after 51 m" % [moved, terrain.get_drawn_tiles()])
	terrain.update(host, start + Vector3(0, 0, -400))
	drawn = terrain.get_drawn_tiles()
	expect(drawn > 500 and terrain.get_teleported() == drawn, "%d of %d tiles far away" % [terrain.get_teleported(), drawn])
	terrain.free()


func thin_things_know_the_pixel() -> void:
	var truck := _truck()
	var roadside := Roadside.new()
	for kind in 3:
		var material := ShaderMaterial.new()
		material.shader = Roadside.SHADER
		roadside._materials.append(material)
	for part: Array in [[roadside, roadside._materials], [truck.spray, [truck.spray._mud]]]:
		for material: ShaderMaterial in part[1]:
			expect("uniform float pixel = 0.000655;" in material.shader.code, "a pixel has its usual size until it is set")
		part[0].set_pixel(0.00131)
		for material: ShaderMaterial in part[1]:
			var angle: float = material.get_shader_parameter("pixel")
			expect(absf(angle - 0.00131) < 1e-7, "it is %.6f rad afterwards" % angle)
	roadside.free()
	truck.free()


# Full throttle through the mud, with the truck in the way of the lumps.
func _drive() -> void:
	var truck := _truck()
	var clods := DtClods.new()
	clods.multimesh = _pieces(6000)
	clods.set_dirt(truck.dirt.dirt)
	root.add_child(clods)
	var rubble := DtRubble.new()
	rubble.multimesh = _pieces(150)
	root.add_child(rubble)
	for i in 1500:
		if host.get_body().origin.z < 105:
			break
		_step()
	var wrong := {"count": 0, "last": 0, "rest": 0}
	var before := PackedFloat32Array()
	var lumps := {"new": 0, "replaced": 0, "wrong": 0, "stuck": 0}
	for picture in PICTURES:
		_step()
		clods.update(host)
		flown.append(_flights(clods, wrong))
		rubble.update(host)
		before = _compare_rubble(rubble, before, lumps)
	expect(wrong["count"] == 0, "get_drawn is wrong in %d pictures" % wrong["count"])
	expect(wrong["last"] == 0, "in %d pictures the last place shown is empty" % wrong["last"])
	expect(wrong["rest"] == 0, "%d empty places have a size" % wrong["rest"])
	expect(lumps["new"] > 100 and lumps["replaced"] > 100, "lumps come to lie and replace others: %s" % lumps)
	expect(lumps["wrong"] == 0, "%d of them have a size in their first picture" % lumps["wrong"])
	expect(lumps["stuck"] == 0, "%d of them have none in the second" % lumps["stuck"])
	rubble.free()
	clods.free()
	truck.free()


func clod_keeps_its_place() -> void:
	var seen := 0
	var moved := 0
	for i in range(1, PICTURES - 1):
		for name: float in flown[i]:
			if _flies_on(i, name):
				seen += 1
				moved += int(flown[i - 1][name][0][0] != flown[i][name][0][0])
	expect(seen > 100000, "lumps are seen in two pictures %d times" % seen)
	expect(moved == 0, "%d times a lump changes its place" % moved)


# Whether the only lump of this radius is the one of the picture before. Another one may start just when that has landed,
# but then the way through three pictures has a kink.
func _flies_on(i: int, name: float) -> bool:
	var way: Array[Vector3] = []
	for picture in range(i - 1, i + 2):
		if flown[picture].get(name, []).size() != 1:
			return false
		way.append(flown[picture][name][0][2])
	return _kink(way[0], way[1], way[2]) < KINK


func _kink(a: Vector3, b: Vector3, c: Vector3) -> float:
	return (c - 2 * b + a).length()


# Lumps of the same radius that fly side by side.
func twins_do_not_swap_places() -> void:
	var twins := 0
	var kinks := 0
	for i in range(2, PICTURES):
		for name: float in flown[i]:
			for clod: Array in flown[i][name]:
				var old := _at_place(i - 1, name, clod[0])
				var older := _at_place(i - 2, name, clod[0])
				if clod[1] == 0 or old.is_empty() or old[1] == 0 or older.is_empty():
					continue
				twins += int(flown[i][name].size() > 1)
				kinks += int(_kink(older[2], old[2], clod[2]) > KINK)
	expect(twins > 20, "lumps of the same radius fly at the same time: %d" % twins)
	expect(kinks == 0, "%d times a place goes over to another lump" % kinks)


func _at_place(picture: int, name: float, place: int) -> Array:
	for clod: Array in flown[picture].get(name, []):
		if clod[0] == place:
			return clod
	return []


func new_clod_starts_at_size_zero_where_it_is() -> void:
	var fresh := 0
	var wrong := 0
	var stuck := 0
	var checked := 0
	var farthest := 0.0
	for i in range(1, PICTURES - 3):
		for name: float in flown[i]:
			if flown[i][name].size() > 1:
				continue
			var clod: Array = flown[i][name][0]
			if _flies_on(i, name):
				stuck += int(clod[1] == 0)
				continue
			if flown[i - 1].has(name):
				continue
			fresh += 1
			wrong += int(clod[1] > 0)
			var later: Array[Vector3] = []
			for n in range(1, 4):
				if flown[i + n].get(name, []).size() == 1:
					later.append(flown[i + n][name][0][2])
			if later.size() == 3:
				checked += 1
				# Back along its flight.
				farthest = maxf(farthest, (3 * later[0] - 3 * later[1] + later[2]).distance_to(clod[2]))
	expect(fresh > 1000 and checked > 500, "%d lumps start, %d of them fly on" % [fresh, checked])
	expect(wrong == 0, "%d of them have a size in their first picture" % wrong)
	expect(stuck == 0, "%d have none later" % stuck)
	expect(farthest < 0.01, "one starts %.4f m from where it is" % farthest)


func _flights(node: DtClods, wrong: Dictionary) -> Dictionary:
	var numbers := node.multimesh.buffer
	var shown := node.multimesh.visible_instance_count
	var out := {}
	var used := 0
	for i in shown:
		var at := i * FLOATS
		var size := Vector3(numbers[at], numbers[at + 4], numbers[at + 8]).length()
		if numbers[at + 15] == 0:
			wrong["rest"] += int(size > 0)
			wrong["last"] += int(i == shown - 1)
			continue
		used += 1
		var name := numbers[at + 19]
		out.get_or_add(name, []).append([i, size, Vector3(numbers[at + 3], numbers[at + 7], numbers[at + 11])])
	wrong["count"] += int(used != node.get_drawn())
	return out


func _compare_rubble(node: DtRubble, before: PackedFloat32Array, lumps: Dictionary) -> PackedFloat32Array:
	var numbers := node.multimesh.buffer.slice(0, node.get_count() * FLOATS)
	for at in range(0, numbers.size(), FLOATS):
		var size := Vector3(numbers[at], numbers[at + 4], numbers[at + 8]).length()
		var old := at < before.size()
		if old and before[at + 18] == numbers[at + 18]:
			lumps["stuck"] += int(size == 0)
		else:
			lumps["replaced" if old else "new"] += 1
			lumps["wrong"] += int(size > 0)
	return numbers


func _truck() -> Node3D:
	var truck := Node3D.new()
	truck.set_script(load("res://scripts/truck.gd"))
	root.add_child(truck)
	truck.build(host, JSON.parse_string(FileAccess.get_file_as_string(data.path_join("vehicles/race_truck.json"))))
	return truck


func _pieces(most: int) -> MultiMesh:
	var pieces := MultiMesh.new()
	pieces.transform_format = MultiMesh.TRANSFORM_3D
	pieces.use_colors = true
	pieces.use_custom_data = true
	pieces.instance_count = most
	pieces.visible_instance_count = 0
	return pieces


func _step() -> void:
	host.set_input(1, 0, 0, 0, Vector2.ZERO, 0, false)
	host.step(TICKS)
	host.refresh()


func expect(condition: bool, what: String) -> void:
	if not condition:
		failures += 1
		print("failed: ", what)
