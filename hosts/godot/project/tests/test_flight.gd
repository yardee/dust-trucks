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
	truck._add_rubble(ShaderMaterial.new())
	wheels(truck)
	dust(data)
	drive(105, 1500)
	wheels(truck)
	drive(75, 300)
	clods()
	struck_clods(truck)
	falling()
	rubble(truck)
	host.close()
	print("test_flight: %s" % ("all passed" if failures == 0 else "%d failed" % failures))
	quit(1 if failures else 0)


# Lumps on the edges of the ruts lie on the ground of the core, beside the wheels and not in their way.
func rubble(truck: Node3D) -> void:
	var numbers: PackedFloat32Array = truck.rubble.multimesh.buffer
	var count: int = truck.rubble.get_count()
	expect(count > 100, "%d lumps lie along the ruts" % count)
	var wrong := 0
	for i in count:
		var k := i * CLOD_FLOATS
		var high := numbers[k + 7]
		wrong += int(absf(high) > 1.0 or numbers[k + 12 + 4] < 0.5 or numbers[k + 12 + 4] > 2.5)
	expect(wrong == 0, "%d of them hang in the air or lie in dry soil" % wrong)
	expect(truck.rubble.multimesh.visible_instance_count == count, "all of them are drawn")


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


# The plume must not get thinner the faster the truck is. Only the sand is dry.
func dust(data: String) -> void:
	var speeds := []
	var plumes := []
	for limit: float in [60.0, 200.0]:
		var other := DtHost.new()
		root.add_child(other)
		other.open(data, "test_area", "race_truck", 1)
		var spray := DtSpray.new()
		var clouds: Array[MultiMesh] = []
		for i in 2:
			var pieces := MultiMesh.new()
			pieces.transform_format = MultiMesh.TRANSFORM_3D
			pieces.use_colors = true
			pieces.instance_count = 12000
			clouds.append(pieces)
		spray.setup(clouds[0], clouds[1])
		for i in 3000:
			if other.get_body().origin.z < -35:
				break
			var fast := other.get_speed_kmh() > limit
			other.set_input(0.0 if fast else 1.0, 0.2 if fast else 0.0, 0, 0, Vector2.ZERO, 0, false)
			other.step(TICKS)
			other.refresh()
			spray.update(other, null)
		speeds.append(other.get_speed_kmh())
		plumes.append(_dust_per_meter(spray, clouds[1], other.get_speed_kmh()))
		other.close()
		other.free()
	expect(speeds[0] < 70 and speeds[1] > 100, "the truck is slow and then fast: %s km/h" % [speeds])
	expect(plumes[1] > 4 and plumes[1] > 0.8 * plumes[0], "dust per metre at %s km/h: %s" % [speeds, plumes])


func _dust_per_meter(spray: DtSpray, pieces: MultiMesh, kmh: float) -> float:
	const SECONDS := 0.5
	var numbers := pieces.buffer
	var young := 0
	for i in pieces.visible_instance_count:
		if numbers[16 * i + 1] > spray.get_time() - SECONDS:
			young += 1
	return young / (SECONDS * kmh / 3.6)


func clods() -> void:
	var node := _clods_node()
	node.update(host)
	# In their first picture lumps have no size.
	step(1)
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


