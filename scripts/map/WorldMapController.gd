class_name WorldMapController
extends Node2D
## High-Performance 32-Chunk (8x4) World Map Controller:
## - GPU dirty-chunk partial updates (only modified 482x482 tiles re-upload during war -> stable 60 FPS!)
## - Exact Zoom-to-Cursor smooth exponential Camera2D (point under mouse cursor stays locked while zooming)
## - Clean tactical overlay: draws Lasso/movement lines ONLY for player orders & selected unit (zero global AI spiderweb!)
## - Feeds screen-space Google-Maps-grade CityOverlay mounted in UILayer behind HUD.

signal country_selected(country_id: int, region_id: int)
signal cell_hovered(country_id: int, region_id: int, cell: Vector2i)
signal tool_changed(tool_mode: String)
signal editor_city_clicked(cell: Vector2)

const MIN_ZOOM := 0.34
const MAX_ZOOM := 12.0

var map_scale: float = 1.0 # 1.0 for 3840x1920 high-res world; 1.5 for smaller procedural worlds
var camera: Camera2D
var map_chunks_root: Node2D
var tactical_overlay: Node2D
var city_overlay: CityOverlay = null

var grid_size := Vector2i(3840, 1920)
var chunk_grid := Vector2i(8, 4)
var _chunk_sprites: Array[Sprite2D] = []
var _chunk_mats: Array[ShaderMaterial] = []
var _chunk_own_imgs: Array[Image] = []
var _chunk_own_texs: Array[ImageTexture] = []
var _chunk_reg_imgs: Array[Image] = []
var _chunk_reg_texs: Array[ImageTexture] = []
var _chunk_rects: Array[Rect2i] = []

var terrain_tex: Texture2D
var palette_img: Image
var palette_tex: ImageTexture
var _map_shader: Shader

var tool_mode: String = "select"
var map_view_mode: int = 0
var hovered_country: int = 0
var selected_country: int = 1
var selected_region: int = 1
var selected_unit_id: int = -1
var selected_unit_ids: Array[int] = []

# Editor settings
var editor_active: bool = false
var editor_country_id: int = 1
var editor_region_id: int = 1
var editor_brush_radius: float = 8.0
var editor_terrain_override: int = -1

# Exact Zoom-to-Cursor & smooth pan camera state
var _target_zoom: float = 0.85
var _target_cam_pos := Vector2(1920.0, 960.0)
var _zoom_anchor_world := Vector2.ZERO
var _zoom_anchor_screen := Vector2.ZERO
var _has_zoom_anchor: bool = false
var _panning: bool = false
var _last_mouse_screen := Vector2.ZERO
var _last_cam_pos := Vector2.ZERO
var _last_cam_zoom: float = 0.85
var _time_sec: float = 0.0
var _tex_upload_cooldown: float = 0.0

# Lasso & Box selection state
var _drawing_lasso: bool = false
var _lasso_points: PackedVector2Array = PackedVector2Array()
var _lmb_down: bool = false
var _box_dragging: bool = false
var _box_start_screen := Vector2.ZERO
var _box_start_world := Vector2.ZERO
var _box_end_world := Vector2.ZERO

# Lightweight live caches
var _units_cache: Array = []
var _battles_cache: Array = []
var _active_lassos: Array = []
var _unit_sprites: Dictionary = {}
var _nuke_fx: Array = []
var _battle_font: Font = null


func _ready() -> void:
	camera = Camera2D.new()
	camera.position = _target_cam_pos
	camera.zoom = Vector2(_target_zoom, _target_zoom)
	camera.position_smoothing_enabled = false
	add_child(camera)
	camera.make_current()

	map_chunks_root = Node2D.new()
	map_chunks_root.name = "MapChunks"
	add_child(map_chunks_root)

	tactical_overlay = Node2D.new()
	tactical_overlay.name = "TacticalOverlay"
	tactical_overlay.z_index = 6
	tactical_overlay.draw.connect(_draw_tactical_overlay)
	add_child(tactical_overlay)

	_map_shader = load("res://shaders/world_map.gdshader") as Shader
	_battle_font = IconLibrary.get_mono_font(true)
	_load_sprites()

	GameBridge.state_updated.connect(_on_sim_state_updated)
	GameBridge.nuke_launched.connect(_on_nuke_launched)


func set_city_overlay(overlay: CityOverlay) -> void:
	city_overlay = overlay
	if city_overlay != null:
		city_overlay.camera_ref = camera


func _load_sprites() -> void:
	var types := [
		"infantry", "motorized", "artillery", "mlrs", "ifv", "light_tank", "medium_tank", "mbt",
		"attack_heli", "transport_heli", "uav", "fighter", "bomber",
		"submarine", "destroyer", "cruiser", "carrier"
	]
	for t: String in types:
		var path := "res://assets/sprites/unit_%s.png" % t
		if ResourceLoader.exists(path):
			_unit_sprites[t] = load(path)


func _clear_chunks() -> void:
	for sp: Sprite2D in _chunk_sprites:
		if is_instance_valid(sp):
			map_chunks_root.remove_child(sp)
			sp.queue_free()
	_chunk_sprites.clear()
	_chunk_mats.clear()
	_chunk_own_imgs.clear()
	_chunk_own_texs.clear()
	_chunk_reg_imgs.clear()
	_chunk_reg_texs.clear()
	_chunk_rects.clear()


