# godot --headless --path hosts/godot/project --script res://tests/test_host.gd -- <data folder> <recording>
extends SceneTree

var failures := 0
var updates := 0


func _initialize() -> void:
	var arguments := OS.get_cmdline_user_args()
	var data := arguments[0]
	var host := DtHost.new()
	root.add_child(host)

	expect(not host.open(data, "no_such_world", "race_truck", 1), "a missing world is refused")
	expect("no_such_world" in host.get_last_error(), "the error names the world file: " + host.get_last_error())
	expect(host.open(data, "test_area", "race_truck", 1), "the test area opens " + host.get_last_error())

	host.frame_updated.connect(func() -> void: updates += 1)
	host.step(240)
	host.refresh()
	expect(updates == 1 and host.get_tick() == 240, "refresh shows the tick that was reached")
	var body := host.get_body()
	expect(body.origin.distance_to(Vector3(0, 0.65, 250)) < 0.2, "the truck stands at the start: %s" % body.origin)
	expect((-body.basis.z).dot(Vector3.FORWARD) > 0.99, "the truck looks along -z")
	var front_left := body.affine_inverse() * host.get_wheel(0).origin
	expect(front_left.x < -0.8 and front_left.z < -1.0, "wheel 0 is the front left one: %s" % front_left)
	expect(host.get_wheel_state(3)["contact"], "the rear right wheel stands on the ground")
	expect(host.get_camera().origin.z > body.origin.z + 3, "the camera is behind the truck")
	expect(host.get_rocks().size() >= 40, "the rocks are there")

	hold(host, 1, 0, 0, 480)
	expect(host.get_velocity().z < -5, "full throttle moves the truck forward: %s" % host.get_velocity())
	hold(host, 0.3, 0, 1, 240)
	expect(host.get_wheel_state(0)["steer_angle"] > 0.05, "positive steering turns the wheels to the right")
	expect(host.get_velocity().x > 0.2, "the truck turns right: %s" % host.get_velocity())

	var tunables := host.get_tunables()
	expect(tunables.size() > 50, "tunables are listed")
	expect(host.set_tunable(tunables[0]["id"], tunables[0]["max"]), "a tunable can be set")
	expect(not host.set_tunable("no.such", 1), "an unknown tunable is refused")

	expect(host.replay(arguments[1]), "the recording can be replayed " + host.get_last_error())
	host.step(1200)
	host.refresh()
	print("state hash %s at tick %d" % [host.get_state_hash(), host.get_tick()])

	var sound := host.make_sound()
	var playback := sound.instantiate_playback()
	playback.start()
	var peak := 0.0
	for block in 20:
		for frame: Vector2 in playback.mix_audio(1.0, 512):
			peak = maxf(peak, absf(frame.x))
	expect(peak > 0.01 and peak <= 1.0, "the engine is heard, peak %.3f" % peak)
	host.close()
	var silent := true
	for frame: Vector2 in playback.mix_audio(1.0, 512):
		silent = silent and frame == Vector2.ZERO
	expect(silent, "a closed simulation is silent")

	print("test_host: %s" % ("all passed" if failures == 0 else "%d failed" % failures))
	quit(1 if failures else 0)


func hold(host: DtHost, throttle: float, brake: float, steer: float, ticks: int) -> void:
	host.set_input(throttle, brake, steer, 0, Vector2.ZERO, 0, false)
	host.step(ticks)
	host.refresh()


func expect(condition: bool, what: String) -> void:
	if not condition:
		failures += 1
		print("failed: ", what)
