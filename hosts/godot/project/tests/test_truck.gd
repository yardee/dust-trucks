# godot --headless --path hosts/godot/project --script res://tests/test_truck.gd -- <data folder>
# The parts of the truck and where the wheels carry them. standin_parts.json was written from the truck as it was before
# building and placing were separated.
extends SceneTree

const Rig := preload("res://scripts/rig.gd")
const Truck := preload("res://scripts/truck.gd")
const TruckParts := preload("res://scripts/truck_parts.gd")
const TruckStandin := preload("res://scripts/truck_standin.gd")
const RECORD := "res://tests/standin_parts.json"
const SAME := 0.0001  # m
const REST := 0.13    # m of compression
const COMPRESSIONS: Array[float] = [0.0, 0.13, 0.35]
const STEERINGS: Array[float] = [-32.0, 0.0, 32.0]
const TICKS := 4

var failures := 0
var vehicle: Dictionary


func _initialize() -> void:
	var data := OS.get_cmdline_user_args()[0]
	vehicle = JSON.parse_string(FileAccess.get_file_as_string(data.path_join("vehicles/race_truck.json")))
	nothing_moves_at_rest()
	joints_meet()
	uprights_turn_in_their_joints()
	hubs_carry_their_parts()
	axle_rolls_between_hubs()
	dampers_slide()
	var host := DtHost.new()
	root.add_child(host)
	expect(host.open(data, "test_area", "race_truck", 1), "the test area opens " + host.get_last_error())
	host.refresh()
	var truck := Truck.new()
	root.add_child(truck)
	truck.build(host, vehicle)
	parts_follow_the_wheels(host, truck)
	standin_is_unchanged(truck)
	host.close()
	print("test_truck: %s" % ("all passed" if failures == 0 else "%d failed" % failures))
	quit(1 if failures else 0)


func standin_is_unchanged(truck: Truck) -> void:
	var record: Dictionary = JSON.parse_string(FileAccess.get_file_as_string(RECORD))
	var parts: Dictionary = record["parts"]
	var movers: Array[MeshInstance3D] = []
	for mover in truck.parts.movers:
		if mover.node is MeshInstance3D:
			movers.append(mover.node)
	var fixed := meshes(truck.parts.body).filter(func(part: MeshInstance3D) -> bool: return part not in movers)
	same_parts("body", fixed, parts["body"], truck.parts.body)
	same_parts("movers", movers, parts["movers"], null)
	for i in 4:
		var wheel := "wheel_" + String(Rig.HUBS[i]).trim_prefix("hub_")
		expect(truck.parts.wheels[i].name == wheel, "wheel %d is called %s, not %s" % [i, truck.parts.wheels[i].name, wheel])
		same_parts(wheel, meshes(truck.parts.wheels[i]), parts[wheel], truck.parts.wheels[i])
	if failures:
		return
	for moment: Dictionary in record["moments"]:
		var hubs: Array[Transform3D] = []
		for numbers: Array in moment["hubs"]:
			hubs.append(hub(Vector3(numbers[0], numbers[1], numbers[2]), numbers[3]))
		Rig.place(truck.parts.movers, hubs)
		var farthest := 0.0
		for i in movers.size():
			farthest = maxf(farthest, off_along(movers[i], transform_of(moment["places"][i])))
		print("%s: links are off by up to %.4f mm" % [moment["name"], 1000 * farthest])
		expect(farthest < SAME, "%s: the links stand where they stood" % moment["name"])


