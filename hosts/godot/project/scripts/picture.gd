# How the scene is turned into a picture: the upscaler, the scale and the smoothing of edges.
#
# The engine takes another upscaler when the wanted one does not work, and tells it at most once and at times not at
# all. complaint() therefore knows both what it said and what it really drew with.
extends RefCounted

const UPSCALERS := {
	"off": Viewport.SCALING_3D_MODE_BILINEAR,
	"mfx_temporal": Viewport.SCALING_3D_MODE_METALFX_TEMPORAL,
	"mfx_spatial": Viewport.SCALING_3D_MODE_METALFX_SPATIAL,
	"fsr2": Viewport.SCALING_3D_MODE_FSR2,
}
const SMOOTHINGS := {
	"none": Viewport.SCREEN_SPACE_AA_DISABLED,
	"smaa": Viewport.SCREEN_SPACE_AA_SMAA,
}
const SMALLEST := 0.33
# With an upscaler and without --scale.
const USUAL := 0.67
# RenderingServer has no name for it in scripts.
const NO_SCALING := 255

static var _lock := Mutex.new()
static var _listener: Listener
static var _said := ""
static var _used := ""
static var _mode := "off"
static var _scale := 1.0
static var _smoothing := "none"


# The engine calls it from any thread.
class Listener extends Logger:
	var _tell: Callable

	func _init(tell: Callable) -> void:
		_tell = tell

	func _log_error(_function: String, _file: String, _line: int, code: String, rationale: String, _editor_notify: bool,
			_error_type: int, _backtraces: Array[ScriptBacktrace]) -> void:
		var text := rationale if rationale else code
		if text.contains("scaling"):
			_tell.call(text)


class Witness extends CompositorEffect:
	var _tell: Callable

	func _init(tell: Callable) -> void:
		_tell = tell
		effect_callback_type = EFFECT_CALLBACK_TYPE_PRE_OPAQUE

	func _render_callback(_type: int, data: RenderData) -> void:
		var buffers := data.get_render_scene_buffers() as RenderSceneBuffersRD
		if buffers:
			_tell.call(buffers.get_scaling_3d_mode(), buffers.get_internal_size(), buffers.get_target_size(), buffers.get_screen_space_aa())


# Empty, or why --upscale, --scale, --aa or --vsync cannot be followed.
static func refusal(options: Dictionary) -> String:
	for choice: Array in [["upscale", UPSCALERS.keys()], ["aa", SMOOTHINGS.keys()], ["vsync", ["on", "off"]]]:
		if options.has(choice[0]) and not options[choice[0]] in choice[1]:
			return "unknown --%s=%s, there are %s" % [choice[0], options[choice[0]], ", ".join(choice[1])]
	if options.has("scale"):
		var text: String = options["scale"]
		if not text.is_valid_float() or text.to_float() < SMALLEST or text.to_float() > 1:
			return "--scale=%s is not between %s and 1" % [text, SMALLEST]
	return ""


# Returns what was asked for, or the refusal, after which nothing has changed.
static func apply(viewport: Viewport, options: Dictionary) -> String:
	var refused := refusal(options)
	if refused:
		return refused
	if _listener == null:
		_listener = Listener.new(_complain)
		OS.add_logger(_listener)
	_lock.lock()
	_said = ""
	_used = ""
	_mode = options.get("upscale", "off")
	_scale = float(options.get("scale", 1.0 if _mode == "off" else USUAL))
	_smoothing = options.get("aa", "none")
	_lock.unlock()
	viewport.scaling_3d_mode = UPSCALERS[_mode]
	viewport.scaling_3d_scale = _scale
	viewport.screen_space_aa = SMOOTHINGS[_smoothing]
	if options.has("vsync"):
		DisplayServer.window_set_vsync_mode(DisplayServer.VSYNC_ENABLED if options["vsync"] == "on" else DisplayServer.VSYNC_DISABLED)
	return _asked()


# Empty, or what the engine does instead of what was asked for.
static func complaint() -> String:
	_lock.lock()
	var said := _said
	_lock.unlock()
	return said


# What the engine drew the last watched picture with, empty before the first one.
static func used() -> String:
	_lock.lock()
	var known := _used
	_lock.unlock()
	return known


# Lets the pictures of this camera tell what they are drawn with, until unwatch().
static func watch(camera: Camera3D) -> void:
	camera.compositor = Compositor.new()
	camera.compositor.compositor_effects = [Witness.new(note_use)]


static func unwatch(camera: Camera3D) -> void:
	camera.compositor = null


static func note_use(mode: int, drawn: Vector2i, shown: Vector2i, smoothing: int) -> void:
	var known := {NO_SCALING: "off", Viewport.SCALING_3D_MODE_FSR: "fsr1"}
	for upscaler: String in UPSCALERS:
		known[UPSCALERS[upscaler]] = upscaler
	var smoothed: Variant = SMOOTHINGS.find_key(smoothing)
	var use := "%s, %dx%d to %dx%d, smoothing %s" % [known.get(mode, "mode %d" % mode), drawn.x, drawn.y, shown.x, shown.y,
			smoothed if smoothed else str(smoothing)]
	_lock.lock()
	_used = use
	var off := (Vector2(drawn) - Vector2(shown) * _scale).abs()
	var differs: bool = known.get(mode, "") != _mode or smoothed != _smoothing or maxf(off.x, off.y) > 1
	var asked := _asked()
	_lock.unlock()
	if differs:
		_complain("asked for %s, but the engine draws with %s" % [asked, use])


# Before the game ends, because the engine would keep the listener longer than the scripts live.
static func release() -> void:
	if _listener:
		OS.remove_logger(_listener)
		_listener = null


# The angle in rad that one drawn pixel covers in the middle of the picture. `height` is that of the window and `scale`
# the share of it that is drawn before the picture is enlarged.
static func pixel_angle(fov_deg: float, height: int, scale: float) -> float:
	return 2.0 * tan(deg_to_rad(fov_deg) / 2.0) / (height * scale)


static func _asked() -> String:
	return "upscaler %s, scale %s, smoothing %s" % [_mode, _scale, _smoothing]


static func _complain(text: String) -> void:
	_lock.lock()
	if _said.is_empty():
		_said = text
	_lock.unlock()
