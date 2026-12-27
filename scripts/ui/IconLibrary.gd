class_name IconLibrary
extends RefCounted
## Central loader for monochrome 24x24 SVG vector icons (HiDPI DPITexture),
## three-tier MSDF typography (Tektur display, IBM Plex Sans UI, JetBrains Mono tabular numbers),
## pixel-art map sprites, and Russian UI localization helpers.

static var _icon_cache: Dictionary = {}
static var _sprite_cache: Dictionary = {}
static var _mono_font: Font = null
static var _mono_bold: Font = null
static var _ui_fonts: Dictionary = {}
static var _display_font: Font = null
static var _display_bold: Font = null

const GOV_RU := {
	"democracy": "Демократия",
	"authoritarian": "Авторитаризм",
	"communism": "Коммунизм",
	"monarchy": "Монархия",
	"technocracy": "Технократия",
	"theocracy": "Теократия",
}

const AI_RU := {
	"expansionist": "Экспансия",
	"defender": "Оборона",
	"tech_rusher": "Техно-рывок",
	"bloc_builder": "Создание блоков",
	"friendly_ally": "Друг-союзник",
}

const UNIT_BASE_RU := {
	"infantry": "Пехотная дивизия",
	"motorized": "Моторизованная пехота",
	"artillery": "Ствольная артиллерия (САУ)",
	"mlrs": "РСЗО",
	"ifv": "Механизированная БМП / БТР",
	"light_tank": "Лёгкая танковая дивизия",
	"medium_tank": "Средняя танковая дивизия",
	"mbt": "Основной боевой танк (ОБТ)",
	"attack_heli": "Ударный вертолёт",
	"transport_heli": "Транспортно-десантный вертолёт",
	"uav": "Ударно-разведывательный БПЛА",
	"fighter": "Многоцелевой истребитель",
	"bomber": "Стратегический бомбардировщик",
	"transport_ship": "Десантный корабль (БДК)",
	"trade_ship": "Торговое судно (конвой)",
	"submarine": "Подводная лодка (АПЛ)",
	"destroyer": "Эсминец УРО",
	"cruiser": "Ракетный крейсер",
	"carrier": "Авианосец",
}


static func get_icon(icon_name: String) -> Texture2D:
	if _icon_cache.has(icon_name):
		return _icon_cache[icon_name]
	var path := "res://assets/icons/%s.svg" % icon_name
	# Prefer DPITexture (Godot 4.5+) so monochrome SVGs rasterize cleanly at exact HiDPI / 125%-200% scale
	if ClassDB.class_exists("DPITexture") and FileAccess.file_exists(path):
		var svg_str := FileAccess.get_file_as_string(path)
		if not svg_str.is_empty():
			var dpi_tex = ClassDB.instantiate("DPITexture")
			if dpi_tex != null and dpi_tex.has_method("set_source"):
				dpi_tex.call("set_source", svg_str)
				if dpi_tex is Texture2D and (dpi_tex as Texture2D).get_width() > 0:
					_icon_cache[icon_name] = dpi_tex
					return dpi_tex
	# Fallback: crisp 2x SVG rasterization or imported resource
	if FileAccess.file_exists(path):
		var f := FileAccess.open(path, FileAccess.READ)
		if f != null:
			var img := Image.new()
			if img.load_svg_from_buffer(f.get_buffer(f.get_length()), 2.0) == OK and img.get_width() > 0:
				var itex := ImageTexture.create_from_image(img)
				_icon_cache[icon_name] = itex
				return itex
	if ResourceLoader.exists(path):
		var tex := load(path) as Texture2D
		if tex != null and tex.get_width() > 0:
			_icon_cache[icon_name] = tex
			return tex
	if OS.is_debug_build():
		push_warning("[IconLibrary] SVG icon not found or invalid: " + path)
	return null


static func get_sprite(sprite_name: String) -> Texture2D:
	if _sprite_cache.has(sprite_name):
		return _sprite_cache[sprite_name]
	var path := "res://assets/sprites/%s.png" % sprite_name
	if FileAccess.file_exists(path):
		var f := FileAccess.open(path, FileAccess.READ)
		if f != null:
			var img := Image.new()
			if img.load_png_from_buffer(f.get_buffer(f.get_length())) == OK:
				var itex := ImageTexture.create_from_image(img)
				_sprite_cache[sprite_name] = itex
				return itex
	if ResourceLoader.exists(path):
		var tex := load(path) as Texture2D
		_sprite_cache[sprite_name] = tex
		return tex
	return null


