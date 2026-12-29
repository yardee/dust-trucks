# Loads a truck from truck.glb and rig.json, which know nothing of an engine. Metres, truck axes: -z ahead, +x right, +y
# up, origin in the centre of mass. The GLB holds, each with its origin in its joint and its place at rest:
#
#   body                    with all fixed parts below it, unturned in the origin
#   wheel_fl, _fr, _rl, _rr unturned; meshes below them whose names begin with lugs, spokes or bolts give way to the blur
#   every `part` of the movers in rig.json, see rig.gd
#   mud                     optional: a mesh over the body, whose vertex color red is the greatest thickness
#
# Materials go by their names in LOOKS, which `materials` in rig.json may change. Vertex color red is ambient occlusion.
extends RefCounted

const Dirt := preload("res://scripts/dirt.gd")
const Rig := preload("res://scripts/rig.gd")
const TruckParts := preload("res://scripts/truck_parts.gd")
const PART := preload("res://shaders/truck_part.gdshader")
const VERSION := 1
const RIG := "rig.json"
const GLB := "truck.glb"
const BODY := &"body"
const WHEELS: Array[StringName] = [&"wheel_fl", &"wheel_fr", &"wheel_rl", &"wheel_rr"]
const LINKS: Array[StringName] = [&"arm", &"spring", &"slide"]
const BLURRED: Array[String] = ["lugs", "spokes", "bolts"]
const SHORTEST := 0.001  # m
const ABOVE := 0.003  # m from the lugs and spokes to what is smeared in their place
const SIDE := 0.12    # m from the tread inwards to where the smeared part ends
const LOOKS := {
	"paint": {"color": [0.86, 0.30, 0.04], "roughness": 0.42, "metallic": 0.0, "clearcoat": 1.0},
	"dark": {"color": [0.03, 0.032, 0.036], "roughness": 0.45, "metallic": 0.2, "clearcoat": 0.6},
	"metal": {"color": [0.42, 0.42, 0.43], "roughness": 0.38, "metallic": 0.9, "clearcoat": 0.0},
	"rubber": {"color": [0.027, 0.026, 0.026], "roughness": 0.88, "metallic": 0.0, "clearcoat": 0.0},
	"plastic": {"color": [0.028, 0.028, 0.03], "roughness": 0.8, "metallic": 0.0, "clearcoat": 0.0},
	"interior": {"color": [0.05, 0.05, 0.053], "roughness": 0.85, "metallic": 0.0, "clearcoat": 0.0},
	"spring": {"color": [0.62, 0.05, 0.03], "roughness": 0.4, "metallic": 0.1, "clearcoat": 0.6},
	"glass": {"color": [0.006, 0.008, 0.01], "roughness": 0.05, "metallic": 0.0, "clearcoat": 0.6},
	"lamp_white": {"color": [1.0, 0.95, 0.85], "roughness": 0.3, "metallic": 0.0, "clearcoat": 0.0},
	"lamp_red": {"color": [0.75, 0.015, 0.01], "roughness": 0.3, "metallic": 0.0, "clearcoat": 0.0},
}
const GLOW := {"lamp_white": 1.2, "lamp_red": 0.7}

static var reason := ""  # why the last truck was refused, empty when it was not

var _parts := TruckParts.new()
var _rig: Dictionary
var _vehicle: Dictionary
var _scene: Node3D
var _nodes := {}      # of the GLB by name
var _materials := {}  # by name


# Null when the files are missing, damaged or do not belong together; `reason` tells which. `vehicle` is the content of
# the vehicle file.
static func load(folder: String, vehicle: Dictionary) -> TruckParts:
	var model := new()
	model._vehicle = vehicle
	reason = model._read(folder)
	if model._scene:
		model._scene.free()
	return model._parts if reason.is_empty() else null


