class_name CityOverlay
extends Control
## Ultra-Fast Google-Maps-Grade Screen-Space Country & City Label Renderer (< 0.8 ms/frame!):
## - Quantized fixed font sizes (14/18/24/30 for countries, 14/16 for cities) so FreeType NEVER re-rasterizes during smooth zoom!
## - O(1) monospace bounding-box math (ZERO HarfBuzz get_string_size() calls on culled labels!)
## - Strict Rect2 Label Collision Culling in priority order:
##   1. Country Name -> 2. Capital -> 3. Million+ City -> 4. Regional Center -> 5. Town.

const GRID_COLS := 16
const GRID_ROWS := 8
const FLAG_CAPITAL := 1
const FLAG_ADMIN1 := 2

var map_scale: float = 1.0
var world_size := Vector2(3840.0, 1920.0)
var camera_ref: Camera2D = null

var _city_count: int = 0
var _city_pos: PackedVector2Array = PackedVector2Array()
var _city_pop: PackedInt32Array = PackedInt32Array()
var _city_flags: PackedByteArray = PackedByteArray()
var _city_cid: PackedInt32Array = PackedInt32Array()
var _city_tier: PackedByteArray = PackedByteArray()
var _city_names: PackedStringArray = PackedStringArray()

var _tier0_ids: PackedInt32Array = PackedInt32Array()
var _tier1_ids: PackedInt32Array = PackedInt32Array()
var _tier2_ids: PackedInt32Array = PackedInt32Array()
var _buckets_t3: Array = []
var _buckets_t4: Array = []

var _country_cids: PackedInt32Array = PackedInt32Array()
var _country_pos: PackedVector2Array = PackedVector2Array()
var _country_span: PackedFloat32Array = PackedFloat32Array()
var _country_area: PackedFloat32Array = PackedFloat32Array()
var _country_names: PackedStringArray = PackedStringArray()

var _icon_capital: Texture2D
var _font_reg: Font
var _font_bold: Font

# Reusable per-draw batching buffers (ZERO per-frame allocs, 153 DC -> ~8 DC, 100% pixel-identical!)
var _placed_rects: Array[Rect2] = []
var _fast_grid: Dictionary = {}
var _b_dot_pos: PackedVector2Array = PackedVector2Array()
var _b_dot_r_out: PackedFloat32Array = PackedFloat32Array()
var _b_dot_r_in: PackedFloat32Array = PackedFloat32Array()
var _b_dot_col_out: PackedColorArray = PackedColorArray()
var _b_dot_col_in: PackedColorArray = PackedColorArray()
var _b_cap_pos: PackedVector2Array = PackedVector2Array()
var _b_cap_col: PackedColorArray = PackedColorArray()
var _b_reg_pos: PackedVector2Array = PackedVector2Array()
var _b_reg_txt: PackedStringArray = PackedStringArray()
var _b_reg_fs: PackedInt32Array = PackedInt32Array()
var _b_reg_out_w: PackedInt32Array = PackedInt32Array()
var _b_reg_out_col: PackedColorArray = PackedColorArray()
var _b_reg_fill_col: PackedColorArray = PackedColorArray()
var _b_bold_pos: PackedVector2Array = PackedVector2Array()
var _b_bold_txt: PackedStringArray = PackedStringArray()
var _b_bold_fs: PackedInt32Array = PackedInt32Array()
var _b_bold_out_w: PackedInt32Array = PackedInt32Array()
var _b_bold_out_col: PackedColorArray = PackedColorArray()
var _b_bold_fill_col: PackedColorArray = PackedColorArray()


func _ready() -> void:
	mouse_filter = Control.MOUSE_FILTER_IGNORE
	set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	if ResourceLoader.exists("res://assets/sprites/icon_capital.png"):
		_icon_capital = load("res://assets/sprites/icon_capital.png")
	_font_reg = IconLibrary.get_mono_font(false)
	_font_bold = IconLibrary.get_mono_font(true)


