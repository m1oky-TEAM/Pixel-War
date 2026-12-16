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

# Right Showcase Card widgets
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
var _mp_roster_box: VBoxContainer
var _mp_coop_req_btn: Button
var _mp_ready_btn: Button
var _mp_is_ready: bool = false
var _mp_lobby_active: bool = false
var _mp_connect_timer: float = 0.0
var _inspected_country_id: int = 1

# Save screen widgets
var _save_box: VBoxContainer
var _selected_save_path: String = ""
var _save_row_btns: Dictionary = {}

var _poll_timer: float = 0.0
var _probe_timer: float = 0.0


func _ready() -> void:
	set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	_load_preview_assets()
	_build_all_screens()
	_show_screen("start")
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
			_meta_countries = parsed.get("countries", [])
			for r in parsed.get("regions", []):
				var cid := int(r.get("country_id", 0))
				_pop_by_cid[cid] = int(_pop_by_cid.get(cid, 0)) + int(r.get("population", 0))
			for c in _meta_countries:
				_country_meta_by_id[int(c.get("id", 0))] = c

	var prev_path := "res://data/world_map/preview_political.png"
	if FileAccess.file_exists(prev_path):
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


func _make_style(bg: Color, border: Color, radius: int = 12, pad_x: float = 14.0, pad_y: float = 10.0) -> StyleBoxFlat:
	var sb := StyleBoxFlat.new()
	sb.bg_color = bg
	sb.border_color = border
	sb.set_border_width_all(1)
	sb.set_corner_radius_all(radius)
	sb.content_margin_left = pad_x
	sb.content_margin_right = pad_x
	sb.content_margin_top = pad_y
	sb.content_margin_bottom = pad_y
	return sb


func _style_btn(btn: Button, bg: Color, hover_bg: Color, border: Color, radius: int = 10) -> void:
	btn.add_theme_stylebox_override("normal", _make_style(bg, border, radius, 14.0, 9.0))
	btn.add_theme_stylebox_override("hover", _make_style(hover_bg, border.lightened(0.22), radius, 14.0, 9.0))
	btn.add_theme_stylebox_override("pressed", _make_style(bg.darkened(0.18), border, radius, 14.0, 9.0))


func _make_stat_pill(parent: Control, title_txt: String, icon_name: String) -> Label:
	var pc := PanelContainer.new()
	pc.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	pc.add_theme_stylebox_override("panel", _make_style(Color(0.068, 0.092, 0.135, 0.94), Color(0.18, 0.25, 0.36, 1.0), 8, 10.0, 7.0))
	parent.add_child(pc)

	var vb := VBoxContainer.new()
	vb.add_theme_constant_override("separation", 2)
	pc.add_child(vb)

	var top := HBoxContainer.new()
	top.add_theme_constant_override("separation", 5)
	vb.add_child(top)
	var ic := TextureRect.new()
	ic.texture = IconLibrary.get_icon(icon_name)
	ic.custom_minimum_size = Vector2(14, 14)
	ic.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
	ic.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
	top.add_child(ic)

	var tl := Label.new()
	tl.text = title_txt
	tl.add_theme_font_size_override("font_size", 11)
	tl.add_theme_color_override("font_color", Color(0.56, 0.66, 0.80))
	top.add_child(tl)

	var vl := Label.new()
	vl.add_theme_font_override("font", IconLibrary.get_mono_font(true))
	vl.add_theme_font_size_override("font_size", 12)
	vl.add_theme_color_override("font_color", Color(0.95, 0.98, 1.0))
	vl.text_overrun_behavior = TextServer.OVERRUN_TRIM_ELLIPSIS
	vb.add_child(vl)
	return vl


func _build_all_screens() -> void:
	# Styled global backdrop: dark political world map with atmospheric glass vignette
	var bg_base := ColorRect.new()
	bg_base.color = Color(0.025, 0.036, 0.056, 1.0)
	bg_base.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	add_child(bg_base)

	if _preview_tex != null:
		var bg_map := TextureRect.new()
		bg_map.texture = _preview_tex
		bg_map.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
		bg_map.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
		bg_map.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_COVERED
		bg_map.texture_filter = CanvasItem.TEXTURE_FILTER_NEAREST
		bg_map.modulate = Color(0.45, 0.52, 0.64, 0.42)
		add_child(bg_map)

	var scrim := ColorRect.new()
	scrim.color = Color(0.028, 0.040, 0.064, 0.62)
	scrim.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	add_child(scrim)

	_build_start_screen()
	_build_country_select_screen()
	_build_multiplayer_screen()
	_build_saves_screen()
	_build_settings_screen()