static func _load_msdf_font(path: String) -> Font:
	var ff := FontFile.new()
	if FileAccess.file_exists(path):
		var err := ff.load_dynamic_font(path)
		if err == OK:
			ff.multichannel_signed_distance_field = true
			ff.msdf_pixel_range = 14
			ff.msdf_size = 48
			ff.antialiasing = TextServer.FONT_ANTIALIASING_GRAY
			ff.subpixel_positioning = TextServer.SUBPIXEL_POSITIONING_AUTO
			ff.generate_mipmaps = false
			return ff
	if ResourceLoader.exists(path):
		var res := load(path)
		if res is FontFile:
			var rf := res as FontFile
			rf.multichannel_signed_distance_field = true
			rf.msdf_pixel_range = 14
			rf.msdf_size = 48
			rf.antialiasing = TextServer.FONT_ANTIALIASING_GRAY
			rf.subpixel_positioning = TextServer.SUBPIXEL_POSITIONING_AUTO
			return rf
		if res is Font:
			return res as Font
	return ThemeDB.fallback_font


static func get_ui_font(weight: String = "regular") -> Font:
	var key := weight.to_lower()
	if _ui_fonts.has(key):
		return _ui_fonts[key]
	var path := "res://assets/fonts/IBMPlexSans-Regular.ttf"
	match key:
		"medium":
			path = "res://assets/fonts/IBMPlexSans-Medium.ttf"
		"semibold":
			path = "res://assets/fonts/IBMPlexSans-SemiBold.ttf"
		"bold":
			path = "res://assets/fonts/IBMPlexSans-Bold.ttf"
		_:
			key = "regular"
	var f := _load_msdf_font(path)
	if f == ThemeDB.fallback_font:
		f = get_mono_font(key == "bold" or key == "semibold")
	_ui_fonts[key] = f
	return f


static func get_display_font(bold: bool = true) -> Font:
	if bold and _display_bold != null:
		return _display_bold
	if not bold and _display_font != null:
		return _display_font
	var base := _load_msdf_font("res://assets/fonts/Tektur-Variable.ttf")
	if base != ThemeDB.fallback_font:
		var fv := FontVariation.new()
		fv.base_font = base
		var ts := TextServerManager.get_primary_interface()
		if ts != null:
			var wght_tag: int = ts.name_to_tag("wght")
			var wdth_tag: int = ts.name_to_tag("wdth")
			fv.variation_opentype = {
				wght_tag: (700 if bold else 600),
				wdth_tag: 100
			}
		if bold:
			_display_bold = fv
		else:
			_display_font = fv
		return fv
	var fallback := get_ui_font("bold" if bold else "semibold")
	if bold:
		_display_bold = fallback
	else:
		_display_font = fallback
	return fallback


static func get_mono_font(bold: bool = false) -> Font:
	if bold:
		if _mono_bold == null:
			_mono_bold = _load_msdf_font("res://assets/fonts/JetBrainsMono-SemiBold.ttf")
		return _mono_bold
	if _mono_font == null:
		_mono_font = _load_msdf_font("res://assets/fonts/JetBrainsMono-Regular.ttf")
	return _mono_font


static func gov_to_ru(gov_key: String) -> String:
	return str(GOV_RU.get(gov_key, gov_key))


static func ai_to_ru(ai_key: String) -> String:
	return str(AI_RU.get(ai_key, ai_key))


static func unit_base_to_ru(base_key: String) -> String:
	return str(UNIT_BASE_RU.get(base_key, base_key))


static func format_int(val: int) -> String:
	var neg := val < 0
	var s := str(absi(val))
	var out := ""
	var cnt := 0
	for i in range(s.length() - 1, -1, -1):
		out = s[i] + out
		cnt += 1
		if cnt == 3 and i > 0:
			out = " " + out
			cnt = 0
	return ("-" + out) if neg else out


static func format_pop_short(val: int) -> String:
	var neg := val < 0
	var a := absi(val)
	var prefix := "-" if neg else ""
	if a >= 1000000000:
		return "%s%.2f млрд" % [prefix, float(a) / 1000000000.0]
	if a >= 1000000:
		return "%s%.1f млн" % [prefix, float(a) / 1000000.0]
	if a >= 1000:
		return "%s%.0f тыс." % [prefix, float(a) / 1000.0]
	return str(val)
