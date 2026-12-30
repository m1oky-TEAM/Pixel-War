class_name FlagGenerator
extends RefCounted
## High-precision authentic flag & geometric heraldic coat-of-arms renderer.
## Supports 17+ customizable flag patterns, 24 crisp res:// SVG heraldic emblems with
## independent tint color, contrast outline, scale & position, plus authentic ISO flags.

static var _flag_cache: Dictionary = {}
static var _canonical_img_cache: Dictionary = {} # base_key -> canonical Image (96x64 or requested hi-res)
static var _emblem_cache: Dictionary = {}
static var _emblem_img_cache: Dictionary = {}
static var _svg_raw_cache: Dictionary = {}
const MAX_FLAG_CACHE_ENTRIES := 640
const MAX_CANON_CACHE_ENTRIES := 480
const MAX_EMBLEM_CACHE_ENTRIES := 320

const FLAG_LAYOUTS: Array = [
	{"id": "h_tri", "name": "Гориз. триколор"},
	{"id": "v_tri", "name": "Верт. триколор"},
	{"id": "bicolor", "name": "Гориз. биколор"},
	{"id": "v_bicolor", "name": "Верт. биколор"},
	{"id": "nordic", "name": "Скандинавский крест"},
	{"id": "cross", "name": "Прямой крест"},
	{"id": "saltire", "name": "Андреевский крест"},
	{"id": "diagonal", "name": "Диагональ"},
	{"id": "chevron", "name": "Клин / шеврон"},
	{"id": "stripes", "name": "Полосы (7)"},
	{"id": "canton", "name": "Кантон и полосы"},
	{"id": "border", "name": "Кайма / рамка"},
	{"id": "rays", "name": "Лучи солнца"},
	{"id": "diamond", "name": "Ромб в центре"},
	{"id": "sun", "name": "Круг в центре"},
	{"id": "spanish_fess", "name": "Широкая центр. полоса"},
	{"id": "quarter", "name": "Четвертной (шахматный)"},
	{"id": "union_jack", "name": "Союзный крест"},
	{"id": "usa", "name": "Звёзды и полосы"},
	{"id": "china", "name": "Звёздное полотно"},
	{"id": "vatican", "name": "Две половины + ключи"},
]

const EMBLEM_CATALOG: Array = [
	{"id": "none", "name": "Без герба"},
	{"id": "eagle", "name": "Двуглавый орёл"},
	{"id": "lion", "name": "Геральдический лев"},
	{"id": "shield", "name": "Щит"},
	{"id": "wreath", "name": "Лавровый венок"},
	{"id": "anchor", "name": "Якорь"},
	{"id": "star", "name": "Звезда"},
	{"id": "sun", "name": "Солнце"},
	{"id": "crown", "name": "Корона"},
	{"id": "sword", "name": "Меч"},
	{"id": "crossed_swords", "name": "Скрещенные клинки"},
	{"id": "gear", "name": "Шестерня"},
	{"id": "tower", "name": "Крепостная башня"},
	{"id": "falcon", "name": "Сокол"},
	{"id": "cross", "name": "Геральдический крест"},
	{"id": "crescent", "name": "Полумесяц"},
	{"id": "oak", "name": "Дубовая ветвь"},
	{"id": "globe", "name": "Глобус"},
	{"id": "keys", "name": "Скрещенные ключи"},
	{"id": "trident", "name": "Трезубец"},
	{"id": "scales", "name": "Весы правосудия"},
	{"id": "atom", "name": "Атом"},
	{"id": "compass", "name": "Роза ветров"},
	{"id": "fleur", "name": "Геральдическая лилия"},
	{"id": "wolf", "name": "Волк"},
]

const EMBLEM_PALETTE: Array = [
	["#FACC15", "Золото"],
	["#F1F5F9", "Серебро"],
	["#DC2626", "Червлень"],
	["#1D4ED8", "Лазурь"],
	["#111827", "Обсидиан"],
	["#15803D", "Изумруд"],
	["#D97706", "Медь"],
	["#7E22CE", "Пурпур"],
]