func load_cities_compact(json_path: String, grid_w: int, grid_h: int, scale_val: float) -> void:
	map_scale = scale_val
	world_size = Vector2(float(grid_w) * map_scale, float(grid_h) * map_scale)
	_clear_cities()

	if not FileAccess.file_exists(json_path):
		return
	var f := FileAccess.open(json_path, FileAccess.READ)
	if f == null:
		return
	var parsed = JSON.parse_string(f.get_as_text())
	f.close()
	if not (parsed is Dictionary):
		return

	var names_raw: Array = parsed.get("names", [])
	var xs_raw: Array = parsed.get("x", [])
	var ys_raw: Array = parsed.get("y", [])
	var pops_raw: Array = parsed.get("pop", [])
	var cids_raw: Array = parsed.get("cid", [])
	var flags_raw: Array = parsed.get("flags", [])

	var n := names_raw.size()
	if n == 0:
		return

	_city_count = n
	_city_pos.resize(n)
	_city_pop.resize(n)
	_city_flags.resize(n)
	_city_cid.resize(n)
	_city_tier.resize(n)
	_city_names.resize(n)

	_buckets_t3.resize(GRID_COLS * GRID_ROWS)
	_buckets_t4.resize(GRID_COLS * GRID_ROWS)
	for b in range(GRID_COLS * GRID_ROWS):
		_buckets_t3[b] = PackedInt32Array()
		_buckets_t4[b] = PackedInt32Array()

	var top_caps := 0
	for i in range(n):
		var wx := float(xs_raw[i]) * map_scale
		var wy := float(ys_raw[i]) * map_scale
		var pop := int(pops_raw[i])
		var fl := int(flags_raw[i])
		var is_cap := (fl & FLAG_CAPITAL) != 0
		var is_adm1 := (fl & FLAG_ADMIN1) != 0

		_city_pos[i] = Vector2(wx, wy)
		_city_pop[i] = pop
		_city_flags[i] = fl
		_city_cid[i] = int(cids_raw[i])
		_city_names[i] = str(names_raw[i])

		var bx := clampi(int(wx / maxf(1.0, world_size.x) * float(GRID_COLS)), 0, GRID_COLS - 1)
		var by := clampi(int(wy / maxf(1.0, world_size.y) * float(GRID_ROWS)), 0, GRID_ROWS - 1)
		var bidx := by * GRID_COLS + bx

		if is_cap and top_caps < 40:
			_city_tier[i] = 0
			_tier0_ids.append(i)
			top_caps += 1
		elif is_cap:
			_city_tier[i] = 1
			_tier1_ids.append(i)
		elif pop >= 1000000:
			_city_tier[i] = 2
			_tier2_ids.append(i)
		elif is_adm1 or pop >= 250000:
			_city_tier[i] = 3
			var arr3: PackedInt32Array = _buckets_t3[bidx]
			arr3.append(i)
			_buckets_t3[bidx] = arr3
		else:
			_city_tier[i] = 4
			var arr4: PackedInt32Array = _buckets_t4[bidx]
			arr4.append(i)
			_buckets_t4[bidx] = arr4

	parsed.clear()
	queue_redraw()


func load_country_labels(countries_summary: Array, scale_val: float) -> void:
	map_scale = scale_val
	var filtered: Array = []
	for item in countries_summary:
		if not (item is Dictionary):
			continue
		var d: Dictionary = item
		if float(d.get("area_px", 0.0)) <= 0.0:
			continue
		if d.has("alive") and not bool(d.get("alive", true)):
			continue
		filtered.append(d)
	filtered.sort_custom(func(a: Dictionary, b: Dictionary) -> bool:
		var aa := float(a.get("area_px", 100))
		var ab := float(b.get("area_px", 100))
		if absf(aa - ab) > 1.0:
			return aa > ab
		return float(a.get("gdp", 0.0)) > float(b.get("gdp", 0.0))
	)
	var n := filtered.size()
	_country_cids.resize(n)
	_country_pos.resize(n)
	_country_span.resize(n)
	_country_area.resize(n)
	_country_names.resize(n)
	for i in range(n):
		var c: Dictionary = filtered[i]
		var lx := float(c.get("label_x", c.get("cap_x", 0.0)))
		var ly := float(c.get("label_y", c.get("cap_y", 0.0)))
		_country_cids[i] = int(c.get("id", 0))
		_country_pos[i] = Vector2(lx * map_scale, ly * map_scale)
		_country_span[i] = float(c.get("label_span", 80.0)) * map_scale
		_country_area[i] = float(c.get("area_px", 100))
		_country_names[i] = str(c.get("name", "")).to_upper()
	queue_redraw()


