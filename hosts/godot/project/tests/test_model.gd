# godot --headless --path hosts/godot/project --script res://tests/test_model.gd -- <data folder> <empty folder>
# Loads the stand-in back from the files of a model, whole and damaged, and then the model that comes with the game.
# Leaves the whole stand-in in <empty folder>/whole.
extends SceneTree

const Fixture := preload("res://tests/truck_fixture.gd")
const Main := preload("res://scripts/main.gd")
const Rig := preload("res://scripts/rig.gd")
const RigChecks := preload("res://tests/rig_checks.gd")
const Truck := preload("res://scripts/truck.gd")
const TruckModel := preload("res://scripts/truck_model.gd")
const TruckParts := preload("res://scripts/truck_parts.gd")
const TruckStandin := preload("res://scripts/truck_standin.gd")
const SAME := 0.001  # m
const MOST_TRIANGLES := 150000
const LONGEST_LOAD := 1.5  # s

var failures := 0
var data: String
var folder: String
var whole: String
var vehicle: Dictionary


func _initialize() -> void:
	data = OS.get_cmdline_user_args()[0]
	folder = OS.get_cmdline_user_args()[1]
	whole = folder.path_join("whole")
	vehicle = JSON.parse_string(FileAccess.get_file_as_string(data.path_join("vehicles/race_truck.json")))
	Fixture.write(whole, vehicle)
	Fixture.write(folder.path_join("nested"), vehicle, nest)
	for name: String in ["whole", "nested"]:
		standin_survives_the_round_trip(name)
	falls_back()
	wheel_numbers_reach_the_blur()
	materials_come_from_their_names()
	livery_reaches_the_paint()
	mud_is_kept_and_not_drawn()
	option_names_a_folder()
	loads_within_1_5_s()
	drives()
	race_truck_is_whole()
	blur_lies_on_the_wheel()
	blur_has_the_lugs_of_the_model()
	print("test_model: %s" % ("all passed" if failures == 0 else "%d failed" % failures))
	quit(1 if failures else 0)


# Wheels and moving parts stand below a turned node and one of them below another. Their places stay the same.
func nest(scene: Node3D, rig: Dictionary) -> void:
	var group := Node3D.new()
	group.name = "group"
	group.transform = Transform3D(Basis.from_euler(Vector3(0.3, 1.0, -0.4)), Vector3(1, 2, 3))
	scene.add_child(group)
	var spring: Node3D = scene.get_node("spring_rl")
	var clamp: Node3D = scene.get_node("clamp_rl")
	spring.transform = clamp.transform.affine_inverse() * spring.transform
	scene.remove_child(spring)
	clamp.add_child(spring)
	for name: String in ["wheel_fl", "wheel_rr"] + rig["movers"].map(func(mover: Dictionary) -> String: return mover["part"]):
		if name != "spring_rl":
			var node: Node3D = scene.get_node(name)
			node.transform = group.transform.affine_inverse() * node.transform
			scene.remove_child(node)
			group.add_child(node)


func standin_survives_the_round_trip(name: String) -> void:
	var before := TruckStandin.build(vehicle)
	var after := load_model(folder.path_join(name))
	if after == null:
		discard(before)
		return
	expect(after.movers.size() == before.movers.size(), "%d parts move, not %d" % [after.movers.size(), before.movers.size()])
	for i in before.movers.size():
		var old := before.movers[i]
		var now := after.movers[i]
		expect(now.node.name == old.node.name and now.kind == old.kind and now.to == old.to, "%s became %s, %s on %s" % [old.node.name, now.node.name, now.kind, now.to])
		expect(now.end.distance_to(old.end) < SAME and now.at.distance_to(old.at) < SAME, "%s: joints at %s and %s" % [old.node.name, now.end, now.at])
		expect(now.node.get_parent() == after.body, "%s is a child of the body" % old.node.name)
	same_places(name + " at rest", before, after)
	expect(before.wheel == after.wheel, "the wheel is %s, not %s" % [after.wheel, before.wheel])
	for i in 4:
		expect(after.wheels[i].name == before.wheels[i].name, "wheel %d is %s" % [i, after.wheels[i].name])
		expect(after.blurred[i].size() == before.blurred[i].size(), "%d parts of a wheel blur, not %d" % [after.blurred[i].size(), before.blurred[i].size()])
	var hubs := before.hubs()
	for i in 4:
		hubs[i] = Transform3D(Basis(Vector3.UP, 0.5 if i < 2 else 0.0), hubs[i].origin + Vector3(0, [0.22, -0.13, 0.1, -0.05][i], 0))
	for parts: TruckParts in [before, after]:
		Rig.place(parts.movers, hubs)
	same_places(name + " moved", before, after)
	discard(before)
	discard(after)


