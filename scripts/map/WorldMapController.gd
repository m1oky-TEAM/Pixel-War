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
signal capital_region_picked(region_id: int)
signal deal_region_toggled(region_id: int, is_give: bool)
signal deal_polygon_added(poly: PackedVector2Array, is_give: bool)
signal deal_lasso_completed(poly: PackedVector2Array, preview: Dictionary, mode: String)
signal sandbox_map_clicked(tool: String, cell: Vector2)
signal war_goal_region_picked(region_id: int)

const UNIT_VISUAL_RANK := {
	"carrier": 17, "cruiser": 16, "destroyer": 15, "submarine": 14,
	"transport_ship": 14, "trade_ship": 13,
	"bomber": 13, "fighter": 12, "attack_heli": 11,
	"mbt": 10, "medium_tank": 9, "mlrs": 8, "artillery": 7, "ifv": 6,
	"light_tank": 5, "transport_heli": 4, "motorized": 3, "infantry": 2, "uav": 1,
}

const MIN_ZOOM := 0.24
const MAX_ZOOM := 18.0

var map_scale: float = 1.0 # 1.0 for 5760x2880 high-res world; 1.5 for smaller procedural worlds
var camera: Camera2D
var map_chunks_root: Node2D
var _chunk_copy_roots: Array[Node2D] = []
var tactical_units_canvas: Node2D
var tactical_overlay: Node2D
var city_overlay: CityOverlay = null

var grid_size := Vector2i(5760, 2880)
var chunk_grid := Vector2i(24, 12)
var _chunk_sprites: Array[Sprite2D] = []
var _chunk_mats: Array[ShaderMaterial] = []
var _chunk_own_imgs: Array[Image] = []
var _chunk_own_texs: Array[ImageTexture] = []
var _chunk_reg_imgs: Array[Image] = []
var _chunk_reg_texs: Array[ImageTexture] = []
var _chunk_rects: Array[Rect2i] = []

var terrain_tex: Texture2D
var relief_tex: Texture2D
var relief_extra_tex: Texture2D
var sea_noise_tex: Texture2D
var cloud_noise_tex: Texture2D
var weather_img: Image
var weather_tex: ImageTexture
var weather_climate_img: Image
var weather_climate_tex: ImageTexture
var weather_precip_overlay: ColorRect = null
var _weather_precip_mat: ShaderMaterial = null
var _last_weather_ver: int = -1
var _visual_world_hour: float = 0.0
var _last_pushed_vis_hour: float = -99.0
var _last_pushed_dn_on: int = -1
var _last_pushed_decl: float = -99.0
var _last_pushed_yfrac: float = -99.0
var _war_goal_pick_target_cid: int = 0
var _war_goal_highlight_coords: PackedVector2Array = PackedVector2Array()
var palette_img: Image
var palette_tex: ImageTexture
var _map_shader: Shader
var _is_standard_world_relief: bool = true
var _last_u_zoom: float = -1.0
var _last_copy_range: Vector2i = Vector2i(-99, -99)
var _hover_dirty: bool = false
var _pending_hover_vp_pos: Vector2 = Vector2.ZERO
var _last_emit_hov_cid: int = -1
var _last_emit_hov_rid: int = -1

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
var _aoi_send_timer: float = 0.0
var _last_aoi_cam_pos: Vector2 = Vector2(-9999.0, -9999.0)
var _last_aoi_zoom: float = -1.0
var _local_move_ripples: Array = [] # [{pos: Vector2, t: float, dur: float}] instant visual feedback for client RMB/lasso orders!
var selected_unit_id: int = -1
var selected_unit_ids: Array[int] = []
var _selected_unit_ids_packed: PackedInt64Array = PackedInt64Array()
var _last_u_hov: int = -1
var _last_u_sel_c: int = -1
var _last_u_sel_r: int = -1
var _tactical_force_redraw: bool = true
var _last_mouse_world: Vector2 = Vector2.ZERO
var _sprite_atlas_tex: ImageTexture = null
var _sprite_uv_min: PackedVector2Array = PackedVector2Array()
var _sprite_uv_max: PackedVector2Array = PackedVector2Array()
var _flag_atlas_tex: ImageTexture = null
var _map_flag_atlas_tex: ImageTexture = null
var _flag_bounds_img: Image = null
var _flag_bounds_tex: ImageTexture = null
var _flag_uv_img: Image = null
var _flag_uv_tex: ImageTexture = null
var _draft_attack_mode: int = 1
var _last_flag_atlas_ver: int = -1
var _last_label_layout_ver: int = -1
var _pending_dirty_chunks: Array[int] = []
var _pending_dirty_set: Dictionary = {}
var _capital_pick_cid: int = 0
var _deal_give_coords: PackedVector2Array = PackedVector2Array()
var _deal_take_coords: PackedVector2Array = PackedVector2Array()

# Editor settings
var editor_active: bool = false
var editor_country_id: int = 1
var editor_region_id: int = 1
var editor_brush_radius: float = 8.0
var editor_terrain_override: int = -1

# Exact Zoom-to-Cursor & smooth pan camera state
var _target_zoom: float = 0.85
var _target_cam_pos := Vector2(2880.0, 1440.0)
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
var _order_ship_id: int = -1
var _order_unit_ids: Array = []
var _order_air_mission: int = 1
var _shake_amp: float = 0.0
var _shake_phase: float = 0.0
var _nuke_fx: Array = []
var _vfx_tracers: Array = []     # Capped (300) direct-fire tracers & parabolic artillery shells
var _vfx_explosions: Array = []  # Capped (150) muzzle/impact bursts & unit destruction explosions
var _vfx_wrecks: Array = []      # Capped (80) fading dark smoke craters / wrecks after unit death
const MAX_VFX_TRACERS := 300
const MAX_VFX_EXPLOSIONS := 150
const MAX_VFX_WRECKS := 80
var _battle_font: Font = null
var keyboard_pan_blocked_cb: Callable = Callable()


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

	tactical_units_canvas = Node2D.new()
	tactical_units_canvas.name = "TacticalUnitsCanvas"
	tactical_units_canvas.z_index = 6
	tactical_units_canvas.texture_filter = CanvasItem.TEXTURE_FILTER_NEAREST
	add_child(tactical_units_canvas)

	tactical_overlay = Node2D.new()
	tactical_overlay.name = "TacticalOverlay"
	tactical_overlay.z_index = 7
	tactical_overlay.texture_filter = CanvasItem.TEXTURE_FILTER_NEAREST
	tactical_overlay.draw.connect(_draw_tactical_overlay)
	add_child(tactical_overlay)

	_map_shader = load("res://shaders/world_map.gdshader") as Shader
	relief_tex = _load_png_texture_safe("res://data/world_map/relief_baked.png", true)
	relief_extra_tex = _load_png_texture_safe("res://data/world_map/relief_extra_baked.png", true)
	sea_noise_tex = _load_png_texture_safe("res://data/world_map/sea_noise_tile.png", false)
	cloud_noise_tex = _load_png_texture_safe("res://data/world_map/cloud_noise_tile.png", true)
	_battle_font = IconLibrary.get_mono_font(true)
	_load_sprites()
	AudioSynth.bind_camera(camera, map_scale, float(grid_size.x) * map_scale)

	GameBridge.state_updated.connect(_on_sim_state_updated)
	GameBridge.nuke_launched.connect(_on_nuke_launched)
	GameBridge.graphics_settings_changed.connect(_on_graphics_settings_changed)


func set_city_overlay(overlay: CityOverlay) -> void:
	city_overlay = overlay
	if city_overlay != null:
		city_overlay.camera_ref = camera


func set_weather_precip_overlay(overlay: ColorRect) -> void:
	weather_precip_overlay = overlay
	if weather_precip_overlay != null:
		var psh := load("res://shaders/weather_precip_overlay.gdshader") as Shader
		if psh != null:
			_weather_precip_mat = ShaderMaterial.new()
			_weather_precip_mat.shader = psh
			weather_precip_overlay.material = _weather_precip_mat
			if weather_tex != null:
				_weather_precip_mat.set_shader_parameter("weather_tex", weather_tex)
			if weather_climate_tex != null:
				_weather_precip_mat.set_shader_parameter("weather_climate_tex", weather_climate_tex)


static func _load_png_texture_safe(res_path: String, gen_mipmaps: bool) -> Texture2D:
	# Prefer imported .ctex ONLY when its compiled artifact actually exists (optimal VRAM + zero missing-.ctex stderr spam!)
	var imp_path := res_path + ".import"
	if FileAccess.file_exists(imp_path):
		var imp_txt := FileAccess.get_file_as_string(imp_path)
		var p_idx := imp_txt.find("path=\"")
		if p_idx >= 0:
			var p_end := imp_txt.find("\"", p_idx + 6)
			if p_end > p_idx + 6:
				var ctex_path := imp_txt.substr(p_idx + 6, p_end - (p_idx + 6))
				if FileAccess.file_exists(ctex_path) and ResourceLoader.exists(res_path):
					var loaded := load(res_path) as Texture2D
					if loaded != null:
						return loaded
	if FileAccess.file_exists(res_path):
		var f := FileAccess.open(res_path, FileAccess.READ)
		if f != null:
			var img := Image.new()
			var err := img.load_png_from_buffer(f.get_buffer(f.get_length()))
			f.close()
			if err == OK:
				if gen_mipmaps:
					img.generate_mipmaps()
				return ImageTexture.create_from_image(img)
	if ResourceLoader.exists(res_path):
		var loaded := load(res_path) as Texture2D
		if loaded != null:
			return loaded
	return null


func _update_visible_world_copies(cam_rect: Rect2) -> void:
	if _chunk_copy_roots.size() < 5:
		return
	var kr := _visible_world_copy_range(cam_rect)
	if kr == _last_copy_range:
		return
	_last_copy_range = kr
	for idx in range(5):
		var k_val := idx - 2
		_chunk_copy_roots[idx].visible = (k_val >= kr.x and k_val <= kr.y)


func _load_sprites() -> void:
	var types: Array[String] = [
		"infantry", "motorized", "artillery", "mlrs", "ifv", "light_tank", "medium_tank", "mbt",
		"attack_heli", "transport_heli", "uav", "fighter", "bomber",
		"submarine", "destroyer", "cruiser", "carrier"
	]
	var city_keys: Array[String] = [
		"city_capital_palace", "city_metro_cluster", "airbase_wing", "military_base"
	]
	var extra_unit_types: Array[String] = [
		"transport_ship", "trade_ship"
	]
	var ordered_imgs: Array[Image] = []
	var max_w: int = 32
	var max_h: int = 32
	for t: String in types:
		var tex := IconLibrary.get_sprite("unit_" + t)
		if tex != null:
			_unit_sprites[t] = tex
			var im: Image = tex.get_image()
			if im != null:
				if im.get_format() != Image.FORMAT_RGBA8:
					im = im.duplicate()
					im.convert(Image.FORMAT_RGBA8)
				max_w = maxi(max_w, im.get_width())
				max_h = maxi(max_h, im.get_height())
			ordered_imgs.append(im)
		else:
			ordered_imgs.append(null)
	for ck: String in city_keys:
		var ctex := IconLibrary.get_sprite(ck)
		if ctex != null:
			_city_sprites[ck] = ctex
			var im: Image = ctex.get_image()
			if im != null:
				if im.get_format() != Image.FORMAT_RGBA8:
					im = im.duplicate()
					im.convert(Image.FORMAT_RGBA8)
				max_w = maxi(max_w, im.get_width())
				max_h = maxi(max_h, im.get_height())
			ordered_imgs.append(im)
		else:
			ordered_imgs.append(null)
	for et: String in extra_unit_types:
		var etex := IconLibrary.get_sprite("unit_" + et)
		if etex != null:
			_unit_sprites[et] = etex
			var im: Image = etex.get_image()
			if im != null:
				if im.get_format() != Image.FORMAT_RGBA8:
					im = im.duplicate()
					im.convert(Image.FORMAT_RGBA8)
				max_w = maxi(max_w, im.get_width())
				max_h = maxi(max_h, im.get_height())
			ordered_imgs.append(im)
		else:
			ordered_imgs.append(null)
	ordered_imgs.append(null) # slot 23 reserved

	# Pack all 24 unit + city/base + naval transport/trade sprites into ONE GPU SpriteAtlas (2px gutter -> zero bleed!)
	var cols: int = 8
	var rows: int = 3
	var cell_w: int = max_w + 4
	var cell_h: int = max_h + 4
	var atlas_w: int = cols * cell_w
	var atlas_h: int = rows * cell_h
	var atlas_img := Image.create(atlas_w, atlas_h, false, Image.FORMAT_RGBA8)
	atlas_img.fill(Color(0.0, 0.0, 0.0, 0.0))
	_sprite_uv_min.resize(24)
	_sprite_uv_max.resize(24)
	var inv_aw: float = 1.0 / float(atlas_w)
	var inv_ah: float = 1.0 / float(atlas_h)
	for idx in range(24):
		var im: Image = ordered_imgs[idx]
		if im == null:
			_sprite_uv_min[idx] = Vector2.ZERO
			_sprite_uv_max[idx] = Vector2.ZERO
			continue
		var cx: int = idx % cols
		var cy: int = idx / cols
		var px: int = cx * cell_w + 2
		var py: int = cy * cell_h + 2
		var iw: int = im.get_width()
		var ih: int = im.get_height()
		atlas_img.blit_rect(im, Rect2i(0, 0, iw, ih), Vector2i(px, py))
		_sprite_uv_min[idx] = Vector2(float(px) * inv_aw, float(py) * inv_ah)
		_sprite_uv_max[idx] = Vector2(float(px + iw) * inv_aw, float(py + ih) * inv_ah)
	_sprite_atlas_tex = ImageTexture.create_from_image(atlas_img)


func _world_w() -> float:
	return maxf(1.0, float(grid_size.x) * map_scale)


func _world_h() -> float:
	return maxf(1.0, float(grid_size.y) * map_scale)


