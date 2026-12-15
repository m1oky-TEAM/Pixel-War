class_name IconLibrary
extends RefCounted
## Central loader for minimalist 24x24 SVG vector icons, JetBrains Mono font, and Russian UI localization helpers.

static var _icon_cache: Dictionary = {}
static var _mono_font: Font = null
static var _mono_bold: Font = null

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
	"mbt": "Основной боевой танк (ОБТ)",
	"fighter": "Многоцелевой истребитель",
	"attack_heli": "Ударный вертолёт",
	"mlrs": "РСЗО",
	"ifv": "БМП / БТР",
	"uav": "Ударный БПЛА",
	"submarine": "Подводная лодка (АПЛ)",
	"carrier": "Авианосец",
}


static func get_icon(icon_name: String) -> Texture2D:
	if _icon_cache.has(icon_name):
		return _icon_cache[icon_name]
	var path := "res://assets/icons/%s.svg" % icon_name
	if ResourceLoader.exists(path):
		var tex := load(path) as Texture2D
		_icon_cache[icon_name] = tex
		return tex
	if FileAccess.file_exists(path):
		var f := FileAccess.open(path, FileAccess.READ)
		if f != null:
			var img := Image.new()
			if img.load_svg_from_buffer(f.get_buffer(f.get_length()), 1.0) == OK:
				var itex := ImageTexture.create_from_image(img)
				_icon_cache[icon_name] = itex
				return itex
	return null


static func get_mono_font(bold: bool = false) -> Font:
	if bold:
		if _mono_bold == null:
			var p := "res://assets/fonts/JetBrainsMono-SemiBold.ttf"
			if ResourceLoader.exists(p):
				_mono_bold = load(p) as Font
			elif FileAccess.file_exists(p):
				var ff := FontFile.new()
				ff.load_dynamic_font(p)
				_mono_bold = ff
		return _mono_bold if _mono_bold != null else ThemeDB.fallback_font
	if _mono_font == null:
		var p := "res://assets/fonts/JetBrainsMono-Regular.ttf"
		if ResourceLoader.exists(p):
			_mono_font = load(p) as Font
		elif FileAccess.file_exists(p):
			var ff := FontFile.new()
			ff.load_dynamic_font(p)
			_mono_font = ff
	return _mono_font if _mono_font != null else ThemeDB.fallback_font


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
	if val >= 1000000000:
		return "%.2f млрд" % (float(val) / 1000000000.0)
	if val >= 1000000:
		return "%.1f млн" % (float(val) / 1000000.0)
	if val >= 1000:
		return "%.0f тыс." % (float(val) / 1000.0)
	return str(val)
