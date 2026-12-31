class_name MainMenuLobby
extends Control
## Grand Strategy Multi-Screen Main Menu (HoI4 / Victoria 3 standard):
## - Start Screen with styled world map backdrop and clean vertical navigation
## - Full-height Country Selection Screen (all 235+ countries, instant zero-alloc filtering,
##   interactive clickable preview world map, rich country card with flag, coat of arms, description & stats)
## - Clean two-card Radmin VPN Multiplayer screen (zero programmer/debug text or raw port numbers)
## - Saves screen & Settings screen. Zero emojis (100% 24x24 SVG icons).

signal start_modern_world(country_id: int, difficulty: int, mp_mode: String, host_ip: String, port: int, save_path: String)
signal start_custom_editor(difficulty: int)

const DIFF_NAMES := ["Лёгкая", "Нормальная", "Сложная", "Очень сложная", "Кошмар"]
const GAME_PORT := 26777
const DISCOVERY_PORT := 26778

# Sub-screens
var _screen_start: Control
var _screen_select: Control
var _screen_mp: Control
var _screen_saves: Control
var _screen_settings: Control

# Navigation context when entering Country Select ("solo", "host", "client")
var _pending_mp_mode: String = "solo"
var _pending_host_ip: String = ""
var _pending_save_path: String = ""

# Live 3D-relief Digital HQ backdrop & 2.5D animation state
const MENU_SECTORS := [
	{"name": "АЛЬПЫ / ЕВРОПА", "tag": "АЛЬПЫ", "uv": Vector2(0.533, 0.271), "zoom": 2.75},
	{"name": "КАВКАЗ / ВОСТОК", "tag": "КАВКАЗ", "uv": Vector2(0.625, 0.342), "zoom": 2.65},
	{"name": "ГИМАЛАИ / АЗИЯ", "tag": "ГИМАЛАИ", "uv": Vector2(0.728, 0.356), "zoom": 2.55},
	{"name": "УРАЛ / ЕВРАЗИЯ", "tag": "УРАЛ", "uv": Vector2(0.633, 0.211), "zoom": 2.60},
]
const HQ_TACTICAL_HUBS := [
	Vector2(0.499, 0.228), # London
	Vector2(0.535, 0.270), # Milan / Alps
	Vector2(0.580, 0.303), # Istanbul
	Vector2(0.624, 0.298), # Tbilisi / Caucasus
	Vector2(0.643, 0.340), # Tehran
	Vector2(0.630, 0.418), # Riyadh
	Vector2(0.714, 0.389), # New Delhi / Himalayas
	Vector2(0.823, 0.310), # Beijing
	Vector2(0.604, 0.199), # Moscow
]
const HQ_TACTICAL_ARCS := [
	[0, 1], [1, 2], [2, 3], [3, 4], [4, 5], [4, 6], [6, 7], [1, 8], [8, 3]
]

var _menu_world_tex: Texture2D = null
var _menu_relief_tex: Texture2D = null
var _brand_logo_tex: Texture2D = null
var _bg_shader_rect: ColorRect = null
var _bg_shader_mat: ShaderMaterial = null
var _tactical_bg_canvas: Control = null
var _start_left_rail: PanelContainer = null
var _start_telemetry_panel: PanelContainer = null
var _sector_title_lbl: Label = null
var _sector_coord_lbl: Label = null
var _sector_btns: Array[Button] = []
var _start_menu_entries: Array = []
var _start_brand_plate: Control = null
var _start_brand_inner: Control = null
var _start_foot_lbl: Label = null
var _settings_relief_opt: OptionButton = null
var _settings_card: PanelContainer = null
var _settings_sfx_sl: HSlider = null
var _settings_sfx_val_l: Label = null
var _settings_sfx_cb: CheckBox = null
var _settings_music_sl: HSlider = null
var _settings_music_val_l: Label = null
var _settings_music_mute_btn: Button = null
var _settings_music_cb: CheckBox = null
var _settings_discord_cb: CheckBox = null
var _active_screen_key: String = "start"

var _menu_time: float = 0.0
var _enter_anim_time: float = 0.0
var _enter_anim_active: bool = false
var _cam_uv_cur: Vector2 = Vector2(0.533, 0.271)
var _cam_zoom_cur: float = 2.75
var _sector_manual_idx: int = -1
var _sector_manual_timer: float = 0.0
var _parallax_cur: Vector2 = Vector2.ZERO
var _parallax_target: Vector2 = Vector2.ZERO
var _dust_motes: Array = []
var _tactical_font: Font = null

# Preview map & clickable country ID lookup (compact 640x320 Image -> < 850 KB RAM)
var _preview_tex: Texture2D = null
var _id_lookup_img: Image = null
var _map_canvas: Control = null
var _map_hover_lbl: Label = null
var _hovered_preview_cid: int = 0

# Country Select widgets
var _select_title_lbl: Label
var _select_count_lbl: Label
var _launch_btn: Button
var _diff_opt: OptionButton
var _search_edit: LineEdit
var _filter_mode: String = "all"
var _filter_btns: Dictionary = {}
var _country_scroll_box: VBoxContainer
var _selected_country_id: int = 1
var _country_row_btns: Dictionary = {}
var _country_meta_by_id: Dictionary = {}
var _meta_countries: Array = []
var _pop_by_cid: Dictionary = {}
var _default_meta_countries: Array = []
var _default_country_meta_by_id: Dictionary = {}
var _default_pop_by_cid: Dictionary = {}
var _active_save_source_meta: Dictionary = {}

# World Seed, Dynamic World & Sandbox+ Mode controls
var _seed_edit: LineEdit
var _seed_rnd_btn: Button
var _dynamic_world_cb: CheckBox
var _mode_std_btn: Button
var _mode_sbx_btn: Button
var _sbx_cfg_btn: Button
var _sbx_summary_lbl: Label
var _sandbox_modal: Control
var _sbx_widgets: Dictionary = {}
var _meta_grid_w: float = 5760.0
var _meta_grid_h: float = 2880.0

# Right Showcase Card widgets (2.5D cursor-tilting card + foreground emblem parallax)
var _select_left_card: PanelContainer
var _select_right_col: VBoxContainer
var _country_tilt_card: TiltCard25D
var _show_flag_rect: TextureRect
var _show_emblem_rect: TextureRect
var _show_name_lbl: Label
var _show_sub_lbl: Label
var _show_desc_lbl: Label
var _pill_capital: Label
var _pill_gov: Label
var _pill_pop: Label
var _pill_gdp: Label
var _pill_army: Label
var _pill_bloc: Label

# Multiplayer (Radmin VPN + UPnP) widgets
var _mp_nick_edit: LineEdit
var _settings_nick_edit: LineEdit
var _radmin_dot: TextureRect
var _radmin_status_lbl: Label
var _radmin_ip_edit: LineEdit
var _upnp_dot: TextureRect
var _upnp_status_lbl: Label
var _lobby_name_edit: LineEdit
var _lobby_pass_edit: LineEdit
var _direct_ip_edit: LineEdit
var _server_box: VBoxContainer
var _discovered_cache: Array = []
var _selected_server_ip: String = ""
var _selected_server_name: String = ""
var _selected_server_locked: bool = false
var _mp_err_lbl: Label
var _help_panel: PanelContainer
var _fw_status_lbl: Label

# Modals for Password Entry & Co-op Join Request Approval
var _pw_modal: Control
var _pw_modal_title: Label
var _pw_modal_edit: LineEdit
var _pw_modal_err: Label
var _pw_pending_ip: String = ""
var _pw_pending_room: String = ""

var _coop_modal: Control
var _coop_modal_msg: Label
var _coop_pending_req: Dictionary = {}

# Shared Pre-Match Multiplayer Lobby state (integrated into Country Select!)
var _mp_roster_panel: PanelContainer
var _mp_room_hdr_lbl: Label
var _mp_status_lbl: Label
var _mp_save_banner_panel: PanelContainer
var _mp_save_banner_lbl: Label
var _mp_host_save_row: HBoxContainer
var _mp_clear_save_btn: Button
var _mp_roster_box: VBoxContainer
var _mp_coop_req_btn: Button
var _mp_ready_btn: Button
var _mp_is_ready: bool = false
var _mp_lobby_active: bool = false
var _mp_connect_timer: float = 0.0
var _inspected_country_id: int = 1

# Save screen widgets & modals
var _save_box: VBoxContainer
var _save_search_edit: LineEdit
var _save_filter_mode: String = "all"
var _save_filter_btns: Dictionary = {}
var _save_solo_load_btn: Button
var _save_mp_load_btn: Button
var _save_info_by_path: Dictionary = {}
var _selected_save_path: String = ""
var _save_row_cards: Dictionary = {}

var _mp_save_modal: Control
var _mp_save_modal_box: VBoxContainer
var _rename_modal: Control
var _rename_modal_edit: LineEdit
var _rename_modal_err: Label
var _rename_target_path: String = ""
var _del_modal: Control
var _del_modal_lbl: Label
var _saves_opened_from_game: bool = false
var _save_new_slot_btn: Button
var _save_error_banner: PanelContainer
var _save_error_lbl: Label
const SaveAsDialogScript := preload("res://scripts/ui/SaveAsDialog.gd")
var _save_as_dlg: ColorRect
var _del_target_path: String = ""

var _poll_timer: float = 0.0
var _probe_timer: float = 0.0


func _ready() -> void:
	set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	_tactical_font = IconLibrary.get_mono_font(false)
	_init_dust_motes()
	_load_preview_assets()
	_build_all_screens()
	_show_screen("start")
	visibility_changed.connect(_on_lobby_visibility_changed)
	GameBridge.graphics_settings_changed.connect(_on_graphics_settings_changed)
	if MusicController != null and MusicController.has_signal("settings_changed"):
		MusicController.settings_changed.connect(_on_music_settings_changed)
	if DiscordPresence != null and DiscordPresence.has_signal("settings_changed"):
		DiscordPresence.settings_changed.connect(_on_discord_settings_changed)
	get_viewport().size_changed.connect(_apply_menu_responsive_layout)
	call_deferred("_apply_menu_responsive_layout")
	_on_lobby_visibility_changed()
	_scan_radmin_quietly()
	_refresh_save_list()
	if GameBridge.radmin != null:
		GameBridge.radmin.call("start_discovery_listener")
		GameBridge.radmin.call("send_discovery_probe")
	GameBridge.lobby_peer_connected.connect(_on_lobby_peer_connected)
	GameBridge.lobby_peer_disconnected.connect(_on_lobby_peer_disconnected)
	GameBridge.handshake_accepted.connect(_on_handshake_accepted)
	GameBridge.handshake_rejected.connect(_on_handshake_rejected)
	GameBridge.mp_roster_changed.connect(_on_mp_roster_changed)
	GameBridge.mp_lobby_save_changed.connect(_on_mp_lobby_save_changed)
	GameBridge.lobby_match_started.connect(_on_lobby_match_started)
	GameBridge.coop_request_received.connect(_on_lobby_coop_request)
	GameBridge.coop_response_received.connect(_on_lobby_coop_response)


func _load_preview_assets() -> void:
	var meta_path := "res://data/world_map/world_metadata.json"
	if FileAccess.file_exists(meta_path):
		var f := FileAccess.open(meta_path, FileAccess.READ)
		var parsed = JSON.parse_string(f.get_as_text())
		f.close()
		if parsed is Dictionary:
			_meta_grid_w = maxf(1.0, float(parsed.get("width", 5760)))
			_meta_grid_h = maxf(1.0, float(parsed.get("height", 2880)))
			_meta_countries = parsed.get("countries", [])
			for r in parsed.get("regions", []):
				var cid := int(r.get("country_id", 0))
				_pop_by_cid[cid] = int(_pop_by_cid.get(cid, 0)) + int(r.get("population", 0))
			for c in _meta_countries:
				_country_meta_by_id[int(c.get("id", 0))] = c
			_default_meta_countries = _meta_countries.duplicate(true)
			_default_country_meta_by_id = _country_meta_by_id.duplicate(true)
			_default_pop_by_cid = _pop_by_cid.duplicate(true)

	if ResourceLoader.exists("res://data/world_map/menu_world_hq.png"):
		_menu_world_tex = load("res://data/world_map/menu_world_hq.png") as Texture2D
	if ResourceLoader.exists("res://data/world_map/relief_baked.png"):
		_menu_relief_tex = load("res://data/world_map/relief_baked.png") as Texture2D
	if ResourceLoader.exists("res://assets/branding/pixel-war_logo_256.png"):
		_brand_logo_tex = load("res://assets/branding/pixel-war_logo_256.png") as Texture2D
	elif ResourceLoader.exists("res://assets/branding/pixel-war_logo.png"):
		_brand_logo_tex = load("res://assets/branding/pixel-war_logo.png") as Texture2D

	if _menu_world_tex != null:
		_preview_tex = _menu_world_tex
	else:
		var prev_path := "res://data/world_map/preview_political.png"
		if ResourceLoader.exists(prev_path):
			var ptex := load(prev_path) as Texture2D
			if ptex != null:
				_preview_tex = ptex
		elif FileAccess.file_exists(prev_path):
			var pf := FileAccess.open(prev_path, FileAccess.READ)
			var pi := Image.new()
			if pi.load_png_from_buffer(pf.get_buffer(pf.get_length())) == OK:
				_preview_tex = ImageTexture.create_from_image(pi)
			pf.close()

	# Load compact downscaled ownership ID map for instant mouse click -> country selection on preview map
	var own_path := "res://data/world_map/ownership_init.png"
	if FileAccess.file_exists(own_path):
		var of := FileAccess.open(own_path, FileAccess.READ)
		var oi := Image.new()
		if oi.load_png_from_buffer(of.get_buffer(of.get_length())) == OK:
			oi.resize(960, 480, Image.INTERPOLATE_NEAREST)
			_id_lookup_img = oi
		of.close()
	elif ResourceLoader.exists(own_path):
		var otex := load(own_path) as Texture2D
		if otex != null:
			var oi := otex.get_image()
			if oi != null:
				if oi.is_compressed():
					oi.decompress()
				oi.resize(960, 480, Image.INTERPOLATE_NEAREST)
				_id_lookup_img = oi


func _make_style(bg: Color, border: Color, radius: int = 1, pad_x: float = 14.0, pad_y: float = 10.0) -> StyleBoxFlat:
	return DesignTokens.make_flat(bg, border, clampi(radius, 0, 2), 1, int(round(pad_x)), int(round(pad_y)))


func _style_btn(btn: Button, bg: Color, hover_bg: Color, border: Color, radius: int = 1) -> void:
	var r := clampi(radius, 0, 2)
	btn.add_theme_stylebox_override("normal", _make_style(bg, border, r, 12.0, 8.0))
	btn.add_theme_stylebox_override("hover", _make_style(hover_bg, border.lightened(0.18), r, 12.0, 8.0))
	btn.add_theme_stylebox_override("pressed", _make_style(bg.darkened(0.15), DesignTokens.ACCENT_AMBER, r, 12.0, 8.0))


func _make_stat_pill(parent: Control, title_txt: String, icon_name: String) -> Label:
	var pc := PanelContainer.new()
	pc.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	pc.add_theme_stylebox_override("panel", DesignTokens.make_recessed_cell(8, 5))
	parent.add_child(pc)

	var vb := VBoxContainer.new()
	vb.add_theme_constant_override("separation", 2)
	pc.add_child(vb)

	var top := HBoxContainer.new()
	top.add_theme_constant_override("separation", 5)
	vb.add_child(top)
	var ic := TextureRect.new()
	ic.texture = IconLibrary.get_icon(icon_name)
	ic.custom_minimum_size = Vector2(13, 13)
	ic.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
	ic.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
	ic.modulate = DesignTokens.TEXT_SECONDARY
	top.add_child(ic)

	var tl := DesignTokens.make_ellipsis_label(title_txt, 10, DesignTokens.TEXT_SECONDARY, false, "medium")
	tl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	top.add_child(tl)

	var vl := DesignTokens.make_ellipsis_label("", 12, DesignTokens.TEXT_PRIMARY, true, "semibold")
	vb.add_child(vl)
	return vl


func _init_dust_motes() -> void:
	_dust_motes.clear()
	var rng := RandomNumberGenerator.new()
	rng.seed = 20260412
	for i in range(26):
		_dust_motes.append({
			"pos": Vector2(rng.randf(), rng.randf()),
			"vel": Vector2(rng.randf_range(0.004, 0.014), rng.randf_range(-0.009, -0.002)),
			"depth": rng.randf_range(0.45, 1.35),
			"size": rng.randf_range(1.1, 2.3),
			"phase": rng.randf_range(0.0, TAU),
			"warm": (i % 3 != 0),
		})


func _on_lobby_visibility_changed() -> void:
	var active := visible
	set_process(active)
	if _bg_shader_rect != null:
		_bg_shader_rect.visible = active
	if _tactical_bg_canvas != null:
		_tactical_bg_canvas.visible = active and _active_screen_key == "start"
	if active and _active_screen_key == "start":
		_trigger_start_entrance()


func _on_graphics_settings_changed() -> void:
	if _bg_shader_mat != null:
		_bg_shader_mat.set_shader_parameter("relief_quality", GameBridge.map_relief_quality)
	if _settings_relief_opt != null:
		_settings_relief_opt.selected = clampi(GameBridge.map_relief_quality, 0, 2)


func _build_all_screens() -> void:
	# Live aspect-preserving COVER 3D-relief GPU map backdrop (zero stretching on 4:3, 16:9, 16:10, 21:9!)
	var bg_base := ColorRect.new()
	bg_base.color = Color("#0D0E0C")
	bg_base.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	bg_base.mouse_filter = Control.MOUSE_FILTER_IGNORE
	add_child(bg_base)

	var bg_sh: Shader = load("res://shaders/menu_hq_backdrop.gdshader") as Shader if ResourceLoader.exists("res://shaders/menu_hq_backdrop.gdshader") else null
	if bg_sh != null and _menu_world_tex != null and _menu_relief_tex != null:
		_bg_shader_mat = ShaderMaterial.new()
		_bg_shader_mat.shader = bg_sh
		_bg_shader_mat.set_shader_parameter("menu_world_tex", _menu_world_tex)
		_bg_shader_mat.set_shader_parameter("relief_tex", _menu_relief_tex)
		_bg_shader_mat.set_shader_parameter("viewport_size", Vector2(1600.0, 900.0))
		_bg_shader_mat.set_shader_parameter("cam_center_uv", _cam_uv_cur)
		_bg_shader_mat.set_shader_parameter("cam_zoom", _cam_zoom_cur)
		_bg_shader_mat.set_shader_parameter("parallax_uv", Vector2.ZERO)
		_bg_shader_mat.set_shader_parameter("time_sec", 0.0)
		_bg_shader_mat.set_shader_parameter("scrim_strength", 0.0)
		_bg_shader_mat.set_shader_parameter("relief_quality", GameBridge.map_relief_quality)

		_bg_shader_rect = ColorRect.new()
		_bg_shader_rect.name = "MenuReliefBackdrop"
		_bg_shader_rect.color = Color.WHITE
		_bg_shader_rect.material = _bg_shader_mat
		_bg_shader_rect.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
		_bg_shader_rect.mouse_filter = Control.MOUSE_FILTER_IGNORE
		add_child(_bg_shader_rect)

	# Tactical overlay layer: world-locked command arcs, compass ticks, and ambient parallax motes
	_tactical_bg_canvas = Control.new()
	_tactical_bg_canvas.name = "MenuTacticalAtmosphere"
	_tactical_bg_canvas.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	_tactical_bg_canvas.mouse_filter = Control.MOUSE_FILTER_IGNORE
	_tactical_bg_canvas.draw.connect(_draw_tactical_bg_atmosphere)
	add_child(_tactical_bg_canvas)

	_build_start_screen()
	_build_country_select_screen()
	_build_multiplayer_screen()
	_build_saves_screen()
	_build_settings_screen()


# =========================================================================
# SCREEN 1: DIGITAL HQ COMMAND TABLE START SCREEN (2.5D ANIMATED)
# =========================================================================
func _build_start_screen() -> void:
	_screen_start = Control.new()
	_screen_start.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	add_child(_screen_start)
	_start_menu_entries.clear()
	_sector_btns.clear()

	_start_left_rail = PanelContainer.new()
	_start_left_rail.name = "StartLeftRail"
	_start_left_rail.set_anchors_and_offsets_preset(Control.PRESET_LEFT_WIDE)
	_start_left_rail.offset_left = 44
	_start_left_rail.offset_top = 38
	_start_left_rail.offset_right = 448
	_start_left_rail.offset_bottom = -38
	_start_left_rail.add_theme_stylebox_override("panel", DesignTokens.make_flat(Color(0.082, 0.086, 0.078, 0.88), DesignTokens.BORDER_HOVER, 1, 1, 24, 22, 10))
	DesignTokens.attach_glass_blur(_start_left_rail, 0.84, 2.2, DesignTokens.BORDER_HOVER, true)
	DesignTokens.attach_corner_ticks(_start_left_rail, DesignTokens.ACCENT_AMBER, 12.0, 1.5)
	_screen_start.add_child(_start_left_rail)

	var vb := VBoxContainer.new()
	vb.add_theme_constant_override("separation", 10)
	_start_left_rail.add_child(vb)

	# Brand plate with authentic green logo (NEVER recolored!) + dynamic project version
	_start_brand_plate = PanelContainer.new()
	_start_brand_plate.clip_contents = true
	_start_brand_plate.add_theme_stylebox_override("panel", DesignTokens.make_flat_edges(Color(0.062, 0.066, 0.058, 0.94), DesignTokens.ACCENT_AMBER, 3, 1, 1, 1, 1, 14, 12))
	vb.add_child(_start_brand_plate)

	var brand_row := HBoxContainer.new()
	brand_row.add_theme_constant_override("separation", 14)
	brand_row.alignment = BoxContainer.ALIGNMENT_CENTER
	_start_brand_plate.add_child(brand_row)
	_start_brand_inner = brand_row

	var logo_frame := PanelContainer.new()
	logo_frame.custom_minimum_size = Vector2(54, 54)
	logo_frame.add_theme_stylebox_override("panel", DesignTokens.make_flat(Color(0.05, 0.055, 0.05, 0.96), DesignTokens.BORDER_GRID, 1, 1, 4, 4))
	brand_row.add_child(logo_frame)

	var logo_ic := TextureRect.new()
	logo_ic.name = "BrandLogoIcon"
	logo_ic.texture = _brand_logo_tex if _brand_logo_tex != null else IconLibrary.get_icon("globe")
	logo_ic.custom_minimum_size = Vector2(44, 44)
	logo_ic.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
	logo_ic.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
	logo_ic.modulate = Color.WHITE # Authentic green brand emblem — strictly preserved without recoloring!
	logo_frame.add_child(logo_ic)

	var tbox := VBoxContainer.new()
	tbox.add_theme_constant_override("separation", 2)
	tbox.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	brand_row.add_child(tbox)

	var title := Label.new()
	title.text = "PIXEL-WAR"
	DesignTokens.apply_display(title, 30, true, DesignTokens.TEXT_PRIMARY)
	tbox.add_child(title)

	var sub := Label.new()
	sub.text = "Глобальная стратегия"
	DesignTokens.apply_ui(sub, 12, "medium", DesignTokens.TEXT_SECONDARY)
	tbox.add_child(sub)

	var ver_lbl := Label.new()
	ver_lbl.text = "ВЕРСИЯ %s  //  ЦИФРОВОЙ ШТАБ" % GameBridge.get_display_version()
	DesignTokens.apply_mono(ver_lbl, 10, true, DesignTokens.ACCENT_AMBER)
	tbox.add_child(ver_lbl)

	var spacer_top := Control.new()
	spacer_top.custom_minimum_size = Vector2(0, 6)
	vb.add_child(spacer_top)

	# Navigation buttons with stationary outer hitbox + mouse-ignored animated inner visual & amber accent bar
	var menu_items := [
		["ОДИНОЧНАЯ ИГРА", "play", true, "solo", "01"],
		["МУЛЬТИПЛЕЕР", "network", false, "mp", "02"],
		["СОХРАНЁННЫЕ ПАРТИИ", "load", false, "saves", "03"],
		["РЕДАКТОР КАРТЫ", "edit", false, "editor", "04"],
		["НАСТРОЙКИ", "settings", false, "settings", "05"],
		["ВЫХОД", "close", false, "quit", "06"],
	]

	for idx in range(menu_items.size()):
		var item: Array = menu_items[idx]
		var is_primary := bool(item[2])
		var act_key := str(item[3])

		var btn := Button.new()
		btn.name = "MenuBtn_%s" % act_key
		btn.text = ""
		btn.clip_contents = true
		btn.custom_minimum_size = Vector2(0, 48 if is_primary else 44)
		btn.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		btn.set_meta("label_text", str(item[0]))
		if is_primary:
			DesignTokens.style_chamfer_cta(btn, "amber", 10.0, 0, 0)
		else:
			var n_bg := Color(0.11, 0.116, 0.104, 0.90)
			var h_bg := Color(0.16, 0.155, 0.132, 0.95)
			var p_bg := Color(0.085, 0.088, 0.080, 0.96)
			btn.add_theme_stylebox_override("normal", DesignTokens.make_flat(n_bg, DesignTokens.BORDER_GRID, 1, 1, 0, 0))
			btn.add_theme_stylebox_override("hover", DesignTokens.make_flat(h_bg, DesignTokens.ACCENT_AMBER, 1, 1, 0, 0))
			btn.add_theme_stylebox_override("pressed", DesignTokens.make_flat(p_bg, DesignTokens.ACCENT_AMBER, 1, 1, 0, 0))
			btn.add_theme_stylebox_override("focus", DesignTokens.make_flat(h_bg, DesignTokens.ACCENT_AMBER, 1, 1, 0, 0))

		# Animated left amber indicator bar (strictly visual, mouse_filter=IGNORE)
		var accent_bar := ColorRect.new()
		accent_bar.mouse_filter = Control.MOUSE_FILTER_IGNORE
		accent_bar.color = DesignTokens.ACCENT_AMBER
		accent_bar.anchor_left = 0.0
		accent_bar.anchor_right = 0.0
		accent_bar.anchor_top = 0.10
		accent_bar.anchor_bottom = 0.90
		accent_bar.offset_left = 0.0
		accent_bar.offset_right = 3.5 if is_primary else 0.0
		btn.add_child(accent_bar)

		# Inner visual row that glides smoothly via anchor offsets while outer Button hitbox stays 100% fixed!
		var inner_pad := MarginContainer.new()
		inner_pad.mouse_filter = Control.MOUSE_FILTER_IGNORE
		inner_pad.add_theme_constant_override("margin_left", 16)
		inner_pad.add_theme_constant_override("margin_right", 14)
		inner_pad.add_theme_constant_override("margin_top", 4)
		inner_pad.add_theme_constant_override("margin_bottom", 4)
		btn.add_child(inner_pad)
		inner_pad.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)

		var row := HBoxContainer.new()
		row.mouse_filter = Control.MOUSE_FILTER_IGNORE
		row.alignment = BoxContainer.ALIGNMENT_CENTER
		row.add_theme_constant_override("separation", 12)
		inner_pad.add_child(row)

		var ic := TextureRect.new()
		ic.mouse_filter = Control.MOUSE_FILTER_IGNORE
		ic.texture = IconLibrary.get_icon(str(item[1]))
		ic.custom_minimum_size = Vector2(18, 18)
		ic.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
		ic.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
		ic.modulate = DesignTokens.ACCENT_AMBER if is_primary else (DesignTokens.ACCENT_RED if act_key == "quit" else DesignTokens.ACCENT_AMBER)
		row.add_child(ic)

		var lbl := Label.new()
		lbl.mouse_filter = Control.MOUSE_FILTER_IGNORE
		lbl.text = str(item[0])
		lbl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		lbl.clip_text = true
		lbl.text_overrun_behavior = TextServer.OVERRUN_TRIM_ELLIPSIS
		if is_primary:
			DesignTokens.apply_display(lbl, 15, true, DesignTokens.TEXT_BRIGHT)
		else:
			DesignTokens.apply_display(lbl, 13, true, DesignTokens.TEXT_PRIMARY)
		row.add_child(lbl)

		var idx_lbl := Label.new()
		idx_lbl.mouse_filter = Control.MOUSE_FILTER_IGNORE
		idx_lbl.text = str(item[4])
		DesignTokens.apply_mono(idx_lbl, 10, true, DesignTokens.ACCENT_AMBER if is_primary else DesignTokens.TEXT_SECONDARY)
		row.add_child(idx_lbl)

		btn.pressed.connect(func():
			AudioSynth.play_click()
			_on_start_menu_action(act_key)
		)
		vb.add_child(btn)
		_start_menu_entries.append({
			"btn": btn,
			"visual": inner_pad,
			"bar": accent_bar,
			"hover_t": 0.0,
			"enter_delay": 0.06 + float(idx) * 0.045,
			"is_primary": is_primary,
		})

	var sp_bot := Control.new()
	sp_bot.size_flags_vertical = Control.SIZE_EXPAND_FILL
	vb.add_child(sp_bot)

	vb.add_child(HSeparator.new())

	_start_foot_lbl = Label.new()
	_start_foot_lbl.text = "СОВРЕМЕННЫЙ МИР  //  %d ГОСУДАРСТВ" % _meta_countries.size()
	DesignTokens.apply_mono(_start_foot_lbl, 11, false, DesignTokens.TEXT_SECONDARY)
	vb.add_child(_start_foot_lbl)

	# Bottom-right compact HQ sector telemetry & quick relief camera switcher
	_start_telemetry_panel = PanelContainer.new()
	_start_telemetry_panel.name = "StartSectorTelemetry"
	_start_telemetry_panel.anchor_left = 1.0
	_start_telemetry_panel.anchor_right = 1.0
	_start_telemetry_panel.anchor_top = 1.0
	_start_telemetry_panel.anchor_bottom = 1.0
	_start_telemetry_panel.offset_left = -354
	_start_telemetry_panel.offset_right = -28
	_start_telemetry_panel.offset_top = -104
	_start_telemetry_panel.offset_bottom = -28
	_start_telemetry_panel.add_theme_stylebox_override("panel", DesignTokens.make_flat(Color(0.075, 0.080, 0.072, 0.84), DesignTokens.BORDER_GRID, 1, 1, 12, 9))
	DesignTokens.attach_corner_ticks(_start_telemetry_panel, DesignTokens.ACCENT_AMBER, 8.0, 1.2)
	_screen_start.add_child(_start_telemetry_panel)

	var tvb := VBoxContainer.new()
	tvb.add_theme_constant_override("separation", 6)
	_start_telemetry_panel.add_child(tvb)

	var thdr := HBoxContainer.new()
	thdr.add_theme_constant_override("separation", 8)
	tvb.add_child(thdr)

	_sector_title_lbl = Label.new()
	_sector_title_lbl.text = "СЕКТОР: АЛЬПЫ И ЕВРОПА"
	_sector_title_lbl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_sector_title_lbl.clip_text = true
	DesignTokens.apply_display(_sector_title_lbl, 11, true, DesignTokens.ACCENT_AMBER)
	thdr.add_child(_sector_title_lbl)

	_sector_coord_lbl = Label.new()
	_sector_coord_lbl.text = "45.5° N  //  12.0° E"
	DesignTokens.apply_mono(_sector_coord_lbl, 10, false, DesignTokens.TEXT_SECONDARY)
	thdr.add_child(_sector_coord_lbl)

	var srow := HBoxContainer.new()
	srow.add_theme_constant_override("separation", 5)
	tvb.add_child(srow)
	for si in range(3):
		var sdef: Dictionary = MENU_SECTORS[si]
		var sb := Button.new()
		sb.text = str(sdef["tag"])
		sb.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		sb.custom_minimum_size = Vector2(0, 24)
		DesignTokens.style_button(sb, "recessed", 6, 2)
		DesignTokens.apply_mono(sb, 10, true, DesignTokens.TEXT_PRIMARY)
		var cap_si := si
		sb.pressed.connect(func():
			_sector_manual_idx = cap_si
			_sector_manual_timer = 14.0
			_update_sector_btn_styles(cap_si)
			AudioSynth.play_click()
		)
		srow.add_child(sb)
		_sector_btns.append(sb)
	_update_sector_btn_styles(0)
	_trigger_start_entrance()