func _wrap_world_x(x: float) -> float:
	var ww := _world_w()
	var r := fposmod(x, ww)
	return 0.0 if r >= ww else r


func _wrap_world_dx(from_x: float, to_x: float) -> float:
	var ww := _world_w()
	var dx := to_x - from_x
	if dx > ww * 0.5:
		dx -= ww
	elif dx < -ww * 0.5:
		dx += ww
	return dx


func _visible_world_copy_range(cam_rect: Rect2) -> Vector2i:
	var ww := _world_w()
	var k_min := clampi(int(floor(cam_rect.position.x / ww)), -2, 2)
	var k_max := clampi(int(floor((cam_rect.position.x + cam_rect.size.x) / ww)), -2, 2)
	return Vector2i(k_min, k_max)


func _clear_chunks() -> void:
	for root_n: Node2D in _chunk_copy_roots:
		if is_instance_valid(root_n):
			map_chunks_root.remove_child(root_n)
			root_n.queue_free()
	_chunk_copy_roots.clear()
	for sp: Sprite2D in _chunk_sprites:
		if is_instance_valid(sp):
			if sp.get_parent() != null:
				sp.get_parent().remove_child(sp)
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
	_is_standard_world_relief = (custom_terrain_path != "" and relief_tex != null)
	AudioSynth.bind_camera(camera, map_scale, float(w) * map_scale)

	var pal_bytes: PackedByteArray = GameBridge.sim.call("get_country_palette_rgba8")
	palette_img = Image.create_from_data(256, 2, false, Image.FORMAT_RGBA8, pal_bytes)
	palette_tex = ImageTexture.create_from_image(palette_img)

	if custom_terrain_path != "" and FileAccess.file_exists(custom_terrain_path):
		var tf := FileAccess.open(custom_terrain_path, FileAccess.READ)
		var ti := Image.new()
		ti.load_png_from_buffer(tf.get_buffer(tf.get_length()))
		tf.close()
		terrain_tex = ImageTexture.create_from_image(ti)
	elif custom_terrain_path != "" and ResourceLoader.exists(custom_terrain_path):
		var ttex := load(custom_terrain_path) as Texture2D
		if ttex != null:
			terrain_tex = ttex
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

	# Build seamless cylindrical repeating world: 5 horizontal copy containers (-2..+2)
	# sharing the EXACT SAME GPU ImageTextures & ShaderMaterials -> 0 extra VRAM, 0 seam at 180°!
	var world_px_w := float(w) * map_scale
	for k_copy in [-2, -1, 0, 1, 2]:
		var copy_root := Node2D.new()
		copy_root.name = "WorldCopy_%d" % k_copy
		copy_root.position = Vector2(float(k_copy) * world_px_w, 0.0)
		map_chunks_root.add_child(copy_root)
		_chunk_copy_roots.append(copy_root)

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
			if relief_tex != null:
				mat.set_shader_parameter("relief_tex", relief_tex)
			if relief_extra_tex != null:
				mat.set_shader_parameter("relief_extra_tex", relief_extra_tex)
			if sea_noise_tex != null:
				mat.set_shader_parameter("sea_noise_tex", sea_noise_tex)
			if cloud_noise_tex != null:
				mat.set_shader_parameter("cloud_noise_tex", cloud_noise_tex)
			mat.set_shader_parameter("use_baked_luts", 1 if (_is_standard_world_relief and relief_extra_tex != null) else 0)
			mat.set_shader_parameter("chunk_size_px", Vector2(float(rect.size.x), float(rect.size.y)))
			mat.set_shader_parameter("chunk_origin_px", Vector2(float(rect.position.x), float(rect.position.y)))
			mat.set_shader_parameter("full_map_size", Vector2(float(w), float(h)))

			for copy_root: Node2D in _chunk_copy_roots:
				var sp := Sprite2D.new()
				sp.centered = false
				sp.texture = otex
				sp.region_enabled = true
				sp.region_rect = Rect2(1.0, 1.0, float(rect.size.x), float(rect.size.y))
				sp.position = Vector2(float(rect.position.x) * map_scale, float(rect.position.y) * map_scale)
				sp.scale = Vector2(map_scale, map_scale)
				sp.texture_filter = CanvasItem.TEXTURE_FILTER_NEAREST
				sp.material = mat
				copy_root.add_child(sp)
				_chunk_sprites.append(sp)

			_chunk_rects.append(rect)
			_chunk_own_imgs.append(oimg)
			_chunk_own_texs.append(otex)
			_chunk_reg_imgs.append(rimg)
			_chunk_reg_texs.append(rtex)
			_chunk_mats.append(mat)

	# Clear initial dirty masks & push O(1) global shader parameters
	var s := GameBridge.sim
	s.pop_dirty_chunks()
	s.pop_dirty_region_chunks()
	s.consume_palette_dirty()
	_last_u_hov = hovered_country
	_last_u_sel_c = selected_country
	_last_u_sel_r = selected_region
	_last_u_zoom = camera.zoom.x
	_last_copy_range = Vector2i(-99, -99)
	_last_emit_hov_cid = -1
	_last_emit_hov_rid = -1
	_hover_dirty = false
	RenderingServer.global_shader_parameter_set(&"pw_hovered_country", hovered_country)
	RenderingServer.global_shader_parameter_set(&"pw_selected_country", selected_country)
	RenderingServer.global_shader_parameter_set(&"pw_selected_region", selected_region)
	RenderingServer.global_shader_parameter_set(&"pw_map_mode", map_view_mode)
	RenderingServer.global_shader_parameter_set(&"pw_relief_quality", GameBridge.map_relief_quality if _is_standard_world_relief else 0)
	RenderingServer.global_shader_parameter_set(&"pw_sea_quality", GameBridge.sea_animation_quality)
	RenderingServer.global_shader_parameter_set(&"pw_global_flag_fill", 1 if GameBridge.map_flag_fill_global else 0)
	RenderingServer.global_shader_parameter_set(&"pw_camera_zoom", camera.zoom.x)
	RenderingServer.global_shader_parameter_set(&"pw_weather_quality", GameBridge.weather_visual_quality)
	RenderingServer.global_shader_parameter_set(&"pw_day_night_enabled", 1 if GameBridge.day_night_visual_enabled else 0)
	_last_weather_ver = -1
	_last_pushed_vis_hour = -99.0
	_last_pushed_dn_on = -1
	_last_pushed_decl = -99.0
	_last_pushed_yfrac = -99.0
	_refresh_weather_textures(true)
	_update_day_night_visual(0.0, true)

	if s.has_method("render_set_sea_quality"):
		s.call("render_set_sea_quality", GameBridge.sea_animation_quality)
	_last_weather_ver = -1
	_refresh_weather_textures(true)
	_update_day_night_visual(0.0, true)
	var countries_once: Array = s.get_all_countries_summary()
	_rebuild_flag_atlas_and_colors(countries_once)
	if s.has_method("get_flag_atlas_version"):
		_last_flag_atlas_ver = int(s.call("get_flag_atlas_version"))
	if s.has_method("get_label_layout_version"):
		_last_label_layout_ver = int(s.call("get_label_layout_version"))
	_pending_dirty_chunks.clear()
	_pending_dirty_set.clear()

	if city_overlay != null:
		city_overlay.camera_ref = camera
		city_overlay.visible = true
		if s.has_method("get_country_labels_compact"):
			city_overlay.load_country_labels(s.call("get_country_labels_compact"), map_scale)
		else:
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
	selected_unit_ids.clear()
	_selected_unit_ids_packed = PackedInt64Array()
	selected_unit_id = -1
	_active_lassos.clear()
	_reload_regions_cache()
	_tactical_force_redraw = true
	_refresh_live_caches()
	tactical_overlay.queue_redraw()


func refresh_world_after_snapshot(custom_terrain_path: String = "", load_world_cities: bool = true) -> void:
	var s := GameBridge.sim
	if s == null or not s.call("is_initialized"):
		return
	var new_gs: Vector2i = s.call("get_grid_size")
	var new_cg: Vector2i = s.call("get_chunk_grid")
	if _chunk_own_texs.is_empty() or new_gs != grid_size or new_cg != chunk_grid:
		bind_world_from_sim(custom_terrain_path, load_world_cities)
		return

	# Incremental dirty-only GPU upload (NEVER tears down 288 textures or reloads terrain.png / cities.json!)
	var d_ids: PackedInt32Array = s.pop_dirty_chunks()
	for i in range(d_ids.size()):
		var cidx := d_ids[i]
		if cidx < 0 or cidx >= _chunk_own_texs.size():
			continue
		var cx := cidx % chunk_grid.x
		var cy := cidx / chunk_grid.x
		var rect := _chunk_rects[cidx]
		var own_bytes: PackedByteArray = s.get_ownership_chunk_rgba8(cx, cy)
		_chunk_own_imgs[cidx].set_data(rect.size.x + 2, rect.size.y + 2, false, Image.FORMAT_RGBA8, own_bytes)
		_chunk_own_texs[cidx].update(_chunk_own_imgs[cidx])

	var r_ids: PackedInt32Array = s.pop_dirty_region_chunks()
	for i in range(r_ids.size()):
		var cidx := r_ids[i]
		if cidx < 0 or cidx >= _chunk_reg_texs.size():
			continue
		var cx := cidx % chunk_grid.x
		var cy := cidx / chunk_grid.x
		var rect := _chunk_rects[cidx]
		var reg_bytes: PackedByteArray = s.get_regions_chunk_rg8(cx, cy)
		_chunk_reg_imgs[cidx].set_data(rect.size.x + 2, rect.size.y + 2, false, Image.FORMAT_RG8, reg_bytes)
		_chunk_reg_texs[cidx].update(_chunk_reg_imgs[cidx])

	if s.consume_palette_dirty() and palette_img != null and palette_tex != null:
		var pal_bytes: PackedByteArray = s.get_country_palette_rgba8()
		palette_img.set_data(256, 2, false, Image.FORMAT_RGBA8, pal_bytes)
		palette_tex.update(palette_img)

	if s.has_method("render_set_sea_quality"):
		s.call("render_set_sea_quality", GameBridge.sea_animation_quality)
	_last_weather_ver = -1
	_refresh_weather_textures(true)
	_update_day_night_visual(0.0, true)
	var countries_once: Array = s.get_all_countries_summary()
	_rebuild_flag_atlas_and_colors(countries_once)
	if s.has_method("get_flag_atlas_version"):
		_last_flag_atlas_ver = int(s.call("get_flag_atlas_version"))
	if s.has_method("get_label_layout_version"):
		_last_label_layout_ver = int(s.call("get_label_layout_version"))
	_pending_dirty_chunks.clear()
	_pending_dirty_set.clear()
	if city_overlay != null:
		if s.has_method("get_country_labels_compact"):
			city_overlay.load_country_labels(s.call("get_country_labels_compact"), map_scale)
		else:
			city_overlay.load_country_labels(countries_once, map_scale)
		city_overlay.queue_redraw()

	_unit_vis.clear()
	_units_by_id.clear()
	_vfx_tracers.clear()
	_vfx_explosions.clear()
	_vfx_wrecks.clear()
	selected_unit_ids.clear()
	_selected_unit_ids_packed = PackedInt64Array()
	selected_unit_id = -1
	_active_lassos.clear()
	_reload_regions_cache()
	_tactical_force_redraw = true
	_refresh_live_caches()
	tactical_overlay.queue_redraw()