# In the order in which they were built.
func same_parts(group: String, found: Array, wanted: Array, above: Node3D) -> void:
	expect(found.size() == wanted.size(), "%s has %d parts, not %d" % [group, found.size(), wanted.size()])
	for i in mini(found.size(), wanted.size()):
		var part: MeshInstance3D = found[i]
		var old: Dictionary = wanted[i]
		var what := "%s %d (%s)" % [group, i, old.get("name", old["material"])]
		if old.has("name"):
			expect(part.name == old["name"], "%s is called %s" % [what, part.name])
		expect(triangles(part.mesh) == int(old["triangles"]), "%s has %d triangles, not %d" % [what, triangles(part.mesh), old["triangles"]])
		expect(look(part.material_override) == old["material"], "%s looks like %s" % [what, look(part.material_override)])
		var numbers: Array = old["bounds"]
		var box := AABB(Vector3(numbers[0], numbers[1], numbers[2]), Vector3(numbers[3], numbers[4], numbers[5]))
		var now := part.mesh.get_aabb()
		expect(now.position.distance_to(box.position) < SAME and now.end.distance_to(box.end) < SAME, "%s fills %s, not %s" % [what, now, box])
		if above:
			var place := within(part, above)
			var before := transform_of(old["place"])
			for k in 8:
				var corner := box.get_endpoint(k)
				expect((place * corner).distance_to(before * corner) < SAME, "%s stands at %s, not %s" % [what, place, before])


func nothing_moves_at_rest() -> void:
	for parts: TruckParts in [TruckStandin.build(vehicle), chassis()]:
		var before := parts.movers.map(func(mover: Rig.Mover) -> Transform3D: return mover.node.transform)
		Rig.place(parts.movers, parts.hubs())
		for i in parts.movers.size():
			var node := parts.movers[i].node
			expect(node.transform.is_equal_approx(before[i]), "%s moves at rest: %s, %s" % [node.name, before[i], node.transform])
		discard(parts)


# Every end that is stretched to its joint, in all positions of the wheels.
func joints_meet() -> void:
	for parts: TruckParts in [TruckStandin.build(vehicle), chassis()]:
		var stretched := parts.movers.filter(func(mover: Rig.Mover) -> bool: return mover.kind in [&"arm", &"spring"])
		var farthest := 0.0
		var torn := 0.0
		for hubs: Array[Transform3D] in positions(parts):
			Rig.place(parts.movers, hubs)
			for mover: Rig.Mover in stretched:
				var end := mover.node.transform * (mover.rest.affine_inverse() * mover.end)
				farthest = maxf(farthest, end.distance_to(joint(parts, mover, hubs)))
				torn = maxf(torn, mover.node.position.distance_to(mover.rest.origin))
		print("%d stretched parts: ends off by up to %.4f mm" % [stretched.size(), 1000 * farthest])
		expect(stretched.size() in [32, 16], "%d parts are stretched" % stretched.size())
		expect(farthest < 0.001, "an end is %.1f mm from its joint" % (1000 * farthest))
		expect(torn < SAME, "an arm leaves the body by %.1f mm" % (1000 * torn))
		discard(parts)


func uprights_turn_in_their_joints() -> void:
	var parts := chassis()
	var uprights := parts.movers.filter(func(mover: Rig.Mover) -> bool: return mover.kind == &"upright")
	expect(uprights.size() == 2, "the chassis has %d uprights" % uprights.size())
	for hubs: Array[Transform3D] in positions(parts):
		Rig.place(parts.movers, hubs)
		for i in 2:
			var upright: Rig.Mover = uprights[i]
			var moved := upright.node.transform * upright.rest.affine_inverse()
			var up := Vector3(0, hubs[i].origin.y - parts.wheels[i].position.y, 0)
			for point: Vector3 in [upright.at, upright.end]:
				expect((moved * point).distance_to(point + up) < SAME, "%s swings its joints: %s, %s" % [upright.node.name, moved * point, point + up])
			var line := (upright.end - upright.at).normalized()
			var turn := Basis(line, atan2(hubs[i].basis.z.x, hubs[i].basis.z.z))
			expect(moved.basis.is_equal_approx(turn), "%s turns by %s, not %s" % [upright.node.name, moved.basis, turn])
	discard(parts)