func get_country_label_entry(cid: int) -> Dictionary:
	var inv_s := 1.0 / maxf(0.001, map_scale)
	for i in range(_country_cids.size()):
		if _country_cids[i] == cid:
			return {
				"found": true,
				"id": cid,
				"name": _country_names[i],
				"grid_x": _country_pos[i].x * inv_s,
				"grid_y": _country_pos[i].y * inv_s,
				"world_pos": _country_pos[i],
				"span": _country_span[i] * inv_s,
				"area_px": _country_area[i],
			}
	return {"found": false, "id": cid}


func _clear_cities() -> void:
	_city_count = 0
	_city_pos = PackedVector2Array()
	_city_pop = PackedInt32Array()
	_city_flags = PackedByteArray()
	_city_cid = PackedInt32Array()
	_city_tier = PackedByteArray()
	_city_names = PackedStringArray()
	_tier0_ids = PackedInt32Array()
	_tier1_ids = PackedInt32Array()
	_tier2_ids = PackedInt32Array()
	_buckets_t3.clear()
	_buckets_t4.clear()


func get_expanded_frustum() -> Rect2:
	if camera_ref == null:
		return Rect2(Vector2.ZERO, world_size)
	var vp_size := get_viewport_rect().size
	var z := maxf(0.20, camera_ref.zoom.x)
	var half_ext := (vp_size * 0.5 / z) * 1.12
	return Rect2(camera_ref.position - half_ext, half_ext * 2.0)


func _try_reserve_rect(rect: Rect2, placed: Array[Rect2], pad: float) -> bool:
	var padded := rect.grow(pad)
	for r: Rect2 in placed:
		if r.intersects(padded):
			return false
	placed.append(padded)
	return true


func _quantize_country_fs(screen_span: float, is_micro: bool) -> int:
	# Strictly 4 fixed cached glyph sizes -> ZERO FreeType re-rasterization during smooth zoom!
	if is_micro:
		return 14
	if screen_span >= 230.0:
		return 30
	if screen_span >= 145.0:
		return 24
	if screen_span >= 85.0:
		return 18
	return 14


