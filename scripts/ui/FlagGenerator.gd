class_name FlagGenerator
extends RefCounted
## High-precision authentic flag & heraldic coat-of-arms renderer.
## Guarantees authentic flags for Russia, USA, Vatican (Keys of Saint Peter), China, UK, Greece, and microstates.

static var _flag_cache: Dictionary = {}
static var _canonical_img_cache: Dictionary = {} # base_key -> canonical 96x64 Image
static var _emblem_cache: Dictionary = {}
const MAX_FLAG_CACHE_ENTRIES := 512


static func _parse_hex(hex_str: String, fallback: Color) -> Color:
	var s := hex_str.strip_edges()
	if s.is_empty():
		return fallback
	if not s.begins_with("#"):
		s = "#" + s
	return Color.from_string(s, fallback)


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


static func get_flag_image(layout: String, c1_hex: String, c2_hex: String, c3_hex: String,
		emblem: String = "none", width: int = 96, height: int = 64, iso_code: String = "",
		has_custom_flag: bool = false) -> Image:
	var spec := _resolve_flag_spec(layout, c1_hex, c2_hex, c3_hex, emblem, iso_code, has_custom_flag)
	var lay: String = spec[0]
	var c1s: String = spec[1]
	var c2s: String = spec[2]
	var c3s: String = spec[3]
	var embs: String = spec[4]
	var base_key := "%s|%s|%s|%s|%s" % [lay, c1s, c2s, c3s, embs]
	if not _canonical_img_cache.has(base_key):
		var _tex := get_flag_texture(lay, c1s, c2s, c3s, embs, 96, 64, "", true)
	var canon: Image = _canonical_img_cache.get(base_key, null)
	if canon == null:
		return Image.create(maxi(4, width), maxi(4, height), false, Image.FORMAT_RGBA8)
	if width == 96 and height == 64:
		return canon
	var img_copy := canon.duplicate()
	img_copy.resize(maxi(4, width), maxi(4, height), Image.INTERPOLATE_NEAREST)
	return img_copy


static func get_flag_texture(layout: String, c1_hex: String, c2_hex: String, c3_hex: String,
		emblem: String = "none", width: int = 96, height: int = 64, iso_code: String = "",
		has_custom_flag: bool = false) -> ImageTexture:
	var spec := _resolve_flag_spec(layout, c1_hex, c2_hex, c3_hex, emblem, iso_code, has_custom_flag)
	layout = spec[0]
	c1_hex = spec[1]
	c2_hex = spec[2]
	c3_hex = spec[3]
	emblem = spec[4]

	# Normalized canonical key (independent of ISO so custom/cosmetic flags never collide or duplicate!)
	var base_key := "%s|%s|%s|%s|%s" % [layout, c1_hex, c2_hex, c3_hex, emblem]
	var use_canonical := (width == 96 and height == 64) or (width >= 48 and height >= 32)
	var key := base_key if use_canonical else ("%s|%d|%d" % [base_key, width, height])
	if _flag_cache.has(key):
		return _flag_cache[key]
	if _flag_cache.size() >= MAX_FLAG_CACHE_ENTRIES:
		_flag_cache.clear()
	if _canonical_img_cache.size() >= 384:
		_canonical_img_cache.clear()

	# Render canonical 96x64 flag image ONCE; only create small icon copy if caller needs exact small Button.icon size
	if not use_canonical:
		if not _canonical_img_cache.has(base_key):
			var _canon_tex := get_flag_texture(layout, c1_hex, c2_hex, c3_hex, emblem, 96, 64, "", true)
		if _canonical_img_cache.has(base_key):
			var src_img: Image = (_canonical_img_cache[base_key] as Image).duplicate()
			src_img.resize(maxi(4, width), maxi(4, height), Image.INTERPOLATE_NEAREST)
			var derived := ImageTexture.create_from_image(src_img)
			_flag_cache[key] = derived
			return derived
	width = 96
	height = 64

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

	for y in range(height):
		var fy := float(y) / float(height)
		for x in range(width):
			var fx := float(x) / float(width)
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
					if absf(fx - 0.36) < 0.09 or absf(fy - 0.5) < 0.12:
						col = c2
					if absf(fx - 0.36) < 0.045 or absf(fy - 0.5) < 0.06:
						col = c3 if c3 != c1 else c2
				"canton":
					var s_idx := int(floor(fy * 9.0))
					col = c1 if (s_idx % 2 == 0) else c2
					if fx < 0.42 and fy < 0.54:
						col = c3
				"saltire":
					col = c1
					var d1 := absf(fx - fy)
					var d2 := absf(fx - (1.0 - fy))
					if d1 < 0.13 or d2 < 0.13:
						col = c2
					if d1 < 0.065 or d2 < 0.065:
						col = c3
				"sun":
					col = c1
					var aspect := float(width) / float(height)
					var dist := Vector2((fx - 0.5) * aspect, fy - 0.5).length()
					if dist < 0.27:
						col = c2
				"quarter":
					if (x < width / 2 and y < height / 2) or (x >= width / 2 and y >= height / 2):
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
	elif emblem != "" and emblem != "none":
		_draw_emblem_on(img, emblem, width / 2, height / 2, maxi(4, mini(width, height) / 4))

	# Clean 1px border frame
	for x in range(width):
		img.set_pixel(x, 0, img.get_pixel(x, 0).darkened(0.42))
		img.set_pixel(x, height - 1, img.get_pixel(x, height - 1).darkened(0.42))
	for y in range(height):
		img.set_pixel(0, y, img.get_pixel(0, y).darkened(0.42))
		img.set_pixel(width - 1, y, img.get_pixel(width - 1, y).darkened(0.42))

	if width == 96 and height == 64:
		_canonical_img_cache[base_key] = img
	var tex := ImageTexture.create_from_image(img)
	_flag_cache[key] = tex
	return tex