# =========================================================================
# SCREEN 1: GRAND STRATEGY START SCREEN
# =========================================================================
func _build_start_screen() -> void:
	_screen_start = Control.new()
	_screen_start.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	add_child(_screen_start)

	var left_rail := PanelContainer.new()
	left_rail.set_anchors_and_offsets_preset(Control.PRESET_LEFT_WIDE)
	left_rail.offset_left = 48
	left_rail.offset_top = 48
	left_rail.offset_right = 468
	left_rail.offset_bottom = -48
	left_rail.add_theme_stylebox_override("panel", _make_style(Color(0.050, 0.068, 0.102, 0.90), Color(0.20, 0.28, 0.40, 0.95), 16, 28.0, 28.0))
	_screen_start.add_child(left_rail)

	var vb := VBoxContainer.new()
	vb.add_theme_constant_override("separation", 14)
	left_rail.add_child(vb)

	var brand_row := HBoxContainer.new()
	brand_row.add_theme_constant_override("separation", 12)
	vb.add_child(brand_row)

	var g_ic := TextureRect.new()
	g_ic.texture = IconLibrary.get_icon("globe")
	g_ic.custom_minimum_size = Vector2(44, 44)
	g_ic.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
	g_ic.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
	brand_row.add_child(g_ic)

	var tbox := VBoxContainer.new()
	tbox.add_theme_constant_override("separation", 2)
	brand_row.add_child(tbox)

	var title := Label.new()
	title.text = "PIXEL-WAR"
	title.add_theme_font_override("font", IconLibrary.get_mono_font(true))
	title.add_theme_font_size_override("font_size", 32)
	title.add_theme_color_override("font_color", Color(0.97, 0.98, 1.0))
	tbox.add_child(title)

	var sub := Label.new()
	sub.text = "Глобальная стратегия в реальном времени"
	sub.add_theme_font_size_override("font_size", 13)
	sub.add_theme_color_override("font_color", Color(0.58, 0.72, 0.88))
	tbox.add_child(sub)

	vb.add_child(HSeparator.new())

	var spacer_top := Control.new()
	spacer_top.custom_minimum_size = Vector2(0, 6)
	vb.add_child(spacer_top)

	var menu_items := [
		["Одиночная игра", "play", true, "solo"],
		["Сетевая игра (Radmin VPN)", "network", false, "mp"],
		["Загрузить сохранение", "load", false, "saves"],
		["Редактор своей страны и карты", "edit", false, "editor"],
		["Настройки", "layers", false, "settings"],
		["Выход", "close", false, "quit"],
	]

	for item in menu_items:
		var btn := Button.new()
		btn.text = "  " + str(item[0])
		btn.icon = IconLibrary.get_icon(str(item[1]))
		btn.alignment = HORIZONTAL_ALIGNMENT_LEFT
		btn.custom_minimum_size = Vector2(0, 50)
		btn.add_theme_font_size_override("font_size", 15)
		if bool(item[2]):
			_style_btn(btn, Color(0.08, 0.34, 0.22, 0.96), Color(0.11, 0.45, 0.29, 1.0), Color(0.24, 0.80, 0.50, 1.0), 12)
		else:
			_style_btn(btn, Color(0.085, 0.115, 0.168, 0.92), Color(0.125, 0.172, 0.250, 1.0), Color(0.20, 0.28, 0.40, 1.0), 12)
		var act_key: String = str(item[3])
		btn.pressed.connect(func():
			AudioSynth.play_click()
			_on_start_menu_action(act_key)
		)
		vb.add_child(btn)

	var sp_bot := Control.new()
	sp_bot.size_flags_vertical = Control.SIZE_EXPAND_FILL
	vb.add_child(sp_bot)

	var foot := Label.new()
	foot.text = "Современный мир  |  %d государств" % _meta_countries.size()
	foot.add_theme_font_size_override("font_size", 12)
	foot.add_theme_color_override("font_color", Color(0.50, 0.62, 0.76))
	vb.add_child(foot)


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
	hdr_card.add_theme_stylebox_override("panel", _make_style(Color(0.055, 0.075, 0.112, 0.94), Color(0.18, 0.25, 0.36, 1.0), 12, 14.0, 8.0))
	root.add_child(hdr_card)
	var hdr := HBoxContainer.new()
	hdr.add_theme_constant_override("separation", 12)
	hdr_card.add_child(hdr)

	var back_btn := Button.new()
	back_btn.text = "Назад"
	back_btn.icon = IconLibrary.get_icon("back")
	back_btn.pressed.connect(func():
		AudioSynth.play_click()
		if _mp_lobby_active:
			_leave_mp_lobby()
			_show_screen("mp")
		else:
			_show_screen("mp" if (_pending_mp_mode == "host" or _pending_mp_mode == "client") else ("saves" if _pending_save_path != "" else "start"))
	)
	hdr.add_child(back_btn)

	_select_title_lbl = Label.new()
	_select_title_lbl.text = "ВЫБОР ГОСУДАРСТВА"
	_select_title_lbl.add_theme_font_override("font", IconLibrary.get_mono_font(true))
	_select_title_lbl.add_theme_font_size_override("font_size", 16)
	_select_title_lbl.add_theme_color_override("font_color", Color(0.95, 0.98, 1.0))
	_select_title_lbl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	hdr.add_child(_select_title_lbl)

	_select_count_lbl = Label.new()
	_select_count_lbl.add_theme_font_size_override("font_size", 12)
	_select_count_lbl.add_theme_color_override("font_color", Color(0.56, 0.72, 0.88))
	hdr.add_child(_select_count_lbl)

	# 3-Column Body: [Left Full-Height Country List] [Center Clickable World Map] [Right Country Card]
	var body := HBoxContainer.new()
	body.size_flags_vertical = Control.SIZE_EXPAND_FILL
	body.add_theme_constant_override("separation", 12)
	root.add_child(body)

	# --- LEFT COLUMN: FULL-HEIGHT LIST OF ALL 235+ COUNTRIES ---
	var left_card := PanelContainer.new()
	left_card.custom_minimum_size = Vector2(376, 0)
	left_card.size_flags_vertical = Control.SIZE_EXPAND_FILL
	left_card.add_theme_stylebox_override("panel", _make_style(Color(0.055, 0.074, 0.110, 0.94), Color(0.18, 0.25, 0.36, 1.0), 12, 12.0, 10.0))
	body.add_child(left_card)

	var left_vb := VBoxContainer.new()
	left_vb.add_theme_constant_override("separation", 8)
	left_card.add_child(left_vb)

	# Search field
	var s_row := HBoxContainer.new()
	s_row.add_theme_constant_override("separation", 6)
	left_vb.add_child(s_row)
	var sic := TextureRect.new()
	sic.texture = IconLibrary.get_icon("search")
	sic.custom_minimum_size = Vector2(18, 18)
	sic.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
	sic.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
	s_row.add_child(sic)
	_search_edit = LineEdit.new()
	_search_edit.placeholder_text = "Поиск страны или столицы (например, Ватикан)..."
	_search_edit.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_search_edit.clear_button_enabled = true
	_search_edit.text_changed.connect(func(_t): _apply_country_filters())
	s_row.add_child(_search_edit)

	# 2 compact rows of quick filters (Все, Крупные державы, Европа, Азия, Америка, Африка, ОДКБ, НАТО)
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
		fb.add_theme_font_size_override("font_size", 11)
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

	# Smooth vertical ScrollContainer with ZERO horizontal scroll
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
	center_card.add_theme_stylebox_override("panel", _make_style(Color(0.042, 0.060, 0.092, 0.94), Color(0.18, 0.25, 0.36, 1.0), 12, 10.0, 10.0))
	body.add_child(center_card)

	var center_vb := VBoxContainer.new()
	center_vb.add_theme_constant_override("separation", 6)
	center_card.add_child(center_vb)

	var map_hdr := HBoxContainer.new()
	center_vb.add_child(map_hdr)
	var map_tip := Label.new()
	map_tip.text = "Нажмите на любую страну на карте мира для выбора"
	map_tip.add_theme_font_size_override("font_size", 12)
	map_tip.add_theme_color_override("font_color", Color(0.62, 0.74, 0.88))
	map_tip.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	map_hdr.add_child(map_tip)

	_map_hover_lbl = Label.new()
	_map_hover_lbl.add_theme_font_override("font", IconLibrary.get_mono_font(true))
	_map_hover_lbl.add_theme_font_size_override("font_size", 12)
	_map_hover_lbl.add_theme_color_override("font_color", Color(0.96, 0.86, 0.42))
	map_hdr.add_child(_map_hover_lbl)

	_map_canvas = Control.new()
	_map_canvas.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_map_canvas.size_flags_vertical = Control.SIZE_EXPAND_FILL
	_map_canvas.clip_contents = true
	_map_canvas.mouse_default_cursor_shape = Control.CURSOR_POINTING_HAND
	_map_canvas.draw.connect(_draw_preview_map)
	_map_canvas.gui_input.connect(_on_preview_map_input)
	center_vb.add_child(_map_canvas)

	# --- RIGHT COLUMN: SELECTED COUNTRY CARD + DIFFICULTY + START ---
	var right_card := PanelContainer.new()
	right_card.custom_minimum_size = Vector2(360, 0)
	right_card.size_flags_vertical = Control.SIZE_EXPAND_FILL
	right_card.add_theme_stylebox_override("panel", _make_style(Color(0.055, 0.074, 0.110, 0.95), Color(0.20, 0.28, 0.42, 1.0), 12, 16.0, 14.0))
	body.add_child(right_card)

	var rvb := VBoxContainer.new()
	rvb.add_theme_constant_override("separation", 10)
	right_card.add_child(rvb)

	var flag_row := HBoxContainer.new()
	flag_row.add_theme_constant_override("separation", 12)
	flag_row.alignment = BoxContainer.ALIGNMENT_CENTER
	rvb.add_child(flag_row)

	_show_flag_rect = TextureRect.new()
	_show_flag_rect.custom_minimum_size = Vector2(150, 98)
	_show_flag_rect.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
	_show_flag_rect.texture_filter = CanvasItem.TEXTURE_FILTER_NEAREST
	flag_row.add_child(_show_flag_rect)

	_show_emblem_rect = TextureRect.new()
	_show_emblem_rect.custom_minimum_size = Vector2(64, 64)
	_show_emblem_rect.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
	_show_emblem_rect.texture_filter = CanvasItem.TEXTURE_FILTER_NEAREST
	flag_row.add_child(_show_emblem_rect)

	_show_name_lbl = Label.new()
	_show_name_lbl.horizontal_alignment = HORIZONTAL_ALIGNMENT_CENTER
	_show_name_lbl.add_theme_font_size_override("font_size", 22)
	_show_name_lbl.add_theme_color_override("font_color", Color(1.0, 1.0, 1.0))
	rvb.add_child(_show_name_lbl)

	_show_sub_lbl = Label.new()
	_show_sub_lbl.horizontal_alignment = HORIZONTAL_ALIGNMENT_CENTER
	_show_sub_lbl.add_theme_font_size_override("font_size", 12)
	_show_sub_lbl.add_theme_color_override("font_color", Color(0.58, 0.72, 0.88))
	rvb.add_child(_show_sub_lbl)

	_show_desc_lbl = Label.new()
	_show_desc_lbl.autowrap_mode = TextServer.AUTOWRAP_WORD
	_show_desc_lbl.add_theme_font_size_override("font_size", 12)
	_show_desc_lbl.add_theme_color_override("font_color", Color(0.78, 0.84, 0.92))
	rvb.add_child(_show_desc_lbl)

	var pgrid := GridContainer.new()
	pgrid.columns = 2
	pgrid.add_theme_constant_override("h_separation", 8)
	pgrid.add_theme_constant_override("v_separation", 8)
	rvb.add_child(pgrid)

	_pill_capital = _make_stat_pill(pgrid, "Столица", "star")
	_pill_gov = _make_stat_pill(pgrid, "Форма правления", "crown")
	_pill_pop = _make_stat_pill(pgrid, "Точное население", "users")
	_pill_gdp = _make_stat_pill(pgrid, "ВВП", "coins")
	_pill_army = _make_stat_pill(pgrid, "Стартовая армия", "military")
	_pill_bloc = _make_stat_pill(pgrid, "Военный блок", "shield")

	var sp_mid := Control.new()
	sp_mid.size_flags_vertical = Control.SIZE_EXPAND_FILL
	rvb.add_child(sp_mid)

	# Shared Pre-Match Multiplayer Lobby Roster Panel (visible in Host/Client lobby)
	_mp_roster_panel = PanelContainer.new()
	_mp_roster_panel.visible = false
	_mp_roster_panel.add_theme_stylebox_override("panel", _make_style(Color(0.048, 0.078, 0.128, 0.96), Color(0.26, 0.50, 0.86, 1.0), 10, 10.0, 8.0))
	rvb.add_child(_mp_roster_panel)
	var mrvb := VBoxContainer.new()
	mrvb.add_theme_constant_override("separation", 6)
	_mp_roster_panel.add_child(mrvb)
	_mp_room_hdr_lbl = Label.new()
	_mp_room_hdr_lbl.text = "ЛОББИ КОМНАТЫ"
	_mp_room_hdr_lbl.add_theme_font_override("font", IconLibrary.get_mono_font(true))
	_mp_room_hdr_lbl.add_theme_font_size_override("font_size", 12)
	_mp_room_hdr_lbl.add_theme_color_override("font_color", Color(0.48, 0.82, 1.0))
	mrvb.add_child(_mp_room_hdr_lbl)
	_mp_status_lbl = Label.new()
	_mp_status_lbl.text = ""
	_mp_status_lbl.autowrap_mode = TextServer.AUTOWRAP_WORD
	_mp_status_lbl.add_theme_font_size_override("font_size", 11)
	_mp_status_lbl.add_theme_color_override("font_color", Color(0.76, 0.86, 0.96))
	mrvb.add_child(_mp_status_lbl)
	_mp_roster_box = VBoxContainer.new()
	_mp_roster_box.add_theme_constant_override("separation", 4)
	mrvb.add_child(_mp_roster_box)

	_mp_coop_req_btn = Button.new()
	_mp_coop_req_btn.text = "Запросить совместную игру"
	_mp_coop_req_btn.icon = IconLibrary.get_icon("users")
	_mp_coop_req_btn.custom_minimum_size = Vector2(0, 40)
	_mp_coop_req_btn.visible = false
	_style_btn(_mp_coop_req_btn, Color(0.14, 0.30, 0.48, 0.98), Color(0.18, 0.38, 0.62, 1.0), Color(0.38, 0.72, 1.0, 1.0), 10)
	_mp_coop_req_btn.pressed.connect(_on_coop_request_btn_pressed)
	rvb.add_child(_mp_coop_req_btn)

	rvb.add_child(HSeparator.new())

	var diff_row := HBoxContainer.new()
	diff_row.add_theme_constant_override("separation", 10)
	rvb.add_child(diff_row)
	var dl := Label.new()
	dl.text = "Сложность партии:"
	dl.add_theme_color_override("font_color", Color(0.74, 0.82, 0.92))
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
	_mp_ready_btn.custom_minimum_size = Vector2(0, 42)
	_mp_ready_btn.visible = false
	_mp_ready_btn.pressed.connect(_on_toggle_mp_ready)
	rvb.add_child(_mp_ready_btn)

	_launch_btn = Button.new()
	_launch_btn.text = "Начать игру"
	_launch_btn.icon = IconLibrary.get_icon("play")
	_launch_btn.custom_minimum_size = Vector2(0, 50)
	_launch_btn.add_theme_font_size_override("font_size", 16)
	_style_btn(_launch_btn, Color(0.08, 0.36, 0.22, 0.98), Color(0.11, 0.48, 0.30, 1.0), Color(0.24, 0.82, 0.52, 1.0), 12)
	_launch_btn.pressed.connect(_on_launch_pressed)
	rvb.add_child(_launch_btn)

	_select_country(1)
	_apply_country_filters()


