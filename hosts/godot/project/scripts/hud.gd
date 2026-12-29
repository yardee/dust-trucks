# What the player sees over the picture, and the keys that change it.
extends CanvasLayer

const Controls := preload("res://scripts/controls.gd")
const Tuning := preload("res://scripts/tuning.gd")
const TuningPanel := preload("res://scripts/tuning_panel.gd")
const Graph := preload("res://scripts/graph.gd")

const DESIGNED_FOR := Vector2(1600, 900)
const HINT_SECONDS := 12.0
const NOTE_SECONDS := 9.0
const FADE_SECONDS := 0.8
const MARGIN := 24
const SURFACE := Color(0.075, 0.068, 0.058, 0.78)
const INK := Color("f3efe6")
const QUIET_INK := Color("b9b2a4")
const ACCENT := Color("f2a33a")
const WARNING := Color("e5484d")
const DARK := Color("1a1611")

const KEY_HINTS := [
	["W S", "plyn a brzda"], ["A D", "řízení"], ["Mezerník", "ruční brzda"], ["Q", "redukce"], ["E", "uzávěrka"],
	["C", "kamera"], ["R", "zpět na kola"], ["Tab", "ladění"], ["F1", "nápověda"], ["F2", "graf"], ["F3", "rozmazání"],
	["F11", "celá obrazovka"], ["Esc", "konec"],
]
const PAD_HINTS := [
	["R2 L2", "plyn a brzda"], ["Levá páčka", "řízení"], ["Pravá páčka", "rozhled"], ["R1 nebo křížek", "ruční brzda"],
	["L1", "držet pro zpátečku"], ["Čtvereček", "redukce"], ["Kolečko", "uzávěrka"], ["Trojúhelník", "kamera"],
	["Create", "zpět na kola"], ["Options", "nápověda"],
]

var host: DtHost
var controls: Controls
var panel: TuningPanel
var graph := Graph.new()
var speed := Label.new()
var gear := Label.new()
var rpm := Label.new()
var rpm_bar := ProgressBar.new()
var low_range := Label.new()
var diff_lock := Label.new()
var fps := Label.new()
var hint := RichTextLabel.new()
var note := Label.new()
var message := Label.new()
var loading := ColorRect.new()

var _limit := 6500.0
var _mode_before := Window.MODE_MAXIMIZED
var _text_font := SystemFont.new()
var _number_font := SystemFont.new()
var _fill := StyleBoxFlat.new()
var _hint_left := 0.0
var _note_left := 0.0


func _init() -> void:
	_text_font.font_names = ["Avenir Next", "Helvetica Neue", "Arial"]
	_text_font.font_weight = 500
	_number_font.font_names = ["Avenir Next Condensed", "Avenir Next", "Helvetica Neue"]
	_number_font.font_weight = 700


func _ready() -> void:
	get_window().size_changed.connect(_fit)
	_fit()
	var page := Control.new()
	page.set_anchors_preset(Control.PRESET_FULL_RECT)
	page.mouse_filter = Control.MOUSE_FILTER_IGNORE
	page.theme = _make_theme()
	add_child(page)
	_build_gauges(page)
	_build_graph(page)
	_build_texts(page)


# `levers` tells whether the state of low range and lock is known, which it is not while a recording drives.
func watch(source: DtHost, with: Controls, tuning: Tuning, limit_rpm: float, levers: bool) -> void:
	host = source
	controls = with
	_limit = limit_rpm
	low_range.visible = levers
	diff_lock.visible = levers
	host.frame_updated.connect(_update)
	controls.device_changed.connect(show_hint)
	panel = TuningPanel.new()
	panel.set_anchors_and_offsets_preset(Control.PRESET_LEFT_WIDE)
	panel.offset_left = MARGIN
	panel.offset_top = MARGIN
	panel.offset_right = MARGIN + 540
	panel.offset_bottom = -MARGIN
	panel.add_theme_stylebox_override("panel", _surface(16))
	panel.visible = false
	get_child(0).add_child(panel)
	panel.setup(tuning)
	var changed := tuning.get_changed().size()
	if tuning.note:
		show_note(tuning.note)
	elif changed:
		show_note("Uložené ladění: %s od výchozích. Tab otevře ladění." % Tuning.count(changed, "hodnota se liší",
				"hodnoty se liší", "hodnot se liší"))


func show_hint() -> void:
	var parts := PackedStringArray()
	for pair: Array in KEY_HINTS if controls == null or controls.device == Controls.KEYBOARD else PAD_HINTS:
		# Spaces that do not break keep a key and its meaning on one line.
		parts.append(("[color=#%s]%s[/color] %s" % [ACCENT.to_html(false), pair[0], pair[1]]).replace(" ", "\u00a0"))
	hint.text = "[center]%s[/center]" % "     ".join(parts)
	_hint_left = HINT_SECONDS


func show_note(text: String) -> void:
	note.text = text
	_note_left = NOTE_SECONDS


func show_loading() -> void:
	loading.visible = true