# Mud speeds up all the way down, as heavy drops do, and does not sink like dust.
func falling() -> void:
	var spray := DtSpray.new()
	var clouds: Array[MultiMesh] = []
	for i in 2:
		var pieces := MultiMesh.new()
		pieces.transform_format = MultiMesh.TRANSFORM_3D
		pieces.use_colors = true
		pieces.instance_count = 12000
		clouds.append(pieces)
	spray.setup(clouds[0], clouds[1])
	for i in 60:
		host.set_input(1, 0, 0, 0, Vector2.ZERO, 0, false)
		step(1)
		spray.update(host, null)
	var numbers := clouds[0].buffer
	var count := clouds[0].visible_instance_count
	expect(count > 500, "mud flies: %d pieces" % count)
	var slowest := INF
	var stuck := 0
	var off := 0.0
	var early := 0
	for i in range(0, count, 7):
		var at := 16 * i
		var drag := numbers[at + 2]
		# From 4 m up, at rest.
		var landed := _land(Vector3.ZERO, drag, 4)
		slowest = minf(slowest, landed.y)
		var last := 0.0
		for n in range(1, int(landed.x / 0.05)):
			var speed := -DtSpray.fall(Vector3.ZERO, drag, 0.05 * n).y
			stuck += int(speed < last + 0.12)
			last = speed
		# Against the same flight worked out step by step.
		var start := Vector3(numbers[at], numbers[at + 4], numbers[at + 8])
		var velocity := start
		var height := 0.0
		var flown := 0.0
		for n in 1000:
			velocity += (Vector3(0, -9.81, 0) - drag * velocity.length() * velocity) * 0.001
			height += velocity.y * 0.001
			flown += velocity.length() * 0.001
		off = maxf(off, absf(height - DtSpray.fall(start, drag, 1.0).x) / flown)
		# Cards come apart on the way, drops are seen until they land.
		var life := numbers[at + 5] - numbers[at + 1]
		if numbers[at + 10] == 0 and DtSpray.fall(start, drag, life).x > -0.3:
			early += 1
	expect(slowest > 7.5, "the slowest mud lands from 4 m at %.1f m/s" % slowest)
	expect(stuck == 0, "%d times a falling piece hardly got faster" % stuck)
	expect(off < 0.12, "after 1 s the path is off by up to %.1f %% of its length" % (100 * off))
	expect(early == 0, "%d drops vanish in the air" % early)


# Seconds and speed at the end of a fall.
func _land(start: Vector3, drag: float, height: float) -> Vector2:
	var t := 0.0
	while t < 5 and DtSpray.fall(start, drag, t).x > -height:
		t += 0.005
	return Vector2(t, -DtSpray.fall(start, drag, t).y)


# The core lets lumps fly through the truck; the picture must not.
func struck_clods(truck: Node3D) -> void:
	var inside := [0, 0]
	var drawn := [0, 0]
	for with_truck in 2:
		var node := _clods_node()
		if with_truck == 1:
			node.set_dirt(truck.dirt.dirt)
		for i in 28:
			step(1)
			node.update(host)
			# What is inside already when the node starts has not been seen to strike.
			if i < 8:
				continue
			var to_body := host.get_body().affine_inverse()
			for flight: Array in flights(node).values():
				inside[with_truck] += int(AABB(Vector3(-0.8, 0.1, -1.5), Vector3(1.6, 0.6, 2.8)).has_point(to_body * flight[0]))
				drawn[with_truck] += 1
		node.free()
	expect(inside[0] > 20, "lumps fly through the truck of the core: %d" % inside[0])
	expect(inside[1] <= inside[0] / 20, "%d of %d are drawn inside the truck" % [inside[1], inside[0]])
	expect(drawn[1] > drawn[0] / 4, "%d of %d lumps are drawn" % [drawn[1], drawn[0]])


func _clods_node() -> DtClods:
	var node := DtClods.new()
	node.multimesh = MultiMesh.new()
	node.multimesh.transform_format = MultiMesh.TRANSFORM_3D
	node.multimesh.use_colors = true
	node.multimesh.use_custom_data = true
	node.multimesh.instance_count = 6000
	root.add_child(node)
	return node


# By radius: position and velocity relative to the truck.
func flights(node: DtClods) -> Dictionary:
	var out := {}
	var numbers := node.multimesh.buffer
	for i in node.multimesh.visible_instance_count:
		var at := i * CLOD_FLOATS
		var radius := Vector3(numbers[at], numbers[at + 4], numbers[at + 8]).length()
		if radius == 0:
			continue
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