func _update_sector_btn_styles(active_idx: int) -> void:
	for i in range(_sector_btns.size()):
		DesignTokens.style_button(_sector_btns[i], "amber" if i == active_idx else "recessed", 6, 2)


func _trigger_start_entrance() -> void:
	_enter_anim_time = 0.0
	_enter_anim_active = true
	if _start_brand_inner != null:
		_start_brand_inner.modulate.a = 0.0
	for entry in _start_menu_entries:
		var vis: Control = entry["visual"]
		if vis != null:
			vis.offset_left = -18.0
			vis.offset_right = -18.0
			vis.modulate.a = 0.0
	if _start_foot_lbl != null:
		_start_foot_lbl.modulate.a = 0.0


func _map_uv_to_screen(muv: Vector2, vp: Vector2) -> Vector2:
	var vp_aspect := maxf(0.5, vp.x / maxf(1.0, vp.y))
	var eff_zoom := maxf(1.08, _cam_zoom_cur)
	var v_span := 1.0 / eff_zoom
	var u_span := v_span * vp_aspect * 0.5
	var center_u := _cam_uv_cur.x + _parallax_cur.x
	var center_v := _cam_uv_cur.y + _parallax_cur.y
	var du := fposmod(muv.x - center_u + 0.5, 1.0) - 0.5
	var dv := muv.y - center_v
	return Vector2((0.5 + du / u_span) * vp.x, (0.5 + dv / v_span) * vp.y)


func _draw_tactical_bg_atmosphere() -> void:
	if _tactical_bg_canvas == null or not _tactical_bg_canvas.visible:
		return
	var vp := _tactical_bg_canvas.size
	if vp.x < 100.0 or vp.y < 100.0:
		return

	# 1. Subtle world-locked command arcs & regional HQ hub reticles
	var arc_col := Color(0.85, 0.61, 0.15, 0.22)
	var pulse_col := Color(0.95, 0.78, 0.36, 0.62)
	var hub_col := Color(0.88, 0.66, 0.22, 0.42)
	var view_pad := Rect2(Vector2(-120, -120), vp + Vector2(240, 240))

	for ai in range(HQ_TACTICAL_ARCS.size()):
		var pair: Array = HQ_TACTICAL_ARCS[ai]
		var p0 := _map_uv_to_screen(HQ_TACTICAL_HUBS[int(pair[0])], vp)
		var p2 := _map_uv_to_screen(HQ_TACTICAL_HUBS[int(pair[1])], vp)
		if not view_pad.has_point(p0) and not view_pad.has_point(p2):
			continue
		if p0.distance_to(p2) > vp.x * 1.15:
			continue
		var mid := (p0 + p2) * 0.5
		var perp := (p2 - p0).orthogonal().normalized()
		if perp.y > 0.0:
			perp = -perp
		var ctrl := mid + perp * minf(68.0, p0.distance_to(p2) * 0.22)
		var segs := 18
		var prev := p0
		for s in range(1, segs + 1):
			var t := float(s) / float(segs)
			var omt := 1.0 - t
			var pt := omt * omt * p0 + 2.0 * omt * t * ctrl + t * t * p2
			if (s & 1) == 1:
				_tactical_bg_canvas.draw_line(prev, pt, arc_col, 1.1, true)
			prev = pt
		# Traveling signal pulse along arc
		var pt_t := fposmod(_menu_time * 0.16 + float(ai) * 0.23, 1.0)
		var pomt := 1.0 - pt_t
		var sig_pt := pomt * pomt * p0 + 2.0 * pomt * pt_t * ctrl + pt_t * pt_t * p2
		if view_pad.has_point(sig_pt):
			_tactical_bg_canvas.draw_circle(sig_pt, 2.2, pulse_col)
			_tactical_bg_canvas.draw_arc(sig_pt, 5.2, 0.0, TAU, 12, Color(0.95, 0.78, 0.36, 0.24), 1.0, true)

	for hub_uv: Vector2 in HQ_TACTICAL_HUBS:
		var hp := _map_uv_to_screen(hub_uv, vp)
		if not view_pad.has_point(hp):
			continue
		_tactical_bg_canvas.draw_arc(hp, 4.0, 0.0, TAU, 14, hub_col, 1.0, true)
		_tactical_bg_canvas.draw_rect(Rect2(hp - Vector2(1.5, 1.5), Vector2(3.0, 3.0)), Color(0.94, 0.88, 0.74, 0.55), true)

	# 2. Delicate top-right HQ staff ruler / meridian ticks
	var tick_col := Color(0.74, 0.68, 0.54, 0.22)
	var ruler_x0 := maxf(470.0, vp.x * 0.36)
	var ruler_x1 := vp.x - 28.0
	if ruler_x1 - ruler_x0 > 180.0:
		_tactical_bg_canvas.draw_line(Vector2(ruler_x0, 22.0), Vector2(ruler_x1, 22.0), tick_col, 1.0)
		var x_cur := ruler_x0
		var ti := 0
		while x_cur <= ruler_x1:
			var h_tick := 7.0 if (ti % 4 == 0) else 3.5
			_tactical_bg_canvas.draw_line(Vector2(x_cur, 22.0), Vector2(x_cur, 22.0 + h_tick), tick_col, 1.0)
			x_cur += 28.0
			ti += 1

	# 3. Multi-depth ambient amber/ivory dust motes with gentle cursor parallax
	var para_px := _parallax_cur * Vector2(vp.x * 3.8, vp.y * 3.8)
	for m in _dust_motes:
		var mp: Vector2 = m["pos"]
		var depth: float = float(m["depth"])
		var sz: float = float(m["size"])
		var phase: float = float(m["phase"])
		var sx := fposmod(mp.x * vp.x - para_px.x * depth, vp.x)
		var sy := fposmod(mp.y * vp.y - para_px.y * depth, vp.y)
		var alpha := (0.14 + 0.14 * sin(_menu_time * 0.9 + phase)) * clampf(sx / maxf(1.0, vp.x * 0.45), 0.25, 1.0)
		var col := Color(0.92, 0.70, 0.28, alpha) if bool(m["warm"]) else Color(0.88, 0.86, 0.78, alpha * 0.75)
		_tactical_bg_canvas.draw_circle(Vector2(sx, sy), sz, col)


func _on_start_menu_action(act_key: String) -> void:
	match act_key:
		"solo":
			_open_country_select("solo", "", "")
		"mp":
			_scan_radmin_quietly()
			_show_screen("mp")
		"saves":
			_refresh_save_list()
			_show_screen("saves")
		"editor":
			AudioSynth.play_confirm()
			start_custom_editor.emit(_diff_opt.selected if _diff_opt else 1)
		"settings":
			_show_screen("settings")
		"quit":
			get_tree().quit()


# =========================================================================
# SCREEN 2: FULL-HEIGHT COUNTRY SELECTION + INTERACTIVE WORLD MAP
# =========================================================================
func _build_country_select_screen() -> void:
	_screen_select = MarginContainer.new()
	_screen_select.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	_screen_select.add_theme_constant_override("margin_left", 16)
	_screen_select.add_theme_constant_override("margin_right", 16)
	_screen_select.add_theme_constant_override("margin_top", 14)
	_screen_select.add_theme_constant_override("margin_bottom", 14)
	add_child(_screen_select)

	var root := VBoxContainer.new()
	root.add_theme_constant_override("separation", 10)
	_screen_select.add_child(root)

	# Header Bar
	var hdr_card := PanelContainer.new()
	hdr_card.add_theme_stylebox_override("panel", DesignTokens.make_flat(DesignTokens.BG_BASE, DesignTokens.BORDER_GRID, 1, 1, 14, 8))
	root.add_child(hdr_card)
	var hdr := HBoxContainer.new()
	hdr.add_theme_constant_override("separation", 12)
	hdr_card.add_child(hdr)

	var back_btn := Button.new()
	back_btn.text = "Назад"
	back_btn.icon = IconLibrary.get_icon("back")
	DesignTokens.style_button(back_btn, "recessed", 10, 5)
	back_btn.pressed.connect(func():
		AudioSynth.play_click()
		if _mp_lobby_active:
			_leave_mp_lobby()
			_show_screen("mp")
		else:
			_show_screen("mp" if (_pending_mp_mode == "host" or _pending_mp_mode == "client") else ("saves" if _pending_save_path != "" else "start"))
	)
	hdr.add_child(back_btn)

	_select_title_lbl = DesignTokens.make_ellipsis_label("ВЫБОР ГОСУДАРСТВА", 16, DesignTokens.ACCENT_AMBER)
	DesignTokens.apply_display(_select_title_lbl, 16, true, DesignTokens.ACCENT_AMBER)
	_select_title_lbl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	hdr.add_child(_select_title_lbl)

	_select_count_lbl = Label.new()
	DesignTokens.apply_mono(_select_count_lbl, 11, false, DesignTokens.TEXT_SECONDARY)
	hdr.add_child(_select_count_lbl)

	# 3-Column Body: [Left Full-Height Country List] [Center Clickable World Map] [Right 2.5D Showcase + Lobby]
	var body := HBoxContainer.new()
	body.size_flags_vertical = Control.SIZE_EXPAND_FILL
	body.add_theme_constant_override("separation", 10)
	root.add_child(body)

	# --- LEFT COLUMN: FULL-HEIGHT LIST OF ALL 235+ COUNTRIES ---
	_select_left_card = PanelContainer.new()
	_select_left_card.custom_minimum_size = Vector2(348, 0)
	_select_left_card.size_flags_vertical = Control.SIZE_EXPAND_FILL
	_select_left_card.add_theme_stylebox_override("panel", DesignTokens.make_flat(DesignTokens.BG_BASE, DesignTokens.BORDER_GRID, 1, 1, 10, 10))
	DesignTokens.attach_corner_ticks(_select_left_card, DesignTokens.BORDER_HOVER, 9.0, 1.5)
	body.add_child(_select_left_card)

	var left_vb := VBoxContainer.new()
	left_vb.add_theme_constant_override("separation", 7)
	_select_left_card.add_child(left_vb)

	# Search field
	var s_row := HBoxContainer.new()
	s_row.add_theme_constant_override("separation", 6)
	left_vb.add_child(s_row)
	var sic := TextureRect.new()
	sic.texture = IconLibrary.get_icon("search")
	sic.custom_minimum_size = Vector2(16, 16)
	sic.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
	sic.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
	sic.modulate = DesignTokens.TEXT_SECONDARY
	s_row.add_child(sic)
	_search_edit = LineEdit.new()
	_search_edit.placeholder_text = "Поиск страны или столицы..."
	_search_edit.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_search_edit.clear_button_enabled = true
	_search_edit.text_changed.connect(func(_t): _apply_country_filters())
	s_row.add_child(_search_edit)

	# 2 compact rows of quick filters
	var fgrid := GridContainer.new()
	fgrid.columns = 4
	fgrid.add_theme_constant_override("h_separation", 4)
	fgrid.add_theme_constant_override("v_separation", 4)
	left_vb.add_child(fgrid)

	var filters := [
		["all", "Все"], ["major", "Крупные"], ["europe", "Европа"], ["asia", "Азия"],
		["america", "Америка"], ["africa", "Африка"], ["csto", "ОДКБ"], ["nato", "НАТО"],
	]
	for fdef in filters:
		var fb := Button.new()
		fb.text = str(fdef[1])
		fb.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		DesignTokens.apply_ui(fb, 11, "medium", DesignTokens.TEXT_PRIMARY)
		var fkey: String = str(fdef[0])
		fb.pressed.connect(func():
			_filter_mode = fkey
			_update_filter_styles()
			_apply_country_filters()
			AudioSynth.play_click()
		)
		fgrid.add_child(fb)
		_filter_btns[fkey] = fb
	_update_filter_styles()

	var c_scroll := ScrollContainer.new()
	c_scroll.size_flags_vertical = Control.SIZE_EXPAND_FILL
	c_scroll.horizontal_scroll_mode = ScrollContainer.SCROLL_MODE_DISABLED
	left_vb.add_child(c_scroll)

	_country_scroll_box = VBoxContainer.new()
	_country_scroll_box.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_country_scroll_box.add_theme_constant_override("separation", 3)
	c_scroll.add_child(_country_scroll_box)

	_build_country_rows_once()

	# --- CENTER COLUMN: INTERACTIVE CLICKABLE WORLD MAP PREVIEW ---
	var center_card := PanelContainer.new()
	center_card.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	center_card.size_flags_vertical = Control.SIZE_EXPAND_FILL
	center_card.add_theme_stylebox_override("panel", DesignTokens.make_flat(DesignTokens.BG_RECESSED, DesignTokens.BORDER_GRID, 1, 1, 10, 10))
	body.add_child(center_card)

	var center_vb := VBoxContainer.new()
	center_vb.add_theme_constant_override("separation", 6)
	center_card.add_child(center_vb)

	var map_hdr := HBoxContainer.new()
	center_vb.add_child(map_hdr)
	var map_tip := Label.new()
	map_tip.text = "Нажмите на государство на карте мира для выбора"
	DesignTokens.apply_ui(map_tip, 11, "medium", DesignTokens.TEXT_SECONDARY)
	map_tip.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	map_hdr.add_child(map_tip)

	_map_hover_lbl = Label.new()
	DesignTokens.apply_mono(_map_hover_lbl, 12, true, DesignTokens.ACCENT_AMBER)
	map_hdr.add_child(_map_hover_lbl)

	_map_canvas = Control.new()
	_map_canvas.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_map_canvas.size_flags_vertical = Control.SIZE_EXPAND_FILL
	_map_canvas.clip_contents = true
	_map_canvas.mouse_default_cursor_shape = Control.CURSOR_POINTING_HAND
	_map_canvas.draw.connect(_draw_preview_map)
	_map_canvas.gui_input.connect(_on_preview_map_input)
	center_vb.add_child(_map_canvas)

	# --- RIGHT COLUMN: 2.5D TILT SELECTED-COUNTRY CARD + LOBBY CONTROLS ---
	var right_shell := PanelContainer.new()
	right_shell.custom_minimum_size = Vector2(352, 0)
	right_shell.size_flags_vertical = Control.SIZE_EXPAND_FILL
	right_shell.add_theme_stylebox_override("panel", DesignTokens.make_flat(DesignTokens.BG_BASE, DesignTokens.BORDER_GRID, 1, 1, 12, 12))
	body.add_child(right_shell)

	_select_right_col = VBoxContainer.new()
	_select_right_col.add_theme_constant_override("separation", 9)
	right_shell.add_child(_select_right_col)
	var rvb := _select_right_col

	# 2.5D cursor-tilting selected-country showcase card (strict static hitbox!)
	_country_tilt_card = TiltCard25D.new()
	_country_tilt_card.name = "SelectedCountryTiltCard"
	_country_tilt_card.custom_minimum_size = Vector2(320, 344)
	_country_tilt_card.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_country_tilt_card.max_tilt_deg = 4.2
	_country_tilt_card.shadow_parallax_px = 8.0
	_country_tilt_card.body_shift_px = 2.5
	_country_tilt_card.hover_scale_boost = 0.008
	_country_tilt_card.sheen_tint = Color(0.95, 0.90, 0.78, 0.10)
	rvb.add_child(_country_tilt_card)

	var showcase_pc := PanelContainer.new()
	showcase_pc.add_theme_stylebox_override("panel", DesignTokens.make_flat(DesignTokens.BG_ELEVATED, DesignTokens.BORDER_HOVER, 1, 1, 12, 10))
	DesignTokens.attach_corner_ticks(showcase_pc, DesignTokens.ACCENT_AMBER, 8.0, 1.5)
	_country_tilt_card.set_card_content(showcase_pc)

	var sc_vb := VBoxContainer.new()
	sc_vb.add_theme_constant_override("separation", 7)
	showcase_pc.add_child(sc_vb)

	var flag_row := HBoxContainer.new()
	flag_row.add_theme_constant_override("separation", 12)
	flag_row.alignment = BoxContainer.ALIGNMENT_CENTER
	sc_vb.add_child(flag_row)

	var fl_frame := PanelContainer.new()
	fl_frame.add_theme_stylebox_override("panel", DesignTokens.make_flat(DesignTokens.BG_RECESSED, DesignTokens.BORDER_HOVER, 0, 1, 2, 2))
	flag_row.add_child(fl_frame)

	_show_flag_rect = TextureRect.new()
	_show_flag_rect.custom_minimum_size = Vector2(138, 88)
	_show_flag_rect.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
	_show_flag_rect.texture_filter = CanvasItem.TEXTURE_FILTER_NEAREST
	fl_frame.add_child(_show_flag_rect)

	_show_emblem_rect = TextureRect.new()
	_show_emblem_rect.custom_minimum_size = Vector2(58, 58)
	_show_emblem_rect.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
	_show_emblem_rect.texture_filter = CanvasItem.TEXTURE_FILTER_NEAREST
	flag_row.add_child(_show_emblem_rect)

	_show_name_lbl = DesignTokens.make_ellipsis_label("Россия", 20, DesignTokens.TEXT_PRIMARY)
	DesignTokens.apply_display(_show_name_lbl, 20, true, DesignTokens.TEXT_PRIMARY)
	_show_name_lbl.horizontal_alignment = HORIZONTAL_ALIGNMENT_CENTER
	sc_vb.add_child(_show_name_lbl)

	_show_sub_lbl = DesignTokens.make_ellipsis_label("", 11, DesignTokens.TEXT_SECONDARY)
	_show_sub_lbl.horizontal_alignment = HORIZONTAL_ALIGNMENT_CENTER
	sc_vb.add_child(_show_sub_lbl)

	_show_desc_lbl = Label.new()
	_show_desc_lbl.autowrap_mode = TextServer.AUTOWRAP_WORD
	DesignTokens.apply_ui(_show_desc_lbl, 11, "regular", DesignTokens.ACCENT_AMBER)
	_show_desc_lbl.horizontal_alignment = HORIZONTAL_ALIGNMENT_CENTER
	sc_vb.add_child(_show_desc_lbl)

	var pgrid := GridContainer.new()
	pgrid.columns = 2
	pgrid.add_theme_constant_override("h_separation", 6)
	pgrid.add_theme_constant_override("v_separation", 6)
	sc_vb.add_child(pgrid)

	_pill_capital = _make_stat_pill(pgrid, "Столица", "star")
	_pill_gov = _make_stat_pill(pgrid, "Правление", "crown")
	_pill_pop = _make_stat_pill(pgrid, "Население", "users")
	_pill_gdp = _make_stat_pill(pgrid, "ВВП", "coins")
	_pill_army = _make_stat_pill(pgrid, "Армия", "military")
	_pill_bloc = _make_stat_pill(pgrid, "Блок", "shield")

	var sp_mid := Control.new()
	sp_mid.size_flags_vertical = Control.SIZE_EXPAND_FILL
	rvb.add_child(sp_mid)

	# Shared Pre-Match Multiplayer Lobby Roster Panel (visible in Host/Client lobby)
	_mp_roster_panel = PanelContainer.new()
	_mp_roster_panel.visible = false
	_mp_roster_panel.add_theme_stylebox_override("panel", DesignTokens.make_recessed_cell(10, 8, DesignTokens.ACCENT_BLUE))
	rvb.add_child(_mp_roster_panel)
	var mrvb := VBoxContainer.new()
	mrvb.add_theme_constant_override("separation", 6)
	_mp_roster_panel.add_child(mrvb)
	_mp_room_hdr_lbl = Label.new()
	_mp_room_hdr_lbl.text = "ЛОББИ КОМНАТЫ"
	DesignTokens.apply_display(_mp_room_hdr_lbl, 11, true, DesignTokens.ACCENT_BLUE)
	mrvb.add_child(_mp_room_hdr_lbl)
	_mp_status_lbl = Label.new()
	_mp_status_lbl.text = ""
	_mp_status_lbl.autowrap_mode = TextServer.AUTOWRAP_WORD
	DesignTokens.apply_ui(_mp_status_lbl, 11, "regular", DesignTokens.TEXT_SECONDARY)
	mrvb.add_child(_mp_status_lbl)

	# Loaded Save Banner inside MP Lobby (visible for both Host & Clients when a save is active)
	_mp_save_banner_panel = PanelContainer.new()
	_mp_save_banner_panel.visible = false
	_mp_save_banner_panel.add_theme_stylebox_override("panel", DesignTokens.make_flat_edges(
		DesignTokens.BG_AMBER_DIM, DesignTokens.ACCENT_AMBER, 3, 1, 1, 1, 1, 8, 5))
	mrvb.add_child(_mp_save_banner_panel)
	_mp_save_banner_lbl = Label.new()
	_mp_save_banner_lbl.autowrap_mode = TextServer.AUTOWRAP_WORD
	DesignTokens.apply_mono(_mp_save_banner_lbl, 10, false, DesignTokens.TEXT_PRIMARY)
	_mp_save_banner_panel.add_child(_mp_save_banner_lbl)

	# Host-only buttons to pick or clear a .pwsave right inside MP Lobby
	_mp_host_save_row = HBoxContainer.new()
	_mp_host_save_row.visible = false
	_mp_host_save_row.add_theme_constant_override("separation", 5)
	mrvb.add_child(_mp_host_save_row)
	var pick_sv_btn := Button.new()
	pick_sv_btn.text = "Загрузить сохранение"
	pick_sv_btn.icon = IconLibrary.get_icon("load")
	pick_sv_btn.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	DesignTokens.style_button(pick_sv_btn, "normal", 8, 4)
	pick_sv_btn.pressed.connect(func():
		AudioSynth.play_click()
		_open_mp_save_picker_modal()
	)
	_mp_host_save_row.add_child(pick_sv_btn)
	_mp_clear_save_btn = Button.new()
	_mp_clear_save_btn.text = "Сбросить"
	_mp_clear_save_btn.icon = IconLibrary.get_icon("close")
	_mp_clear_save_btn.disabled = true
	DesignTokens.style_button(_mp_clear_save_btn, "recessed", 8, 4)
	_mp_clear_save_btn.pressed.connect(func():
		AudioSynth.play_click()
		_pending_save_path = ""
		GameBridge.host_set_lobby_save("")
	)
	_mp_host_save_row.add_child(_mp_clear_save_btn)

	_mp_roster_box = VBoxContainer.new()
	_mp_roster_box.add_theme_constant_override("separation", 4)
	mrvb.add_child(_mp_roster_box)

	_mp_coop_req_btn = Button.new()
	_mp_coop_req_btn.text = "Запросить совместную игру"
	_mp_coop_req_btn.icon = IconLibrary.get_icon("users")
	_mp_coop_req_btn.custom_minimum_size = Vector2(0, 36)
	_mp_coop_req_btn.visible = false
	DesignTokens.style_button(_mp_coop_req_btn, "steel", 10, 5)
	_mp_coop_req_btn.pressed.connect(_on_coop_request_btn_pressed)
	rvb.add_child(_mp_coop_req_btn)

	rvb.add_child(HSeparator.new())

	# World Seed & Dynamic World Mode Controls
	var seed_row := HBoxContainer.new()
	seed_row.add_theme_constant_override("separation", 5)
	rvb.add_child(seed_row)
	var slbl := Label.new()
	slbl.text = "Seed:"
	DesignTokens.apply_ui(slbl, 11, "medium", DesignTokens.TEXT_SECONDARY)
	seed_row.add_child(slbl)
	_seed_edit = LineEdit.new()
	_seed_edit.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_seed_edit.placeholder_text = "Случайный код мира"
	_seed_edit.text = str(GameBridge.generate_fresh_world_seed())
	DesignTokens.apply_mono(_seed_edit, 11, true, DesignTokens.ACCENT_AMBER)
	_seed_edit.text_submitted.connect(func(_t): _sync_seed_to_lobby())
	_seed_edit.focus_exited.connect(_sync_seed_to_lobby)
	seed_row.add_child(_seed_edit)
	_seed_rnd_btn = Button.new()
	_seed_rnd_btn.text = "Случайный"
	_seed_rnd_btn.icon = IconLibrary.get_icon("refresh")
	DesignTokens.style_button(_seed_rnd_btn, "recessed", 7, 3)
	_seed_rnd_btn.pressed.connect(func():
		var fresh := GameBridge.generate_fresh_world_seed()
		_seed_edit.text = str(fresh)
		GameBridge.mp_random_seed = fresh
		AudioSynth.play_click()
		_sync_seed_to_lobby()
	)
	seed_row.add_child(_seed_rnd_btn)

	_dynamic_world_cb = CheckBox.new()
	_dynamic_world_cb.text = "Динамический мир (уникальные сценарии ИИ)"
	_dynamic_world_cb.button_pressed = GameBridge.dynamic_world_mode
	_dynamic_world_cb.tooltip_text = "Вкл: каждый код мира формирует новые доктрины, союзы и кризисы. Выкл: более спокойный исторический старт."
	DesignTokens.apply_ui(_dynamic_world_cb, 11, "regular", DesignTokens.TEXT_PRIMARY)
	_dynamic_world_cb.toggled.connect(func(on: bool):
		GameBridge.dynamic_world_mode = on
		_sync_seed_to_lobby()
	)
	rvb.add_child(_dynamic_world_cb)

	# Match Mode Selector: Обычный / Песочница (Sandbox+) + Settings modal button
	var mode_row := HBoxContainer.new()
	mode_row.add_theme_constant_override("separation", 5)
	rvb.add_child(mode_row)
	var mlbl := Label.new()
	mlbl.text = "Режим:"
	DesignTokens.apply_ui(mlbl, 11, "medium", DesignTokens.TEXT_SECONDARY)
	mode_row.add_child(mlbl)
	_mode_std_btn = Button.new()
	_mode_std_btn.text = "Обычный"
	_mode_std_btn.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_mode_std_btn.custom_minimum_size = Vector2(0, 28)
	_mode_std_btn.pressed.connect(func():
		GameBridge.sandbox_config["enabled"] = false
		_refresh_sandbox_mode_ui()
		_sync_sandbox_to_lobby()
		AudioSynth.play_click()
	)
	mode_row.add_child(_mode_std_btn)
	_mode_sbx_btn = Button.new()
	_mode_sbx_btn.text = "Песочница"
	_mode_sbx_btn.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_mode_sbx_btn.custom_minimum_size = Vector2(0, 28)
	_mode_sbx_btn.pressed.connect(func():
		GameBridge.sandbox_config["enabled"] = true
		_refresh_sandbox_mode_ui()
		_sync_sandbox_to_lobby()
		AudioSynth.play_click()
	)
	mode_row.add_child(_mode_sbx_btn)
	_sbx_cfg_btn = Button.new()
	_sbx_cfg_btn.text = "Настроить"
	_sbx_cfg_btn.icon = IconLibrary.get_icon("settings")
	_sbx_cfg_btn.custom_minimum_size = Vector2(0, 28)
	_sbx_cfg_btn.tooltip_text = "Открыть подробные настройки режима «Песочница (Sandbox+)»"
	DesignTokens.style_button(_sbx_cfg_btn, "amber", 7, 3)
	_sbx_cfg_btn.pressed.connect(func():
		open_sandbox_modal()
		AudioSynth.play_click()
	)
	mode_row.add_child(_sbx_cfg_btn)

	_sbx_summary_lbl = DesignTokens.make_ellipsis_label("", 10, DesignTokens.ACCENT_AMBER, true)
	_sbx_summary_lbl.visible = false
	rvb.add_child(_sbx_summary_lbl)

	var diff_row := HBoxContainer.new()
	diff_row.add_theme_constant_override("separation", 8)
	rvb.add_child(diff_row)
	var dl := Label.new()
	dl.text = "Сложность:"
	DesignTokens.apply_ui(dl, 12, "medium", DesignTokens.TEXT_SECONDARY)
	diff_row.add_child(dl)
	_diff_opt = OptionButton.new()
	_diff_opt.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	for dname in DIFF_NAMES:
		_diff_opt.add_item(dname)
	_diff_opt.selected = 1
	diff_row.add_child(_diff_opt)

	_mp_ready_btn = Button.new()
	_mp_ready_btn.text = "Готов к игре"
	_mp_ready_btn.icon = IconLibrary.get_icon("check")
	_mp_ready_btn.custom_minimum_size = Vector2(0, 38)
	_mp_ready_btn.visible = false
	DesignTokens.style_button(_mp_ready_btn, "steel", 10, 6)
	_mp_ready_btn.pressed.connect(_on_toggle_mp_ready)
	rvb.add_child(_mp_ready_btn)

	_launch_btn = Button.new()
	_launch_btn.text = "НАЧАТЬ ИГРУ"
	_launch_btn.icon = IconLibrary.get_icon("play")
	_launch_btn.custom_minimum_size = Vector2(0, 46)
	DesignTokens.style_chamfer_cta(_launch_btn, "amber", 10.0, 14, 8)
	_launch_btn.add_theme_font_size_override("font_size", 15)
	_launch_btn.pressed.connect(_on_launch_pressed)
	rvb.add_child(_launch_btn)

	_select_country(1)
	_apply_country_filters()
	_build_sandbox_settings_modal()
	_refresh_sandbox_mode_ui()


