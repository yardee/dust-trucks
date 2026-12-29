# The tunables of the core with the changes of the player, which are kept in a file.
extends RefCounted

signal changed(id: String)

const FILE := "user://tuning.json"

var items: Array[Dictionary] = []  # id, group, value (the default), min, max
var note := ""                     # about the file, for the player
var unsaved := false

var _host: DtHost
var _path: String
var _defaults := {}
var _values := {}
var _touched := {}  # ids set by the player or from the file
var _loaded := false


func _init(host: DtHost, path := FILE) -> void:
	_host = host
	_path = path
	items = host.get_tunables()
	for item in items:
		_defaults[item["id"]] = item["value"]
		_values[item["id"]] = item["value"]


func load_file() -> void:
	_loaded = true
	var saved := _read_file()
	var unknown := 0
	for id: String in saved:
		if not (_defaults.has(id) and saved[id] is float and set_value(id, saved[id])):
			unknown += 1
	unsaved = false
	if unknown:
		note = "Uložené ladění: %s se nepodařilo použít." % count(unknown, "hodnotu", "hodnoty", "hodnot")


func _read_file() -> Dictionary:
	if not FileAccess.file_exists(_path):
		return {}
	var parser := JSON.new()
	var saved: Variant = null
	if parser.parse(FileAccess.get_file_as_string(_path)) == OK and parser.data is Dictionary:
		saved = parser.data.get("values")
	if not saved is Dictionary:
		# Saving would overwrite it, and the player may want to repair it.
		DirAccess.rename_absolute(_path, _path + ".bad")
		note = "Uložené ladění nejde přečíst, platí výchozí hodnoty."
		return {}
	return saved


func save() -> void:
	# After a replay the file holds values that were never loaded.
	var values := {} if _loaded else _read_file()
	for id: String in _touched:
		if is_changed(id):
			values[id] = _values[id]
		else:
			values.erase(id)
	# A crash while writing must not leave half a file behind.
	var file := FileAccess.open(_path + ".new", FileAccess.WRITE)
	if file == null or not file.store_string(JSON.stringify({"values": values}, "\t")):
		note = "Ladění nejde uložit."
		return
	file.close()
	if DirAccess.rename_absolute(_path + ".new", _path) != OK:
		note = "Ladění nejde uložit."
		return
	note = ""
	unsaved = false


func get_value(id: String) -> float:
	return _values[id]


func get_default(id: String) -> float:
	return _defaults[id]


func is_changed(id: String) -> bool:
	return not is_equal_approx(_values[id], _defaults[id])


func get_changed() -> PackedStringArray:
	return PackedStringArray(_values.keys().filter(is_changed))


# False while a recording plays, because the core then takes the values from the recording.
func set_value(id: String, value: float) -> bool:
	for item in items:
		if item["id"] != id:
			continue
		if not is_finite(value) or not _host.set_tunable(id, value):
			return false
		_values[id] = clampf(value, item["min"], item["max"])
		unsaved = true
		_touched[id] = true
		changed.emit(id)
		return true
	return false


func reset(id: String) -> bool:
	return set_value(id, _defaults[id])


func reset_all() -> void:
	for id in get_changed():
		reset(id)


static func count(number: int, one: String, few: String, many: String) -> String:
	return "%d %s" % [number, one if number == 1 else (few if number >= 2 and number <= 4 else many)]
