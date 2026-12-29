# godot --headless --path hosts/godot/project --script res://tests/test_flight.gd -- <data folder>
# What pictures of a fast drive are made from: turning wheels, dust and flying lumps of soil.
extends SceneTree

const TICKS := 4
const CLOD_FLOATS := 20

var failures := 0
var host := DtHost.new()


func _initialize() -> void:
	var data := OS.get_cmdline_user_args()[0]
	root.add_child(host)
	expect(host.open(data, "test_area", "race_truck", 1), "the test area opens " + host.get_last_error())
	var truck := Node3D.new()
	truck.set_script(load("res://scripts/truck.gd"))
	root.add_child(truck)
	truck.build(host, JSON.parse_string(FileAccess.get_file_as_string(data.path_join("vehicles/race_truck.json"))))
	wheels(truck)
	dust()
	wheels(truck)
	drive(75, 300)
	clods()
	host.close()
	print("test_flight: %s" % ("all passed" if failures == 0 else "%d failed" % failures))
	quit(1 if failures else 0)


# Only wheels that turn fast are smeared.
func wheels(truck: Node3D) -> void:
	step(2)
	for i in 4:
		var expected := absf(host.get_speed_kmh()) / 3.6 / 0.46 / 60
		var slip: float = absf(host.get_wheel_state(i)["slip_speed"]) / 0.46 / 60
		expect(absf(truck.turned[i] - expected) <= slip + 0.05, "wheel %d turns by %.2f in one exposure, not %.2f" % [i, truck.turned[i], expected])
		for part: MeshInstance3D in truck._sharp[i]:
			expect(part.visible == (truck.turned[i] < truck.BLUR_FULL), "the sharp parts of wheel %d" % i)
		expect(truck._sharp[i].size() == 27 and truck._smeared[i].size() == 2, "wheel %d has both kinds of parts" % i)
		for part: MeshInstance3D in truck._smeared[i]:
			expect(part.visible == (truck.turned[i] > truck.BLUR_FROM), "the smeared parts of wheel %d" % i)


# The plume must not get thinner the faster the truck is.
func dust() -> void:
	var spray := DtSpray.new()
	var clouds: Array[MultiMesh] = []
	for i in 2:
		var pieces := MultiMesh.new()
		pieces.transform_format = MultiMesh.TRANSFORM_3D
		pieces.use_colors = true
		pieces.instance_count = 12000
		clouds.append(pieces)
	spray.setup(clouds[0], clouds[1])
	var slow := 0.0
	var fast := 0.0
	while host.get_body().origin.z > 105:
		host.set_input(1, 0, 0, 0, Vector2.ZERO, 0, false)
		step(1)
		spray.update(host, null)
		if slow == 0 and host.get_speed_kmh() > 45:
			slow = _dust_per_meter(spray, clouds[1])
	fast = _dust_per_meter(spray, clouds[1])
	expect(host.get_speed_kmh() > 85, "the truck is fast: %.0f km/h" % host.get_speed_kmh())
	expect(fast > 4 and fast > 0.8 * slow, "dust per metre at 45 km/h: %.1f, at %.0f km/h: %.1f" % [slow, host.get_speed_kmh(), fast])


func _dust_per_meter(spray: DtSpray, pieces: MultiMesh) -> float:
	const SECONDS := 0.5
	var numbers := pieces.buffer
	var young := 0
	for i in pieces.visible_instance_count:
		if numbers[16 * i + 1] > spray.get_time() - SECONDS:
			young += 1
	return young / (SECONDS * host.get_speed_kmh() / 3.6)


func clods() -> void:
	var node := DtClods.new()
	node.multimesh = MultiMesh.new()
	node.multimesh.transform_format = MultiMesh.TRANSFORM_3D
	node.multimesh.use_colors = true
	node.multimesh.use_custom_data = true
	node.multimesh.instance_count = 6000
	root.add_child(node)
	node.update(host)
	var before := flights(node)
	step(1)
	node.update(host)
	var after := flights(node)
	expect(after.size() > 100, "lumps fly: %d" % after.size())
	var wrong := 0
	var seen := 0
	for name: float in after:
		if before.has(name):
			seen += 1
			var velocity: Vector3 = (after[name][0] - before[name][0]) * 240 / TICKS - host.get_velocity()
			if velocity.length() < 60 and velocity.distance_to(after[name][1]) > 0.5:
				wrong += 1
	expect(seen > 100 and wrong < seen / 50, "their velocities are known: %d of %d are wrong" % [wrong, seen])
	node.update(host)
	expect(str(flights(node)) == str(after), "a second look at the same moment changes nothing")
	node.free()


# By radius: position and velocity relative to the truck.
func flights(node: DtClods) -> Dictionary:
	var out := {}
	var numbers := node.multimesh.buffer
	for i in node.multimesh.visible_instance_count:
		var at := i * CLOD_FLOATS
		var radius := Vector3(numbers[at], numbers[at + 4], numbers[at + 8]).length()
		out[snappedf(radius, 1e-7)] = [Vector3(numbers[at + 3], numbers[at + 7], numbers[at + 11]),
				Vector3(numbers[at + 12], numbers[at + 13], numbers[at + 14])]
	return out


# Full throttle until the truck has passed `until`.
func drive(until: float, most_frames: int) -> void:
	for i in most_frames:
		if host.get_body().origin.z < until:
			return
		host.set_input(1, 0, 0, 0, Vector2.ZERO, 0, false)
		step(1)
	expect(false, "the truck reaches z = %.0f: %s" % [until, host.get_body().origin])


func step(frames: int) -> void:
	for i in frames:
		host.step(TICKS)
		host.refresh()


func expect(condition: bool, what: String) -> void:
	if not condition:
		failures += 1
		print("failed: ", what)