# =========================================================================
# SCREEN 3: CLEAN TWO-CARD RADMIN VPN MULTIPLAYER SCREEN
# =========================================================================
func _build_multiplayer_screen() -> void:
	_screen_mp = MarginContainer.new()
	_screen_mp.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	_screen_mp.add_theme_constant_override("margin_left", 28)
	_screen_mp.add_theme_constant_override("margin_right", 28)
	_screen_mp.add_theme_constant_override("margin_top", 22)
	_screen_mp.add_theme_constant_override("margin_bottom", 22)
	add_child(_screen_mp)

	var root := VBoxContainer.new()
	root.add_theme_constant_override("separation", 12)
	_screen_mp.add_child(root)

	var hdr_bar := PanelContainer.new()
	hdr_bar.add_theme_stylebox_override("panel", DesignTokens.make_flat(DesignTokens.BG_BASE, DesignTokens.BORDER_GRID, 1, 1, 12, 7))
	root.add_child(hdr_bar)

	var hdr := HBoxContainer.new()
	hdr.add_theme_constant_override("separation", 10)
	hdr_bar.add_child(hdr)
	var back_b := Button.new()
	back_b.text = "В главное меню"
	back_b.icon = IconLibrary.get_icon("back")
	DesignTokens.style_button(back_b, "recessed", 10, 5)
	back_b.pressed.connect(func():
		AudioSynth.play_click()
		_show_screen("start")
	)
	hdr.add_child(back_b)

	var title := Label.new()
	title.text = "СЕТЕВАЯ ИГРА"
	DesignTokens.apply_display(title, 18, true, DesignTokens.ACCENT_AMBER)
	title.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	hdr.add_child(title)

	# Player Nickname inline recessed profile cell in top bar
	var nick_panel := PanelContainer.new()
	nick_panel.add_theme_stylebox_override("panel", DesignTokens.make_recessed_cell(8, 3))
	hdr.add_child(nick_panel)
	var nrow := HBoxContainer.new()
	nrow.add_theme_constant_override("separation", 6)
	nick_panel.add_child(nrow)
	var nic := TextureRect.new()
	nic.texture = IconLibrary.get_icon("users")
	nic.custom_minimum_size = Vector2(15, 15)
	nic.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
	nic.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
	nic.modulate = DesignTokens.ACCENT_AMBER
	nrow.add_child(nic)
	var nlbl := Label.new()
	nlbl.text = "Имя в сети:"
	DesignTokens.apply_ui(nlbl, 11, "medium", DesignTokens.TEXT_SECONDARY)
	nrow.add_child(nlbl)
	_mp_nick_edit = LineEdit.new()
	_mp_nick_edit.text = GameBridge.player_nickname
	_mp_nick_edit.placeholder_text = "Ваш никнейм"
	_mp_nick_edit.max_length = 20
	_mp_nick_edit.custom_minimum_size = Vector2(160, 28)
	_mp_nick_edit.text_changed.connect(func(nt: String):
		GameBridge.set_player_nickname(nt)
		if _settings_nick_edit != null and _settings_nick_edit.text != nt:
			_settings_nick_edit.text = nt
	)
	nrow.add_child(_mp_nick_edit)

	var help_btn := Button.new()
	help_btn.text = "Помощь с подключением"
	help_btn.icon = IconLibrary.get_icon("shield")
	DesignTokens.style_button(help_btn, "normal", 9, 5)
	help_btn.pressed.connect(func():
		_help_panel.visible = not _help_panel.visible
		AudioSynth.play_click()
	)
	hdr.add_child(help_btn)

	# Quiet expandable firewall helper
	_help_panel = PanelContainer.new()
	_help_panel.visible = false
	_help_panel.add_theme_stylebox_override("panel", DesignTokens.make_flat_edges(DesignTokens.BG_ELEVATED, DesignTokens.ACCENT_AMBER, 3, 1, 1, 1, 1, 12, 8))
	root.add_child(_help_panel)
	var hrow := HBoxContainer.new()
	hrow.add_theme_constant_override("separation", 12)
	_help_panel.add_child(hrow)
	_fw_status_lbl = Label.new()
	_fw_status_lbl.text = "Если друг не видит вашу комнату в Radmin VPN, разрешите доступ игре в брандмауэре Windows."
	_fw_status_lbl.autowrap_mode = TextServer.AUTOWRAP_WORD
	_fw_status_lbl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	DesignTokens.apply_ui(_fw_status_lbl, 12, "regular", DesignTokens.TEXT_PRIMARY)
	hrow.add_child(_fw_status_lbl)
	var fix_fw := Button.new()
	fix_fw.text = "Разрешить доступ в брандмауэре"
	fix_fw.icon = IconLibrary.get_icon("check")
	DesignTokens.style_button(fix_fw, "amber", 10, 5)
	fix_fw.pressed.connect(_on_fix_firewall)
	hrow.add_child(fix_fw)

	# Two clean frosted glass cards side-by-side
	var cards := HBoxContainer.new()
	cards.size_flags_vertical = Control.SIZE_EXPAND_FILL
	cards.add_theme_constant_override("separation", 16)
	root.add_child(cards)

	# --- CARD 1: CREATE SERVER FOR A FRIEND ---
	var host_card := PanelContainer.new()
	host_card.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	host_card.add_theme_stylebox_override("panel", DesignTokens.make_backdrop_frame(20, 18))
	DesignTokens.attach_glass_blur(host_card, 0.85, 1.9, DesignTokens.BORDER_GRID, true)
	DesignTokens.attach_corner_ticks(host_card, DesignTokens.BORDER_HOVER, 10.0, 1.5)
	cards.add_child(host_card)
	var hvb := VBoxContainer.new()
	hvb.add_theme_constant_override("separation", 11)
	host_card.add_child(hvb)

	var h_title := Label.new()
	h_title.text = "СОЗДАТЬ КОМНАТУ"
	DesignTokens.apply_display(h_title, 16, true, DesignTokens.ACCENT_GREEN)
	hvb.add_child(h_title)

	var h_desc := Label.new()
	h_desc.text = "Откройте комнату и передайте другу ваш адрес Radmin VPN. Поддерживается кооператив за одну страну, союз против ИИ и PvP."
	h_desc.autowrap_mode = TextServer.AUTOWRAP_WORD
	DesignTokens.apply_ui(h_desc, 12, "regular", DesignTokens.TEXT_SECONDARY)
	hvb.add_child(h_desc)

	var status_box := PanelContainer.new()
	status_box.add_theme_stylebox_override("panel", DesignTokens.make_recessed_cell(10, 8))
	hvb.add_child(status_box)
	var st_vb := VBoxContainer.new()
	st_vb.add_theme_constant_override("separation", 5)
	status_box.add_child(st_vb)

	var rad_row := HBoxContainer.new()
	rad_row.add_theme_constant_override("separation", 8)
	st_vb.add_child(rad_row)
	_radmin_dot = TextureRect.new()
	_radmin_dot.custom_minimum_size = Vector2(12, 12)
	_radmin_dot.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
	_radmin_dot.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
	rad_row.add_child(_radmin_dot)
	_radmin_status_lbl = Label.new()
	_radmin_status_lbl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	DesignTokens.apply_ui(_radmin_status_lbl, 12, "medium", DesignTokens.TEXT_PRIMARY)
	rad_row.add_child(_radmin_status_lbl)

	var upnp_row := HBoxContainer.new()
	upnp_row.add_theme_constant_override("separation", 8)
	st_vb.add_child(upnp_row)
	_upnp_dot = TextureRect.new()
	_upnp_dot.texture = IconLibrary.get_icon("dot_amber")
	_upnp_dot.custom_minimum_size = Vector2(12, 12)
	_upnp_dot.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
	_upnp_dot.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
	upnp_row.add_child(_upnp_dot)
	_upnp_status_lbl = Label.new()
	_upnp_status_lbl.text = "Прямое подключение через роутер (UPnP): готово к запуску"
	DesignTokens.apply_ui(_upnp_status_lbl, 11, "regular", DesignTokens.TEXT_SECONDARY)
	_upnp_status_lbl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	upnp_row.add_child(_upnp_status_lbl)

	var ip_lbl := Label.new()
	ip_lbl.text = "Ваш IP адрес для подключения друга:"
	DesignTokens.apply_ui(ip_lbl, 11, "medium", DesignTokens.TEXT_SECONDARY)
	hvb.add_child(ip_lbl)

	var ip_row := HBoxContainer.new()
	ip_row.add_theme_constant_override("separation", 8)
	hvb.add_child(ip_row)
	_radmin_ip_edit = LineEdit.new()
	_radmin_ip_edit.editable = false
	_radmin_ip_edit.custom_minimum_size = Vector2(200, 38)
	DesignTokens.apply_mono(_radmin_ip_edit, 14, true, DesignTokens.ACCENT_AMBER)
	_radmin_ip_edit.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	ip_row.add_child(_radmin_ip_edit)
	var copy_b := Button.new()
	copy_b.text = "Копировать"
	copy_b.icon = IconLibrary.get_icon("copy")
	copy_b.custom_minimum_size = Vector2(118, 38)
	DesignTokens.style_button(copy_b, "normal", 10, 5)
	copy_b.pressed.connect(func():
		DisplayServer.clipboard_set(_radmin_ip_edit.text)
		AudioSynth.play_confirm()
	)
	ip_row.add_child(copy_b)
	var ref_ip := Button.new()
	ref_ip.icon = IconLibrary.get_icon("refresh")
	ref_ip.tooltip_text = "Обновить IP"
	ref_ip.custom_minimum_size = Vector2(38, 38)
	DesignTokens.style_button(ref_ip, "recessed", 4, 4)
	ref_ip.pressed.connect(_scan_radmin_quietly)
	ip_row.add_child(ref_ip)

	var rname_lbl := Label.new()
	rname_lbl.text = "Название комнаты:"
	DesignTokens.apply_ui(rname_lbl, 11, "medium", DesignTokens.TEXT_SECONDARY)
	hvb.add_child(rname_lbl)
	_lobby_name_edit = LineEdit.new()
	_lobby_name_edit.text = "Партия Pixel-War"
	_lobby_name_edit.placeholder_text = "Введите название комнаты"
	_lobby_name_edit.custom_minimum_size = Vector2(0, 36)
	hvb.add_child(_lobby_name_edit)

	var rpass_lbl := Label.new()
	rpass_lbl.text = "Пароль комнаты (необязательно):"
	DesignTokens.apply_ui(rpass_lbl, 11, "medium", DesignTokens.TEXT_SECONDARY)
	hvb.add_child(rpass_lbl)
	var rpass_row := HBoxContainer.new()
	rpass_row.add_theme_constant_override("separation", 6)
	hvb.add_child(rpass_row)
	_lobby_pass_edit = LineEdit.new()
	_lobby_pass_edit.placeholder_text = "Без пароля"
	_lobby_pass_edit.secret = true
	_lobby_pass_edit.max_length = 24
	_lobby_pass_edit.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_lobby_pass_edit.custom_minimum_size = Vector2(0, 34)
	rpass_row.add_child(_lobby_pass_edit)
	var show_pw_btn := Button.new()
	show_pw_btn.text = "Показать"
	show_pw_btn.custom_minimum_size = Vector2(88, 34)
	DesignTokens.style_button(show_pw_btn, "recessed", 8, 4)
	show_pw_btn.pressed.connect(func():
		_lobby_pass_edit.secret = not _lobby_pass_edit.secret
		show_pw_btn.text = "Скрыть" if not _lobby_pass_edit.secret else "Показать"
	)
	rpass_row.add_child(show_pw_btn)

	var hsp := Control.new()
	hsp.size_flags_vertical = Control.SIZE_EXPAND_FILL
	hvb.add_child(hsp)

	var start_host_b := Button.new()
	start_host_b.text = "ЗАПУСТИТЬ СЕРВЕР И ЛОББИ"
	start_host_b.icon = IconLibrary.get_icon("play")
	start_host_b.custom_minimum_size = Vector2(0, 46)
	DesignTokens.style_chamfer_cta(start_host_b, "sage", 10.0, 14, 8)
	start_host_b.add_theme_font_size_override("font_size", 14)
	start_host_b.pressed.connect(func():
		AudioSynth.play_confirm()
		_enter_host_lobby("")
	)
	hvb.add_child(start_host_b)

	# --- CARD 2: JOIN FRIEND'S SERVER (2.5D ROOM BROWSER) ---
	var join_card := PanelContainer.new()
	join_card.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	join_card.add_theme_stylebox_override("panel", DesignTokens.make_backdrop_frame(20, 18))
	DesignTokens.attach_glass_blur(join_card, 0.85, 1.9, DesignTokens.BORDER_GRID, true)
	DesignTokens.attach_corner_ticks(join_card, DesignTokens.BORDER_HOVER, 10.0, 1.5)
	cards.add_child(join_card)
	var jvb := VBoxContainer.new()
	jvb.add_theme_constant_override("separation", 10)
	join_card.add_child(jvb)

	var j_hdr := HBoxContainer.new()
	jvb.add_child(j_hdr)
	var j_title := Label.new()
	j_title.text = "БРАУЗЕР КОМНАТ И ПОДКЛЮЧЕНИЕ"
	DesignTokens.apply_display(j_title, 16, true, DesignTokens.ACCENT_BLUE)
	j_title.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	j_hdr.add_child(j_title)

	var probe_b := Button.new()
	probe_b.text = "Обновить"
	probe_b.icon = IconLibrary.get_icon("search")
	DesignTokens.style_button(probe_b, "normal", 9, 5)
	probe_b.pressed.connect(func():
		if GameBridge.radmin:
			GameBridge.radmin.call("send_discovery_probe")
			var dip := _direct_ip_edit.text.strip_edges()
			if dip != "" and GameBridge.radmin.has_method("ping_host_ip"):
				GameBridge.radmin.call("ping_host_ip", dip)
		AudioSynth.play_click()
	)
	j_hdr.add_child(probe_b)

	var rooms_lbl := Label.new()
	rooms_lbl.text = "Доступные комнаты в сети Radmin VPN:"
	DesignTokens.apply_ui(rooms_lbl, 11, "medium", DesignTokens.TEXT_SECONDARY)
	jvb.add_child(rooms_lbl)

	var srv_scroll := ScrollContainer.new()
	srv_scroll.size_flags_vertical = Control.SIZE_EXPAND_FILL
	srv_scroll.custom_minimum_size = Vector2(0, 180)
	srv_scroll.horizontal_scroll_mode = ScrollContainer.SCROLL_MODE_DISABLED
	jvb.add_child(srv_scroll)
	_server_box = VBoxContainer.new()
	_server_box.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_server_box.add_theme_constant_override("separation", 8)
	srv_scroll.add_child(_server_box)

	var dir_lbl := Label.new()
	dir_lbl.text = "Прямое подключение по IP адресу друга:"
	DesignTokens.apply_ui(dir_lbl, 11, "medium", DesignTokens.TEXT_SECONDARY)
	jvb.add_child(dir_lbl)

	_direct_ip_edit = LineEdit.new()
	_direct_ip_edit.placeholder_text = "Например: 26.89.189.107"
	DesignTokens.apply_mono(_direct_ip_edit, 14, true, DesignTokens.TEXT_PRIMARY)
	_direct_ip_edit.custom_minimum_size = Vector2(0, 36)
	jvb.add_child(_direct_ip_edit)

	_mp_err_lbl = Label.new()
	_mp_err_lbl.visible = false
	_mp_err_lbl.autowrap_mode = TextServer.AUTOWRAP_WORD
	DesignTokens.apply_ui(_mp_err_lbl, 12, "medium", DesignTokens.ACCENT_RED)
	jvb.add_child(_mp_err_lbl)

	var join_btn := Button.new()
	join_btn.text = "ПОДКЛЮЧИТЬСЯ К КОМНАТЕ"
	join_btn.icon = IconLibrary.get_icon("network")
	join_btn.custom_minimum_size = Vector2(0, 46)
	DesignTokens.style_chamfer_cta(join_btn, "amber", 10.0, 14, 8)
	join_btn.add_theme_font_size_override("font_size", 14)
	join_btn.pressed.connect(func():
		var ip := _selected_server_ip if _selected_server_ip != "" else _direct_ip_edit.text.strip_edges()
		if _direct_ip_edit.text.strip_edges() != "":
			ip = _direct_ip_edit.text.strip_edges()
		if ip == "":
			ip = "127.0.0.1"
		var rname := _selected_server_name if _selected_server_name != "" else ("Комната " + ip)
		var need_pw := _selected_server_locked and (ip == _selected_server_ip)
		_mp_err_lbl.visible = false
		AudioSynth.play_confirm()
		if need_pw:
			_open_password_modal(ip, rname, "")
		else:
			_enter_client_lobby(ip, rname, "")
	)
	jvb.add_child(join_btn)

	_build_mp_modals()