const EMBLEM_POSITIONS: Array = [
	{"name": "Центр", "x": 0.50, "y": 0.50},
	{"name": "У древка", "x": 0.27, "y": 0.50},
	{"name": "Кантон", "x": 0.22, "y": 0.28},
	{"name": "Справа", "x": 0.72, "y": 0.50},
]


static func get_layout_index(layout_id: String) -> int:
	for i in range(FLAG_LAYOUTS.size()):
		if str(FLAG_LAYOUTS[i]["id"]) == layout_id:
			return i
	return 0


static func get_emblem_index(emblem_id: String) -> int:
	for i in range(EMBLEM_CATALOG.size()):
		if str(EMBLEM_CATALOG[i]["id"]) == emblem_id:
			return i
	return 0


static func get_position_index(px: float, py: float) -> int:
	var best_i := 0
	var best_d := 1e9
	for i in range(EMBLEM_POSITIONS.size()):
		var dx := px - float(EMBLEM_POSITIONS[i]["x"])
		var dy := py - float(EMBLEM_POSITIONS[i]["y"])
		var d := dx * dx + dy * dy
		if d < best_d:
			best_d = d
			best_i = i
	return best_i


static func _parse_hex(hex_str: String, fallback: Color) -> Color:
	var s := hex_str.strip_edges()
	if s.is_empty():
		return fallback
	if not s.begins_with("#"):
		s = "#" + s
	return Color.from_string(s, fallback)


static func _norm_hex(hex_str: String, fallback_hex: String) -> String:
	var s := hex_str.strip_edges().to_upper()
	if s.is_empty():
		return fallback_hex
	if not s.begins_with("#"):
		s = "#" + s
	if s.length() < 7:
		return fallback_hex
	return s.substr(0, 7)


static func _resolve_flag_spec(layout: String, c1_hex: String, c2_hex: String, c3_hex: String,
		emblem: String, iso_code: String, has_custom_flag: bool) -> Array:
	var lay := layout.strip_edges()
	var c1 := c1_hex
	var c2 := c2_hex
	var c3 := c3_hex
	var emb := emblem
	# Authentic ISO defaults apply ONLY when the country has NOT customized its flag/cosmetics
	# AND still carries an empty or legacy metadata placeholder!
	if not has_custom_flag:
		if lay.is_empty():
			match iso_code:
				"RUS": lay = "h_tri"; c1 = "#FFFFFF"; c2 = "#0039A6"; c3 = "#D52B1E"; emb = "none"
				"USA": lay = "usa"; c1 = "#B22234"; c2 = "#FFFFFF"; c3 = "#3C3B6E"; emb = "none"
				"VAT": lay = "vatican"; c1 = "#FFE000"; c2 = "#FFFFFF"; c3 = "#D4AF37"; emb = "none"
				"CHN": lay = "china"; c1 = "#DE2910"; c2 = "#FFDE00"; c3 = "#DE2910"; emb = "none"
				"VNM": lay = "vietnam"; c1 = "#DA251D"; c2 = "#FFFF00"; c3 = "#DA251D"; emb = "none"
				"GBR": lay = "union_jack"; c1 = "#012169"; c2 = "#FFFFFF"; c3 = "#C8102E"; emb = "none"
				"GRC": lay = "greece"; c1 = "#0D5EAF"; c2 = "#FFFFFF"; c3 = "#0D5EAF"; emb = "none"
				_: lay = "h_tri"
		elif iso_code == "GRC" and lay == "usa" and c1.to_upper() == "#0D5EAF" and c2.to_upper() == "#FFFFFF":
			lay = "greece"
		elif iso_code == "VNM" and lay == "china" and c1.to_upper() == "#DA251D" and c2.to_upper() == "#FFFF00":
			lay = "vietnam"
	if lay.is_empty():
		lay = "h_tri"
	return [lay, c1, c2, c3, emb]