func bind_world_from_sim(custom_terrain_path: String = "", load_world_cities: bool = true) -> void:
	if GameBridge.sim == null or not GameBridge.sim.call("is_initialized"):
		return
	_clear_chunks()

	grid_size = GameBridge.sim.call("get_grid_size")
	chunk_grid = GameBridge.sim.call("get_chunk_grid")
	map_scale = 1.0 if grid_size.x >= 2048 else 1.5
	var w := grid_size.x
	var h := grid_size.y

	var pal_bytes: PackedByteArray = GameBridge.sim.call("get_country_palette_rgba8")
	palette_img = Image.create_from_data(256, 2, false, Image.FORMAT_RGBA8, pal_bytes)
	palette_tex = ImageTexture.create_from_image(palette_img)

	if custom_terrain_path != "" and FileAccess.file_exists(custom_terrain_path):
		var tf := FileAccess.open(custom_terrain_path, FileAccess.READ)
		var ti := Image.new()
		ti.load_png_from_buffer(tf.get_buffer(tf.get_length()))
		tf.close()
		terrain_tex = ImageTexture.create_from_image(ti)
	else:
		var reg_rgba: PackedByteArray = GameBridge.sim.call("get_regions_rgba8")
		var ti := Image.create(w, h, false, Image.FORMAT_RGBA8)
		for y in range(h):
			for x in range(w):
				var ter_id := int(reg_rgba[(y * w + x) * 4 + 2])
				var d := 1.0 if ((x + y) & 1) == 0 else 0.92
				var col := Color(0.06, 0.14, 0.25)
				match ter_id:
					1: col = Color(0.32, 0.48, 0.28) * d
					2: col = Color(0.20, 0.39, 0.24) * d
					3: col = Color(0.52, 0.50, 0.48) * d
					4: col = Color(0.68, 0.58, 0.40) * d
					5: col = Color(0.60, 0.68, 0.72) * d
					6: col = Color(0.16, 0.36, 0.20) * d
				ti.set_pixel(x, y, col)
		terrain_tex = ImageTexture.create_from_image(ti)

	# Build 8x4 = 32 seamless chunk tiles (each with 1px neighbor apron for zero-seam border rendering)
	for cy in range(chunk_grid.y):
		for cx in range(chunk_grid.x):
			var rect: Rect2i = GameBridge.sim.call("get_chunk_rect", cx, cy)
			var tw := rect.size.x + 2
			var th := rect.size.y + 2

			var own_bytes: PackedByteArray = GameBridge.sim.call("get_ownership_chunk_rgba8", cx, cy)
			var oimg := Image.create_from_data(tw, th, false, Image.FORMAT_RGBA8, own_bytes)
			var otex := ImageTexture.create_from_image(oimg)

			var reg_bytes: PackedByteArray = GameBridge.sim.call("get_regions_chunk_rg8", cx, cy)
			var rimg := Image.create_from_data(tw, th, false, Image.FORMAT_RG8, reg_bytes)
			var rtex := ImageTexture.create_from_image(rimg)

			var mat := ShaderMaterial.new()
			mat.shader = _map_shader
			mat.set_shader_parameter("ownership_tex", otex)
			mat.set_shader_parameter("regions_tex", rtex)
			mat.set_shader_parameter("terrain_tex", terrain_tex)
			mat.set_shader_parameter("palette_tex", palette_tex)
			mat.set_shader_parameter("chunk_size_px", Vector2(float(rect.size.x), float(rect.size.y)))
			mat.set_shader_parameter("chunk_origin_px", Vector2(float(rect.position.x), float(rect.position.y)))
			mat.set_shader_parameter("full_map_size", Vector2(float(w), float(h)))
			mat.set_shader_parameter("map_mode", map_view_mode)

			var sp := Sprite2D.new()
			sp.centered = false
			sp.texture = otex
			sp.region_enabled = true
			sp.region_rect = Rect2(1.0, 1.0, float(rect.size.x), float(rect.size.y))
			sp.position = Vector2(float(rect.position.x) * map_scale, float(rect.position.y) * map_scale)
			sp.scale = Vector2(map_scale, map_scale)
			sp.texture_filter = CanvasItem.TEXTURE_FILTER_NEAREST
			sp.material = mat
			map_chunks_root.add_child(sp)

			_chunk_rects.append(rect)
			_chunk_own_imgs.append(oimg)
			_chunk_own_texs.append(otex)
			_chunk_reg_imgs.append(rimg)
			_chunk_reg_texs.append(rtex)
			_chunk_mats.append(mat)
			_chunk_sprites.append(sp)

	# Clear initial dirty masks
	GameBridge.sim.call("pop_dirty_chunks")
	GameBridge.sim.call("pop_dirty_region_chunks")
	GameBridge.sim.call("consume_palette_dirty")

	if city_overlay != null:
		city_overlay.camera_ref = camera
		city_overlay.visible = true
		var countries_once: Array = GameBridge.sim.call("get_all_countries_summary")
		city_overlay.load_country_labels(countries_once, map_scale)
		if load_world_cities:
			city_overlay.load_cities_compact("res://data/world_map/cities.json", w, h, map_scale)
		else:
			city_overlay._clear_cities()

	_refresh_live_caches()
	focus_on_country(GameBridge.player_country_id, true)
	if city_overlay != null:
		city_overlay.queue_redraw()
	tactical_overlay.queue_redraw()


