# Prints how long pictures took after `--measure` seconds of the running game, without the first second.
extends Node

const WARM_UP := 1.0

var elapsed := 0.0
var last_picture := 0
var frame_start := 0
var frames := PackedFloat32Array()
var cpu := PackedFloat32Array()
var gpu := PackedFloat32Array()


func _ready() -> void:
	RenderingServer.viewport_set_measure_render_time(get_viewport().get_viewport_rid(), true)
	process_priority = 1000
	get_tree().process_frame.connect(func() -> void: frame_start = Time.get_ticks_usec())


func _process(_delta: float) -> void:
	# The delta of Godot is smoothed and hides missed pictures.
	var between := (frame_start - last_picture) / 1000.0
	last_picture = frame_start
	elapsed += between / 1000 if elapsed > 0 else 0.001
	if elapsed < WARM_UP:
		return
	var viewport := get_viewport().get_viewport_rid()
	frames.append(between)
	cpu.append((Time.get_ticks_usec() - frame_start) / 1000.0 + RenderingServer.get_frame_setup_time_cpu()
			+ RenderingServer.viewport_get_measured_render_time_cpu(viewport))
	gpu.append(RenderingServer.viewport_get_measured_render_time_gpu(viewport))
	if elapsed < WARM_UP + float(get_parent().options["measure"]):
		return
	print("%d pictures of %s, %.0f per second" % [frames.size(), get_window().size,
			frames.size() / (elapsed - WARM_UP)])
	_print("time between pictures", frames)
	_print("CPU of the main thread", cpu)
	_print("GPU", gpu)
	print("%d ground tiles, %d triangles, %d draw calls" % [get_parent().terrain.get_drawn_tiles(),
			Performance.get_monitor(Performance.RENDER_TOTAL_PRIMITIVES_IN_FRAME),
			Performance.get_monitor(Performance.RENDER_TOTAL_DRAW_CALLS_IN_FRAME)])
	set_process(false)
	get_parent().leave()


func _print(what: String, values: PackedFloat32Array) -> void:
	values.sort()
	print("%s: median %.2f ms, 99th percentile %.2f ms, longest %.2f ms" % [what, values[values.size() / 2],
			values[int(values.size() * 0.99)], values[-1]])