# Mesh by mesh in the order of the scene.
func same_places(when: String, before: TruckParts, after: TruckParts) -> void:
	var farthest := 0.0
	var count := 0
	var old_groups: Array[Node3D] = [before.body]
	var new_groups: Array[Node3D] = [after.body]
	old_groups.append_array(before.wheels)
	new_groups.append_array(after.wheels)
	for i in old_groups.size():
		var old := boxes(old_groups[i], before)
		var now := boxes(new_groups[i], after)
		expect(old.size() == now.size(), "%s: %s has %d meshes, not %d" % [when, old_groups[i].name, now.size(), old.size()])
		if old.size() != now.size():
			return
		count += now.size()
		for k in old.size():
			expect(old[k][0] == now[k][0], "%s: a mesh has %d triangles, not %d" % [when, now[k][0], old[k][0]])
			for corner in 8:
				farthest = maxf(farthest, (old[k][1] as Array)[corner].distance_to((now[k][1] as Array)[corner]))
	print("%s: %d meshes off by up to %.4f mm" % [when, count, 1000 * farthest])
	expect(farthest < SAME, "%s: a mesh is off by %.2f mm" % [when, 1000 * farthest])


# Triangles and corners per mesh; first what is fixed, then what moves.
func boxes(group: Node3D, parts: TruckParts) -> Array[Array]:
	var fixed: Array[Array] = []
	var moving: Array[Array] = []
	var movers := parts.movers.map(func(mover: Rig.Mover) -> Node3D: return mover.node)
	for part in meshes(group):
		var corners := []
		var place := within(part, group)
		for k in 8:
			corners.append(place * part.mesh.get_aabb().get_endpoint(k))
		(moving if part in movers else fixed).append([part.mesh.get_faces().size() / 3, corners])
	return fixed + moving


func falls_back() -> void:
	refused(folder.path_join("nowhere"), "there is no folder")
	var text := FileAccess.get_file_as_string(whole.path_join("rig.json"))
	var glb := FileAccess.get_file_as_bytes(whole.path_join("truck.glb"))
	damaged("no_rig", null, glb, "rig.json is missing")
	damaged("no_glb", text, null, "truck.glb is missing")
	damaged("half", text, glb.slice(0, glb.size() / 2), "truck.glb has %d bytes of %d" % [glb.size() / 2, glb.size()])
	damaged("not_a_glb", text, "nonsense, long enough to have a head".to_utf8_buffer(), "truck.glb is no GLB")
	var other := glb.duplicate()
	other[-1] = other[-1] ^ 1
	damaged("other_glb", text, other, "SHA-256")
	damaged("not_json", text.left(text.length() / 2), glb, "rig.json, line")
	damaged("not_a_number", text.replace(line_of(text, "\"at\""), "\"at\": [NaN, 0, 0],"), glb, "NaN")
	damaged("endless", changed(text, func(rig: Dictionary) -> void: rig["movers"][0]["at"][1] = "far").replace("\"far\"", "1e999"), glb, "upright_fl has no joint \"at\"")

	refused_change(text, glb, "version 2", func(rig: Dictionary) -> void: rig["version"] = 2)
	refused_change(text, glb, "other_truck", func(rig: Dictionary) -> void: rig["vehicle"] = "other_truck")
	refused_change(text, glb, "has no part arm_extra", func(rig: Dictionary) -> void: rig["movers"][2]["part"] = "arm_extra")
	refused_change(text, glb, "hangs on hub_xx", func(rig: Dictionary) -> void: rig["movers"][0]["to"] = "hub_xx")
	refused_change(text, glb, "hangs on arm_extra", func(rig: Dictionary) -> void: rig["movers"][2]["to"] = "arm_extra")
	refused_change(text, glb, "hangs on upright_rr", func(rig: Dictionary) -> void: rig["movers"][2]["to"] = "upright_rr")
	refused_change(text, glb, "moves twice", func(rig: Dictionary) -> void: rig["movers"].append(rig["movers"][2]))
	refused_change(text, glb, "unknown kind \"rope\"", func(rig: Dictionary) -> void: rig["movers"][2]["kind"] = "rope")
	refused_change(text, glb, "no joint \"end\"", func(rig: Dictionary) -> void: rig["movers"][2]["end"] = [0, null, 0])
	refused_change(text, glb, "no length", func(rig: Dictionary) -> void: rig["movers"][0]["end"] = rig["movers"][0]["at"])
	refused_change(text, glb, "\"movers\"", func(rig: Dictionary) -> void: rig.erase("movers"))
	refused_change(text, glb, "wheel has no \"lugs\"", func(rig: Dictionary) -> void: rig["wheel"]["lugs"] = 0)
	refused_change(text, glb, "wheel has no \"rings\"", func(rig: Dictionary) -> void: rig["wheel"]["rings"] = ["wide"])
	refused_change(text, glb, "metal has no \"color\"", func(rig: Dictionary) -> void: rig["materials"]["metal"]["color"] = "grey")
	refused_change(text, glb, "livery has no \"line\"", func(rig: Dictionary) -> void: rig["livery"]["line"] = [0.2])

	refused_scene("has no part wheel_rr", func(scene: Node3D, _rig: Dictionary) -> void: scene.get_node("wheel_rr").name = "spare")
	refused_scene("has no part body", func(scene: Node3D, _rig: Dictionary) -> void: scene.get_node("body").name = "hull")
	refused_scene("body does not stand", func(scene: Node3D, _rig: Dictionary) -> void: scene.get_node("body").position.y = 0.65)
	refused_scene("wheel_fr is turned", func(scene: Node3D, _rig: Dictionary) -> void: scene.get_node("wheel_fr").rotation.y = PI)
	refused_scene("arm_low_ahead_fl has no length", func(scene: Node3D, rig: Dictionary) -> void:
			scene.get_node("arm_low_ahead_fl").position = Vector3(rig["movers"][2]["end"][0], rig["movers"][2]["end"][1], rig["movers"][2]["end"][2]))


