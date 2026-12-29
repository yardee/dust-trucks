# Sliders for every tunable of the core. Nothing here takes the keyboard except the text fields, so the truck can be
# driven while the panel is open.
extends PanelContainer

const Tuning := preload("res://scripts/tuning.gd")
const GROUP_TITLES := {
	"vehicle": "Auto",
	"tire": "Pneumatiky",
	"camera": "Kamera",
	"input": "Náběh kláves",
	"Audio": "Hlasitost",
	"rumble": "Vibrace ovladače",
	"soil": "Výpočet půdy",
	"clods": "Odlétající hroudy",
	"sand": "Písek",
	"wet_mud": "Mokré bahno",
	"firm_mud": "Tuhé bahno",
	"gravel": "Štěrk",
}
# What a driver notices first, on top of the panel.
const MAIN := {
	"vehicle.brake_torque_nm": "Síla brzd",
	"tire.base_friction": "Přilnavost na pevném podkladu",
	"tire.wet_grip": "Záběr pneumatik v bahně",
	"wet_mud.k_kn": "Únosnost bahna (méně = měkčí)",
	"audio.engine": "Hlasitost motoru",
	"audio.mud": "Hlasitost bahna",
	"camera.distance": "Vzdálenost kamery",
	"camera.fov_slow": "Zorný úhel v klidu",
	"camera.fov_fast": "Zorný úhel v rychlosti",
}
const SAVE_DELAY := 0.6
const ACCENT := Color("f2a33a")
const QUIET_INK := Color("b9b2a4")

var tuning: Tuning
var search := LineEdit.new()
var reset_all := Button.new()
var state := Label.new()
var groups: Array[FoldableContainer] = []
var rows := {}  # id -> {root, slider, field, reset, words}

var _save_timer := Timer.new()
var _nothing := Label.new()
var _typed := {}  # keys pressed since the text field took the focus


func setup(with: Tuning) -> void:
	tuning = with
	var page := VBoxContainer.new()
	page.add_theme_constant_override("separation", 8)
	add_child(page)

	var head := HBoxContainer.new()
	page.add_child(head)
	var title := Label.new()
	title.text = "Ladění"
	title.size_flags_horizontal = SIZE_EXPAND_FILL
	title.add_theme_font_size_override("font_size", 24)
	head.add_child(title)
	reset_all.text = "Vrátit vše na výchozí"
	reset_all.focus_mode = FOCUS_NONE
	reset_all.pressed.connect(_on_reset_all)
	head.add_child(reset_all)

	search.placeholder_text = "Hledat, např. brzda, kamera, wet_mud"
	search.clear_button_enabled = true
	search.text_changed.connect(_filter)
	_leave_when_done(search)
	page.add_child(search)
	state.add_theme_color_override("font_color", QUIET_INK)
	state.add_theme_font_size_override("font_size", 14)
	state.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	page.add_child(state)

	var scroll := ScrollContainer.new()
	scroll.size_flags_vertical = SIZE_EXPAND_FILL
	scroll.horizontal_scroll_mode = ScrollContainer.SCROLL_MODE_DISABLED
	page.add_child(scroll)
	var list := VBoxContainer.new()
	list.size_flags_horizontal = SIZE_EXPAND_FILL
	list.add_theme_constant_override("separation", 6)
	scroll.add_child(list)
	_nothing.text = "Nic takového tu není."
	_nothing.visible = false
	list.add_child(_nothing)

	var by_id := {}
	for item in tuning.items:
		by_id[item["id"]] = item
	var main := _add_group(list, "Nejdůležitější")
	for id: String in MAIN:
		if by_id.has(id):
			_add_row(main, by_id[id], MAIN[id])
	var by_group := {}
	for group: String in GROUP_TITLES:
		by_group[group] = []
	for item in tuning.items:
		if not rows.has(item["id"]):
			by_group.get_or_add(item["group"], []).append(item)
	for group: String in by_group:
		if by_group[group].is_empty():
			continue
		var box := _add_group(list, GROUP_TITLES.get(group, group))
		for item: Dictionary in by_group[group]:
			_add_row(box, item, "")
	_filter("")

	_save_timer.one_shot = true
	_save_timer.wait_time = SAVE_DELAY
	_save_timer.timeout.connect(_save)
	add_child(_save_timer)
	tuning.changed.connect(_on_changed)
	_show_state()


func _exit_tree() -> void:
	if tuning and tuning.unsaved:
		tuning.save()


func _input(event: InputEvent) -> void:
	# The other controls do not take the focus, so a click on them would leave the keyboard with the text field.
	var field := get_viewport().gui_get_focus_owner() as LineEdit
	if field and event is InputEventMouseButton and event.is_pressed() \
			and not field.get_global_rect().has_point((event as InputEventMouseButton).position):
		field.release_focus()
	var key := event as InputEventKey
	if field == null or key == null or not key.pressed:
		return
	# A key held for driving goes on repeating and would fill the field.
	if key.echo and not _typed.has(key.physical_keycode):
		get_viewport().set_input_as_handled()
	elif not key.echo:
		_typed[key.physical_keycode] = true


func _add_group(list: VBoxContainer, title: String) -> VBoxContainer:
	var group := FoldableContainer.new()
	group.title = title
	group.focus_mode = FOCUS_NONE
	list.add_child(group)
	groups.append(group)
	var box := VBoxContainer.new()
	box.add_theme_constant_override("separation", 4)
	group.add_child(box)
	return box