# =========================================================================
# SCREEN 3: CLEAN TWO-CARD RADMIN VPN MULTIPLAYER SCREEN
# =========================================================================
func _build_multiplayer_screen() -> void:
	_screen_mp = MarginContainer.new()
	_screen_mp.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	_screen_mp.add_theme_constant_override("margin_left", 40)
	_screen_mp.add_theme_constant_override("margin_right", 40)
	_screen_mp.add_theme_constant_override("margin_top", 28)
	_screen_mp.add_theme_constant_override("margin_bottom", 28)
	add_child(_screen_mp)

	var root := VBoxContainer.new()
	root.add_theme_constant_override("separation", 16)
	_screen_mp.add_child(root)

	var hdr := HBoxContainer.new()
	hdr.add_theme_constant_override("separation", 12)
	root.add_child(hdr)
	var back_b := Button.new()
	back_b.text = "В главное меню"
	back_b.icon = IconLibrary.get_icon("back")
	back_b.pressed.connect(func():
		AudioSynth.play_click()
		_show_screen("start")
	)
	hdr.add_child(back_b)

	var title := Label.new()
	title.text = "СЕТЕВАЯ ИГРА"
	title.add_theme_font_override("font", IconLibrary.get_mono_font(true))
	title.add_theme_font_size_override("font_size", 20)
	title.add_theme_color_override("font_color", Color(0.96, 0.98, 1.0))
	title.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	hdr.add_child(title)

	# Player Nickname inline profile bar in header
	var nick_panel := PanelContainer.new()
	nick_panel.add_theme_stylebox_override("panel", _make_style(Color(0.065, 0.092, 0.140, 0.95), Color(0.22, 0.34, 0.52, 1.0), 10, 10.0, 4.0))
	hdr.add_child(nick_panel)
	var nrow := HBoxContainer.new()
	nrow.add_theme_constant_override("separation", 8)
	nick_panel.add_child(nrow)
	var nic := TextureRect.new()
	nic.texture = IconLibrary.get_icon("users")
	nic.custom_minimum_size = Vector2(16, 16)
	nic.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
	nic.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
	nrow.add_child(nic)
	var nlbl := Label.new()
	nlbl.text = "Ваш никнейм:"
	nlbl.add_theme_font_size_override("font_size", 12)
	nlbl.add_theme_color_override("font_color", Color(0.74, 0.84, 0.96))
	nrow.add_child(nlbl)
	_mp_nick_edit = LineEdit.new()
	_mp_nick_edit.text = GameBridge.player_nickname
	_mp_nick_edit.placeholder_text = "Имя в сети"
	_mp_nick_edit.max_length = 20
	_mp_nick_edit.custom_minimum_size = Vector2(170, 32)
	_mp_nick_edit.text_changed.connect(func(nt: String):
		GameBridge.set_player_nickname(nt)
		if _settings_nick_edit != null and _settings_nick_edit.text != nt:
			_settings_nick_edit.text = nt
	)
	nrow.add_child(_mp_nick_edit)

	var help_btn := Button.new()
	help_btn.text = "Помощь с подключением"
	help_btn.icon = IconLibrary.get_icon("shield")
	help_btn.pressed.connect(func():
		_help_panel.visible = not _help_panel.visible
		AudioSynth.play_click()
	)
	hdr.add_child(help_btn)

	# Quiet expandable firewall helper (hidden by default — zero clutter!)
	_help_panel = PanelContainer.new()
	_help_panel.visible = false
	_help_panel.add_theme_stylebox_override("panel", _make_style(Color(0.06, 0.085, 0.13, 0.96), Color(0.24, 0.36, 0.54, 1.0), 10, 14.0, 10.0))
	root.add_child(_help_panel)
	var hrow := HBoxContainer.new()
	hrow.add_theme_constant_override("separation", 12)
	_help_panel.add_child(hrow)
	_fw_status_lbl = Label.new()
	_fw_status_lbl.text = "Если друг не видит вашу комнату в Radmin VPN, разрешите доступ игре в брандмауэре Windows."
	_fw_status_lbl.autowrap_mode = TextServer.AUTOWRAP_WORD
	_fw_status_lbl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	hrow.add_child(_fw_status_lbl)
	var fix_fw := Button.new()
	fix_fw.text = "Разрешить доступ в брандмауэре"
	fix_fw.icon = IconLibrary.get_icon("check")
	fix_fw.pressed.connect(_on_fix_firewall)
	hrow.add_child(fix_fw)

	# Two clean cards side-by-side
	var cards := HBoxContainer.new()
	cards.size_flags_vertical = Control.SIZE_EXPAND_FILL
	cards.add_theme_constant_override("separation", 20)
	root.add_child(cards)

	# --- CARD 1: CREATE SERVER FOR A FRIEND ---
	var host_card := PanelContainer.new()
	host_card.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	host_card.add_theme_stylebox_override("panel", _make_style(Color(0.055, 0.075, 0.112, 0.94), Color(0.18, 0.28, 0.42, 1.0), 14, 22.0, 20.0))
	cards.add_child(host_card)
	var hvb := VBoxContainer.new()
	hvb.add_theme_constant_override("separation", 14)
	host_card.add_child(hvb)

	var h_title := Label.new()
	h_title.text = "Создать сервер для друга"
	h_title.add_theme_font_size_override("font_size", 18)
	h_title.add_theme_color_override("font_color", Color(0.36, 0.90, 0.58))
	hvb.add_child(h_title)

	var h_desc := Label.new()
	h_desc.text = "Запустите игру на своём компьютере и передайте другу ваш IP из Radmin VPN. Поддерживается кооператив против ИИ и PvP."
	h_desc.autowrap_mode = TextServer.AUTOWRAP_WORD
	h_desc.add_theme_color_override("font_color", Color(0.68, 0.78, 0.90))
	hvb.add_child(h_desc)

	var rad_row := HBoxContainer.new()
	rad_row.add_theme_constant_override("separation", 8)
	hvb.add_child(rad_row)
	_radmin_dot = TextureRect.new()
	_radmin_dot.custom_minimum_size = Vector2(12, 12)
	_radmin_dot.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
	_radmin_dot.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
	rad_row.add_child(_radmin_dot)
	_radmin_status_lbl = Label.new()
	_radmin_status_lbl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	rad_row.add_child(_radmin_status_lbl)

	var upnp_row := HBoxContainer.new()
	upnp_row.add_theme_constant_override("separation", 8)
	hvb.add_child(upnp_row)
	_upnp_dot = TextureRect.new()
	_upnp_dot.texture = IconLibrary.get_icon("dot_amber")
	_upnp_dot.custom_minimum_size = Vector2(12, 12)
	_upnp_dot.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
	_upnp_dot.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
	upnp_row.add_child(_upnp_dot)
	_upnp_status_lbl = Label.new()
	_upnp_status_lbl.text = "Прямое подключение через роутер (UPnP): готово к запуску"
	_upnp_status_lbl.add_theme_font_size_override("font_size", 11)
	_upnp_status_lbl.add_theme_color_override("font_color", Color(0.66, 0.76, 0.88))
	_upnp_status_lbl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	upnp_row.add_child(_upnp_status_lbl)

	var ip_lbl := Label.new()
	ip_lbl.text = "Ваш IP адрес для подключения друга:"
	ip_lbl.add_theme_font_size_override("font_size", 12)
	ip_lbl.add_theme_color_override("font_color", Color(0.62, 0.72, 0.85))
	hvb.add_child(ip_lbl)

	var ip_row := HBoxContainer.new()
	ip_row.add_theme_constant_override("separation", 8)
	hvb.add_child(ip_row)
	_radmin_ip_edit = LineEdit.new()
	_radmin_ip_edit.editable = false
	_radmin_ip_edit.custom_minimum_size = Vector2(240, 40)
	_radmin_ip_edit.add_theme_font_override("font", IconLibrary.get_mono_font(true))
	_radmin_ip_edit.add_theme_font_size_override("font_size", 15)
	_radmin_ip_edit.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	ip_row.add_child(_radmin_ip_edit)
	var copy_b := Button.new()
	copy_b.text = "Копировать"
	copy_b.icon = IconLibrary.get_icon("copy")
	copy_b.custom_minimum_size = Vector2(124, 40)
	copy_b.pressed.connect(func():
		DisplayServer.clipboard_set(_radmin_ip_edit.text)
		AudioSynth.play_confirm()
	)
	ip_row.add_child(copy_b)
	var ref_ip := Button.new()
	ref_ip.icon = IconLibrary.get_icon("refresh")
	ref_ip.tooltip_text = "Обновить IP"
	ref_ip.custom_minimum_size = Vector2(40, 40)
	ref_ip.pressed.connect(_scan_radmin_quietly)
	ip_row.add_child(ref_ip)

	var rname_lbl := Label.new()
	rname_lbl.text = "Название комнаты (отображается у друзей в поиске):"
	rname_lbl.add_theme_font_size_override("font_size", 12)
	rname_lbl.add_theme_color_override("font_color", Color(0.62, 0.72, 0.85))
	hvb.add_child(rname_lbl)
	_lobby_name_edit = LineEdit.new()
	_lobby_name_edit.text = "Партия Pixel-War"
	_lobby_name_edit.placeholder_text = "Введите название комнаты"
	_lobby_name_edit.custom_minimum_size = Vector2(0, 38)
	hvb.add_child(_lobby_name_edit)

	var rpass_lbl := Label.new()
	rpass_lbl.text = "Пароль комнаты (необязательно — оставьте пустым для открытого входа):"
	rpass_lbl.add_theme_font_size_override("font_size", 12)
	rpass_lbl.add_theme_color_override("font_color", Color(0.62, 0.72, 0.85))
	hvb.add_child(rpass_lbl)
	var rpass_row := HBoxContainer.new()
	rpass_row.add_theme_constant_override("separation", 6)
	hvb.add_child(rpass_row)
	_lobby_pass_edit = LineEdit.new()
	_lobby_pass_edit.placeholder_text = "Без пароля"
	_lobby_pass_edit.secret = true
	_lobby_pass_edit.max_length = 24
	_lobby_pass_edit.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_lobby_pass_edit.custom_minimum_size = Vector2(0, 36)
	rpass_row.add_child(_lobby_pass_edit)
	var show_pw_btn := Button.new()
	show_pw_btn.text = "Показать"
	show_pw_btn.custom_minimum_size = Vector2(92, 36)
	show_pw_btn.pressed.connect(func():
		_lobby_pass_edit.secret = not _lobby_pass_edit.secret
		show_pw_btn.text = "Скрыть" if not _lobby_pass_edit.secret else "Показать"
	)
	rpass_row.add_child(show_pw_btn)

	var hsp := Control.new()
	hsp.size_flags_vertical = Control.SIZE_EXPAND_FILL
	hvb.add_child(hsp)

	var start_host_b := Button.new()
	start_host_b.text = "Запустить сервер и открыть лобби"
	start_host_b.icon = IconLibrary.get_icon("play")
	start_host_b.custom_minimum_size = Vector2(0, 48)
	start_host_b.add_theme_font_size_override("font_size", 15)
	_style_btn(start_host_b, Color(0.08, 0.35, 0.22, 0.96), Color(0.11, 0.46, 0.29, 1.0), Color(0.24, 0.80, 0.50, 1.0), 12)
	start_host_b.pressed.connect(func():
		AudioSynth.play_confirm()
		_enter_host_lobby("")
	)
	hvb.add_child(start_host_b)

	# --- CARD 2: JOIN FRIEND'S SERVER ---
	var join_card := PanelContainer.new()
	join_card.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	join_card.add_theme_stylebox_override("panel", _make_style(Color(0.055, 0.075, 0.112, 0.94), Color(0.18, 0.28, 0.42, 1.0), 14, 22.0, 20.0))
	cards.add_child(join_card)
	var jvb := VBoxContainer.new()
	jvb.add_theme_constant_override("separation", 12)
	join_card.add_child(jvb)

	var j_hdr := HBoxContainer.new()
	jvb.add_child(j_hdr)
	var j_title := Label.new()
	j_title.text = "Подключиться к другу"
	j_title.add_theme_font_size_override("font_size", 18)
	j_title.add_theme_color_override("font_color", Color(0.42, 0.78, 1.0))
	j_title.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	j_hdr.add_child(j_title)

	var probe_b := Button.new()
	probe_b.text = "Обновить список"
	probe_b.icon = IconLibrary.get_icon("search")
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
	rooms_lbl.text = "Найденные комнаты в сети Radmin VPN (выберите по названию):"
	rooms_lbl.add_theme_font_size_override("font_size", 12)
	rooms_lbl.add_theme_color_override("font_color", Color(0.62, 0.72, 0.85))
	jvb.add_child(rooms_lbl)

	var srv_scroll := ScrollContainer.new()
	srv_scroll.size_flags_vertical = Control.SIZE_EXPAND_FILL
	srv_scroll.custom_minimum_size = Vector2(0, 220)
	jvb.add_child(srv_scroll)
	_server_box = VBoxContainer.new()
	_server_box.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_server_box.add_theme_constant_override("separation", 6)
	srv_scroll.add_child(_server_box)

	var dir_lbl := Label.new()
	dir_lbl.text = "Запасной вариант — прямое подключение по IP друга:"
	dir_lbl.add_theme_font_size_override("font_size", 12)
	dir_lbl.add_theme_color_override("font_color", Color(0.62, 0.72, 0.85))
	jvb.add_child(dir_lbl)

	_direct_ip_edit = LineEdit.new()
	_direct_ip_edit.placeholder_text = "Например: 26.89.189.107"
	_direct_ip_edit.add_theme_font_override("font", IconLibrary.get_mono_font(true))
	_direct_ip_edit.add_theme_font_size_override("font_size", 14)
	_direct_ip_edit.custom_minimum_size = Vector2(0, 38)
	jvb.add_child(_direct_ip_edit)

	_mp_err_lbl = Label.new()
	_mp_err_lbl.visible = false
	_mp_err_lbl.autowrap_mode = TextServer.AUTOWRAP_WORD
	_mp_err_lbl.add_theme_font_size_override("font_size", 12)
	_mp_err_lbl.add_theme_color_override("font_color", Color(0.98, 0.46, 0.42))
	jvb.add_child(_mp_err_lbl)

	var join_btn := Button.new()
	join_btn.text = "Подключиться к комнате"
	join_btn.icon = IconLibrary.get_icon("network")
	join_btn.custom_minimum_size = Vector2(0, 48)
	join_btn.add_theme_font_size_override("font_size", 15)
	_style_btn(join_btn, Color(0.11, 0.25, 0.45, 0.96), Color(0.15, 0.34, 0.58, 1.0), Color(0.34, 0.62, 0.98, 1.0), 12)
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
# SCREEN 4: SAVES SCREEN
# =========================================================================
func _build_saves_screen() -> void:
	_screen_saves = MarginContainer.new()
	_screen_saves.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	_screen_saves.add_theme_constant_override("margin_left", 80)
	_screen_saves.add_theme_constant_override("margin_right", 80)
	_screen_saves.add_theme_constant_override("margin_top", 36)
	_screen_saves.add_theme_constant_override("margin_bottom", 36)
	add_child(_screen_saves)

	var card := PanelContainer.new()
	card.add_theme_stylebox_override("panel", _make_style(Color(0.055, 0.075, 0.112, 0.95), Color(0.18, 0.26, 0.38, 1.0), 14, 24.0, 20.0))
	_screen_saves.add_child(card)

	var vb := VBoxContainer.new()
	vb.add_theme_constant_override("separation", 12)
	card.add_child(vb)

	var hdr := HBoxContainer.new()
	hdr.add_theme_constant_override("separation", 12)
	vb.add_child(hdr)
	var back_b := Button.new()
	back_b.text = "Назад"
	back_b.icon = IconLibrary.get_icon("back")
	back_b.pressed.connect(func():
		AudioSynth.play_click()
		_show_screen("start")
	)
	hdr.add_child(back_b)

	var title := Label.new()
	title.text = "ЗАГРУЗИТЬ СОХРАНЕНИЕ"
	title.add_theme_font_override("font", IconLibrary.get_mono_font(true))
	title.add_theme_font_size_override("font_size", 18)
	title.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	hdr.add_child(title)

	var ref_b := Button.new()
	ref_b.text = "Обновить"
	ref_b.icon = IconLibrary.get_icon("refresh")
	ref_b.pressed.connect(_refresh_save_list)
	hdr.add_child(ref_b)

	var desc := Label.new()
	desc.text = "Полное сохранение мира: границы всех государств, армии, постройки, технологии, ядерный арсенал, союзы и колонии."
	desc.autowrap_mode = TextServer.AUTOWRAP_WORD
	desc.add_theme_color_override("font_color", Color(0.64, 0.74, 0.86))
	vb.add_child(desc)

	var scroll := ScrollContainer.new()
	scroll.size_flags_vertical = Control.SIZE_EXPAND_FILL
	vb.add_child(scroll)
	_save_box = VBoxContainer.new()
	_save_box.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_save_box.add_theme_constant_override("separation", 6)
	scroll.add_child(_save_box)

	var act_row := HBoxContainer.new()
	act_row.add_theme_constant_override("separation", 12)
	vb.add_child(act_row)

	var solo_load := Button.new()
	solo_load.text = "Загрузить в одиночной игре"
	solo_load.icon = IconLibrary.get_icon("load")
	solo_load.custom_minimum_size = Vector2(0, 46)
	solo_load.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_style_btn(solo_load, Color(0.08, 0.35, 0.22, 0.96), Color(0.11, 0.46, 0.29, 1.0), Color(0.24, 0.80, 0.50, 1.0), 10)
	solo_load.pressed.connect(func():
		if _selected_save_path != "":
			_open_country_select("solo", "", _selected_save_path)
	)
	act_row.add_child(solo_load)

	var host_load := Button.new()
	host_load.text = "Загрузить для игры с другом (Radmin VPN)"
	host_load.icon = IconLibrary.get_icon("network")
	host_load.custom_minimum_size = Vector2(0, 46)
	host_load.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_style_btn(host_load, Color(0.11, 0.25, 0.45, 0.96), Color(0.15, 0.34, 0.58, 1.0), Color(0.34, 0.62, 0.98, 1.0), 10)
	host_load.pressed.connect(func():
		if _selected_save_path != "":
			AudioSynth.play_confirm()
			_enter_host_lobby(_selected_save_path)
	)
	act_row.add_child(host_load)


