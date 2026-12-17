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
signal spawn_region_picked(region_id: int)
signal unit_stack_clicked(units_list: Array, is_airbase: bool, screen_pos: Vector2)
signal lasso_draft_ready(preview_info: Dictionary, points: PackedVector2Array, arrow_mode: bool)
signal selection_changed(selected_units: Array)
signal military_base_clicked(base_id: int)
signal battle_clicked(attacker_id: int, defender_id: int)
signal deal_region_toggled(region_id: int, is_give: bool)
signal deal_polygon_added(poly: PackedVector2Array, is_give: bool)

const UNIT_VISUAL_RANK := {
	"carrier": 17, "cruiser": 16, "destroyer": 15, "submarine": 14,
	"bomber": 13, "fighter": 12, "attack_heli": 11,
	"mbt": 10, "medium_tank": 9, "mlrs": 8, "artillery": 7, "ifv": 6,
	"light_tank": 5, "transport_heli": 4, "motorized": 3, "infantry": 2, "uav": 1,
}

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

var _deal_partner_id: int = 0
var _deal_give_regions: Array[int] = []
var _deal_take_regions: Array[int] = []
var _deal_give_polygons: Array = []
var _deal_take_polygons: Array = []
var _coop_cursor_timer: float = 0.0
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
var _draft_lasso_active: bool = false
var _draft_lasso_arrow: bool = false
var _draft_lasso_points: PackedVector2Array = PackedVector2Array()
var _lmb_down: bool = false
var _box_dragging: bool = false
var _box_start_screen := Vector2.ZERO
var _box_start_world := Vector2.ZERO
var _box_end_world := Vector2.ZERO

# Lightweight live caches (strict 1:1 authoritative mirror of C++20 sim — zero client-invented units!)
var _units_cache: Array = []
var _units_by_id: Dictionary = {} # uid -> unit Dict (strict 1:1 lookup for real target lines)
var _unit_vis: Dictionary = {}    # uid -> {"pos": Vector2, "facing": Vector2, "recoil": float, "hit_flash": float, "last_hp": float}
var _spawn_badges_cache: Array = [] # Waiting exit queues on cities & military bases ("Выход: N")
var _battles_cache: Array = []
var _active_lassos: Array = []
var _regions_cache: Array = []
var _bases_cache: Array = []
var _regions_refresh_timer: float = 0.0
var _country_colors: Dictionary = {}
var _country_flags: Dictionary = {}
var _unit_sprites: Dictionary = {}
var _city_sprites: Dictionary = {}
var _rendered_stacks: Array = [] # Visible tight same-tile stacks for batched draw & click hit-test
var _rendered_airbases: Array = [] # Visible airbase wing badges beside cities
var _rendered_bases: Array = [] # Visible military bases for click & RMB garrison hit-test
var _deploy_base_id: int = -1
var _deploy_unit_ids: Array = []
var _nuke_fx: Array = []
var _vfx_tracers: Array = []     # Capped (300) direct-fire tracers & parabolic artillery shells
var _vfx_explosions: Array = []  # Capped (150) muzzle/impact bursts & unit destruction explosions
var _vfx_wrecks: Array = []      # Capped (80) fading dark smoke craters / wrecks after unit death
const MAX_VFX_TRACERS := 300
const MAX_VFX_EXPLOSIONS := 150
const MAX_VFX_WRECKS := 80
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
	tactical_overlay.texture_filter = CanvasItem.TEXTURE_FILTER_NEAREST
	tactical_overlay.draw.connect(_draw_tactical_overlay)
	add_child(tactical_overlay)

	_map_shader = load("res://shaders/world_map.gdshader") as Shader
	_battle_font = IconLibrary.get_mono_font(true)
	_load_sprites()
	AudioSynth.bind_camera(camera, map_scale)

	GameBridge.state_updated.connect(_on_sim_state_updated)
	GameBridge.nuke_launched.connect(_on_nuke_launched)


func set_city_overlay(overlay: CityOverlay) -> void:
	city_overlay = overlay
	if city_overlay != null:
		city_overlay.camera_ref = camera


func _load_sprites() -> void:
	var types: Array[String] = [
		"infantry", "motorized", "artillery", "mlrs", "ifv", "light_tank", "medium_tank", "mbt",
		"attack_heli", "transport_heli", "uav", "fighter", "bomber",
		"submarine", "destroyer", "cruiser", "carrier"
	]
	for t: String in types:
		var tex := IconLibrary.get_sprite("unit_" + t)
		if tex != null:
			_unit_sprites[t] = tex
	var city_keys: Array[String] = [
		"city_capital_palace", "city_metro_cluster", "airbase_wing", "military_base"
	]
	for ck: String in city_keys:
		var ctex := IconLibrary.get_sprite(ck)
		if ctex != null:
			_city_sprites[ck] = ctex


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
	AudioSynth.bind_camera(camera, map_scale)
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

	var countries_once: Array = GameBridge.sim.call("get_all_countries_summary")
	_country_colors.clear()
	_country_flags.clear()
	for cm in countries_once:
		if not (cm is Dictionary):
			continue
		var cid_i := int(cm.get("id", 0))
		_country_colors[cid_i] = Color.from_string(str(cm.get("color", "#4A90E2")), Color(0.3, 0.55, 0.85))
		_country_flags[cid_i] = FlagGenerator.get_flag_texture(
			str(cm.get("flag_layout", "h_tri")), str(cm.get("flag_c1", "#FFFFFF")),
			str(cm.get("flag_c2", "#0039A6")), str(cm.get("flag_c3", "#D52B1E")),
			str(cm.get("flag_emblem", "none")), 18, 12, str(cm.get("iso", ""))
		)

	_reload_regions_cache()
	_regions_refresh_timer = 0.0

	if city_overlay != null:
		city_overlay.camera_ref = camera
		city_overlay.visible = true
		city_overlay.load_country_labels(countries_once, map_scale)
		if load_world_cities:
			city_overlay.load_cities_compact("res://data/world_map/cities.json", w, h, map_scale)
		else:
			city_overlay._clear_cities()

	_unit_vis.clear()
	_units_by_id.clear()
	_vfx_tracers.clear()
	_vfx_explosions.clear()
	_vfx_wrecks.clear()
	_spawn_badges_cache.clear()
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


func focus_on_world_point(wx: float, wy: float, min_zoom: float = 2.6) -> void:
	_has_zoom_anchor = false
	_target_cam_pos = _clamped_pos(Vector2(wx * map_scale, wy * map_scale))
	_target_zoom = clampf(maxf(_target_zoom, min_zoom), MIN_ZOOM, MAX_ZOOM)
	if city_overlay != null:
		city_overlay.queue_redraw()
	tactical_overlay.queue_redraw()


func set_tool_mode(mode: String) -> void:
	tool_mode = mode
	_drawing_lasso = false
	_lasso_points.clear()
	if mode != "lasso_poly" and mode != "lasso_arrow":
		_draft_lasso_active = false
		_draft_lasso_points.clear()
	tool_changed.emit(mode)
	tactical_overlay.queue_redraw()


func confirm_draft_lasso(chosen_unit_ids: Array) -> void:
	if not _draft_lasso_active or _draft_lasso_points.size() < 2:
		return
	var pts_json: Array = []
	for p in _draft_lasso_points:
		pts_json.append([p.x, p.y])
	GameBridge.submit_command({
		"action": "lasso_for_units",
		"points": pts_json,
		"arrow_mode": _draft_lasso_arrow,
		"unit_ids": chosen_unit_ids.duplicate(),
	})
	_draft_lasso_active = false
	_draft_lasso_points.clear()
	AudioSynth.play_confirm()
	set_tool_mode("select")


func cancel_draft_lasso() -> void:
	_draft_lasso_active = false
	_draft_lasso_points.clear()
	tactical_overlay.queue_redraw()


func set_deploy_base_target_mode(base_id: int, unit_ids: Array) -> void:
	_deploy_base_id = base_id
	_deploy_unit_ids = unit_ids.duplicate()
	set_tool_mode("deploy_base_target")


func set_deal_context(partner_id: int, give_regs: Array[int], take_regs: Array[int], give_polys: Array, take_polys: Array) -> void:
	_deal_partner_id = partner_id
	_deal_give_regions = give_regs.duplicate()
	_deal_take_regions = take_regs.duplicate()
	_deal_give_polygons = give_polys.duplicate()
	_deal_take_polygons = take_polys.duplicate()
	tactical_overlay.queue_redraw()


func clear_deal_highlights() -> void:
	_deal_partner_id = 0
	_deal_give_regions.clear()
	_deal_take_regions.clear()
	_deal_give_polygons.clear()
	_deal_take_polygons.clear()
	tactical_overlay.queue_redraw()


func get_selected_units_dicts() -> Array:
	if selected_unit_ids.is_empty():
		return []
	var sel_set: Dictionary = {}
	for sid in selected_unit_ids:
		sel_set[sid] = true
	var out: Array = []
	for u in _units_cache:
		if sel_set.has(int(u.get("id", -1))):
			out.append(u)
	return out


func _emit_selection_changed() -> void:
	selection_changed.emit(get_selected_units_dicts())