func damaged(name: String, rig: Variant, glb: Variant, why: String) -> void:
	var to := folder.path_join(name)
	DirAccess.make_dir_recursive_absolute(to)
	if rig != null:
		Fixture.save(to, rig)
	if glb != null:
		FileAccess.open(to.path_join("truck.glb"), FileAccess.WRITE).store_buffer(glb)
	refused(to, why)


func refused_change(text: String, glb: PackedByteArray, why: String, change: Callable) -> void:
	damaged("changed", changed(text, change), glb, why)


func refused_scene(why: String, change: Callable) -> void:
	var to := folder.path_join("changed")
	Fixture.write(to, vehicle, change)
	refused(to, why)


func refused(from: String, why: String) -> void:
	var parts := TruckModel.load(from, vehicle)
	expect(parts == null, "a truck with this fault is refused: " + why)
	expect(TruckModel.reason.contains(why) and not TruckModel.reason.contains("\n"), "the reason names \"%s\": %s" % [why, TruckModel.reason])
	if parts:
		discard(parts)


func changed(text: String, change: Callable) -> String:
	var rig: Dictionary = JSON.parse_string(text)
	change.call(rig)
	return JSON.stringify(rig)


# The first line with this name and the lines up to the closing bracket.
func line_of(text: String, name: String) -> String:
	var from := text.find(name)
	return text.substr(from, text.find("],", from) + 2 - from)


func wheel_numbers_reach_the_blur() -> void:
	var to := folder.path_join("lugs")
	Fixture.write(to, vehicle, func(_scene: Node3D, rig: Dictionary) -> void:
			rig["wheel"].merge({"lugs": 36, "spokes": 15, "radius": 0.5, "width": 0.4}, true))
	var parts := load_model(to)
	if parts == null:
		return
	parts.add_blur(DtDirt.make_noise())
	for i in 4:
		var count := parts.smeared[i].map(func(part: MeshInstance3D) -> float: return part.material_override.get_shader_parameter("count"))
		expect(count == [15.0, 36.0], "the blur of wheel %d shows %s spokes and lugs" % [i, count])
		var size: Vector3 = parts.smeared[i][1].mesh.get_aabb().size
		expect(absf(size.x - 0.4) < 0.001 and absf(size.y - 1.008) < 0.005, "the smeared tyre of wheel %d measures %s" % [i, size])
	discard(parts)