# =========================================================================
# SCREEN 4: SAVES SCREEN (FAST METADATA SIDECAR, FILTERS, RENAME/DUP/DELETE)
# =========================================================================
func _build_saves_screen() -> void:
	_screen_saves = MarginContainer.new()
	_screen_saves.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	_screen_saves.add_theme_constant_override("margin_left", 42)
	_screen_saves.add_theme_constant_override("margin_right", 42)
	_screen_saves.add_theme_constant_override("margin_top", 26)
	_screen_saves.add_theme_constant_override("margin_bottom", 26)
	add_child(_screen_saves)

	var card := PanelContainer.new()
	card.add_theme_stylebox_override("panel", DesignTokens.make_backdrop_frame(20, 16))
	DesignTokens.attach_glass_blur(card, 0.86, 1.9, DesignTokens.BORDER_GRID, true)
	DesignTokens.attach_corner_ticks(card, DesignTokens.ACCENT_AMBER, 10.0, 1.5)
	_screen_saves.add_child(card)

	var vb := VBoxContainer.new()
	vb.add_theme_constant_override("separation", 10)
	card.add_child(vb)

	var hdr := HBoxContainer.new()
	hdr.add_theme_constant_override("separation", 10)
	vb.add_child(hdr)
	var back_b := Button.new()
	back_b.text = "Назад"
	back_b.icon = IconLibrary.get_icon("back")
	DesignTokens.style_button(back_b, "recessed", 10, 5)
	back_b.pressed.connect(func():
		AudioSynth.play_click()
		if _saves_opened_from_game:
			_saves_opened_from_game = false
			visible = false
		else:
			_show_screen("start")
	)
	hdr.add_child(back_b)

	var title := Label.new()
	title.text = "СОХРАНЁННЫЕ ПАРТИИ"
	DesignTokens.apply_display(title, 18, true, DesignTokens.ACCENT_AMBER)
	title.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	hdr.add_child(title)

	_save_new_slot_btn = Button.new()
	_save_new_slot_btn.text = "+ Новое сохранение"
	_save_new_slot_btn.icon = IconLibrary.get_icon("save")
	_save_new_slot_btn.visible = false
	DesignTokens.style_button(_save_new_slot_btn, "amber", 10, 5)
	_save_new_slot_btn.pressed.connect(func():
		AudioSynth.play_click()
		if _save_as_dlg != null:
			_save_as_dlg.open_dialog()
	)
	hdr.add_child(_save_new_slot_btn)

	var dir_b := Button.new()
	dir_b.text = "Открыть папку"
	dir_b.icon = IconLibrary.get_icon("expand")
	DesignTokens.style_button(dir_b, "normal", 10, 5)
	dir_b.pressed.connect(func():
		AudioSynth.play_click()
		GameBridge.open_saves_folder()
	)
	hdr.add_child(dir_b)

	var ref_b := Button.new()
	ref_b.text = "Обновить"
	ref_b.icon = IconLibrary.get_icon("refresh")
	DesignTokens.style_button(ref_b, "normal", 10, 5)
	ref_b.pressed.connect(func():
		AudioSynth.play_click()
		_refresh_save_list()
	)
	hdr.add_child(ref_b)

	# Search & filter bar
	var fbar := HBoxContainer.new()
	fbar.add_theme_constant_override("separation", 8)
	vb.add_child(fbar)

	_save_search_edit = LineEdit.new()
	_save_search_edit.placeholder_text = "Поиск по названию, стране или игроку..."
	_save_search_edit.clear_button_enabled = true
	_save_search_edit.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_save_search_edit.text_changed.connect(func(_t): _refresh_save_list())
	fbar.add_child(_save_search_edit)

	var s_filters := [
		["all", "Все"],
		["manual", "Мои"],
		["auto", "Авто"],
		["mp", "Сетевые"],
		["custom_map", "Свои карты"],
	]
	for sf in s_filters:
		var fb := Button.new()
		fb.text = str(sf[1])
		DesignTokens.apply_ui(fb, 11, "medium", DesignTokens.TEXT_PRIMARY)
		var fk := str(sf[0])
		fb.pressed.connect(func():
			_save_filter_mode = fk
			_update_save_filter_styles()
			_refresh_save_list()
			AudioSynth.play_click()
		)
		fbar.add_child(fb)
		_save_filter_btns[fk] = fb
	_update_save_filter_styles()

	_save_error_banner = PanelContainer.new()
	_save_error_banner.visible = false
	_save_error_banner.add_theme_stylebox_override("panel", DesignTokens.make_flat_edges(
		DesignTokens.BG_RED_DIM, DesignTokens.ACCENT_RED, 3, 1, 1, 1, 1, 10, 6))
	vb.add_child(_save_error_banner)
	_save_error_lbl = Label.new()
	_save_error_lbl.autowrap_mode = TextServer.AUTOWRAP_WORD
	DesignTokens.apply_ui(_save_error_lbl, 12, "medium", DesignTokens.ACCENT_RED)
	_save_error_banner.add_child(_save_error_lbl)

	var scroll := ScrollContainer.new()
	scroll.size_flags_vertical = Control.SIZE_EXPAND_FILL
	scroll.horizontal_scroll_mode = ScrollContainer.SCROLL_MODE_DISABLED
	vb.add_child(scroll)
	_save_box = VBoxContainer.new()
	_save_box.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_save_box.add_theme_constant_override("separation", 6)
	scroll.add_child(_save_box)

	var act_row := HBoxContainer.new()
	act_row.add_theme_constant_override("separation", 12)
	vb.add_child(act_row)

	_save_solo_load_btn = Button.new()
	_save_solo_load_btn.text = "ЗАГРУЗИТЬ (ОДИНОЧНАЯ)"
	_save_solo_load_btn.icon = IconLibrary.get_icon("load")
	_save_solo_load_btn.custom_minimum_size = Vector2(0, 44)
	_save_solo_load_btn.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	DesignTokens.style_chamfer_cta(_save_solo_load_btn, "amber", 9.0, 12, 6)
	_save_solo_load_btn.pressed.connect(func():
		if _selected_save_path != "" and bool(_save_info_by_path.get(_selected_save_path, {}).get("valid", false)):
			AudioSynth.play_confirm()
			_open_country_select("solo", "", _selected_save_path)
	)
	act_row.add_child(_save_solo_load_btn)

	_save_mp_load_btn = Button.new()
	_save_mp_load_btn.text = "Загрузить в мультиплеере (Radmin VPN)"
	_save_mp_load_btn.icon = IconLibrary.get_icon("network")
	_save_mp_load_btn.custom_minimum_size = Vector2(0, 44)
	_save_mp_load_btn.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	DesignTokens.style_button(_save_mp_load_btn, "steel", 12, 6)
	_save_mp_load_btn.pressed.connect(func():
		if _selected_save_path != "" and bool(_save_info_by_path.get(_selected_save_path, {}).get("valid", false)):
			AudioSynth.play_confirm()
			_enter_host_lobby(_selected_save_path)
	)
	act_row.add_child(_save_mp_load_btn)

	_build_save_management_modals()


# =========================================================================
# SCREEN 5: SETTINGS SCREEN
# =========================================================================
func _build_settings_screen() -> void:
	_screen_settings = CenterContainer.new()
	_screen_settings.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	add_child(_screen_settings)

	var card := PanelContainer.new()
	_settings_card = card
	card.custom_minimum_size = Vector2(580, 510)
	card.add_theme_stylebox_override("panel", DesignTokens.make_backdrop_frame(24, 20))
	DesignTokens.attach_glass_blur(card, 0.87, 1.9, DesignTokens.BORDER_HOVER, true)
	DesignTokens.attach_corner_ticks(card, DesignTokens.ACCENT_AMBER, 10.0, 1.5)
	_screen_settings.add_child(card)

	var outer_vb := VBoxContainer.new()
	outer_vb.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	outer_vb.size_flags_vertical = Control.SIZE_EXPAND_FILL
	outer_vb.add_theme_constant_override("separation", 12)
	card.add_child(outer_vb)

	var title := Label.new()
	title.text = "НАСТРОЙКИ"
	DesignTokens.apply_display(title, 19, true, DesignTokens.ACCENT_AMBER)
	outer_vb.add_child(title)
	outer_vb.add_child(HSeparator.new())

	var sc := ScrollContainer.new()
	sc.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	sc.size_flags_vertical = Control.SIZE_EXPAND_FILL
	sc.horizontal_scroll_mode = ScrollContainer.SCROLL_MODE_DISABLED
	outer_vb.add_child(sc)

	var vb := VBoxContainer.new()
	vb.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	vb.add_theme_constant_override("separation", 11)
	sc.add_child(vb)

	# Player Nickname in Settings
	var sn_row := HBoxContainer.new()
	sn_row.add_theme_constant_override("separation", 12)
	vb.add_child(sn_row)
	var sn_l := Label.new(); sn_l.text = "Ваш никнейм (имя в сети):"; sn_l.custom_minimum_size = Vector2(215, 0)
	DesignTokens.apply_ui(sn_l, 12, "medium", DesignTokens.TEXT_SECONDARY)
	_settings_nick_edit = LineEdit.new()
	_settings_nick_edit.text = GameBridge.player_nickname
	_settings_nick_edit.max_length = 20
	_settings_nick_edit.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_settings_nick_edit.text_changed.connect(func(nt: String):
		GameBridge.set_player_nickname(nt)
		if _mp_nick_edit != null and _mp_nick_edit.text != nt:
			_mp_nick_edit.text = nt
	)
	sn_row.add_child(sn_l); sn_row.add_child(_settings_nick_edit)

	# Master SFX Volume
	var vol_row := HBoxContainer.new()
	vol_row.add_theme_constant_override("separation", 10)
	vb.add_child(vol_row)
	var vol_l := Label.new(); vol_l.text = "Громкость звуков:"; vol_l.custom_minimum_size = Vector2(215, 0)
	DesignTokens.apply_ui(vol_l, 12, "medium", DesignTokens.TEXT_SECONDARY)
	_settings_sfx_sl = HSlider.new()
	_settings_sfx_sl.min_value = 0.0; _settings_sfx_sl.max_value = 100.0; _settings_sfx_sl.step = 1.0
	_settings_sfx_sl.value = AudioSynth.get_volume_percent()
	_settings_sfx_sl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_settings_sfx_val_l = Label.new()
	_settings_sfx_val_l.text = "%d%%" % int(round(AudioSynth.get_volume_percent()))
	_settings_sfx_val_l.custom_minimum_size = Vector2(46, 0)
	_settings_sfx_val_l.horizontal_alignment = HORIZONTAL_ALIGNMENT_RIGHT
	DesignTokens.apply_mono(_settings_sfx_val_l, 12, true, DesignTokens.ACCENT_AMBER)
	_settings_sfx_sl.value_changed.connect(func(v):
		AudioSynth.set_volume_percent(float(v))
		_settings_sfx_val_l.text = "%d%%" % int(round(v))
	)
	var sfx_pad := Control.new()
	sfx_pad.custom_minimum_size = Vector2(28, 28)
	vol_row.add_child(vol_l); vol_row.add_child(_settings_sfx_sl); vol_row.add_child(_settings_sfx_val_l); vol_row.add_child(sfx_pad)

	# Music Volume + Quick Mute
	var mus_row := HBoxContainer.new()
	mus_row.add_theme_constant_override("separation", 10)
	vb.add_child(mus_row)
	var mus_l := Label.new(); mus_l.text = "Громкость музыки:"; mus_l.custom_minimum_size = Vector2(215, 0)
	DesignTokens.apply_ui(mus_l, 12, "medium", DesignTokens.TEXT_SECONDARY)
	_settings_music_sl = HSlider.new()
	_settings_music_sl.min_value = 0.0; _settings_music_sl.max_value = 100.0; _settings_music_sl.step = 1.0
	var init_mvol: float = MusicController.get_volume_percent() if MusicController != null else 55.0
	_settings_music_sl.value = init_mvol
	_settings_music_sl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_settings_music_val_l = Label.new()
	_settings_music_val_l.text = "%d%%" % int(round(init_mvol))
	_settings_music_val_l.custom_minimum_size = Vector2(46, 0)
	_settings_music_val_l.horizontal_alignment = HORIZONTAL_ALIGNMENT_RIGHT
	DesignTokens.apply_mono(_settings_music_val_l, 12, true, DesignTokens.ACCENT_AMBER)
	_settings_music_sl.value_changed.connect(func(v):
		if MusicController != null:
			MusicController.set_volume_percent(float(v), false)
		_settings_music_val_l.text = "%d%%" % int(round(v))
	)
	_settings_music_mute_btn = Button.new()
	_settings_music_mute_btn.custom_minimum_size = Vector2(28, 28)
	_settings_music_mute_btn.icon_alignment = HORIZONTAL_ALIGNMENT_CENTER
	_settings_music_mute_btn.tooltip_text = "Быстрое выключение / включение музыки"
	DesignTokens.style_button(_settings_music_mute_btn, "recessed", 4, 2)
	_settings_music_mute_btn.pressed.connect(func():
		if MusicController != null:
			MusicController.toggle_music_enabled(true)
		AudioSynth.play_click()
	)
	mus_row.add_child(mus_l); mus_row.add_child(_settings_music_sl); mus_row.add_child(_settings_music_val_l); mus_row.add_child(_settings_music_mute_btn)

	# Camera pan speed
	var pan_row := HBoxContainer.new()
	pan_row.add_theme_constant_override("separation", 12)
	vb.add_child(pan_row)
	var pan_l := Label.new(); pan_l.text = "Скорость камеры (WASD):"; pan_l.custom_minimum_size = Vector2(215, 0)
	DesignTokens.apply_ui(pan_l, 12, "medium", DesignTokens.TEXT_SECONDARY)
	var pan_sl := HSlider.new(); pan_sl.min_value = 0.5; pan_sl.max_value = 2.0; pan_sl.step = 0.1; pan_sl.value = GameBridge.cam_pan_sensitivity
	pan_sl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	pan_sl.value_changed.connect(func(v): GameBridge.cam_pan_sensitivity = float(v))
	pan_row.add_child(pan_l); pan_row.add_child(pan_sl)

	# Zoom speed
	var zm_row := HBoxContainer.new()
	zm_row.add_theme_constant_override("separation", 12)
	vb.add_child(zm_row)
	var zm_l := Label.new(); zm_l.text = "Скорость приближения:"; zm_l.custom_minimum_size = Vector2(215, 0)
	DesignTokens.apply_ui(zm_l, 12, "medium", DesignTokens.TEXT_SECONDARY)
	var zm_sl := HSlider.new(); zm_sl.min_value = 0.6; zm_sl.max_value = 1.8; zm_sl.step = 0.1; zm_sl.value = GameBridge.cam_zoom_speed
	zm_sl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	zm_sl.value_changed.connect(func(v): GameBridge.cam_zoom_speed = float(v))
	zm_row.add_child(zm_l); zm_row.add_child(zm_sl)

	# 3D Map Relief quality
	var rel_row := HBoxContainer.new()
	rel_row.add_theme_constant_override("separation", 12)
	vb.add_child(rel_row)
	var rel_l := Label.new()
	rel_l.text = "Рельеф карты (3D):"
	rel_l.custom_minimum_size = Vector2(215, 0)
	DesignTokens.apply_ui(rel_l, 12, "medium", DesignTokens.TEXT_SECONDARY)
	_settings_relief_opt = OptionButton.new()
	_settings_relief_opt.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_settings_relief_opt.add_item("Выкл (плоская карта)", 0)
	_settings_relief_opt.add_item("Обычный (нормали + AO)", 1)
	_settings_relief_opt.add_item("Высокий (нормали + AO + тени)", 2)
	_settings_relief_opt.selected = clampi(GameBridge.map_relief_quality, 0, 2)
	_settings_relief_opt.item_selected.connect(func(idx: int):
		GameBridge.set_map_relief_quality(idx)
		AudioSynth.play_click()
	)
	rel_row.add_child(rel_l)
	rel_row.add_child(_settings_relief_opt)

	vb.add_child(HSeparator.new())

	# SFX enable toggle (strictly SFX buses, NEVER Master!)
	_settings_sfx_cb = CheckBox.new()
	_settings_sfx_cb.text = "Звуковые эффекты: Вкл / Выкл"
	DesignTokens.apply_ui(_settings_sfx_cb, 12, "medium", DesignTokens.TEXT_PRIMARY)
	_settings_sfx_cb.button_pressed = not AudioSynth.is_muted()
	_settings_sfx_cb.toggled.connect(func(on):
		AudioSynth.set_muted(not on)
		GameBridge.save_profile()
	)
	vb.add_child(_settings_sfx_cb)

	# Music enable toggle
	_settings_music_cb = CheckBox.new()
	_settings_music_cb.text = "Музыка: Вкл / Выкл"
	DesignTokens.apply_ui(_settings_music_cb, 12, "medium", DesignTokens.TEXT_PRIMARY)
	_settings_music_cb.button_pressed = MusicController.is_music_enabled() if MusicController != null else true
	_settings_music_cb.toggled.connect(func(on):
		if MusicController != null:
			MusicController.set_music_enabled(on, true)
	)
	vb.add_child(_settings_music_cb)

	# Discord Rich Presence toggle
	_settings_discord_cb = CheckBox.new()
	_settings_discord_cb.text = "Показывать статус в Discord"
	DesignTokens.apply_ui(_settings_discord_cb, 12, "medium", DesignTokens.TEXT_PRIMARY)
	_settings_discord_cb.button_pressed = DiscordPresence.is_presence_enabled() if DiscordPresence != null else true
	_settings_discord_cb.toggled.connect(func(on):
		if DiscordPresence != null:
			DiscordPresence.set_presence_enabled(on, true)
	)
	vb.add_child(_settings_discord_cb)

	# Fullscreen toggle
	var fs_cb := CheckBox.new()
	fs_cb.text = "Полноэкранный режим"
	DesignTokens.apply_ui(fs_cb, 12, "medium", DesignTokens.TEXT_PRIMARY)
	fs_cb.button_pressed = (DisplayServer.window_get_mode() == DisplayServer.WINDOW_MODE_FULLSCREEN)
	fs_cb.toggled.connect(func(on):
		DisplayServer.window_set_mode(DisplayServer.WINDOW_MODE_FULLSCREEN if on else DisplayServer.WINDOW_MODE_WINDOWED)
	)
	vb.add_child(fs_cb)

	var back_b := Button.new()
	back_b.text = "СОХРАНИТЬ И ВЕРНУТЬСЯ"
	back_b.icon = IconLibrary.get_icon("check")
	back_b.custom_minimum_size = Vector2(0, 42)
	DesignTokens.style_chamfer_cta(back_b, "amber", 9.0, 14, 6)
	back_b.pressed.connect(func():
		GameBridge.save_profile()
		AudioSynth.play_confirm()
		_show_screen("start")
	)
	outer_vb.add_child(back_b)
	_sync_menu_audio_discord_ui()


# =========================================================================
# SCREEN NAVIGATION & COUNTRY SELECTION LOGIC
# =========================================================================
func _show_screen(key: String) -> void:
	_active_screen_key = key
	_screen_start.visible = (key == "start")
	_screen_select.visible = (key == "select")
	_screen_mp.visible = (key == "mp")
	_screen_saves.visible = (key == "saves")
	_screen_settings.visible = (key == "settings")
	if _tactical_bg_canvas != null:
		_tactical_bg_canvas.visible = visible and (key == "start")
	if _bg_shader_mat != null:
		_bg_shader_mat.set_shader_parameter("scrim_strength", 0.0 if key == "start" else 0.62)
	if key == "start" and visible:
		_trigger_start_entrance()
	if key == "settings":
		if _settings_relief_opt != null:
			_settings_relief_opt.selected = clampi(GameBridge.map_relief_quality, 0, 2)
		_sync_menu_audio_discord_ui()
		_fit_settings_card()
	if key == "select" and _map_canvas != null:
		_map_canvas.queue_redraw()


func _fit_settings_card() -> void:
	if _settings_card == null:
		return
	var vp := get_viewport_rect().size
	if vp.x < 100.0 or vp.y < 100.0:
		return
	_settings_card.custom_minimum_size = Vector2(minf(600.0, vp.x - 40.0), minf(530.0, vp.y - 48.0))


func _sync_menu_audio_discord_ui() -> void:
	if _settings_sfx_sl != null:
		_settings_sfx_sl.set_value_no_signal(AudioSynth.get_volume_percent())
	if _settings_sfx_val_l != null:
		_settings_sfx_val_l.text = "%d%%" % int(round(AudioSynth.get_volume_percent()))
	if _settings_sfx_cb != null:
		_settings_sfx_cb.set_pressed_no_signal(not AudioSynth.is_muted())
	if MusicController != null:
		var mvol: float = MusicController.get_volume_percent()
		var mon: bool = MusicController.is_music_enabled()
		if _settings_music_sl != null:
			_settings_music_sl.set_value_no_signal(mvol)
		if _settings_music_val_l != null:
			_settings_music_val_l.text = "%d%%" % int(round(mvol))
		if _settings_music_cb != null:
			_settings_music_cb.set_pressed_no_signal(mon)
		if _settings_music_mute_btn != null:
			_settings_music_mute_btn.icon = IconLibrary.get_icon("music_on" if mon else "music_off")
			var ic_col := DesignTokens.ACCENT_AMBER if mon else DesignTokens.TEXT_DISABLED
			_settings_music_mute_btn.add_theme_color_override("icon_normal_color", ic_col)
			_settings_music_mute_btn.add_theme_color_override("icon_hover_color", DesignTokens.TEXT_BRIGHT if mon else DesignTokens.TEXT_PRIMARY)
			_settings_music_mute_btn.add_theme_color_override("icon_pressed_color", ic_col)
	if DiscordPresence != null and _settings_discord_cb != null:
		_settings_discord_cb.set_pressed_no_signal(DiscordPresence.is_presence_enabled())


func _on_music_settings_changed(_vol: float, _enabled: bool) -> void:
	_sync_menu_audio_discord_ui()


func _on_discord_settings_changed(_enabled: bool) -> void:
	_sync_menu_audio_discord_ui()


func _open_country_select(mp_mode: String, host_ip: String, save_path: String) -> void:
	_pending_mp_mode = mp_mode
	_pending_host_ip = host_ip
	_pending_save_path = save_path
	_mp_lobby_active = false
	_mp_roster_panel.visible = false
	_mp_host_save_row.visible = false
	_mp_save_banner_panel.visible = false
	_mp_coop_req_btn.visible = false
	_mp_ready_btn.visible = false
	_diff_opt.disabled = false
	_launch_btn.visible = true
	_launch_btn.disabled = false
	if save_path != "":
		var insp: Dictionary = GameBridge.sim.call("inspect_save_file", save_path, false) if (GameBridge.sim != null and GameBridge.sim.has_method("inspect_save_file")) else {}
		_apply_lobby_country_source(insp)
		_select_title_lbl.text = "ВЫБОР ГОСУДАРСТВА — СОХРАНЕНИЕ «%s»" % str(insp.get("slot_name", save_path.get_file().get_basename()))
		_launch_btn.text = "Загрузить и начать"
		var main_cid := int(insp.get("main_country_id", 0))
		if main_cid > 0 and _country_meta_by_id.has(main_cid):
			_select_country(main_cid, false)
	else:
		_apply_lobby_country_source({})
		var fresh := GameBridge.generate_fresh_world_seed()
		GameBridge.mp_random_seed = fresh
		if _seed_edit != null:
			_seed_edit.text = str(fresh)
			_seed_edit.editable = true
		if _seed_rnd_btn != null:
			_seed_rnd_btn.disabled = false
		if _dynamic_world_cb != null:
			_dynamic_world_cb.disabled = false
			_dynamic_world_cb.button_pressed = GameBridge.dynamic_world_mode
		_select_title_lbl.text = "ВЫБОР ГОСУДАРСТВА — ОДИНОЧНАЯ ИГРА"
		_launch_btn.text = "Начать игру"
	_refresh_sandbox_mode_ui()
	_show_screen("select")