func hide_loading() -> void:
	loading.visible = false


func show_error(text: String) -> void:
	hide_loading()
	message.text = "Hra se zastavila.\n" + text
	message.visible = true


func toggle_panel() -> void:
	if panel == null:
		return
	panel.visible = not panel.visible
	# Between the panel and the gauges.
	hint.custom_minimum_size.x = 620 if panel.visible else 700
	hint.get_parent().offset_left = 135 if panel.visible else 0
	hint.get_parent().offset_right = hint.get_parent().offset_left
	note.offset_left = hint.get_parent().offset_left
	note.offset_right = note.offset_left
	var focus := get_viewport().gui_get_focus_owner()
	if not panel.visible and focus:
		focus.release_focus()


func toggle_graph() -> void:
	graph.get_parent().visible = not graph.get_parent().visible


func toggle_full_screen() -> void:
	var window := get_window()
	if window.mode == Window.MODE_FULLSCREEN:
		window.mode = _mode_before
	else:
		_mode_before = window.mode
		window.mode = Window.MODE_FULLSCREEN


# Before the controls on the screen, or a text field would take Tab for itself.
func _input(event: InputEvent) -> void:
	if event is InputEventJoypadButton and event.is_pressed() and event.button_index == JOY_BUTTON_START:
		_toggle_hint()
		return
	var key := event as InputEventKey
	if key == null or not key.pressed or key.echo or key.meta_pressed or key.ctrl_pressed or key.alt_pressed:
		return
	match key.physical_keycode:
		KEY_TAB: toggle_panel()
		KEY_F1: _toggle_hint()
		KEY_F2: toggle_graph()
		KEY_F11: toggle_full_screen()
		_: return
	get_viewport().set_input_as_handled()


func _process(delta: float) -> void:
	if loading.visible:
		return
	_hint_left = maxf(_hint_left - delta, 0)
	_note_left = maxf(_note_left - delta, 0)
	hint.get_parent().modulate.a = minf(_hint_left / FADE_SECONDS, 1)
	note.modulate.a = minf(_note_left / FADE_SECONDS, 1)


func _toggle_hint() -> void:
	if _hint_left > FADE_SECONDS:
		_hint_left = FADE_SECONDS
	else:
		show_hint()


func _update() -> void:
	var gear_number := host.get_gear()
	speed.text = "%.0f" % absf(host.get_speed_kmh())
	gear.text = "R" if gear_number < 0 else ("N" if gear_number == 0 else str(gear_number))
	rpm.text = "%d ot/min" % (roundi(host.get_rpm() / 10) * 10)
	rpm_bar.value = host.get_rpm() / _limit
	_fill.bg_color = WARNING if rpm_bar.value > 0.93 else ACCENT
	fps.text = "%d FPS" % Engine.get_frames_per_second()
	_light(low_range, controls.low_range)
	_light(diff_lock, controls.diff_lock)
	graph.add(host)


func _light(label: Label, on: bool) -> void:
	if label.has_meta("on") and label.get_meta("on") == on:
		return
	label.set_meta("on", on)
	var box := StyleBoxFlat.new()
	box.bg_color = ACCENT if on else Color(1, 1, 1, 0.07)
	box.set_corner_radius_all(4)
	box.set_content_margin_all(4)
	label.add_theme_stylebox_override("normal", box)
	label.add_theme_color_override("font_color", DARK if on else QUIET_INK)


func _fit() -> void:
	var window := get_window()
	var share := Vector2(window.size) / DESIGNED_FOR
	var factor := clampf(minf(share.x, share.y), 0.7, 4)
	if not is_equal_approx(factor, window.content_scale_factor):
		window.content_scale_factor = factor


func _build_gauges(page: Control) -> void:
	var box := PanelContainer.new()
	box.set_anchors_and_offsets_preset(Control.PRESET_BOTTOM_RIGHT, Control.PRESET_MODE_MINSIZE, MARGIN)
	box.grow_horizontal = Control.GROW_DIRECTION_BEGIN
	box.grow_vertical = Control.GROW_DIRECTION_BEGIN
	box.custom_minimum_size.x = 270
	box.mouse_filter = Control.MOUSE_FILTER_IGNORE
	page.add_child(box)
	var lines := VBoxContainer.new()
	lines.add_theme_constant_override("separation", 6)
	box.add_child(lines)

	var first := HBoxContainer.new()
	first.add_theme_constant_override("separation", 8)
	lines.add_child(first)
	_dress(gear, _number_font, 46, ACCENT)
	gear.custom_minimum_size.x = 40
	first.add_child(gear)
	_dress(speed, _number_font, 72, INK)
	speed.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	speed.horizontal_alignment = HORIZONTAL_ALIGNMENT_RIGHT
	speed.add_theme_constant_override("line_spacing", 0)
	first.add_child(speed)
	var unit := Label.new()
	unit.text = "km/h"
	unit.size_flags_vertical = Control.SIZE_SHRINK_END
	_dress(unit, _text_font, 17, QUIET_INK)
	first.add_child(unit)

	rpm_bar.max_value = 1
	rpm_bar.step = 0
	rpm_bar.show_percentage = false
	rpm_bar.custom_minimum_size.y = 8
	var track := StyleBoxFlat.new()
	track.bg_color = Color(1, 1, 1, 0.12)
	track.set_corner_radius_all(3)
	_fill.set_corner_radius_all(3)
	rpm_bar.add_theme_stylebox_override("background", track)
	rpm_bar.add_theme_stylebox_override("fill", _fill)
	lines.add_child(rpm_bar)
	_dress(rpm, _text_font, 15, QUIET_INK)
	rpm.horizontal_alignment = HORIZONTAL_ALIGNMENT_RIGHT
	lines.add_child(rpm)

	var levers := HBoxContainer.new()
	lines.add_child(levers)
	for pair: Array in [[low_range, "Redukce"], [diff_lock, "Uzávěrka"]]:
		var label: Label = pair[0]
		label.text = pair[1]
		label.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		label.horizontal_alignment = HORIZONTAL_ALIGNMENT_CENTER
		label.add_theme_font_size_override("font_size", 15)
		_light(label, false)
		levers.add_child(label)