# =========================================================================
# SCREEN 5: SETTINGS SCREEN
# =========================================================================
func _build_settings_screen() -> void:
	_screen_settings = CenterContainer.new()
	_screen_settings.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	add_child(_screen_settings)

	var card := PanelContainer.new()
	card.custom_minimum_size = Vector2(540, 420)
	card.add_theme_stylebox_override("panel", _make_style(Color(0.055, 0.075, 0.112, 0.96), Color(0.20, 0.28, 0.42, 1.0), 16, 26.0, 22.0))
	_screen_settings.add_child(card)

	var vb := VBoxContainer.new()
	vb.add_theme_constant_override("separation", 14)
	card.add_child(vb)

	var title := Label.new()
	title.text = "НАСТРОЙКИ"
	title.add_theme_font_override("font", IconLibrary.get_mono_font(true))
	title.add_theme_font_size_override("font_size", 20)
	vb.add_child(title)
	vb.add_child(HSeparator.new())

	# Player Nickname in Settings
	var sn_row := HBoxContainer.new()
	sn_row.add_theme_constant_override("separation", 12)
	vb.add_child(sn_row)
	var sn_l := Label.new(); sn_l.text = "Ваш никнейм (имя в сети):"; sn_l.custom_minimum_size = Vector2(220, 0)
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
	vol_row.add_theme_constant_override("separation", 12)
	vb.add_child(vol_row)
	var vol_l := Label.new(); vol_l.text = "Громкость звуков:"; vol_l.custom_minimum_size = Vector2(220, 0)
	var vol_sl := HSlider.new(); vol_sl.min_value = 0.0; vol_sl.max_value = 100.0; vol_sl.step = 2.0; vol_sl.value = AudioSynth.get_volume_percent()
	vol_sl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	var vol_val_l := Label.new()
	vol_val_l.text = "%d%%" % int(AudioSynth.get_volume_percent())
	vol_val_l.custom_minimum_size = Vector2(46, 0)
	vol_val_l.add_theme_font_override("font", IconLibrary.get_mono_font(true))
	vol_sl.value_changed.connect(func(v):
		AudioSynth.set_volume_percent(float(v))
		vol_val_l.text = "%d%%" % int(v)
	)
	vol_row.add_child(vol_l); vol_row.add_child(vol_sl); vol_row.add_child(vol_val_l)

	# Camera pan speed
	var pan_row := HBoxContainer.new()
	pan_row.add_theme_constant_override("separation", 12)
	vb.add_child(pan_row)
	var pan_l := Label.new(); pan_l.text = "Скорость камеры (WASD):"; pan_l.custom_minimum_size = Vector2(220, 0)
	var pan_sl := HSlider.new(); pan_sl.min_value = 0.5; pan_sl.max_value = 2.0; pan_sl.step = 0.1; pan_sl.value = GameBridge.cam_pan_sensitivity
	pan_sl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	pan_sl.value_changed.connect(func(v): GameBridge.cam_pan_sensitivity = float(v))
	pan_row.add_child(pan_l); pan_row.add_child(pan_sl)

	# Zoom speed
	var zm_row := HBoxContainer.new()
	zm_row.add_theme_constant_override("separation", 12)
	vb.add_child(zm_row)
	var zm_l := Label.new(); zm_l.text = "Скорость приближения:"; zm_l.custom_minimum_size = Vector2(220, 0)
	var zm_sl := HSlider.new(); zm_sl.min_value = 0.6; zm_sl.max_value = 1.8; zm_sl.step = 0.1; zm_sl.value = GameBridge.cam_zoom_speed
	zm_sl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	zm_sl.value_changed.connect(func(v): GameBridge.cam_zoom_speed = float(v))
	zm_row.add_child(zm_l); zm_row.add_child(zm_sl)

	# Sound mute
	var mute_cb := CheckBox.new()
	mute_cb.text = "Включить звуковые эффекты"
	mute_cb.button_pressed = not AudioSynth.is_muted()
	mute_cb.toggled.connect(func(on):
		AudioSynth.set_muted(not on)
		var bus_idx := AudioServer.get_bus_index("Master")
		if bus_idx >= 0:
			AudioServer.set_bus_mute(bus_idx, not on)
	)
	vb.add_child(mute_cb)

	# Fullscreen toggle
	var fs_cb := CheckBox.new()
	fs_cb.text = "Полноэкранный режим"
	fs_cb.button_pressed = (DisplayServer.window_get_mode() == DisplayServer.WINDOW_MODE_FULLSCREEN)
	fs_cb.toggled.connect(func(on):
		DisplayServer.window_set_mode(DisplayServer.WINDOW_MODE_FULLSCREEN if on else DisplayServer.WINDOW_MODE_WINDOWED)
	)
	vb.add_child(fs_cb)

	var sp := Control.new(); sp.size_flags_vertical = Control.SIZE_EXPAND_FILL; vb.add_child(sp)

	var back_b := Button.new()
	back_b.text = "Сохранить и вернуться"
	back_b.icon = IconLibrary.get_icon("check")
	back_b.custom_minimum_size = Vector2(0, 44)
	_style_btn(back_b, Color(0.11, 0.25, 0.45, 0.96), Color(0.15, 0.34, 0.58, 1.0), Color(0.34, 0.62, 0.98, 1.0), 10)
	back_b.pressed.connect(func():
		GameBridge.save_profile()
		AudioSynth.play_confirm()
		_show_screen("start")
	)
	vb.add_child(back_b)