func _rebuild_flag_atlas_and_colors(countries_list: Array) -> void:
	var s := GameBridge.sim
	if s == null:
		return
	_country_colors.clear()
	_country_flags.clear()
	var flag_entries: Array = []
	var map_flag_entries: Array = []
	for cm in countries_list:
		if not (cm is Dictionary):
			continue
		var cid_i := int(cm.get("id", 0))
		_country_colors[cid_i] = Color.from_string(str(cm.get("color", "#4A90E2")), Color(0.3, 0.55, 0.85))
		var fim: Image = FlagGenerator.get_flag_image_from_dict(cm, 18, 12, true)
		if fim != null:
			flag_entries.append([cid_i, fim])
		var mfim: Image = FlagGenerator.get_flag_image_from_dict(cm, 64, 42, false)
		if mfim != null:
			map_flag_entries.append([cid_i, mfim, bool(cm.get("map_flag_overlay", false))])

	var fcols: int = 16
	var frows: int = maxi(1, int(ceil(float(maxi(1, flag_entries.size())) / float(fcols))))
	var fcell_w: int = 20
	var fcell_h: int = 14
	var fatlas_w: int = fcols * fcell_w
	var fatlas_h: int = frows * fcell_h
	var fatlas_img := Image.create(fatlas_w, fatlas_h, false, Image.FORMAT_RGBA8)
	fatlas_img.fill(Color(0.0, 0.0, 0.0, 0.0))
	var flag_cids := PackedInt32Array()
	var flag_uv_min := PackedVector2Array()
	var flag_uv_max := PackedVector2Array()
	flag_cids.resize(flag_entries.size())
	flag_uv_min.resize(flag_entries.size())
	flag_uv_max.resize(flag_entries.size())
	var inv_fw: float = 1.0 / float(fatlas_w)
	var inv_fh: float = 1.0 / float(fatlas_h)
	for fi in range(flag_entries.size()):
		var cid_f: int = int(flag_entries[fi][0])
		var fim: Image = flag_entries[fi][1]
		if fim.get_format() != Image.FORMAT_RGBA8:
			fim = fim.duplicate()
			fim.convert(Image.FORMAT_RGBA8)
		var fcx: int = fi % fcols
		var fcy: int = fi / fcols
		var fpx: int = fcx * fcell_w + 1
		var fpy: int = fcy * fcell_h + 1
		var fw_i: int = mini(18, fim.get_width())
		var fh_i: int = mini(12, fim.get_height())
		fatlas_img.blit_rect(fim, Rect2i(0, 0, fw_i, fh_i), Vector2i(fpx, fpy))
		flag_cids[fi] = cid_f
		flag_uv_min[fi] = Vector2(float(fpx) * inv_fw, float(fpy) * inv_fh)
		flag_uv_max[fi] = Vector2(float(fpx + fw_i) * inv_fw, float(fpy + fh_i) * inv_fh)
	_flag_atlas_tex = ImageTexture.create_from_image(fatlas_img)

	# High-resolution mipmapped GPU map-background flag atlas (64x42 tiles + 4px edge-clamped gutter -> ZERO bleed up to mip 2!)
	var mcols: int = 16
	var mrows: int = maxi(1, int(ceil(float(maxi(1, map_flag_entries.size())) / float(mcols))))
	var mcell_w: int = 72
	var mcell_h: int = 50
	var matlas_w: int = mcols * mcell_w
	var matlas_h: int = mrows * mcell_h
	var matlas_img := Image.create(matlas_w, matlas_h, false, Image.FORMAT_RGBA8)
	matlas_img.fill(Color(0.0, 0.0, 0.0, 0.0))
	var uv_floats := PackedFloat32Array()
	uv_floats.resize(256 * 2 * 4)
	uv_floats.fill(0.0)
	var inv_mw: float = 1.0 / float(matlas_w)
	var inv_mh: float = 1.0 / float(matlas_h)
	for mi in range(map_flag_entries.size()):
		var cid_m: int = int(map_flag_entries[mi][0])
		var mfim: Image = map_flag_entries[mi][1]
		var overlay_on: bool = bool(map_flag_entries[mi][2])
		if mfim.get_format() != Image.FORMAT_RGBA8:
			mfim = mfim.duplicate()
			mfim.convert(Image.FORMAT_RGBA8)
		var mcx: int = mi % mcols
		var mcy: int = mi / mcols
		var mpx: int = mcx * mcell_w + 4
		var mpy: int = mcy * mcell_h + 4
		var mw_i: int = mini(64, mfim.get_width())
		var mh_i: int = mini(42, mfim.get_height())
		matlas_img.blit_rect(mfim, Rect2i(0, 0, mw_i, mh_i), Vector2i(mpx, mpy))
		# 4px edge-clamp border for crisp filter_linear_mipmap sampling (zero cross-tile bleed up to mip 2)
		for gp in range(1, 5):
			matlas_img.blit_rect(mfim, Rect2i(0, 0, mw_i, 1), Vector2i(mpx, mpy - gp))
			matlas_img.blit_rect(mfim, Rect2i(0, mh_i - 1, mw_i, 1), Vector2i(mpx, mpy + mh_i - 1 + gp))
		for gp in range(1, 5):
			matlas_img.blit_rect(matlas_img, Rect2i(mpx, mpy - 4, 1, mh_i + 8), Vector2i(mpx - gp, mpy - 4))
			matlas_img.blit_rect(matlas_img, Rect2i(mpx + mw_i - 1, mpy - 4, 1, mh_i + 8), Vector2i(mpx + mw_i - 1 + gp, mpy - 4))
		if cid_m > 0 and cid_m < 512:
			var b_idx := cid_m * 4
			uv_floats[b_idx + 0] = float(mpx) * inv_mw
			uv_floats[b_idx + 1] = float(mpy) * inv_mh
			uv_floats[b_idx + 2] = float(mw_i) * inv_mw
			uv_floats[b_idx + 3] = (float(mh_i) * inv_mh) * (1.0 if overlay_on else -1.0)
	matlas_img.generate_mipmaps()
	_map_flag_atlas_tex = ImageTexture.create_from_image(matlas_img)
	var uv_bytes := uv_floats.to_byte_array()
	if _flag_uv_img == null:
		_flag_uv_img = Image.create_from_data(256, 2, false, Image.FORMAT_RGBAF, uv_bytes)
		_flag_uv_tex = ImageTexture.create_from_image(_flag_uv_img)
	else:
		_flag_uv_img.set_data(256, 2, false, Image.FORMAT_RGBAF, uv_bytes)
		_flag_uv_tex.update(_flag_uv_img)
	_refresh_flag_bounds_texture()
	for mat: ShaderMaterial in _chunk_mats:
		mat.set_shader_parameter("map_flag_atlas_tex", _map_flag_atlas_tex)
		mat.set_shader_parameter("flag_uv_tex", _flag_uv_tex)
		if _flag_bounds_tex != null:
			mat.set_shader_parameter("flag_bounds_tex", _flag_bounds_tex)

	if _battle_font == null:
		_battle_font = IconLibrary.get_mono_font(true)
	s.render_reset_visuals()
	if _sprite_atlas_tex != null and _flag_atlas_tex != null:
		s.render_init_atlases(
			_sprite_atlas_tex.get_rid(), _sprite_uv_min, _sprite_uv_max,
			_flag_atlas_tex.get_rid(), flag_cids, flag_uv_min, flag_uv_max,
			_battle_font
		)


func _refresh_flag_bounds_texture() -> void:
	var s := GameBridge.sim
	if s == null or not s.is_initialized() or not s.has_method("get_country_flag_bounds_rgba32f"):
		return
	var b_floats: PackedFloat32Array = s.call("get_country_flag_bounds_rgba32f")
	var b_bytes: PackedByteArray = b_floats.to_byte_array()
	if b_bytes.size() < 256 * 2 * 16:
		return
	if _flag_bounds_img == null:
		_flag_bounds_img = Image.create_from_data(256, 2, false, Image.FORMAT_RGBAF, b_bytes)
		_flag_bounds_tex = ImageTexture.create_from_image(_flag_bounds_img)
		for mat: ShaderMaterial in _chunk_mats:
			mat.set_shader_parameter("flag_bounds_tex", _flag_bounds_tex)
	else:
		_flag_bounds_img.set_data(256, 2, false, Image.FORMAT_RGBAF, b_bytes)
		_flag_bounds_tex.update(_flag_bounds_img)


func start_capital_pick_mode(cid: int) -> void:
	_capital_pick_cid = cid
	set_tool_mode("pick_capital")
	_spawn_badges_cache.clear()
	_tactical_force_redraw = true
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


func set_draft_attack_mode(mode: int) -> void:
	_draft_attack_mode = clampi(mode, 0, 3)
	if tactical_overlay != null:
		tactical_overlay.queue_redraw()


func confirm_draft_lasso(chosen_unit_ids: Array, attack_mode: int = -1) -> void:
	if not _draft_lasso_active or _draft_lasso_points.size() < 2:
		return
	var pts_json: Array = []
	var cx_l := 0.0
	var cy_l := 0.0
	for p in _draft_lasso_points:
		pts_json.append([p.x, p.y])
		cx_l += p.x
		cy_l += p.y
	if not _draft_lasso_points.is_empty():
		cx_l /= float(_draft_lasso_points.size())
		cy_l /= float(_draft_lasso_points.size())
		predict_local_move_order(chosen_unit_ids, cx_l, cy_l)
	var eff_mode := attack_mode if attack_mode >= 0 else _draft_attack_mode
	GameBridge.submit_command({
		"action": "lasso_for_units",
		"points": pts_json,
		"arrow_mode": _draft_lasso_arrow,
		"unit_ids": chosen_unit_ids.duplicate(),
		"attack_mode": eff_mode,
	})
	_draft_lasso_active = false
	_draft_lasso_points.clear()
	AudioSynth.play_confirm()
	set_tool_mode("select")


func predict_local_move_order(unit_ids: Array, cell_x: float, cell_y: float) -> void:
	# Instant 0-latency visual feedback ripple + smooth client-side facing/step prediction (reconciled seamlessly by Ch 2!)
	if _local_move_ripples.size() >= 12:
		_local_move_ripples.pop_front()
	_local_move_ripples.append({"pos": Vector2(cell_x * map_scale, cell_y * map_scale), "t": 0.0, "dur": 0.45})
	if GameBridge.is_multiplayer and not GameBridge.is_host and GameBridge.sim != null and GameBridge.sim.has_method("predict_local_unit_move"):
		var packed := PackedInt64Array()
		for uid in unit_ids:
			packed.append(int(uid))
		if not packed.is_empty():
			GameBridge.sim.call("predict_local_unit_move", GameBridge.player_country_id, packed, cell_x, cell_y)
			_tactical_force_redraw = true
	if tactical_overlay != null:
		tactical_overlay.queue_redraw()


func cancel_draft_lasso() -> void:
	_draft_lasso_active = false
	_draft_lasso_points.clear()
	tactical_overlay.queue_redraw()


func set_deploy_base_target_mode(base_id: int, unit_ids: Array) -> void:
	_deploy_base_id = base_id
	_deploy_unit_ids = unit_ids.duplicate()
	set_tool_mode("deploy_base_target")


func start_disembark_target_mode(ship_id: int) -> void:
	_order_ship_id = ship_id
	set_tool_mode("disembark_target")


func start_trade_port_target_mode(ship_id: int) -> void:
	_order_ship_id = ship_id
	set_tool_mode("trade_port_target")


func start_naval_escort_target_mode(unit_ids: Array) -> void:
	_order_unit_ids = unit_ids.duplicate()
	set_tool_mode("naval_escort_target")


func start_naval_blockade_target_mode(unit_ids: Array) -> void:
	_order_unit_ids = unit_ids.duplicate()
	set_tool_mode("naval_blockade_target")


func start_air_mission_target_mode(unit_ids: Array, mission_code: int) -> void:
	_order_unit_ids = unit_ids.duplicate()
	_order_air_mission = mission_code
	set_tool_mode("air_mission_target")


func set_deal_context(partner_id: int, give_regs: Array[int], take_regs: Array[int], give_polys: Array, take_polys: Array) -> void:
	_deal_partner_id = partner_id
	_deal_give_regions = give_regs.duplicate()
	_deal_take_regions = take_regs.duplicate()
	_deal_give_polygons = give_polys.duplicate()
	_deal_take_polygons = take_polys.duplicate()
	if GameBridge.sim != null and GameBridge.sim.is_initialized():
		_deal_give_coords = GameBridge.sim.get_region_coords_by_ids(PackedInt32Array(give_regs))
		_deal_take_coords = GameBridge.sim.get_region_coords_by_ids(PackedInt32Array(take_regs))
	else:
		_deal_give_coords = PackedVector2Array()
		_deal_take_coords = PackedVector2Array()
	tactical_overlay.queue_redraw()


func clear_deal_highlights() -> void:
	_deal_partner_id = 0
	_deal_give_regions.clear()
	_deal_take_regions.clear()
	_deal_give_polygons.clear()
	_deal_take_polygons.clear()
	_deal_give_coords = PackedVector2Array()
	_deal_take_coords = PackedVector2Array()
	tactical_overlay.queue_redraw()


func _decode_poly_point(pt: Variant) -> Vector2:
	if pt is Vector2:
		return pt
	if pt is Array and (pt as Array).size() >= 2:
		return Vector2(float(pt[0]), float(pt[1]))
	return Vector2.ZERO


func focus_on_deal_zones() -> void:
	var sum := Vector2.ZERO
	var cnt := 0
	for c in _deal_give_coords:
		sum += c
		cnt += 1
	for c in _deal_take_coords:
		sum += c
		cnt += 1
	for gp in _deal_give_polygons:
		for pt in gp:
			sum += _decode_poly_point(pt)
			cnt += 1
	for tp in _deal_take_polygons:
		for pt in tp:
			sum += _decode_poly_point(pt)
			cnt += 1
	if cnt > 0:
		var center := (sum / float(cnt)) * map_scale
		_has_zoom_anchor = false
		_target_cam_pos = _clamped_pos(center)
		_target_zoom = clampf(maxf(_target_zoom, 1.35), MIN_ZOOM, MAX_ZOOM)


func _sync_packed_selection() -> void:
	_selected_unit_ids_packed.resize(selected_unit_ids.size())
	for i in range(selected_unit_ids.size()):
		_selected_unit_ids_packed[i] = selected_unit_ids[i]
	_tactical_force_redraw = true


func get_selected_units_dicts() -> Array:
	if _selected_unit_ids_packed.is_empty() or GameBridge.sim == null:
		return []
	return GameBridge.sim.get_units_by_ids(_selected_unit_ids_packed)


func _emit_selection_changed() -> void:
	_sync_packed_selection()
	selection_changed.emit(get_selected_units_dicts())


func clear_selection() -> void:
	selected_unit_ids.clear()
	selected_unit_id = -1
	_emit_selection_changed()
	unit_stack_clicked.emit([], false, Vector2.ZERO)
	tactical_overlay.queue_redraw()


func set_map_view_mode(m: int) -> void:
	map_view_mode = m
	RenderingServer.global_shader_parameter_set(&"pw_map_mode", m)


func set_relief_quality(q: int) -> void:
	var eff := clampi(q, 0, 2) if _is_standard_world_relief else 0
	RenderingServer.global_shader_parameter_set(&"pw_relief_quality", eff)


func set_sea_quality(q: int) -> void:
	var eff := clampi(q, 0, 2)
	RenderingServer.global_shader_parameter_set(&"pw_sea_quality", eff)
	if GameBridge.sim != null and GameBridge.sim.has_method("render_set_sea_quality"):
		GameBridge.sim.call("render_set_sea_quality", eff)


func set_global_flag_fill(enabled: bool) -> void:
	var v := 1 if enabled else 0
	RenderingServer.global_shader_parameter_set(&"pw_global_flag_fill", v)


func set_weather_quality(q: int) -> void:
	var eff := clampi(q, 0, 2)
	RenderingServer.global_shader_parameter_set(&"pw_weather_quality", eff)
	if weather_precip_overlay != null:
		weather_precip_overlay.visible = visible and (eff >= 2) and (camera != null and camera.zoom.x >= 0.42)


func set_day_night_visual_enabled(enabled: bool) -> void:
	var v := 1 if enabled else 0
	_last_pushed_dn_on = v
	RenderingServer.global_shader_parameter_set(&"pw_day_night_enabled", v)
	if GameBridge.sim != null and GameBridge.sim.has_method("render_set_day_night_visual"):
		GameBridge.sim.call("render_set_day_night_visual", enabled, _visual_world_hour)
		_tactical_force_redraw = true