func _build_mp_modals() -> void:
	# 1. Password Entry Modal (real GPU blurred scrim + frosted card + L-ticks)
	_pw_modal = ColorRect.new()
	_pw_modal.z_index = 25
	_pw_modal.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	_pw_modal.color = Color(0.0, 0.0, 0.0, 0.0)
	_pw_modal.visible = false
	DesignTokens.attach_glass_blur(_pw_modal, 0.68, 2.0, Color(0, 0, 0, 0), false)
	add_child(_pw_modal)

	var pw_center := CenterContainer.new()
	pw_center.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	_pw_modal.add_child(pw_center)

	var pw_card := PanelContainer.new()
	pw_card.custom_minimum_size = Vector2(420, 210)
	pw_card.add_theme_stylebox_override("panel", DesignTokens.make_flat(DesignTokens.BG_ELEVATED, DesignTokens.ACCENT_AMBER, 1, 1, 20, 18, 10))
	DesignTokens.attach_corner_ticks(pw_card, DesignTokens.ACCENT_AMBER, 10.0, 1.5)
	pw_center.add_child(pw_card)

	var pvb := VBoxContainer.new()
	pvb.add_theme_constant_override("separation", 10)
	pw_card.add_child(pvb)

	var phdr := HBoxContainer.new()
	phdr.add_theme_constant_override("separation", 8)
	pvb.add_child(phdr)
	var pic := TextureRect.new()
	pic.texture = IconLibrary.get_icon("lock")
	pic.custom_minimum_size = Vector2(18, 18)
	pic.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
	pic.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
	pic.modulate = DesignTokens.ACCENT_AMBER
	phdr.add_child(pic)
	_pw_modal_title = DesignTokens.make_ellipsis_label("КОМНАТА ЗАЩИЩЕНА ПАРОЛЕМ", 14, DesignTokens.ACCENT_AMBER)
	DesignTokens.apply_display(_pw_modal_title, 14, true, DesignTokens.ACCENT_AMBER)
	_pw_modal_title.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	phdr.add_child(_pw_modal_title)

	_pw_modal_edit = LineEdit.new()
	_pw_modal_edit.placeholder_text = "Введите пароль комнаты"
	_pw_modal_edit.secret = true
	_pw_modal_edit.custom_minimum_size = Vector2(0, 38)
	_pw_modal_edit.text_submitted.connect(func(_t: String): _submit_password_modal())
	pvb.add_child(_pw_modal_edit)

	_pw_modal_err = Label.new()
	_pw_modal_err.visible = false
	DesignTokens.apply_ui(_pw_modal_err, 12, "medium", DesignTokens.ACCENT_RED)
	pvb.add_child(_pw_modal_err)

	var prow := HBoxContainer.new()
	prow.add_theme_constant_override("separation", 10)
	pvb.add_child(prow)
	var pcancel := Button.new()
	pcancel.text = "Отмена"
	pcancel.custom_minimum_size = Vector2(116, 38)
	DesignTokens.style_button(pcancel, "normal", 10, 6)
	pcancel.pressed.connect(func():
		_pw_modal.visible = false
		AudioSynth.play_click()
	)
	prow.add_child(pcancel)
	var pok := Button.new()
	pok.text = "ВОЙТИ В КОМНАТУ"
	pok.icon = IconLibrary.get_icon("check")
	pok.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	pok.custom_minimum_size = Vector2(0, 38)
	DesignTokens.style_chamfer_cta(pok, "amber", 8.0, 12, 6)
	pok.pressed.connect(_submit_password_modal)
	prow.add_child(pok)

	# 2. Co-op Country Join Approval Modal (real GPU blurred scrim + frosted card)
	_coop_modal = ColorRect.new()
	_coop_modal.z_index = 25
	_coop_modal.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	_coop_modal.color = Color(0.0, 0.0, 0.0, 0.0)
	_coop_modal.visible = false
	DesignTokens.attach_glass_blur(_coop_modal, 0.68, 2.0, Color(0, 0, 0, 0), false)
	add_child(_coop_modal)

	var cc := CenterContainer.new()
	cc.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	_coop_modal.add_child(cc)

	var ccard := PanelContainer.new()
	ccard.custom_minimum_size = Vector2(460, 190)
	ccard.add_theme_stylebox_override("panel", DesignTokens.make_flat(DesignTokens.BG_ELEVATED, DesignTokens.ACCENT_BLUE, 1, 1, 20, 18, 10))
	DesignTokens.attach_corner_ticks(ccard, DesignTokens.ACCENT_BLUE, 10.0, 1.5)
	cc.add_child(ccard)

	var cvb := VBoxContainer.new()
	cvb.add_theme_constant_override("separation", 12)
	ccard.add_child(cvb)

	var chdr := Label.new()
	chdr.text = "ЗАПРОС НА СОВМЕСТНОЕ УПРАВЛЕНИЕ СТРАНОЙ"
	DesignTokens.apply_display(chdr, 13, true, DesignTokens.ACCENT_BLUE)
	cvb.add_child(chdr)

	_coop_modal_msg = Label.new()
	_coop_modal_msg.autowrap_mode = TextServer.AUTOWRAP_WORD
	DesignTokens.apply_ui(_coop_modal_msg, 13, "regular", DesignTokens.TEXT_PRIMARY)
	cvb.add_child(_coop_modal_msg)

	var crow := HBoxContainer.new()
	crow.add_theme_constant_override("separation", 10)
	cvb.add_child(crow)
	var cdec := Button.new()
	cdec.text = "Отклонить"
	cdec.icon = IconLibrary.get_icon("close")
	cdec.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	cdec.custom_minimum_size = Vector2(0, 40)
	DesignTokens.style_button(cdec, "danger", 10, 6)
	cdec.pressed.connect(func():
		_coop_modal.visible = false
		GameBridge.respond_coop_request(
			int(_coop_pending_req.get("requester_peer_id", -1)),
			int(_coop_pending_req.get("country_id", 0)),
			false,
			str(_coop_pending_req.get("country_name", ""))
		)
		AudioSynth.play_diplo_reject()
	)
	crow.add_child(cdec)
	var cacc := Button.new()
	cacc.text = "ПРИНЯТЬ"
	cacc.icon = IconLibrary.get_icon("check")
	cacc.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	cacc.custom_minimum_size = Vector2(0, 40)
	DesignTokens.style_chamfer_cta(cacc, "sage", 8.0, 12, 6)
	cacc.pressed.connect(func():
		_coop_modal.visible = false
		GameBridge.respond_coop_request(
			int(_coop_pending_req.get("requester_peer_id", -1)),
			int(_coop_pending_req.get("country_id", 0)),
			true,
			str(_coop_pending_req.get("country_name", ""))
		)
		AudioSynth.play_alliance()
	)
	crow.add_child(cacc)


func _open_password_modal(ip: String, room_name: String, err_msg: String) -> void:
	_pw_pending_ip = ip
	_pw_pending_room = room_name
	_pw_modal_title.text = "ПАРОЛЬ КОМНАТЫ: %s" % room_name
	_pw_modal_edit.text = ""
	_pw_modal_err.text = err_msg
	_pw_modal_err.visible = (err_msg != "")
	_pw_modal.visible = true
	_pw_modal_edit.grab_focus()


func _submit_password_modal() -> void:
	var pw := _pw_modal_edit.text.strip_edges()
	_pw_modal.visible = false
	AudioSynth.play_confirm()
	_enter_client_lobby(_pw_pending_ip, _pw_pending_room, pw)


func _enter_host_lobby(save_path: String) -> void:
	var room_name := get_lobby_name()
	if room_name == "":
		room_name = "Партия Pixel-War"
	var room_pw := _lobby_pass_edit.text.strip_edges() if _lobby_pass_edit != null else ""
	if _mp_nick_edit != null and _mp_nick_edit.text.strip_edges() != "":
		GameBridge.set_player_nickname(_mp_nick_edit.text)

	var cname := _get_country_name(_selected_country_id)
	GameBridge.host_init_lobby_state(room_name, room_pw, _selected_country_id, cname, _diff_opt.selected)
	_pending_mp_mode = "host_lobby"
	_pending_host_ip = _radmin_ip_edit.text
	_pending_save_path = save_path
	_mp_lobby_active = true
	_mp_is_ready = true
	_inspected_country_id = _selected_country_id

	if GameBridge.radmin != null:
		if GameBridge.radmin.has_method("ensure_firewall_silent"):
			GameBridge.radmin.call("ensure_firewall_silent", GAME_PORT, DISCOVERY_PORT)
		if GameBridge.radmin.has_method("set_host_meta"):
			GameBridge.radmin.call("set_host_meta", GameBridge.player_nickname, room_pw != "")
		if GameBridge.radmin.has_method("upnp_request_port_mapping"):
			GameBridge.radmin.call("upnp_request_port_mapping", GAME_PORT, "Pixel-War")

	var started_ok := true
	if GameBridge.net != null:
		GameBridge.net.call("disconnect_all")
		started_ok = bool(GameBridge.net.call("start_server", "0.0.0.0", GAME_PORT, 8))
	if not started_ok:
		_mp_lobby_active = false
		GameBridge.reset_multiplayer_session()
		_mp_err_lbl.text = "Не удалось запустить сервер: возможно, другая комната уже открыта на этом ПК."
		_mp_err_lbl.visible = true
		return

	if GameBridge.radmin != null:
		GameBridge.radmin.call("start_beacon_host", room_name, GAME_PORT,
			"Современный мир", 1, 8, save_path != "", cname)

	var lock_tag := " [Пароль]" if room_pw != "" else ""
	_select_title_lbl.text = "ЛОББИ КОМНАТЫ: %s%s (ХОСТ)" % [room_name, lock_tag]
	_mp_room_hdr_lbl.text = "КОМНАТА «%s»  |  IP: %s" % [room_name, _radmin_ip_edit.text]
	_mp_status_lbl.text = "Ожидание подключения друзей... Вы можете выбрать страну или принять соправителя."
	_mp_status_lbl.add_theme_color_override("font_color", DesignTokens.ACCENT_GREEN)
	_mp_roster_panel.visible = true
	_mp_host_save_row.visible = true
	_mp_coop_req_btn.visible = false
	_mp_ready_btn.visible = false
	_diff_opt.disabled = false
	_launch_btn.visible = true
	_launch_btn.disabled = false
	_launch_btn.text = "Начать партию (1/8)"

	if save_path != "":
		var lres := GameBridge.host_set_lobby_save(save_path)
		if not bool(lres.get("ok", false)):
			_pending_save_path = ""
			_apply_lobby_country_source({})
			_mp_status_lbl.text = "Ошибка загрузки сохранения: %s" % str(lres.get("message", ""))
			_mp_status_lbl.add_theme_color_override("font_color", DesignTokens.ACCENT_RED)
		else:
			_selected_country_id = GameBridge.player_country_id
			_select_country(_selected_country_id, false)
	else:
		_apply_lobby_country_source({})
		var fresh := GameBridge.generate_fresh_world_seed()
		GameBridge.mp_random_seed = fresh
		if _seed_edit != null:
			_seed_edit.text = str(fresh)
			_seed_edit.editable = true
		if _seed_rnd_btn != null:
			_seed_rnd_btn.disabled = false
		if _dynamic_world_cb != null:
			_dynamic_world_cb.disabled = false
			_dynamic_world_cb.button_pressed = GameBridge.dynamic_world_mode
		GameBridge.host_broadcast_roster()

	_rebuild_mp_roster()
	_refresh_sandbox_mode_ui()
	_show_screen("select")


func _enter_client_lobby(host_ip: String, room_name: String, password: String = "") -> void:
	if _mp_nick_edit != null and _mp_nick_edit.text.strip_edges() != "":
		GameBridge.set_player_nickname(_mp_nick_edit.text)
	GameBridge.reset_multiplayer_session()
	GameBridge.active_room_name = room_name
	GameBridge.is_multiplayer = true
	GameBridge.is_host = false
	GameBridge.mp_in_match = false
	GameBridge.mp_handshake_done = false
	GameBridge.pending_connect_password = password
	GameBridge.mp_players.clear()
	GameBridge.mp_country_owners.clear()

	_pending_mp_mode = "client_lobby"
	_pending_host_ip = host_ip
	_pending_save_path = ""
	_mp_lobby_active = true
	_mp_is_ready = false
	_mp_connect_timer = 0.0
	_inspected_country_id = _selected_country_id

	var conn_ok := false
	if GameBridge.net != null:
		GameBridge.net.call("disconnect_all")
		conn_ok = bool(GameBridge.net.call("connect_to_host", host_ip, GAME_PORT))
	if not conn_ok:
		_mp_lobby_active = false
		GameBridge.reset_multiplayer_session()
		_mp_err_lbl.text = "Некорректный IP-адрес сервера: %s" % host_ip
		_mp_err_lbl.visible = true
		return

	_select_title_lbl.text = "ЛОББИ КОМНАТЫ: %s" % room_name
	_mp_room_hdr_lbl.text = "КОМНАТА «%s»  |  Подключение к %s..." % [room_name, host_ip]
	_mp_status_lbl.text = "Установка соединения с сервером хоста..."
	_mp_status_lbl.add_theme_color_override("font_color", DesignTokens.ACCENT_AMBER)
	_mp_roster_panel.visible = true
	_mp_host_save_row.visible = false
	_mp_save_banner_panel.visible = false
	_mp_coop_req_btn.visible = false
	_mp_ready_btn.visible = true
	_mp_ready_btn.disabled = true
	_mp_ready_btn.text = "Готов к игре"
	DesignTokens.style_button(_mp_ready_btn, "steel", 10, 6)
	_diff_opt.disabled = true
	if _seed_edit != null:
		_seed_edit.editable = false
	if _seed_rnd_btn != null:
		_seed_rnd_btn.disabled = true
	if _dynamic_world_cb != null:
		_dynamic_world_cb.disabled = true
	_apply_lobby_country_source({})
	_launch_btn.visible = true
	_launch_btn.disabled = true
	_launch_btn.text = "Подключение к хосту..."
	_rebuild_mp_roster()
	_refresh_sandbox_mode_ui()
	_show_screen("select")


func _leave_mp_lobby() -> void:
	_mp_lobby_active = false
	_mp_roster_panel.visible = false
	_mp_host_save_row.visible = false
	_mp_save_banner_panel.visible = false
	_mp_coop_req_btn.visible = false
	_mp_ready_btn.visible = false
	_coop_modal.visible = false
	if _mp_save_modal != null:
		_mp_save_modal.visible = false
	if _sandbox_modal != null:
		_sandbox_modal.visible = false
	_diff_opt.disabled = false
	_launch_btn.disabled = false
	_pending_save_path = ""
	_apply_lobby_country_source({})
	GameBridge.reset_multiplayer_session()
	if GameBridge.radmin != null:
		GameBridge.radmin.call("start_discovery_listener")
		GameBridge.radmin.call("send_discovery_probe")


func _on_toggle_mp_ready() -> void:
	_mp_is_ready = not _mp_is_ready
	if _mp_is_ready:
		_mp_ready_btn.text = "Готов (нажмите для отмены)"
		DesignTokens.style_button(_mp_ready_btn, "green", 10, 6)
	else:
		_mp_ready_btn.text = "Готов к игре"
		DesignTokens.style_button(_mp_ready_btn, "steel", 10, 6)
	AudioSynth.play_confirm()
	_sync_local_lobby_selection()


func _parse_seed_input() -> int:
	if _seed_edit == null:
		return GameBridge.generate_fresh_world_seed()
	var txt := _seed_edit.text.strip_edges()
	if txt.is_valid_int():
		var v := int(txt) & 0x7FFFFFFF
		if v > 0:
			return v
	if txt != "":
		var h := int(txt.hash()) & 0x7FFFFFFF
		if h > 0:
			return h
	return GameBridge.generate_fresh_world_seed()


func _sync_seed_to_lobby() -> void:
	if _pending_save_path != "" or not _active_save_source_meta.is_empty():
		return
	var s := _parse_seed_input()
	GameBridge.mp_random_seed = s
	if _dynamic_world_cb != null:
		GameBridge.dynamic_world_mode = _dynamic_world_cb.button_pressed
	if _mp_lobby_active and _pending_mp_mode == "host_lobby":
		GameBridge.host_broadcast_roster()


func _on_launch_pressed() -> void:
	AudioSynth.play_confirm()
	if _pending_save_path == "":
		var seed_val := _parse_seed_input()
		GameBridge.mp_random_seed = seed_val
		if _dynamic_world_cb != null:
			GameBridge.dynamic_world_mode = _dynamic_world_cb.button_pressed
			GameBridge.save_profile()
	if _mp_lobby_active and _pending_mp_mode == "host_lobby":
		GameBridge.difficulty = _diff_opt.selected
		_mp_lobby_active = false
		_coop_modal.visible = false
		if _mp_save_modal != null:
			_mp_save_modal.visible = false
		if _sandbox_modal != null:
			_sandbox_modal.visible = false
		start_modern_world.emit(GameBridge.player_country_id, _diff_opt.selected, "host_lobby", _pending_host_ip, GAME_PORT, _pending_save_path)
	else:
		start_modern_world.emit(_selected_country_id, _diff_opt.selected, _pending_mp_mode, _pending_host_ip, GAME_PORT, _pending_save_path)


func _get_country_name(cid: int) -> String:
	if _country_meta_by_id.has(cid):
		return str(_country_meta_by_id[cid].get("name", "Страна"))
	return "Россия"


func _sync_local_lobby_selection() -> void:
	if not _mp_lobby_active:
		return
	var cname := _get_country_name(_selected_country_id)
	if _pending_mp_mode == "host_lobby":
		GameBridge.difficulty = _diff_opt.selected
		GameBridge.host_select_country(_selected_country_id, cname)
		_rebuild_mp_roster()
	elif _pending_mp_mode == "client_lobby" and GameBridge.mp_handshake_done:
		GameBridge.send_lobby_client_update(_selected_country_id, cname, _mp_is_ready, GameBridge.player_nickname)


func _on_lobby_peer_connected(_peer_id: int) -> void:
	if not _mp_lobby_active:
		return
	if _pending_mp_mode == "client_lobby":
		_mp_status_lbl.text = "Соединение установлено, выполняется вход в комнату..."
		_mp_status_lbl.add_theme_color_override("font_color", DesignTokens.ACCENT_BLUE)


func _on_handshake_accepted(_assigned_peer_id: int, room_name: String, in_match: bool) -> void:
	if not _mp_lobby_active or _pending_mp_mode != "client_lobby":
		return
	_mp_room_hdr_lbl.text = "КОМНАТА «%s»  |  Подключено" % room_name
	_mp_status_lbl.text = "Переподключение к активной партии..." if in_match else "Вы в комнате. Выберите свободную страну или запросите совместную игру за занятую."
	_mp_status_lbl.add_theme_color_override("font_color", DesignTokens.ACCENT_AMBER if in_match else DesignTokens.ACCENT_GREEN)
	_mp_ready_btn.disabled = in_match
	_launch_btn.text = "Загрузка партии с хоста..." if in_match else "Ожидание запуска от хоста..."
	_selected_country_id = GameBridge.player_country_id
	_inspected_country_id = _selected_country_id
	if not in_match:
		_sync_local_lobby_selection()
	_rebuild_mp_roster()
	AudioSynth.play_confirm()


func reset_to_start_screen() -> void:
	_saves_opened_from_game = false
	_mp_lobby_active = false
	_pending_save_path = ""
	_pending_mp_mode = "solo"
	_active_save_source_meta.clear()
	if _save_new_slot_btn != null:
		_save_new_slot_btn.visible = false
	if _save_error_banner != null:
		_save_error_banner.visible = false
	if _save_as_dlg != null:
		_save_as_dlg.visible = false
	if _mp_save_modal != null:
		_mp_save_modal.visible = false
	if _rename_modal != null:
		_rename_modal.visible = false
	if _del_modal != null:
		_del_modal.visible = false
	if _coop_modal != null:
		_coop_modal.visible = false
	_show_screen("start")


func show_save_error(reason: String) -> void:
	visible = true
	if _saves_opened_from_game or _screen_saves.visible:
		_show_screen("saves")
		if _save_error_banner != null and _save_error_lbl != null:
			_save_error_lbl.text = reason
			_save_error_banner.visible = true
	elif _screen_mp.visible or _mp_lobby_active:
		show_mp_error(reason)
	else:
		_show_screen("saves")
		if _save_error_banner != null and _save_error_lbl != null:
			_save_error_lbl.text = reason
			_save_error_banner.visible = true


func open_saves_overlay_from_game() -> void:
	_saves_opened_from_game = true
	if _save_new_slot_btn != null:
		_save_new_slot_btn.visible = (GameBridge.sim != null and bool(GameBridge.sim.call("is_initialized")))
	if _save_error_banner != null:
		_save_error_banner.visible = false
	_refresh_save_list()
	_show_screen("saves")
	visible = true


func show_mp_error(reason: String) -> void:
	_mp_lobby_active = false
	_show_screen("mp")
	if _mp_err_lbl != null:
		_mp_err_lbl.text = reason
		_mp_err_lbl.visible = true


func _on_handshake_rejected(reason: String) -> void:
	if not _mp_lobby_active or _pending_mp_mode != "client_lobby":
		return
	var rip := _pending_host_ip
	var rname := GameBridge.active_room_name
	_leave_mp_lobby()
	_show_screen("mp")
	AudioSynth.play_diplo_reject()
	if reason.to_lower().contains("пароль"):
		_open_password_modal(rip, rname, reason)
	else:
		_mp_err_lbl.text = reason
		_mp_err_lbl.visible = true


func _on_lobby_peer_disconnected(_peer_id: int) -> void:
	if not _mp_lobby_active:
		return
	if _pending_mp_mode == "client_lobby":
		_mp_room_hdr_lbl.text = "Соединение с хостом потеряно"
		_mp_status_lbl.text = "Не удалось удержать связь с хостом. Проверьте IP или настройки брандмауэра."
		_mp_status_lbl.add_theme_color_override("font_color", DesignTokens.ACCENT_RED)
		_mp_ready_btn.disabled = true
		_launch_btn.text = "Нет связи с хостом"
		AudioSynth.play_diplo_reject()
	else:
		_rebuild_mp_roster()


func _on_mp_roster_changed() -> void:
	if not _mp_lobby_active:
		return
	if _pending_mp_mode == "client_lobby":
		var diff_i := clampi(GameBridge.difficulty, 0, DIFF_NAMES.size() - 1)
		_diff_opt.selected = diff_i
		if _seed_edit != null and GameBridge.mp_random_seed > 0:
			_seed_edit.text = str(GameBridge.mp_random_seed)
		if _dynamic_world_cb != null:
			_dynamic_world_cb.button_pressed = GameBridge.dynamic_world_mode
		_mp_room_hdr_lbl.text = "КОМНАТА «%s»  |  Сложность: %s (%d/8)" % [
			GameBridge.active_room_name, DIFF_NAMES[diff_i], maxi(1, GameBridge.mp_players.size())
		]
		if GameBridge.mp_players.has(GameBridge.my_peer_id):
			var my_cid := int(GameBridge.mp_players[GameBridge.my_peer_id].get("country_id", _selected_country_id))
			if my_cid > 0 and my_cid != _selected_country_id:
				_selected_country_id = my_cid
				if _country_meta_by_id.has(my_cid):
					_select_country(my_cid, false)
	_update_coop_button_visibility()
	_refresh_sandbox_mode_ui()
	_rebuild_mp_roster()


func _on_mp_lobby_save_changed(save_meta: Dictionary) -> void:
	_apply_lobby_country_source(save_meta)
	if _mp_lobby_active:
		if not save_meta.is_empty():
			var sname := str(save_meta.get("slot_name", "Сохранение"))
			_mp_status_lbl.text = "Загружено сохранение «%s». Выберите любую живую страну из списка." % sname
			_mp_status_lbl.add_theme_color_override("font_color", DesignTokens.ACCENT_AMBER)
		elif _pending_mp_mode == "host_lobby":
			_mp_status_lbl.text = "Ожидание подключения друзей... Вы можете выбрать страну или загрузить сохранение."
			_mp_status_lbl.add_theme_color_override("font_color", DesignTokens.ACCENT_GREEN)
		else:
			_mp_status_lbl.text = "Вы в комнате. Выберите свободную страну или запросите совместную игру за занятую."
			_mp_status_lbl.add_theme_color_override("font_color", DesignTokens.ACCENT_GREEN)
		_rebuild_mp_roster()


func _apply_lobby_country_source(save_meta: Dictionary) -> void:
	_active_save_source_meta = save_meta.duplicate(true) if not save_meta.is_empty() else {}
	var has_save := (not save_meta.is_empty()) and (save_meta.get("countries_brief", []) is Array) and (not (save_meta.get("countries_brief", []) as Array).is_empty())
	var is_custom := bool(save_meta.get("is_custom_map", false))

	if has_save:
		var new_list: Array = []
		var new_by_id: Dictionary = {}
		var new_pop: Dictionary = {}
		for cb in save_meta.get("countries_brief", []):
			if not (cb is Dictionary):
				continue
			var cid := int(cb.get("id", 0))
			if cid <= 0:
				continue
			var merged: Dictionary = {}
			if not is_custom and _default_country_meta_by_id.has(cid):
				merged = (_default_country_meta_by_id[cid] as Dictionary).duplicate(true)
			for k in cb.keys():
				merged[k] = cb[k]
			if not merged.has("government"):
				merged["government"] = "democracy"
			if not merged.has("currency_name"):
				merged["currency_name"] = "Нац. валюта"
			if not merged.has("currency_code"):
				merged["currency_code"] = str(merged.get("iso", "LOC"))
			if not merged.has("bonus"):
				merged["bonus"] = "Живое государство из сохранения (%d рег., %d див.)" % [int(cb.get("regions_count", 0)), int(cb.get("units_count", 0))]
			new_list.append(merged)
			new_by_id[cid] = merged
			new_pop[cid] = int(cb.get("population", 0))
		_meta_countries = new_list
		_country_meta_by_id = new_by_id
		_pop_by_cid = new_pop
	else:
		_meta_countries = _default_meta_countries.duplicate(true)
		_country_meta_by_id = _default_country_meta_by_id.duplicate(true)
		_pop_by_cid = _default_pop_by_cid.duplicate(true)

	# Rebuild scrollable country rows cleanly
	for ch in _country_scroll_box.get_children():
		_country_scroll_box.remove_child(ch)
		ch.queue_free()
	_country_row_btns.clear()
	_build_country_rows_once()
	_apply_country_filters()

	# Update save banner, clear button, and seed lock state
	if _mp_save_banner_panel != null:
		if not save_meta.is_empty():
			var map_ru := "Своя карта" if is_custom else "Современный мир"
			var slot_nm := str(save_meta.get("slot_name", ""))
			var gdate := str(save_meta.get("game_date", "--"))
			var saved_ts := str(save_meta.get("saved_at_str", ""))
			var pl_parts: Array[String] = []
			for pl in save_meta.get("players", []):
				if pl is Dictionary:
					var pn := str(pl.get("nick", "Игрок"))
					var pcn := str(pl.get("country_name", ""))
					pl_parts.append("%s → %s" % [pn, pcn] if pcn != "" else pn)
			var pl_line := ("\nИгроки: " + ", ".join(pl_parts)) if not pl_parts.is_empty() else ""
			_mp_save_banner_lbl.text = "ЗАГРУЗКА ПАРТИИ ИЗ «%s» (%s)\nСохранено: %s  |  Стран: %d  |  Войн: %d  |  Seed: %d  |  %s%s" % [
				slot_nm,
				gdate,
				saved_ts if saved_ts != "" else "--",
				int(save_meta.get("alive_countries_count", _meta_countries.size())),
				int(save_meta.get("wars_count", 0)),
				int(save_meta.get("world_seed", 0)),
				map_ru,
				pl_line,
			]
			_mp_save_banner_panel.visible = true
		else:
			_mp_save_banner_panel.visible = false
	if _mp_clear_save_btn != null:
		_mp_clear_save_btn.disabled = save_meta.is_empty()

	var lock_seed := (not save_meta.is_empty()) or (_mp_lobby_active and _pending_mp_mode == "client_lobby")
	if _seed_edit != null:
		if not save_meta.is_empty() and int(save_meta.get("world_seed", 0)) > 0:
			_seed_edit.text = str(int(save_meta.get("world_seed", 0)))
		_seed_edit.editable = not lock_seed
	if _seed_rnd_btn != null:
		_seed_rnd_btn.disabled = lock_seed
	if _dynamic_world_cb != null:
		_dynamic_world_cb.disabled = lock_seed

	if not _country_meta_by_id.has(_selected_country_id) and not _meta_countries.is_empty():
		var fallback_cid := int(_meta_countries[0].get("id", 1))
		if _country_meta_by_id.has(GameBridge.player_country_id):
			fallback_cid = GameBridge.player_country_id
		_selected_country_id = fallback_cid
	if _country_meta_by_id.has(_selected_country_id):
		_select_country(_selected_country_id, false)