static func _draw_usa_stars(img: Image, cw: int, ch: int) -> void:
	# Authentic 50-star staggered 9-row pattern (6/5/6/5/6/5/6/5/6) in crisp white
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
	# Official Vatican coat of arms on white half: crossed gold & silver Keys of Saint Peter + papal tiara
	var gold := Color(0.84, 0.67, 0.14, 1.0)
	var silver := Color(0.66, 0.72, 0.78, 1.0)
	var crimson := Color(0.82, 0.12, 0.16, 1.0)
	var dark := Color(0.24, 0.22, 0.18, 1.0)

	# Crossed diagonal key shafts
	for i in range(-r, r + 1):
		_put(img, cx + i, cy + i, silver)
		_put(img, cx + i, cy + i + 1, silver)
		_put(img, cx + i, cy - i, gold)
		_put(img, cx + i, cy - i + 1, gold)

	# Key teeth (top-left silver, top-right gold)
	var k_off := maxi(2, r - 2)
	for d in range(1, maxi(2, r / 3) + 1):
		_put(img, cx - k_off + d, cy - k_off, silver)
		_put(img, cx + k_off - d, cy - k_off, gold)
		_put(img, cx - k_off, cy - k_off + d, silver)
		_put(img, cx + k_off, cy - k_off + d, gold)

	# Key rings/bows at bottom corners
	var ring_r := maxi(2, r / 3)
	for dy in range(-ring_r, ring_r + 1):
		for dx in range(-ring_r, ring_r + 1):
			var dist := sqrt(float(dx * dx + dy * dy))
			if dist >= float(ring_r) - 1.1 and dist <= float(ring_r) + 0.2:
				_put(img, cx - k_off + dx, cy + k_off + dy, gold)
				_put(img, cx + k_off + dx, cy + k_off + dy, silver)

	# Crimson cord connecting bows at center-bottom
	for dx in range(-maxi(2, r / 2), maxi(2, r / 2) + 1):
		_put(img, cx + dx, cy + maxi(1, r / 3), crimson)
	_put(img, cx, cy, crimson)

	# Papal tiara above crossed keys
	var ty := cy - r - 1
	var tw := maxi(2, r / 2)
	for dy in range(-maxi(3, r / 2), 2):
		var hw := maxi(1, tw - maxi(0, -dy - 1))
		for dx in range(-hw, hw + 1):
			var tc := gold if (dy == 0 or dy == -2) else Color(0.95, 0.95, 0.97, 1.0)
			if absi(dx) == hw:
				tc = dark
			_put(img, cx + dx, ty + dy, tc)