func _read(folder: String) -> String:
	if not DirAccess.dir_exists_absolute(folder):
		return "there is no folder " + folder
	for file: String in [RIG, GLB]:
		if not FileAccess.file_exists(folder.path_join(file)):
			return "%s is missing in %s" % [file, folder]
	for step: Callable in [_read_rig.bind(folder.path_join(RIG)), _check_wheel, _check_movers, _make_materials,
			_read_glb.bind(folder.path_join(GLB)), _check_nodes]:
		var fault: String = step.call()
		if not fault.is_empty():
			return fault
	_take_parts()
	return ""


func _read_rig(path: String) -> String:
	var json := JSON.new()
	if json.parse(FileAccess.get_file_as_string(path)) != OK:
		return "%s, line %d: %s" % [RIG, json.get_error_line() + 1, json.get_error_message().replace("\n", " ")]
	if json.data is not Dictionary:
		return RIG + " holds no object"
	_rig = json.data
	if _number(_rig.get("version")) != VERSION:
		return "%s is of version %s, the game reads version %d" % [RIG, _rig.get("version"), VERSION]
	if str(_rig.get("vehicle")) != _vehicle["name"]:
		return "%s belongs to the vehicle %s, not to %s" % [RIG, _rig.get("vehicle"), _vehicle["name"]]
	return ""


func _check_wheel() -> String:
	var wheel := _object(_rig.get("wheel"))
	for key: String in ["radius", "width", "lugs", "spokes", "groove"]:
		var number := _number(wheel.get(key))
		if not number > 0:
			return "%s: the wheel has no \"%s\"" % [RIG, key]
		_parts.wheel[key] = roundi(number) if key in ["lugs", "spokes"] else number
	var rings: Array[float] = []
	rings.assign(_numbers(wheel.get("rings")))
	if rings.is_empty():
		return "%s: the wheel has no \"rings\"" % RIG
	_parts.wheel["rings"] = rings
	return ""


func _check_movers() -> String:
	if _rig.get("movers") is not Array:
		return "%s has no list \"movers\"" % RIG
	var holders := Rig.HUBS.duplicate()
	for entry: Variant in _rig["movers"]:
		var mover := _object(entry)
		var name := str(mover.get("part"))
		var kind := StringName(str(mover.get("kind")))
		var to := StringName(str(mover.get("to", "")))
		if name in holders or name == BODY or name in WHEELS:
			return "%s: %s moves twice" % [RIG, name]
		if kind not in LINKS + [&"hub", &"upright", &"axle"]:
			return "%s: %s is of the unknown kind \"%s\"" % [RIG, name, kind]
		if kind != &"axle" and to not in (holders if kind in LINKS else Rig.HUBS):
			return "%s: %s hangs on %s, which is no %s" % [RIG, name, to, "hub or part before it" if kind in LINKS else "hub"]
		var joints := {}
		for key: String in ["end", "at"]:
			var numbers := _numbers(mover.get(key), 3)
			if numbers.is_empty():
				if kind in [&"hub", &"axle"]:
					numbers = [0.0, 0.0, 0.0]
				else:
					return "%s: %s has no joint \"%s\"" % [RIG, name, key]
			joints[key] = Vector3(numbers[0], numbers[1], numbers[2])
		if kind == &"upright" and joints["end"].distance_to(joints["at"]) < SHORTEST:
			return "%s: %s has no length" % [RIG, name]
		holders.append(StringName(name))
		_parts.movers.append(Rig.Mover.new(null, kind, joints["end"], to, joints["at"]))
	return ""