func materials_come_from_their_names() -> void:
	var to := folder.path_join("materials")
	Fixture.write(to, vehicle, func(scene: Node3D, rig: Dictionary) -> void:
			rig["materials"] = {"metal": {"color": [0.1, 0.2, 0.3], "roughness": 0.7}}
			var strange := StandardMaterial3D.new()
			strange.resource_name = "velvet"
			(scene.get_node("body/body_part_0") as MeshInstance3D).mesh.surface_set_material(0, strange))
	var parts := load_model(to)
	if parts == null:
		return
	var seen := {}
	for part in meshes(parts.body):
		var material := part.get_active_material(0) as ShaderMaterial
		expect(material != null and part.get_surface_override_material_count() == 1, "%s has a material of the game" % part.name)
		seen[part.name] = material
	var shaft: ShaderMaterial = seen[&"shaft_fl"]
	expect(shaft.get_shader_parameter("color") == Color(0.1, 0.2, 0.3) and is_equal_approx(shaft.get_shader_parameter("roughness"), 0.7), "rig.json describes the metal")
	expect(is_equal_approx(shaft.get_shader_parameter("metallic"), 0.9), "what it leaves out stays as usual")
	expect(seen[&"body_part_0"] == seen[&"arm_low_ahead_fl"], "an unknown material becomes dark")
	expect(seen[&"spring_fl"] == seen[&"spring_rr"], "parts share their materials")
	discard(parts)


func livery_reaches_the_paint() -> void:
	var to := folder.path_join("livery")
	Fixture.write(to, vehicle, func(scene: Node3D, rig: Dictionary) -> void:
			rig["livery"] = {"line": [0.3, 0.1], "number": [0.4, -0.2], "roof": 1.1, "gaps": false}
			rig["materials"]["paint"] = {"color": [0.1, 0.6, 0.2], "roughness": 0.3, "clearcoat": 0.5}
			scene.get_node("body/body_part_0").position = Vector3(0, 0.2, 0.1))
	var before := TruckStandin.build(vehicle)
	var parts := load_model(to)
	if parts == null:
		discard(before)
		return
	var paint := meshes(parts.body)[0].get_active_material(0) as ShaderMaterial
	var usual := meshes(before.body).filter(func(part: MeshInstance3D) -> bool: return part.material_override is ShaderMaterial)[0].material_override as ShaderMaterial
	expect(paint.shader == usual.shader, "the paint is that of the stand-in")
	for wanted: Array in [["line", Vector2(0.3, 0.1)], ["number", Vector2(0.4, -0.2)], ["roof", 1.1], ["gaps", false], ["main_color", Color(0.1, 0.6, 0.2)],
			["roughness", 0.3], ["clearcoat", 0.5], ["door", usual.get_shader_parameter("door")]]:
		expect(paint.get_shader_parameter(wanted[0]) == wanted[1], "%s of the paint is %s, not %s" % [wanted[0], paint.get_shader_parameter(wanted[0]), wanted[1]])
	var place: Transform3D = paint.get_shader_parameter("place")
	expect(place.origin.distance_to(Vector3(0, 0.2, 0.1)) < 0.0001, "the livery knows where a part stands: %s" % place)
	discard(before)
	discard(parts)

	var same := load_model(whole)
	var again := meshes(same.body)[0].get_active_material(0) as ShaderMaterial
	for name: String in ["line", "number", "roof", "gaps", "door"]:
		var found: Variant = again.get_shader_parameter(name)
		expect(found == usual.get_shader_parameter(name) or (found is Vector2 and found.distance_to(usual.get_shader_parameter(name)) < 0.0001),
				"%s of the stand-in is %s, not %s" % [name, usual.get_shader_parameter(name), found])
	discard(same)


func mud_is_kept_and_not_drawn() -> void:
	var to := folder.path_join("mud")
	Fixture.write(to, vehicle, func(scene: Node3D, _rig: Dictionary) -> void:
			var mud := MeshInstance3D.new()
			mud.name = "mud"
			mud.mesh = grid(200)
			scene.get_node("body").add_child(mud))
	var parts := load_model(to)
	if parts == null:
		return
	expect(parts.mud != null and parts.mud.get_faces().size() == 600, "the mud has its triangles")
	if parts.mud:
		var colors: Variant = parts.mud.surface_get_arrays(0)[Mesh.ARRAY_COLOR]
		expect(colors != null and absf(colors[0].r - 0.25) < 0.01, "and its thickness")
	expect(parts.body.find_child("mud", true, false) == null, "it is not a part of the body")
	discard(parts)