func _build_graph(page: Control) -> void:
	_dress(fps, _text_font, 15, INK)
	fps.set_anchors_and_offsets_preset(Control.PRESET_TOP_RIGHT, Control.PRESET_MODE_MINSIZE, MARGIN)
	fps.grow_horizontal = Control.GROW_DIRECTION_BEGIN
	_outline(fps)
	page.add_child(fps)
	var box := PanelContainer.new()
	box.set_anchors_and_offsets_preset(Control.PRESET_TOP_RIGHT, Control.PRESET_MODE_MINSIZE, MARGIN)
	box.offset_top = MARGIN + 30
	box.grow_horizontal = Control.GROW_DIRECTION_BEGIN
	box.mouse_filter = Control.MOUSE_FILTER_IGNORE
	box.add_theme_stylebox_override("panel", _surface(0))
	box.visible = false
	graph.font = _text_font
	box.add_child(graph)
	page.add_child(box)


func _build_texts(page: Control) -> void:
	var box := PanelContainer.new()
	box.set_anchors_and_offsets_preset(Control.PRESET_CENTER_BOTTOM, Control.PRESET_MODE_MINSIZE, MARGIN)
	box.grow_horizontal = Control.GROW_DIRECTION_BOTH
	box.grow_vertical = Control.GROW_DIRECTION_BEGIN
	box.mouse_filter = Control.MOUSE_FILTER_IGNORE
	box.modulate.a = 0
	page.add_child(box)
	hint.bbcode_enabled = true
	hint.fit_content = true
	hint.scroll_active = false
	hint.custom_minimum_size.x = 700
	hint.mouse_filter = Control.MOUSE_FILTER_IGNORE
	hint.add_theme_font_size_override("normal_font_size", 16)
	box.add_child(hint)

	_dress(note, _text_font, 18, INK)
	_outline(note)
	note.set_anchors_and_offsets_preset(Control.PRESET_CENTER_TOP, Control.PRESET_MODE_MINSIZE, MARGIN)
	note.grow_horizontal = Control.GROW_DIRECTION_BOTH
	note.modulate.a = 0
	page.add_child(note)

	_dress(message, _text_font, 26, INK)
	_outline(message)
	message.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	message.horizontal_alignment = HORIZONTAL_ALIGNMENT_CENTER
	message.vertical_alignment = VERTICAL_ALIGNMENT_CENTER
	message.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	message.visible = false
	page.add_child(message)

	loading.color = DARK
	loading.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	loading.visible = false
	# Over everything, also over what is added later.
	loading.z_index = 1
	page.add_child(loading)
	var text := Label.new()
	text.text = "Načítání…"
	_dress(text, _text_font, 26, INK)
	text.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	text.horizontal_alignment = HORIZONTAL_ALIGNMENT_CENTER
	text.vertical_alignment = VERTICAL_ALIGNMENT_CENTER
	loading.add_child(text)


func _dress(label: Label, font: Font, font_size: int, color: Color) -> void:
	label.add_theme_font_override("font", font)
	label.add_theme_font_size_override("font_size", font_size)
	label.add_theme_color_override("font_color", color)


func _outline(label: Label) -> void:
	label.add_theme_color_override("font_outline_color", Color(0, 0, 0, 0.75))
	label.add_theme_constant_override("outline_size", 5)


func _surface(margin: int) -> StyleBoxFlat:
	var box := StyleBoxFlat.new()
	box.bg_color = SURFACE
	box.set_corner_radius_all(8)
	box.set_content_margin_all(margin)
	return box


func _make_theme() -> Theme:
	var theme := Theme.new()
	theme.default_font = _text_font
	theme.default_font_size = 16
	theme.set_stylebox("panel", "PanelContainer", _surface(14))
	theme.set_color("font_color", "Label", INK)
	theme.set_color("default_color", "RichTextLabel", INK)
	return theme
