# Keyboard or gamepad in, input of the core out. The device that was used last decides.
extends Node

signal device_changed

const KEYBOARD := -1
const HELD_KEYS := {
	KEY_Q: DtHost.BUTTON_LOW_RANGE,
	KEY_E: DtHost.BUTTON_DIFF_LOCK,
	KEY_C: DtHost.BUTTON_CAMERA,
	KEY_R: DtHost.BUTTON_RESET,
}
const DRIVE_KEYS: Array[Key] = [KEY_W, KEY_A, KEY_S, KEY_D, KEY_UP, KEY_LEFT, KEY_DOWN, KEY_RIGHT, KEY_SPACE]
# Named by position: on a DualSense A, B, X and Y are cross, circle, square and triangle.
const HELD_BUTTONS := {
	JOY_BUTTON_X: DtHost.BUTTON_LOW_RANGE,
	JOY_BUTTON_B: DtHost.BUTTON_DIFF_LOCK,
	JOY_BUTTON_LEFT_SHOULDER: DtHost.BUTTON_REVERSE,
	JOY_BUTTON_Y: DtHost.BUTTON_CAMERA,
	JOY_BUTTON_BACK: DtHost.BUTTON_RESET,
}
const STICK_DEAD_ZONE := 0.08
const STICK_CURVE := 1.6
const LOOK_DEAD_ZONE := 0.15
const TRIGGER_DEAD_ZONE := 0.04
# A worn stick that does not return to its centre must not take over from the keyboard.
const TAKE_OVER := 0.3
const RUMBLE_INTERVAL_MS := 50
const RUMBLE_SECONDS := 0.15

var device := KEYBOARD
var focused := true
# dt_frame does not tell the state of these two, so their presses are counted here the way the core counts them.
var low_range := false
var diff_lock := false

var _held := 0
var _tapped := 0  # pressed since the last send, so that a press shorter than a picture is not lost
var _rumbling := false
var _next_rumble := 0


func _ready() -> void:
	Input.joy_connection_changed.connect(func(id: int, connected: bool) -> void:
		if id == device and not connected:
			_use(KEYBOARD))


func _notification(what: int) -> void:
	if what == NOTIFICATION_APPLICATION_FOCUS_OUT:
		focused = false
		_stop_rumble()
	elif what == NOTIFICATION_APPLICATION_FOCUS_IN:
		focused = true


func _exit_tree() -> void:
	_stop_rumble()


func _input(event: InputEvent) -> void:
	if event is InputEventKey:
		var key := (event as InputEventKey).physical_keycode
		if event.is_pressed() and not is_typing() and (HELD_KEYS.has(key) or key in DRIVE_KEYS):
			_use(KEYBOARD)
			_tapped |= HELD_KEYS.get(key, 0)
	elif event is InputEventJoypadButton:
		if event.is_pressed():
			_use(event.device)
			_tapped |= HELD_BUTTONS.get((event as InputEventJoypadButton).button_index, 0)
	elif event is InputEventJoypadMotion:
		if absf((event as InputEventJoypadMotion).axis_value) > TAKE_OVER:
			_use(event.device)


func is_typing() -> bool:
	return get_viewport().gui_get_focus_owner() is LineEdit


func send(host: DtHost) -> void:
	var held := _tapped if focused else 0
	_tapped = 0
	if not focused:
		host.set_input(0, 0, 0, 0, Vector2.ZERO, 0, device == KEYBOARD)
	elif device == KEYBOARD:
		for key: Key in HELD_KEYS:
			if _key(key, key):
				held |= HELD_KEYS[key]
		host.set_input(_key(KEY_W, KEY_UP), _key(KEY_S, KEY_DOWN), _key(KEY_D, KEY_RIGHT) - _key(KEY_A, KEY_LEFT),
				_key(KEY_SPACE, KEY_SPACE), Vector2.ZERO, held, true)
	else:
		for button: JoyButton in HELD_BUTTONS:
			if Input.is_joy_button_pressed(device, button):
				held |= HELD_BUTTONS[button]
		var handbrake := Input.is_joy_button_pressed(device, JOY_BUTTON_RIGHT_SHOULDER) \
				or Input.is_joy_button_pressed(device, JOY_BUTTON_A)
		host.set_input(_axis(JOY_AXIS_TRIGGER_RIGHT, TRIGGER_DEAD_ZONE), _axis(JOY_AXIS_TRIGGER_LEFT, TRIGGER_DEAD_ZONE),
				_axis(JOY_AXIS_LEFT_X, STICK_DEAD_ZONE, STICK_CURVE), float(handbrake),
				Vector2(_axis(JOY_AXIS_RIGHT_X, LOOK_DEAD_ZONE), -_axis(JOY_AXIS_RIGHT_Y, LOOK_DEAD_ZONE)), held, false)
	var pressed := held & ~_held
	low_range = low_range != bool(pressed & DtHost.BUTTON_LOW_RANGE)
	diff_lock = diff_lock != bool(pressed & DtHost.BUTTON_DIFF_LOCK)
	_held = held


# x is the slow heavy motor, y the fast light one.
func vibrate(strength: Vector2) -> void:
	if device == KEYBOARD or not focused or strength.length() < 0.01:
		_stop_rumble()
		return
	var now := Time.get_ticks_msec()
	if now >= _next_rumble:
		_next_rumble = now + RUMBLE_INTERVAL_MS
		_rumbling = true
		Input.start_joy_vibration(device, strength.y, strength.x, RUMBLE_SECONDS)


static func shaped(value: float, dead_zone: float, curve := 1.0) -> float:
	return signf(value) * pow(clampf((absf(value) - dead_zone) / (1 - dead_zone), 0, 1), curve)


func _axis(axis: JoyAxis, dead_zone: float, curve := 1.0) -> float:
	return shaped(Input.get_joy_axis(device, axis), dead_zone, curve)


func _key(one: Key, other: Key) -> float:
	return float(not is_typing() and (Input.is_physical_key_pressed(one) or Input.is_physical_key_pressed(other)))


func _use(id: int) -> void:
	if id == device:
		return
	_stop_rumble()
	device = id
	device_changed.emit()


func _stop_rumble() -> void:
	if _rumbling:
		_rumbling = false
		Input.stop_joy_vibration(device)