# =========================================================================
# SCREEN NAVIGATION & COUNTRY SELECTION LOGIC
# =========================================================================
func _show_screen(key: String) -> void:
	_screen_start.visible = (key == "start")
	_screen_select.visible = (key == "select")
	_screen_mp.visible = (key == "mp")
	_screen_saves.visible = (key == "saves")
	_screen_settings.visible = (key == "settings")
	if key == "select" and _map_canvas != null:
		_map_canvas.queue_redraw()


func _open_country_select(mp_mode: String, host_ip: String, save_path: String) -> void:
	_pending_mp_mode = mp_mode
	_pending_host_ip = host_ip
	_pending_save_path = save_path
	_mp_lobby_active = false
	_mp_roster_panel.visible = false
	_mp_coop_req_btn.visible = false
	_mp_ready_btn.visible = false
	_diff_opt.disabled = false
	_launch_btn.visible = true
	_launch_btn.disabled = false
	if save_path != "":
		_select_title_lbl.text = "ВЫБОР ГОСУДАРСТВА — ЗАГРУЗКА СОХРАНЕНИЯ"
		_launch_btn.text = "Загрузить и начать"
	else:
		_select_title_lbl.text = "ВЫБОР ГОСУДАРСТВА — ОДИНОЧНАЯ ИГРА"
		_launch_btn.text = "Начать игру"
	_show_screen("select")