func _on_lobby_coop_request(req: Dictionary) -> void:
	if not _mp_lobby_active:
		return
	_coop_pending_req = req
	var rnick := str(req.get("requester_nick", "Игрок"))
	var cname := str(req.get("country_name", _get_country_name(int(req.get("country_id", 1)))))
	_coop_modal_msg.text = "Игрок %s просит разрешения играть вместе с вами за %s." % [rnick, cname]
	_coop_modal.visible = true
	AudioSynth.play_alliance()


func _on_lobby_coop_response(resp: Dictionary) -> void:
	if not _mp_lobby_active:
		return
	var cname := str(resp.get("country_name", ""))
	if bool(resp.get("accepted", false)):
		_selected_country_id = int(resp.get("country_id", _selected_country_id))
		_inspected_country_id = _selected_country_id
		_mp_status_lbl.text = "Запрос принят! Вы играете совместно за %s." % cname
		_mp_status_lbl.add_theme_color_override("font_color", DesignTokens.ACCENT_GREEN)
		AudioSynth.play_alliance()
	else:
		_mp_status_lbl.text = "Владелец страны %s отклонил запрос на совместную игру." % cname
		_mp_status_lbl.add_theme_color_override("font_color", DesignTokens.ACCENT_RED)
		AudioSynth.play_diplo_reject()
	_update_coop_button_visibility()
	_refresh_sandbox_mode_ui()
	_rebuild_mp_roster()


func _on_coop_request_btn_pressed() -> void:
	if not _mp_lobby_active or _inspected_country_id <= 0:
		return
	var cname := _get_country_name(_inspected_country_id)
	GameBridge.send_coop_request(_inspected_country_id, cname)
	_mp_status_lbl.text = "Запрос на совместную игру за %s отправлен владельцу..." % cname
	_mp_status_lbl.add_theme_color_override("font_color", DesignTokens.ACCENT_AMBER)
	AudioSynth.play_click()


func _update_coop_button_visibility() -> void:
	if not _mp_lobby_active or not GameBridge.mp_handshake_done:
		_mp_coop_req_btn.visible = false
		return
	if GameBridge.is_country_occupied_by_other(_inspected_country_id):
		var cname := _get_country_name(_inspected_country_id)
		_mp_coop_req_btn.text = "Запросить совместную игру за %s" % cname
		_mp_coop_req_btn.visible = true
	else:
		_mp_coop_req_btn.visible = false


func _on_lobby_match_started(cfg: Dictionary) -> void:
	if not _mp_lobby_active or _pending_mp_mode != "client_lobby":
		return
	_mp_lobby_active = false
	_coop_modal.visible = false
	var diff_i := clampi(int(cfg.get("difficulty", 1)), 0, DIFF_NAMES.size() - 1)
	var my_cid := GameBridge.player_country_id
	if GameBridge.mp_players.has(GameBridge.my_peer_id):
		var assigned := int(GameBridge.mp_players[GameBridge.my_peer_id].get("country_id", my_cid))
		if assigned > 0:
			my_cid = assigned
	AudioSynth.play_confirm()
	start_modern_world.emit(my_cid, diff_i, "client_lobby", _pending_host_ip, GAME_PORT, "")


func _rebuild_mp_roster() -> void:
	if _mp_roster_box == null:
		return
	for ch in _mp_roster_box.get_children():
		_mp_roster_box.remove_child(ch)
		ch.queue_free()

	if GameBridge.mp_players.is_empty():
		var wl := Label.new()
		wl.text = "Ожидание ответа сервера..."
		wl.add_theme_font_size_override("font_size", 11)
		wl.add_theme_color_override("font_color", DesignTokens.TEXT_SECONDARY)
		_mp_roster_box.add_child(wl)
		return

	# Group players cleanly by country_id so Co-op teams appear under ONE flag!
	var groups: Dictionary = {} # country_id -> Array[Dictionary]
	var group_order: Array[int] = []
	var pkeys := GameBridge.mp_players.keys()
	pkeys.sort()
	for k in pkeys:
		var p: Dictionary = GameBridge.mp_players[k]
		var cid := int(p.get("country_id", 0))
		if not groups.has(cid):
			groups[cid] = []
			group_order.append(cid)
		(groups[cid] as Array).append(p)

	for cid in group_order:
		var plist: Array = groups[cid]
		plist.sort_custom(func(a: Dictionary, b: Dictionary) -> bool:
			var la := 0 if str(a.get("role", "")) == "leader" else 1
			var lb := 0 if str(b.get("role", "")) == "leader" else 1
			if la != lb:
				return la < lb
			return int(a.get("id", 0)) < int(b.get("id", 0))
		)

		var row := HBoxContainer.new()
		row.add_theme_constant_override("separation", 6)

		var fl := TextureRect.new()
		fl.custom_minimum_size = Vector2(28, 18)
		fl.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
		fl.texture_filter = CanvasItem.TEXTURE_FILTER_NEAREST
		if _country_meta_by_id.has(cid):
			var cm: Dictionary = _country_meta_by_id[cid]
			fl.texture = FlagGenerator.get_flag_texture(
				str(cm.get("flag_layout", "h_tri")), str(cm.get("flag_c1", "#FFFFFF")),
				str(cm.get("flag_c2", "#0039A6")), str(cm.get("flag_c3", "#D52B1E")),
				str(cm.get("flag_emblem", "none")), 28, 18, str(cm.get("iso", ""))
			)
		row.add_child(fl)

		var cname := _get_country_name(cid) if cid > 0 else "Без страны"
		var desc_txt := ""
		var all_ready := true
		if plist.size() == 1:
			var sp: Dictionary = plist[0]
			var pname := str(sp.get("name", "Игрок"))
			if int(sp.get("id", -1)) == GameBridge.my_peer_id:
				pname += " (Вы)"
			desc_txt = "%s — %s" % [pname, cname]
			all_ready = bool(sp.get("ready", false))
		else:
			var parts: Array[String] = []
			for sp in plist:
				var rtag := "Лидер" if str(sp.get("role", "")) == "leader" else "Соправитель"
				var pn := str(sp.get("name", "Игрок"))
				if int(sp.get("id", -1)) == GameBridge.my_peer_id:
					pn += " (Вы)"
				parts.append("%s: %s" % [rtag, pn])
				if not bool(sp.get("ready", false)):
					all_ready = false
			desc_txt = "%s\n%s" % [cname, " | ".join(parts)]

		var nl := Label.new()
		nl.text = desc_txt
		nl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		nl.add_theme_font_size_override("font_size", 11)
		nl.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
		row.add_child(nl)

		var rl := Label.new()
		rl.text = "Готов" if all_ready else "Выбирает"
		rl.add_theme_font_size_override("font_size", 11)
		rl.add_theme_color_override("font_color", DesignTokens.ACCENT_GREEN if all_ready else DesignTokens.ACCENT_AMBER)
		row.add_child(rl)

		# Host-only manual country reassign selector on a clean compact second row (never squeezes player name!)
		if _pending_mp_mode == "host_lobby" and plist.size() == 1:
			var tpid := int(plist[0].get("id", 0))
			if tpid > 0:
				var item_vb := VBoxContainer.new()
				item_vb.add_theme_constant_override("separation", 3)
				item_vb.add_child(row)

				var reassign_row := HBoxContainer.new()
				reassign_row.add_theme_constant_override("separation", 6)
				var r_lbl := Label.new()
				r_lbl.text = "Пересадить:"
				DesignTokens.apply_ui(r_lbl, 10, "regular", DesignTokens.TEXT_SECONDARY)
				reassign_row.add_child(r_lbl)

				var reassign_opt := OptionButton.new()
				reassign_opt.size_flags_horizontal = Control.SIZE_EXPAND_FILL
				reassign_opt.custom_minimum_size = Vector2(0, 24)
				reassign_opt.clip_text = true
				reassign_opt.fit_to_longest_item = false
				reassign_opt.text_overrun_behavior = TextServer.OVERRUN_TRIM_ELLIPSIS
				reassign_opt.tooltip_text = "Пересадить игрока на другую страну"
				DesignTokens.apply_ui(reassign_opt, 10, "regular", DesignTokens.TEXT_PRIMARY)
				var sel_idx := 0
				var opt_i := 0
				for cm in _meta_countries:
					var mcid := int(cm.get("id", 0))
					var occupied := GameBridge.mp_country_owners.has(mcid) and int(GameBridge.mp_country_owners[mcid]) != tpid
					if occupied:
						continue
					reassign_opt.add_item(str(cm.get("name", "")), mcid)
					if mcid == cid:
						sel_idx = opt_i
					opt_i += 1
				if opt_i > 0:
					reassign_opt.selected = sel_idx
					var cap_tpid := tpid
					reassign_opt.item_selected.connect(func(idx: int):
						var ncid := reassign_opt.get_item_id(idx)
						var ncname := reassign_opt.get_item_text(idx)
						var rres := GameBridge.host_reassign_player_country(cap_tpid, ncid, ncname)
						if not bool(rres.get("ok", false)):
							_mp_status_lbl.text = str(rres.get("message", "Не удалось пересадить игрока."))
							_mp_status_lbl.add_theme_color_override("font_color", DesignTokens.ACCENT_RED)
							AudioSynth.play_diplo_reject()
						else:
							AudioSynth.play_click()
					)
					reassign_row.add_child(reassign_opt)
					item_vb.add_child(reassign_row)
				_mp_roster_box.add_child(item_vb)
			else:
				_mp_roster_box.add_child(row)
		else:
			_mp_roster_box.add_child(row)

	if _pending_mp_mode == "host_lobby":
		_launch_btn.text = "Начать партию (%d/8)" % maxi(1, GameBridge.mp_players.size())


func _build_country_rows_once() -> void:
	for c in _meta_countries:
		var cid := int(c.get("id", 0))
		var nm := str(c.get("name", ""))
		var cap := str(c.get("capital", ""))
		var al := int(c.get("alliance_id", 0))
		var bloc_tag := "  [ОДКБ]" if al == 1 else ("  [НАТО]" if al == 2 else "")

		var row_btn := Button.new()
		row_btn.alignment = HORIZONTAL_ALIGNMENT_LEFT
		row_btn.custom_minimum_size = Vector2(0, 34)
		row_btn.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		row_btn.clip_text = true
		row_btn.text_overrun_behavior = TextServer.OVERRUN_TRIM_ELLIPSIS
		if not _active_save_source_meta.is_empty() and c.has("regions_count"):
			row_btn.text = "%s (%d рег. / %d див.)%s" % [nm, int(c.get("regions_count", 0)), int(c.get("units_count", 0)), bloc_tag]
		else:
			row_btn.text = "%s — %s%s" % [nm, cap, bloc_tag]
		row_btn.icon = FlagGenerator.get_flag_texture(
			str(c.get("flag_layout", "h_tri")),
			str(c.get("flag_c1", "#FFFFFF")),
			str(c.get("flag_c2", "#0039A6")),
			str(c.get("flag_c3", "#D52B1E")),
			str(c.get("flag_emblem", "none")),
			32, 22, str(c.get("iso", ""))
		)
		var captured_cid := cid
		row_btn.pressed.connect(func():
			_select_country(captured_cid)
			AudioSynth.play_click()
		)
		_country_scroll_box.add_child(row_btn)
		_country_row_btns[cid] = row_btn


func _update_filter_styles() -> void:
	for k in _filter_btns.keys():
		var b: Button = _filter_btns[k]
		DesignTokens.style_button(b, "amber" if k == _filter_mode else "recessed", 6, 4)


func _apply_country_filters() -> void:
	var q := _search_edit.text.strip_edges().to_lower() if _search_edit != null else ""
	var shown := 0
	for c in _meta_countries:
		var cid := int(c.get("id", 0))
		if not _country_row_btns.has(cid):
			continue
		var nm := str(c.get("name", ""))
		var cap := str(c.get("capital", ""))
		var iso := str(c.get("iso", ""))
		var gdp := float(c.get("gdp", 0.0))
		var al := int(c.get("alliance_id", 0))
		var cont := str(c.get("continent", "other"))

		var ok := true
		match _filter_mode:
			"major": ok = (gdp >= 450.0 or cid <= 16)
			"europe": ok = (cont == "europe")
			"asia": ok = (cont == "asia")
			"america": ok = (cont == "america")
			"africa": ok = (cont == "africa")
			"csto": ok = (al == 1)
			"nato": ok = (al == 2)
		if ok and q != "":
			ok = (nm.to_lower().contains(q) or cap.to_lower().contains(q) or iso.to_lower().contains(q))

		var b: Button = _country_row_btns[cid]
		b.visible = ok
		if ok:
			shown += 1
	if _select_count_lbl != null:
		_select_count_lbl.text = "Показано: %d из %d государств" % [shown, _meta_countries.size()]


func _select_country(cid: int, sync_to_net: bool = true) -> void:
	if not _country_meta_by_id.has(cid):
		return
	_inspected_country_id = cid
	var occupied_by_other := _mp_lobby_active and GameBridge.mp_handshake_done and GameBridge.is_country_occupied_by_other(cid)
	if not occupied_by_other:
		_selected_country_id = cid
	var c: Dictionary = _country_meta_by_id[cid]
	var iso := str(c.get("iso", ""))
	var has_cflag := bool(c.get("has_custom_flag", false))
	_show_flag_rect.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
	_show_flag_rect.texture = FlagGenerator.get_flag_texture(
		str(c.get("flag_layout", "h_tri")),
		str(c.get("flag_c1", "#FFFFFF")),
		str(c.get("flag_c2", "#0039A6")),
		str(c.get("flag_c3", "#D52B1E")),
		str(c.get("flag_emblem", "none")),
		96, 64, iso, has_cflag
	)
	var emb_raw := str(c.get("flag_emblem", "none"))
	var emb := "eagle" if (not has_cflag and iso == "RUS" and (emb_raw == "" or emb_raw == "none")) else (emb_raw if emb_raw != "" and emb_raw != "none" else "shield")
	_show_emblem_rect.texture = FlagGenerator.get_emblem_texture(emb, 64)
	_show_name_lbl.text = str(c.get("name", ""))
	_show_sub_lbl.text = "Валюта: %s (%s)" % [str(c.get("currency_name", "")), str(c.get("currency_code", ""))]
	_show_desc_lbl.text = str(c.get("bonus", ""))
	_pill_capital.text = str(c.get("capital", ""))
	_pill_gov.text = IconLibrary.gov_to_ru(str(c.get("government", "democracy")))
	var pop := int(_pop_by_cid.get(cid, int(c.get("pop_target", 0))))
	_pill_pop.text = IconLibrary.format_int(pop)
	var gdp := float(c.get("gdp", 0.0))
	_pill_gdp.text = "$%s млрд" % (("%.1f" % gdp) if gdp < 10.0 else IconLibrary.format_int(int(gdp)))
	var divs := int(c.get("units_count", -1))
	if divs < 0:
		divs = 6 if gdp > 1500.0 else (3 if gdp > 400.0 else (2 if gdp > 80.0 else 1))
	_pill_army.text = "%d див." % divs
	var al := int(c.get("alliance_id", 0))
	_pill_bloc.text = "ОДКБ" if al == 1 else ("НАТО" if al == 2 else "Вне блоков")

	for k in _country_row_btns.keys():
		var b: Button = _country_row_btns[k]
		if int(k) == _selected_country_id:
			DesignTokens.style_button(b, "amber", 8, 4)
		else:
			DesignTokens.style_button(b, "recessed", 8, 4)
		DesignTokens.preserve_flag_icon_colors(b)
	if _map_canvas != null:
		_map_canvas.queue_redraw()
	if _mp_lobby_active:
		if sync_to_net and not occupied_by_other:
			_sync_local_lobby_selection()
		_update_coop_button_visibility()


# =========================================================================
# INTERACTIVE CENTER WORLD MAP PREVIEW (CLICK TO SELECT COUNTRY!)
# =========================================================================
func _get_preview_draw_rect() -> Rect2:
	if _map_canvas == null:
		return Rect2()
	var sz := _map_canvas.size
	if sz.x <= 1.0 or sz.y <= 1.0:
		return Rect2()
	var aspect := 2.0 # 3840x1920 = 2:1
	var w := sz.x
	var h := w / aspect
	if h > sz.y:
		h = sz.y
		w = h * aspect
	return Rect2((sz.x - w) * 0.5, (sz.y - h) * 0.5, w, h)


func _sample_preview_country(local_pos: Vector2) -> int:
	if _id_lookup_img == null:
		return 0
	var r := _get_preview_draw_rect()
	if not r.has_point(local_pos) or r.size.x <= 1.0 or r.size.y <= 1.0:
		return 0
	var nx := clampf((local_pos.x - r.position.x) / r.size.x, 0.0, 0.9999)
	var ny := clampf((local_pos.y - r.position.y) / r.size.y, 0.0, 0.9999)
	var px := clampi(int(nx * float(_id_lookup_img.get_width())), 0, _id_lookup_img.get_width() - 1)
	var py := clampi(int(ny * float(_id_lookup_img.get_height())), 0, _id_lookup_img.get_height() - 1)
	var col := _id_lookup_img.get_pixel(px, py)
	return int(round(col.r * 255.0)) + int(round(col.g * 255.0)) * 256


func _on_preview_map_input(event: InputEvent) -> void:
	if event is InputEventMouseMotion:
		var mm := event as InputEventMouseMotion
		var cid := _sample_preview_country(mm.position)
		if cid != _hovered_preview_cid:
			_hovered_preview_cid = cid
			if cid > 0 and _country_meta_by_id.has(cid):
				_map_hover_lbl.text = str(_country_meta_by_id[cid].get("name", ""))
			else:
				_map_hover_lbl.text = ""
	elif event is InputEventMouseButton:
		var mb := event as InputEventMouseButton
		if mb.button_index == MOUSE_BUTTON_LEFT and mb.pressed:
			var cid := _sample_preview_country(mb.position)
			if cid > 0 and _country_meta_by_id.has(cid):
				_select_country(cid)
				AudioSynth.play_click()


func _draw_preview_map() -> void:
	if _map_canvas == null or _preview_tex == null:
		return
	var r := _get_preview_draw_rect()
	_map_canvas.draw_rect(Rect2(Vector2.ZERO, _map_canvas.size), Color("#0D0E0C"), true)
	_map_canvas.draw_texture_rect(_preview_tex, r, false)
	_map_canvas.draw_rect(r, DesignTokens.BORDER_HOVER, false, 1.5)

	# Draw crisp tactical amber target reticle & label on selected country
	if _country_meta_by_id.has(_selected_country_id):
		var c: Dictionary = _country_meta_by_id[_selected_country_id]
		var cx := float(c.get("cap_x", _meta_grid_w * 0.5)) / maxf(1.0, _meta_grid_w)
		var cy := float(c.get("cap_y", _meta_grid_h * 0.5)) / maxf(1.0, _meta_grid_h)
		var pt := r.position + Vector2(cx * r.size.x, cy * r.size.y)
		var amb := DesignTokens.ACCENT_AMBER
		_map_canvas.draw_arc(pt, 10.0, 0.0, TAU, 24, amb, 1.5)
		_map_canvas.draw_line(pt + Vector2(-15, 0), pt + Vector2(-6, 0), amb, 1.5)
		_map_canvas.draw_line(pt + Vector2(6, 0), pt + Vector2(15, 0), amb, 1.5)
		_map_canvas.draw_line(pt + Vector2(0, -15), pt + Vector2(0, -6), amb, 1.5)
		_map_canvas.draw_line(pt + Vector2(0, 6), pt + Vector2(0, 15), amb, 1.5)
		_map_canvas.draw_rect(Rect2(pt - Vector2(2.5, 2.5), Vector2(5, 5)), DesignTokens.TEXT_BRIGHT, true)

		var nm := str(c.get("name", ""))
		var fnt := IconLibrary.get_mono_font(true)
		var ts := fnt.get_string_size(nm, HORIZONTAL_ALIGNMENT_LEFT, -1, 12)
		var tag_pos := pt + Vector2(-ts.x * 0.5, -18.0)
		tag_pos.x = clampf(tag_pos.x, r.position.x + 8.0, r.position.x + r.size.x - ts.x - 8.0)
		tag_pos.y = clampf(tag_pos.y, r.position.y + 18.0, r.position.y + r.size.y - 8.0)
		var bg_rect := Rect2(tag_pos.x - 6.0, tag_pos.y - ts.y + 1.0, ts.x + 12.0, ts.y + 4.0)
		_map_canvas.draw_rect(bg_rect, Color(0.082, 0.086, 0.078, 0.94), true)
		_map_canvas.draw_rect(bg_rect, amb, false, 1.2)
		_map_canvas.draw_string(fnt, tag_pos, nm, HORIZONTAL_ALIGNMENT_LEFT, -1, 12, DesignTokens.TEXT_BRIGHT)


# =========================================================================
# RADMIN VPN DISCOVERY & SAVES
# =========================================================================
func _process(delta: float) -> void:
	if not visible:
		return
	var dt := clampf(delta, 0.0, 0.05)
	_step_menu_backdrop_and_animations(dt)
	if _screen_mp.visible and GameBridge.radmin != null:
		_probe_timer += delta
		if _probe_timer >= 1.0:
			_probe_timer = 0.0
			GameBridge.radmin.call("send_discovery_probe")
	_poll_timer += delta
	if _poll_timer >= 0.75 and GameBridge.radmin != null:
		_poll_timer = 0.0
		_discovered_cache = GameBridge.radmin.call("get_discovered_servers")
		if _screen_mp.visible:
			_rebuild_server_list()
			_refresh_upnp_status_label()
	if _mp_lobby_active and _pending_mp_mode == "client_lobby" and not GameBridge.mp_handshake_done:
		_mp_connect_timer += delta
		if _mp_connect_timer >= 6.0 and _mp_status_lbl != null:
			_mp_status_lbl.text = "Хост не отвечает (%s). Убедитесь, что хост открыл лобби и разрешил доступ в брандмауэре." % _pending_host_ip
			_mp_status_lbl.add_theme_color_override("font_color", DesignTokens.ACCENT_RED)


func _step_menu_backdrop_and_animations(dt: float) -> void:
	_menu_time += dt
	var vp := get_viewport_rect().size
	if vp.x < 100.0 or vp.y < 100.0:
		return

	# 1. Smooth Ken Burns continuous pan over Eurasia 3D relief theaters (zero jump cuts!)
	var target_uv: Vector2
	var target_zoom: float
	var active_sector_idx := 0
	if _sector_manual_idx >= 0 and _sector_manual_idx < MENU_SECTORS.size():
		_sector_manual_timer -= dt
		var sdef: Dictionary = MENU_SECTORS[_sector_manual_idx]
		target_uv = (sdef["uv"] as Vector2) + Vector2(sin(_menu_time * 0.12) * 0.012, cos(_menu_time * 0.09) * 0.008)
		target_zoom = float(sdef["zoom"]) + 0.10 * sin(_menu_time * 0.22)
		active_sector_idx = _sector_manual_idx
		if _sector_manual_timer <= 0.0:
			_sector_manual_idx = -1
	else:
		# Continuous 48-second smooth tour: Alps -> Caucasus -> Himalayas -> Urals -> Alps
		var phase: float = fposmod(_menu_time / 12.0, float(MENU_SECTORS.size()))
		var i0: int = int(floorf(phase)) % MENU_SECTORS.size()
		var i1: int = (i0 + 1) % MENU_SECTORS.size()
		var frac: float = phase - floorf(phase)
		var smooth_t: float = frac * frac * (3.0 - 2.0 * frac)
		var s0: Dictionary = MENU_SECTORS[i0]
		var s1: Dictionary = MENU_SECTORS[i1]
		target_uv = (s0["uv"] as Vector2).lerp(s1["uv"] as Vector2, smooth_t)
		target_zoom = lerpf(float(s0["zoom"]), float(s1["zoom"]), smooth_t) + 0.12 * sin(_menu_time * 0.24)
		active_sector_idx = i0 if frac < 0.55 else i1

	var cam_blend := 1.0 - exp(-2.2 * dt)
	_cam_uv_cur = _cam_uv_cur.lerp(target_uv, cam_blend)
	_cam_zoom_cur = lerpf(_cam_zoom_cur, target_zoom, cam_blend)

	# 2. Delicate cursor parallax (clamped dt + exponential damping + clean snap to rest)
	if _screen_start != null and _screen_start.visible:
		var mpos := get_viewport().get_mouse_position()
		if Rect2(Vector2.ZERO, vp).has_point(mpos):
			var norm := ((mpos / vp) - Vector2(0.5, 0.5)) * 2.0
			_parallax_target = Vector2(clampf(norm.x, -1.0, 1.0) * 0.011, clampf(norm.y, -1.0, 1.0) * 0.008)
		else:
			_parallax_target = Vector2.ZERO
	else:
		_parallax_target = Vector2.ZERO

	var p_blend := 1.0 - exp(-6.5 * dt)
	_parallax_cur = _parallax_cur.lerp(_parallax_target, p_blend)
	if _parallax_cur.distance_to(_parallax_target) < 0.00004:
		_parallax_cur = _parallax_target

	# 3. Push live uniforms to GPU relief backdrop shader
	if _bg_shader_mat != null:
		_bg_shader_mat.set_shader_parameter("viewport_size", vp)
		_bg_shader_mat.set_shader_parameter("cam_center_uv", _cam_uv_cur)
		_bg_shader_mat.set_shader_parameter("cam_zoom", _cam_zoom_cur)
		_bg_shader_mat.set_shader_parameter("parallax_uv", _parallax_cur)
		_bg_shader_mat.set_shader_parameter("time_sec", _menu_time)

	# 4. Animate ambient dust motes & redraw tactical overlay ONLY on Start screen
	if _screen_start != null and _screen_start.visible:
		for m in _dust_motes:
			var p: Vector2 = m["pos"]
			var v: Vector2 = m["vel"]
			p.x = fposmod(p.x + v.x * dt, 1.0)
			p.y = fposmod(p.y + v.y * dt, 1.0)
			m["pos"] = p
		if _tactical_bg_canvas != null and _tactical_bg_canvas.visible:
			_tactical_bg_canvas.queue_redraw()

		# Update live HQ sector telemetry readout
		if _sector_title_lbl != null and _sector_coord_lbl != null:
			var sname := str(MENU_SECTORS[active_sector_idx]["name"])
			var hdr_txt := "СЕКТОР: %s" % sname
			if _sector_title_lbl.text != hdr_txt:
				_sector_title_lbl.text = hdr_txt
				_update_sector_btn_styles(active_sector_idx if active_sector_idx < 3 else 0)
			var lon := (_cam_uv_cur.x * 360.0) - 180.0
			var lat := 84.0 - (_cam_uv_cur.y * 142.0)
			var lat_s := "%.1f° %s" % [absf(lat), "N" if lat >= 0.0 else "S"]
			var lon_s := "%.1f° %s" % [absf(lon), "E" if lon >= 0.0 else "W"]
			_sector_coord_lbl.text = "%s  //  %s" % [lat_s, lon_s]

		# 5. Staggered entrance choreography (quintic ease-out, snaps cleanly to 0 px / alpha 1.0)
		if _enter_anim_active:
			_enter_anim_time += dt
			var all_done := true
			if _start_brand_inner != null:
				var bt := clampf(_enter_anim_time / 0.36, 0.0, 1.0)
				var be := 1.0 - pow(1.0 - bt, 4.0)
				_start_brand_inner.modulate.a = 1.0 if bt >= 1.0 else be
				if bt < 1.0:
					all_done = false
			if _start_foot_lbl != null:
				var ft := clampf((_enter_anim_time - 0.28) / 0.30, 0.0, 1.0)
				_start_foot_lbl.modulate.a = 1.0 if ft >= 1.0 else ft
				if ft < 1.0:
					all_done = false
			for entry in _start_menu_entries:
				var delay := float(entry["enter_delay"])
				var et := clampf((_enter_anim_time - delay) / 0.34, 0.0, 1.0)
				if et < 1.0:
					all_done = false
				var ee := 1.0 - pow(1.0 - et, 4.0)
				var vis: Control = entry["visual"]
				if vis != null:
					vis.modulate.a = 1.0 if et >= 1.0 else ee
			if all_done:
				_enter_anim_active = false

		# 6. Stationary-hitbox 2.5D button hover glide & left amber bar reveal (zero jitter at rest!)
		var h_blend := 1.0 - exp(-16.0 * dt)
		for entry in _start_menu_entries:
			var btn: Button = entry["btn"]
			var vis: Control = entry["visual"]
			var bar: ColorRect = entry["bar"]
			var is_prim: bool = bool(entry["is_primary"])
			var target_h := 1.0 if (btn.is_hovered() or btn.has_focus()) else 0.0
			var cur_h := lerpf(float(entry["hover_t"]), target_h, h_blend)
			if absf(cur_h - target_h) < 0.004:
				cur_h = target_h
			entry["hover_t"] = cur_h

			var enter_off := 0.0
			if _enter_anim_active:
				var et := clampf((_enter_anim_time - float(entry["enter_delay"])) / 0.34, 0.0, 1.0)
				var ee := 1.0 - pow(1.0 - et, 4.0)
				enter_off = lerpf(-18.0, 0.0, ee)
			var glide_x := cur_h * (4.0 if is_prim else 6.0) + enter_off
			if absf(glide_x) < 0.05:
				glide_x = 0.0
			if vis != null and (absf(vis.offset_left - glide_x) > 0.01 or absf(vis.offset_right - glide_x) > 0.01):
				vis.offset_left = glide_x
				vis.offset_right = glide_x
			if bar != null:
				var target_w := (4.5 if cur_h > 0.05 else 3.5) if is_prim else (3.5 * cur_h)
				if absf(bar.offset_right - target_w) > 0.05:
					bar.offset_right = target_w