func _on_graphics_settings_changed() -> void:
	set_relief_quality(GameBridge.map_relief_quality)
	set_sea_quality(GameBridge.sea_animation_quality)
	set_global_flag_fill(GameBridge.map_flag_fill_global)
	set_weather_quality(GameBridge.weather_visual_quality)
	set_day_night_visual_enabled(GameBridge.day_night_visual_enabled)


func _refresh_weather_textures(force: bool = false) -> void:
	var s := GameBridge.sim
	if s == null or not s.is_initialized() or not s.has_method("get_weather_version"):
		return
	var cur_ver: int = int(s.call("get_weather_version"))
	if not force and cur_ver == _last_weather_ver and weather_tex != null:
		return
	_last_weather_ver = cur_ver
	var wgs: Vector2i = s.call("get_weather_grid_size")
	if wgs.x <= 0 or wgs.y <= 0:
		return
	var w_bytes: PackedByteArray = s.call("get_weather_grid_rgba8")
	var c_bytes: PackedByteArray = s.call("get_weather_climate_rgba8")
	if w_bytes.size() < wgs.x * wgs.y * 4 or c_bytes.size() < wgs.x * wgs.y * 4:
		return
	var created := false
	if weather_img == null or weather_img.get_width() != wgs.x or weather_img.get_height() != wgs.y:
		weather_img = Image.create_from_data(wgs.x, wgs.y, false, Image.FORMAT_RGBA8, w_bytes)
		weather_tex = ImageTexture.create_from_image(weather_img)
		weather_climate_img = Image.create_from_data(wgs.x, wgs.y, false, Image.FORMAT_RGBA8, c_bytes)
		weather_climate_tex = ImageTexture.create_from_image(weather_climate_img)
		created = true
	else:
		weather_img.set_data(wgs.x, wgs.y, false, Image.FORMAT_RGBA8, w_bytes)
		weather_tex.update(weather_img)
		weather_climate_img.set_data(wgs.x, wgs.y, false, Image.FORMAT_RGBA8, c_bytes)
		weather_climate_tex.update(weather_climate_img)
	if created or force:
		for mat: ShaderMaterial in _chunk_mats:
			mat.set_shader_parameter("weather_tex", weather_tex)
			mat.set_shader_parameter("weather_climate_tex", weather_climate_tex)
			if cloud_noise_tex != null:
				mat.set_shader_parameter("cloud_noise_tex", cloud_noise_tex)
		if _weather_precip_mat != null:
			_weather_precip_mat.set_shader_parameter("weather_tex", weather_tex)
			_weather_precip_mat.set_shader_parameter("weather_climate_tex", weather_climate_tex)

	var ti: Dictionary = s.call("get_world_time_info")
	var decl_rad := deg_to_rad(float(ti.get("solar_decl_deg", -22.5)))
	var yfrac := float(ti.get("season_year_frac", 0.0))
	if absf(decl_rad - _last_pushed_decl) > 0.002 or force:
		_last_pushed_decl = decl_rad
		RenderingServer.global_shader_parameter_set(&"pw_solar_decl_rad", decl_rad)
	if absf(yfrac - _last_pushed_yfrac) > 0.001 or force:
		_last_pushed_yfrac = yfrac
		RenderingServer.global_shader_parameter_set(&"pw_season_year_frac", yfrac)


func _update_day_night_visual(delta: float, snap: bool = false) -> void:
	var s := GameBridge.sim
	if s == null or not s.is_initialized() or not s.has_method("get_world_time_info"):
		return
	var dn_on := GameBridge.day_night_visual_enabled
	var dn_i := 1 if dn_on else 0
	if dn_i != _last_pushed_dn_on:
		_last_pushed_dn_on = dn_i
		RenderingServer.global_shader_parameter_set(&"pw_day_night_enabled", dn_i)
		_tactical_force_redraw = true
	if not dn_on:
		if s.has_method("render_set_day_night_visual"):
			s.call("render_set_day_night_visual", false, _visual_world_hour)
		return

	var sim_hour := float(s.call("get_world_hour")) if s.has_method("get_world_hour") else float(s.call("get_world_time_info").get("world_hour", 0))
	# Anti-strobe guard at high game speed (4x-5x): smoothly settle terminator at a calm reference angle
	# so the map NEVER flashes while the C++20 combat simulation continues using exact real-time hours!
	var target_h := sim_hour
	var blend_rate := 4.5
	if GameBridge.game_speed >= 4:
		target_h = 2.0
		blend_rate = 1.4
	if snap:
		_visual_world_hour = target_h
	else:
		var dh := fposmod(target_h - _visual_world_hour + 12.0, 24.0) - 12.0
		_visual_world_hour = fposmod(_visual_world_hour + dh * clampf(1.0 - exp(-blend_rate * delta), 0.0, 1.0), 24.0)
	if absf(_visual_world_hour - _last_pushed_vis_hour) > 0.03 or snap:
		var big_shift := absf(_visual_world_hour - _last_pushed_vis_hour) > 0.18 or snap
		_last_pushed_vis_hour = _visual_world_hour
		RenderingServer.global_shader_parameter_set(&"pw_visual_world_hour", _visual_world_hour)
		if s.has_method("render_set_day_night_visual"):
			s.call("render_set_day_night_visual", true, _visual_world_hour)
		if big_shift:
			_tactical_force_redraw = true


func start_war_goal_region_pick_mode(target_cid: int) -> void:
	_war_goal_pick_target_cid = target_cid
	set_tool_mode("pick_war_goal_region")


func set_war_goal_highlight_regions(rids: PackedInt32Array) -> void:
	if rids.is_empty() or GameBridge.sim == null or not GameBridge.sim.is_initialized():
		_war_goal_highlight_coords = PackedVector2Array()
	else:
		_war_goal_highlight_coords = GameBridge.sim.get_region_coords_by_ids(rids)
	if tactical_overlay != null:
		tactical_overlay.queue_redraw()


func clear_war_goal_highlights() -> void:
	_war_goal_highlight_coords = PackedVector2Array()
	if tactical_overlay != null:
		tactical_overlay.queue_redraw()


func _enqueue_dirty_chunks(ids: PackedInt32Array) -> void:
	for i in range(ids.size()):
		var cidx := int(ids[i])
		if cidx < 0 or cidx >= _chunk_own_texs.size():
			continue
		if not _pending_dirty_set.has(cidx):
			_pending_dirty_set[cidx] = true
			_pending_dirty_chunks.append(cidx)


func _flush_dirty_chunks_budgeted(max_chunks: int = 12) -> void:
	var s := GameBridge.sim
	if s == null or not s.is_initialized() or _chunk_own_texs.is_empty() or _pending_dirty_chunks.is_empty():
		return
	var n := mini(max_chunks, _pending_dirty_chunks.size())
	for _k in range(n):
		var cidx: int = _pending_dirty_chunks.pop_front()
		_pending_dirty_set.erase(cidx)
		if cidx < 0 or cidx >= _chunk_own_texs.size():
			continue
		var cx := cidx % chunk_grid.x
		var cy := cidx / chunk_grid.x
		var rect := _chunk_rects[cidx]
		var own_bytes: PackedByteArray = s.get_ownership_chunk_rgba8(cx, cy)
		_chunk_own_imgs[cidx].set_data(rect.size.x + 2, rect.size.y + 2, false, Image.FORMAT_RGBA8, own_bytes)
		_chunk_own_texs[cidx].update(_chunk_own_imgs[cidx])


func _on_sim_state_updated() -> void:
	var s := GameBridge.sim
	if s == null or not s.is_initialized() or _chunk_own_texs.is_empty():
		return

	# Partial GPU dirty-chunk update: ONLY modified 240x240 chunks upload via ptrcall (budgeted per frame to prevent spikes!)
	if _tex_upload_cooldown <= 0.0:
		var dirty_ids: PackedInt32Array = s.pop_dirty_chunks()
		if dirty_ids.size() > 0:
			_enqueue_dirty_chunks(dirty_ids)
			_flush_dirty_chunks_budgeted(12)
			_tex_upload_cooldown = 0.08 # Up to 12 Hz chunk upload matching 12 Hz C++20 sim!

	var dirty_reg_ids: PackedInt32Array = s.pop_dirty_region_chunks()
	if dirty_reg_ids.size() > 0:
		for i in range(dirty_reg_ids.size()):
			var cidx := dirty_reg_ids[i]
			if cidx < 0 or cidx >= _chunk_reg_texs.size():
				continue
			var cx := cidx % chunk_grid.x
			var cy := cidx / chunk_grid.x
			var rect := _chunk_rects[cidx]
			var reg_bytes: PackedByteArray = s.get_regions_chunk_rg8(cx, cy)
			_chunk_reg_imgs[cidx].set_data(rect.size.x + 2, rect.size.y + 2, false, Image.FORMAT_RG8, reg_bytes)
			_chunk_reg_texs[cidx].update(_chunk_reg_imgs[cidx])

	if s.consume_palette_dirty():
		var pal_bytes: PackedByteArray = s.get_country_palette_rgba8()
		palette_img.set_data(256, 2, false, Image.FORMAT_RGBA8, pal_bytes)
		palette_tex.update(palette_img)

	_refresh_live_caches()


func _refresh_live_caches() -> void:
	var s := GameBridge.sim
	if s == null or not s.is_initialized():
		return
	var pid := GameBridge.player_country_id

	# Player-only active lasso orders (0..3 items; ZERO AI lasso marshalling!)
	var had_lassos := not _active_lassos.is_empty()
	_active_lassos = s.get_player_lasso_orders(pid)
	if had_lassos or not _active_lassos.is_empty():
		tactical_overlay.queue_redraw()

	# Drop dead or freshly garrisoned units from current open-map selection via fast C++ ptrcall
	if not _selected_unit_ids_packed.is_empty():
		var kept_pk: PackedInt64Array = s.filter_alive_open_units(_selected_unit_ids_packed)
		if kept_pk.size() != _selected_unit_ids_packed.size():
			selected_unit_ids.clear()
			for i in range(kept_pk.size()):
				selected_unit_ids.append(int(kept_pk[i]))
			selected_unit_id = selected_unit_ids[0] if not selected_unit_ids.is_empty() else -1
			_emit_selection_changed()

	# Pre-classified player events directly from C++ (ZERO per-event get_country_info() calls!)
	var evs: Array = s.pop_recent_events_for_player(pid)
	for ev in evs:
		if not (ev is Dictionary):
			continue
		var cat := str(ev.get("category", "info"))
		var msg := str(ev.get("message", ""))
		var aid := int(ev.get("actor_id", 0))
		var tid := int(ev.get("target_id", 0))
		var ev_x := float(ev.get("x", 0.0))
		var ev_y := float(ev.get("y", 0.0))

		if msg != "":
			GameBridge.notification_received.emit(cat, msg)
			GameBridge.event_received.emit(ev)
		if cat == "nuke_launch":
			AudioSynth.play_nuke_alarm(ev_x, ev_y, aid == pid or tid == pid)
			_tactical_force_redraw = true
		elif cat == "nuke" or cat == "nuke_intercepted":
			_tactical_force_redraw = true
		elif cat == "war":
			AudioSynth.play_war_horn(ev_x, ev_y, aid == pid or tid == pid)
		elif cat == "sector_capture" or cat == "capture":
			if ev_x > 0.1 or ev_y > 0.1:
				AudioSynth.play_sector_capture(ev_x, ev_y)
		elif cat == "build_complete":
			if aid == pid:
				AudioSynth.play_build_complete()
		elif cat == "research":
			if aid == pid:
				AudioSynth.play_tech_unlocked()
		elif cat == "diplo_alliance" or cat == "unification" or cat == "colony" or cat == "peace":
			if aid == pid or tid == pid:
				AudioSynth.play_alliance()
		elif cat == "capitulation_ready":
			if aid == pid:
				AudioSynth.play_alliance()
				GameBridge.peace_conference_ready.emit({"winner_id": aid, "loser_id": tid})
		elif cat == "diplo_rejected" or cat == "border_blocked":
			if aid == pid or aid == 0:
				AudioSynth.play_diplo_reject()
		elif cat == "combat_tick":
			if visible:
				var best_b: Vector2 = s.get_closest_battle_to(camera.position, map_scale)
				if best_b.x > 0.1 or best_b.y > 0.1:
					AudioSynth.play_battle_gunfire(best_b.x, best_b.y)
				elif ev_x > 0.1 or ev_y > 0.1:
					AudioSynth.play_battle_gunfire(ev_x, ev_y)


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


func _on_nuke_launched(_from_pos: Vector2, to_pos: Vector2, aid: int, tid: int) -> void:
	AudioSynth.play_nuke_alarm(to_pos.x, to_pos.y, aid == GameBridge.player_country_id or tid == GameBridge.player_country_id)
	_tactical_force_redraw = true