static func get_flag_image_from_dict(d: Dictionary, width: int = 96, height: int = 64,
		draw_frame: bool = true) -> Image:
	return get_flag_image(
		str(d.get("flag_layout", "h_tri")),
		str(d.get("flag_c1", "#FFFFFF")),
		str(d.get("flag_c2", "#0039A6")),
		str(d.get("flag_c3", "#D52B1E")),
		str(d.get("flag_emblem", d.get("emblem", "none"))),
		width, height,
		str(d.get("iso", "")),
		bool(d.get("has_custom_flag", not d.has("iso"))),
		str(d.get("flag_emblem_color", "#FACC15")),
		bool(d.get("flag_emblem_outline", true)),
		float(d.get("flag_emblem_scale", 1.0)),
		float(d.get("flag_emblem_pos_x", 0.5)),
		float(d.get("flag_emblem_pos_y", 0.5)),
		draw_frame
	)


static func get_flag_texture_from_dict(d: Dictionary, width: int = 96, height: int = 64,
		draw_frame: bool = true) -> ImageTexture:
	return get_flag_texture(
		str(d.get("flag_layout", "h_tri")),
		str(d.get("flag_c1", "#FFFFFF")),
		str(d.get("flag_c2", "#0039A6")),
		str(d.get("flag_c3", "#D52B1E")),
		str(d.get("flag_emblem", d.get("emblem", "none"))),
		width, height,
		str(d.get("iso", "")),
		bool(d.get("has_custom_flag", not d.has("iso"))),
		str(d.get("flag_emblem_color", "#FACC15")),
		bool(d.get("flag_emblem_outline", true)),
		float(d.get("flag_emblem_scale", 1.0)),
		float(d.get("flag_emblem_pos_x", 0.5)),
		float(d.get("flag_emblem_pos_y", 0.5)),
		draw_frame
	)


static func _make_spec_key(lay: String, c1s: String, c2s: String, c3s: String, embs: String,
		ec_hex: String, e_out: bool, e_sc: float, e_px: float, e_py: float,
		rw: int, rh: int, draw_frame: bool) -> String:
	return "%s|%s|%s|%s|%s|%s|%d|%d|%d|%d|%dx%d|%d" % [
		lay, c1s, c2s, c3s, embs, ec_hex,
		1 if e_out else 0,
		int(round(e_sc * 100.0)),
		int(round(e_px * 100.0)),
		int(round(e_py * 100.0)),
		rw, rh,
		1 if draw_frame else 0
	]


static func get_flag_image(layout: String, c1_hex: String, c2_hex: String, c3_hex: String,
		emblem: String = "none", width: int = 96, height: int = 64, iso_code: String = "",
		has_custom_flag: bool = false, emblem_color_hex: String = "#FACC15",
		emblem_outline: bool = true, emblem_scale: float = 1.0,
		emblem_pos_x: float = 0.5, emblem_pos_y: float = 0.5,
		draw_frame: bool = true) -> Image:
	var spec := _resolve_flag_spec(layout, c1_hex, c2_hex, c3_hex, emblem, iso_code, has_custom_flag)
	var lay: String = spec[0]
	var c1s: String = _norm_hex(spec[1], "#FFFFFF")
	var c2s: String = _norm_hex(spec[2], "#0039A6")
	var c3s: String = _norm_hex(spec[3], "#D52B1E")
	var embs: String = spec[4]
	var ec_s: String = _norm_hex(emblem_color_hex, "#FACC15")
	var esc := clampf(emblem_scale, 0.45, 1.85)
	var epx := clampf(emblem_pos_x, 0.12, 0.88)
	var epy := clampf(emblem_pos_y, 0.12, 0.88)

	var render_w := maxi(4, width)
	var render_h := maxi(4, height)
	# Use native canonical 96x64 for standard sizes, or crisp 192x128 for large animated previews
	var canon_w := 192 if (render_w >= 144 or render_h >= 96) else 96
	var canon_h := 128 if canon_w == 192 else 64
	var ckey := _make_spec_key(lay, c1s, c2s, c3s, embs, ec_s, emblem_outline, esc, epx, epy, canon_w, canon_h, draw_frame)
	if not _canonical_img_cache.has(ckey):
		if _canonical_img_cache.size() >= MAX_CANON_CACHE_ENTRIES:
			_canonical_img_cache.clear()
		_canonical_img_cache[ckey] = _render_flag_image(
			lay, c1s, c2s, c3s, embs, ec_s, emblem_outline, esc, epx, epy, canon_w, canon_h, draw_frame
		)
	var canon: Image = _canonical_img_cache[ckey]
	if render_w == canon_w and render_h == canon_h:
		return canon
	var img_copy := canon.duplicate()
	img_copy.resize(render_w, render_h, Image.INTERPOLATE_BILINEAR if render_w >= 36 else Image.INTERPOLATE_NEAREST)
	return img_copy