func _refresh_upnp_status_label() -> void:
	if _upnp_status_lbl == null or GameBridge.radmin == null or not GameBridge.radmin.has_method("get_upnp_status"):
		return
	var st: Dictionary = GameBridge.radmin.call("get_upnp_status")
	var sname := str(st.get("state", "idle"))
	var msg := str(st.get("message", ""))
	if sname == "mapped":
		_upnp_dot.texture = IconLibrary.get_icon("dot_green")
		_upnp_status_lbl.text = msg
		_upnp_status_lbl.add_theme_color_override("font_color", DesignTokens.ACCENT_GREEN)
	elif sname == "probing":
		_upnp_dot.texture = IconLibrary.get_icon("dot_amber")
		_upnp_status_lbl.text = msg
		_upnp_status_lbl.add_theme_color_override("font_color", DesignTokens.ACCENT_AMBER)
	elif sname == "unavailable":
		_upnp_dot.texture = IconLibrary.get_icon("dot_amber")
		_upnp_status_lbl.text = msg
		_upnp_status_lbl.add_theme_color_override("font_color", DesignTokens.TEXT_SECONDARY)


func _rebuild_server_list() -> void:
	for ch in _server_box.get_children():
		_server_box.remove_child(ch)
		ch.queue_free()
	if _discovered_cache.is_empty():
		var l := Label.new()
		l.text = "Поиск комнат в сети... Убедитесь, что друг нажал «Запустить сервер и открыть лобби»."
		l.autowrap_mode = TextServer.AUTOWRAP_WORD
		l.add_theme_font_size_override("font_size", 12)
		l.add_theme_color_override("font_color", DesignTokens.TEXT_SECONDARY)
		_server_box.add_child(l)
		return
	for s in _discovered_cache:
		var lname := str(s.get("lobby_name", "Партия Pixel-War"))
		var sip := str(s.get("ip", ""))
		var pcur := int(s.get("players", 1))
		var pmax := int(s.get("max_players", 8))
		var host_c := str(s.get("host_country", ""))
		var host_nick := str(s.get("host_nickname", "Хост"))
		var has_pw := bool(s.get("has_password", false))
		var ping_ms := maxi(1, int(s.get("ping_ms", 1)))
		var stag := " [Сохранение]" if bool(s.get("is_saved_game", false)) else ""

		# 2.5D cursor-tilting room card (strict static hitbox -> zero hover flicker!)
		var tilt_wrap := TiltCard25D.new()
		tilt_wrap.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		tilt_wrap.custom_minimum_size = Vector2(0, 62)
		tilt_wrap.max_tilt_deg = 3.6
		tilt_wrap.shadow_parallax_px = 6.0
		tilt_wrap.body_shift_px = 2.0
		tilt_wrap.hover_scale_boost = 0.007
		tilt_wrap.sheen_tint = Color(0.95, 0.88, 0.72, 0.09)
		_server_box.add_child(tilt_wrap)

		var card := PanelContainer.new()
		var is_sel := (sip == _selected_server_ip and lname == _selected_server_name)
		card.add_theme_stylebox_override("panel", DesignTokens.make_flat_edges(
			DesignTokens.BG_AMBER_DIM if is_sel else DesignTokens.BG_RECESSED,
			DesignTokens.ACCENT_AMBER if is_sel else DesignTokens.BORDER_GRID,
			3 if is_sel else 1, 1, 1, 1, 1, 10, 8))
		tilt_wrap.set_card_content(card)

		var row := HBoxContainer.new()
		row.add_theme_constant_override("separation", 10)
		row.alignment = BoxContainer.ALIGNMENT_CENTER
		card.add_child(row)

		var ic := TextureRect.new()
		ic.texture = IconLibrary.get_icon("lock" if has_pw else ("dot_green" if bool(s.get("is_radmin", false)) else "network"))
		ic.custom_minimum_size = Vector2(18, 18)
		ic.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
		ic.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
		if has_pw:
			ic.modulate = DesignTokens.ACCENT_AMBER
		row.add_child(ic)

		var mid := VBoxContainer.new()
		mid.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		mid.add_theme_constant_override("separation", 2)
		row.add_child(mid)

		var t1 := DesignTokens.make_ellipsis_label("%s%s" % [lname, stag], 13, DesignTokens.TEXT_PRIMARY, false, "semibold")
		mid.add_child(t1)

		var t2 := DesignTokens.make_ellipsis_label("Хост: %s (%s)  |  %s" % [host_nick, (host_c if host_c != "" else "Выбор страны"), sip], 11, DesignTokens.TEXT_SECONDARY)
		mid.add_child(t2)

		var meta_vb := VBoxContainer.new()
		meta_vb.alignment = BoxContainer.ALIGNMENT_CENTER
		meta_vb.add_theme_constant_override("separation", 2)
		row.add_child(meta_vb)

		var cnt_l := Label.new()
		cnt_l.text = "%d/%d" % [pcur, pmax]
		cnt_l.horizontal_alignment = HORIZONTAL_ALIGNMENT_RIGHT
		DesignTokens.apply_mono(cnt_l, 12, true, DesignTokens.ACCENT_GREEN)
		meta_vb.add_child(cnt_l)

		var png_l := Label.new()
		png_l.text = "%d мс" % ping_ms
		png_l.horizontal_alignment = HORIZONTAL_ALIGNMENT_RIGHT
		DesignTokens.apply_mono(png_l, 10, false, DesignTokens.TEXT_SECONDARY)
		meta_vb.add_child(png_l)

		var pick_b := Button.new()
		pick_b.text = "Войти"
		pick_b.icon = IconLibrary.get_icon("lock" if has_pw else "play")
		pick_b.custom_minimum_size = Vector2(92, 34)
		DesignTokens.style_button(pick_b, "amber" if has_pw else "normal", 8, 4)
		var cap_ip := sip
		var cap_name := lname
		var cap_pw := has_pw
		pick_b.pressed.connect(func():
			_selected_server_ip = cap_ip
			_selected_server_name = cap_name
			_selected_server_locked = cap_pw
			_direct_ip_edit.text = cap_ip
			_mp_err_lbl.visible = false
			AudioSynth.play_confirm()
			if cap_pw:
				_open_password_modal(cap_ip, cap_name, "")
			else:
				_enter_client_lobby(cap_ip, cap_name, "")
		)
		row.add_child(pick_b)


func _apply_menu_responsive_layout() -> void:
	if not is_inside_tree():
		return
	var vp := get_viewport_rect().size
	if vp.x < 100.0:
		return
	var compact := vp.x < 1380.0
	var tight_h := vp.y < 760.0
	_fit_settings_card()
	if _bg_shader_mat != null:
		_bg_shader_mat.set_shader_parameter("viewport_size", vp)
	if _start_left_rail != null:
		var margin_x := 22.0 if vp.x < 1120.0 else (34.0 if compact else 44.0)
		var margin_y := 22.0 if tight_h else 38.0
		var rail_w := clampf(vp.x * 0.34, 340.0, 412.0)
		_start_left_rail.offset_left = margin_x
		_start_left_rail.offset_right = margin_x + rail_w
		_start_left_rail.offset_top = margin_y
		_start_left_rail.offset_bottom = -margin_y
		var btn_h_prim := 44.0 if tight_h else 50.0
		var btn_h_norm := 39.0 if tight_h else 44.0
		for entry in _start_menu_entries:
			var btn: Button = entry["btn"]
			if btn != null:
				btn.custom_minimum_size.y = btn_h_prim if bool(entry["is_primary"]) else btn_h_norm
	if _start_telemetry_panel != null:
		var show_tele := vp.x >= 940.0
		_start_telemetry_panel.visible = show_tele
		if show_tele:
			var tw := minf(336.0, maxf(248.0, vp.x - (_start_left_rail.offset_right + 56.0)))
			var pad_r := 20.0 if compact else 28.0
			_start_telemetry_panel.offset_right = -pad_r
			_start_telemetry_panel.offset_left = -(pad_r + tw)
			_start_telemetry_panel.offset_bottom = -20.0 if tight_h else -28.0
			_start_telemetry_panel.offset_top = _start_telemetry_panel.offset_bottom - 76.0
	if _select_left_card != null:
		_select_left_card.custom_minimum_size.x = 304.0 if compact else 348.0
	if _select_right_col != null and _select_right_col.get_parent() is Control:
		(_select_right_col.get_parent() as Control).custom_minimum_size.x = 326.0 if compact else 356.0
	if _country_tilt_card != null:
		_country_tilt_card.custom_minimum_size = Vector2(296.0 if compact else 324.0, 316.0 if vp.y < 780.0 else 346.0)


func _scan_radmin_quietly() -> void:
	if GameBridge.radmin == null:
		_radmin_dot.texture = IconLibrary.get_icon("dot_amber")
		_radmin_status_lbl.text = "Сетевой режим готов"
		_radmin_ip_edit.text = "127.0.0.1"
		return
	var scan: Dictionary = GameBridge.radmin.call("scan_network_adapters")
	if bool(scan.get("radmin_found", false)):
		_radmin_dot.texture = IconLibrary.get_icon("dot_green")
		_radmin_status_lbl.text = "Radmin VPN подключён"
		_radmin_status_lbl.add_theme_color_override("font_color", DesignTokens.ACCENT_GREEN)
		_radmin_ip_edit.text = str(scan.get("radmin_ip", ""))
	else:
		_radmin_dot.texture = IconLibrary.get_icon("dot_amber")
		_radmin_status_lbl.text = "Radmin VPN не запущен — используется локальный адрес"
		_radmin_status_lbl.add_theme_color_override("font_color", DesignTokens.ACCENT_AMBER)
		_radmin_ip_edit.text = str(scan.get("lan_ip", "127.0.0.1"))


func _on_fix_firewall() -> void:
	if GameBridge.radmin == null:
		return
	var res: Dictionary = GameBridge.radmin.call("setup_firewall_rules", GAME_PORT, DISCOVERY_PORT)
	_fw_status_lbl.text = "Правила брандмауэра Windows успешно применены." if bool(res.get("ok", false)) else "Запустите игру от имени администратора для настройки брандмауэра."
	AudioSynth.play_confirm()


func _update_save_filter_styles() -> void:
	for k in _save_filter_btns.keys():
		var b: Button = _save_filter_btns[k]
		DesignTokens.style_button(b, "amber" if k == _save_filter_mode else "recessed", 8, 4)


func _build_save_management_modals() -> void:
	# 1. In-Lobby MP Save Picker Modal
	_mp_save_modal = ColorRect.new()
	_mp_save_modal.z_index = 26
	_mp_save_modal.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	_mp_save_modal.color = Color(0.0, 0.0, 0.0, 0.0)
	_mp_save_modal.visible = false
	DesignTokens.attach_glass_blur(_mp_save_modal, 0.70, 2.0, Color(0, 0, 0, 0), false)
	add_child(_mp_save_modal)

	var mc := CenterContainer.new()
	mc.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	_mp_save_modal.add_child(mc)

	var mcard := PanelContainer.new()
	mcard.custom_minimum_size = Vector2(620, 440)
	mcard.add_theme_stylebox_override("panel", DesignTokens.make_flat(DesignTokens.BG_ELEVATED, DesignTokens.ACCENT_AMBER, 1, 1, 18, 16, 10))
	DesignTokens.attach_corner_ticks(mcard, DesignTokens.ACCENT_AMBER, 10.0, 1.5)
	mc.add_child(mcard)

	var mvb := VBoxContainer.new()
	mvb.add_theme_constant_override("separation", 10)
	mcard.add_child(mvb)

	var mhdr := HBoxContainer.new()
	mvb.add_child(mhdr)
	var mtitle := Label.new()
	mtitle.text = "ВЫБОР СОХРАНЕНИЯ ДЛЯ СЕТЕВОЙ КОМНАТЫ"
	mtitle.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	DesignTokens.apply_display(mtitle, 14, true, DesignTokens.ACCENT_AMBER)
	mhdr.add_child(mtitle)
	var mclose := Button.new()
	mclose.text = "Закрыть"
	mclose.icon = IconLibrary.get_icon("close")
	DesignTokens.style_button(mclose, "recessed", 8, 4)
	mclose.pressed.connect(func():
		_mp_save_modal.visible = false
		AudioSynth.play_click()
	)
	mhdr.add_child(mclose)

	var msc := ScrollContainer.new()
	msc.size_flags_vertical = Control.SIZE_EXPAND_FILL
	msc.horizontal_scroll_mode = ScrollContainer.SCROLL_MODE_DISABLED
	mvb.add_child(msc)
	_mp_save_modal_box = VBoxContainer.new()
	_mp_save_modal_box.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_mp_save_modal_box.add_theme_constant_override("separation", 6)
	msc.add_child(_mp_save_modal_box)

	# 2. Rename Save Modal
	_rename_modal = ColorRect.new()
	_rename_modal.z_index = 27
	_rename_modal.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	_rename_modal.color = Color(0.0, 0.0, 0.0, 0.0)
	_rename_modal.visible = false
	DesignTokens.attach_glass_blur(_rename_modal, 0.70, 2.0, Color(0, 0, 0, 0), false)
	add_child(_rename_modal)

	var rc := CenterContainer.new()
	rc.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	_rename_modal.add_child(rc)
	var rcard := PanelContainer.new()
	rcard.custom_minimum_size = Vector2(440, 195)
	rcard.add_theme_stylebox_override("panel", DesignTokens.make_flat(DesignTokens.BG_ELEVATED, DesignTokens.ACCENT_AMBER, 1, 1, 18, 16, 10))
	rc.add_child(rcard)
	var rvb := VBoxContainer.new()
	rvb.add_theme_constant_override("separation", 10)
	rcard.add_child(rvb)
	var rtitle := Label.new()
	rtitle.text = "ПЕРЕИМЕНОВАТЬ СОХРАНЕНИЕ"
	DesignTokens.apply_display(rtitle, 14, true, DesignTokens.ACCENT_AMBER)
	rvb.add_child(rtitle)
	_rename_modal_edit = LineEdit.new()
	_rename_modal_edit.placeholder_text = "Новое имя файла (кириллица или латиница)"
	_rename_modal_edit.custom_minimum_size = Vector2(0, 36)
	_rename_modal_edit.text_submitted.connect(func(_t): _confirm_rename_save())
	rvb.add_child(_rename_modal_edit)
	_rename_modal_err = Label.new()
	_rename_modal_err.visible = false
	DesignTokens.apply_ui(_rename_modal_err, 11, "medium", DesignTokens.ACCENT_RED)
	rvb.add_child(_rename_modal_err)
	var rrow := HBoxContainer.new()
	rrow.add_theme_constant_override("separation", 8)
	rvb.add_child(rrow)
	var rcan := Button.new()
	rcan.text = "Отмена"
	DesignTokens.style_button(rcan, "normal", 10, 5)
	rcan.pressed.connect(func(): _rename_modal.visible = false)
	rrow.add_child(rcan)
	var rok := Button.new()
	rok.text = "Сохранить имя"
	rok.icon = IconLibrary.get_icon("check")
	rok.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	DesignTokens.style_chamfer_cta(rok, "amber", 8.0, 10, 5)
	rok.pressed.connect(_confirm_rename_save)
	rrow.add_child(rok)

	# 3. Delete Save Confirm Modal
	_del_modal = ColorRect.new()
	_del_modal.z_index = 27
	_del_modal.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	_del_modal.color = Color(0.0, 0.0, 0.0, 0.0)
	_del_modal.visible = false
	DesignTokens.attach_glass_blur(_del_modal, 0.70, 2.0, Color(0, 0, 0, 0), false)
	add_child(_del_modal)

	var dc := CenterContainer.new()
	dc.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	_del_modal.add_child(dc)
	var dcard := PanelContainer.new()
	dcard.custom_minimum_size = Vector2(440, 175)
	dcard.add_theme_stylebox_override("panel", DesignTokens.make_flat(DesignTokens.BG_ELEVATED, DesignTokens.ACCENT_RED, 1, 1, 18, 16, 10))
	dc.add_child(dcard)
	var dvb := VBoxContainer.new()
	dvb.add_theme_constant_override("separation", 12)
	dcard.add_child(dvb)
	var dtitle := Label.new()
	dtitle.text = "УДАЛЕНИЕ СОХРАНЕНИЯ"
	DesignTokens.apply_display(dtitle, 14, true, DesignTokens.ACCENT_RED)
	dvb.add_child(dtitle)
	_del_modal_lbl = Label.new()
	_del_modal_lbl.autowrap_mode = TextServer.AUTOWRAP_WORD
	DesignTokens.apply_ui(_del_modal_lbl, 12, "regular", DesignTokens.TEXT_PRIMARY)
	dvb.add_child(_del_modal_lbl)
	var drow := HBoxContainer.new()
	drow.add_theme_constant_override("separation", 10)
	dvb.add_child(drow)
	var dcan := Button.new()
	dcan.text = "Отмена"
	dcan.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	DesignTokens.style_button(dcan, "normal", 10, 6)
	dcan.pressed.connect(func(): _del_modal.visible = false)
	drow.add_child(dcan)
	var dok := Button.new()
	dok.text = "Удалить безвозвратно"
	dok.icon = IconLibrary.get_icon("close")
	dok.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	DesignTokens.style_button(dok, "danger", 10, 6)
	dok.pressed.connect(func():
		_del_modal.visible = false
		if _del_target_path != "":
			GameBridge.delete_save_slot(_del_target_path)
			_del_target_path = ""
			_refresh_save_list()
			AudioSynth.play_click()
	)
	drow.add_child(dok)

	# 4. In-Overlay "Save As / New Slot" modal (used when СОХРАНЁННЫЕ ПАРТИИ is opened from active game)
	_save_as_dlg = SaveAsDialogScript.new()
	_save_as_dlg.z_index = 28
	_save_as_dlg.save_completed.connect(func(res: Dictionary):
		if bool(res.get("ok", false)):
			_selected_save_path = str(res.get("path", ""))
			_refresh_save_list()
			if _save_error_banner != null:
				_save_error_banner.visible = false
	)
	add_child(_save_as_dlg)


func _open_rename_modal(path: String, cur_name: String) -> void:
	_rename_target_path = path
	_rename_modal_edit.text = cur_name
	_rename_modal_err.visible = false
	_rename_modal.visible = true
	_rename_modal_edit.grab_focus()


func _confirm_rename_save() -> void:
	var res := GameBridge.rename_save_slot(_rename_target_path, _rename_modal_edit.text)
	if bool(res.get("ok", false)):
		_rename_modal.visible = false
		_selected_save_path = str(res.get("new_path", ""))
		_refresh_save_list()
		AudioSynth.play_confirm()
	else:
		_rename_modal_err.text = str(res.get("message", "Ошибка переименования."))
		_rename_modal_err.visible = true
		AudioSynth.play_diplo_reject()


func _open_mp_save_picker_modal() -> void:
	if _mp_save_modal_box == null:
		return
	for ch in _mp_save_modal_box.get_children():
		_mp_save_modal_box.remove_child(ch)
		ch.queue_free()
	var saves := GameBridge.list_all_saves(false)
	var shown := 0
	for sv in saves:
		if not (sv is Dictionary):
			continue
		var valid := bool(sv.get("valid", false))
		var full := str(sv.get("path", ""))
		var sname := str(sv.get("slot_name", ""))
		var row_pc := PanelContainer.new()
		row_pc.add_theme_stylebox_override("panel", DesignTokens.make_recessed_cell(10, 8, DesignTokens.BORDER_GRID if valid else DesignTokens.ACCENT_RED))
		_mp_save_modal_box.add_child(row_pc)
		var hb := HBoxContainer.new()
		hb.add_theme_constant_override("separation", 10)
		row_pc.add_child(hb)

		var ivb := VBoxContainer.new()
		ivb.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		ivb.add_theme_constant_override("separation", 2)
		hb.add_child(ivb)

		var tl := DesignTokens.make_ellipsis_label(sname, 13, DesignTokens.TEXT_PRIMARY, false, "semibold")
		ivb.add_child(tl)
		var sz_mb := float(int(sv.get("file_size_bytes", 0))) / (1024.0 * 1024.0)
		var ml := DesignTokens.make_ellipsis_label(
			"%s | %s | Стран: %d | %.2f МБ | %s" % [
				str(sv.get("main_country_name", "")),
				str(sv.get("game_date", "--")),
				int(sv.get("alive_countries_count", 0)),
				sz_mb,
				str(sv.get("status_ru", "")),
			], 11, DesignTokens.TEXT_SECONDARY if valid else DesignTokens.ACCENT_RED, true)
		ivb.add_child(ml)

		var pick_b := Button.new()
		pick_b.text = "Выбрать"
		pick_b.icon = IconLibrary.get_icon("check")
		pick_b.disabled = not valid
		DesignTokens.style_button(pick_b, "amber" if valid else "recessed", 10, 5)
		var cap_p := full
		pick_b.pressed.connect(func():
			_mp_save_modal.visible = false
			var res := GameBridge.host_set_lobby_save(cap_p)
			if bool(res.get("ok", false)):
				_pending_save_path = cap_p
				_selected_country_id = GameBridge.player_country_id
				_select_country(_selected_country_id)
				AudioSynth.play_confirm()
			else:
				_mp_status_lbl.text = str(res.get("message", "Ошибка загрузки сохранения."))
				_mp_status_lbl.add_theme_color_override("font_color", DesignTokens.ACCENT_RED)
				AudioSynth.play_diplo_reject()
		)
		hb.add_child(pick_b)
		shown += 1

	if shown == 0:
		var nl := Label.new()
		nl.text = "Сохранённых партий не найдено."
		DesignTokens.apply_ui(nl, 12, "regular", DesignTokens.TEXT_SECONDARY)
		_mp_save_modal_box.add_child(nl)
	_mp_save_modal.visible = true


func _update_save_selection_ui() -> void:
	for pk in _save_row_cards.keys():
		var pc: PanelContainer = _save_row_cards[pk]
		var sv: Dictionary = _save_info_by_path.get(pk, {})
		var valid := bool(sv.get("valid", false))
		var is_sel: bool = (str(pk) == _selected_save_path)
		var bg := DesignTokens.BG_AMBER_DIM if is_sel else DesignTokens.BG_RECESSED
		var brd := DesignTokens.ACCENT_AMBER if is_sel else (DesignTokens.BORDER_GRID if valid else DesignTokens.ACCENT_RED)
		pc.add_theme_stylebox_override("panel", DesignTokens.make_flat_edges(bg, brd, 3 if is_sel else 1, 1, 1, 1, 1, 12, 8))
	var sel_valid := _selected_save_path != "" and bool(_save_info_by_path.get(_selected_save_path, {}).get("valid", false))
	if _save_solo_load_btn != null:
		_save_solo_load_btn.disabled = not sel_valid
	if _save_mp_load_btn != null:
		_save_mp_load_btn.disabled = not sel_valid