func _process(delta: float) -> void:
	_time_sec += delta
	if _tex_upload_cooldown > 0.0:
		_tex_upload_cooldown -= delta

	if not visible:
		if weather_precip_overlay != null and weather_precip_overlay.visible:
			weather_precip_overlay.visible = false
		return

	# O(1) WeatherGrid GPU texture sync (only re-uploads tiny 96x48 image when WeatherGrid version changes!)
	_refresh_weather_textures(false)
	_update_day_night_visual(delta, false)

	# Live Viewport AoI reporting to host (~5 Hz or immediately on significant camera pan/zoom -> 20-30 Hz visible unit priority!)
	if GameBridge.is_multiplayer and not GameBridge.is_host and GameBridge.net_state == GameBridge.NetState.IN_GAME:
		_aoi_send_timer += delta
		var cam_rect_aoi := city_overlay.get_expanded_frustum() if city_overlay != null else Rect2(Vector2.ZERO, Vector2(grid_size) * map_scale)
		var pan_thresh := maxf(30.0, cam_rect_aoi.size.x * 0.14)
		var big_pan := camera.position.distance_to(_last_aoi_cam_pos) >= pan_thresh or absf(camera.zoom.x - _last_aoi_zoom) >= maxf(0.10, _last_aoi_zoom * 0.12)
		if _aoi_send_timer >= 0.20 or (big_pan and _aoi_send_timer >= 0.05):
			_aoi_send_timer = 0.0
			_last_aoi_cam_pos = camera.position
			_last_aoi_zoom = camera.zoom.x
			GameBridge.send_client_viewport(cam_rect_aoi, camera.zoom.x, map_scale)

		# Smooth 12 Hz dirty map chunk GPU upload on MP client (decoupled from 200ms HUD refresh!)
		if _tex_upload_cooldown <= 0.0 and GameBridge.sim != null and GameBridge.sim.is_initialized() and not _chunk_own_texs.is_empty():
			var d_ids: PackedInt32Array = GameBridge.sim.pop_dirty_chunks()
			if d_ids.size() > 0:
				_enqueue_dirty_chunks(d_ids)
				_tex_upload_cooldown = 0.08

	if not _pending_dirty_chunks.is_empty():
		_flush_dirty_chunks_budgeted(12)

	# Rebuild GPU flag atlas & country labels automatically whenever any passport/formable changes a flag!
	if GameBridge.sim != null and GameBridge.sim.is_initialized() and GameBridge.sim.has_method("get_flag_atlas_version"):
		var cur_fv := int(GameBridge.sim.call("get_flag_atlas_version"))
		if cur_fv != _last_flag_atlas_ver and _last_flag_atlas_ver >= 0:
			_last_flag_atlas_ver = cur_fv
			var fresh_c: Array = GameBridge.sim.call("get_all_countries_summary")
			_rebuild_flag_atlas_and_colors(fresh_c)
			if GameBridge.sim.has_method("get_label_layout_version"):
				_last_label_layout_ver = int(GameBridge.sim.call("get_label_layout_version"))
			if city_overlay != null:
				if GameBridge.sim.has_method("get_country_labels_compact"):
					city_overlay.load_country_labels(GameBridge.sim.call("get_country_labels_compact"), map_scale)
				else:
					city_overlay.load_country_labels(fresh_c, map_scale)

	# Refresh country label positions/scale & GPU flag bounding boxes immediately whenever territories/capitals change
	if GameBridge.sim != null and GameBridge.sim.is_initialized() and GameBridge.sim.has_method("get_label_layout_version"):
		var cur_lv := int(GameBridge.sim.call("get_label_layout_version"))
		if cur_lv != _last_label_layout_ver and _last_label_layout_ver >= 0:
			_last_label_layout_ver = cur_lv
			_refresh_flag_bounds_texture()
			if city_overlay != null and GameBridge.sim.has_method("get_country_labels_compact"):
				city_overlay.load_country_labels(GameBridge.sim.call("get_country_labels_compact"), map_scale)

	# Step fading local move-confirmation ripples
	if not _local_move_ripples.is_empty():
		var dt_r := clampf(delta, 0.0, 0.05)
		for ri in range(_local_move_ripples.size() - 1, -1, -1):
			_local_move_ripples[ri]["t"] = float(_local_move_ripples[ri]["t"]) + dt_r
			if float(_local_move_ripples[ri]["t"]) >= float(_local_move_ripples[ri]["dur"]):
				_local_move_ripples.remove_at(ri)
		tactical_overlay.queue_redraw()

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

	# Coalesced once-per-frame hover resolution (prevents 12-16x/frame C++ & HUD thrash during fast mouse sweeps!)
	if _hover_dirty and GameBridge.sim != null and GameBridge.sim.is_initialized():
		_hover_dirty = false
		var hwpos := _viewport_to_world(_pending_hover_vp_pos)
		_last_mouse_world = hwpos
		var hcell := _screen_to_cell(hwpos)
		var hcx := int(hcell.x)
		var hcy := int(hcell.y)
		var hcid: int = GameBridge.sim.get_country_at_cell(hcx, hcy)
		var hrid: int = GameBridge.sim.get_region_at_cell(hcx, hcy)
		hovered_country = hcid
		if hcid != _last_emit_hov_cid or hrid != _last_emit_hov_rid:
			_last_emit_hov_cid = hcid
			_last_emit_hov_rid = hrid
			cell_hovered.emit(hcid, hrid, Vector2i(hcx, hcy))

	# Push global shader selection/hover uniforms in O(1) ONLY when changed
	if hovered_country != _last_u_hov:
		_last_u_hov = hovered_country
		RenderingServer.global_shader_parameter_set(&"pw_hovered_country", hovered_country)
	if selected_country != _last_u_sel_c:
		_last_u_sel_c = selected_country
		RenderingServer.global_shader_parameter_set(&"pw_selected_country", selected_country)
	if selected_region != _last_u_sel_r:
		_last_u_sel_r = selected_region
		RenderingServer.global_shader_parameter_set(&"pw_selected_region", selected_region)

	# Smooth exponential zoom strictly locked to cursor world anchor!
	var cur_z := camera.zoom.x
	var z_blend := 1.0 - exp(-15.0 * delta)
	var new_z := lerpf(cur_z, _target_zoom, z_blend)
	if absf(new_z - _target_zoom) < 0.0008:
		new_z = _target_zoom
	camera.zoom = Vector2(new_z, new_z)
	if absf(new_z - _last_u_zoom) > 0.025:
		_last_u_zoom = new_z
		RenderingServer.global_shader_parameter_set(&"pw_camera_zoom", new_z)

	var vp_half := get_viewport_rect().size * 0.5
	if _has_zoom_anchor:
		var anchored_pos := _zoom_anchor_world - (_zoom_anchor_screen - vp_half) / maxf(0.1, new_z)
		var wrapped_anc := _clamped_pos(anchored_pos)
		var wrap_shift_x := wrapped_anc.x - anchored_pos.x
		if absf(wrap_shift_x) > 1.0:
			_zoom_anchor_world.x += wrap_shift_x
		camera.position = wrapped_anc
		_target_cam_pos = camera.position
		if absf(new_z - _target_zoom) < 0.001:
			_has_zoom_anchor = false
	else:
		# Smooth KeybindManager-driven camera movement & zoom (blocked while typing or inside fullscreen modal)
		var pan_blocked := KeybindManager.is_text_input_focused()
		if not pan_blocked and keyboard_pan_blocked_cb.is_valid():
			pan_blocked = bool(keyboard_pan_blocked_cb.call())
		if not pan_blocked:
			var move := Vector2.ZERO
			if KeybindManager.is_action_held("cam_up") or Input.is_key_pressed(KEY_UP): move.y -= 1.0
			if KeybindManager.is_action_held("cam_down") or Input.is_key_pressed(KEY_DOWN): move.y += 1.0
			if KeybindManager.is_action_held("cam_left") or Input.is_key_pressed(KEY_LEFT): move.x -= 1.0
			if KeybindManager.is_action_held("cam_right") or Input.is_key_pressed(KEY_RIGHT): move.x += 1.0
			if move != Vector2.ZERO:
				var fast_mult := 1.9 if KeybindManager.is_action_held("cam_fast") else 1.0
				var pan_spd := 640.0 * fast_mult * GameBridge.cam_pan_sensitivity / maxf(0.24, new_z)
				_target_cam_pos = _clamped_pos(_target_cam_pos + move.normalized() * pan_spd * delta)
			if KeybindManager.is_action_held("cam_zoom_in"):
				zoom_step_centered(1.0 + 1.4 * delta * clampf(GameBridge.cam_zoom_speed, 0.5, 2.0))
			elif KeybindManager.is_action_held("cam_zoom_out"):
				zoom_step_centered(1.0 / (1.0 + 1.4 * delta * clampf(GameBridge.cam_zoom_speed, 0.5, 2.0)))

		var p_blend := 1.0 - exp(-18.0 * delta)
		var shortest_dx := _wrap_world_dx(camera.position.x, _target_cam_pos.x)
		var next_x := _wrap_world_x(camera.position.x + shortest_dx * p_blend)
		var next_y := clampf(lerpf(camera.position.y, _target_cam_pos.y, p_blend), 0.0, _world_h())
		camera.position = Vector2(next_x, next_y)

	# Redraw CityOverlay & user tool overlay ONLY when camera moved or zoomed
	var cam_moved := camera.position.distance_squared_to(_last_cam_pos) > 0.04 or absf(new_z - _last_cam_zoom) > 0.0008
	if cam_moved:
		_last_cam_pos = camera.position
		_last_cam_zoom = new_z
		if city_overlay != null:
			city_overlay.queue_redraw()
		if not _active_lassos.is_empty() or not _deal_give_polygons.is_empty() or not _deal_take_polygons.is_empty() or not _deal_give_coords.is_empty() or not _deal_take_coords.is_empty():
			tactical_overlay.queue_redraw()

	# Distance-attenuated exponentially-damped camera shake for nuclear detonations (dt-clamped!)
	if _shake_amp > 0.05:
		var dt_s := clampf(delta, 0.0, 0.05)
		_shake_phase += dt_s * 42.0
		_shake_amp *= exp(-3.4 * dt_s)
		var inv_z_s := 1.0 / maxf(0.35, camera.zoom.x)
		camera.offset = Vector2(sin(_shake_phase * 1.3), cos(_shake_phase * 1.9)) * (_shake_amp * inv_z_s)
	elif camera.offset != Vector2.ZERO:
		camera.offset = Vector2.ZERO

	# Single C++20 RenderingServer batched tactical render + interpolation + VFX step (ZERO GDScript per-unit loops!)
	var s := GameBridge.sim
	var cam_rect := city_overlay.get_expanded_frustum() if city_overlay != null else Rect2(Vector2.ZERO, Vector2(grid_size) * map_scale)
	_update_visible_world_copies(cam_rect)
	if s != null and s.is_initialized() and tactical_units_canvas != null:
		var aud_triplets: PackedFloat32Array = s.render_step_and_draw_tactical(
			tactical_units_canvas.get_canvas_item(),
			delta, _time_sec, cam_rect, new_z, map_scale,
			GameBridge.player_country_id, _last_mouse_world,
			_selected_unit_ids_packed, _tactical_force_redraw
		)
		_tactical_force_redraw = false
		var an := aud_triplets.size()
		var ai := 0
		while ai + 2 < an:
			var skind := int(aud_triplets[ai])
			var ax := aud_triplets[ai + 1]
			var ay := aud_triplets[ai + 2]
			if skind == -2:
				AudioSynth.play_nuke_explosion(ax, ay)
				var dx_w := _wrap_world_dx(camera.position.x, ax * map_scale)
				var dy_w := ay * map_scale - camera.position.y
				var d_w := sqrt(dx_w * dx_w + dy_w * dy_w)
				var att := clampf(1.0 - d_w / maxf(480.0, 960.0 / maxf(0.24, new_z)), 0.0, 1.0)
				if att > 0.08:
					_shake_amp = maxf(_shake_amp, 8.5 * att)
			elif skind == -3:
				AudioSynth.play_abm_intercept(ax, ay)
			elif skind < 0:
				AudioSynth.play_unit_explosion(ax, ay)
			else:
				AudioSynth.play_weapon_fire(skind, ax, ay)
			ai += 3

	if weather_precip_overlay != null:
		var show_precip := visible and (GameBridge.weather_visual_quality >= 2) and (new_z >= 0.42) and (weather_tex != null)
		weather_precip_overlay.visible = show_precip
		if show_precip and _weather_precip_mat != null:
			_weather_precip_mat.set_shader_parameter("cam_pos", camera.position)
			_weather_precip_mat.set_shader_parameter("cam_zoom", new_z)
			_weather_precip_mat.set_shader_parameter("vp_size", get_viewport_rect().size)
			_weather_precip_mat.set_shader_parameter("full_map_size", Vector2(float(grid_size.x), float(grid_size.y)))
			_weather_precip_mat.set_shader_parameter("map_scale", map_scale)

	if _drawing_lasso or _draft_lasso_active or _box_dragging or tool_mode == "build_base" or tool_mode == "deploy_base_target" or tool_mode == "nuke_tac" or tool_mode == "nuke_strat" or tool_mode == "disembark_target" or tool_mode == "trade_port_target" or tool_mode == "naval_escort_target" or tool_mode == "naval_blockade_target" or tool_mode == "air_mission_target" or tool_mode == "pick_war_goal_region" or tool_mode.begins_with("sandbox_") or not _deal_give_polygons.is_empty() or not _deal_take_polygons.is_empty() or not _deal_give_coords.is_empty() or not _deal_take_coords.is_empty() or not _war_goal_highlight_coords.is_empty():
		tactical_overlay.queue_redraw()


func _clamped_pos(pos: Vector2) -> Vector2:
	# Google-Maps-style horizontal world wrap + vertical polar clamp
	return Vector2(
		_wrap_world_x(pos.x),
		clampf(pos.y, 0.0, _world_h())
	)


func _viewport_to_world(vp_pos: Vector2) -> Vector2:
	# Unified screen/viewport -> world map transform across 1080p/2K/4K, HiDPI (125-150%), canvas_items/expand & any zoom
	return get_global_transform_with_canvas().affine_inverse() * vp_pos


func _screen_to_cell(world_pos: Vector2) -> Vector2:
	var inv_ms := 1.0 / maxf(0.001, map_scale)
	var gw := float(maxi(1, grid_size.x))
	var cx := fposmod(world_pos.x * inv_ms, gw)
	if cx >= gw:
		cx = 0.0
	return Vector2(
		cx,
		clampf(world_pos.y * inv_ms, 0.0, float(grid_size.y - 1))
	)


func zoom_step_centered(factor: float) -> void:
	_has_zoom_anchor = false
	_target_zoom = clampf(_target_zoom * factor, MIN_ZOOM, MAX_ZOOM)