func focus_on_country(cid: int, instant: bool = false) -> void:
	if GameBridge.sim == null:
		return
	var info: Dictionary = GameBridge.sim.call("get_country_info", cid)
	if info.has("cap_x") and info.has("cap_y"):
		var lx := float(info.get("label_x", info["cap_x"]))
		var ly := float(info.get("label_y", info["cap_y"]))
		var area := float(info.get("area_px", 1000))
		_has_zoom_anchor = false
		_target_cam_pos = Vector2(lx * map_scale, ly * map_scale)
		if area < 90.0:
			_target_zoom = 5.5 # Close zoom for microstates like Vatican!
		elif area < 4000.0:
			_target_zoom = 2.4
		else:
			_target_zoom = 1.25 if map_scale <= 1.0 else 1.75
		_target_cam_pos = _clamped_pos(_target_cam_pos)
		if instant:
			camera.position = _target_cam_pos
			camera.zoom = Vector2(_target_zoom, _target_zoom)
		if city_overlay != null:
			city_overlay.queue_redraw()


func set_tool_mode(mode: String) -> void:
	tool_mode = mode
	_drawing_lasso = false
	_lasso_points.clear()
	tool_changed.emit(mode)
	tactical_overlay.queue_redraw()


func set_map_view_mode(m: int) -> void:
	map_view_mode = m
	for mat: ShaderMaterial in _chunk_mats:
		mat.set_shader_parameter("map_mode", m)


func _on_sim_state_updated() -> void:
	if GameBridge.sim == null or not GameBridge.sim.call("is_initialized") or _chunk_own_texs.is_empty():
		return

	# Partial GPU dirty-chunk update: ONLY modified chunks upload (keeps wartime at 60 FPS!)
	if _tex_upload_cooldown <= 0.0:
		var dirty_ids: PackedInt32Array = GameBridge.sim.call("pop_dirty_chunks")
		if dirty_ids.size() > 0:
			for i in range(dirty_ids.size()):
				var cidx := dirty_ids[i]
				if cidx < 0 or cidx >= _chunk_own_texs.size():
					continue
				var cx := cidx % chunk_grid.x
				var cy := cidx / chunk_grid.x
				var rect := _chunk_rects[cidx]
				var own_bytes: PackedByteArray = GameBridge.sim.call("get_ownership_chunk_rgba8", cx, cy)
				_chunk_own_imgs[cidx].set_data(rect.size.x + 2, rect.size.y + 2, false, Image.FORMAT_RGBA8, own_bytes)
				_chunk_own_texs[cidx].update(_chunk_own_imgs[cidx])
			_tex_upload_cooldown = 0.08 # Up to 12 Hz chunk upload matching 12 Hz C++20 sim!

	var dirty_reg_ids: PackedInt32Array = GameBridge.sim.call("pop_dirty_region_chunks")
	if dirty_reg_ids.size() > 0:
		for i in range(dirty_reg_ids.size()):
			var cidx := dirty_reg_ids[i]
			if cidx < 0 or cidx >= _chunk_reg_texs.size():
				continue
			var cx := cidx % chunk_grid.x
			var cy := cidx / chunk_grid.x
			var rect := _chunk_rects[cidx]
			var reg_bytes: PackedByteArray = GameBridge.sim.call("get_regions_chunk_rg8", cx, cy)
			_chunk_reg_imgs[cidx].set_data(rect.size.x + 2, rect.size.y + 2, false, Image.FORMAT_RG8, reg_bytes)
			_chunk_reg_texs[cidx].update(_chunk_reg_imgs[cidx])

	if GameBridge.sim.call("consume_palette_dirty"):
		var pal_bytes: PackedByteArray = GameBridge.sim.call("get_country_palette_rgba8")
		palette_img.set_data(256, 2, false, Image.FORMAT_RGBA8, pal_bytes)
		palette_tex.update(palette_img)

	_refresh_live_caches()
	tactical_overlay.queue_redraw()


