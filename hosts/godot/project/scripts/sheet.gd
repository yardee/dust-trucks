# godot --headless --path hosts/godot/project --script res://scripts/sheet.gd -- <png> <x,y,w,h> <zoom> <name>=<picture>...
# Cuts the same place out of several pictures and puts the crops side by side, each under its name.
extends SceneTree

const GAP := 8
const HEAD := 40
const TEXT := 24


func _initialize() -> void:
	var arguments := OS.get_cmdline_user_args()
	if arguments.size() < 4:
		_fail("too few arguments, see sheet.gd")
		return
	var numbers := arguments[1].split_floats(",")
	if numbers.size() != 4:
		_fail("%s is not x,y,w,h" % arguments[1])
		return
	var area := Rect2i(int(numbers[0]), int(numbers[1]), int(numbers[2]), int(numbers[3]))
	var pictures: Array[Image] = []
	var names := PackedStringArray()
	for argument in arguments.slice(3):
		var parts := argument.split("=", true, 1)
		var path := parts[-1]
		var picture := Image.load_from_file(path)
		if picture == null or not Rect2i(Vector2i.ZERO, picture.get_size()).encloses(area):
			_fail("%s has no place %s" % [path, area])
			return
		pictures.append(picture)
		names.append(parts[0])
	var result := build(pictures, names, area, maxi(arguments[2].to_int(), 1)).save_png(arguments[0])
	if result != OK:
		_fail("cannot write " + arguments[0])
		return
	quit()


static func build(pictures: Array[Image], names: PackedStringArray, area: Rect2i, zoom: int) -> Image:
	var size := area.size * zoom
	var sheet := Image.create((size.x + GAP) * pictures.size() - GAP, HEAD + size.y, false, Image.FORMAT_RGB8)
	sheet.fill(Color.WHITE)
	for i in pictures.size():
		var crop := pictures[i].get_region(area)
		crop.convert(Image.FORMAT_RGB8)
		# Without smoothing, so that what is judged is what was drawn.
		crop.resize(size.x, size.y, Image.INTERPOLATE_NEAREST)
		var left := i * (size.x + GAP)
		sheet.blit_rect(crop, Rect2i(Vector2i.ZERO, size), Vector2i(left, HEAD))
		_write(sheet, names[i], Vector2i(left + 4, HEAD - 12), left + size.x)
	return sheet


# The engine draws text only into a window, so the glyphs are taken from the pictures of the font.
static func _write(sheet: Image, text: String, at: Vector2i, right: int) -> void:
	var server := TextServerManager.get_primary_interface()
	var line := server.create_shaped_text()
	server.shaped_text_add_string(line, text, ThemeDB.fallback_font.get_rids(), TEXT)
	server.shaped_text_shape(line)
	var x := float(at.x)
	for glyph in server.shaped_text_get_glyphs(line):
		var font: RID = glyph["font_rid"]
		var size := Vector2i(glyph["font_size"], 0)
		var index: int = glyph["index"]
		server.font_render_glyph(font, size, index)
		var page := server.font_get_glyph_texture_idx(font, size, index)
		if page >= 0:
			var letter := server.font_get_texture_image(font, size, page).get_region(Rect2i(server.font_get_glyph_uv_rect(font, size, index)))
			var place := Vector2i((Vector2(x, at.y) + server.font_get_glyph_offset(font, size, index)).round())
			for px in letter.get_width():
				for py in letter.get_height():
					var to := place + Vector2i(px, py)
					if to.x < right and to.y >= 0 and to.y < HEAD:
						sheet.set_pixelv(to, sheet.get_pixelv(to).lerp(Color.BLACK, letter.get_pixel(px, py).a))
		x += glyph["advance"]
	server.free_rid(line)


func _fail(message: String) -> void:
	printerr(message)
	quit(1)