static func get_flag_texture(layout: String, c1_hex: String, c2_hex: String, c3_hex: String,
		emblem: String = "none", width: int = 96, height: int = 64, iso_code: String = "",
		has_custom_flag: bool = false, emblem_color_hex: String = "#FACC15",
		emblem_outline: bool = true, emblem_scale: float = 1.0,
		emblem_pos_x: float = 0.5, emblem_pos_y: float = 0.5,
		draw_frame: bool = true) -> ImageTexture:
	var spec := _resolve_flag_spec(layout, c1_hex, c2_hex, c3_hex, emblem, iso_code, has_custom_flag)
	var lay: String = spec[0]
	var c1s: String = _norm_hex(spec[1], "#FFFFFF")
	var c2s: String = _norm_hex(spec[2], "#0039A6")
	var c3s: String = _norm_hex(spec[3], "#D52B1E")
	var embs: String = spec[4]
	var ec_s: String = _norm_hex(emblem_color_hex, "#FACC15")
	var esc := clampf(emblem_scale, 0.45, 1.85)
	var epx := clampf(emblem_pos_x, 0.12, 0.88)
	var epy := clampf(emblem_pos_y, 0.12, 0.88)

	var req_w := maxi(4, width)
	var req_h := maxi(4, height)
	var use_w := 192 if (req_w >= 144 or req_h >= 96) else (96 if (req_w >= 48 and req_h >= 32) else req_w)
	var use_h := 128 if use_w == 192 else (64 if use_w == 96 else req_h)
	var key := _make_spec_key(lay, c1s, c2s, c3s, embs, ec_s, emblem_outline, esc, epx, epy, use_w, use_h, draw_frame)
	if _flag_cache.has(key):
		return _flag_cache[key]
	if _flag_cache.size() >= MAX_FLAG_CACHE_ENTRIES:
		_flag_cache.clear()

	var img := get_flag_image(
		lay, c1s, c2s, c3s, embs, use_w, use_h, "", true,
		ec_s, emblem_outline, esc, epx, epy, draw_frame
	)
	var tex := ImageTexture.create_from_image(img)
	_flag_cache[key] = tex
	return tex