func _refresh_live_caches() -> void:
	if GameBridge.sim == null:
		return
	_units_cache = GameBridge.sim.call("get_units_snapshot")
	_battles_cache = GameBridge.sim.call("get_active_battles")
	_active_lassos = GameBridge.sim.call("get_active_lasso_orders")

	# Drop dead units from current selection
	if not selected_unit_ids.is_empty():
		var alive_ids: Dictionary = {}
		for u in _units_cache:
			alive_ids[int(u["id"])] = true
		var kept: Array[int] = []
		for sid in selected_unit_ids:
			if alive_ids.has(sid):
				kept.append(sid)
		selected_unit_ids = kept
		selected_unit_id = kept[0] if not kept.is_empty() else -1

	var cam_rect := city_overlay.get_expanded_frustum() if city_overlay != null else Rect2(Vector2.ZERO, Vector2(grid_size) * map_scale)
	var evs: Array = GameBridge.sim.call("pop_recent_events")
	for ev in evs:
		if not (ev is Dictionary):
			continue
		var cat := str(ev.get("category", "info"))
		var msg := str(ev.get("message", ""))
		if msg != "":
			GameBridge.notification_received.emit(cat, msg)
		if cat == "nuke" or cat == "nuke_intercepted":
			_nuke_fx.append({
				"from": Vector2(float(ev.get("from_x", 0.0)), float(ev.get("from_y", 0.0))) * map_scale,
				"to": Vector2(float(ev.get("x", 0.0)), float(ev.get("y", 0.0))) * map_scale,
				"t": 0.0,
				"strategic": bool(ev.get("extra_flag", true)),
				"intercepted": (cat == "nuke_intercepted"),
				"boom_played": false,
			})
			AudioSynth.play_nuke_alarm()
		elif cat == "war":
			AudioSynth.play_war_horn()
		elif cat == "sector_capture" or cat == "capture":
			AudioSynth.play_sector_capture()
		elif cat == "build_complete":
			AudioSynth.play_build_complete()
		elif cat == "research":
			AudioSynth.play_tech_unlocked()
		elif cat == "diplo_alliance" or cat == "unification":
			AudioSynth.play_alliance()
		elif cat == "diplo_rejected":
			AudioSynth.play_diplo_reject()
		elif cat == "combat_tick":
			if visible and camera.zoom.x >= 1.30:
				var bpos := Vector2(float(ev.get("x", 0.0)), float(ev.get("y", 0.0))) * map_scale
				if cam_rect.has_point(bpos):
					var intensity := clampf((camera.zoom.x - 1.05) / 3.2, 0.22, 0.85)
					AudioSynth.play_battle_gunfire(intensity)


func _on_nuke_launched(from_pos: Vector2, to_pos: Vector2, _aid: int, _tid: int) -> void:
	_nuke_fx.append({
		"from": from_pos * map_scale,
		"to": to_pos * map_scale,
		"t": 0.0,
		"strategic": true,
		"intercepted": false,
		"boom_played": false,
	})
	AudioSynth.play_nuke_alarm()


func _process(delta: float) -> void:
	_time_sec += delta
	if _tex_upload_cooldown > 0.0:
		_tex_upload_cooldown -= delta

	if not visible:
		return

	for mat: ShaderMaterial in _chunk_mats:
		mat.set_shader_parameter("time_sec", _time_sec)
		mat.set_shader_parameter("hovered_country", hovered_country)
		mat.set_shader_parameter("selected_country", selected_country)
		mat.set_shader_parameter("selected_region", selected_region)

	# Smooth exponential zoom strictly locked to cursor world anchor!
	var cur_z := camera.zoom.x
	var z_blend := 1.0 - exp(-15.0 * delta)
	var new_z := lerpf(cur_z, _target_zoom, z_blend)
	if absf(new_z - _target_zoom) < 0.0008:
		new_z = _target_zoom
	camera.zoom = Vector2(new_z, new_z)

	var vp_half := get_viewport_rect().size * 0.5
	if _has_zoom_anchor:
		var anchored_pos := _zoom_anchor_world - (_zoom_anchor_screen - vp_half) / maxf(0.1, new_z)
		camera.position = _clamped_pos(anchored_pos)
		_target_cam_pos = camera.position
		if absf(new_z - _target_zoom) < 0.001:
			_has_zoom_anchor = false
	else:
		# Smooth WASD / Arrow keyboard camera movement
		var focus_owner := get_viewport().gui_get_focus_owner()
		if not (focus_owner is LineEdit or focus_owner is TextEdit or focus_owner is SpinBox):
			var move := Vector2.ZERO
			if Input.is_key_pressed(KEY_W) or Input.is_key_pressed(KEY_UP): move.y -= 1.0
			if Input.is_key_pressed(KEY_S) or Input.is_key_pressed(KEY_DOWN): move.y += 1.0
			if Input.is_key_pressed(KEY_A) or Input.is_key_pressed(KEY_LEFT): move.x -= 1.0
			if Input.is_key_pressed(KEY_D) or Input.is_key_pressed(KEY_RIGHT): move.x += 1.0
			if move != Vector2.ZERO:
				var pan_spd := 640.0 * GameBridge.cam_pan_sensitivity / maxf(0.32, new_z)
				_target_cam_pos = _clamped_pos(_target_cam_pos + move.normalized() * pan_spd * delta)

		var p_blend := 1.0 - exp(-18.0 * delta)
		camera.position = _clamped_pos(camera.position.lerp(_target_cam_pos, p_blend))

	# Redraw overlays ONLY when camera moved or zoomed
	if camera.position.distance_squared_to(_last_cam_pos) > 0.04 or absf(new_z - _last_cam_zoom) > 0.0008:
		_last_cam_pos = camera.position
		_last_cam_zoom = new_z
		if city_overlay != null:
			city_overlay.queue_redraw()
		tactical_overlay.queue_redraw()

	if not _nuke_fx.is_empty():
		for i in range(_nuke_fx.size() - 1, -1, -1):
			var prev_t: float = float(_nuke_fx[i]["t"])
			var next_t: float = prev_t + delta * 0.45
			_nuke_fx[i]["t"] = next_t
			if next_t >= 1.0 and not bool(_nuke_fx[i].get("boom_played", false)):
				_nuke_fx[i]["boom_played"] = true
				if not bool(_nuke_fx[i].get("intercepted", false)):
					AudioSynth.play_nuke_explosion()
			if next_t > 2.4:
				_nuke_fx.remove_at(i)
		tactical_overlay.queue_redraw()
	elif _drawing_lasso or _box_dragging or not _battles_cache.is_empty():
		tactical_overlay.queue_redraw()