func hubs_carry_their_parts() -> void:
	var parts := chassis()
	var disc: Rig.Mover = parts.movers.filter(func(mover: Rig.Mover) -> bool: return mover.kind == &"hub")[0]
	var beside := parts.wheels[0].position - disc.rest.origin
	for hubs: Array[Transform3D] in positions(parts):
		Rig.place(parts.movers, hubs)
		var wanted := hubs[0] * Transform3D(disc.rest.basis, -beside)
		expect(disc.node.transform.is_equal_approx(wanted), "the disc stands at %s, not %s" % [disc.node.transform, wanted])
	discard(parts)


func axle_rolls_between_hubs() -> void:
	var parts := chassis()
	var axle: Rig.Mover = parts.movers.filter(func(mover: Rig.Mover) -> bool: return mover.kind == &"axle")[0]
	for hubs: Array[Transform3D] in positions(parts):
		Rig.place(parts.movers, hubs)
		var moved := axle.node.transform * axle.rest.affine_inverse()
		var middle := (hubs[2].origin + hubs[3].origin) / 2
		var before := (parts.wheels[2].position + parts.wheels[3].position) / 2
		expect((moved * before).distance_to(middle) < SAME, "the axle stands at %s, not %s" % [moved * before, middle])
		var along := (hubs[3].origin - hubs[2].origin).normalized()
		expect(moved.basis.x.distance_to(along) < 0.0001, "the axle points along %s, not %s" % [moved.basis.x, along])
		expect(absf(moved.basis.determinant() - 1) < 0.0001 and moved.basis.z.is_equal_approx(Vector3.BACK), "the axle only rolls: %s" % moved.basis)
	discard(parts)


# Tube and rod keep their length and lie on one line, each with its own end in its joint.
func dampers_slide() -> void:
	var parts := chassis()
	var slides := parts.movers.filter(func(mover: Rig.Mover) -> bool: return mover.kind == &"slide")
	expect(slides.size() == 8, "the chassis has %d halves of dampers" % slides.size())
	for hubs: Array[Transform3D] in positions(parts):
		Rig.place(parts.movers, hubs)
		for i in range(0, slides.size(), 2):
			var tube: Rig.Mover = slides[i]
			var rod: Rig.Mover = slides[i + 1]
			var low := joint(parts, rod, hubs)
			expect(tube.node.position.distance_to(tube.rest.origin) < SAME, "%s leaves the body" % tube.node.name)
			expect(rod.node.position.distance_to(low) < SAME, "%s is %.1f mm from its joint" % [rod.node.name, 1000 * rod.node.position.distance_to(low)])
			var along := (low - tube.rest.origin).normalized()
			for half: Rig.Mover in [tube, rod]:
				var moved := half.node.transform * half.rest.affine_inverse()
				expect(moved.basis.is_equal_approx(moved.basis.orthonormalized()), "%s keeps its size: %s" % [half.node.name, moved.basis])
				var before := (rod.rest.origin - tube.rest.origin).normalized()
				expect((moved.basis * before).distance_to(along) < 0.0001, "%s points along %s, not %s" % [half.node.name, moved.basis * before, along])
	discard(parts)


# The hubs given to the parts are the wheels without their spin.
func parts_follow_the_wheels(host: DtHost, truck: Truck) -> void:
	var steered := 0.0
	for i in 400:
		host.set_input(0.6, 0, 1.0 if i > 200 else 0.0, 0, Vector2.ZERO, 0, false)
		host.step(TICKS)
		host.refresh()
		if i % 20:
			continue
		var to_body := host.get_body().affine_inverse()
		var hubs := truck.hubs()
		for k in 4:
			var wheel := to_body * host.get_wheel(k)
			steered = maxf(steered, absf(host.get_wheel_state(k)["steer_angle"]))
			expect(hubs[k].origin.distance_to(wheel.origin) < SAME, "hub %d is at %s, not %s" % [k, hubs[k].origin, wheel.origin])
			expect(hubs[k].basis.x.distance_to(wheel.basis.x) < 0.001, "hub %d is turned to %s, not %s" % [k, hubs[k].basis.x, wheel.basis.x])
			expect(hubs[k].basis.y.is_equal_approx(Vector3.UP), "hub %d does not spin" % k)
		var before := truck.parts.movers.map(func(mover: Rig.Mover) -> Transform3D: return mover.node.transform)
		Rig.place(truck.parts.movers, hubs)
		for k in before.size():
			expect(truck.parts.movers[k].node.transform.is_equal_approx(before[k]), "%s is placed by the latest picture" % truck.parts.movers[k].node.name)
	expect(steered > 0.2, "the front wheels are steered by %.2f rad" % steered)


