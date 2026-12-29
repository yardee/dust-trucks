# godot --headless --path hosts/godot/project --script res://tests/test_quit.gd -- --settings=<file>
# Leaves the game while the audio thread is held up, as a long buffer or a busy machine does. Only that thread lets go
# of a stopped sound, and what it still holds when Godot ends is leaked.
extends SceneTree

const HELD_UP_MS := 300

var playback: WeakRef
var audio := Thread.new()


func _initialize() -> void:
	var main: Node3D = (load("res://scenes/main.tscn") as PackedScene).instantiate()
	root.add_child(main)
	await create_timer(0.5).timeout
	playback = weakref(main.sound.get_stream_playback())
	audio.start(_hold_up)
	OS.delay_msec(20)
	if OS.get_cmdline_user_args().has("--close"):
		root.propagate_notification(Node.NOTIFICATION_WM_CLOSE_REQUEST)
		root.close_requested.emit()
		return
	var event := InputEventKey.new()
	event.physical_keycode = KEY_ESCAPE
	event.pressed = true
	Input.parse_input_event(event)


# Runs before the scene goes away.
func _finalize() -> void:
	var released := playback != null and playback.get_ref() == null
	print("test_quit: %s" % ("all passed" if released else "the sound is still there at the end"))
	if not released:
		quit(1)
	audio.wait_to_finish()


func _hold_up() -> void:
	AudioServer.lock()
	OS.delay_msec(HELD_UP_MS)
	AudioServer.unlock()