func _clamped_pos(pos: Vector2) -> Vector2:
	return Vector2(
		clampf(pos.x, 0.0, float(grid_size.x) * map_scale),
		clampf(pos.y, 0.0, float(grid_size.y) * map_scale)
	)


func _screen_to_cell(world_pos: Vector2) -> Vector2:
	return Vector2(
		clampf(world_pos.x / map_scale, 0.0, float(grid_size.x - 1)),
		clampf(world_pos.y / map_scale, 0.0, float(grid_size.y - 1))
	)


func _apply_cursor_zoom(factor: float) -> void:
	var vp_mouse := get_viewport().get_mouse_position()
	var vp_half := get_viewport_rect().size * 0.5
	var cur_z := maxf(0.1, camera.zoom.x)
	# Exact world coordinate currently underneath the mouse cursor
	_zoom_anchor_world = camera.position + (vp_mouse - vp_half) / cur_z
	_zoom_anchor_screen = vp_mouse
	_target_zoom = clampf(_target_zoom * factor, MIN_ZOOM, MAX_ZOOM)
	_target_cam_pos = _clamped_pos(_zoom_anchor_world - (vp_mouse - vp_half) / _target_zoom)
	_has_zoom_anchor = true


func _unhandled_input(event: InputEvent) -> void:
	if not visible or GameBridge.sim == null or not GameBridge.sim.call("is_initialized"):
		return

	if event is InputEventMouseButton:
		var mb := event as InputEventMouseButton
		var z_step := pow(1.20, clampf(GameBridge.cam_zoom_speed, 0.5, 2.0))
		if mb.button_index == MOUSE_BUTTON_WHEEL_UP and mb.pressed:
			_apply_cursor_zoom(z_step)
		elif mb.button_index == MOUSE_BUTTON_WHEEL_DOWN and mb.pressed:
			_apply_cursor_zoom(1.0 / z_step)
		elif mb.button_index == MOUSE_BUTTON_MIDDLE or (mb.button_index == MOUSE_BUTTON_RIGHT and tool_mode == "select" and selected_unit_ids.is_empty()):
			_panning = mb.pressed
			_has_zoom_anchor = false
			_last_mouse_screen = mb.position
		elif mb.button_index == MOUSE_BUTTON_RIGHT and mb.pressed:
			if tool_mode != "select" and not editor_active:
				set_tool_mode("select")
			elif not selected_unit_ids.is_empty():
				var cell := _screen_to_cell(get_global_mouse_position())
				if selected_unit_ids.size() == 1:
					GameBridge.submit_command({
						"action": "move_unit",
						"unit_id": selected_unit_ids[0],
						"x": cell.x,
						"y": cell.y,
					})
				else:
					GameBridge.submit_command({
						"action": "move_units_group",
						"unit_ids": selected_unit_ids.duplicate(),
						"x": cell.x,
						"y": cell.y,
					})
				AudioSynth.play_confirm()
				tactical_overlay.queue_redraw()
		elif mb.button_index == MOUSE_BUTTON_LEFT:
			_handle_left_click(mb.pressed)

	elif event is InputEventMouseMotion:
		var mm := event as InputEventMouseMotion
		if _panning:
			_has_zoom_anchor = false
			var d := (mm.position - _last_mouse_screen) / maxf(0.25, camera.zoom.x)
			camera.position = _clamped_pos(camera.position - d)
			_target_cam_pos = camera.position
			_last_mouse_screen = mm.position
		else:
			var wpos := get_global_mouse_position()
			var cell := _screen_to_cell(wpos)
			var cx := int(cell.x)
			var cy := int(cell.y)
			var cid: int = GameBridge.sim.call("get_country_at_cell", cx, cy)
			var rid: int = GameBridge.sim.call("get_region_at_cell", cx, cy)
			hovered_country = cid
			cell_hovered.emit(cid, rid, Vector2i(cx, cy))

			if _lmb_down and tool_mode == "select" and not editor_active:
				if mm.position.distance_to(_box_start_screen) > 8.0:
					_box_dragging = true
					_box_end_world = wpos
					tactical_overlay.queue_redraw()
			elif _drawing_lasso:
				var min_step := 3.5 if grid_size.x >= 2048 else 2.2
				if _lasso_points.is_empty() or _lasso_points[_lasso_points.size() - 1].distance_to(cell) > min_step:
					_lasso_points.append(cell)
					tactical_overlay.queue_redraw()
			elif editor_active and tool_mode == "editor_brush" and Input.is_mouse_button_pressed(MOUSE_BUTTON_LEFT):
				GameBridge.sim.call("editor_paint_territory", editor_country_id, editor_region_id,
					cell.x, cell.y, editor_brush_radius, editor_terrain_override)
				_tex_upload_cooldown = 0.0
				_on_sim_state_updated()