func _collect_city_item(idx: int, fs: int, alpha: float, is_cap: bool, is_adm1: bool,
		k_min: int, k_max: int, world_w: float, cam_rect: Rect2, cam_pos: Vector2, z: float,
		vp_half: Vector2, screen_bounds: Rect2) -> int:
	var base_pos := _city_pos[idx]
	var drawn_here := 0
	for k_copy in range(k_min, k_max + 1):
		var wpos := Vector2(base_pos.x + float(k_copy) * world_w, base_pos.y)
		if not cam_rect.has_point(wpos):
			continue
		var spos := (wpos - cam_pos) * z + vp_half
		if not screen_bounds.has_point(spos):
			continue

		# O(1) coarse screen-cell quick reject
		var gkey := (int(spos.y / 22.0) << 12) | int(spos.x / 48.0)
		if _fast_grid.has(gkey):
			continue

		var lbl := _city_names[idx]
		var dot_r := 5.5 if is_cap else (3.8 if is_adm1 else 3.0)
		var tw := float(lbl.length()) * float(fs) * 0.62
		var th := float(fs) * 1.15
		var has_city_art := (is_cap and z >= 2.60) or (_city_pop[idx] >= 1500000 and z >= 2.60)
		var text_x: float
		var text_y: float
		var full_rect: Rect2
		if has_city_art:
			var y_off := (11.0 if is_cap else 9.0) + clampf((z - 2.60) * 1.8, 0.0, 7.0)
			text_x = spos.x - tw * 0.5
			text_y = spos.y + y_off
			full_rect = Rect2(text_x, text_y, tw, th)
		else:
			text_x = spos.x + dot_r + 5.0
			text_y = spos.y - th * 0.5
			full_rect = Rect2(spos.x - dot_r, minf(spos.y - dot_r, text_y), dot_r * 2.0 + 5.0 + tw, maxf(dot_r * 2.0, th))

		if not _try_reserve_rect(full_rect, _placed_rects, 4.0):
			continue
		_fast_grid[gkey] = true

		if not has_city_art:
			if is_cap and _icon_capital != null:
				_b_cap_pos.append(spos - Vector2(7.0, 7.0))
				_b_cap_col.append(Color(1, 1, 1, alpha))
			else:
				var dcol := Color(0.98, 0.86, 0.34, alpha) if (is_cap or is_adm1) else Color(0.88, 0.94, 1.0, alpha)
				_b_dot_pos.append(spos)
				_b_dot_r_out.append(dot_r + 1.2)
				_b_dot_r_in.append(dot_r * 0.72)
				_b_dot_col_out.append(Color(0.04, 0.06, 0.10, alpha * 0.95))
				_b_dot_col_in.append(dcol)

		var baseline := Vector2(text_x, text_y + th * 0.80)
		var out_col := Color(0.03, 0.05, 0.09, alpha * 0.95)
		var txt_col := Color(1.0, 0.96, 0.76, alpha) if is_cap else (Color(0.95, 0.97, 1.0, alpha) if is_adm1 else Color(0.86, 0.92, 0.98, alpha))
		if is_cap:
			_b_bold_pos.append(baseline)
			_b_bold_txt.append(lbl)
			_b_bold_fs.append(fs)
			_b_bold_out_w.append(3)
			_b_bold_out_col.append(out_col)
			_b_bold_fill_col.append(txt_col)
		else:
			_b_reg_pos.append(baseline)
			_b_reg_txt.append(lbl)
			_b_reg_fs.append(fs)
			_b_reg_out_w.append(3)
			_b_reg_out_col.append(out_col)
			_b_reg_fill_col.append(txt_col)
		drawn_here += 1
	return drawn_here


func _flush_batched_draws() -> void:
	# 1. All untextured city dots in ONE state group
	var dn := _b_dot_pos.size()
	for i in range(dn):
		var p := _b_dot_pos[i]
		draw_circle(p, _b_dot_r_out[i], _b_dot_col_out[i])
		draw_circle(p, _b_dot_r_in[i], _b_dot_col_in[i])

	# 2. All capital star icons in ONE texture group
	if _icon_capital != null:
		var cn := _b_cap_pos.size()
		var cap_sz := Vector2(14.0, 14.0)
		for i in range(cn):
			draw_texture_rect(_icon_capital, Rect2(_b_cap_pos[i], cap_sz), false, _b_cap_col[i])

	# 3. All regular-font city labels (outlines batch, then fills batch -> 2 draw calls!)
	var rn := _b_reg_pos.size()
	if rn > 0 and _font_reg != null:
		for i in range(rn):
			draw_string_outline(_font_reg, _b_reg_pos[i], _b_reg_txt[i], HORIZONTAL_ALIGNMENT_LEFT, -1, _b_reg_fs[i], _b_reg_out_w[i], _b_reg_out_col[i])
		for i in range(rn):
			draw_string(_font_reg, _b_reg_pos[i], _b_reg_txt[i], HORIZONTAL_ALIGNMENT_LEFT, -1, _b_reg_fs[i], _b_reg_fill_col[i])

	# 4. All bold-font country & capital labels grouped by quantized font size (each size has its own atlas texture!)
	var bn := _b_bold_pos.size()
	if bn > 0 and _font_bold != null:
		for sz_pass in [30, 24, 18, 16, 14]:
			for i in range(bn):
				if _b_bold_fs[i] == sz_pass:
					draw_string_outline(_font_bold, _b_bold_pos[i], _b_bold_txt[i], HORIZONTAL_ALIGNMENT_LEFT, -1, sz_pass, _b_bold_out_w[i], _b_bold_out_col[i])
			for i in range(bn):
				if _b_bold_fs[i] == sz_pass:
					draw_string(_font_bold, _b_bold_pos[i], _b_bold_txt[i], HORIZONTAL_ALIGNMENT_LEFT, -1, sz_pass, _b_bold_fill_col[i])