func clear_selection() -> void:
	selected_unit_ids.clear()
	selected_unit_id = -1
	_emit_selection_changed()
	unit_stack_clicked.emit([], false, Vector2.ZERO)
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
	_bases_cache = GameBridge.sim.call("get_military_bases_snapshot")
	if GameBridge.sim.has_method("get_spawn_queue_badges"):
		_spawn_badges_cache = GameBridge.sim.call("get_spawn_queue_badges", GameBridge.player_country_id)
	else:
		_spawn_badges_cache = []

	# Strict 1:1 authoritative unit reconciliation:
	# 1 unique unit_id -> max 1 visual entry; dead or garrisoned units are pruned IMMEDIATELY (ZERO phantom clones!)
	_units_by_id.clear()
	var alive_open_ids: Dictionary = {}
	var snap_thresh_sq: float = (80.0 * map_scale) * (80.0 * map_scale)
	for u in _units_cache:
		var uid := int(u["id"])
		_units_by_id[uid] = u
		if int(u.get("garrison_base_id", 0)) > 0:
			continue
		alive_open_ids[uid] = true
		var srv_pos := Vector2(float(u["x"]), float(u["y"])) * map_scale
		var fang := float(u.get("facing_angle", 0.0))
		var srv_dir := Vector2(cos(fang), sin(fang))
		var cur_hp := float(u.get("hp", 100.0))
		if not _unit_vis.has(uid):
			_unit_vis[uid] = {
				"pos": srv_pos,
				"srv_pos": srv_pos,
				"facing": srv_dir,
				"recoil": 0.0,
				"hit_flash": 0.0,
				"last_hp": cur_hp,
			}
		else:
			var vs: Dictionary = _unit_vis[uid]
			var prev_pos: Vector2 = vs["pos"]
			# Hard snap ONLY on huge emergency jumps (>80 world px: save load / base deploy)
			if prev_pos.distance_squared_to(srv_pos) > snap_thresh_sq:
				vs["pos"] = srv_pos
			vs["srv_pos"] = srv_pos
			vs["facing"] = srv_dir
			if cur_hp < float(vs["last_hp"]) - 0.15:
				vs["hit_flash"] = 1.0
			vs["last_hp"] = cur_hp

	# Immediately prune dead, merged, or garrisoned unit visual entries (ZERO zombie sprites!)
	var stale_uids: Array = []
	for k in _unit_vis.keys():
		if not alive_open_ids.has(k):
			stale_uids.append(k)
	for su in stale_uids:
		_unit_vis.erase(su)

	# Consume synchronized C++20 FireEvent & UnitDestroyed VFX (viewport-culled & pool-capped!)
	if GameBridge.sim.has_method("pop_combat_vfx_events"):
		var vfx_pkg: Dictionary = GameBridge.sim.call("pop_combat_vfx_events")
		var cam_z := maxf(0.15, camera.zoom.x)
		var vp_half := (get_viewport_rect().size * 0.55) / cam_z
		var vfx_rect := Rect2(camera.position - vp_half, vp_half * 2.0)

		var fires: Array = vfx_pkg.get("fires", [])
		for fe in fires:
			var sx := float(fe.get("sx", 0.0))
			var sy := float(fe.get("sy", 0.0))
			var hx := float(fe.get("hx", 0.0))
			var hy := float(fe.get("hy", 0.0))
			var sp_w := Vector2(sx, sy) * map_scale
			var hp_w := Vector2(hx, hy) * map_scale
			# Strict Viewport Culling: zero VFX allocated outside camera view!
			if not (vfx_rect.has_point(sp_w) or vfx_rect.has_point(hp_w)):
				continue
			var sh_id := int(fe.get("shooter_id", 0))
			var tg_id := int(fe.get("target_id", 0))
			var wtype := int(fe.get("weapon_type", 0))
			if _unit_vis.has(sh_id):
				sp_w = _unit_vis[sh_id]["pos"]
				# Micro-recoil kickback on cannon/artillery/MLRS shots!
				_unit_vis[sh_id]["recoil"] = 2.0 if wtype >= 2 else (1.0 if wtype == 1 else 0.45)
			if _unit_vis.has(tg_id):
				hp_w = _unit_vis[tg_id]["pos"]
				_unit_vis[tg_id]["hit_flash"] = 1.0
			if _vfx_tracers.size() < MAX_VFX_TRACERS:
				var dur := 0.22 if wtype <= 1 else (0.32 if wtype == 2 else 0.56)
				_vfx_tracers.append({
					"from": sp_w,
					"to": hp_w,
					"wtype": wtype,
					"t": 0.0,
					"dur": dur,
					"impact_done": false,
				})
			if visible:
				AudioSynth.play_weapon_fire(wtype, hx, hy)

		var destroys: Array = vfx_pkg.get("destroys", [])
		for de in destroys:
			var dx := float(de.get("x", 0.0))
			var dy := float(de.get("y", 0.0))
			var dp_w := Vector2(dx, dy) * map_scale
			if not vfx_rect.has_point(dp_w):
				continue
			if _vfx_explosions.size() < MAX_VFX_EXPLOSIONS:
				_vfx_explosions.append({"pos": dp_w, "t": 0.0, "dur": 0.58, "size": 1.65, "kill": true})
			if _vfx_wrecks.size() >= MAX_VFX_WRECKS:
				_vfx_wrecks.remove_at(0)
			_vfx_wrecks.append({"pos": dp_w, "t": 0.0, "dur": 5.2, "armored": str(de.get("type", "")) != "infantry"})
			if visible:
				AudioSynth.play_unit_explosion(dx, dy)

	# Drop dead or freshly garrisoned units from current open-map selection & keep bottom bar synced
	if not selected_unit_ids.is_empty():
		var kept: Array[int] = []
		for sid in selected_unit_ids:
			if alive_open_ids.has(sid):
				kept.append(sid)
		selected_unit_ids = kept
		selected_unit_id = kept[0] if not kept.is_empty() else -1
		_emit_selection_changed()

	var ws: Dictionary = GameBridge.sim.call("get_world_summary")
	var cur_date := str(ws.get("date", "01.01.2026"))
	var me_info: Dictionary = GameBridge.sim.call("get_country_info", GameBridge.player_country_id)
	var my_allies_set: Dictionary = {}
	for al_d in me_info.get("allies", []):
		if al_d is Dictionary:
			my_allies_set[int(al_d.get("id", 0))] = true

	var evs: Array = GameBridge.sim.call("pop_recent_events")
	var need_regions_refresh := false
	for ev in evs:
		if not (ev is Dictionary):
			continue
		var cat := str(ev.get("category", "info"))
		var msg := str(ev.get("message", ""))
		var aid := int(ev.get("actor_id", 0))
		var tid := int(ev.get("target_id", 0))
		var ev_x := float(ev.get("x", 0.0))
		var ev_y := float(ev.get("y", 0.0))
		var ev_date := str(ev.get("date", cur_date))
		var pid := GameBridge.player_country_id

		if msg != "":
			var is_imp: bool = (
				aid == pid or tid == pid
				or my_allies_set.has(aid) or my_allies_set.has(tid)
				or cat in ["save", "network", "nuke", "nuke_intercepted", "border_blocked"]
			)
			if not is_imp and cat in ["war", "peace", "capture", "diplo_alliance", "unification", "colony"]:
				if aid > 0:
					var ai: Dictionary = GameBridge.sim.call("get_country_info", aid)
					if bool(ai.get("is_neighbor_of_player", false)):
						is_imp = true
				if not is_imp and tid > 0:
					var ti: Dictionary = GameBridge.sim.call("get_country_info", tid)
					if bool(ti.get("is_neighbor_of_player", false)):
						is_imp = true
			GameBridge.notification_received.emit(cat, msg)
			GameBridge.event_received.emit({
				"category": cat,
				"message": msg,
				"date": ev_date,
				"x": ev_x,
				"y": ev_y,
				"actor_id": aid,
				"target_id": tid,
				"important": is_imp,
			})
		if cat == "nuke" or cat == "nuke_intercepted":
			_nuke_fx.append({
				"from": Vector2(float(ev.get("from_x", 0.0)), float(ev.get("from_y", 0.0))) * map_scale,
				"to": Vector2(ev_x, ev_y) * map_scale,
				"t": 0.0,
				"strategic": bool(ev.get("extra_flag", true)),
				"intercepted": (cat == "nuke_intercepted"),
				"boom_played": false,
			})
			AudioSynth.play_nuke_alarm(ev_x, ev_y, aid == pid or tid == pid)
		elif cat == "war":
			AudioSynth.play_war_horn(ev_x, ev_y, aid == pid or tid == pid)
		elif cat == "sector_capture" or cat == "capture":
			if ev_x > 0.1 or ev_y > 0.1:
				AudioSynth.play_sector_capture(ev_x, ev_y)
			need_regions_refresh = true
		elif cat == "build_complete":
			if aid == pid:
				AudioSynth.play_build_complete()
			need_regions_refresh = true
		elif cat == "research":
			if aid == pid:
				AudioSynth.play_tech_unlocked()
		elif cat == "diplo_alliance" or cat == "unification" or cat == "colony" or cat == "peace":
			if aid == pid or tid == pid:
				AudioSynth.play_alliance()
			need_regions_refresh = true
		elif cat == "diplomacy":
			need_regions_refresh = true
		elif cat == "capitulation_ready":
			if aid == pid:
				AudioSynth.play_alliance()
				GameBridge.peace_conference_ready.emit({"winner_id": aid, "loser_id": tid})
			need_regions_refresh = true
		elif cat == "diplo_rejected" or cat == "border_blocked":
			if aid == pid or aid == 0:
				AudioSynth.play_diplo_reject()
		elif cat == "combat_tick":
			if visible:
				var best_bx := ev_x
				var best_by := ev_y
				var best_d2 := 1e18
				for b in _battles_cache:
					var bx := float(b.get("x", 0.0))
					var by := float(b.get("y", 0.0))
					var d2 := (Vector2(bx, by) * map_scale).distance_squared_to(camera.position)
					if d2 < best_d2:
						best_d2 = d2
						best_bx = bx
						best_by = by
				if best_bx > 0.1 or best_by > 0.1:
					AudioSynth.play_battle_gunfire(best_bx, best_by)

	if need_regions_refresh:
		_reload_regions_cache()