func _make_materials() -> String:
	var livery := TruckParts.usual_livery(_vehicle)
	livery.merge(_object(_rig.get("livery")), true)
	for key: String in ["line", "number"]:
		if _numbers(livery[key], 2).is_empty():
			return "%s: the livery has no \"%s\"" % [RIG, key]
	if is_nan(_number(livery["roof"])) or livery["gaps"] is not bool:
		return "%s: the livery has no \"%s\"" % [RIG, "gaps" if livery["gaps"] is not bool else "roof"]
	var given := _object(_rig.get("materials"))
	for name: String in given:
		if not LOOKS.has(name):
			_warn("%s describes the unknown material \"%s\"" % [RIG, name])
	for name: String in LOOKS:
		var look: Dictionary = LOOKS[name].merged(_object(given.get(name)), true)
		var color := _numbers(look["color"], 3)
		if color.is_empty():
			return "%s: %s has no \"color\"" % [RIG, name]
		var material := ShaderMaterial.new()
		if name == "paint":
			material = TruckParts.paint(livery, _vehicle)
		else:
			material.shader = PART
			material.set_shader_parameter("glow", GLOW.get(name, 0.0))
		material.resource_name = name
		material.set_shader_parameter("main_color" if name == "paint" else "color", Color(color[0], color[1], color[2]))
		for key: String in ["roughness", "metallic", "clearcoat"]:
			var number := _number(look[key])
			if is_nan(number):
				return "%s: %s has no \"%s\"" % [RIG, name, key]
			material.set_shader_parameter(key, number)
		_materials[name] = material
	return ""


func _read_glb(path: String) -> String:
	var bytes := FileAccess.get_file_as_bytes(path)
	if bytes.size() < 12 or bytes.slice(0, 4) != "glTF".to_ascii_buffer():
		return GLB + " is no GLB file"
	if bytes.decode_u32(8) != bytes.size():
		return "%s has %d bytes of %d" % [GLB, bytes.size(), bytes.decode_u32(8)]
	if FileAccess.get_sha256(path) != str(_rig.get("glb_sha256")).to_lower():
		return "%s has another SHA-256 than %s names" % [GLB, RIG]
	var document := GLTFDocument.new()
	var state := GLTFState.new()
	var error := document.append_from_buffer(bytes, "", state)
	if error == OK:
		var root := document.generate_scene(state)
		if root:
			_scene = Node3D.new()
			_scene.add_child(root)
	return "" if _scene else "%s cannot be read: %s" % [GLB, error_string(error)]


func _check_nodes() -> String:
	for node: Node3D in _scene.find_children("*", "Node3D", true, false):
		_nodes[node.name] = node
	var names: Array[StringName] = [BODY]
	names.append_array(WHEELS)
	for entry: Dictionary in _rig["movers"]:
		names.append(StringName(entry["part"]))
	for name in names:
		if not _nodes.has(name):
			return "%s has no part %s" % [GLB, name]
	if not _place(_nodes[BODY]).is_equal_approx(Transform3D.IDENTITY):
		return "%s: the body does not stand unturned in the origin" % GLB
	for name in WHEELS:
		if not _place(_nodes[name]).basis.is_equal_approx(Basis.IDENTITY):
			return "%s: %s is turned or scaled at rest" % [GLB, name]
	for i in _parts.movers.size():
		var mover := _parts.movers[i]
		mover.node = _nodes[names[1 + WHEELS.size() + i]]
		if mover.kind in LINKS and _place(mover.node).origin.distance_to(mover.end) < SHORTEST:
			return "%s: %s has no length" % [GLB, mover.node.name]
	if _nodes[BODY].find_children("*", "MeshInstance3D", true, false).is_empty():
		return "%s: the body has no mesh" % GLB
	return ""


# From here on nothing can fail. Every part leaves the scene of the GLB.
func _take_parts() -> void:
	if _nodes.has(&"mud"):
		_take_mud(_nodes[&"mud"])
	for part in _meshes(_scene):
		_dress(part)
	_parts.body = _nodes[BODY]
	for name in WHEELS:
		_parts.wheels.append(_nodes[name])
	var moving: Array[Node3D] = []
	for mover in _parts.movers:
		moving.append(mover.node)
	var taken: Array[Node3D] = [_parts.body]
	taken.append_array(_parts.wheels)
	taken.append_array(moving)
	var places := taken.map(_place)
	for i in taken.size():
		taken[i].get_parent().remove_child(taken[i])
		taken[i].transform = places[i]
		taken[i].owner = null
	# All of them, because a node of the GLB may stand below another one.
	for part in _meshes(_parts.body):
		part.add_to_group(Dirt.THIN)
	for node in moving:
		_parts.body.add_child(node)
	for wheel in _parts.wheels:
		_parts.blurred.append(_meshes(wheel).filter(func(part: MeshInstance3D) -> bool:
				return BLURRED.any(func(kind: String) -> bool: return part.name.begins_with(kind))))
	_measure_blur()
	for part in _meshes(_scene):
		_warn("%s: %s belongs neither to the body nor to a moving part and is not drawn" % [GLB, part.name])
	Rig.settle(_parts.movers, _parts.hubs())