# Hubs in all positions of the wheels. Left and right differ, and so do front and rear.
func positions(parts: TruckParts) -> Array[Array]:
	var out: Array[Array] = []
	for left in COMPRESSIONS:
		for right in COMPRESSIONS:
			for steering in STEERINGS:
				var hubs: Array[Transform3D] = []
				for i in 4:
					var up: float = [left, right, right, left][i] - REST
					hubs.append(hub(parts.wheels[i].position + Vector3(0, up, 0), deg_to_rad(steering) if i < 2 else 0.0))
				out.append(hubs)
	return out


func hub(at: Vector3, steer_angle: float) -> Transform3D:
	return Transform3D(Basis(Vector3.UP, -steer_angle), at)


# Where the joint of a part is now, on the hub or the other part that holds it.
func joint(parts: TruckParts, mover: Rig.Mover, hubs: Array[Transform3D]) -> Vector3:
	var i := Rig.HUBS.find(mover.to)
	if i >= 0:
		return hubs[i] * (parts.wheels[i].transform.affine_inverse() * mover.at)
	for other in parts.movers:
		if other.node.name == mover.to:
			return other.node.transform * (other.rest.affine_inverse() * mover.at)
	expect(false, "%s hangs on %s, which is missing" % [mover.node.name, mover.to])
	return Vector3.INF


# A chassis of all kinds of parts, about as large as that of the model. Its nodes are turned at rest, as in a file.
func chassis() -> TruckParts:
	var parts := TruckParts.new()
	parts.body = Node3D.new()
	for i in 4:
		var wheel := Node3D.new()
		wheel.position = Vector3(-0.99 if i % 2 == 0 else 0.99, -0.19, -1.534 if i < 2 else 1.416)
		parts.wheels.append(wheel)
	for i in 2:
		var side := -1.0 if i == 0 else 1.0
		var corner := "fl" if i == 0 else "fr"
		var held := StringName("hub_" + corner)
		var low := Vector3(side * 0.71, -0.32, -1.55)
		var high := Vector3(side * 0.67, 0.05, -1.50)
		add(parts, "disc_" + corner, &"hub", parts.wheels[i].position - Vector3(side * 0.1, 0, 0), Vector3.ZERO, held, parts.wheels[i].position)
		add(parts, "upright_" + corner, &"upright", Vector3(side * 0.72, -0.19, -1.53), high, held, low)
		add(parts, "arm_low_" + corner, &"arm", Vector3(side * 0.28, -0.10, -1.50), low, StringName("upright_" + corner), low)
		add(parts, "arm_high_" + corner, &"arm", Vector3(side * 0.36, 0.20, -1.45), high, StringName("upright_" + corner), high)
		var tip := Vector3(side * 0.73, -0.15, -1.40)
		add(parts, "tie_" + corner, &"arm", Vector3(side * 0.25, 0.0, -1.38), tip, StringName("upright_" + corner), tip)
		add(parts, "shaft_" + corner, &"arm", Vector3(side * 0.15, -0.05, -1.53), parts.wheels[i].position, held, parts.wheels[i].position)
		add_damper(parts, corner, Vector3(side * 0.50, 0.50, -1.42), Vector3(side * 0.56, -0.22, -1.50), StringName("arm_low_" + corner))
	add(parts, "axle", &"axle", Vector3(0.05, -0.16, 1.40), Vector3.ZERO, &"", Vector3.ZERO)
	for i in 2:
		var side := -1.0 if i == 0 else 1.0
		var corner := "rl" if i == 0 else "rr"
		for link: Array in [["trailing_", Vector3(side * 0.60, -0.10, 0.30), Vector3(side * 0.70, -0.22, 1.40)],
				["link_high_", Vector3(side * 0.45, 0.12, 0.60), Vector3(side * 0.12, 0.02, 1.35)]]:
			add(parts, link[0] + corner, &"arm", link[1], link[2], &"axle", link[2])
		add_damper(parts, corner, Vector3(side * 0.52, 0.62, 1.10), Vector3(side * 0.66, -0.15, 1.05), StringName("trailing_" + corner))
	Rig.settle(parts.movers, parts.hubs())
	return parts