func option_names_a_folder() -> void:
	for wanted: Array in [["standin", ""], ["model", "/game/assets/vehicles/race_truck"], ["/some/folder", "/some/folder"]]:
		expect(Main.truck_folder(wanted[0], "/game/data") == wanted[1], "--truck=%s means \"%s\"" % [wanted[0], Main.truck_folder(wanted[0], "/game/data")])


# As many triangles as a model may have. The best of some runs, because other programs may be busy.
func loads_within_1_5_s() -> void:
	var to := folder.path_join("large")
	Fixture.write(to, vehicle, func(scene: Node3D, _rig: Dictionary) -> void:
			var large := MeshInstance3D.new()
			large.name = "large"
			large.mesh = grid(MOST_TRIANGLES)
			large.mesh.surface_set_material(0, scene.get_node("body/body_part_0").mesh.surface_get_material(0))
			scene.get_node("body").add_child(large))
	var best := INF
	for i in 3:
		var from := Time.get_ticks_usec()
		var parts := load_model(to)
		best = minf(best, (Time.get_ticks_usec() - from) / 1e6)
		if parts == null:
			return
		if i == 0:
			var count := 0
			for group: Node3D in [parts.body] + parts.wheels:
				for part in meshes(group):
					count += part.mesh.get_faces().size() / 3
			expect(count > MOST_TRIANGLES, "the large truck has %d triangles" % count)
		discard(parts)
	print("a truck of more than %d triangles loads in %.2f s" % [MOST_TRIANGLES, best])
	expect(best < LONGEST_LOAD, "the truck loads in %.2f s" % best)


func drives() -> void:
	var host := DtHost.new()
	root.add_child(host)
	expect(host.open(data, "test_area", "race_truck", 1), "the test area opens " + host.get_last_error())
	host.refresh()
	var trucks: Array[Truck] = []
	for from: String in ["", whole, folder.path_join("half")]:
		var truck := Truck.new()
		root.add_child(truck)
		truck.build(host, vehicle, from)
		trucks.append(truck)
	expect(not is_model(trucks[0]) and is_model(trucks[1]), "only the second truck comes from files")
	expect(not is_model(trucks[2]) and trucks[2].parts.movers.size() == trucks[0].parts.movers.size(), "the stand-in replaces a damaged one")
	for i in 240:
		host.set_input(1, 0, 0.5 if i > 60 else 0.0, 0, Vector2.ZERO, 0, false)
		host.step(4)
		host.refresh()
		if i % 40 == 0:
			for k in trucks[0].parts.movers.size():
				var off := trucks[0].parts.movers[k].node.position.distance_to(trucks[1].parts.movers[k].node.position)
				expect(off < SAME, "%s is off by %.2f mm on the road" % [trucks[0].parts.movers[k].node.name, 1000 * off])
	for truck in trucks:
		for i in 4:
			for part: MeshInstance3D in truck.parts.smeared[i]:
				expect(part.material_override.get_shader_parameter("depth") == truck.dirt.dirt.get_wheel_depth(i), "what is smeared is dirty as deep as the wheel")
	expect(host.get_speed_kmh() > 20, "it drives: %.1f km/h" % host.get_speed_kmh())
	host.close()


# The files in the folder that the game reads without an option.
func race_truck_is_whole() -> void:
	var parts := load_model(Main.truck_folder("model", data))
	if parts == null:
		return
	var usual := TruckStandin.build(vehicle)
	for key: String in ["radius", "width"]:
		expect(absf(parts.wheel[key] - usual.wheel[key]) < 0.002, "the %s of its wheels is %.3f m, not %.3f m" % [key, parts.wheel[key], usual.wheel[key]])
	for i in 4:
		expect(parts.wheels[i].position.distance_to(usual.wheels[i].position) < 0.002, "wheel %d stands at %s, not %s" % [i, parts.wheels[i].position, usual.wheels[i].position])
		var hidden := parts.blurred[i].map(func(part: Node) -> String: return String(part.name).get_slice("_", 0))
		expect("lugs" in hidden and "spokes" in hidden and "bolts" in hidden, "lugs, spokes and bolts of wheel %d give way to the blur, not %s" % [i, hidden])
	var hubs := parts.hubs()
	Rig.place(parts.movers, hubs)
	for mover in parts.movers:
		expect(mover.node.transform.is_equal_approx(mover.rest), "%s moves at rest" % mover.node.name)
	var gap := RigChecks.gaps(parts)[0]
	var riding := RigChecks.riding_gap(parts)
	print("race_truck: ends of %d stretched parts off by up to %.4f mm, rods by %.4f mm" % [RigChecks.stretched(parts).size(), 1000 * gap, 1000 * riding])
	expect(gap < SAME, "an end is %.1f mm from its joint" % (1000 * gap))
	expect(riding < SAME, "a rod is %.1f mm from its joint" % (1000 * riding))
	discard(usual)
	discard(parts)