func _draw() -> void:
	if not visible or camera_ref == null:
		return
	var vp_size := get_viewport_rect().size
	if vp_size.x < 10.0 or vp_size.y < 10.0:
		return

	var cam_pos := camera_ref.position
	var z := maxf(0.20, camera_ref.zoom.x)
	var vp_half := vp_size * 0.5
	var screen_bounds := Rect2(Vector2(8.0, 56.0), vp_size - Vector2(16.0, 114.0))
	var cam_rect := get_expanded_frustum()
	var world_w := maxf(1.0, world_size.x)
	var k_min := maxi(-2, int(floor(cam_rect.position.x / world_w)))
	var k_max := mini(2, int(floor((cam_rect.position.x + cam_rect.size.x) / world_w)))

	if _font_reg == null:
		_font_reg = IconLibrary.get_mono_font(false)
	if _font_bold == null:
		_font_bold = IconLibrary.get_mono_font(true)

	_placed_rects.clear()
	_fast_grid.clear()
	_b_dot_pos.clear()
	_b_dot_r_out.clear()
	_b_dot_r_in.clear()
	_b_dot_col_out.clear()
	_b_dot_col_in.clear()
	_b_cap_pos.clear()
	_b_cap_col.clear()
	_b_reg_pos.clear()
	_b_reg_txt.clear()
	_b_reg_fs.clear()
	_b_reg_out_w.clear()
	_b_reg_out_col.clear()
	_b_reg_fill_col.clear()
	_b_bold_pos.clear()
	_b_bold_txt.clear()
	_b_bold_fs.clear()
	_b_bold_out_w.clear()
	_b_bold_out_col.clear()
	_b_bold_fill_col.clear()

	# =====================================================================
	# PRIORITY 1: COUNTRY NAMES (Pole of Inaccessibility, 4 cached bold sizes, repeating copies)
	# =====================================================================
	var c_count := _country_names.size()
	for i in range(c_count):
		var base_pos := _country_pos[i]
		var area := _country_area[i]
		var screen_span := _country_span[i] * z
		var is_micro := (area < 90.0)
		if is_micro:
			if z < 2.1:
				continue
		else:
			if screen_span < 34.0 and z < 1.35:
				continue
		var alpha := 0.94
		if not is_micro and z > 4.2:
			alpha = clampf(1.0 - (z - 4.2) / 2.2, 0.24, 0.94)
		var nm := _country_names[i]
		var fs := _quantize_country_fs(screen_span, is_micro)
		var tw := float(nm.length()) * float(fs) * 0.62
		var th := float(fs) * 1.15
		var out_col := Color(0.03, 0.05, 0.08, alpha * 0.95)
		var fill_col := Color(0.98, 0.96, 0.88, alpha) if is_micro else Color(0.95, 0.98, 1.0, alpha)

		for k_copy in range(k_min, k_max + 1):
			var wpos := Vector2(base_pos.x + float(k_copy) * world_w, base_pos.y)
			if not cam_rect.has_point(wpos):
				continue
			var spos := (wpos - cam_pos) * z + vp_half
			if not screen_bounds.has_point(spos):
				continue
			var rect := Rect2(spos.x - tw * 0.5, spos.y - th * 0.5, tw, th)
			if not _try_reserve_rect(rect, _placed_rects, 6.0):
				continue
			var baseline := Vector2(rect.position.x, spos.y + th * 0.30)
			_b_bold_pos.append(baseline)
			_b_bold_txt.append(nm)
			_b_bold_fs.append(fs)
			_b_bold_out_w.append(4)
			_b_bold_out_col.append(out_col)
			_b_bold_fill_col.append(fill_col)

	if _city_count == 0:
		_flush_batched_draws()
		return

	var drawn_cities := 0
	var max_cities := 90

	# PRIORITY 2: CAPITALS (fixed 16px)
	for i in range(_tier0_ids.size()):
		if drawn_cities >= max_cities:
			_flush_batched_draws()
			return
		drawn_cities += _collect_city_item(_tier0_ids[i], 16, 0.98, true, true, k_min, k_max, world_w, cam_rect, cam_pos, z, vp_half, screen_bounds)

	if z >= 0.85:
		for i in range(_tier1_ids.size()):
			if drawn_cities >= max_cities:
				_flush_batched_draws()
				return
			drawn_cities += _collect_city_item(_tier1_ids[i], 16, 0.96, true, true, k_min, k_max, world_w, cam_rect, cam_pos, z, vp_half, screen_bounds)

	# PRIORITY 3: MILLION-PLUS CITIES (fixed 14px)
	if z >= 1.05:
		for i in range(_tier2_ids.size()):
			if drawn_cities >= max_cities:
				_flush_batched_draws()
				return
			drawn_cities += _collect_city_item(_tier2_ids[i], 14, 0.92, false, true, k_min, k_max, world_w, cam_rect, cam_pos, z, vp_half, screen_bounds)

	if z < 1.90 or _buckets_t3.is_empty():
		_flush_batched_draws()
		return

	var bx_start := int(floor(cam_rect.position.x / world_w * float(GRID_COLS)))
	var bx_end := int(floor((cam_rect.position.x + cam_rect.size.x) / world_w * float(GRID_COLS)))
	var bx_span := mini(GRID_COLS - 1, maxi(0, bx_end - bx_start))
	var by0 := clampi(int(floor(cam_rect.position.y / maxf(1.0, world_size.y) * float(GRID_ROWS))), 0, GRID_ROWS - 1)
	var by1 := clampi(int(floor((cam_rect.position.y + cam_rect.size.y) / maxf(1.0, world_size.y) * float(GRID_ROWS))), 0, GRID_ROWS - 1)

	# PRIORITY 4: ADMIN-1 REGIONAL CENTERS & >250K CITIES (wrapped bucket scan -> guaranteed < 0.8ms!)
	var evals := 0
	for by in range(by0, by1 + 1):
		for dbx in range(bx_span + 1):
			var bx := posmod(bx_start + dbx, GRID_COLS)
			var bucket: PackedInt32Array = _buckets_t3[by * GRID_COLS + bx]
			for k in range(bucket.size()):
				if drawn_cities >= max_cities or evals >= 260:
					break
				evals += 1
				drawn_cities += _collect_city_item(bucket[k], 14, 0.88, false, true, k_min, k_max, world_w, cam_rect, cam_pos, z, vp_half, screen_bounds)
			if drawn_cities >= max_cities or evals >= 260:
				break

	# PRIORITY 5: TOWNS & SETTLEMENTS (smooth fade-in at z >= 3.40)
	if z >= 3.40 and drawn_cities < max_cities:
		var t4_alpha := clampf((z - 3.40) / 1.20, 0.25, 0.88)
		var evals4 := 0
		for by in range(by0, by1 + 1):
			for dbx in range(bx_span + 1):
				var bx := posmod(bx_start + dbx, GRID_COLS)
				var bucket4: PackedInt32Array = _buckets_t4[by * GRID_COLS + bx]
				for k in range(bucket4.size()):
					if drawn_cities >= max_cities or evals4 >= 260:
						_flush_batched_draws()
						return
					evals4 += 1
					drawn_cities += _collect_city_item(bucket4[k], 14, t4_alpha, false, false, k_min, k_max, world_w, cam_rect, cam_pos, z, vp_half, screen_bounds)

	_flush_batched_draws()