func add_damper(parts: TruckParts, corner: String, top: Vector3, low: Vector3, arm: StringName) -> void:
	add(parts, "tube_" + corner, &"slide", top, low, arm, low)
	add(parts, "rod_" + corner, &"slide", low, top, arm, low)
	add(parts, "spring_" + corner, &"spring", top, low, arm, low)


func add(parts: TruckParts, name: String, kind: StringName, origin: Vector3, end: Vector3, to: StringName, at: Vector3) -> void:
	var node := Node3D.new()
	node.name = name
	node.transform = Transform3D(Basis.from_euler(Vector3(0.3, 0.2, 0.1) * (parts.movers.size() + 1)), origin)
	parts.body.add_child(node)
	parts.movers.append(Rig.Mover.new(node, kind, end, to, at))


func discard(parts: TruckParts) -> void:
	for node: Node3D in [parts.body] + parts.wheels:
		node.free()


# How far a link stands from where it stood, but for a turn about its own length, which is its y axis.
func off_along(part: MeshInstance3D, before: Transform3D) -> float:
	var box := part.mesh.get_aabb()
	var now := part.transform
	var off := 0.0
	for y: float in [0.0, box.position.y, box.end.y]:
		off = maxf(off, (now * Vector3(0, y, 0)).distance_to(before * Vector3(0, y, 0)))
	var along := now.basis.y.normalized()
	var radius := maxf(box.end.x, box.end.z)
	for across: Vector3 in [now.basis.x, now.basis.z]:
		off = maxf(off, radius * maxf(absf(across.length() - 1), absf(across.dot(along))))
	return maxf(off, radius * absf(now.basis.x.dot(now.basis.z)))


func meshes(node: Node) -> Array[MeshInstance3D]:
	var out: Array[MeshInstance3D] = []
	for part: MeshInstance3D in node.find_children("*", "MeshInstance3D", true, false):
		out.append(part)
	return out


func triangles(mesh: Mesh) -> int:
	var count := 0
	for i in mesh.get_surface_count():
		var arrays := mesh.surface_get_arrays(i)
		var indices: Variant = arrays[Mesh.ARRAY_INDEX]
		count += (indices if indices else arrays[Mesh.ARRAY_VERTEX]).size() / 3
	return count


func look(material: Material) -> String:
	if material is ShaderMaterial:
		return material.shader.resource_path.get_file()
	return "%s %.2f %.2f coat %.2f glow %.2f" % [material.albedo_color.to_html(false), material.roughness, material.metallic,
			material.clearcoat if material.clearcoat_enabled else 0.0, material.emission_energy_multiplier if material.emission_enabled else 0.0]


func within(part: Node3D, above: Node3D) -> Transform3D:
	var out := part.transform
	var parent := part.get_parent() as Node3D
	while parent != above:
		out = parent.transform * out
		parent = parent.get_parent() as Node3D
	return out


func transform_of(numbers: Array) -> Transform3D:
	return Transform3D(Vector3(numbers[0], numbers[1], numbers[2]), Vector3(numbers[3], numbers[4], numbers[5]),
			Vector3(numbers[6], numbers[7], numbers[8]), Vector3(numbers[9], numbers[10], numbers[11]))


func expect(condition: bool, what: String) -> void:
	if not condition:
		failures += 1
		print("failed: ", what)