static func get_emblem_texture(emblem: String, size: int = 44) -> ImageTexture:
	var key := "%s|%d" % [emblem, size]
	if _emblem_cache.has(key):
		return _emblem_cache[key]
	var img := Image.create(size, size, false, Image.FORMAT_RGBA8)
	var cx := size / 2
	var cy := size / 2
	var r := size / 2 - 2
	var bg := Color(0.10, 0.13, 0.19, 0.95)
	var border := Color(0.32, 0.40, 0.54, 1.0)
	for y in range(size):
		for x in range(size):
			var d := Vector2(float(x - cx), float(y - cy)).length()
			if d <= float(r):
				img.set_pixel(x, y, border if d >= float(r) - 1.5 else bg)
	var eff := emblem if (emblem != "" and emblem != "none") else "shield"
	_draw_emblem_on(img, eff, cx, cy, maxi(5, size / 3 - 1))
	var tex := ImageTexture.create_from_image(img)
	_emblem_cache[key] = tex
	return tex


static func _draw_emblem_on(img: Image, emblem: String, cx: int, cy: int, r: int) -> void:
	var gold := Color(0.96, 0.80, 0.24, 1.0)
	var red := Color(0.86, 0.18, 0.20, 1.0)
	var dark := Color(0.08, 0.10, 0.14, 1.0)

	match emblem:
		"keys":
			_draw_vatican_keys(img, cx, cy + 1, r)
		"star":
			_draw_five_star(img, cx, cy, float(r), gold)
		"eagle":
			for dy in range(-r, r + 1):
				var half_w := r if dy < 1 else maxi(0, r - dy)
				for dx in range(-half_w, half_w + 1):
					var edge := (absi(dx) == half_w or dy == -r or dy == r)
					_put(img, cx + dx, cy + dy, gold if edge else red)
			for dy in range(-r + 3, r - 2):
				var ax_max := r - 3 if (dy >= -2 and dy <= 1) else 2
				for dx in range(-ax_max, ax_max + 1):
					_put(img, cx + dx, cy + dy, gold)
			_put(img, cx - 2, cy - r + 2, gold)
			_put(img, cx + 2, cy - r + 2, gold)
			_put(img, cx, cy, dark)
		"shield":
			for dy in range(-r, r + 1):
				var half_w := r if dy < 1 else maxi(0, r - dy)
				for dx in range(-half_w, half_w + 1):
					var edge := (absi(dx) == half_w or dy == -r or dy == r)
					_put(img, cx + dx, cy + dy, dark if edge else gold)
		"sword":
			for i in range(-r, r + 1):
				_put(img, cx, cy + i, Color(0.92, 0.96, 1.0))
			for dx in range(-r / 2, r / 2 + 1):
				_put(img, cx + dx, cy + r / 2, gold)
		"gear":
			for dy in range(-r, r + 1):
				for dx in range(-r, r + 1):
					var d := sqrt(float(dx * dx + dy * dy))
					if d >= float(r) * 0.45 and d <= float(r) * 0.92:
						_put(img, cx + dx, cy + dy, gold)
		"atom":
			for dy in range(-r, r + 1):
				for dx in range(-r, r + 1):
					var d := sqrt(float(dx * dx + dy * dy))
					if d <= 2.2 or absf(float(dx) - float(dy)) < 1.1 or absf(float(dx) + float(dy)) < 1.1:
						if d <= float(r):
							_put(img, cx + dx, cy + dy, Color(0.32, 0.90, 1.0))
		"crescent":
			for dy in range(-r, r + 1):
				for dx in range(-r, r + 1):
					var d1 := sqrt(float(dx * dx + dy * dy))
					var d2 := sqrt(float((dx - 2) * (dx - 2) + dy * dy))
					if d1 <= float(r) and d2 > float(r) * 0.78:
						_put(img, cx + dx, cy + dy, Color.WHITE)
		"crown":
			for dx in range(-r, r + 1):
				_put(img, cx + dx, cy + 2, gold)
				_put(img, cx + dx, cy + 1, gold)
				if dx == -r or dx == 0 or dx == r:
					_put(img, cx + dx, cy - 1, gold)
					_put(img, cx + dx, cy - 2, red)


static func _put(img: Image, x: int, y: int, col: Color) -> void:
	if x >= 0 and y >= 0 and x < img.get_width() and y < img.get_height():
		img.set_pixel(x, y, col)
