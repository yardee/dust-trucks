# godot --headless --path hosts/godot/project --script res://tests/test_sound.gd -- <data folder> <folder for copies>
# Headless runs have a real audio thread, only without a loudspeaker.
extends SceneTree

const RATE := 48000
const VEHICLE := "vehicles/race_truck.json"

var failures := 0


func _initialize() -> void:
	var arguments := OS.get_cmdline_user_args()
	var data := arguments[0]

	var host := DtHost.new()
	root.add_child(host)
	var player := AudioStreamPlayer.new()
	root.add_child(player)
	await process_frame
	for round_number in 25:
		expect(host.open(data, "test_area", "race_truck", 1) and host.start(), "the simulation starts")
		player.stream = host.make_sound()
		player.play()
		await create_timer(0.02).timeout
		expect(player.playing, "the sound plays")
		# In the wrong order on purpose: the audio thread still asks for sound when the simulation goes away.
		host.close()
		await create_timer(0.02).timeout
	var last: WeakRef = weakref(player.get_stream_playback())
	player.stop()
	for i in 100:
		if last.get_ref() == null:
			break
		await create_timer(0.01).timeout
	expect(last.get_ref() == null, "a stopped sound is released")

	var original := engine(data)
	expect(original == engine(data), "the same vehicle sounds the same")
	var diesel := copy_with_engine(data, arguments[1], "inline6_diesel")
	var other := engine(diesel)
	expect(not other.is_empty() and original != other, "the engine sounds as the file of the vehicle says")

	print("test_sound: %s" % ("all passed" if failures == 0 else "%d failed" % failures))
	quit(1 if failures else 0)


# A second of the engine alone.
func engine(data: String) -> PackedVector2Array:
	var host := DtHost.new()
	if not host.open(data, "test_area", "race_truck", 1):
		expect(false, "opens %s: %s" % [data, host.get_last_error()])
		host.free()
		return PackedVector2Array()
	for id: String in ["audio.tire", "audio.mud", "audio.gravel", "audio.wind", "audio.impacts"]:
		host.set_tunable(id, 0)
	host.step(4)
	var playback := host.make_sound().instantiate_playback()
	playback.start()
	var samples := playback.mix_audio(1.0, RATE)
	host.free()
	return samples


func copy_with_engine(data: String, to: String, engine_name: String) -> String:
	for folder: String in ["", "vehicles", "worlds"]:
		DirAccess.make_dir_recursive_absolute(to.path_join(folder))
		for file in DirAccess.get_files_at(data.path_join(folder)):
			DirAccess.copy_absolute(data.path_join(folder).path_join(file), to.path_join(folder).path_join(file))
	var vehicle: Dictionary = JSON.parse_string(FileAccess.get_file_as_string(to.path_join(VEHICLE)))
	vehicle["engine_sound"] = engine_name
	FileAccess.open(to.path_join(VEHICLE), FileAccess.WRITE).store_string(JSON.stringify(vehicle))
	return to


func expect(condition: bool, what: String) -> void:
	if not condition:
		failures += 1
		print("failed: ", what)