func _add_row(box: VBoxContainer, item: Dictionary, title: String) -> void:
	var id: String = item["id"]
	var root := HBoxContainer.new()
	root.add_theme_constant_override("separation", 8)
	root.tooltip_text = "%s\nod %s do %s, výchozí %s" % [id, written(item["min"]), written(item["max"]), written(item["value"])]
	box.add_child(root)

	var names := VBoxContainer.new()
	names.size_flags_horizontal = SIZE_EXPAND_FILL
	names.add_theme_constant_override("separation", -4)
	names.mouse_filter = MOUSE_FILTER_PASS
	names.alignment = BoxContainer.ALIGNMENT_CENTER
	root.add_child(names)
	if title:
		var name_label := Label.new()
		name_label.text = title
		name_label.add_theme_font_size_override("font_size", 15)
		names.add_child(name_label)
	var id_label := Label.new()
	id_label.text = id
	id_label.clip_text = true
	id_label.text_overrun_behavior = TextServer.OVERRUN_TRIM_ELLIPSIS
	id_label.add_theme_font_size_override("font_size", 12 if title else 14)
	if title:
		id_label.add_theme_color_override("font_color", QUIET_INK)
	names.add_child(id_label)

	var slider := HSlider.new()
	slider.min_value = item["min"]
	slider.max_value = item["max"]
	slider.step = 0
	slider.exp_edit = item["min"] > 0 and item["max"] / item["min"] >= 100
	slider.focus_mode = FOCUS_NONE
	slider.scrollable = false
	slider.custom_minimum_size.x = 130
	slider.size_flags_vertical = SIZE_SHRINK_CENTER
	slider.value_changed.connect(func(value: float) -> void: _change(id, _rounded(value)))
	root.add_child(slider)

	var field := LineEdit.new()
	field.custom_minimum_size.x = 72
	field.alignment = HORIZONTAL_ALIGNMENT_RIGHT
	field.size_flags_vertical = SIZE_SHRINK_CENTER
	field.select_all_on_focus = true
	field.focus_exited.connect(func() -> void: _enter(id, field.text))
	_leave_when_done(field)
	root.add_child(field)

	var reset := Button.new()
	reset.text = "Vrátit"
	reset.focus_mode = FOCUS_NONE
	reset.size_flags_vertical = SIZE_SHRINK_CENTER
	reset.add_theme_font_size_override("font_size", 13)
	reset.pressed.connect(func() -> void: _after(tuning.reset(id)))
	root.add_child(reset)

	rows[id] = {"root": root, "slider": slider, "field": field, "reset": reset,
			"words": plain(" ".join([id, title, GROUP_TITLES.get(item["group"], item["group"])]))}
	_show_row(id)


func _leave_when_done(field: LineEdit) -> void:
	field.focus_mode = FOCUS_CLICK
	field.focus_entered.connect(func() -> void: _typed.clear())
	field.editing_toggled.connect(func(editing: bool) -> void:
		if not editing:
			field.release_focus())


func _change(id: String, value: float) -> void:
	if not is_equal_approx(value, tuning.get_value(id)):
		_after(tuning.set_value(id, value))
	_show_row(id)


func _enter(id: String, text: String) -> void:
	var number := text.strip_edges().replace(",", ".")
	# Leaving the field without a change must not round a value that has more digits than are shown.
	if number.is_valid_float() and text != written(tuning.get_value(id)):
		_change(id, number.to_float())
	else:
		_show_row(id)


func _after(accepted: bool) -> void:
	if not accepted:
		state.text = "Při přehrávání záznamu platí hodnoty ze záznamu."


func _on_reset_all() -> void:
	tuning.reset_all()


func _on_changed(id: String) -> void:
	_show_row(id)
	_save_timer.start()
	_show_state()


func _save() -> void:
	tuning.save()
	_show_state()


func _show_state() -> void:
	var changed := tuning.get_changed().size()
	reset_all.disabled = changed == 0
	if tuning.note:
		state.text = tuning.note
	elif changed:
		state.text = "%s od výchozích. Změny se ukládají samy." % Tuning.count(changed, "hodnota se liší",
				"hodnoty se liší", "hodnot se liší")
	else:
		state.text = "Všechny hodnoty jsou výchozí. Změny se ukládají samy."


func _show_row(id: String) -> void:
	var row: Dictionary = rows[id]
	var value := tuning.get_value(id)
	var changed := tuning.is_changed(id)
	(row["slider"] as HSlider).set_value_no_signal(value)
	(row["field"] as LineEdit).text = written(value)
	if changed:
		(row["field"] as LineEdit).add_theme_color_override("font_color", ACCENT)
	else:
		(row["field"] as LineEdit).remove_theme_color_override("font_color")
	(row["reset"] as Button).disabled = not changed
	(row["reset"] as Button).modulate.a = 1.0 if changed else 0.0


func _filter(text: String) -> void:
	var wanted := plain(text).split(" ", false)
	for id: String in rows:
		var words: String = rows[id]["words"]
		rows[id]["root"].visible = Array(wanted).all(func(word: String) -> bool: return word in words)
	var any := false
	for i in groups.size():
		var found: bool = groups[i].get_child(0).get_children().any(func(row: Control) -> bool: return row.visible)
		groups[i].visible = found
		groups[i].folded = wanted.is_empty() and i > 0
		any = any or found
	_nothing.visible = not any


static func plain(text: String) -> String:
	var out := text.to_lower()
	const FROM := "áčďéěíňóřšťúůýž"
	const TO := "acdeeinorstuuyz"
	for i in FROM.length():
		out = out.replace(FROM[i], TO[i])
	return out


static func written(value: float) -> String:
	return String.num(value, _decimals(value)).trim_suffix(".0").replace(".", ",")


static func _rounded(value: float) -> float:
	return snappedf(value, pow(10, -_decimals(value)))


# Four digits that count.
static func _decimals(value: float) -> int:
	return 0 if value == 0 else clampi(3 - floori(log(absf(value)) / log(10)), 0, 6)
