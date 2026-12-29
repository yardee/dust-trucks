# Writes the stand-in as the files of a model, truck.glb and rig.json. They are in the format that truck_model.gd reads.
extends RefCounted

const Rig := preload("res://scripts/rig.gd")
const TruckParts := preload("res://scripts/truck_parts.gd")
const TruckStandin := preload("res://scripts/truck_standin.gd")
# The materials of the stand-in by their color.
const NAMES := {
	Color(0.78, 0.76, 0.71): "interior", Color(0.03, 0.032, 0.036): "dark", Color(0.028, 0.028, 0.03): "plastic",
	Color(0.006, 0.008, 0.01): "glass", Color(0.027, 0.026, 0.026): "rubber", Color(0.42, 0.42, 0.43): "metal",
	Color(0.62, 0.05, 0.03): "spring",
}


# `change` gets the scene and the content of rig.json before they are written.
static func write(folder: String, vehicle: Dictionary, change := Callable()) -> void:
	var parts := TruckStandin.build(vehicle)
	var scene := Node3D.new()
	scene.name = "truck"
	parts.body.name = "body"
	scene.add_child(parts.body)
	var rig := {"version": 1, "vehicle": vehicle["name"], "wheel": parts.wheel, "movers": [], "materials": {},
			"livery": {"line": [0.2, 0.22], "number": [0.17, 0.001], "roof": 0.9, "gaps": true}}
	# The moving parts stand beside the body, as they do in a file that Blender wrote.
	for mover in parts.movers:
		parts.body.remove_child(mover.node)
		scene.add_child(mover.node)
		rig["movers"].append({"part": mover.node.name, "kind": mover.kind, "end": numbers(mover.end), "to": mover.to, "at": numbers(mover.at)})
	for i in 4:
		var wheel := parts.wheels[i]
		scene.add_child(wheel)
		for part: MeshInstance3D in parts.blurred[i]:
			part.name = ("lugs_%d" if part == parts.blurred[i][0] else "spokes_%d") % part.get_index()
	var materials := {}
	for part: MeshInstance3D in scene.find_children("*", "MeshInstance3D", true, false):
		if part.name.begins_with("@"):
			part.name = "%s_part_%d" % [part.get_parent().name, part.get_index()]
		part.mesh.surface_set_material(0, _named(part.material_override, materials, rig["materials"]))
		part.material_override = null
		# Its side tubes are flat, because a bar along z has no thickness there. No file can hold such a place.
		if is_zero_approx(part.basis.determinant()):
			var along := part.basis.y.normalized()
			part.basis = Basis(0.0001 * Vector3.RIGHT, part.basis.y, 0.0001 * Vector3.RIGHT.cross(along))
	if change.is_valid():
		change.call(scene, rig)
	for node in scene.find_children("*", "", true, false):
		node.owner = scene
	var document := GLTFDocument.new()
	var state := GLTFState.new()
	DirAccess.make_dir_recursive_absolute(folder)
	var glb := folder.path_join("truck.glb")
	if document.append_from_scene(scene, state) != OK or document.write_to_filesystem(state, glb) != OK:
		push_error("cannot write ", glb)
	scene.free()
	rig["glb_sha256"] = FileAccess.get_sha256(glb)
	save(folder, JSON.stringify(rig, "\t"))


static func save(folder: String, rig: String) -> void:
	FileAccess.open(folder.path_join("rig.json"), FileAccess.WRITE).store_string(rig)


static func numbers(v: Vector3) -> Array:
	return [v.x, v.y, v.z]


static func _named(from: Material, known: Dictionary, looks: Dictionary) -> Material:
	var name := "paint"
	var standard := from as StandardMaterial3D
	if standard and standard.emission_enabled:
		name = "lamp_red" if standard.albedo_color.g < 0.5 else "lamp_white"
	elif standard:
		name = NAMES[standard.albedo_color]
		looks[name] = {"color": [standard.albedo_color.r, standard.albedo_color.g, standard.albedo_color.b], "roughness": standard.roughness,
				"metallic": standard.metallic, "clearcoat": standard.clearcoat if standard.clearcoat_enabled else 0.0}
	if not known.has(name):
		known[name] = StandardMaterial3D.new()
		known[name].resource_name = name
	return known[name]