func _handle_left_click(pressed: bool) -> void:
	var wpos := get_global_mouse_position()
	var cell := _screen_to_cell(wpos)

	if editor_active:
		if tool_mode == "editor_brush" and pressed:
			GameBridge.sim.call("editor_paint_territory", editor_country_id, editor_region_id,
				cell.x, cell.y, editor_brush_radius, editor_terrain_override)
			_tex_upload_cooldown = 0.0
			_on_sim_state_updated()
			return
		elif tool_mode == "editor_lasso":
			if pressed:
				_drawing_lasso = true
				_lasso_points = PackedVector2Array([cell])
			elif _drawing_lasso:
				_drawing_lasso = false
				if _lasso_points.size() >= 3:
					GameBridge.sim.call("editor_carve_lasso_country", editor_country_id, editor_region_id, _lasso_points)
					_tex_upload_cooldown = 0.0
					_on_sim_state_updated()
					AudioSynth.play_confirm()
				_lasso_points.clear()
				tactical_overlay.queue_redraw()
			return
		elif tool_mode == "editor_city" and pressed:
			editor_city_clicked.emit(cell)
			return

	if tool_mode == "lasso_poly" or tool_mode == "lasso_arrow":
		if pressed:
			_drawing_lasso = true
			_lasso_points = PackedVector2Array([cell])
			tactical_overlay.queue_redraw()
		elif _drawing_lasso:
			_drawing_lasso = false
			if _lasso_points.size() >= 2:
				var pts_json: Array = []
				for p in _lasso_points:
					pts_json.append([p.x, p.y])
				GameBridge.submit_command({
					"action": "lasso_for_units",
					"points": pts_json,
					"arrow_mode": (tool_mode == "lasso_arrow"),
					"unit_ids": selected_unit_ids.duplicate(),
				})
				AudioSynth.play_confirm()
			_lasso_points.clear()
			tactical_overlay.queue_redraw()
		return

	if (tool_mode == "nuke_tac" or tool_mode == "nuke_strat") and pressed:
		var tcid: int = GameBridge.sim.call("get_country_at_cell", int(cell.x), int(cell.y))
		GameBridge.submit_command({
			"action": "nuke_strike",
			"x": cell.x,
			"y": cell.y,
			"strategic": (tool_mode == "nuke_strat"),
			"target_country": tcid,
		})
		set_tool_mode("select")
		return

	if pressed:
		_lmb_down = true
		_box_dragging = false
		_box_start_screen = get_viewport().get_mouse_position()
		_box_start_world = wpos
		_box_end_world = wpos
	else:
		if not _lmb_down:
			return
		_lmb_down = false
		if _box_dragging:
			_box_dragging = false
			var bmin := Vector2(minf(_box_start_world.x, _box_end_world.x), minf(_box_start_world.y, _box_end_world.y))
			var bmax := Vector2(maxf(_box_start_world.x, _box_end_world.x), maxf(_box_start_world.y, _box_end_world.y))
			var sel_rect := Rect2(bmin, bmax - bmin)
			selected_unit_ids.clear()
			for u in _units_cache:
				if int(u.get("country_id", 0)) != GameBridge.player_country_id:
					continue
				var upos := Vector2(float(u["x"]), float(u["y"])) * map_scale
				if sel_rect.has_point(upos):
					selected_unit_ids.append(int(u["id"]))
			selected_unit_id = selected_unit_ids[0] if not selected_unit_ids.is_empty() else -1
			if not selected_unit_ids.is_empty():
				AudioSynth.play_click()
			tactical_overlay.queue_redraw()
			return

		var clicked_u := -1
		var best_d := 14.0 / maxf(0.45, camera.zoom.x)
		for u in _units_cache:
			if int(u.get("country_id", 0)) != GameBridge.player_country_id:
				continue
			var upos := Vector2(float(u["x"]), float(u["y"])) * map_scale
			var d := upos.distance_to(wpos)
			if d < best_d:
				best_d = d
				clicked_u = int(u["id"])
		if clicked_u >= 0:
			selected_unit_ids = [clicked_u]
			selected_unit_id = clicked_u
			AudioSynth.play_click()
			tactical_overlay.queue_redraw()
			return

		selected_unit_ids.clear()
		selected_unit_id = -1
		var cid: int = GameBridge.sim.call("get_country_at_cell", int(cell.x), int(cell.y))
		var rid: int = GameBridge.sim.call("get_region_at_cell", int(cell.x), int(cell.y))
		if cid > 0:
			selected_country = cid
			selected_region = rid
			country_selected.emit(cid, rid)
			AudioSynth.play_click()
			tactical_overlay.queue_redraw()