static func _render_flag_image(layout: String, c1_hex: String, c2_hex: String, c3_hex: String,
		emblem: String, emblem_color_hex: String, emblem_outline: bool, emblem_scale: float,
		emblem_pos_x: float, emblem_pos_y: float, width: int, height: int, draw_frame: bool) -> Image:
	var img := Image.create(width, height, false, Image.FORMAT_RGBA8)
	var c1 := _parse_hex(c1_hex, Color.WHITE)
	var c2 := _parse_hex(c2_hex, Color(0.0, 0.224, 0.651))
	var c3 := _parse_hex(c3_hex, Color(0.835, 0.169, 0.118))

	var band1 := height / 3
	var band2 := (height * 2) / 3
	var vband1 := width / 3
	var vband2 := (width * 2) / 3
	var canton_w := int(round(float(width) * 0.42))
	var canton_h := int(round(float(height) * 7.0 / 13.0))
	var aspect := float(width) / float(maxi(1, height))

	for y in range(height):
		var fy := (float(y) + 0.5) / float(height)
		for x in range(width):
			var fx := (float(x) + 0.5) / float(width)
			var col := c1
			match layout:
				"h_tri":
					if y < band1:
						col = c1
					elif y < band2:
						col = c2
					else:
						col = c3
				"v_tri":
					if x < vband1:
						col = c1
					elif x < vband2:
						col = c2
					else:
						col = c3
				"bicolor":
					col = c1 if y < (height / 2) else c2
				"v_bicolor", "vatican":
					col = c1 if x < (width / 2) else c2
				"usa":
					var stripe_idx := int(floor(fy * 13.0))
					col = c1 if (stripe_idx % 2 == 0) else c2
					if x < canton_w and y < canton_h:
						col = c3
				"greece":
					var g_stripe := int(floor(fy * 9.0))
					col = c1 if (g_stripe % 2 == 0) else c2
					var gc_h := int(round(float(height) * 5.0 / 9.0))
					var gc_w := gc_h
					if x < gc_w and y < gc_h:
						var cx_g := gc_w / 2
						var cy_g := gc_h / 2
						var bar := maxi(1, gc_h / 5)
						if absi(x - cx_g) < bar or absi(y - cy_g) < bar:
							col = c2
						else:
							col = c1
				"china", "vietnam":
					col = c1
				"union_jack":
					col = c1
					var d1 := absf(fx - fy)
					var d2 := absf(fx - (1.0 - fy))
					var ax := absf(fx - 0.5)
					var ay := absf(fy - 0.5)
					if d1 < 0.12 or d2 < 0.12:
						col = c2
					if d1 < 0.055 or d2 < 0.055:
						col = c3
					if ax < 0.115 or ay < 0.165:
						col = c2
					if ax < 0.068 or ay < 0.10:
						col = c3
				"nordic":
					col = c1
					if absf(fx - 0.36) < 0.095 or absf(fy - 0.5) < 0.135:
						col = c2
					if absf(fx - 0.36) < 0.050 or absf(fy - 0.5) < 0.072:
						col = c3 if c3 != c1 else c2
				"cross":
					col = c1
					if absf(fx - 0.5) < 0.105 or absf(fy - 0.5) < 0.150:
						col = c2
					if absf(fx - 0.5) < 0.058 or absf(fy - 0.5) < 0.084:
						col = c3 if c3 != c1 else c2
				"canton":
					var s_idx := int(floor(fy * 9.0))
					col = c1 if (s_idx % 2 == 0) else c2
					if fx < 0.42 and fy < 0.54:
						col = c3
				"stripes":
					var st_idx := int(floor(fy * 7.0))
					col = c1 if (st_idx % 2 == 0) else c2
				"saltire":
					col = c1
					var d1 := absf(fx - fy)
					var d2 := absf(fx - (1.0 - fy))
					if d1 < 0.13 or d2 < 0.13:
						col = c2
					if d1 < 0.065 or d2 < 0.065:
						col = c3
				"diagonal":
					var diag := fx - (1.0 - fy)
					if absf(diag) < 0.145:
						col = c2
					elif diag < 0.0:
						col = c1
					else:
						col = c3
				"chevron":
					col = c1 if fy < 0.5 else c2
					var tri_x := (0.5 - absf(fy - 0.5)) * 0.92
					if fx < tri_x + 0.045:
						col = c2 if c3 == c2 else c3
					if fx < tri_x:
						col = c3
				"border":
					col = c2
					if fx < 0.11 or fx > 0.89 or fy < 0.16 or fy > 0.84:
						col = c1
					elif fx < 0.14 or fx > 0.86 or fy < 0.20 or fy > 0.80:
						col = c3
				"rays":
					var dx := (fx - 0.5) * aspect
					var dy := fy - 0.5
					var dist := sqrt(dx * dx + dy * dy)
					var ang := atan2(dy, dx) + PI
					var sector := int(floor(ang / (TAU / 16.0)))
					col = c1 if (sector % 2 == 0) else c2
					if dist < 0.22:
						col = c3
				"diamond":
					col = c1
					var md := absf(fx - 0.5) / 0.38 + absf(fy - 0.5) / 0.42
					if md < 1.0:
						col = c2
					if md < 0.52 and c3 != c2:
						col = c3
				"sun":
					col = c1
					var dist := Vector2((fx - 0.5) * aspect, fy - 0.5).length()
					if dist < 0.28:
						col = c2
				"spanish_fess":
					if fy < 0.25 or fy >= 0.75:
						col = c1
					else:
						col = c2
					if absf(fy - 0.25) < 0.018 or absf(fy - 0.75) < 0.018:
						if c3 != c1 and c3 != c2:
							col = c3
				"quarter":
					var top_left := (x < width / 2 and y < height / 2)
					var bot_right := (x >= width / 2 and y >= height / 2)
					if top_left or bot_right:
						col = c1
					else:
						col = c2
				_:
					col = c1
			img.set_pixel(x, y, col)

	# Post-pass crisp heraldic details for special flags
	if layout == "usa":
		_draw_usa_stars(img, canton_w, canton_h)
	elif layout == "vatican":
		_draw_vatican_keys(img, int(round(float(width) * 0.75)), height / 2, maxi(5, int(round(float(mini(width, height)) * 0.30))))
	elif layout == "china":
		var sr := maxi(3, int(round(float(height) * 0.14)))
		_draw_five_star(img, int(round(float(width) * 0.16)), int(round(float(height) * 0.27)), float(sr), c2)
		var small_r := maxf(1.6, float(sr) * 0.36)
		_draw_five_star(img, int(round(float(width) * 0.31)), int(round(float(height) * 0.12)), small_r, c2)
		_draw_five_star(img, int(round(float(width) * 0.36)), int(round(float(height) * 0.24)), small_r, c2)
		_draw_five_star(img, int(round(float(width) * 0.36)), int(round(float(height) * 0.39)), small_r, c2)
		_draw_five_star(img, int(round(float(width) * 0.31)), int(round(float(height) * 0.50)), small_r, c2)
	elif layout == "vietnam":
		_draw_five_star(img, width / 2, height / 2, maxf(4.0, float(height) * 0.27), c2)

	if emblem != "" and emblem != "none":
		var target_sz := clampi(int(round(float(mini(width, height)) * 0.60 * emblem_scale)), 10, mini(width, height) - 2)
		var ecx := int(round(float(width) * emblem_pos_x))
		var ecy := int(round(float(height) * emblem_pos_y))
		_blit_svg_emblem(img, emblem, ecx, ecy, target_sz, _parse_hex(emblem_color_hex, Color("#FACC15")), emblem_outline)

	if draw_frame:
		for x in range(width):
			img.set_pixel(x, 0, img.get_pixel(x, 0).darkened(0.42))
			img.set_pixel(x, height - 1, img.get_pixel(x, height - 1).darkened(0.42))
		for y in range(height):
			img.set_pixel(0, y, img.get_pixel(0, y).darkened(0.42))
			img.set_pixel(width - 1, y, img.get_pixel(width - 1, y).darkened(0.42))

	return img