func _build_mp_modals() -> void:
	# 1. Password Entry Modal (shown when joining a password-protected room or on wrong password)
	_pw_modal = ColorRect.new()
	_pw_modal.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	_pw_modal.color = Color(0.02, 0.03, 0.05, 0.72)
	_pw_modal.visible = false
	add_child(_pw_modal)

	var pw_center := CenterContainer.new()
	pw_center.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	_pw_modal.add_child(pw_center)

	var pw_card := PanelContainer.new()
	pw_card.custom_minimum_size = Vector2(420, 210)
	pw_card.add_theme_stylebox_override("panel", _make_style(Color(0.055, 0.075, 0.118, 0.98), Color(0.30, 0.50, 0.80, 1.0), 14, 20.0, 18.0))
	pw_center.add_child(pw_card)

	var pvb := VBoxContainer.new()
	pvb.add_theme_constant_override("separation", 10)
	pw_card.add_child(pvb)

	var phdr := HBoxContainer.new()
	phdr.add_theme_constant_override("separation", 8)
	pvb.add_child(phdr)
	var pic := TextureRect.new()
	pic.texture = IconLibrary.get_icon("lock")
	pic.custom_minimum_size = Vector2(20, 20)
	pic.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
	pic.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
	phdr.add_child(pic)
	_pw_modal_title = Label.new()
	_pw_modal_title.text = "КОМНАТА ЗАЩИЩЕНА ПАРОЛЕМ"
	_pw_modal_title.add_theme_font_override("font", IconLibrary.get_mono_font(true))
	_pw_modal_title.add_theme_font_size_override("font_size", 14)
	phdr.add_child(_pw_modal_title)

	_pw_modal_edit = LineEdit.new()
	_pw_modal_edit.placeholder_text = "Введите пароль комнаты"
	_pw_modal_edit.secret = true
	_pw_modal_edit.custom_minimum_size = Vector2(0, 38)
	_pw_modal_edit.text_submitted.connect(func(_t: String): _submit_password_modal())
	pvb.add_child(_pw_modal_edit)

	_pw_modal_err = Label.new()
	_pw_modal_err.visible = false
	_pw_modal_err.add_theme_font_size_override("font_size", 12)
	_pw_modal_err.add_theme_color_override("font_color", Color(0.98, 0.44, 0.40))
	pvb.add_child(_pw_modal_err)

	var prow := HBoxContainer.new()
	prow.add_theme_constant_override("separation", 10)
	pvb.add_child(prow)
	var pcancel := Button.new()
	pcancel.text = "Отмена"
	pcancel.custom_minimum_size = Vector2(120, 40)
	pcancel.pressed.connect(func():
		_pw_modal.visible = false
		AudioSynth.play_click()
	)
	prow.add_child(pcancel)
	var pok := Button.new()
	pok.text = "Войти в комнату"
	pok.icon = IconLibrary.get_icon("check")
	pok.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	pok.custom_minimum_size = Vector2(0, 40)
	_style_btn(pok, Color(0.08, 0.36, 0.22, 0.98), Color(0.11, 0.46, 0.29, 1.0), Color(0.24, 0.80, 0.50, 1.0), 10)
	pok.pressed.connect(_submit_password_modal)
	prow.add_child(pok)

	# 2. Co-op Country Join Approval Modal (shown to Country Leader in Lobby!)
	_coop_modal = ColorRect.new()
	_coop_modal.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	_coop_modal.color = Color(0.02, 0.03, 0.05, 0.68)
	_coop_modal.visible = false
	add_child(_coop_modal)

	var cc := CenterContainer.new()
	cc.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	_coop_modal.add_child(cc)

	var ccard := PanelContainer.new()
	ccard.custom_minimum_size = Vector2(460, 190)
	ccard.add_theme_stylebox_override("panel", _make_style(Color(0.055, 0.080, 0.125, 0.98), Color(0.28, 0.62, 0.96, 1.0), 14, 20.0, 18.0))
	cc.add_child(ccard)

	var cvb := VBoxContainer.new()
	cvb.add_theme_constant_override("separation", 12)
	ccard.add_child(cvb)

	var chdr := Label.new()
	chdr.text = "ЗАПРОС НА СОВМЕСТНОЕ УПРАВЛЕНИЕ СТРАНОЙ"
	chdr.add_theme_font_override("font", IconLibrary.get_mono_font(true))
	chdr.add_theme_font_size_override("font_size", 13)
	chdr.add_theme_color_override("font_color", Color(0.46, 0.84, 1.0))
	cvb.add_child(chdr)

	_coop_modal_msg = Label.new()
	_coop_modal_msg.autowrap_mode = TextServer.AUTOWRAP_WORD
	_coop_modal_msg.add_theme_font_size_override("font_size", 14)
	_coop_modal_msg.add_theme_color_override("font_color", Color(0.95, 0.97, 1.0))
	cvb.add_child(_coop_modal_msg)

	var crow := HBoxContainer.new()
	crow.add_theme_constant_override("separation", 10)
	cvb.add_child(crow)
	var cdec := Button.new()
	cdec.text = "Отклонить"
	cdec.icon = IconLibrary.get_icon("close")
	cdec.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	cdec.custom_minimum_size = Vector2(0, 42)
	_style_btn(cdec, Color(0.42, 0.10, 0.12, 0.96), Color(0.54, 0.14, 0.16, 1.0), Color(0.92, 0.30, 0.30, 1.0), 10)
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
	cacc.text = "Принять"
	cacc.icon = IconLibrary.get_icon("check")
	cacc.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	cacc.custom_minimum_size = Vector2(0, 42)
	_style_btn(cacc, Color(0.08, 0.36, 0.22, 0.98), Color(0.11, 0.48, 0.30, 1.0), Color(0.24, 0.82, 0.52, 1.0), 10)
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
	_mp_status_lbl.add_theme_color_override("font_color", Color(0.56, 0.88, 0.72))
	_mp_roster_panel.visible = true
	_mp_coop_req_btn.visible = false
	_mp_ready_btn.visible = false
	_diff_opt.disabled = false
	_launch_btn.visible = true
	_launch_btn.disabled = false
	_launch_btn.text = "Начать партию (1/8)"
	_rebuild_mp_roster()
	_show_screen("select")


func _enter_client_lobby(host_ip: String, room_name: String, password: String = "") -> void:
	if _mp_nick_edit != null and _mp_nick_edit.text.strip_edges() != "":
		GameBridge.set_player_nickname(_mp_nick_edit.text)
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
	_mp_status_lbl.add_theme_color_override("font_color", Color(0.96, 0.80, 0.36))
	_mp_roster_panel.visible = true
	_mp_coop_req_btn.visible = false
	_mp_ready_btn.visible = true
	_mp_ready_btn.disabled = true
	_mp_ready_btn.text = "Готов к игре"
	_style_btn(_mp_ready_btn, Color(0.11, 0.25, 0.45, 0.96), Color(0.15, 0.34, 0.58, 1.0), Color(0.34, 0.62, 0.98, 1.0), 10)
	_diff_opt.disabled = true
	_launch_btn.visible = true
	_launch_btn.disabled = true
	_launch_btn.text = "Подключение к хосту..."
	_rebuild_mp_roster()
	_show_screen("select")


