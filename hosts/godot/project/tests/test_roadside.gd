# godot --headless --path hosts/godot/project --script res://tests/test_roadside.gd -- <data folder>
# Where the grass, the stones and the stakes beside the lane stand.
extends SceneTree

const FLOATS := 16

var failures := 0


func _initialize() -> void:
	var data := OS.get_cmdline_user_args()[0]
	var host := DtHost.new()
	root.add_child(host)
	expect(host.open(data, "test_area", "race_truck", 1), "the test area opens " + host.get_last_error())
	var area: Dictionary = JSON.parse_string(FileAccess.get_file_as_string(data.path_join("worlds/test_area.json")))

	expect(DtRoadside.outside(area, 0, 250) < 0, "the start is on the way")
	expect(DtRoadside.outside(area, 14, 0) < 0 and DtRoadside.outside(area, 16, 0) > 0, "the field ends at 15 m")
	expect(DtRoadside.outside(area, 60, 0) < 0 and DtRoadside.outside(area, 67, 0) > 0, "the lane ends at 66 m")
	expect(DtRoadside.outside(area, 0, -360) < 0 and DtRoadside.outside(area, 0, -367) > 0, "so does its turn")

	var started := Time.get_ticks_usec()
	var found := DtRoadside.scatter(host, area)
	var took := (Time.get_ticks_usec() - started) / 1000.0
	var counts := [0, 0]
	var on_the_way := 0
	var close := 0
	var steep := 0
	for chunk: Dictionary in found["chunks"]:
		for kind in 2:
			var numbers: PackedFloat32Array = chunk[["tufts", "stones"][kind]]
			counts[kind] += numbers.size() / FLOATS
			for i in range(0, numbers.size(), FLOATS):
				var at: Vector3 = chunk["origin"] + Vector3(numbers[i + 3], numbers[i + 7], numbers[i + 11])
				var off := DtRoadside.outside(area, at.x, at.z)
				# A stone may lie up to 0.1 m beside the place that was checked.
				on_the_way += int(off < 0.2)
				close += int(off < 6)
				steep += int(absf(at.y) > 1.2)
	expect(counts[0] > 20000 and counts[1] > 3000, "%d tufts and %d stones" % counts)
	expect(on_the_way == 0, "%d of them stand in the way" % on_the_way)
	expect(close > (counts[0] + counts[1]) / 3, "most stand close to the edge: %d" % close)
	expect(steep == 0, "%d of them hang in the air" % steep)
	expect(took < 1500, "it took %.0f ms" % took)

	var stakes: Array = found["stakes"]
	expect(stakes.size() > 300, "%d stakes" % stakes.size())
	for stake: Transform3D in stakes:
		var off := DtRoadside.outside(area, stake.origin.x, stake.origin.z)
		expect(off > 0.1 and off < 0.5, "a stake is %.2f m from the edge at %s" % [off, stake.origin])
	expect(DtRoadside.scatter(host, area).hash() == found.hash(), "the same area gives the same places")

	host.close()
	print("test_roadside: %s, %d tufts, %d stones, %d stakes in %.0f ms" % ["all passed" if failures == 0 else "%d failed" % failures,
			counts[0], counts[1], stakes.size(), took])
	quit(1 if failures else 0)


func expect(condition: bool, what: String) -> void:
	if not condition:
		failures += 1
		print("failed: ", what)