static func _load_emblem_svg_raw(emblem_id: String) -> String:
	if _svg_raw_cache.has(emblem_id):
		return str(_svg_raw_cache[emblem_id])
	var path := "res://assets/emblems/%s.svg" % emblem_id
	var txt := ""
	if FileAccess.file_exists(path):
		txt = FileAccess.get_file_as_string(path)
	_svg_raw_cache[emblem_id] = txt
	return txt


static func _rasterize_emblem_image(emblem_id: String, target_px: int, tint: Color, outline: bool) -> Image:
	var sz := clampi(target_px, 10, 160)
	var col_hex := "#" + tint.to_html(false).to_upper()
	var key := "%s|%d|%s|%d" % [emblem_id, sz, col_hex, 1 if outline else 0]
	if _emblem_img_cache.has(key):
		return _emblem_img_cache[key]
	if _emblem_img_cache.size() >= MAX_EMBLEM_CACHE_ENTRIES:
		_emblem_img_cache.clear()

	var raw := _load_emblem_svg_raw(emblem_id)
	if raw.is_empty():
		return null

	var pad := 2 if (outline and sz >= 48) else (1 if outline else 0)
	var inner_sz := maxi(8, sz - pad * 2)
	var tinted_svg := raw.replace("#FFFFFF", col_hex).replace("#ffffff", col_hex)
	var svg_img := Image.new()
	var scale := float(inner_sz) / 64.0
	if svg_img.load_svg_from_string(tinted_svg, maxf(0.15, scale)) != OK or svg_img.get_width() <= 0:
		return null
	if svg_img.get_format() != Image.FORMAT_RGBA8:
		svg_img.convert(Image.FORMAT_RGBA8)
	if svg_img.get_width() != inner_sz or svg_img.get_height() != inner_sz:
		svg_img.resize(inner_sz, inner_sz, Image.INTERPOLATE_BILINEAR)

	var out_img := Image.create(sz, sz, false, Image.FORMAT_RGBA8)
	out_img.fill(Color(0.0, 0.0, 0.0, 0.0))

	if outline:
		var out_col := Color(0.055, 0.070, 0.102, 0.92) if tint.get_luminance() > 0.30 else Color(0.95, 0.97, 1.0, 0.90)
		var rad := pad
		for y in range(inner_sz):
			for x in range(inner_sz):
				var a := svg_img.get_pixel(x, y).a
				if a < 0.25:
					continue
				for dy in range(-rad, rad + 1):
					for dx in range(-rad, rad + 1):
						if dx == 0 and dy == 0:
							continue
						if rad > 1 and (dx * dx + dy * dy) > rad * rad + 1:
							continue
						var ox := x + pad + dx
						var oy := y + pad + dy
						if ox >= 0 and oy >= 0 and ox < sz and oy < sz:
							var prev := out_img.get_pixel(ox, oy)
							var na := maxf(prev.a, a * out_col.a)
							out_img.set_pixel(ox, oy, Color(out_col.r, out_col.g, out_col.b, na))

	out_img.blend_rect(svg_img, Rect2i(0, 0, inner_sz, inner_sz), Vector2i(pad, pad))
	_emblem_img_cache[key] = out_img
	return out_img