func _leave_mp_lobby() -> void:
	_mp_lobby_active = false
	_mp_roster_panel.visible = false
	_mp_coop_req_btn.visible = false
	_mp_ready_btn.visible = false
	_coop_modal.visible = false
	_diff_opt.disabled = false
	_launch_btn.disabled = false
	GameBridge.reset_multiplayer_session()
	if GameBridge.radmin != null:
		GameBridge.radmin.call("start_discovery_listener")
		GameBridge.radmin.call("send_discovery_probe")


func _on_toggle_mp_ready() -> void:
	_mp_is_ready = not _mp_is_ready
	if _mp_is_ready:
		_mp_ready_btn.text = "Готов (нажмите для отмены)"
		_style_btn(_mp_ready_btn, Color(0.08, 0.36, 0.22, 0.98), Color(0.11, 0.48, 0.30, 1.0), Color(0.24, 0.82, 0.52, 1.0), 10)
	else:
		_mp_ready_btn.text = "Готов к игре"
		_style_btn(_mp_ready_btn, Color(0.11, 0.25, 0.45, 0.96), Color(0.15, 0.34, 0.58, 1.0), Color(0.34, 0.62, 0.98, 1.0), 10)
	AudioSynth.play_confirm()
	_sync_local_lobby_selection()


func _on_launch_pressed() -> void:
	AudioSynth.play_confirm()
	if _mp_lobby_active and _pending_mp_mode == "host_lobby":
		var seed_val := int(Time.get_unix_time_from_system()) & 0x7FFFFFFF
		GameBridge.difficulty = _diff_opt.selected
		var cfg := {
			"random_seed": seed_val,
			"difficulty": _diff_opt.selected,
			"save_path": _pending_save_path,
			"room_name": GameBridge.active_room_name,
		}
		GameBridge.broadcast_lobby_start(cfg)
		_mp_lobby_active = false
		_coop_modal.visible = false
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
		_mp_status_lbl.add_theme_color_override("font_color", Color(0.46, 0.84, 1.0))


func _on_handshake_accepted(_assigned_peer_id: int, room_name: String, _in_match: bool) -> void:
	if not _mp_lobby_active or _pending_mp_mode != "client_lobby":
		return
	_mp_room_hdr_lbl.text = "КОМНАТА «%s»  |  Подключено" % room_name
	_mp_status_lbl.text = "Вы в комнате. Выберите свободную страну или запросите совместную игру за занятую."
	_mp_status_lbl.add_theme_color_override("font_color", Color(0.38, 0.92, 0.60))
	_mp_ready_btn.disabled = false
	_launch_btn.text = "Ожидание запуска от хоста..."
	_selected_country_id = GameBridge.player_country_id
	_inspected_country_id = _selected_country_id
	_sync_local_lobby_selection()
	_rebuild_mp_roster()
	AudioSynth.play_confirm()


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
		_mp_status_lbl.add_theme_color_override("font_color", Color(0.98, 0.44, 0.40))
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
		_mp_room_hdr_lbl.text = "КОМНАТА «%s»  |  Сложность: %s (%d/8)" % [
			GameBridge.active_room_name, DIFF_NAMES[diff_i], maxi(1, GameBridge.mp_players.size())
		]
		if GameBridge.mp_players.has(GameBridge.my_peer_id):
			var my_cid := int(GameBridge.mp_players[GameBridge.my_peer_id].get("country_id", _selected_country_id))
			if my_cid > 0 and my_cid != _selected_country_id:
				_selected_country_id = my_cid
	_update_coop_button_visibility()
	_rebuild_mp_roster()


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
		_mp_status_lbl.add_theme_color_override("font_color", Color(0.38, 0.94, 0.60))
		AudioSynth.play_alliance()
	else:
		_mp_status_lbl.text = "Владелец страны %s отклонил запрос на совместную игру." % cname
		_mp_status_lbl.add_theme_color_override("font_color", Color(0.98, 0.56, 0.42))
		AudioSynth.play_diplo_reject()
	_update_coop_button_visibility()
	_rebuild_mp_roster()


func _on_coop_request_btn_pressed() -> void:
	if not _mp_lobby_active or _inspected_country_id <= 0:
		return
	var cname := _get_country_name(_inspected_country_id)
	GameBridge.send_coop_request(_inspected_country_id, cname)
	_mp_status_lbl.text = "Запрос на совместную игру за %s отправлен владельцу..." % cname
	_mp_status_lbl.add_theme_color_override("font_color", Color(0.96, 0.80, 0.36))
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
		wl.add_theme_color_override("font_color", Color(0.68, 0.78, 0.90))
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
		rl.add_theme_color_override("font_color", Color(0.36, 0.94, 0.56) if all_ready else Color(0.96, 0.78, 0.34))
		row.add_child(rl)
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
		if k == _filter_mode:
			_style_btn(b, Color(0.14, 0.28, 0.48, 0.98), Color(0.18, 0.34, 0.56, 1.0), Color(0.38, 0.66, 0.98, 1.0), 8)
		else:
			b.remove_theme_stylebox_override("normal")
			b.remove_theme_stylebox_override("hover")
			b.remove_theme_stylebox_override("pressed")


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


func _select_country(cid: int) -> void:
	if not _country_meta_by_id.has(cid):
		return
	_inspected_country_id = cid
	var occupied_by_other := _mp_lobby_active and GameBridge.mp_handshake_done and GameBridge.is_country_occupied_by_other(cid)
	if not occupied_by_other:
		_selected_country_id = cid
	var c: Dictionary = _country_meta_by_id[cid]
	var iso := str(c.get("iso", ""))
	_show_flag_rect.texture = FlagGenerator.get_flag_texture(
		str(c.get("flag_layout", "h_tri")),
		str(c.get("flag_c1", "#FFFFFF")),
		str(c.get("flag_c2", "#0039A6")),
		str(c.get("flag_c3", "#D52B1E")),
		str(c.get("flag_emblem", "none")),
		150, 98, iso
	)
	var emb := "eagle" if iso == "RUS" else str(c.get("flag_emblem", "shield"))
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
	var divs := 6 if gdp > 1500.0 else (3 if gdp > 400.0 else (2 if gdp > 80.0 else 1))
	_pill_army.text = "%d див." % divs
	var al := int(c.get("alliance_id", 0))
	_pill_bloc.text = "ОДКБ" if al == 1 else ("НАТО" if al == 2 else "Вне блоков")

	for k in _country_row_btns.keys():
		var b: Button = _country_row_btns[k]
		if int(k) == _selected_country_id:
			_style_btn(b, Color(0.13, 0.26, 0.44, 0.96), Color(0.16, 0.30, 0.50, 1.0), Color(0.38, 0.68, 1.0, 1.0), 8)
		else:
			b.remove_theme_stylebox_override("normal")
			b.remove_theme_stylebox_override("hover")
			b.remove_theme_stylebox_override("pressed")
	if _map_canvas != null:
		_map_canvas.queue_redraw()
	if _mp_lobby_active:
		if not occupied_by_other:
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
	_map_canvas.draw_rect(Rect2(Vector2.ZERO, _map_canvas.size), Color(0.032, 0.055, 0.095, 1.0), true)
	_map_canvas.draw_texture_rect(_preview_tex, r, false)
	_map_canvas.draw_rect(r, Color(0.24, 0.34, 0.48, 0.85), false, 1.5)

	# Draw crisp pulsing pin & label on selected country
	if _country_meta_by_id.has(_selected_country_id):
		var c: Dictionary = _country_meta_by_id[_selected_country_id]
		var cx := float(c.get("cap_x", 1920.0)) / 3840.0
		var cy := float(c.get("cap_y", 960.0)) / 1920.0
		var pt := r.position + Vector2(cx * r.size.x, cy * r.size.y)
		_map_canvas.draw_circle(pt, 11.0, Color(0.98, 0.84, 0.24, 0.25))
		_map_canvas.draw_arc(pt, 11.0, 0.0, TAU, 24, Color(0.98, 0.86, 0.32, 0.95), 2.0)
		_map_canvas.draw_circle(pt, 4.0, Color(1.0, 0.96, 0.78, 1.0))

		var nm := str(c.get("name", ""))
		var fnt := IconLibrary.get_mono_font(true)
		var ts := fnt.get_string_size(nm, HORIZONTAL_ALIGNMENT_LEFT, -1, 13)
		var tag_pos := pt + Vector2(-ts.x * 0.5, -18.0)
		tag_pos.x = clampf(tag_pos.x, r.position.x + 8.0, r.position.x + r.size.x - ts.x - 8.0)
		tag_pos.y = clampf(tag_pos.y, r.position.y + 18.0, r.position.y + r.size.y - 8.0)
		var bg_rect := Rect2(tag_pos.x - 6.0, tag_pos.y - ts.y + 1.0, ts.x + 12.0, ts.y + 4.0)
		_map_canvas.draw_rect(bg_rect, Color(0.05, 0.08, 0.13, 0.90), true)
		_map_canvas.draw_rect(bg_rect, Color(0.98, 0.84, 0.28, 0.90), false, 1.2)
		_map_canvas.draw_string(fnt, tag_pos, nm, HORIZONTAL_ALIGNMENT_LEFT, -1, 13, Color(1.0, 0.98, 0.90))