func _draw_tactical_overlay() -> void:
	var z := maxf(0.32, camera.zoom.x)
	var inv_z := 1.0 / z
	var cam_rect := city_overlay.get_expanded_frustum() if city_overlay != null else Rect2(Vector2.ZERO, Vector2(grid_size) * map_scale)

	# 1. Active Lasso Orders — PLAYER ONLY (eliminates global AI yellow spiderweb across the map!)
	for order in _active_lassos:
		if int(order.get("country_id", 0)) != GameBridge.player_country_id:
			continue
		var pts: PackedVector2Array = order.get("points", PackedVector2Array())
		if pts.size() < 2:
			continue
		var scaled := PackedVector2Array()
		var any_in_view := false
		for p in pts:
			var wp := p * map_scale
			if cam_rect.has_point(wp):
				any_in_view = true
			scaled.append(wp)
		if not any_in_view:
			continue
		var col := Color(0.96, 0.28, 0.24, 0.90)
		var is_arrow := bool(order.get("arrow_mode", false))
		if not is_arrow and scaled.size() >= 3:
			tactical_overlay.draw_colored_polygon(scaled, Color(col.r, col.g, col.b, 0.16))
			scaled.append(scaled[0])
		tactical_overlay.draw_polyline(scaled, col, 2.2 * inv_z, false)
		if is_arrow and scaled.size() >= 2:
			var tip := scaled[scaled.size() - 1]
			var prev := scaled[scaled.size() - 2]
			var dir := (tip - prev).normalized()
			var perp := Vector2(-dir.y, dir.x)
			var head := PackedVector2Array([tip, tip - dir * 13.0 * inv_z + perp * 6.5 * inv_z, tip - dir * 13.0 * inv_z - perp * 6.5 * inv_z])
			tactical_overlay.draw_colored_polygon(head, col)

	# 2. Currently drawn Lasso preview
	if _drawing_lasso and _lasso_points.size() >= 2:
		var preview := PackedVector2Array()
		for p in _lasso_points:
			preview.append(p * map_scale)
		var pcol := Color(0.24, 0.92, 0.56, 0.95) if editor_active else Color(0.98, 0.84, 0.24, 0.95)
		if tool_mode != "lasso_arrow" and preview.size() >= 3:
			tactical_overlay.draw_colored_polygon(preview, Color(pcol.r, pcol.g, pcol.b, 0.20))
			preview.append(preview[0])
		tactical_overlay.draw_polyline(preview, pcol, 2.5 * inv_z, false)

	# 3. Nuclear targeting reticle
	if tool_mode == "nuke_tac" or tool_mode == "nuke_strat":
		var mp := get_global_mouse_position()
		var sc := maxf(0.5, float(grid_size.x) / 1536.0)
		var rad := (16.0 if tool_mode == "nuke_strat" else 9.0) * sc * map_scale
		tactical_overlay.draw_circle(mp, rad, Color(0.96, 0.20, 0.18, 0.18))
		tactical_overlay.draw_arc(mp, rad, 0.0, TAU, 36, Color(0.98, 0.82, 0.18, 0.95), 2.0 * inv_z)

	# 4. Military Units (Frustum-Culled; movement arrows ONLY for player's selected divisions!)
	var sel_lookup: Dictionary = {}
	for sid in selected_unit_ids:
		sel_lookup[sid] = true

	for u in _units_cache:
		var pos := Vector2(float(u["x"]), float(u["y"])) * map_scale
		if not cam_rect.has_point(pos):
			continue
		var uid := int(u["id"])
		var cid := int(u["country_id"])
		var is_mine := (cid == GameBridge.player_country_id)
		var is_sel := sel_lookup.has(uid)

		if is_sel and is_mine:
			var tpos := Vector2(float(u.get("tx", u["x"])), float(u.get("ty", u["y"]))) * map_scale
			if pos.distance_to(tpos) > 4.0 * inv_z:
				tactical_overlay.draw_line(pos, tpos, Color(0.32, 0.92, 0.58, 0.88), 2.0 * inv_z)
				tactical_overlay.draw_circle(tpos, 3.8 * inv_z, Color(0.32, 0.92, 0.58, 0.95))

		var box_w := 18.0 * inv_z
		var box_h := 14.0 * inv_z
		var rect := Rect2(pos - Vector2(box_w * 0.5, box_h * 0.5), Vector2(box_w, box_h))

		var bg := Color(0.09, 0.22, 0.16, 0.92) if is_mine else Color(0.22, 0.11, 0.13, 0.90)
		var border := Color(0.98, 0.88, 0.30) if is_sel else (Color(0.28, 0.88, 0.52) if is_mine else Color(0.92, 0.34, 0.34))
		if bool(u.get("in_combat", false)):
			border = Color(0.98, 0.48, 0.14)

		tactical_overlay.draw_rect(rect, bg, true)
		tactical_overlay.draw_rect(rect, border, false, 1.4 * inv_z if is_sel else 1.1 * inv_z)

		var utype := str(u.get("type", "infantry"))
		if _unit_sprites.has(utype):
			tactical_overlay.draw_texture_rect(_unit_sprites[utype],
				Rect2(pos - Vector2(box_h * 0.42, box_h * 0.42), Vector2(box_h * 0.84, box_h * 0.84)), false)

		var hp_frac := clampf(float(u["hp"]) / maxf(1.0, float(u["max_hp"])), 0.0, 1.0)
		var hp_rect := Rect2(rect.position + Vector2(1.0 * inv_z, box_h + 1.0 * inv_z), Vector2((box_w - 2.0 * inv_z) * hp_frac, 2.2 * inv_z))
		tactical_overlay.draw_rect(hp_rect, Color(0.24, 0.90, 0.46) if hp_frac > 0.45 else Color(0.94, 0.26, 0.22), true)

		if bool(u.get("encircled", false)):
			var wc := rect.position + Vector2(box_w, 0.0)
			var r := 3.5 * inv_z
			var dia := PackedVector2Array([wc + Vector2(0, -r), wc + Vector2(r, 0), wc + Vector2(0, r), wc + Vector2(-r, 0)])
			tactical_overlay.draw_colored_polygon(dia, Color(0.98, 0.72, 0.14))

	# 4b. Active Frontline Battle Markers (HoI4-style victory progress bubble!)
	var pulse := 0.5 + 0.5 * sin(_time_sec * 6.0)
	for b in _battles_cache:
		var bpos := Vector2(float(b.get("x", 0.0)), float(b.get("y", 0.0))) * map_scale
		if not cam_rect.has_point(bpos):
			continue
		var prog := clampf(float(b.get("progress", 50.0)), 0.0, 100.0)
		var is_pl := bool(b.get("player_involved", false))
		var rad := (13.0 if is_pl else 10.0) * inv_z
		var ring_col := Color(0.24, 0.90, 0.46) if prog >= 56.0 else (Color(0.98, 0.72, 0.20) if prog >= 44.0 else Color(0.96, 0.28, 0.24))

		tactical_overlay.draw_circle(bpos, rad + (2.5 * pulse * inv_z), Color(ring_col.r, ring_col.g, ring_col.b, 0.22))
		tactical_overlay.draw_circle(bpos, rad, Color(0.08, 0.10, 0.14, 0.94))
		tactical_overlay.draw_arc(bpos, rad, 0.0, TAU, 24, ring_col, 2.0 * inv_z)

		# Crisp crossed swords emblem inside battle circle
		var sw := rad * 0.48
		tactical_overlay.draw_line(bpos + Vector2(-sw, -sw), bpos + Vector2(sw, sw), Color(0.96, 0.94, 0.86), 1.6 * inv_z)
		tactical_overlay.draw_line(bpos + Vector2(sw, -sw), bpos + Vector2(-sw, sw), Color(0.96, 0.94, 0.86), 1.6 * inv_z)

		# Victory progress bar beneath battle badge
		var bar_w := 28.0 * inv_z
		var bar_h := 4.2 * inv_z
		var bar_pos := bpos + Vector2(-bar_w * 0.5, rad + 2.5 * inv_z)
		tactical_overlay.draw_rect(Rect2(bar_pos, Vector2(bar_w, bar_h)), Color(0.86, 0.22, 0.20, 0.92), true)
		tactical_overlay.draw_rect(Rect2(bar_pos, Vector2(bar_w * (prog / 100.0), bar_h)), Color(0.22, 0.86, 0.44, 0.96), true)
		tactical_overlay.draw_rect(Rect2(bar_pos, Vector2(bar_w, bar_h)), Color(0.06, 0.08, 0.12, 0.95), false, 0.9 * inv_z)

	# 4c. LMB Drag Unit Box Selection Frame
	if _box_dragging:
		var bmin := Vector2(minf(_box_start_world.x, _box_end_world.x), minf(_box_start_world.y, _box_end_world.y))
		var bmax := Vector2(maxf(_box_start_world.x, _box_end_world.x), maxf(_box_start_world.y, _box_end_world.y))
		var srect := Rect2(bmin, bmax - bmin)
		tactical_overlay.draw_rect(srect, Color(0.24, 0.90, 0.56, 0.16), true)
		tactical_overlay.draw_rect(srect, Color(0.32, 0.96, 0.62, 0.92), false, 1.6 * inv_z)

	# 5. Ballistic Missile Arcs & Nuclear Detonations
	for fx in _nuke_fx:
		var t: float = float(fx["t"])
		var p0: Vector2 = fx["from"]
		var p1: Vector2 = fx["to"]
		var mid := (p0 + p1) * 0.5 + Vector2(0.0, -minf(340.0, p0.distance_to(p1) * 0.35))
		if t < 1.0:
			var cur := p0.lerp(mid, t).lerp(mid.lerp(p1, t), t)
			tactical_overlay.draw_line(p0, cur, Color(0.98, 0.35, 0.18, 0.88), 2.4 * inv_z)
			tactical_overlay.draw_circle(cur, 4.2 * inv_z, Color(1.0, 0.94, 0.46))
		else:
			var et := t - 1.0
			var sc := maxf(0.5, float(grid_size.x) / 1536.0)
			var max_r := (32.0 if bool(fx["strategic"]) else 18.0) * sc * map_scale
			var cur_r := max_r * minf(1.0, et * 1.4)
			var alpha := clampf(1.0 - et * 0.7, 0.0, 1.0)
			var ecol := Color(0.32, 0.84, 1.0, alpha) if bool(fx["intercepted"]) else Color(0.98, 0.54, 0.14, alpha)
			tactical_overlay.draw_circle(p1, cur_r * 0.55, Color(1.0, 0.94, 0.72, alpha * 0.85))
			tactical_overlay.draw_arc(p1, cur_r, 0.0, TAU, 36, ecol, 2.8 * inv_z)