func _reload_regions_cache() -> void:
	if GameBridge.sim == null:
		return
	_regions_cache = GameBridge.sim.call("get_all_regions_map_markers")
	_regions_cache.sort_custom(func(a: Dictionary, b: Dictionary) -> bool:
		var ca := 1 if bool(a.get("is_capital", false)) else 0
		var cb := 1 if bool(b.get("is_capital", false)) else 0
		if ca != cb:
			return ca > cb
		return int(a.get("population", 0)) > int(b.get("population", 0))
	)


func _on_nuke_launched(from_pos: Vector2, to_pos: Vector2, aid: int, tid: int) -> void:
	_nuke_fx.append({
		"from": from_pos * map_scale,
		"to": to_pos * map_scale,
		"t": 0.0,
		"strategic": true,
		"intercepted": false,
		"boom_played": false,
	})
	AudioSynth.play_nuke_alarm(to_pos.x, to_pos.y, aid == GameBridge.player_country_id or tid == GameBridge.player_country_id)


func _process(delta: float) -> void:
	_time_sec += delta
	if _tex_upload_cooldown > 0.0:
		_tex_upload_cooldown -= delta

	if not visible:
		return

	# Live 15 Hz Co-op teammate cursor & selection-box broadcast (unreliable Ch 3)
	if GameBridge.is_multiplayer and GameBridge.mp_in_match:
		_coop_cursor_timer += delta
		if _coop_cursor_timer >= 0.065:
			_coop_cursor_timer = 0.0
			var vp_rect := get_viewport_rect()
			var vp_mouse := get_viewport().get_mouse_position()
			if vp_rect.has_point(vp_mouse):
				var cur_w := get_global_mouse_position()
				var inv_ms := 1.0 / maxf(0.001, map_scale)
				var c_cell := (cur_w * inv_ms).clamp(Vector2.ZERO, Vector2(grid_size))
				var b0 := (_box_start_world * inv_ms).clamp(Vector2.ZERO, Vector2(grid_size))
				var b1 := (_box_end_world * inv_ms).clamp(Vector2.ZERO, Vector2(grid_size))
				GameBridge.send_coop_cursor(c_cell.x, c_cell.y, _box_dragging, b0.x, b0.y, b1.x, b1.y, tool_mode)
		if not GameBridge.coop_cursors.is_empty():
			tactical_overlay.queue_redraw()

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

	# Smooth per-frame exponential interpolation for ALL active units (ZERO rubber-banding / network jitter!)
	var u_blend := clampf(1.0 - exp(-14.0 * delta), 0.0, 1.0)
	var any_unit_anim := false
	for k in _unit_vis.keys():
		var vs: Dictionary = _unit_vis[k]
		var cur_p: Vector2 = vs["pos"]
		var srv_p: Vector2 = vs["srv_pos"]
		if cur_p.distance_squared_to(srv_p) > 0.002:
			vs["pos"] = cur_p.lerp(srv_p, u_blend)
			any_unit_anim = true
		else:
			vs["pos"] = srv_p
		var rec: float = float(vs["recoil"])
		if rec > 0.01:
			vs["recoil"] = maxf(0.0, rec - delta * 11.0)
			any_unit_anim = true
		var hf: float = float(vs["hit_flash"])
		if hf > 0.01:
			vs["hit_flash"] = maxf(0.0, hf - delta * 6.5)
			any_unit_anim = true

	# Step capped Combat VFX pools (tracers, artillery shells, impact bursts, fading wrecks)
	var any_vfx := false
	if not _vfx_tracers.is_empty():
		any_vfx = true
		for i in range(_vfx_tracers.size() - 1, -1, -1):
			var tr: Dictionary = _vfx_tracers[i]
			var nt := float(tr["t"]) + delta
			tr["t"] = nt
			var dur := maxf(0.05, float(tr["dur"]))
			if nt >= dur:
				if not bool(tr["impact_done"]) and _vfx_explosions.size() < MAX_VFX_EXPLOSIONS:
					tr["impact_done"] = true
					var wt := int(tr["wtype"])
					var esz := 0.55 if wt <= 1 else (1.05 if wt == 2 else 1.45)
					_vfx_explosions.append({"pos": tr["to"], "t": 0.0, "dur": 0.34 if wt <= 1 else 0.48, "size": esz, "kill": false})
				_vfx_tracers.remove_at(i)
	if not _vfx_explosions.is_empty():
		any_vfx = true
		for i in range(_vfx_explosions.size() - 1, -1, -1):
			var ex: Dictionary = _vfx_explosions[i]
			ex["t"] = float(ex["t"]) + delta
			if float(ex["t"]) >= float(ex["dur"]):
				_vfx_explosions.remove_at(i)
	if not _vfx_wrecks.is_empty():
		any_vfx = true
		for i in range(_vfx_wrecks.size() - 1, -1, -1):
			var wr: Dictionary = _vfx_wrecks[i]
			wr["t"] = float(wr["t"]) + delta
			if float(wr["t"]) >= float(wr["dur"]):
				_vfx_wrecks.remove_at(i)

	if not _nuke_fx.is_empty():
		for i in range(_nuke_fx.size() - 1, -1, -1):
			var prev_t: float = float(_nuke_fx[i]["t"])
			var next_t: float = prev_t + delta * 0.45
			_nuke_fx[i]["t"] = next_t
			if next_t >= 1.0 and not bool(_nuke_fx[i].get("boom_played", false)):
				_nuke_fx[i]["boom_played"] = true
				if not bool(_nuke_fx[i].get("intercepted", false)):
					var hit_w: Vector2 = _nuke_fx[i]["to"]
					AudioSynth.play_nuke_explosion(hit_w.x / map_scale, hit_w.y / map_scale)
			if next_t > 2.4:
				_nuke_fx.remove_at(i)
		tactical_overlay.queue_redraw()
	elif any_unit_anim or any_vfx or _drawing_lasso or _draft_lasso_active or _box_dragging or not _battles_cache.is_empty() or tool_mode == "build_base" or tool_mode == "deploy_base_target":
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
			if _draft_lasso_active:
				cancel_draft_lasso()
			if tool_mode != "select" and not editor_active:
				set_tool_mode("select")
			elif not selected_unit_ids.is_empty():
				var wpos_r := get_global_mouse_position()
				var cell := _screen_to_cell(wpos_r)
				# Check if RMB clicked on a friendly/allied operational Military Base -> Garrison inside base!
				var hit_base_id := -1
				var hit_base_name := ""
				var z_r := maxf(0.35, camera.zoom.x)
				var b_rad := 22.0 / z_r
				for rb in _rendered_bases:
					var bpos: Vector2 = rb["pos"]
					if bpos.distance_to(wpos_r) <= b_rad and int(rb["build_days_left"]) <= 0:
						var bo := int(rb["owner_id"])
						if bo == GameBridge.player_country_id:
							hit_base_id = int(rb["id"])
							hit_base_name = str(rb["name"])
							break
				if hit_base_id > 0:
					GameBridge.submit_command({
						"action": "garrison_to_base",
						"unit_ids": selected_unit_ids.duplicate(),
						"base_id": hit_base_id,
					})
					GameBridge.notification_received.emit("info_toast", "Отряды направлены в гарнизон: " + hit_base_name)
					AudioSynth.play_unit_move(cell.x, cell.y)
					tactical_overlay.queue_redraw()
					return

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
				AudioSynth.play_unit_move(cell.x, cell.y)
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

	if tool_mode == "deal_region" and pressed:
		var cid_d: int = GameBridge.sim.call("get_country_at_cell", int(cell.x), int(cell.y))
		var rid_d: int = GameBridge.sim.call("get_region_at_cell", int(cell.x), int(cell.y))
		if rid_d > 0 and cid_d == GameBridge.player_country_id:
			deal_region_toggled.emit(rid_d, true)
		elif rid_d > 0 and cid_d == _deal_partner_id:
			deal_region_toggled.emit(rid_d, false)
		else:
			AudioSynth.play_diplo_reject()
			GameBridge.notification_received.emit("info_toast", "Кликните по вашей области или области выбранного партнёра")
		return

	if tool_mode == "deal_lasso":
		if pressed:
			_drawing_lasso = true
			_lasso_points = PackedVector2Array([cell])
			tactical_overlay.queue_redraw()
		elif _drawing_lasso:
			_drawing_lasso = false
			if _lasso_points.size() >= 3:
				# Determine whether the drawn zone covers player's territory (give) or partner's territory (take)
				var own_hits := 0
				var part_hits := 0
				var minx := _lasso_points[0].x
				var maxx := _lasso_points[0].x
				var miny := _lasso_points[0].y
				var maxy := _lasso_points[0].y
				for p in _lasso_points:
					minx = minf(minx, p.x)
					maxx = maxf(maxx, p.x)
					miny = minf(miny, p.y)
					maxy = maxf(maxy, p.y)
				var step_x := maxf(1.0, (maxx - minx) / 14.0)
				var step_y := maxf(1.0, (maxy - miny) / 14.0)
				var sy := miny
				while sy <= maxy:
					var sx := minx
					while sx <= maxx:
						var scid: int = GameBridge.sim.call("get_country_at_cell", int(sx), int(sy))
						if scid == GameBridge.player_country_id:
							own_hits += 1
						elif scid == _deal_partner_id:
							part_hits += 1
						sx += step_x
					sy += step_y
				if own_hits > 0 or part_hits > 0:
					var is_give := own_hits >= part_hits
					deal_polygon_added.emit(_lasso_points.duplicate(), is_give)
				else:
					AudioSynth.play_diplo_reject()
					GameBridge.notification_received.emit("info_toast", "Внутри Лассо нет земель вашей страны или партнёра")
			_lasso_points.clear()
			tactical_overlay.queue_redraw()
		return

	if tool_mode == "lasso_poly" or tool_mode == "lasso_arrow":
		if pressed:
			_draft_lasso_active = false
			_draft_lasso_points.clear()
			_drawing_lasso = true
			_lasso_points = PackedVector2Array([cell])
			tactical_overlay.queue_redraw()
		elif _drawing_lasso:
			_drawing_lasso = false
			if _lasso_points.size() >= 2:
				var arrow_m: bool = (tool_mode == "lasso_arrow")
				var preview: Dictionary = GameBridge.sim.call("get_lasso_preview_info", GameBridge.player_country_id, _lasso_points, arrow_m)
				if bool(preview.get("valid", false)):
					_draft_lasso_points = _lasso_points.duplicate()
					_draft_lasso_arrow = arrow_m
					_draft_lasso_active = true
					lasso_draft_ready.emit(preview, _draft_lasso_points, arrow_m)
					AudioSynth.play_click()
				else:
					AudioSynth.play_diplo_reject()
					if str(preview.get("error_reason", "")) == "no_war_targets":
						GameBridge.notification_received.emit("border_blocked", "Внутри контура нет территорий стран, с которыми идёт война. Сначала объявите войну.")
					else:
						GameBridge.notification_received.emit("border_blocked", "Обведите территорию врага для планирования наступления")
			_lasso_points.clear()
			tactical_overlay.queue_redraw()
		return

	if tool_mode == "build_base" and pressed:
		GameBridge.submit_command({
			"action": "build_base",
			"x": cell.x,
			"y": cell.y,
		})
		_refresh_live_caches()
		AudioSynth.play_confirm()
		set_tool_mode("select")
		return

	if tool_mode == "deploy_base_target" and pressed:
		if _deploy_base_id > 0:
			GameBridge.submit_command({
				"action": "deploy_from_base",
				"base_id": _deploy_base_id,
				"unit_ids": _deploy_unit_ids.duplicate(),
				"tx": cell.x,
				"ty": cell.y,
			})
			_deploy_base_id = -1
			_deploy_unit_ids.clear()
			AudioSynth.play_unit_move(cell.x, cell.y)
		set_tool_mode("select")
		return

	if tool_mode == "pick_spawn" and pressed:
		var cid_p: int = GameBridge.sim.call("get_country_at_cell", int(cell.x), int(cell.y))
		var rid_p: int = GameBridge.sim.call("get_region_at_cell", int(cell.x), int(cell.y))
		if cid_p == GameBridge.player_country_id and rid_p > 0:
			selected_region = rid_p
			spawn_region_picked.emit(rid_p)
			AudioSynth.play_confirm()
			set_tool_mode("select")
		else:
			AudioSynth.play_diplo_reject()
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
				if int(u.get("garrison_base_id", 0)) > 0:
					continue
				var upos := Vector2(float(u["x"]), float(u["y"])) * map_scale
				if sel_rect.has_point(upos):
					selected_unit_ids.append(int(u["id"]))
			selected_unit_id = selected_unit_ids[0] if not selected_unit_ids.is_empty() else -1
			_emit_selection_changed()
			if not selected_unit_ids.is_empty():
				AudioSynth.play_click()
			tactical_overlay.queue_redraw()
			return

		var click_screen := get_viewport().get_mouse_position()
		var z_click := maxf(0.35, camera.zoom.x)
		var inv_zc := 1.0 / z_click

		# 0. Check Military Bases -> opens Military Base Garrison & Deployment Dialog!
		for rb in _rendered_bases:
			var bpos: Vector2 = rb["pos"]
			if bpos.distance_to(wpos) <= 18.0 * inv_zc:
				military_base_clicked.emit(int(rb["id"]))
				AudioSynth.play_click()
				return

		# 1. Check player Airbase Wing Badges first!
		for ab in _rendered_airbases:
			if int(ab["country_id"]) != GameBridge.player_country_id:
				continue
			var ab_rect: Rect2 = ab["rect"]
			if ab_rect.grow(4.0 * inv_zc).has_point(wpos):
				var w_units: Array = ab["units"]
				selected_unit_ids.clear()
				for wu in w_units:
					selected_unit_ids.append(int(wu["id"]))
				selected_unit_id = selected_unit_ids[0] if not selected_unit_ids.is_empty() else -1
				_emit_selection_changed()
				unit_stack_clicked.emit(w_units, true, click_screen)
				AudioSynth.play_click()
				tactical_overlay.queue_redraw()
				return

		# 2. Check player Corps Stacks!
		var best_stack: Dictionary = {}
		var best_d := 18.0 * inv_zc
		for st in _rendered_stacks:
			if int(st["country_id"]) != GameBridge.player_country_id:
				continue
			var spos_w: Vector2 = st["pos"]
			var d := spos_w.distance_to(wpos)
			if d < best_d:
				best_d = d
				best_stack = st
		if not best_stack.is_empty():
			var st_units: Array = best_stack["units"]
			selected_unit_ids.clear()
			for su in st_units:
				selected_unit_ids.append(int(su["id"]))
			selected_unit_id = selected_unit_ids[0] if not selected_unit_ids.is_empty() else -1
			_emit_selection_changed()
			unit_stack_clicked.emit(st_units, false, click_screen)
			AudioSynth.play_click()
			tactical_overlay.queue_redraw()
			return

		selected_unit_ids.clear()
		selected_unit_id = -1
		_emit_selection_changed()
		unit_stack_clicked.emit([], false, Vector2.ZERO)
		var cid: int = GameBridge.sim.call("get_country_at_cell", int(cell.x), int(cell.y))
		var rid: int = GameBridge.sim.call("get_region_at_cell", int(cell.x), int(cell.y))
		if cid > 0:
			selected_country = cid
			selected_region = rid
			country_selected.emit(cid, rid)
			AudioSynth.play_click()
			tactical_overlay.queue_redraw()