# =========================================================================
# RADMIN VPN DISCOVERY & SAVES
# =========================================================================
func _process(delta: float) -> void:
	if not visible:
		return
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
			_mp_status_lbl.add_theme_color_override("font_color", Color(0.98, 0.52, 0.40))


func _refresh_upnp_status_label() -> void:
	if _upnp_status_lbl == null or GameBridge.radmin == null or not GameBridge.radmin.has_method("get_upnp_status"):
		return
	var st: Dictionary = GameBridge.radmin.call("get_upnp_status")
	var sname := str(st.get("state", "idle"))
	var msg := str(st.get("message", ""))
	if sname == "mapped":
		_upnp_dot.texture = IconLibrary.get_icon("dot_green")
		_upnp_status_lbl.text = msg
		_upnp_status_lbl.add_theme_color_override("font_color", Color(0.36, 0.92, 0.58))
	elif sname == "probing":
		_upnp_dot.texture = IconLibrary.get_icon("dot_amber")
		_upnp_status_lbl.text = msg
		_upnp_status_lbl.add_theme_color_override("font_color", Color(0.95, 0.78, 0.34))
	elif sname == "unavailable":
		_upnp_dot.texture = IconLibrary.get_icon("dot_amber")
		_upnp_status_lbl.text = msg
		_upnp_status_lbl.add_theme_color_override("font_color", Color(0.66, 0.76, 0.88))


func _rebuild_server_list() -> void:
	for ch in _server_box.get_children():
		_server_box.remove_child(ch)
		ch.queue_free()
	if _discovered_cache.is_empty():
		var l := Label.new()
		l.text = "Поиск комнат в сети... Убедитесь, что друг нажал «Запустить сервер и открыть лобби»."
		l.autowrap_mode = TextServer.AUTOWRAP_WORD
		l.add_theme_font_size_override("font_size", 12)
		l.add_theme_color_override("font_color", Color(0.56, 0.66, 0.78))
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

		var card := PanelContainer.new()
		card.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		var is_sel := (sip == _selected_server_ip and lname == _selected_server_name)
		card.add_theme_stylebox_override("panel", _make_style(
			Color(0.11, 0.22, 0.38, 0.96) if is_sel else Color(0.068, 0.095, 0.145, 0.94),
			Color(0.38, 0.68, 1.0, 1.0) if is_sel else Color(0.18, 0.26, 0.38, 1.0),
			10, 10.0, 8.0))
		_server_box.add_child(card)

		var row := HBoxContainer.new()
		row.add_theme_constant_override("separation", 10)
		card.add_child(row)

		var ic := TextureRect.new()
		ic.texture = IconLibrary.get_icon("lock" if has_pw else ("dot_green" if bool(s.get("is_radmin", false)) else "network"))
		ic.custom_minimum_size = Vector2(20, 20)
		ic.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
		ic.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
		row.add_child(ic)

		var mid := VBoxContainer.new()
		mid.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		mid.add_theme_constant_override("separation", 2)
		row.add_child(mid)

		var t1 := Label.new()
		t1.text = "%s%s" % [lname, stag]
		t1.add_theme_font_override("font", IconLibrary.get_mono_font(true))
		t1.add_theme_font_size_override("font_size", 13)
		t1.add_theme_color_override("font_color", Color(0.96, 0.98, 1.0))
		mid.add_child(t1)

		var t2 := Label.new()
		t2.text = "Хост: %s (%s)  |  %s" % [host_nick, (host_c if host_c != "" else "Выбор страны"), sip]
		t2.add_theme_font_size_override("font_size", 11)
		t2.add_theme_color_override("font_color", Color(0.68, 0.78, 0.90))
		mid.add_child(t2)

		var meta_vb := VBoxContainer.new()
		meta_vb.alignment = BoxContainer.ALIGNMENT_CENTER
		meta_vb.add_theme_constant_override("separation", 2)
		row.add_child(meta_vb)

		var cnt_l := Label.new()
		cnt_l.text = "%d/%d" % [pcur, pmax]
		cnt_l.horizontal_alignment = HORIZONTAL_ALIGNMENT_RIGHT
		cnt_l.add_theme_font_override("font", IconLibrary.get_mono_font(true))
		cnt_l.add_theme_font_size_override("font_size", 13)
		cnt_l.add_theme_color_override("font_color", Color(0.42, 0.92, 0.62))
		meta_vb.add_child(cnt_l)

		var png_l := Label.new()
		png_l.text = "%d мс" % ping_ms
		png_l.horizontal_alignment = HORIZONTAL_ALIGNMENT_RIGHT
		png_l.add_theme_font_override("font", IconLibrary.get_mono_font(false))
		png_l.add_theme_font_size_override("font_size", 11)
		png_l.add_theme_color_override("font_color", Color(0.54, 0.80, 0.96))
		meta_vb.add_child(png_l)

		var pick_b := Button.new()
		pick_b.text = "Войти"
		pick_b.icon = IconLibrary.get_icon("lock" if has_pw else "play")
		pick_b.custom_minimum_size = Vector2(96, 36)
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
		_radmin_status_lbl.add_theme_color_override("font_color", Color(0.32, 0.92, 0.56))
		_radmin_ip_edit.text = str(scan.get("radmin_ip", ""))
	else:
		_radmin_dot.texture = IconLibrary.get_icon("dot_amber")
		_radmin_status_lbl.text = "Radmin VPN не запущен — используется локальный адрес"
		_radmin_status_lbl.add_theme_color_override("font_color", Color(0.95, 0.72, 0.30))
		_radmin_ip_edit.text = str(scan.get("lan_ip", "127.0.0.1"))


func _on_fix_firewall() -> void:
	if GameBridge.radmin == null:
		return
	var res: Dictionary = GameBridge.radmin.call("setup_firewall_rules", GAME_PORT, DISCOVERY_PORT)
	_fw_status_lbl.text = "Правила брандмауэра Windows успешно применены." if bool(res.get("ok", false)) else "Запустите игру от имени администратора для настройки брандмауэра."
	AudioSynth.play_confirm()


func _refresh_save_list() -> void:
	if _save_box == null:
		return
	for ch in _save_box.get_children():
		_save_box.remove_child(ch)
		ch.queue_free()
	_save_row_btns.clear()
	_selected_save_path = ""

	DirAccess.make_dir_recursive_absolute("user://saves")
	var found := 0
	for base: String in ["user://saves", "res://saves"]:
		var d := DirAccess.open(base)
		if d == null:
			continue
		d.list_dir_begin()
		var fn := d.get_next()
		while fn != "":
			if not d.current_is_dir() and fn.ends_with(".pwsave"):
				var full: String = base + "/" + fn
				var b := Button.new()
				b.alignment = HORIZONTAL_ALIGNMENT_LEFT
				b.custom_minimum_size = Vector2(0, 42)
				b.icon = IconLibrary.get_icon("save")
				b.text = fn.get_basename()
				b.pressed.connect(func():
					_selected_save_path = full
					for pk in _save_row_btns.keys():
						var sb: Button = _save_row_btns[pk]
						if pk == full:
							_style_btn(sb, Color(0.14, 0.26, 0.42, 0.96), Color(0.18, 0.30, 0.48, 1.0), Color(0.38, 0.66, 0.98, 1.0), 8)
						else:
							sb.remove_theme_stylebox_override("normal")
					AudioSynth.play_click()
				)
				_save_box.add_child(b)
				_save_row_btns[full] = b
				if _selected_save_path == "":
					_selected_save_path = full
					_style_btn(b, Color(0.14, 0.26, 0.42, 0.96), Color(0.18, 0.30, 0.48, 1.0), Color(0.38, 0.66, 0.98, 1.0), 8)
				found += 1
			fn = d.get_next()
	if found == 0:
		var nl := Label.new()
		nl.text = "Сохранённых партий пока нет."
		nl.add_theme_font_size_override("font_size", 13)
		nl.add_theme_color_override("font_color", Color(0.56, 0.66, 0.78))
		_save_box.add_child(nl)


func get_lobby_name() -> String:
	return _lobby_name_edit.text.strip_edges() if _lobby_name_edit != null else "Партия Pixel-War"
