# Speed and sinkage over the last seconds, one above the other on the same time axis.
extends Control

const SECONDS := 20.0
const INTERVAL := 0.05
const TICKS_PER_SECOND := 240.0
const LINE := Color("f2a33a")
const INK := Color("f3efe6")
const QUIET_INK := Color("b9b2a4")
const GRID := Color(1, 1, 1, 0.14)

var times := PackedFloat32Array()    # s of the simulation
var speed := PackedFloat32Array()    # km/h
var sinkage := PackedFloat32Array()  # cm, of the wheel that is deepest
var font: Font


func _init() -> void:
	custom_minimum_size = Vector2(440, 250)
	mouse_filter = MOUSE_FILTER_IGNORE


func add(host: DtHost) -> void:
	var now := host.get_tick() / TICKS_PER_SECOND
	if not times.is_empty():
		if now < times[-1]:
			times.clear()
			speed.clear()
			sinkage.clear()
		elif now < times[-1] + INTERVAL:
			return
	var deepest := 0.0
	for i in 4:
		deepest = maxf(deepest, host.get_wheel_state(i)["sinkage"])
	times.append(now)
	speed.append(host.get_speed_kmh())
	sinkage.append(deepest * 100)
	while times[0] < now - SECONDS:
		times.remove_at(0)
		speed.remove_at(0)
		sinkage.remove_at(0)
	if is_visible_in_tree():
		queue_redraw()


func _draw() -> void:
	_plot(Rect2(16, 38, size.x - 66, 66), speed, "Rychlost", "km/h", [20, 50, 100, 150, 200])
	_plot(Rect2(16, 148, size.x - 66, 66), sinkage, "Zaboření nejhlubšího kola", "cm", [5, 10, 20, 40, 80])
	draw_string(font, Vector2(16, size.y - 14), "před %d s" % SECONDS, HORIZONTAL_ALIGNMENT_LEFT, -1, 13, QUIET_INK)
	draw_string(font, Vector2(16, size.y - 14), "teď", HORIZONTAL_ALIGNMENT_RIGHT, size.x - 66, 13, QUIET_INK)


func _plot(area: Rect2, values: PackedFloat32Array, title: String, unit: String, tops: Array[float]) -> void:
	var highest := 0.0
	for value in values:
		highest = maxf(highest, value)
	var top := tops[-1]
	for candidate in tops:
		if highest <= candidate:
			top = candidate
			break
	draw_string(font, area.position - Vector2(0, 10), title, HORIZONTAL_ALIGNMENT_LEFT, -1, 14, QUIET_INK)
	if not values.is_empty():
		draw_string(font, area.position - Vector2(0, 10), "%.0f %s" % [values[-1], unit], HORIZONTAL_ALIGNMENT_RIGHT,
				area.size.x, 15, INK)
	for share: float in [0.0, 1.0]:
		var y := area.end.y - share * area.size.y
		draw_line(Vector2(area.position.x, y), Vector2(area.end.x, y), GRID, 1)
		draw_string(font, Vector2(area.end.x + 8, y + 5), "%.0f" % (share * top), HORIZONTAL_ALIGNMENT_LEFT, -1, 13, QUIET_INK)
	if values.size() < 2:
		return
	var points := PackedVector2Array()
	for i in values.size():
		var age := (times[-1] - times[i]) / SECONDS
		points.append(Vector2(area.end.x - age * area.size.x, area.end.y - minf(values[i] / top, 1) * area.size.y))
	draw_polyline(points, LINE, 2, true)