func _refresh_save_list() -> void:
	if _save_box == null:
		return
	for ch in _save_box.get_children():
		_save_box.remove_child(ch)
		ch.queue_free()
	_save_row_cards.clear()
	_save_info_by_path.clear()

	var prev_sel := _selected_save_path
	_selected_save_path = ""
	var all_saves: Array = GameBridge.list_all_saves(false)
	var q := _save_search_edit.text.strip_edges().to_lower() if _save_search_edit != null else ""
	var found := 0

	for sv in all_saves:
		if not (sv is Dictionary):
			continue
		var full := str(sv.get("path", ""))
		var sname := str(sv.get("slot_name", ""))
		var stype := str(sv.get("save_type", "manual"))
		var cname := str(sv.get("main_country_name", ""))
		var valid := bool(sv.get("valid", false))
		var status_s := str(sv.get("status", "corrupt"))
		var status_ru := str(sv.get("status_ru", "Повреждено"))
		var is_custom := bool(sv.get("is_custom_map", false))

		if _save_filter_mode == "manual" and not (stype in ["manual", "quick"]):
			continue
		elif _save_filter_mode == "auto" and not (stype in ["auto", "mp_auto"]):
			continue
		elif _save_filter_mode == "mp" and not (stype in ["mp", "mp_auto"]):
			continue
		elif _save_filter_mode == "custom_map" and not (is_custom or stype == "custom_map"):
			continue

		var player_str_parts: Array[String] = []
		for pl in sv.get("players", []):
			if pl is Dictionary:
				var pn := str(pl.get("nick", "Игрок"))
				var pcn := str(pl.get("country_name", ""))
				player_str_parts.append("%s (%s)" % [pn, pcn] if pcn != "" else pn)
		var players_joined := ", ".join(player_str_parts)

		if q != "" and not (sname.to_lower().contains(q) or cname.to_lower().contains(q) or players_joined.to_lower().contains(q)):
			continue

		_save_info_by_path[full] = sv

		var pc := PanelContainer.new()
		pc.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		_save_box.add_child(pc)
		_save_row_cards[full] = pc

		var row := HBoxContainer.new()
		row.add_theme_constant_override("separation", 12)
		row.alignment = BoxContainer.ALIGNMENT_CENTER
		pc.add_child(row)

		# Country flag
		var fl := TextureRect.new()
		fl.custom_minimum_size = Vector2(46, 30)
		fl.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
		fl.texture_filter = CanvasItem.TEXTURE_FILTER_NEAREST
		var mf: Dictionary = sv.get("main_flag", {}) if sv.get("main_flag") is Dictionary else {}
		if not mf.is_empty():
			fl.texture = FlagGenerator.get_flag_texture(
				str(mf.get("layout", "h_tri")), str(mf.get("c1", "#FFFFFF")),
				str(mf.get("c2", "#0039A6")), str(mf.get("c3", "#D52B1E")),
				str(mf.get("emblem", "none")), 46, 30, str(sv.get("main_country_iso", "")),
				bool(mf.get("has_custom_flag", false))
			)
		else:
			fl.texture = IconLibrary.get_icon("save")
		row.add_child(fl)

		# Clickable metadata block
		var info_btn := Button.new()
		info_btn.flat = true
		info_btn.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		info_btn.alignment = HORIZONTAL_ALIGNMENT_LEFT
		info_btn.custom_minimum_size = Vector2(0, 56)
		var cap_full := full
		info_btn.pressed.connect(func():
			_selected_save_path = cap_full
			_update_save_selection_ui()
			AudioSynth.play_click()
		)
		row.add_child(info_btn)

		var ivb := VBoxContainer.new()
		ivb.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
		ivb.mouse_filter = Control.MOUSE_FILTER_IGNORE
		ivb.add_theme_constant_override("separation", 2)
		info_btn.add_child(ivb)

		var hdr_r := HBoxContainer.new()
		hdr_r.mouse_filter = Control.MOUSE_FILTER_IGNORE
		hdr_r.add_theme_constant_override("separation", 8)
		ivb.add_child(hdr_r)

		var nl := DesignTokens.make_ellipsis_label(sname, 14, DesignTokens.TEXT_PRIMARY, false, "semibold")
		nl.mouse_filter = Control.MOUSE_FILTER_IGNORE
		nl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		hdr_r.add_child(nl)

		var type_ru := "АВТО" if stype in ["auto", "mp_auto"] else ("СЕТЕВАЯ" if stype == "mp" else ("БЫСТРОЕ" if stype == "quick" else ("КОПИЯ" if stype == "client_copy" else ("СВОЯ КАРТА" if (is_custom or stype == "custom_map") else "ОБЫЧНОЕ"))))
		var tl := Label.new()
		tl.text = "[%s]" % type_ru
		tl.mouse_filter = Control.MOUSE_FILTER_IGNORE
		DesignTokens.apply_mono(tl, 10, true, DesignTokens.ACCENT_BLUE if stype in ["mp", "mp_auto"] else DesignTokens.TEXT_SECONDARY)
		hdr_r.add_child(tl)

		var st_col := DesignTokens.ACCENT_GREEN if status_s == "ready" else (DesignTokens.ACCENT_AMBER if status_s == "legacy" else DesignTokens.ACCENT_RED)
		var sl := Label.new()
		sl.text = status_ru
		sl.mouse_filter = Control.MOUSE_FILTER_IGNORE
		DesignTokens.apply_mono(sl, 10, true, st_col)
		hdr_r.add_child(sl)

		var sz_mb := float(int(sv.get("file_size_bytes", 0))) / (1024.0 * 1024.0)
		var sub1 := DesignTokens.make_ellipsis_label(
			"Дата: %s  |  Сохранено: %s  |  %.2f МБ  |  Страна: %s  |  Живых: %d  |  Войн: %d  |  Seed: %d" % [
				str(sv.get("game_date", "--")),
				str(sv.get("saved_at_str", "--")),
				sz_mb,
				cname,
				int(sv.get("alive_countries_count", 0)),
				int(sv.get("wars_count", 0)),
				int(sv.get("world_seed", 0)),
			], 11, DesignTokens.TEXT_SECONDARY, true)
		sub1.mouse_filter = Control.MOUSE_FILTER_IGNORE
		ivb.add_child(sub1)

		if not valid:
			var err_l := DesignTokens.make_ellipsis_label("Ошибка: %s" % str(sv.get("error_ru", "Файл повреждён.")), 11, DesignTokens.ACCENT_RED)
			err_l.mouse_filter = Control.MOUSE_FILTER_IGNORE
			ivb.add_child(err_l)
		elif players_joined != "":
			var pl_l := DesignTokens.make_ellipsis_label("Игроки: %s" % players_joined, 11, DesignTokens.ACCENT_AMBER)
			pl_l.mouse_filter = Control.MOUSE_FILTER_IGNORE
			ivb.add_child(pl_l)

		# Action buttons (Rename / Duplicate / Delete)
		var acts := HBoxContainer.new()
		acts.add_theme_constant_override("separation", 5)
		row.add_child(acts)

		if not bool(sv.get("is_builtin", false)):
			var ren_b := Button.new()
			ren_b.icon = IconLibrary.get_icon("edit")
			ren_b.tooltip_text = "Переименовать"
			ren_b.custom_minimum_size = Vector2(34, 34)
			DesignTokens.style_button(ren_b, "recessed", 4, 4)
			var cap_nm := sname
			ren_b.pressed.connect(func():
				AudioSynth.play_click()
				_open_rename_modal(cap_full, cap_nm)
			)
			acts.add_child(ren_b)

		var dup_b := Button.new()
		dup_b.icon = IconLibrary.get_icon("copy")
		dup_b.tooltip_text = "Дублировать"
		dup_b.custom_minimum_size = Vector2(34, 34)
		DesignTokens.style_button(dup_b, "recessed", 4, 4)
		dup_b.pressed.connect(func():
			GameBridge.duplicate_save_slot(cap_full)
			AudioSynth.play_confirm()
			_refresh_save_list()
		)
		acts.add_child(dup_b)

		if not bool(sv.get("is_builtin", false)):
			var del_b := Button.new()
			del_b.icon = IconLibrary.get_icon("close")
			del_b.tooltip_text = "Удалить"
			del_b.custom_minimum_size = Vector2(34, 34)
			DesignTokens.style_button(del_b, "danger", 4, 4)
			var cap_nm2 := sname
			del_b.pressed.connect(func():
				_del_target_path = cap_full
				_del_modal_lbl.text = "Удалить сохранение «%s»? Файл и его метаданные будут удалены с диска." % cap_nm2
				_del_modal.visible = true
				AudioSynth.play_click()
			)
			acts.add_child(del_b)

		if prev_sel != "" and full == prev_sel:
			_selected_save_path = full
		elif _selected_save_path == "" and valid:
			_selected_save_path = full
		found += 1

	if found == 0:
		var nl := Label.new()
		nl.text = "Сохранённых партий по выбранному фильтру пока нет."
		nl.add_theme_font_size_override("font_size", 13)
		nl.add_theme_color_override("font_color", DesignTokens.TEXT_SECONDARY)
		_save_box.add_child(nl)
	_update_save_selection_ui()


func get_lobby_name() -> String:
	return _lobby_name_edit.text.strip_edges() if _lobby_name_edit != null else "Партия Pixel-War"


# =========================================================================
# SANDBOX+ CONFIGURATOR MODAL (DIGITAL HQ GRAPHITE + AMBER)
# =========================================================================
func _sync_sandbox_to_lobby() -> void:
	if _mp_lobby_active and _pending_mp_mode == "host_lobby":
		GameBridge.host_broadcast_roster()


func _refresh_sandbox_mode_ui() -> void:
	if _mode_std_btn == null or _mode_sbx_btn == null:
		return
	var is_client_locked := (_mp_lobby_active and _pending_mp_mode == "client_lobby")
	var is_save_locked := (_pending_save_path != "" or not _active_save_source_meta.is_empty())
	var sbx_on := bool(GameBridge.sandbox_config.get("enabled", false))
	var edit_locked := is_client_locked or is_save_locked
	_mode_std_btn.disabled = edit_locked
	_mode_sbx_btn.disabled = edit_locked
	DesignTokens.style_button(_mode_std_btn, "recessed" if sbx_on else "steel", 6, 3)
	DesignTokens.style_button(_mode_sbx_btn, "amber" if sbx_on else "recessed", 6, 3)
	if _sbx_cfg_btn != null:
		_sbx_cfg_btn.visible = sbx_on
		_sbx_cfg_btn.text = "Просмотр" if is_client_locked else "Настроить"
		_sbx_cfg_btn.disabled = false
	if _sbx_summary_lbl != null:
		if sbx_on:
			var cfg := GameBridge.sandbox_config
			var perm_ru := "Все игроки" if int(cfg.get("mp_permission", 0)) == 1 else "Только хост"
			var tags: Array[String] = ["Права: %s" % perm_ru]
			if bool(cfg.get("infinite_treasury", false)): tags.append("Казна ∞")
			if float(cfg.get("start_economy_mult", 1.0)) > 1.01: tags.append("Экон. x%d" % int(round(float(cfg.get("start_economy_mult", 1.0)))))
			if bool(cfg.get("instant_build", false)): tags.append("Мгн. стройка")
			if bool(cfg.get("instant_train", false)): tags.append("Мгн. найм")
			if bool(cfg.get("infinite_nukes", false)): tags.append("ЯО ∞")
			if bool(cfg.get("passive_ai", false)): tags.append("Пассив. ИИ")
			_sbx_summary_lbl.text = "ПЕСОЧНИЦА: " + " | ".join(tags)
			_sbx_summary_lbl.visible = true
		else:
			_sbx_summary_lbl.visible = false


func _build_sandbox_settings_modal() -> void:
	_sandbox_modal = ColorRect.new()
	_sandbox_modal.name = "SandboxSettingsModal"
	_sandbox_modal.z_index = 28
	_sandbox_modal.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	_sandbox_modal.color = Color(0.0, 0.0, 0.0, 0.0)
	_sandbox_modal.visible = false
	DesignTokens.attach_glass_blur(_sandbox_modal, 0.72, 2.0, Color(0, 0, 0, 0), false)
	add_child(_sandbox_modal)

	var center := CenterContainer.new()
	center.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	_sandbox_modal.add_child(center)

	var card := PanelContainer.new()
	card.custom_minimum_size = Vector2(880, 560)
	card.add_theme_stylebox_override("panel", DesignTokens.make_flat(Color("#0E1117"), Color("#F59E0B"), 1, 1, 18, 14, 12))
	DesignTokens.attach_corner_ticks(card, Color("#F59E0B"), 10.0, 1.5)
	center.add_child(card)

	var root_vb := VBoxContainer.new()
	root_vb.add_theme_constant_override("separation", 10)
	card.add_child(root_vb)

	# Header
	var hdr := HBoxContainer.new()
	hdr.add_theme_constant_override("separation", 10)
	root_vb.add_child(hdr)
	var ic := TextureRect.new()
	ic.texture = IconLibrary.get_icon("settings")
	ic.custom_minimum_size = Vector2(18, 18)
	ic.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
	ic.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
	ic.modulate = Color("#F59E0B")
	hdr.add_child(ic)
	var title := Label.new()
	title.text = "НАСТРОЙКА РЕЖИМА «ПЕСОЧНИЦА (SANDBOX+)»"
	title.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	DesignTokens.apply_display(title, 15, true, Color("#F59E0B"))
	hdr.add_child(title)
	var close_x := Button.new()
	close_x.icon = IconLibrary.get_icon("close")
	close_x.custom_minimum_size = Vector2(28, 28)
	DesignTokens.style_button(close_x, "ghost", 3, 2)
	close_x.pressed.connect(func():
		_sandbox_modal.visible = false
		AudioSynth.play_click()
	)
	hdr.add_child(close_x)

	# Presets Row
	var prow := HBoxContainer.new()
	prow.add_theme_constant_override("separation", 6)
	root_vb.add_child(prow)
	var plbl := Label.new()
	plbl.text = "Пресеты:"
	DesignTokens.apply_ui(plbl, 11, "medium", DesignTokens.TEXT_SECONDARY)
	prow.add_child(plbl)
	var presets := [
		["balance_test", "Тест баланса", "steel"],
		["total_chaos", "Полный хаос", "danger"],
		["builder", "Строитель", "sage"],
		["reset", "Сброс", "recessed"],
	]
	var preset_btns: Array[Button] = []
	for pdef in presets:
		var pb := Button.new()
		pb.text = str(pdef[1])
		pb.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		pb.custom_minimum_size = Vector2(0, 28)
		DesignTokens.style_button(pb, str(pdef[2]), 8, 3)
		DesignTokens.apply_ui(pb, 11, "semibold", DesignTokens.TEXT_PRIMARY)
		var pkey := str(pdef[0])
		pb.pressed.connect(func():
			GameBridge.sandbox_config = GameBridge.sandbox_preset(pkey)
			_load_sandbox_widgets_from_config()
			_refresh_sandbox_mode_ui()
			_sync_sandbox_to_lobby()
			AudioSynth.play_click()
		)
		prow.add_child(pb)
		preset_btns.append(pb)
	_sbx_widgets["_preset_btns"] = preset_btns

	# Scrollable 2-column body (fits 1280x720..4K cleanly!)
	var sc := ScrollContainer.new()
	sc.size_flags_vertical = Control.SIZE_EXPAND_FILL
	sc.horizontal_scroll_mode = ScrollContainer.SCROLL_MODE_DISABLED
	root_vb.add_child(sc)

	var cols := HBoxContainer.new()
	cols.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	cols.add_theme_constant_override("separation", 12)
	sc.add_child(cols)

	var col_l := VBoxContainer.new()
	col_l.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	col_l.add_theme_constant_override("separation", 8)
	cols.add_child(col_l)

	var col_r := VBoxContainer.new()
	col_r.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	col_r.add_theme_constant_override("separation", 8)
	cols.add_child(col_r)

	# Helper to create recessed section card
	var make_sec := func(parent: Control, hdr_txt: String) -> VBoxContainer:
		var pc := PanelContainer.new()
		pc.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		pc.add_theme_stylebox_override("panel", DesignTokens.make_recessed_cell(10, 8, DesignTokens.BORDER_GRID))
		parent.add_child(pc)
		var vb := VBoxContainer.new()
		vb.add_theme_constant_override("separation", 5)
		pc.add_child(vb)
		var hl := Label.new()
		hl.text = hdr_txt
		DesignTokens.apply_display(hl, 11, true, Color("#F59E0B"))
		vb.add_child(hl)
		return vb

	var add_cb := func(parent: Control, key: String, label_txt: String) -> CheckBox:
		var cb := CheckBox.new()
		cb.text = label_txt
		DesignTokens.apply_ui(cb, 11, "regular", DesignTokens.TEXT_PRIMARY)
		parent.add_child(cb)
		_sbx_widgets[key] = cb
		return cb

	# Group 1: Multiplayer permissions
	var g_mp: VBoxContainer = make_sec.call(col_l, "ПРАВА В МУЛЬТИПЛЕЕРЕ")
	var mp_row := HBoxContainer.new()
	mp_row.add_theme_constant_override("separation", 8)
	g_mp.add_child(mp_row)
	var mp_l := Label.new(); mp_l.text = "Доступ к инструментам:"; DesignTokens.apply_ui(mp_l, 11, "medium", DesignTokens.TEXT_SECONDARY)
	mp_row.add_child(mp_l)
	var mp_opt := OptionButton.new()
	mp_opt.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	mp_opt.add_item("Только хост")
	mp_opt.add_item("Все игроки")
	mp_row.add_child(mp_opt)
	_sbx_widgets["mp_permission"] = mp_opt
	add_cb.call(g_mp, "forbid_tools_in_combat", "Запретить инструменты во время боя")

	# Group 2: Economy
	var g_eco: VBoxContainer = make_sec.call(col_l, "ЭКОНОМИКА И РЕСУРСЫ")
	add_cb.call(g_eco, "infinite_treasury", "Бесконечная казна (неснижаемый резерв)")
	var em_row := HBoxContainer.new()
	em_row.add_theme_constant_override("separation", 8)
	g_eco.add_child(em_row)
	var em_l := Label.new(); em_l.text = "Стартовый множитель казны/ВВП:"; em_l.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	DesignTokens.apply_ui(em_l, 11, "regular", DesignTokens.TEXT_PRIMARY)
	var em_spin := SpinBox.new(); em_spin.min_value = 1; em_spin.max_value = 100; em_spin.step = 1; em_spin.suffix = "x"; em_spin.custom_minimum_size = Vector2(88, 26)
	em_row.add_child(em_l); em_row.add_child(em_spin)
	_sbx_widgets["start_economy_mult"] = em_spin
	add_cb.call(g_eco, "infinite_resources", "Бесконечные ресурсы, топливо и еда")
	add_cb.call(g_eco, "disable_famine", "Отключить голод и дефициты продовольствия")
	add_cb.call(g_eco, "disable_inflation_defaults", "Отключить инфляцию и суверенные дефолты")

	# Group 3: Army & Construction
	var g_mil: VBoxContainer = make_sec.call(col_l, "АРМИЯ, СТРОЙКА И НАУКА")
	add_cb.call(g_mil, "instant_build", "Мгновенное строительство (1 тик)")
	add_cb.call(g_mil, "instant_train", "Мгновенный найм и выпуск юнитов")
	add_cb.call(g_mil, "unlimited_supply_cap", "Безлимитное снабжение (без штрафа перелимита)")
	add_cb.call(g_mil, "infinite_manpower", "Бесконечные рекруты (людской резерв)")
	add_cb.call(g_mil, "free_army_upkeep", "Бесплатное содержание армии")
	var rs_row := HBoxContainer.new()
	rs_row.add_theme_constant_override("separation", 8)
	g_mil.add_child(rs_row)
	var rs_l := Label.new(); rs_l.text = "Скорость исследований:"; rs_l.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	DesignTokens.apply_ui(rs_l, 11, "regular", DesignTokens.TEXT_PRIMARY)
	var rs_spin := SpinBox.new(); rs_spin.min_value = 1; rs_spin.max_value = 20; rs_spin.step = 1; rs_spin.suffix = "x"; rs_spin.custom_minimum_size = Vector2(88, 26)
	rs_row.add_child(rs_l); rs_row.add_child(rs_spin)
	_sbx_widgets["research_speed_mult"] = rs_spin
	add_cb.call(g_mil, "unlock_all_techs", "Все технологии открыты со старта")

	# Group 4: Nuclear Weapons
	var g_nuk: VBoxContainer = make_sec.call(col_r, "ЯДЕРНОЕ ОРУЖИЕ")
	add_cb.call(g_nuk, "infinite_nukes", "Бесконечные тактические и стратегические боеголовки")
	add_cb.call(g_nuk, "bypass_nuke_reqs", "Пуск без требований технологий и ядерных шахт")
	add_cb.call(g_nuk, "disable_abm_intercept", "Отключить перехват ПВО / ПРО")
	var fl_row := HBoxContainer.new()
	fl_row.add_theme_constant_override("separation", 8)
	g_nuk.add_child(fl_row)
	var fl_l := Label.new(); fl_l.text = "Радиационное заражение:"; DesignTokens.apply_ui(fl_l, 11, "medium", DesignTokens.TEXT_SECONDARY)
	fl_row.add_child(fl_l)
	var fl_opt := OptionButton.new()
	fl_opt.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	fl_opt.add_item("Обычное")
	fl_opt.add_item("Быстрый распад (5x)")
	fl_opt.add_item("Отключено")
	fl_row.add_child(fl_opt)
	_sbx_widgets["fallout_mode"] = fl_opt

	# Group 5: AI & Diplomacy
	var g_dip: VBoxContainer = make_sec.call(col_r, "ИИ И ДИПЛОМАТИЯ")
	add_cb.call(g_dip, "passive_ai", "Пассивный ИИ (не объявляет войны без провокации)")
	add_cb.call(g_dip, "disable_infamy_sanctions", "Отключить мировую агрессию и санкции ООН")
	add_cb.call(g_dip, "disable_diplo_cooldowns", "Убрать кулдауны и перемирия")
	add_cb.call(g_dip, "allow_country_switch", "Разрешить смену управляемой страны на лету")

	# Security note
	var note_pc := PanelContainer.new()
	note_pc.add_theme_stylebox_override("panel", DesignTokens.make_flat_edges(DesignTokens.BG_AMBER_DIM, Color("#F59E0B"), 3, 1, 1, 1, 1, 10, 7))
	col_r.add_child(note_pc)
	var note_l := Label.new()
	note_l.autowrap_mode = TextServer.AUTOWRAP_WORD
	note_l.text = "В обычном режиме «Песочница» жёстко заблокирована и не может быть включена во время партии. В сетевой игре все команды Песочницы исполняются на хосте с полной синхронизацией состояния."
	DesignTokens.apply_ui(note_l, 11, "regular", DesignTokens.TEXT_PRIMARY)
	note_pc.add_child(note_l)

	# Footer buttons
	var frow := HBoxContainer.new()
	frow.add_theme_constant_override("separation", 10)
	frow.alignment = BoxContainer.ALIGNMENT_END
	root_vb.add_child(frow)
	var can_b := Button.new()
	can_b.text = "Закрыть"
	can_b.custom_minimum_size = Vector2(120, 36)
	DesignTokens.style_button(can_b, "normal", 10, 5)
	can_b.pressed.connect(func():
		_sandbox_modal.visible = false
		AudioSynth.play_click()
	)
	frow.add_child(can_b)
	var save_b := Button.new()
	save_b.text = "ПРИМЕНИТЬ НАСТРОЙКИ"
	save_b.icon = IconLibrary.get_icon("check")
	save_b.custom_minimum_size = Vector2(210, 36)
	DesignTokens.style_chamfer_cta(save_b, "amber", 8.0, 12, 5)
	save_b.pressed.connect(func():
		_save_sandbox_widgets_to_config()
		_refresh_sandbox_mode_ui()
		_sync_sandbox_to_lobby()
		_sandbox_modal.visible = false
		AudioSynth.play_confirm()
	)
	frow.add_child(save_b)
	_sbx_widgets["_save_btn"] = save_b


func open_sandbox_modal() -> void:
	if _sandbox_modal == null:
		return
	_load_sandbox_widgets_from_config()
	var read_only := (_mp_lobby_active and _pending_mp_mode == "client_lobby")
	for k in _sbx_widgets.keys():
		var w = _sbx_widgets[k]
		if k == "_preset_btns":
			for pb: Button in w:
				pb.disabled = read_only
		elif k == "_save_btn":
			(w as Button).visible = not read_only
		elif w is BaseButton:
			(w as BaseButton).disabled = read_only
		elif w is SpinBox:
			(w as SpinBox).editable = not read_only
	_sandbox_modal.visible = true


func _load_sandbox_widgets_from_config() -> void:
	var cfg := GameBridge.sandbox_config
	for k in _sbx_widgets.keys():
		if str(k).begins_with("_"):
			continue
		var w = _sbx_widgets[k]
		if w is CheckBox:
			(w as CheckBox).button_pressed = bool(cfg.get(k, false))
		elif w is OptionButton:
			(w as OptionButton).selected = clampi(int(cfg.get(k, 0)), 0, (w as OptionButton).item_count - 1)
		elif w is SpinBox:
			(w as SpinBox).value = float(cfg.get(k, 1.0))


func _save_sandbox_widgets_to_config() -> void:
	var cfg := GameBridge.sandbox_config.duplicate(true)
	cfg["enabled"] = true
	for k in _sbx_widgets.keys():
		if str(k).begins_with("_"):
			continue
		var w = _sbx_widgets[k]
		if w is CheckBox:
			cfg[k] = (w as CheckBox).button_pressed
		elif w is OptionButton:
			cfg[k] = (w as OptionButton).selected
		elif w is SpinBox:
			cfg[k] = float((w as SpinBox).value)
	GameBridge.sandbox_config = cfg
