extends CanvasLayer

var host: DtHost


func watch(source: DtHost) -> void:
	host = source
	host.frame_updated.connect(_update)


func show_error(message: String) -> void:
	$Message.text = message
	$Message.visible = true


func _update() -> void:
	var gear := host.get_gear()
	var gear_name := "R" if gear < 0 else ("N" if gear == 0 else str(gear))
	$Text.text = "%3.0f km/h   %s   %4.0f rpm   %d FPS" % [host.get_speed_kmh(), gear_name, host.get_rpm(),
			Engine.get_frames_per_second()]