static func _blit_svg_emblem(dst: Image, emblem_id: String, cx: int, cy: int, target_px: int, tint: Color, outline: bool) -> void:
	var eimg := _rasterize_emblem_image(emblem_id, target_px, tint, outline)
	if eimg == null:
		_draw_emblem_fallback(dst, emblem_id, cx, cy, maxi(4, target_px / 3), tint)
		return
	var ew := eimg.get_width()
	var eh := eimg.get_height()
	var x0 := cx - ew / 2
	var y0 := cy - eh / 2
	dst.blend_rect(eimg, Rect2i(0, 0, ew, eh), Vector2i(x0, y0))


static func _draw_usa_stars(img: Image, cw: int, ch: int) -> void:
	var white := Color(0.98, 0.99, 1.0, 1.0)
	var rows := 9 if ch >= 28 else 5
	for r in range(rows):
		var is_even := (r % 2 == 0)
		var cols := (6 if is_even else 5) if cw >= 36 else (4 if is_even else 3)
		var py := int(round((float(r) + 0.85) * float(ch - 2) / float(rows + 0.7))) + 1
		for c in range(cols):
			var frac_x := (float(c) + (0.65 if is_even else 1.15)) / float(cols + (0.3 if is_even else 1.3))
			var px := int(round(frac_x * float(cw - 3))) + 1
			_put(img, px, py, white)
			if cw >= 52:
				_put(img, px + 1, py, white)
				_put(img, px, py + 1, white)


static func _draw_five_star(img: Image, cx: int, cy: int, rad: float, col: Color) -> void:
	var ir := int(ceil(rad))
	for dy in range(-ir, ir + 1):
		for dx in range(-ir, ir + 1):
			var dist := sqrt(float(dx * dx + dy * dy))
			if dist > rad:
				continue
			if rad <= 2.2:
				_put(img, cx + dx, cy + dy, col)
				continue
			var ang := atan2(float(dy), float(dx)) + PI * 0.5
			var sector := fmod(absf(ang), TAU / 5.0)
			var half_s := PI / 5.0
			var t := absf(sector - half_s) / half_s
			var max_r := lerpf(rad * 0.42, rad, t)
			if dist <= max_r:
				_put(img, cx + dx, cy + dy, col)