func focus_on_selected_army() -> bool:
	var sel := get_selected_units_dicts()
	if sel.is_empty():
		return false
	var sx := 0.0
	var sy := 0.0
	for u in sel:
		sx += float(u.get("x", 0.0))
		sy += float(u.get("y", 0.0))
	var cx := sx / float(sel.size())
	var cy := sy / float(sel.size())
	focus_on_world_point(cx, cy, maxf(camera.zoom.x, 2.2))
	return true


func select_all_visible_own_units() -> int:
	if GameBridge.sim == null or not GameBridge.sim.call("is_initialized"):
		return 0
	var cam_rect := city_overlay.get_expanded_frustum() if city_overlay != null else Rect2(Vector2.ZERO, Vector2(grid_size) * map_scale)
	var inv_ms := 1.0 / maxf(0.001, map_scale)
	var cmin := cam_rect.position * inv_ms
	var cmax := (cam_rect.position + cam_rect.size) * inv_ms
	var pid := GameBridge.player_country_id
	var all_u: Array = GameBridge.sim.call("get_units_snapshot")
	var gw_f := float(grid_size.x)
	var picked: Array[int] = []
	for u in all_u:
		if int(u.get("country_id", 0)) != pid:
			continue
		if int(u.get("garrison_base_id", 0)) > 0 or int(u.get("embarked_ship_id", 0)) > 0:
			continue
		var ux := float(u.get("x", 0.0))
		var uy := float(u.get("y", 0.0))
		if uy < cmin.y or uy > cmax.y:
			continue
		if (ux >= cmin.x and ux <= cmax.x) or (ux - gw_f >= cmin.x and ux - gw_f <= cmax.x) or (ux + gw_f >= cmin.x and ux + gw_f <= cmax.x):
			picked.append(int(u.get("id", 0)))
	if not picked.is_empty():
		select_unit_group(picked)
	return picked.size()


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
		elif mb.button_index == MOUSE_BUTTON_MIDDLE or (mb.button_index == MOUSE_BUTTON_RIGHT and ((tool_mode == "select" and selected_unit_ids.is_empty()) or tool_mode == "deal_region" or tool_mode == "deal_lasso" or tool_mode == "deal_lasso_give" or tool_mode == "deal_lasso_take")):
			_panning = mb.pressed
			_has_zoom_anchor = false
			_last_mouse_screen = mb.position
		elif mb.button_index == MOUSE_BUTTON_RIGHT and mb.pressed:
			if _draft_lasso_active:
				cancel_draft_lasso()
			if tool_mode != "select" and not editor_active:
				set_tool_mode("select")
			elif not selected_unit_ids.is_empty():
				var wpos_r := _viewport_to_world(mb.position)
				var cell := _screen_to_cell(wpos_r)
				# Check if RMB clicked on a friendly operational Military Base OR friendly Transport Ship!
				var rmb_hit: Dictionary = GameBridge.sim.pick_tactical_entity_at(wpos_r, camera.zoom.x, GameBridge.player_country_id, true)
				if not rmb_hit.is_empty():
					var rkind := str(rmb_hit.get("kind", ""))
					if rkind == "base" and int(rmb_hit.get("id", -1)) > 0:
						GameBridge.submit_command({
							"action": "garrison_to_base",
							"unit_ids": selected_unit_ids.duplicate(),
							"base_id": int(rmb_hit["id"]),
						})
						GameBridge.notification_received.emit("info_toast", "Отряды направлены в гарнизон: " + str(rmb_hit.get("name", "")))
						AudioSynth.play_unit_move(cell.x, cell.y)
						_tactical_force_redraw = true
						return
					elif rkind == "transport" and int(rmb_hit.get("ship_id", -1)) > 0:
						var target_sid := int(rmb_hit["ship_id"])
						var land_ids: Array[int] = []
						for su in get_selected_units_dicts():
							if int(su.get("domain", 0)) == 0:
								land_ids.append(int(su.get("id", 0)))
						if not land_ids.is_empty():
							GameBridge.submit_command({
								"action": "embark_units",
								"unit_ids": land_ids,
								"ship_id": target_sid,
							})
							AudioSynth.play_unit_move(cell.x, cell.y)
							_tactical_force_redraw = true
							return

				if selected_unit_ids.size() == 1:
					predict_local_move_order(selected_unit_ids, cell.x, cell.y)
					GameBridge.submit_command({
						"action": "move_unit",
						"unit_id": selected_unit_ids[0],
						"x": cell.x,
						"y": cell.y,
					})
				else:
					predict_local_move_order(selected_unit_ids, cell.x, cell.y)
					GameBridge.submit_command({
						"action": "move_units_group",
						"unit_ids": selected_unit_ids.duplicate(),
						"x": cell.x,
						"y": cell.y,
					})
				AudioSynth.play_unit_move(cell.x, cell.y)
				tactical_overlay.queue_redraw()
		elif mb.button_index == MOUSE_BUTTON_LEFT:
			_handle_left_click(mb.pressed, mb.position)

	elif event is InputEventMouseMotion:
		var mm := event as InputEventMouseMotion
		if _panning:
			_has_zoom_anchor = false
			var d := (mm.position - _last_mouse_screen) / maxf(0.25, camera.zoom.x)
			camera.position = _clamped_pos(camera.position - d)
			_target_cam_pos = camera.position
			_last_mouse_screen = mm.position
		else:
			_pending_hover_vp_pos = mm.position
			_hover_dirty = true

			if _lmb_down and tool_mode == "select" and not editor_active:
				if mm.position.distance_to(_box_start_screen) > 8.0:
					var wpos_b := _viewport_to_world(mm.position)
					_last_mouse_world = wpos_b
					_box_dragging = true
					_box_end_world = wpos_b
					tactical_overlay.queue_redraw()
			elif _drawing_lasso:
				var wpos_l := _viewport_to_world(mm.position)
				_last_mouse_world = wpos_l
				var cell_l := _screen_to_cell(wpos_l)
				var min_step := clampf(3.2 / maxf(0.45, camera.zoom.x), 1.2, 4.8) if grid_size.x >= 2048 else 2.0
				if _lasso_points.is_empty() or _lasso_points[_lasso_points.size() - 1].distance_to(cell_l) > min_step:
					_lasso_points.append(cell_l)
					tactical_overlay.queue_redraw()
			elif editor_active and tool_mode == "editor_brush" and Input.is_mouse_button_pressed(MOUSE_BUTTON_LEFT):
				var wpos_e := _viewport_to_world(mm.position)
				_last_mouse_world = wpos_e
				var cell_e := _screen_to_cell(wpos_e)
				GameBridge.sim.call("editor_paint_territory", editor_country_id, editor_region_id,
					cell_e.x, cell_e.y, editor_brush_radius, editor_terrain_override)
				_tex_upload_cooldown = 0.0
				_on_sim_state_updated()


func _handle_left_click(pressed: bool, vp_pos: Vector2 = Vector2(-1.0, -1.0)) -> void:
	var click_vp := vp_pos if vp_pos.x >= 0.0 else get_viewport().get_mouse_position()
	var wpos := _viewport_to_world(click_vp)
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

	if tool_mode.begins_with("sandbox_") and pressed:
		sandbox_map_clicked.emit(tool_mode, cell)
		tactical_overlay.queue_redraw()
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

	if tool_mode == "deal_lasso" or tool_mode == "deal_lasso_give" or tool_mode == "deal_lasso_take":
		if pressed:
			_drawing_lasso = true
			_lasso_points = PackedVector2Array([cell])
			tactical_overlay.queue_redraw()
		elif _drawing_lasso:
			_drawing_lasso = false
			if _lasso_points.size() >= 3 and _deal_partner_id > 0:
				var dmode := "give" if tool_mode == "deal_lasso_give" else ("take" if tool_mode == "deal_lasso_take" else "auto")
				var prev: Dictionary = GameBridge.sim.call("preview_deal_lasso_polygon", GameBridge.player_country_id, _deal_partner_id, _lasso_points, dmode)
				if bool(prev.get("valid", false)):
					var poly_dup := _lasso_points.duplicate()
					deal_lasso_completed.emit(poly_dup, prev, dmode)
				else:
					AudioSynth.play_diplo_reject()
					if dmode == "give":
						GameBridge.notification_received.emit("info_toast", "Внутри Лассо (Отдать) нет ваших территорий — обведите свои земли")
					elif dmode == "take":
						GameBridge.notification_received.emit("info_toast", "Внутри Лассо (Запросить) нет территорий выбранного партнёра")
					else:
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
					var err_r := str(preview.get("error_reason", ""))
					if err_r == "no_war_targets":
						GameBridge.notification_received.emit("border_blocked", "Внутри контура нет территорий стран, с которыми идёт война. Сначала объявите войну.")
					elif err_r == "unreachable_targets":
						GameBridge.notification_received.emit("border_blocked", "Выделенный участок врага недостижим по суше (отделён водой или нейтральной границей).")
					elif err_r == "polygon_too_small":
						GameBridge.notification_received.emit("border_blocked", "Контур лассо слишком мал. Обведите более крупную область территории врага.")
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

	if tool_mode == "pick_war_goal_region" and pressed:
		var cid_wg: int = GameBridge.sim.call("get_country_at_cell", int(cell.x), int(cell.y))
		var rid_wg: int = GameBridge.sim.call("get_region_at_cell", int(cell.x), int(cell.y))
		if rid_wg > 0 and (_war_goal_pick_target_cid <= 0 or cid_wg == _war_goal_pick_target_cid):
			selected_region = rid_wg
			war_goal_region_picked.emit(rid_wg)
			AudioSynth.play_confirm()
			set_tool_mode("select")
		else:
			GameBridge.notification_received.emit("info_toast", "Выберите регион, принадлежащий целевой стране.")
			AudioSynth.play_diplo_reject()
		return

	if tool_mode == "pick_capital" and pressed:
		var cid_c: int = GameBridge.sim.call("get_country_at_cell", int(cell.x), int(cell.y))
		var rid_c: int = GameBridge.sim.call("get_region_at_cell", int(cell.x), int(cell.y))
		var want_cid := _capital_pick_cid if _capital_pick_cid > 0 else GameBridge.player_country_id
		if cid_c == want_cid and rid_c > 0:
			selected_region = rid_c
			capital_region_picked.emit(rid_c)
			AudioSynth.play_confirm()
			set_tool_mode("select")
		else:
			GameBridge.notification_received.emit("info_toast", "Выберите город, принадлежащий вашей стране.")
			AudioSynth.play_diplo_reject()
		return

	if (tool_mode == "nuke_tac" or tool_mode == "nuke_strat") and pressed:
		var is_strat := (tool_mode == "nuke_strat")
		var prev_n: Dictionary = GameBridge.sim.call("get_nuke_launch_preview", GameBridge.player_country_id, cell.x, cell.y, is_strat)
		if not bool(prev_n.get("valid", false)):
			AudioSynth.play_diplo_reject()
			GameBridge.notification_received.emit("border_blocked", str(prev_n.get("reason", "Запуск ядерного заряда невозможен.")))
			return
		var tcid: int = GameBridge.sim.call("get_country_at_cell", int(cell.x), int(cell.y))
		GameBridge.submit_command({
			"action": "nuke_strike",
			"x": cell.x,
			"y": cell.y,
			"strategic": is_strat,
			"target_country": tcid,
		})
		set_tool_mode("select")
		return

	if tool_mode == "disembark_target" and pressed:
		if _order_ship_id > 0:
			GameBridge.submit_command({
				"action": "disembark_ship",
				"ship_id": _order_ship_id,
				"x": cell.x,
				"y": cell.y,
			})
			AudioSynth.play_unit_move(cell.x, cell.y)
		_order_ship_id = -1
		set_tool_mode("select")
		return

	if tool_mode == "trade_port_target" and pressed:
		var rid_tr: int = GameBridge.sim.call("get_region_at_cell", int(cell.x), int(cell.y))
		if _order_ship_id > 0 and rid_tr > 0:
			GameBridge.submit_command({
				"action": "create_trade_route",
				"ship_id": _order_ship_id,
				"port_a": 0,
				"port_b": rid_tr,
			})
			AudioSynth.play_confirm()
			_order_ship_id = -1
			set_tool_mode("select")
		else:
			AudioSynth.play_diplo_reject()
			GameBridge.notification_received.emit("info_toast", "Кликните по прибрежному порту назначения для торгового маршрута.")
		return

	if tool_mode == "naval_escort_target" and pressed:
		var pick_e: Dictionary = GameBridge.sim.pick_tactical_entity_at(wpos, camera.zoom.x, GameBridge.player_country_id, false)
		var target_sid := -1
		for pu in pick_e.get("units", []):
			if int(pu.get("domain", 0)) == 2:
				target_sid = int(pu.get("id", -1))
				break
		if target_sid > 0 and not _order_unit_ids.is_empty():
			GameBridge.submit_command({
				"action": "naval_escort",
				"unit_ids": _order_unit_ids.duplicate(),
				"target_ship_id": target_sid,
			})
			AudioSynth.play_confirm()
			_order_unit_ids.clear()
			set_tool_mode("select")
		else:
			AudioSynth.play_diplo_reject()
			GameBridge.notification_received.emit("info_toast", "Кликните по вашему транспортному или торговому кораблю для эскорта.")
		return

	if tool_mode == "naval_blockade_target" and pressed:
		if not _order_unit_ids.is_empty():
			GameBridge.submit_command({
				"action": "naval_blockade",
				"unit_ids": _order_unit_ids.duplicate(),
				"x": cell.x,
				"y": cell.y,
			})
			AudioSynth.play_unit_move(cell.x, cell.y)
		_order_unit_ids.clear()
		set_tool_mode("select")
		return

	if tool_mode == "air_mission_target" and pressed:
		if not _order_unit_ids.is_empty():
			GameBridge.submit_command({
				"action": "air_mission",
				"unit_ids": _order_unit_ids.duplicate(),
				"mission": _order_air_mission,
				"x": cell.x,
				"y": cell.y,
			})
			AudioSynth.play_unit_move(cell.x, cell.y)
		_order_unit_ids.clear()
		set_tool_mode("select")
		return

	if pressed:
		_lmb_down = true
		_box_dragging = false
		_box_start_screen = click_vp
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
			var hit_pk: PackedInt64Array = GameBridge.sim.select_units_in_rect(GameBridge.player_country_id, sel_rect, map_scale)
			selected_unit_ids.clear()
			for i in range(hit_pk.size()):
				selected_unit_ids.append(int(hit_pk[i]))
			selected_unit_id = selected_unit_ids[0] if not selected_unit_ids.is_empty() else -1
			_emit_selection_changed()
			if not selected_unit_ids.is_empty():
				AudioSynth.play_click()
			tactical_overlay.queue_redraw()
			return

		var click_screen := click_vp
		var pick: Dictionary = GameBridge.sim.pick_tactical_entity_at(wpos, camera.zoom.x, GameBridge.player_country_id, false)
		var pkind := str(pick.get("kind", ""))
		if pkind == "base":
			military_base_clicked.emit(int(pick["id"]))
			AudioSynth.play_click()
			return
		elif pkind == "battle":
			battle_clicked.emit(int(pick.get("attacker_id", 0)), int(pick.get("defender_id", 0)))
			AudioSynth.play_click()
			return
		elif pkind == "airbase" or pkind == "stack":
			var p_ids: PackedInt64Array = pick.get("unit_ids", PackedInt64Array())
			var p_units: Array = pick.get("units", [])
			selected_unit_ids.clear()
			for i in range(p_ids.size()):
				selected_unit_ids.append(int(p_ids[i]))
			selected_unit_id = selected_unit_ids[0] if not selected_unit_ids.is_empty() else -1
			_emit_selection_changed()
			unit_stack_clicked.emit(p_units, pkind == "airbase", click_screen)
			AudioSynth.play_click()
			return

		selected_unit_ids.clear()
		selected_unit_id = -1
		_emit_selection_changed()
		unit_stack_clicked.emit([], false, Vector2.ZERO)
		var cid: int = GameBridge.sim.get_country_at_cell(int(cell.x), int(cell.y))
		var rid: int = GameBridge.sim.get_region_at_cell(int(cell.x), int(cell.y))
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