func select_single_unit(uid: int) -> void:
	selected_unit_ids = [uid]
	selected_unit_id = uid
	_emit_selection_changed()
	tactical_overlay.queue_redraw()


func select_unit_group(uids: Array[int]) -> void:
	selected_unit_ids = uids.duplicate()
	selected_unit_id = selected_unit_ids[0] if not selected_unit_ids.is_empty() else -1
	_emit_selection_changed()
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

	# 2. Currently drawn Lasso preview (or pending draft awaiting force-count confirmation!)
	if _drawing_lasso and _lasso_points.size() >= 2:
		var preview := PackedVector2Array()
		for p in _lasso_points:
			preview.append(p * map_scale)
		var pcol := Color(0.24, 0.92, 0.56, 0.95) if editor_active else (Color(0.28, 0.88, 0.84, 0.96) if tool_mode == "deal_lasso" else Color(0.98, 0.84, 0.24, 0.95))
		if tool_mode != "lasso_arrow" and preview.size() >= 3:
			tactical_overlay.draw_colored_polygon(preview, Color(pcol.r, pcol.g, pcol.b, 0.20))
			preview.append(preview[0])
		tactical_overlay.draw_polyline(preview, pcol, 2.5 * inv_z, false)
	elif _draft_lasso_active and _draft_lasso_points.size() >= 2:
		var dprev := PackedVector2Array()
		for p in _draft_lasso_points:
			dprev.append(p * map_scale)
		var pulse_d := 0.72 + 0.28 * sin(_time_sec * 5.0)
		var dcol := Color(0.98, 0.76, 0.22, pulse_d)
		if not _draft_lasso_arrow and dprev.size() >= 3:
			tactical_overlay.draw_colored_polygon(dprev, Color(0.98, 0.62, 0.18, 0.18))
			dprev.append(dprev[0])
		tactical_overlay.draw_polyline(dprev, dcol, 2.6 * inv_z, false)
		if _draft_lasso_arrow and dprev.size() >= 2:
			var tip_d := dprev[dprev.size() - 1]
			var prv_d := dprev[dprev.size() - 2]
			var dir_d := (tip_d - prv_d).normalized()
			var prp_d := Vector2(-dir_d.y, dir_d.x)
			var hd_d := PackedVector2Array([tip_d, tip_d - dir_d * 14.0 * inv_z + prp_d * 7.0 * inv_z, tip_d - dir_d * 14.0 * inv_z - prp_d * 7.0 * inv_z])
			tactical_overlay.draw_colored_polygon(hd_d, dcol)

	# 2b. Territory Deal 2-Color Map Highlights (Cyan/Emerald = GIVE, Gold/Orange = TAKE)
	if not _deal_give_polygons.is_empty() or not _deal_take_polygons.is_empty() or not _deal_give_regions.is_empty() or not _deal_take_regions.is_empty():
		var pulse_td := 0.78 + 0.22 * sin(_time_sec * 4.5)
		var give_col := Color(0.18, 0.88, 0.78, pulse_td)
		var take_col := Color(0.98, 0.74, 0.22, pulse_td)
		for gp in _deal_give_polygons:
			var sc_gp := PackedVector2Array()
			for pt in gp:
				sc_gp.append(Vector2(pt) * map_scale)
			if sc_gp.size() >= 3:
				tactical_overlay.draw_colored_polygon(sc_gp, Color(0.16, 0.82, 0.74, 0.26))
				sc_gp.append(sc_gp[0])
				tactical_overlay.draw_polyline(sc_gp, give_col, 2.8 * inv_z, false)
		for tp in _deal_take_polygons:
			var sc_tp := PackedVector2Array()
			for pt in tp:
				sc_tp.append(Vector2(pt) * map_scale)
			if sc_tp.size() >= 3:
				tactical_overlay.draw_colored_polygon(sc_tp, Color(0.98, 0.70, 0.18, 0.26))
				sc_tp.append(sc_tp[0])
				tactical_overlay.draw_polyline(sc_tp, take_col, 2.8 * inv_z, false)
		if not _deal_give_regions.is_empty() or not _deal_take_regions.is_empty():
			var give_set: Dictionary = {}
			for r_g in _deal_give_regions:
				give_set[r_g] = true
			var take_set: Dictionary = {}
			for r_t in _deal_take_regions:
				take_set[r_t] = true
			for reg in _regions_cache:
				var rid_h := int(reg.get("id", 0))
				var is_g := give_set.has(rid_h)
				var is_t := take_set.has(rid_h)
				if not is_g and not is_t:
					continue
				var rpos_h := Vector2(float(reg["x"]), float(reg["y"])) * map_scale
				var hcol := give_col if is_g else take_col
				var rad_h := 20.0 * inv_z
				tactical_overlay.draw_circle(rpos_h, rad_h, Color(hcol.r, hcol.g, hcol.b, 0.28))
				tactical_overlay.draw_arc(rpos_h, rad_h, 0.0, TAU, 28, hcol, 2.6 * inv_z)
				tactical_overlay.draw_arc(rpos_h, rad_h * 0.55, 0.0, TAU, 20, Color(1.0, 1.0, 1.0, 0.78), 1.4 * inv_z)

	# 3. Nuclear / Military Base / Deployment targeting reticles
	if tool_mode == "nuke_tac" or tool_mode == "nuke_strat":
		var mp := get_global_mouse_position()
		var sc := maxf(0.5, float(grid_size.x) / 1536.0)
		var rad := (16.0 if tool_mode == "nuke_strat" else 9.0) * sc * map_scale
		tactical_overlay.draw_circle(mp, rad, Color(0.96, 0.20, 0.18, 0.18))
		tactical_overlay.draw_arc(mp, rad, 0.0, TAU, 36, Color(0.98, 0.82, 0.18, 0.95), 2.0 * inv_z)
	elif tool_mode == "build_base":
		var mp := get_global_mouse_position()
		var mc := _screen_to_cell(mp)
		var mcid: int = GameBridge.sim.call("get_country_at_cell", int(mc.x), int(mc.y)) if GameBridge.sim != null else 0
		var valid_b := (mcid == GameBridge.player_country_id)
		if not valid_b and mcid > 0 and GameBridge.sim != null:
			var ci_m: Dictionary = GameBridge.sim.call("get_country_info", mcid)
			valid_b = bool(ci_m.get("ally_with_player", false))
		var rcol := Color(0.26, 0.92, 0.56, 0.95) if valid_b else Color(0.96, 0.30, 0.26, 0.95)
		tactical_overlay.draw_circle(mp, 16.0 * inv_z, Color(rcol.r, rcol.g, rcol.b, 0.20))
		tactical_overlay.draw_arc(mp, 16.0 * inv_z, 0.0, TAU, 28, rcol, 2.0 * inv_z)
		var btex_p: Texture2D = _city_sprites.get("military_base", null)
		if btex_p != null:
			var bsz := 32.0 * inv_z
			tactical_overlay.draw_texture_rect(btex_p, Rect2(mp - Vector2(bsz * 0.5, bsz * 0.42), Vector2(bsz, bsz * 0.81)), false, Color(1.0, 1.0, 1.0, 0.85))
	elif tool_mode == "deploy_base_target":
		var mp := get_global_mouse_position()
		tactical_overlay.draw_circle(mp, 13.0 * inv_z, Color(0.98, 0.78, 0.24, 0.22))
		tactical_overlay.draw_arc(mp, 13.0 * inv_z, 0.0, TAU, 24, Color(0.98, 0.82, 0.28, 0.96), 2.0 * inv_z)

	# 3b. Clean Megacity & Capital Architecture ONLY at strong zoom (z >= 2.60) — ZERO grey dome spam!
	if z >= 2.60 and not _regions_cache.is_empty():
		var city_tex_cap: Texture2D = _city_sprites.get("city_capital_palace", null)
		var city_tex_metro: Texture2D = _city_sprites.get("city_metro_cluster", null)
		var drawn_cities_px := 0
		for reg in _regions_cache:
			if drawn_cities_px >= 64:
				break
			var is_cap := bool(reg.get("is_capital", false))
			var pop_r := int(reg.get("population", 0))
			if not is_cap and pop_r < 1500000:
				continue
			var rpos := Vector2(float(reg["x"]), float(reg["y"])) * map_scale
			if not cam_rect.has_point(rpos):
				continue
			drawn_cities_px += 1
			var base_px := clampf((24.0 if is_cap else 18.0) + (z - 2.60) * 4.5, 18.0, 38.0)
			var w_sz := base_px * inv_z
			var h_sz := w_sz * 0.76
			var tex_use: Texture2D = city_tex_cap if is_cap else city_tex_metro
			if tex_use != null:
				tactical_overlay.draw_texture_rect(tex_use, Rect2(rpos - Vector2(w_sz * 0.5, h_sz * 0.62), Vector2(w_sz, h_sz)), false)

	# 3c. Built & Under-Construction 2.5D Military Bases (with flag chip & garrison counter!)
	_rendered_bases.clear()
	var base_tex: Texture2D = _city_sprites.get("military_base", null)
	if _battle_font == null:
		_battle_font = IconLibrary.get_mono_font(true)
	for mb in _bases_cache:
		var bpos := Vector2(float(mb.get("x", 0.0)), float(mb.get("y", 0.0))) * map_scale
		if not cam_rect.has_point(bpos):
			continue
		var bid := int(mb.get("id", 0))
		var b_own := int(mb.get("owner_id", 0))
		var b_left := int(mb.get("build_days_left", 0))
		var b_tot := maxi(1, int(mb.get("total_build_days", 5)))
		var g_cnt := int(mb.get("garrison_count", 0))
		var g_cap := int(mb.get("capacity", 15))
		_rendered_bases.append({"id": bid, "owner_id": b_own, "pos": bpos, "build_days_left": b_left, "name": str(mb.get("name", ""))})

		var bw := clampf(28.0 + (z - 1.0) * 3.0, 26.0, 40.0) * inv_z
		var bh := bw * 0.81
		var is_mine_b := (b_own == GameBridge.player_country_id)
		var ring_b := Color(0.32, 0.80, 1.0, 0.95) if is_mine_b else Color(0.94, 0.42, 0.36, 0.90)
		tactical_overlay.draw_arc(Vector2(bpos.x, bpos.y + bh * 0.24), bw * 0.46, 0.0, TAU, 20, Color(ring_b.r, ring_b.g, ring_b.b, 0.55), 1.4 * inv_z)
		if base_tex != null:
			var tint_b := Color(0.85, 0.92, 1.0, 0.65) if b_left > 0 else Color.WHITE
			tactical_overlay.draw_texture_rect(base_tex, Rect2(bpos - Vector2(bw * 0.5, bh * 0.52), Vector2(bw, bh)), false, tint_b)
		if _country_flags.has(b_own):
			var fl_w := 11.0 * inv_z
			var fl_h := 7.0 * inv_z
			var fl_p := bpos + Vector2(-bw * 0.48, -bh * 0.52)
			tactical_overlay.draw_rect(Rect2(fl_p - Vector2(0.8 * inv_z, 0.8 * inv_z), Vector2(fl_w + 1.6 * inv_z, fl_h + 1.6 * inv_z)), Color(0.05, 0.07, 0.11, 0.94), true)
			tactical_overlay.draw_texture_rect(_country_flags[b_own], Rect2(fl_p, Vector2(fl_w, fl_h)), false)

		if b_left > 0:
			var pb_w := 28.0 * inv_z
			var pb_h := 4.0 * inv_z
			var pb_p := Vector2(bpos.x - pb_w * 0.5, bpos.y + bh * 0.44)
			var frac_b := clampf(float(b_tot - b_left) / float(b_tot), 0.1, 1.0)
			tactical_overlay.draw_rect(Rect2(pb_p, Vector2(pb_w, pb_h)), Color(0.06, 0.08, 0.12, 0.95), true)
			tactical_overlay.draw_rect(Rect2(pb_p, Vector2(pb_w * frac_b, pb_h)), Color(0.98, 0.78, 0.26, 0.98), true)
		else:
			var g_txt := "%d/%d" % [g_cnt, g_cap]
			var gp_w := (10.0 + float(g_txt.length()) * 5.8) * inv_z
			var gp_h := 13.0 * inv_z
			var gp_p := Vector2(bpos.x - gp_w * 0.5, bpos.y + bh * 0.36)
			tactical_overlay.draw_rect(Rect2(gp_p, Vector2(gp_w, gp_h)), Color(0.05, 0.09, 0.15, 0.95), true)
			tactical_overlay.draw_rect(Rect2(gp_p, Vector2(gp_w, gp_h)), ring_b, false, 1.0 * inv_z)
			tactical_overlay.draw_set_transform(gp_p + Vector2(4.0 * inv_z, 10.0 * inv_z), 0.0, Vector2(inv_z, inv_z))
			tactical_overlay.draw_string(_battle_font, Vector2.ZERO, g_txt, HORIZONTAL_ALIGNMENT_LEFT, -1, 9, Color(0.84, 0.96, 1.0))
			tactical_overlay.draw_set_transform(Vector2.ZERO, 0.0, Vector2.ONE)

	# 3d. Fading Battlefield Wrecks / Craters after real unit destruction (drawn beneath active units)
	if _battle_font == null:
		_battle_font = IconLibrary.get_mono_font(true)
	for wr in _vfx_wrecks:
		var wp: Vector2 = wr["pos"]
		if not cam_rect.has_point(wp):
			continue
		var frac := clampf(float(wr["t"]) / maxf(0.1, float(wr["dur"])), 0.0, 1.0)
		var alpha := (1.0 - frac) * 0.78
		var r_cr := (5.2 if bool(wr["armored"]) else 3.8) * inv_z
		tactical_overlay.draw_circle(wp, r_cr, Color(0.10, 0.09, 0.09, alpha * 0.82))
		tactical_overlay.draw_arc(wp, r_cr * 1.08, 0.0, TAU, 12, Color(0.34, 0.24, 0.16, alpha * 0.65), 1.0 * inv_z)
		var sm_off := Vector2(sin(_time_sec * 2.2 + wp.x) * 2.5 * inv_z, -(3.0 + frac * 11.0) * inv_z)
		tactical_overlay.draw_circle(wp + sm_off, (2.2 + frac * 3.0) * inv_z, Color(0.24, 0.25, 0.28, alpha * 0.55))

	# 4. Viewport-Culled 2.5D Isometric Units with Honest Tight Same-Tile Stacking & Smooth Interpolation!
	var sel_lookup: Dictionary = {}
	for sid in selected_unit_ids:
		sel_lookup[sid] = true

	_rendered_stacks.clear()
	_rendered_airbases.clear()

	# HONEST STACKING: xN merges ONLY units truly occupying the SAME tight tile (<= 1.65 cell radius),
	# same owner, same unit class, and same motion state (stationary vs moving) — ZERO tank-spilling or ghost clones!
	var tight_tile := maxf(1.65 * map_scale, 2.2)
	var air_cell := clampf(26.0 * inv_z, 8.0, 48.0)
	var stack_buckets: Dictionary = {}
	var air_buckets: Dictionary = {}

	for u in _units_cache:
		# Units garrisoned inside a Military Base are cleanly hidden from open map!
		if int(u.get("garrison_base_id", 0)) > 0:
			continue
		var uid := int(u["id"])
		var pos: Vector2 = _unit_vis[uid]["pos"] if _unit_vis.has(uid) else (Vector2(float(u["x"]), float(u["y"])) * map_scale)
		# Strict Viewport Culling — zero work for units off-screen!
		if not cam_rect.has_point(pos):
			continue
		var cid := int(u["country_id"])
		var dom := int(u.get("domain", 0))
		var utype := str(u.get("type", "infantry"))
		var cstate := int(u.get("combat_state", 0))
		var in_cbt := bool(u.get("in_combat", false))
		var tpos := Vector2(float(u.get("tx", u["x"])), float(u.get("ty", u["y"]))) * map_scale

		# Idle aviation/UAV stays docked at city airbase (compact side wing badge), flying out ONLY on mission/combat!
		var is_air_parked: bool = (dom == 1 and not in_cbt and pos.distance_to(tpos) <= 2.8 * map_scale)
		if is_air_parked:
			var ak := "%d|%d|%d" % [cid, int(floor(pos.x / air_cell)), int(floor(pos.y / air_cell))]
			if not air_buckets.has(ak):
				air_buckets[ak] = {"country_id": cid, "sum_pos": Vector2.ZERO, "units": [], "any_sel": false}
			var ab: Dictionary = air_buckets[ak]
			ab["sum_pos"] = (ab["sum_pos"] as Vector2) + pos
			(ab["units"] as Array).append(u)
			if sel_lookup.has(uid):
				ab["any_sel"] = true
			continue

		# Separate stationary (0) vs moving/fighting (1) vs routing (2) so splitting 5 of 40 tanks detaches IMMEDIATELY!
		var mot_grp := 2 if cstate == 4 else (0 if (cstate == 0 and pos.distance_to(tpos) <= 1.2 * map_scale) else 1)
		var sk := "%d|%s|%d|%d|%d" % [cid, utype, mot_grp, int(floor(pos.x / tight_tile)), int(floor(pos.y / tight_tile))]
		if not stack_buckets.has(sk):
			stack_buckets[sk] = {
				"country_id": cid,
				"domain": dom,
				"type": utype,
				"sum_pos": Vector2.ZERO,
				"units": [],
				"lead_unit": u,
				"hp_sum": 0.0,
				"org_sum": 0.0,
				"any_sel": false,
				"any_cbt": false,
				"any_enc": false,
				"any_routing": false,
			}
		var sb: Dictionary = stack_buckets[sk]
		sb["sum_pos"] = (sb["sum_pos"] as Vector2) + pos
		(sb["units"] as Array).append(u)
		sb["hp_sum"] = float(sb["hp_sum"]) + clampf(float(u["hp"]) / maxf(1.0, float(u["max_hp"])), 0.0, 1.0)
		sb["org_sum"] = float(sb["org_sum"]) + clampf(float(u.get("org", 100.0)) / maxf(1.0, float(u.get("max_org", 100.0))), 0.0, 1.0)
		if sel_lookup.has(uid):
			sb["any_sel"] = true
		if in_cbt or int(u.get("target_unit_id", 0)) > 0:
			sb["any_cbt"] = true
		if bool(u.get("encircled", false)):
			sb["any_enc"] = true
		if cstate == 4:
			sb["any_routing"] = true

	# 4a. Draw Compact Airbase Wing Badges beside cities (NEVER piled over city names!)
	var wing_tex: Texture2D = _city_sprites.get("airbase_wing", null)
	for ak: String in air_buckets.keys():
		var ab: Dictionary = air_buckets[ak]
		var w_units: Array = ab["units"]
		var w_cnt := w_units.size()
		var cid := int(ab["country_id"])
		var is_mine := (cid == GameBridge.player_country_id)
		var is_sel := bool(ab["any_sel"])
		var base_pos: Vector2 = (ab["sum_pos"] as Vector2) / float(maxi(1, w_cnt))
		var badge_w := 32.0 * inv_z
		var badge_h := 16.0 * inv_z
		var b_center := base_pos + Vector2(22.0 * inv_z, -14.0 * inv_z)
		var b_rect := Rect2(b_center - Vector2(badge_w * 0.5, badge_h * 0.5), Vector2(badge_w, badge_h))
		_rendered_airbases.append({"country_id": cid, "rect": b_rect, "units": w_units})

		var c_col: Color = _country_colors.get(cid, Color(0.32, 0.85, 0.54) if is_mine else Color(0.92, 0.36, 0.34))
		var border_c := Color(0.98, 0.88, 0.28, 1.0) if is_sel else Color(c_col.r, c_col.g, c_col.b, 0.92)
		tactical_overlay.draw_rect(b_rect, Color(0.05, 0.08, 0.13, 0.92), true)
		tactical_overlay.draw_rect(Rect2(b_rect.position, Vector2(2.6 * inv_z, badge_h)), c_col, true)
		tactical_overlay.draw_rect(b_rect, border_c, false, (1.6 if is_sel else 1.0) * inv_z)
		if wing_tex != null:
			tactical_overlay.draw_texture_rect(wing_tex, Rect2(b_rect.position + Vector2(4.0 * inv_z, 2.0 * inv_z), Vector2(14.0 * inv_z, 12.0 * inv_z)), false)
		tactical_overlay.draw_set_transform(b_rect.position + Vector2(19.0 * inv_z, 12.0 * inv_z), 0.0, Vector2(inv_z, inv_z))
		tactical_overlay.draw_string(_battle_font, Vector2.ZERO, str(w_cnt), HORIZONTAL_ALIGNMENT_LEFT, -1, 10, Color(0.92, 0.96, 1.0))
		tactical_overlay.draw_set_transform(Vector2.ZERO, 0.0, Vector2.ONE)

	# 4b. Draw Compact 2.5D Isometric Units Directly Engaging Unit-vs-Unit (ZERO Floating Battle Circles!)
	var unit_screen_sz := clampf(26.0 + (z - 1.0) * 3.2, 24.0, 36.0)
	var u_world_sz := unit_screen_sz * inv_z
	var u_half := u_world_sz * 0.5
	var mouse_w := get_global_mouse_position()

	for sk: String in stack_buckets.keys():
		var sb: Dictionary = stack_buckets[sk]
		var st_units: Array = sb["units"]
		var cnt := st_units.size()
		var lead: Dictionary = sb["lead_unit"]
		var uid := int(lead["id"])
		var cid := int(sb["country_id"])
		var utype := str(sb["type"])
		var is_mine := (cid == GameBridge.player_country_id)
		var is_sel := bool(sb["any_sel"])
		var in_cbt := bool(sb["any_cbt"])
		var is_routing := bool(sb["any_routing"])
		var pos: Vector2 = (sb["sum_pos"] as Vector2) / float(maxi(1, cnt))
		var tpos := Vector2(float(lead.get("tx", lead["x"])), float(lead.get("ty", lead["y"]))) * map_scale

		_rendered_stacks.append({"country_id": cid, "pos": pos, "units": st_units})

		# Facing & recoil/hit-flash strictly from authoritative simulation + smooth VFX
		var vs: Dictionary = _unit_vis.get(uid, {})
		var facing: Vector2 = vs.get("facing", Vector2.RIGHT)
		var recoil_px: float = float(vs.get("recoil", 0.0))
		var hit_flash: float = float(vs.get("hit_flash", 0.0))
		var draw_pos := pos - facing * (recoil_px * inv_z)

		# Real target_unit_id position for direct fire line!
		var tgt_uid := int(lead.get("target_unit_id", 0))
		var has_real_tgt := false
		var tgt_wpos := Vector2.ZERO
		if tgt_uid > 0:
			if _unit_vis.has(tgt_uid):
				tgt_wpos = _unit_vis[tgt_uid]["pos"]
				has_real_tgt = true
			elif _units_by_id.has(tgt_uid):
				var tu: Dictionary = _units_by_id[tgt_uid]
				tgt_wpos = Vector2(float(tu["x"]), float(tu["y"])) * map_scale
				has_real_tgt = true

		# Movement vector for player's selected units, or muted crimson-gray retreat arrow for ROUTING units!
		if is_routing and pos.distance_to(tpos) > 3.5 * inv_z:
			var rdir := (tpos - pos).normalized()
			var r_end := pos + rdir * minf(pos.distance_to(tpos), 28.0 * inv_z)
			var r_col := Color(0.76, 0.34, 0.34, 0.80)
			tactical_overlay.draw_line(pos, r_end, r_col, 1.5 * inv_z)
			var perp := Vector2(-rdir.y, rdir.x)
			tactical_overlay.draw_line(r_end, r_end - rdir * 5.0 * inv_z + perp * 3.2 * inv_z, r_col, 1.4 * inv_z)
			tactical_overlay.draw_line(r_end, r_end - rdir * 5.0 * inv_z - perp * 3.2 * inv_z, r_col, 1.4 * inv_z)
		elif is_sel and is_mine and pos.distance_to(tpos) > 4.0 * inv_z:
			tactical_overlay.draw_line(pos, tpos, Color(0.32, 0.92, 0.58, 0.88), 1.8 * inv_z)
			tactical_overlay.draw_circle(tpos, 3.4 * inv_z, Color(0.32, 0.92, 0.58, 0.95))

		# Thin dashed targeting line to actual engaged enemy unit when selected, hovered, or zoomed in!
		var is_hovered_u := (pos.distance_to(mouse_w) <= u_world_sz * 0.9)
		if has_real_tgt and (is_sel or is_hovered_u or z >= 2.2):
			tactical_overlay.draw_dashed_line(draw_pos, tgt_wpos, Color(0.98, 0.56, 0.22, 0.52 if not is_sel else 0.78), 1.0 * inv_z, 4.0 * inv_z)

		var c_col: Color = _country_colors.get(cid, Color(0.32, 0.85, 0.54) if is_mine else Color(0.92, 0.36, 0.34))
		var ring_col := Color(0.98, 0.88, 0.28, 0.98) if is_sel else (Color(0.74, 0.36, 0.36, 0.86) if is_routing else (Color(0.98, 0.52, 0.16, 0.92) if in_cbt else Color(c_col.r, c_col.g, c_col.b, 0.82)))

		if is_sel or in_cbt:
			tactical_overlay.draw_arc(Vector2(draw_pos.x, draw_pos.y + u_half * 0.42), u_half * 0.62, 0.0, TAU, 20, ring_col, (2.0 if is_sel else 1.35) * inv_z)

		# Draw 2.5D Isometric Miniature with recoil offset, hit flash & routing desaturation
		var tint := Color(0.72, 0.62, 0.62, 0.86) if is_routing else (Color(1.0 + hit_flash * 0.55, 1.0 + hit_flash * 0.35, 1.0 - hit_flash * 0.15, 1.0) if hit_flash > 0.05 else Color.WHITE)
		var is_rot_air := (utype == "fighter" or utype == "bomber" or utype == "uav")
		if _unit_sprites.has(utype):
			var stex: Texture2D = _unit_sprites[utype]
			if is_rot_air:
				var ang := atan2(facing.y, facing.x)
				tactical_overlay.draw_set_transform(draw_pos, ang, Vector2.ONE)
				tactical_overlay.draw_texture_rect(stex, Rect2(-u_half, -u_half, u_world_sz, u_world_sz), false, tint)
				tactical_overlay.draw_set_transform(Vector2.ZERO, 0.0, Vector2.ONE)
			elif facing.x < -0.15:
				tactical_overlay.draw_set_transform(draw_pos, 0.0, Vector2(-1.0, 1.0))
				tactical_overlay.draw_texture_rect(stex, Rect2(-u_half, -u_half, u_world_sz, u_world_sz), false, tint)
				tactical_overlay.draw_set_transform(Vector2.ZERO, 0.0, Vector2.ONE)
			else:
				tactical_overlay.draw_texture_rect(stex, Rect2(draw_pos.x - u_half, draw_pos.y - u_half, u_world_sz, u_world_sz), false, tint)

		# Small crisp country flag chip (top-left)
		var fl_w := 11.0 * inv_z
		var fl_h := 7.0 * inv_z
		var fl_pos := draw_pos + Vector2(-u_half * 0.95, -u_half * 0.88)
		if _country_flags.has(cid):
			tactical_overlay.draw_rect(Rect2(fl_pos - Vector2(0.8 * inv_z, 0.8 * inv_z), Vector2(fl_w + 1.6 * inv_z, fl_h + 1.6 * inv_z)), Color(0.05, 0.07, 0.11, 0.92), true)
			tactical_overlay.draw_texture_rect(_country_flags[cid], Rect2(fl_pos, Vector2(fl_w, fl_h)), false)

		# Individual HP (green -> yellow -> red) + Organization (cyan/white) micro-bars on EVERY unit (when zoomed/selected/fighting)
		var hp_frac := clampf(float(sb["hp_sum"]) / float(maxi(1, cnt)), 0.0, 1.0)
		var org_frac := clampf(float(sb["org_sum"]) / float(maxi(1, cnt)), 0.0, 1.0)
		if is_sel or in_cbt or is_routing or hp_frac < 0.98 or z >= 1.15:
			var bar_w := maxf(20.0 * inv_z, u_world_sz * 0.78)
			var bar_h := 2.4 * inv_z
			var bar_pos := Vector2(draw_pos.x - bar_w * 0.5, draw_pos.y + u_half * 0.72)
			var hp_col := Color(0.24, 0.92, 0.48) if hp_frac > 0.55 else (Color(0.96, 0.80, 0.24) if hp_frac > 0.28 else Color(0.96, 0.26, 0.22))
			tactical_overlay.draw_rect(Rect2(bar_pos - Vector2(0.7 * inv_z, 0.7 * inv_z), Vector2(bar_w + 1.4 * inv_z, bar_h * 2.0 + 2.0 * inv_z)), Color(0.04, 0.06, 0.10, 0.92), true)
			tactical_overlay.draw_rect(Rect2(bar_pos, Vector2(bar_w * hp_frac, bar_h)), hp_col, true)
			tactical_overlay.draw_rect(Rect2(bar_pos + Vector2(0.0, bar_h + 0.7 * inv_z), Vector2(bar_w * org_frac, bar_h * 0.74)), Color(0.42, 0.84, 1.0) if not is_routing else Color(0.78, 0.36, 0.36), true)

		# Damaged vehicle dark rising smoke plume when HP < 40%!
		if hp_frac < 0.40 and z >= 1.1:
			var sm_ph := fmod(_time_sec * 1.4 + float(uid) * 0.37, 1.0)
			var sm_p := draw_pos + Vector2(sin(_time_sec * 3.0 + float(uid)) * 2.0 * inv_z, -(3.0 + sm_ph * 12.0) * inv_z)
			tactical_overlay.draw_circle(sm_p, (1.8 + sm_ph * 3.2) * inv_z, Color(0.22, 0.24, 0.28, (1.0 - sm_ph) * 0.52))

		# Honest Tight-Tile Stack Counter Pill ("x8") ONLY for co-located identical-class units
		if cnt > 1:
			var tag_txt := "x%d" % cnt
			var pill_w := (10.0 + float(tag_txt.length()) * 6.2) * inv_z
			var pill_h := 13.0 * inv_z
			var pill_pos := Vector2(draw_pos.x + u_half * 0.22, draw_pos.y + u_half * 0.16)
			tactical_overlay.draw_rect(Rect2(pill_pos, Vector2(pill_w, pill_h)), Color(0.05, 0.08, 0.14, 0.95), true)
			tactical_overlay.draw_rect(Rect2(pill_pos, Vector2(pill_w, pill_h)), ring_col, false, 1.1 * inv_z)
			tactical_overlay.draw_set_transform(pill_pos + Vector2(3.5 * inv_z, 10.0 * inv_z), 0.0, Vector2(inv_z, inv_z))
			tactical_overlay.draw_string(_battle_font, Vector2.ZERO, tag_txt, HORIZONTAL_ALIGNMENT_LEFT, -1, 10, Color(0.98, 0.96, 0.84))
			tactical_overlay.draw_set_transform(Vector2.ZERO, 0.0, Vector2.ONE)

		# Encircled warning diamond
		if bool(sb["any_enc"]):
			var wc := draw_pos + Vector2(u_half * 0.78, -u_half * 0.72)
			var dr := 3.5 * inv_z
			var dia := PackedVector2Array([wc + Vector2(0, -dr), wc + Vector2(dr, 0), wc + Vector2(0, dr), wc + Vector2(-dr, 0)])
			tactical_overlay.draw_colored_polygon(dia, Color(0.98, 0.72, 0.14))

	# 4b. Synchronized Direct-Fire Tracers, Muzzle Flashes, Artillery Arcs & Explosions (Capped & Viewport-Culled!)
	for tr in _vfx_tracers:
		var p0: Vector2 = tr["from"]
		var p1: Vector2 = tr["to"]
		if not (cam_rect.has_point(p0) or cam_rect.has_point(p1)):
			continue
		var frac := clampf(float(tr["t"]) / maxf(0.05, float(tr["dur"])), 0.0, 1.0)
		var wt := int(tr["wtype"])
		var dir := (p1 - p0).normalized() if p0.distance_squared_to(p1) > 0.01 else Vector2.RIGHT
		var muzzle := p0 + dir * (u_half * 0.55)

		# Muzzle flash at shooter barrel during first 28% of shot
		if frac < 0.28:
			var mf_r := (2.6 if wt <= 1 else (4.4 if wt == 2 else 5.2)) * (1.0 - frac * 2.2) * inv_z
			if mf_r > 0.4 * inv_z:
				tactical_overlay.draw_circle(muzzle, mf_r * 1.45, Color(1.0, 0.56, 0.14, 0.58))
				tactical_overlay.draw_circle(muzzle, mf_r * 0.75, Color(1.0, 0.97, 0.82, 0.96))

		if wt == 3 or wt == 4:
			# Parabolic artillery / MLRS shell arc from second line!
			var arc_h := clampf(p0.distance_to(p1) * 0.34, 8.0 * inv_z, 42.0 * inv_z)
			var head_p := muzzle.lerp(p1, frac) + Vector2(0.0, -sin(frac * PI) * arc_h)
			var tail_f := maxf(0.0, frac - 0.20)
			var tail_p := muzzle.lerp(p1, tail_f) + Vector2(0.0, -sin(tail_f * PI) * arc_h)
			var col_sh := Color(1.0, 0.62, 0.18, 0.95) if wt == 3 else Color(1.0, 0.38, 0.20, 0.96)
			tactical_overlay.draw_line(tail_p, head_p, col_sh, (2.0 if wt == 4 else 1.7) * inv_z)
			tactical_overlay.draw_circle(head_p, 2.2 * inv_z, Color(1.0, 0.96, 0.82, 0.98))
		else:
			# Direct-fire rifle / MG / autocannon / tank cannon tracer streak!
			var tail_f := maxf(0.0, frac - (0.28 if wt <= 1 else 0.22))
			var head_p := muzzle.lerp(p1, frac)
			var tail_p := muzzle.lerp(p1, tail_f)
			var col_tr := Color(1.0, 0.92, 0.64, 0.90) if wt == 0 else (Color(1.0, 0.82, 0.32, 0.94) if wt == 1 else Color(1.0, 0.58, 0.16, 0.98))
			var wid := (1.1 if wt == 0 else (1.5 if wt == 1 else 2.1)) * inv_z
			tactical_overlay.draw_line(tail_p, head_p, col_tr, wid)
			if wt == 2:
				tactical_overlay.draw_circle(head_p, 1.9 * inv_z, Color(1.0, 0.96, 0.80, 0.98))

	for ex in _vfx_explosions:
		var ep: Vector2 = ex["pos"]
		if not cam_rect.has_point(ep):
			continue
		var frac := clampf(float(ex["t"]) / maxf(0.05, float(ex["dur"])), 0.0, 1.0)
		var sz := float(ex["size"])
		var is_kill := bool(ex["kill"])
		var inv_f := 1.0 - frac
		var r_out := (3.5 + frac * 7.5) * sz * inv_z
		tactical_overlay.draw_circle(ep, r_out, Color(1.0, 0.44, 0.12, inv_f * (0.68 if is_kill else 0.45)))
		tactical_overlay.draw_circle(ep, r_out * 0.52, Color(1.0, 0.94, 0.72, inv_f * 0.92))
		if is_kill or sz >= 1.0:
			tactical_overlay.draw_arc(ep, r_out * 1.25, 0.0, TAU, 16, Color(0.98, 0.68, 0.24, inv_f * 0.72), 1.3 * inv_z)
			var sm_p := ep + Vector2(0.0, -frac * 8.5 * inv_z)
			tactical_overlay.draw_circle(sm_p, (2.2 + frac * 4.5) * sz * inv_z, Color(0.35, 0.36, 0.40, inv_f * 0.48))

	# 4b-2. City & Base Spawn Exit Queue Badges ("Выход: N") drawn ABOVE units so always 100% readable!
	for sq in _spawn_badges_cache:
		var sq_cnt := int(sq.get("count", 0))
		if sq_cnt <= 0:
			continue
		var sq_pos := Vector2(float(sq.get("x", 0.0)), float(sq.get("y", 0.0))) * map_scale
		if not cam_rect.has_point(sq_pos):
			continue
		var sq_txt := "Выход: %d" % sq_cnt
		var sq_w := (12.0 + float(sq_txt.length()) * 5.8) * inv_z
		var sq_h := 15.0 * inv_z
		var sq_p := sq_pos + Vector2(-sq_w * 0.5, -32.0 * inv_z)
		tactical_overlay.draw_rect(Rect2(sq_p, Vector2(sq_w, sq_h)), Color(0.04, 0.08, 0.15, 0.96), true)
		tactical_overlay.draw_rect(Rect2(sq_p, Vector2(sq_w, sq_h)), Color(0.34, 0.84, 1.0, 0.95), false, 1.1 * inv_z)
		tactical_overlay.draw_set_transform(sq_p + Vector2(5.5 * inv_z, 11.0 * inv_z), 0.0, Vector2(inv_z, inv_z))
		tactical_overlay.draw_string(_battle_font, Vector2.ZERO, sq_txt, HORIZONTAL_ALIGNMENT_LEFT, -1, 9, Color(0.88, 0.97, 1.0))
		tactical_overlay.draw_set_transform(Vector2.ZERO, 0.0, Vector2.ONE)

	# 4c. LMB Drag Unit Box Selection Frame
	if _box_dragging:
		var bmin := Vector2(minf(_box_start_world.x, _box_end_world.x), minf(_box_start_world.y, _box_end_world.y))
		var bmax := Vector2(maxf(_box_start_world.x, _box_end_world.x), maxf(_box_start_world.y, _box_end_world.y))
		var srect := Rect2(bmin, bmax - bmin)
		tactical_overlay.draw_rect(srect, Color(0.24, 0.90, 0.56, 0.16), true)
		tactical_overlay.draw_rect(srect, Color(0.32, 0.96, 0.62, 0.92), false, 1.6 * inv_z)

	# 5. Live Co-op Teammate Cursors & Selection Boxes (same country)
	if GameBridge.is_multiplayer and not GameBridge.coop_cursors.is_empty():
		if _battle_font == null:
			_battle_font = IconLibrary.get_mono_font(true)
		var ally_col := Color(0.24, 0.90, 1.0, 0.96)
		for cpid_k in GameBridge.coop_cursors.keys():
			var cd: Dictionary = GameBridge.coop_cursors[cpid_k]
			if int(cd.get("country_id", 0)) != GameBridge.player_country_id:
				continue
			var cpos := Vector2(float(cd.get("x", 0.0)), float(cd.get("y", 0.0))) * map_scale
			var cnick := str(cd.get("nickname", "Союзник"))
			if bool(cd.get("box_active", false)):
				var p_a := Vector2(float(cd.get("bx0", 0.0)), float(cd.get("by0", 0.0))) * map_scale
				var p_b := Vector2(float(cd.get("bx1", 0.0)), float(cd.get("by1", 0.0))) * map_scale
				var cmin := Vector2(minf(p_a.x, p_b.x), minf(p_a.y, p_b.y))
				var cmax := Vector2(maxf(p_a.x, p_b.x), maxf(p_a.y, p_b.y))
				var crect := Rect2(cmin, cmax - cmin)
				tactical_overlay.draw_rect(crect, Color(0.22, 0.86, 1.0, 0.14), true)
				tactical_overlay.draw_rect(crect, ally_col, false, 1.6 * inv_z)
			if cam_rect.has_point(cpos):
				var cr := 7.0 * inv_z
				tactical_overlay.draw_line(cpos + Vector2(-cr, 0), cpos + Vector2(cr, 0), ally_col, 1.8 * inv_z)
				tactical_overlay.draw_line(cpos + Vector2(0, -cr), cpos + Vector2(0, cr), ally_col, 1.8 * inv_z)
				tactical_overlay.draw_arc(cpos, cr * 0.72, 0.0, TAU, 16, ally_col, 1.4 * inv_z)
				var pw := (14.0 + float(cnick.length()) * 6.8) * inv_z
				var ph := 16.0 * inv_z
				var pp := cpos + Vector2(10.0 * inv_z, -14.0 * inv_z)
				tactical_overlay.draw_rect(Rect2(pp, Vector2(pw, ph)), Color(0.05, 0.10, 0.17, 0.92), true)
				tactical_overlay.draw_rect(Rect2(pp, Vector2(pw, ph)), ally_col, false, 1.1 * inv_z)
				tactical_overlay.draw_set_transform(pp + Vector2(5.0 * inv_z, 12.0 * inv_z), 0.0, Vector2(inv_z, inv_z))
				tactical_overlay.draw_string(_battle_font, Vector2.ZERO, cnick, HORIZONTAL_ALIGNMENT_LEFT, -1, 10, Color(0.86, 0.97, 1.0))
				tactical_overlay.draw_set_transform(Vector2.ZERO, 0.0, Vector2.ONE)

	# 6. Ballistic Missile Arcs & Nuclear Detonations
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