# What is smeared stands where the lugs and the spokes stood: less than that and the hub or the rim cuts through it, more
# and the wheel grows when it spins.
func blur_lies_on_the_wheel() -> void:
	var parts := load_model(Main.truck_folder("model", data))
	if parts == null:
		return
	parts.add_blur(DtDirt.make_noise())
	for i in 4:
		var side := -1.0 if i % 2 == 0 else 1.0
		for radius: float in [0.10, 0.12, 0.15, 0.18, 0.22]:
			var above := func(angle: float) -> Vector3: return Vector3(side, radius * cos(angle), radius * sin(angle))
			lies_on("the spokes of wheel %d at %.2f m" % [i, radius], parts, i, "spokes", 0, above, Vector3(-side, 0, 0))
		for x: float in [-0.14, -0.12, -0.05, 0.05, 0.12, 0.14]:
			var above := func(angle: float) -> Vector3: return Vector3(x, cos(angle), sin(angle))
			lies_on("the lugs of wheel %d at %.2f m" % [i, x], parts, i, "lugs", 1, above, Vector3.ZERO)
		expect(parts.smeared[i].size() == 3, "%d parts are smeared on wheel %d" % [parts.smeared[i].size(), i])
		if parts.smeared[i].size() == 3:
			for radius: float in [0.065, 0.08, 0.215, 0.23]:
				var above := func(angle: float) -> Vector3: return Vector3(side, radius * cos(angle), radius * sin(angle))
				lies_on("the bolts of wheel %d at %.3f m" % [i, radius], parts, i, "bolts", 2, above, Vector3(-side, 0, 0))
	var metal: ShaderMaterial = parts.blurred[0].filter(func(part: Node) -> bool: return part.name.begins_with("spokes"))[0].get_active_material(0)
	var smeared: ShaderMaterial = parts.smeared[0][0].material_override
	expect(smeared.get_shader_parameter("color") == (metal.get_shader_parameter("color") as Color).srgb_to_linear(), "the smeared spokes are %s" % smeared.get_shader_parameter("color"))
	expect(smeared.get_shader_parameter("metallic") == metal.get_shader_parameter("metallic"), "the smeared spokes are of metal")
	discard(parts)


# The smeared tread has its bands and the places of its lugs from the mesh: a map of how much of the turn they cover.
func blur_has_the_lugs_of_the_model() -> void:
	var parts := load_model(Main.truck_folder("model", data))
	if parts == null:
		return
	parts.add_blur(DtDirt.make_noise())
	var map: Image = parts.covers["lugs"]
	var material: ShaderMaterial = parts.smeared[0][1].material_override
	var span: Vector2 = material.get_shader_parameter("span")
	var side := signf(parts.wheels[0].position.x)
	var lugs: MeshInstance3D = parts.blurred[0].filter(func(part: Node) -> bool: return part.name.begins_with("lugs"))[0]
	var mesh := lugs.mesh.generate_triangle_mesh()
	var count: int = parts.wheel["lugs"]
	var steps := TruckParts.PHASES
	var shares := []
	for column: int in [4, 10, 16, 22, 25, 31, 37, 43]:
		var x := lerpf(span.x, span.y, (column + 0.5) / TruckParts.KEYS)
		var distances := PackedFloat32Array()
		for i in count * steps:
			var out := Vector3(0, cos(TAU * (i + 0.5) / (count * steps)), sin(TAU * (i + 0.5) / (count * steps)))
			var hit := mesh.intersect_ray(Vector3(side * x, 0, 0) + out, -out)
			distances.append(1.0 - Vector3(side * x, 0, 0).distance_to(hit["position"]) if hit else 1.0)
		var nearest: float = Array(distances).min()
		var sum := 0.0
		var off := 0.0
		for phase in steps:
			for repeat in count:
				sum += float(distances[repeat * steps + phase] < nearest + 0.5 * parts.wheel["groove"]) / (count * steps)
			off = maxf(off, absf(sum - map.get_pixel(column, phase + 1).r))
		expect(off < 0.03, "at x = %.3f m the map is off by %.3f of the turn" % [x, off])
		shares.append(snappedf(sum, 0.01))
	print("lugs across the tyre cover ", shares)
	expect(shares.min() > 0.2 and shares.max() < 0.95 and shares.max() - shares.min() > 0.05, "the tread has soft bands: %s" % [shares])
	expect(material.get_shader_parameter("side") == side, "the shader knows which way is out")
	discard(parts)