func trigger_spawn_ping(map_x: float, map_y: float) -> void:
	_local_move_ripples.append({
		"pos": Vector2(map_x, map_y) * map_scale,
		"t": 0.0,
		"dur": 0.85,
		"color": Color(0.95, 0.72, 0.24, 0.96),
	})
	if _local_move_ripples.size() > 24:
		_local_move_ripples.pop_front()
	if tactical_overlay != null:
		tactical_overlay.queue_redraw()


func _draw_tactical_overlay() -> void:
	var z := maxf(0.24, camera.zoom.x)
	var inv_z := 1.0 / z
	var cam_rect := city_overlay.get_expanded_frustum() if city_overlay != null else Rect2(Vector2.ZERO, Vector2(grid_size) * map_scale)
	var world_w := _world_w()
	var k_rng := _visible_world_copy_range(cam_rect)

	for k_copy in range(k_rng.x, k_rng.y + 1):
		var shift_x := float(k_copy) * world_w
		tactical_overlay.draw_set_transform(Vector2(shift_x, 0.0), 0.0, Vector2.ONE)
		var local_cam_rect := Rect2(cam_rect.position - Vector2(shift_x, 0.0), cam_rect.size)

		# 1. Active Lasso Orders — PLAYER ONLY (bbox frustum cull per repeating copy!)
		for order in _active_lassos:
			if int(order.get("country_id", 0)) != GameBridge.player_country_id:
				continue
			var pts: PackedVector2Array = order.get("points", PackedVector2Array())
			if pts.size() < 2:
				continue
			var scaled := PackedVector2Array()
			var pmin := Vector2(1e9, 1e9)
			var pmax := Vector2(-1e9, -1e9)
			var prev_x := float(pts[0].x) * map_scale
			for idx_p in range(pts.size()):
				var p := pts[idx_p]
				var wx_p := float(p.x) * map_scale
				if idx_p > 0:
					wx_p = prev_x + _wrap_world_dx(prev_x, wx_p)
				prev_x = wx_p
				var wp := Vector2(wx_p, float(p.y) * map_scale)
				pmin.x = minf(pmin.x, wp.x); pmin.y = minf(pmin.y, wp.y)
				pmax.x = maxf(pmax.x, wp.x); pmax.y = maxf(pmax.y, wp.y)
				scaled.append(wp)
			var poly_bbox := Rect2(pmin, (pmax - pmin).max(Vector2(1.0, 1.0)))
			if not local_cam_rect.intersects(poly_bbox):
				continue
			var amode: int = clampi(int(order.get("attack_mode", 1)), 0, 3)
			var col := _attack_mode_plan_color(amode, 0.92)
			var line_w := _attack_mode_line_width(amode)
			var is_arrow := bool(order.get("arrow_mode", false))
			if not is_arrow and scaled.size() >= 3:
				tactical_overlay.draw_colored_polygon(scaled, Color(col.r, col.g, col.b, 0.14 if amode == 0 else (0.20 if amode >= 2 else 0.16)))
				scaled.append(scaled[0])
			tactical_overlay.draw_polyline(scaled, col, line_w * inv_z, false)
			if amode == 2:
				# Assault: bold pulsing outer accent stroke
				var p_a := 0.25 + 0.25 * sin(_time_sec * 6.5)
				tactical_overlay.draw_polyline(scaled, Color(col.r, col.g, col.b, p_a), (line_w + 2.4) * inv_z, false)
			if is_arrow and scaled.size() >= 2:
				var tip := scaled[scaled.size() - 1]
				var prev := scaled[scaled.size() - 2]
				var dir := (tip - prev).normalized()
				var perp := Vector2(-dir.y, dir.x)
				var h_len := (16.0 if amode == 3 else (14.5 if amode == 2 else (11.5 if amode == 0 else 13.0))) * inv_z
				var h_wid := (7.5 if amode >= 2 else 6.0) * inv_z
				var head := PackedVector2Array([tip, tip - dir * h_len + perp * h_wid, tip - dir * h_len - perp * h_wid])
				tactical_overlay.draw_colored_polygon(head, col)
				if amode == 2 or amode == 3:
					# Second spearhead chevron behind the tip for Assault / Blitzkrieg Breakthrough
					var tip2 := tip - dir * (h_len * 0.72)
					var chev := PackedVector2Array([
						tip2 - dir * (h_len * 0.45) + perp * (h_wid * 0.95),
						tip2,
						tip2 - dir * (h_len * 0.45) - perp * (h_wid * 0.95),
					])
					tactical_overlay.draw_polyline(chev, Color(1.0, 0.96, 0.80, 0.90) if amode == 3 else col, 2.0 * inv_z, false)
			elif not is_arrow:
				var ox := float(order.get("origin_x", 0.0)) * map_scale
				var oy := float(order.get("origin_y", 0.0)) * map_scale
				var tcx := ox + _wrap_world_dx(ox, float(order.get("target_cx", 0.0)) * map_scale)
				var tcy := float(order.get("target_cy", 0.0)) * map_scale
				var orig_v := Vector2(ox, oy)
				var tgt_v := Vector2(tcx, tcy)
				var adv_v := tgt_v - orig_v
				if adv_v.length() > 6.0 * inv_z and (absf(tcx) > 0.5 or tcy > 0.5):
					var adv_dir := adv_v.normalized()
					var adv_perp := Vector2(-adv_dir.y, adv_dir.x)
					var start_v := tgt_v - adv_dir * minf(adv_v.length() * 0.72, 42.0 * map_scale)
					var arrow_col := _attack_mode_arrow_color(amode)
					tactical_overlay.draw_line(start_v, tgt_v, arrow_col, (line_w * 0.92) * inv_z)
					var ah_l := (12.0 if amode == 3 else (10.5 if amode == 2 else 9.0)) * inv_z
					var ah_w := (5.8 if amode >= 2 else 4.5) * inv_z
					var ah := PackedVector2Array([
						tgt_v,
						tgt_v - adv_dir * ah_l + adv_perp * ah_w,
						tgt_v - adv_dir * ah_l - adv_perp * ah_w
					])
					tactical_overlay.draw_colored_polygon(ah, arrow_col)
					if amode == 3:
						var mid_v := tgt_v - adv_dir * (ah_l * 0.85)
						var sp2 := PackedVector2Array([
							mid_v - adv_dir * (ah_l * 0.45) + adv_perp * (ah_w * 0.95),
							mid_v,
							mid_v - adv_dir * (ah_l * 0.45) - adv_perp * (ah_w * 0.95),
						])
						tactical_overlay.draw_polyline(sp2, arrow_col, 1.8 * inv_z, false)

		# 2. Currently drawn Lasso preview (unwrapped seamlessly across 180° meridian!)
		if _drawing_lasso and _lasso_points.size() >= 2:
			var preview := PackedVector2Array()
			var px_l := float(_lasso_points[0].x) * map_scale
			for i_lp in range(_lasso_points.size()):
				var lp := _lasso_points[i_lp]
				var wx_l := float(lp.x) * map_scale
				if i_lp > 0:
					wx_l = px_l + _wrap_world_dx(px_l, wx_l)
				px_l = wx_l
				preview.append(Vector2(wx_l, float(lp.y) * map_scale))
			var pcol := Color(0.24, 0.92, 0.56, 0.95) if editor_active else (
				Color(0.18, 0.88, 0.78, 0.96) if (tool_mode == "deal_lasso_give" or tool_mode == "deal_lasso") else (
				Color(0.98, 0.74, 0.22, 0.96) if tool_mode == "deal_lasso_take" else Color(0.98, 0.84, 0.24, 0.95))
			)
			if tool_mode != "lasso_arrow" and preview.size() >= 3:
				tactical_overlay.draw_colored_polygon(preview, Color(pcol.r, pcol.g, pcol.b, 0.20))
				preview.append(preview[0])
			tactical_overlay.draw_polyline(preview, pcol, 2.5 * inv_z, false)
		elif _draft_lasso_active and _draft_lasso_points.size() >= 2:
			var dprev := PackedVector2Array()
			var px_d := float(_draft_lasso_points[0].x) * map_scale
			for i_dp in range(_draft_lasso_points.size()):
				var dp := _draft_lasso_points[i_dp]
				var wx_d := float(dp.x) * map_scale
				if i_dp > 0:
					wx_d = px_d + _wrap_world_dx(px_d, wx_d)
				px_d = wx_d
				dprev.append(Vector2(wx_d, float(dp.y) * map_scale))
			var pulse_d := 0.72 + 0.28 * sin(_time_sec * 5.0)
			var dcol := _attack_mode_plan_color(_draft_attack_mode, pulse_d)
			var dlw := _attack_mode_line_width(_draft_attack_mode) + 0.35
			if not _draft_lasso_arrow and dprev.size() >= 3:
				tactical_overlay.draw_colored_polygon(dprev, Color(dcol.r, dcol.g, dcol.b, 0.18))
				dprev.append(dprev[0])
			tactical_overlay.draw_polyline(dprev, dcol, dlw * inv_z, false)
			if _draft_lasso_arrow and dprev.size() >= 2:
				var tip_d := dprev[dprev.size() - 1]
				var prv_d := dprev[dprev.size() - 2]
				var dir_d := (tip_d - prv_d).normalized()
				var prp_d := Vector2(-dir_d.y, dir_d.x)
				var hd_d := PackedVector2Array([tip_d, tip_d - dir_d * 14.0 * inv_z + prp_d * 7.0 * inv_z, tip_d - dir_d * 14.0 * inv_z - prp_d * 7.0 * inv_z])
				tactical_overlay.draw_colored_polygon(hd_d, dcol)

		# 2b. Territory Deal 2-Color Map Highlights
		if not _deal_give_polygons.is_empty() or not _deal_take_polygons.is_empty() or not _deal_give_coords.is_empty() or not _deal_take_coords.is_empty():
			var pulse_td := 0.78 + 0.22 * sin(_time_sec * 4.5)
			var give_col := Color(0.18, 0.88, 0.78, pulse_td)
			var take_col := Color(0.98, 0.74, 0.22, pulse_td)
			for gp in _deal_give_polygons:
				var sc_gp := PackedVector2Array()
				for pt in gp:
					sc_gp.append(_decode_poly_point(pt) * map_scale)
				if sc_gp.size() >= 3:
					tactical_overlay.draw_colored_polygon(sc_gp, Color(0.16, 0.82, 0.74, 0.26))
					sc_gp.append(sc_gp[0])
					tactical_overlay.draw_polyline(sc_gp, give_col, 2.8 * inv_z, false)
			for tp in _deal_take_polygons:
				var sc_tp := PackedVector2Array()
				for pt in tp:
					sc_tp.append(_decode_poly_point(pt) * map_scale)
				if sc_tp.size() >= 3:
					tactical_overlay.draw_colored_polygon(sc_tp, Color(0.98, 0.70, 0.18, 0.26))
					sc_tp.append(sc_tp[0])
					tactical_overlay.draw_polyline(sc_tp, take_col, 2.8 * inv_z, false)
			var rad_h := 20.0 * inv_z
			for gc in _deal_give_coords:
				var rpos_g := gc * map_scale
				if local_cam_rect.has_point(rpos_g):
					tactical_overlay.draw_circle(rpos_g, rad_h, Color(give_col.r, give_col.g, give_col.b, 0.28))
					tactical_overlay.draw_arc(rpos_g, rad_h, 0.0, TAU, 28, give_col, 2.6 * inv_z)
					tactical_overlay.draw_arc(rpos_g, rad_h * 0.55, 0.0, TAU, 20, Color(1.0, 1.0, 1.0, 0.78), 1.4 * inv_z)
			for tc in _deal_take_coords:
				var rpos_t := tc * map_scale
				if local_cam_rect.has_point(rpos_t):
					tactical_overlay.draw_circle(rpos_t, rad_h, Color(take_col.r, take_col.g, take_col.b, 0.28))
					tactical_overlay.draw_arc(rpos_t, rad_h, 0.0, TAU, 28, take_col, 2.6 * inv_z)
					tactical_overlay.draw_arc(rpos_t, rad_h * 0.55, 0.0, TAU, 20, Color(1.0, 1.0, 1.0, 0.78), 1.4 * inv_z)

		# 2c. War Goal Target Region subtle tactical highlight rings (shown when War/Peace dialog is open or hovered)
		if not _war_goal_highlight_coords.is_empty():
			var wpulse := 0.72 + 0.28 * sin(_time_sec * 4.2)
			var wcol := Color(0.92, 0.62, 0.16, wpulse)
			var wrad := 18.0 * inv_z
			for wgc in _war_goal_highlight_coords:
				var wpos := wgc * map_scale
				if local_cam_rect.has_point(wpos):
					tactical_overlay.draw_circle(wpos, wrad, Color(0.88, 0.42, 0.16, 0.20 * wpulse))
					tactical_overlay.draw_arc(wpos, wrad, 0.0, TAU, 28, wcol, 2.2 * inv_z)
					tactical_overlay.draw_arc(wpos, wrad * 0.52, 0.0, TAU, 18, Color(0.96, 0.86, 0.52, 0.82), 1.3 * inv_z)
					var cr_w := 5.5 * inv_z
					tactical_overlay.draw_line(wpos + Vector2(-cr_w, 0), wpos + Vector2(cr_w, 0), wcol, 1.3 * inv_z)
					tactical_overlay.draw_line(wpos + Vector2(0, -cr_w), wpos + Vector2(0, cr_w), wcol, 1.3 * inv_z)

		# 4b. Instant local RMB/lasso move & spawn confirmation ripples
		if not _local_move_ripples.is_empty():
			for rp in _local_move_ripples:
				var rpos: Vector2 = rp["pos"]
				if not local_cam_rect.has_point(rpos):
					continue
				var frac := clampf(float(rp["t"]) / maxf(0.05, float(rp["dur"])), 0.0, 1.0)
				var inv_f := 1.0 - frac
				var rad := (4.0 + frac * 16.0) * inv_z
				var rc: Color = rp.get("color", Color(0.32, 0.90, 0.56, 0.92))
				tactical_overlay.draw_arc(rpos, rad, 0.0, TAU, 24, Color(rc.r, rc.g, rc.b, inv_f * rc.a), 1.6 * inv_z)
				tactical_overlay.draw_circle(rpos, 2.4 * inv_z, Color(rc.r, rc.g, rc.b, inv_f * 0.85))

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
				if local_cam_rect.has_point(cpos):
					var cr := 7.0 * inv_z
					tactical_overlay.draw_line(cpos + Vector2(-cr, 0), cpos + Vector2(cr, 0), ally_col, 1.8 * inv_z)
					tactical_overlay.draw_line(cpos + Vector2(0, -cr), cpos + Vector2(0, cr), ally_col, 1.8 * inv_z)
					tactical_overlay.draw_arc(cpos, cr * 0.72, 0.0, TAU, 16, ally_col, 1.4 * inv_z)
					var pw := (14.0 + float(cnick.length()) * 6.8) * inv_z
					var ph := 16.0 * inv_z
					var pp := cpos + Vector2(10.0 * inv_z, -14.0 * inv_z)
					tactical_overlay.draw_rect(Rect2(pp, Vector2(pw, ph)), Color(0.05, 0.10, 0.17, 0.92), true)
					tactical_overlay.draw_rect(Rect2(pp, Vector2(pw, ph)), ally_col, false, 1.1 * inv_z)
					tactical_overlay.draw_set_transform(Vector2(shift_x, 0.0) + pp + Vector2(5.0 * inv_z, 12.0 * inv_z), 0.0, Vector2(inv_z, inv_z))
					tactical_overlay.draw_string(_battle_font, Vector2.ZERO, cnick, HORIZONTAL_ALIGNMENT_LEFT, -1, 10, Color(0.86, 0.97, 1.0))
					tactical_overlay.draw_set_transform(Vector2(shift_x, 0.0), 0.0, Vector2.ONE)

	# Reset transform to world space for cursor-attached reticles & local LMB drag box
	tactical_overlay.draw_set_transform(Vector2.ZERO, 0.0, Vector2.ONE)

	# 3. Nuclear / Sandbox / Military Base / Fleet / Air targeting reticles (Digital HQ restrained palette)
	if tool_mode == "nuke_tac" or tool_mode == "nuke_strat":
		var mp := get_global_mouse_position()
		var mc := _screen_to_cell(mp)
		var is_strat := (tool_mode == "nuke_strat")
		var prev_n: Dictionary = GameBridge.sim.call("get_nuke_launch_preview", GameBridge.player_country_id, mc.x, mc.y, is_strat) if GameBridge.sim != null else {}
		var valid_n := bool(prev_n.get("valid", false))
		var blast_r := float(prev_n.get("blast_radius", 16.0 if is_strat else 9.0)) * map_scale
		var fall_r := float(prev_n.get("fallout_radius", 28.0 if is_strat else 14.0)) * map_scale
		var raw_ox := float(prev_n.get("origin_x", mc.x)) * map_scale
		var raw_oy := float(prev_n.get("origin_y", mc.y)) * map_scale
		var orig_w := Vector2(mp.x - _wrap_world_dx(raw_ox, mp.x), raw_oy)
		var max_r := float(prev_n.get("max_range", 0.0)) * map_scale
		var ring_c := Color(0.85, 0.61, 0.15, 0.92) if valid_n else Color(0.78, 0.28, 0.24, 0.92)
		var fill_c := Color(0.85, 0.45, 0.15, 0.16) if valid_n else Color(0.78, 0.24, 0.20, 0.18)
		if max_r > 10.0 and not is_strat:
			tactical_overlay.draw_arc(orig_w, max_r, 0.0, TAU, 48, Color(0.85, 0.61, 0.15, 0.34), 1.4 * inv_z)
		tactical_overlay.draw_line(orig_w, mp, Color(ring_c.r, ring_c.g, ring_c.b, 0.42), 1.4 * inv_z)
		tactical_overlay.draw_circle(mp, blast_r, fill_c)
		tactical_overlay.draw_arc(mp, blast_r, 0.0, TAU, 36, ring_c, 1.9 * inv_z)
		tactical_overlay.draw_arc(mp, fall_r, 0.0, TAU, 36, Color(0.68, 0.60, 0.32, 0.46), 1.2 * inv_z)
		if _battle_font != null:
			var status_txt := ("Готов к пуску | ПРО: %d%%" % int(round(float(prev_n.get("intercept_chance", 0.0)) * 100.0))) if valid_n else str(prev_n.get("reason", "Запуск невозможен"))
			var tip_w := (14.0 + float(status_txt.length()) * 6.0) * inv_z
			var tip_p := mp + Vector2(12.0 * inv_z, -24.0 * inv_z)
			tactical_overlay.draw_rect(Rect2(tip_p, Vector2(tip_w, 16.0 * inv_z)), Color(0.08, 0.09, 0.08, 0.92), true)
			tactical_overlay.draw_rect(Rect2(tip_p, Vector2(tip_w, 16.0 * inv_z)), ring_c, false, 1.0 * inv_z)
			tactical_overlay.draw_set_transform(tip_p + Vector2(5.0 * inv_z, 12.0 * inv_z), 0.0, Vector2(inv_z, inv_z))
			tactical_overlay.draw_string(_battle_font, Vector2.ZERO, status_txt, HORIZONTAL_ALIGNMENT_LEFT, -1, 10, Color(0.92, 0.93, 0.90))
			tactical_overlay.draw_set_transform(Vector2.ZERO, 0.0, Vector2.ONE)
	elif tool_mode.begins_with("sandbox_"):
		var mp := get_global_mouse_position()
		var scol := Color(0.96, 0.62, 0.05, 0.94)
		var srad := 16.0 * inv_z
		var slbl := "ПЕСОЧНИЦА"
		if tool_mode == "sandbox_spawn":
			slbl = "ЛКМ: Спавн войск (Песочница)"
		elif tool_mode == "sandbox_paint_region":
			slbl = "ЛКМ: Перекрасить регион"
		elif tool_mode == "sandbox_paint_brush":
			slbl = "ЛКМ: Кисть перекраски"
			srad = 24.0 * map_scale
		elif tool_mode == "sandbox_nuke_tac":
			scol = Color(0.92, 0.34, 0.22, 0.95)
			slbl = "ЛКМ: Тестовый такт. ЯО"
			srad = 14.0 * map_scale
		elif tool_mode == "sandbox_nuke_strat":
			scol = Color(0.92, 0.24, 0.20, 0.95)
			slbl = "ЛКМ: Тестовая МБР"
			srad = 24.0 * map_scale
		tactical_overlay.draw_circle(mp, srad, Color(scol.r, scol.g, scol.b, 0.16))
		tactical_overlay.draw_arc(mp, srad, 0.0, TAU, 32, scol, 1.8 * inv_z)
		var scr := 7.0 * inv_z
		tactical_overlay.draw_line(mp + Vector2(-scr, 0), mp + Vector2(scr, 0), scol, 1.4 * inv_z)
		tactical_overlay.draw_line(mp + Vector2(0, -scr), mp + Vector2(0, scr), scol, 1.4 * inv_z)
		if _battle_font != null:
			var stw := (14.0 + float(slbl.length()) * 6.0) * inv_z
			var stp := mp + Vector2(12.0 * inv_z, -24.0 * inv_z)
			tactical_overlay.draw_rect(Rect2(stp, Vector2(stw, 16.0 * inv_z)), Color(0.055, 0.067, 0.09, 0.94), true)
			tactical_overlay.draw_rect(Rect2(stp, Vector2(stw, 16.0 * inv_z)), scol, false, 1.0 * inv_z)
			tactical_overlay.draw_set_transform(stp + Vector2(5.0 * inv_z, 12.0 * inv_z), 0.0, Vector2(inv_z, inv_z))
			tactical_overlay.draw_string(_battle_font, Vector2.ZERO, slbl, HORIZONTAL_ALIGNMENT_LEFT, -1, 10, Color(0.96, 0.94, 0.88))
			tactical_overlay.draw_set_transform(Vector2.ZERO, 0.0, Vector2.ONE)
	elif tool_mode == "disembark_target" or tool_mode == "trade_port_target" or tool_mode == "naval_escort_target" or tool_mode == "naval_blockade_target" or tool_mode == "air_mission_target":
		var mp := get_global_mouse_position()
		var tcol := Color(0.32, 0.58, 0.68, 0.92)
		var trad := 16.0 * inv_z
		if tool_mode == "disembark_target":
			tcol = Color(0.85, 0.61, 0.15, 0.94)
		elif tool_mode == "naval_blockade_target":
			tcol = Color(0.82, 0.34, 0.24, 0.92)
			trad = 14.0 * map_scale
		elif tool_mode == "air_mission_target":
			tcol = Color(0.85, 0.61, 0.15, 0.90) if _order_air_mission == 2 else Color(0.32, 0.58, 0.68, 0.90)
			trad = 18.0 * map_scale
		tactical_overlay.draw_circle(mp, trad, Color(tcol.r, tcol.g, tcol.b, 0.14))
		tactical_overlay.draw_arc(mp, trad, 0.0, TAU, 28, tcol, 1.8 * inv_z)
		var cr_m := 6.0 * inv_z
		tactical_overlay.draw_line(mp + Vector2(-cr_m, 0), mp + Vector2(cr_m, 0), tcol, 1.4 * inv_z)
		tactical_overlay.draw_line(mp + Vector2(0, -cr_m), mp + Vector2(0, cr_m), tcol, 1.4 * inv_z)
	elif tool_mode == "build_base":
		var mp := get_global_mouse_position()
		var mc := _screen_to_cell(mp)
		var mcid: int = GameBridge.sim.get_country_at_cell(int(mc.x), int(mc.y)) if GameBridge.sim != null else 0
		var valid_b: bool = (mcid == GameBridge.player_country_id) or (mcid > 0 and GameBridge.sim != null and bool(GameBridge.sim.call("is_country_ally_with_player", mcid)))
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

	# 4c. LMB Drag Unit Box Selection Frame
	if _box_dragging:
		var bmin := Vector2(minf(_box_start_world.x, _box_end_world.x), minf(_box_start_world.y, _box_end_world.y))
		var bmax := Vector2(maxf(_box_start_world.x, _box_end_world.x), maxf(_box_start_world.y, _box_end_world.y))
		var srect := Rect2(bmin, bmax - bmin)
		tactical_overlay.draw_rect(srect, Color(0.24, 0.90, 0.56, 0.16), true)
		tactical_overlay.draw_rect(srect, Color(0.32, 0.96, 0.62, 0.92), false, 1.6 * inv_z)
	# (Authoritative Ballistic Missiles & Multi-Phase Nuclear Mushroom Clouds are rendered directly from C++20 in tactical_units_canvas!)


func _attack_mode_plan_color(mode: int, alpha: float = 0.92) -> Color:
	match mode:
		0: return Color(0.38, 0.74, 0.56, alpha) # Осторожный (позиционный) — тактический шалфей
		2: return Color(0.96, 0.20, 0.22, alpha) # Натиск (штурм) — яркий алый
		3: return Color(0.98, 0.70, 0.16, alpha) # Прорыв (блицкриг) — ударный янтарь-золото
		_: return Color(0.92, 0.36, 0.26, alpha) # Стандартный — базовый красный


func _attack_mode_arrow_color(mode: int) -> Color:
	match mode:
		0: return Color(0.54, 0.86, 0.68, 0.86)
		2: return Color(1.0, 0.36, 0.28, 0.92)
		3: return Color(1.0, 0.82, 0.22, 0.96)
		_: return Color(1.0, 0.78, 0.26, 0.82)


func _attack_mode_line_width(mode: int) -> float:
	match mode:
		0: return 1.8
		2: return 2.9
		3: return 3.1
		_: return 2.2