static func _draw_vatican_keys(img: Image, cx: int, cy: int, r: int) -> void:
	var gold := Color(0.84, 0.67, 0.14, 1.0)
	var silver := Color(0.66, 0.72, 0.78, 1.0)
	var crimson := Color(0.82, 0.12, 0.16, 1.0)
	var dark := Color(0.24, 0.22, 0.18, 1.0)

	for i in range(-r, r + 1):
		_put(img, cx + i, cy + i, silver)
		_put(img, cx + i, cy + i + 1, silver)
		_put(img, cx + i, cy - i, gold)
		_put(img, cx + i, cy - i + 1, gold)

	var k_off := maxi(2, r - 2)
	for d in range(1, maxi(2, r / 3) + 1):
		_put(img, cx - k_off + d, cy - k_off, silver)
		_put(img, cx + k_off - d, cy - k_off, gold)
		_put(img, cx - k_off, cy - k_off + d, silver)
		_put(img, cx + k_off, cy - k_off + d, gold)

	var ring_r := maxi(2, r / 3)
	for dy in range(-ring_r, ring_r + 1):
		for dx in range(-ring_r, ring_r + 1):
			var dist := sqrt(float(dx * dx + dy * dy))
			if dist >= float(ring_r) - 1.1 and dist <= float(ring_r) + 0.2:
				_put(img, cx - k_off + dx, cy + k_off + dy, gold)
				_put(img, cx + k_off + dx, cy + k_off + dy, silver)

	for dx in range(-maxi(2, r / 2), maxi(2, r / 2) + 1):
		_put(img, cx + dx, cy + maxi(1, r / 3), crimson)
	_put(img, cx, cy, crimson)

	var ty := cy - r - 1
	var tw := maxi(2, r / 2)
	for dy in range(-maxi(3, r / 2), 2):
		var hw := maxi(1, tw - maxi(0, -dy - 1))
		for dx in range(-hw, hw + 1):
			var tc := gold if (dy == 0 or dy == -2) else Color(0.95, 0.95, 0.97, 1.0)
			if absi(dx) == hw:
				tc = dark
			_put(img, cx + dx, ty + dy, tc)


static func get_emblem_texture(emblem: String, size: int = 44,
		emblem_color_hex: String = "#FACC15", emblem_outline: bool = true) -> ImageTexture:
	var eff := emblem if (emblem != "" and emblem != "none") else "shield"
	var ec_s := _norm_hex(emblem_color_hex, "#FACC15")
	var key := "%s|%d|%s|%d" % [eff, size, ec_s, 1 if emblem_outline else 0]
	if _emblem_cache.has(key):
		return _emblem_cache[key]
	if _emblem_cache.size() >= MAX_EMBLEM_CACHE_ENTRIES:
		_emblem_cache.clear()
	var img := Image.create(size, size, false, Image.FORMAT_RGBA8)
	img.fill(Color(0.0, 0.0, 0.0, 0.0))
	var cx := size / 2
	var cy := size / 2
	var r := size / 2 - 2
	var bg := Color(0.10, 0.13, 0.19, 0.96)
	var border := Color(0.42, 0.49, 0.58, 1.0)
	for y in range(size):
		for x in range(size):
			var d := Vector2(float(x - cx), float(y - cy)).length()
			if d <= float(r):
				img.set_pixel(x, y, border if d >= float(r) - 1.5 else bg)
	var tint := _parse_hex(ec_s, Color("#FACC15"))
	_blit_svg_emblem(img, eff, cx, cy, maxi(14, int(round(float(size) * 0.68))), tint, emblem_outline)
	var tex := ImageTexture.create_from_image(img)
	_emblem_cache[key] = tex
	return tex


static func _draw_emblem_fallback(img: Image, emblem: String, cx: int, cy: int, r: int, col: Color) -> void:
	if emblem == "keys":
		_draw_vatican_keys(img, cx, cy + 1, r)
	else:
		_draw_five_star(img, cx, cy, float(r), col)


static func _put(img: Image, x: int, y: int, col: Color) -> void:
	if x >= 0 and y >= 0 and x < img.get_width() and y < img.get_height():
		img.set_pixel(x, y, col)