# From the first wheel, because all four are alike.
func _measure_blur() -> void:
	for kind: String in ["spokes", "bolts"]:
		var points := PackedVector2Array()
		for point in _parts.turning(kind):
			points.append(Vector2(Vector2(point.y, point.z).length(), point.x))
		if not points.is_empty():
			var face: Array = TruckParts.outline(points, 24).map(func(point: Array) -> Array: return [point[1] + ABOVE, point[0]])
			if kind == "spokes":
				_parts.spoke_face = face
			else:
				_parts.bolt_face = face
	for part: MeshInstance3D in _parts.blurred[0]:
		if part.name.begins_with("spokes") and part.get_surface_override_material_count() > 0:
			_parts.spoke_look = part.get_active_material(0) as ShaderMaterial
	var lugs := PackedVector2Array()
	for point in _parts.turning("lugs"):
		lugs.append(Vector2(absf(point.x), Vector2(point.y, point.z).length()))
	if not lugs.is_empty():
		var tread := TruckParts.outline(lugs, 24)
		var top: float = tread.map(func(point: Array) -> float: return point[1]).max()
		for point: Array in tread:
			_parts.tread_face.append([point[0] + ABOVE, top - point[1]])
		# Without the way over the side of the tyre the smeared part would end in an edge.
		_parts.tread_face.append([_parts.wheel["width"] / 2.0, SIDE])


func _take_mud(node: Node3D) -> void:
	if node is MeshInstance3D and _place(node).is_equal_approx(Transform3D.IDENTITY):
		_parts.mud = node.mesh
	else:
		_warn("%s: the mud is no mesh that stands unturned in the origin" % GLB)
	node.get_parent().remove_child(node)
	node.free()


func _dress(part: MeshInstance3D) -> void:
	for i in part.mesh.get_surface_count():
		var old := part.mesh.surface_get_material(i)
		var name := old.resource_name if old else ""
		if not _materials.has(name):
			_warn("%s: %s has the unknown material \"%s\" and becomes dark" % [GLB, part.name, name])
			_materials[name] = _materials["dark"]
		var material: ShaderMaterial = _materials[name]
		var place := _place(part)
		if name == "paint" and not place.is_equal_approx(Transform3D.IDENTITY):
			material = material.duplicate()
			material.set_shader_parameter("place", place)
		part.set_surface_override_material(i, material)


# In truck axes.
func _place(node: Node3D) -> Transform3D:
	var out := node.transform
	var parent := node.get_parent() as Node3D
	while parent:
		out = parent.transform * out
		parent = parent.get_parent() as Node3D
	return out


func _meshes(node: Node) -> Array[MeshInstance3D]:
	var out: Array[MeshInstance3D] = []
	if node is MeshInstance3D:
		out.append(node)
	for part: MeshInstance3D in node.find_children("*", "MeshInstance3D", true, false):
		out.append(part)
	return out


func _warn(what: String) -> void:
	print("Dust Trucks: ", what)


static func _object(value: Variant) -> Dictionary:
	return value if value is Dictionary else {}


# NAN unless it is a finite number.
static func _number(value: Variant) -> float:
	return float(value) if (value is float or value is int) and is_finite(value) else NAN


# Empty unless all are finite numbers and there are `count` of them, any count without it.
static func _numbers(value: Variant, count := 0) -> Array[float]:
	var out: Array[float] = []
	if value is Array and (count == 0 or value.size() == count):
		for entry: Variant in value:
			if is_nan(_number(entry)):
				return []
			out.append(entry)
	return out