# Looks from `above` along `down`, or to the axle without one, and compares what is met first all around the wheel.
func lies_on(what: String, parts: TruckParts, wheel: int, name: String, smeared: int, above: Callable, down: Vector3) -> void:
	var sharp: MeshInstance3D = parts.blurred[wheel].filter(func(part: Node) -> bool: return part.name.begins_with(name))[0]
	var sharp_mesh := sharp.mesh.generate_triangle_mesh()
	var smeared_mesh: TriangleMesh = parts.smeared[wheel][smeared].mesh.generate_triangle_mesh()
	var nearest := INF
	var blur := INF
	for step in 360:
		var from: Vector3 = above.call(deg_to_rad(step + 0.5))
		var along := down if down != Vector3.ZERO else -Vector3(0, from.y, from.z)
		var hit := sharp_mesh.intersect_ray(from, along)
		if hit:
			nearest = minf(nearest, from.distance_to(hit["position"]))
		hit = smeared_mesh.intersect_ray(from, along)
		if hit:
			blur = minf(blur, from.distance_to(hit["position"]))
	expect(nearest < INF and blur < INF and nearest - blur > 0 and nearest - blur < 0.008, "%s: the blur lies %.1f mm above them" % [what, 1000 * (nearest - blur)])


func is_model(truck: Truck) -> bool:
	return truck.parts.body.find_child("body_part_0", true, false) != null


func load_model(from: String) -> TruckParts:
	var parts := TruckModel.load(from, vehicle)
	expect(parts != null and TruckModel.reason.is_empty(), "%s loads: %s" % [from.get_file(), TruckModel.reason])
	return parts


# About that many triangles in a sheet, with a vertex color of 0.25.
func grid(count: int) -> ArrayMesh:
	var across := ceili(sqrt(count / 2.0))
	var points := PackedVector3Array()
	var normals := PackedVector3Array()
	var colors := PackedColorArray()
	var indices := PackedInt32Array()
	for i in across + 1:
		for k in across + 1:
			points.append(Vector3(float(i) / across - 0.5, 0, float(k) / across - 0.5))
			normals.append(Vector3.UP)
			colors.append(Color(0.25, 0.25, 0.25))
			if i < across and k < across:
				var a := i * (across + 1) + k
				indices.append_array([a, a + across + 1, a + 1, a + 1, a + across + 1, a + across + 2])
	var arrays := []
	arrays.resize(Mesh.ARRAY_MAX)
	arrays[Mesh.ARRAY_VERTEX] = points
	arrays[Mesh.ARRAY_NORMAL] = normals
	arrays[Mesh.ARRAY_COLOR] = colors
	arrays[Mesh.ARRAY_INDEX] = indices
	var mesh := ArrayMesh.new()
	mesh.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, arrays)
	return mesh


func discard(parts: TruckParts) -> void:
	for node: Node3D in [parts.body] + parts.wheels:
		node.free()


func meshes(node: Node) -> Array[MeshInstance3D]:
	var out: Array[MeshInstance3D] = []
	for part: MeshInstance3D in node.find_children("*", "MeshInstance3D", true, false):
		out.append(part)
	return out


func within(part: Node3D, above: Node3D) -> Transform3D:
	var out := part.transform
	var parent := part.get_parent() as Node3D
	while parent != above:
		out = parent.transform * out
		parent = parent.get_parent() as Node3D
	return out


func expect(condition: bool, what: String) -> void:
	if not condition:
		failures += 1
		print("failed: ", what)
