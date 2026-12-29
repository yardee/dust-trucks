# Prints how long pictures took after `--measure` seconds of the running game, without the first second, and writes one
# row per picture to `--csv`.
extends Node

const Picture := preload("res://scripts/picture.gd")
const WARM_UP := 1.0
const SLOWEST := 10
# Of a refresh. A picture that took longer was shown twice.
const MISSED := 1.5
const USUAL_REFRESH := 60.0

var elapsed := 0.0
var last_picture := 0
var frame_start := 0
var times := PackedFloat64Array()
var frames := PackedFloat32Array()
var cpu := PackedFloat32Array()
var gpu := PackedFloat32Array()  # known two or three pictures late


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
	times.append(get_parent().host.get_time())
	frames.append(between)
	cpu.append((Time.get_ticks_usec() - frame_start) / 1000.0 + RenderingServer.get_frame_setup_time_cpu()
			+ RenderingServer.viewport_get_measured_render_time_cpu(viewport))
	gpu.append(RenderingServer.viewport_get_measured_render_time_gpu(viewport))
	if elapsed < WARM_UP + float(get_parent().options["measure"]):
		return
	set_process(false)
	_report()
	var csv: String = get_parent().options.get("csv", "")
	if csv and not _write(csv):
		printerr("cannot write ", csv)
		get_parent().leave(1)
		return
	get_parent().leave()


# The times of the pictures that took longest, the longest first.
static func slowest(at: PackedFloat64Array, took: PackedFloat32Array, most: int) -> PackedFloat64Array:
	var order := range(took.size())
	order.sort_custom(func(a: int, b: int) -> bool: return took[a] > took[b])
	var found := PackedFloat64Array()
	for i: int in order.slice(0, most):
		found.append(at[i])
	return found


static func missed(between: PackedFloat32Array, refresh_hz: float) -> float:
	var count := 0
	for took in between:
		count += int(took > MISSED * 1000 / refresh_hz)
	return float(count) / maxi(between.size(), 1)


func _report() -> void:
	print("%d pictures of %s, %.0f per second" % [frames.size(), get_window().size,
			frames.size() / (elapsed - WARM_UP)])
	print("drawn with %s, vsync %s" % [Picture.used(),
			"off" if DisplayServer.window_get_vsync_mode() == DisplayServer.VSYNC_DISABLED else "on"])
	_print("time between pictures", frames)
	_print("CPU of the main thread", cpu)
	_print("GPU", gpu)
	var refresh := DisplayServer.screen_get_refresh_rate()
	if refresh <= 0:
		refresh = USUAL_REFRESH
	print("missed refreshes: %.2f %% at %.0f Hz" % [100 * missed(frames, refresh), refresh])
	print("slowest pictures of the GPU at %s s" % ", ".join(
			Array(slowest(times, gpu, SLOWEST)).map(func(at: float) -> String: return "%.2f" % at)))
	print("%d ground tiles, %d triangles, %d draw calls" % [get_parent().terrain.get_drawn_tiles(),
			Performance.get_monitor(Performance.RENDER_TOTAL_PRIMITIVES_IN_FRAME),
			Performance.get_monitor(Performance.RENDER_TOTAL_DRAW_CALLS_IN_FRAME)])


func _write(path: String) -> bool:
	var file := FileAccess.open(path, FileAccess.WRITE)
	if file == null:
		return false
	file.store_line("time_s,between_ms,cpu_ms,gpu_ms")
	for i in frames.size():
		file.store_line("%.4f,%.4f,%.4f,%.4f" % [times[i], frames[i], cpu[i], gpu[i]])
	return file.get_error() == OK


func _print(what: String, values: PackedFloat32Array) -> void:
	# The rows of the file have to stay in their order.
	var sorted := values.duplicate()
	sorted.sort()
	print("%s: median %.2f ms, 99th percentile %.2f ms, longest %.2f ms" % [what, sorted[sorted.size() / 2],
			sorted[int(sorted.size() * 0.99)], sorted[-1]])
