class_name TacticalHUD
extends Control
## Modern Dark Glassmorphism Tactical HUD:
## - ZERO emojis (100% 24x24 minimalist SVG icons) & ZERO programmer/debug jargon
## - Clear Top Resource Bar with explicit icons, tabular counters & rich tooltips (no cryptic abbreviations)
## - Selective Population Mobilization (0%-25% slider + exact number SpinBox + 4 presets + live impact preview)
## - Searchable Diplomacy country directory with instant War Declaration buttons
## - Fixed 5-slot zero-allocation Event Ticker & smart dirty-checked tab refreshes.

signal return_to_menu_requested()

var map_ctrl: WorldMapController
var passport_dlg: CountryPassportDialog
var country_action_dlg: CountryActionDialog
var war_analyzer_dlg: WarAnalyzerDialog
var un_charter_dlg: UNCharterDialog
var military_base_dlg: MilitaryBaseDialog
var peace_treaty_dlg: PeaceTreatyDialog
var territory_deal_dlg: TerritoryDealDialog
var economy_trade_dlg: Control
var _trade_routes_layer_btn: Button
var _aid_requests_box: VBoxContainer
var _ev_aid_box: VBoxContainer
var _aid_sig: String = ""

# Top bar widgets (recessed instrument cells + tooltips + responsive layout refs)
var _top_bar: PanelContainer
var _top_hbox: HBoxContainer
var _bot_bar: PanelContainer
var _bot_hbox: HBoxContainer
var _ctx_bar: PanelContainer
var _ctx_hbox: HBoxContainer
var _ctx_mode: String = "" # "", "army", "build", "layers"
var _ctx_army_row: HBoxContainer
var _ctx_build_row: HBoxContainer
var _ctx_layers_row: HBoxContainer
var _ctx_sel_hint_lbl: Label
var _ctx_layer_btns: Array[Button] = []
var _bot_mode_btns: Dictionary = {} # key -> Button
var _active_map_view: int = 0
var _active_tool_mode: String = "select"
var _flag_frame: PanelContainer
var _flag_btn: TextureButton
var _country_name_lbl: Label
var _treasury_box: Control
var _treasury_lbl: Label
var _income_lbl: Label
var _pop_box: Control
var _pop_lbl: Label
var _mp_box: Control
var _mp_lbl: Label
var _stab_box: Control
var _stab_lbl: Label
var _pp_box: Control
var _pp_lbl: Label
var _army_box: Control
var _army_lbl: Label
var _wars_box: Control
var _wars_lbl: Label
var _date_cell: PanelContainer
var _date_lbl: Label
var _ping_box: Control
var _ping_lbl: Label
var _coop_btn: Button
var _coop_panel: PanelContainer
var _coop_members_box: VBoxContainer
var _inmatch_coop_modal: PanelContainer
var _inmatch_coop_msg: Label
var _inmatch_coop_req: Dictionary = {}
var _speed_wrap: PanelContainer
var _speed_hbox: HBoxContainer
var _speed_btns: Array[Button] = []
var _speed_indicator: ColorRect
var _speed_ind_tween: Tween = null
var _qsave_btn: Button
var _menu_btn: Button
var _base_tool_btn: Button
var _deal_tool_btn: Button
var _bot_tool_btns: Array = [] # Array of {"btn": Button, "wide": String, "short": String}
var _metric_boxes: Array[Control] = []
var _metric_hboxes: Array[HBoxContainer] = []
var _metric_prefixes: Array = [] # Array of {"lbl": Label, "wide": String, "med": String}
var _metric_vals: Array[Label] = []
var _layout_tier: int = -1 # 0=wide (>=1600), 1=medium (1360..1599), 2=compact (<1360)

# Left tactical icon rail + mechanical slide-out drawer
var _left_rail: PanelContainer
var _rail_indicator: ColorRect
var _rail_ind_tween: Tween = null
var _drawer_panel: PanelContainer
var _drawer_tabs: TabContainer
var _drawer_open: bool = false
var _drawer_tween: Tween = null
var _rail_btns: Array[Button] = []
var _drawer_width: float = 472.0

# Economy tab controls
var _gov_opt: OptionButton
var _consc_opt: OptionButton
var _tax_opt: OptionButton
var _eco_region_opt: OptionButton
var _eco_region_ids: Array[int] = []
var _eco_region_stats: Label
var _eco_queue_box: VBoxContainer
var _eco_queue_sig: String = ""
var _laws_synced_cid: int = -1
var _last_regions_cid: int = -1

# Tech tab controls
var _tech_active_lbl: Label
var _tech_cancel_btn: Button
var _tech_progress: ProgressBar
var _tech_branch_opt: OptionButton
var _tech_list_box: VBoxContainer
var _tech_dirty_sig: String = ""

# Army & Selective Mobilization tab controls
var _mob_summary_lbl: Label
var _mob_pending_lbl: Label
var _mob_slider: HSlider
var _mob_pct_lbl: Label
var _mob_spin: SpinBox
var _mob_preview_lbl: Label
var _mob_sync_guard: bool = false
var _last_total_pop: int = 1000000

var _mil_spawn_opt: OptionButton
var _mil_spawn_ids: Array[int] = []
var _selected_spawn_id: int = 0
var _mil_bases_sig: String = ""
var _mil_pick_btn: Button
var _mil_supply_lbl: Label
var _mil_feedback_lbl: Label
var _mil_prod_box: VBoxContainer
var _mil_prod_sig: String = ""
var _mil_filter: String = "all"
var _mil_filter_btns: Dictionary = {}
var _mil_list_box: VBoxContainer
var _kb_body: VBoxContainer
var _kb_toggle_btn: Button
var _var_base_opt: OptionButton
var _var_name_edit: LineEdit
var _mil_dirty_sig: String = ""

# Diplomacy tab controls (with full searchable country directory!)
var _diplo_search_edit: LineEdit
var _diplo_countries_box: VBoxContainer
var _diplo_country_rows: Array = []
var _alliance_name_edit: LineEdit
var _alliances_box: VBoxContainer
var _colonies_box: VBoxContainer
var _diplo_dirty_sig: String = ""

# Save & Network tab controls
var _save_name_edit: LineEdit
var _saves_box: VBoxContainer
var _net_info_lbl: Label

# Bottom bar status cell & embedded quiet HQ Event Log
var _hover_cell: PanelContainer
var _hover_lbl: Label
var _tool_lbl: Label
var _ev_panel: PanelContainer
var _ev_dock_btn: Button
var _ev_dock_dot: ColorRect
var _ev_dock_count_lbl: Label
var _ev_list_box: VBoxContainer
var _ev_empty_lbl: Label
var _ev_filter: String = "all"
var _ev_filter_btns: Dictionary = {}
var _ev_history: Array[Dictionary] = []
var _ev_collapsed: bool = true
var _ev_unread_count: int = 0
var _ev_feed_dirty: bool = false
var _ev_flush_scheduled: bool = false
var _ev_pill_last_open: int = -1
var _ev_card_pool: Array[Dictionary] = []
var _ev_sb_cache: Dictionary = {}
var _wars_box_last_key: int = -1
var _wars_sb_cache: Dictionary = {}
var _last_regions_ver: int = -1
var _last_bases_ver: int = -1
var _last_hov_cid: int = -1
var _last_hov_rid: int = -1
var _last_flag_sig: String = ""

# Corps Stack / Airbase Wing Inspector popup & Own City / Region Card
var _stack_panel: PanelContainer
var _stack_title_lbl: Label
var _stack_hint_lbl: Label
var _stack_list_box: VBoxContainer
var _stack_cur_units: Array = []

var _city_card_panel: PanelContainer
var _city_card_rid: int = -1
var _city_card_title_lbl: Label
var _city_card_sub_lbl: Label
var _city_card_pop_lbl: Label
var _city_card_slots_grid: GridContainer

# Compact Lasso Operation Planner (choose force count before launching offensive)
var _lasso_panel: PanelContainer
var _lasso_target_lbl: Label
var _lasso_avail_lbl: Label
var _lasso_chosen_lbl: Label
var _lasso_slider: HSlider
var _lasso_launch_btn: Button
var _lasso_candidate_ids: Array[int] = []
var _lasso_sync_guard: bool = false

# Bottom Selected-Army Summary Bar (branch counts, readiness, Hold/Stop order)
var _sel_bar_panel: PanelContainer
var _sel_title_lbl: Label
var _sel_branches_lbl: Label
var _sel_stats_lbl: Label
var _sel_hint_lbl: Label
var _sel_extra_row: HBoxContainer
var _sel_cur_units: Array = []

# Short top-center tactical toast (e.g. neutral border access blocked)
var _toast_panel: PanelContainer
var _toast_lbl: Label
var _toast_tween: Tween = null

# Compact Digital HQ Network Diagnostics (MP only; 0 overhead in SP / when collapsed)
var _net_diag_pill: Button
var _net_diag_panel: PanelContainer
var _net_diag_rtt_lbl: Label
var _net_diag_loss_lbl: Label
var _net_diag_bw_lbl: Label
var _net_diag_ch_lbl: Label
var _net_diag_burst_lbl: Label
var _net_diag_vis_hz_lbl: Label
var _net_diag_err_lbl: Label
var _net_diag_queue_lbl: Label
var _net_diag_tick_lbl: Label
var _net_diag_sync_lbl: Label
var _net_diag_cmd_lbl: Label
var _net_diag_prog_bar: ProgressBar
var _net_diag_resync_btn: Button
var _net_diag_expanded: bool = false

const GOV_KEYS := ["democracy", "authoritarian", "communism", "monarchy", "technocracy", "theocracy"]
const GOV_NAMES := ["Демократия", "Авторитаризм", "Коммунизм", "Монархия", "Технократия", "Теократия"]
const CONSC_NAMES := ["Добровольцы (1.5%)", "Ограниченный (3%)", "Расширенный (5.5%)", "Массовый (9.5%)", "Всеобщая мобилизация (16%)"]
const TAX_NAMES := ["Минимальные (65%)", "Низкие (85%)", "Нормальные (100%)", "Высокие (125%)", "Военный налог (150%)"]
const TECH_BRANCHES := ["all", "industry", "electronics", "infantry", "armor", "aviation", "navy", "fortifications", "nuclear"]
const TECH_BRANCH_NAMES := ["Все ветки", "Промышленность", "Электроника и связь", "Пехотное вооружение", "Бронетехника и танки", "Вертолёты и авиация", "Флот", "Бункеры и ПВО", "Ядерное оружие"]
const VARIANT_BASES := ["mbt", "fighter", "attack_heli", "mlrs", "ifv", "uav", "submarine", "carrier"]


func _ready() -> void:
	visible = false
	mouse_filter = Control.MOUSE_FILTER_IGNORE
	set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	anchor_left = 0.0
	anchor_top = 0.0
	anchor_right = 1.0
	anchor_bottom = 1.0
	offset_left = 0.0
	offset_top = 0.0
	offset_right = 0.0
	offset_bottom = 0.0
	_build_ui()
	_build_coop_management_ui()
	_build_net_diagnostics_ui()
	GameBridge.state_updated.connect(refresh_hud)
	GameBridge.country_context_changed.connect(_on_country_context_changed)
	GameBridge.event_received.connect(_on_structured_event)
	GameBridge.notification_received.connect(_on_legacy_notification)
	GameBridge.mp_speed_changed.connect(_on_mp_speed_changed)
	GameBridge.mp_roster_changed.connect(_refresh_coop_members_panel)
	GameBridge.coop_request_received.connect(_on_inmatch_coop_request)
	GameBridge.coop_access_revoked.connect(_on_inmatch_coop_revoked)
	GameBridge.train_unit_feedback.connect(_on_train_unit_feedback)
	get_viewport().size_changed.connect(_apply_responsive_layout)
	call_deferred("_apply_responsive_layout")


func bind_controllers(ctrl: WorldMapController, pdlg: CountryPassportDialog, adlg: CountryActionDialog = null,
		wdlg: WarAnalyzerDialog = null, udlg: UNCharterDialog = null, bdlg: MilitaryBaseDialog = null,
		peacedlg: PeaceTreatyDialog = null, dealdlg: TerritoryDealDialog = null, ecodlg: Control = null) -> void:
	map_ctrl = ctrl
	passport_dlg = pdlg
	country_action_dlg = adlg
	war_analyzer_dlg = wdlg
	un_charter_dlg = udlg
	military_base_dlg = bdlg
	peace_treaty_dlg = peacedlg
	territory_deal_dlg = dealdlg
	economy_trade_dlg = ecodlg
	if country_action_dlg != null:
		country_action_dlg.map_ctrl = map_ctrl
		country_action_dlg.passport_dlg = passport_dlg
		if not country_action_dlg.action_completed.is_connected(_on_diplo_action_completed):
			country_action_dlg.action_completed.connect(_on_diplo_action_completed)
		if not country_action_dlg.peace_conference_requested.is_connected(_on_peace_requested_for_target):
			country_action_dlg.peace_conference_requested.connect(_on_peace_requested_for_target)
		if not country_action_dlg.territory_deal_requested.is_connected(_on_territory_deal_requested):
			country_action_dlg.territory_deal_requested.connect(_on_territory_deal_requested)
	if war_analyzer_dlg != null:
		if not war_analyzer_dlg.peace_requested.is_connected(_on_peace_conference_open):
			war_analyzer_dlg.peace_requested.connect(_on_peace_conference_open)
	if territory_deal_dlg != null:
		territory_deal_dlg.bind_map(map_ctrl)
	if peace_treaty_dlg != null:
		if not peace_treaty_dlg.treaty_signed.is_connected(_on_peace_treaty_signed):
			peace_treaty_dlg.treaty_signed.connect(_on_peace_treaty_signed)
	if not GameBridge.peace_conference_ready.is_connected(_on_auto_capitulation_ready):
		GameBridge.peace_conference_ready.connect(_on_auto_capitulation_ready)
	if not GameBridge.incoming_territory_deal.is_connected(_on_incoming_territory_deal):
		GameBridge.incoming_territory_deal.connect(_on_incoming_territory_deal)
	if military_base_dlg != null:
		if not military_base_dlg.deploy_target_mode_requested.is_connected(_on_base_deploy_target_requested):
			military_base_dlg.deploy_target_mode_requested.connect(_on_base_deploy_target_requested)
	if not map_ctrl.country_selected.is_connected(_on_map_country_selected):
		map_ctrl.country_selected.connect(_on_map_country_selected)
	if not map_ctrl.cell_hovered.is_connected(_on_map_cell_hovered):
		map_ctrl.cell_hovered.connect(_on_map_cell_hovered)
	if not map_ctrl.tool_changed.is_connected(_on_tool_changed):
		map_ctrl.tool_changed.connect(_on_tool_changed)
	if not map_ctrl.spawn_region_picked.is_connected(_on_spawn_region_picked):
		map_ctrl.spawn_region_picked.connect(_on_spawn_region_picked)
	if not map_ctrl.unit_stack_clicked.is_connected(_on_unit_stack_clicked):
		map_ctrl.unit_stack_clicked.connect(_on_unit_stack_clicked)
	if not map_ctrl.lasso_draft_ready.is_connected(_on_lasso_draft_ready):
		map_ctrl.lasso_draft_ready.connect(_on_lasso_draft_ready)
	if not map_ctrl.selection_changed.is_connected(_on_selection_changed):
		map_ctrl.selection_changed.connect(_on_selection_changed)
	if not map_ctrl.military_base_clicked.is_connected(_on_military_base_clicked):
		map_ctrl.military_base_clicked.connect(_on_military_base_clicked)
	if not map_ctrl.battle_clicked.is_connected(_on_battle_clicked):
		map_ctrl.battle_clicked.connect(_on_battle_clicked)


func _on_diplo_action_completed() -> void:
	_diplo_dirty_sig = ""
	refresh_hud()


func _make_card_style(bg: Color, border: Color, radius: int = 1) -> StyleBoxFlat:
	return DesignTokens.make_flat(bg, border, clampi(radius, 0, 2), 1, 10, 7)


func _style_btn(btn: Button, bg: Color, hover_bg: Color, border: Color) -> void:
	btn.add_theme_stylebox_override("normal", DesignTokens.make_flat(bg, border, 1, 1, 10, 6))
	btn.add_theme_stylebox_override("hover", DesignTokens.make_flat(hover_bg, border.lightened(0.16), 1, 1, 10, 6))
	btn.add_theme_stylebox_override("pressed", DesignTokens.make_flat(bg.darkened(0.15), DesignTokens.ACCENT_AMBER, 1, 1, 10, 6))


func _make_top_metric(parent: Control, icon_name: String, label_wide: String, label_med: String, val_col: Color) -> Array:
	var cell := PanelContainer.new()
	cell.add_theme_stylebox_override("panel", DesignTokens.make_recessed_cell(6, 2))
	parent.add_child(cell)
	_metric_boxes.append(cell)

	var hb := HBoxContainer.new()
	hb.add_theme_constant_override("separation", 4)
	hb.alignment = BoxContainer.ALIGNMENT_CENTER
	cell.add_child(hb)
	_metric_hboxes.append(hb)

	var ic := TextureRect.new()
	ic.texture = IconLibrary.get_icon(icon_name)
	ic.custom_minimum_size = Vector2(14, 14)
	ic.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
	ic.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
	ic.modulate = DesignTokens.TEXT_SECONDARY
	hb.add_child(ic)

	if label_wide != "":
		var pl := Label.new()
		pl.text = label_wide
		DesignTokens.apply_ui(pl, 10, "medium", DesignTokens.TEXT_SECONDARY)
		hb.add_child(pl)
		_metric_prefixes.append({"lbl": pl, "wide": label_wide, "med": label_med})

	var vl := Label.new()
	DesignTokens.apply_mono(vl, 12, true, val_col)
	hb.add_child(vl)
	_metric_vals.append(vl)
	return [cell, vl, hb]


func _build_ui() -> void:
	# ==================== TOP INSTRUMENT BAR (OPAQUE MATTE GRAPHITE + FILM GRAIN) ====================
	_top_bar = PanelContainer.new()
	_top_bar.name = "TopBar"
	_top_bar.anchor_left = 0.0
	_top_bar.anchor_right = 1.0
	_top_bar.anchor_top = 0.0
	_top_bar.anchor_bottom = 0.0
	_top_bar.offset_left = 0
	_top_bar.offset_top = 0
	_top_bar.offset_right = 0
	_top_bar.offset_bottom = 42
	_top_bar.clip_contents = true
	_top_bar.add_theme_stylebox_override("panel", DesignTokens.make_backdrop_frame(8, 4))
	DesignTokens.attach_matte_grain(_top_bar, Vector4(0, 0, 0, 1), 0.94)
	add_child(_top_bar)

	_top_hbox = HBoxContainer.new()
	_top_hbox.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_top_hbox.alignment = BoxContainer.ALIGNMENT_CENTER
	_top_hbox.add_theme_constant_override("separation", 6)
	_top_bar.add_child(_top_hbox)
	var tb := _top_hbox

	# Left: Flag in crisp 1 px frame + country/nick + compact Co-op button
	_flag_frame = PanelContainer.new()
	_flag_frame.add_theme_stylebox_override("panel", DesignTokens.make_flat(DesignTokens.BG_RECESSED, DesignTokens.BORDER_HOVER, 0, 1, 1, 1))
	tb.add_child(_flag_frame)

	_flag_btn = TextureButton.new()
	_flag_btn.custom_minimum_size = Vector2(36, 24)
	_flag_btn.ignore_texture_size = true
	_flag_btn.stretch_mode = TextureButton.STRETCH_KEEP_ASPECT_CENTERED
	_flag_btn.texture_filter = CanvasItem.TEXTURE_FILTER_NEAREST
	_flag_btn.tooltip_text = "Открыть Паспорт государства"
	_flag_btn.pressed.connect(func():
		if passport_dlg: passport_dlg.open_for_country(GameBridge.player_country_id, true)
		AudioSynth.play_click()
	)
	_flag_frame.add_child(_flag_btn)

	_country_name_lbl = DesignTokens.make_ellipsis_label("Государство", 13, DesignTokens.TEXT_PRIMARY, false, "semibold")
	tb.add_child(_country_name_lbl)

	_coop_btn = Button.new()
	_coop_btn.text = "Страна (1)"
	_coop_btn.icon = IconLibrary.get_icon("users")
	_coop_btn.tooltip_text = "Участники совместного управления страной (лидер может отозвать доступ)"
	_coop_btn.visible = false
	_coop_btn.custom_minimum_size = Vector2(0, 26)
	DesignTokens.style_button(_coop_btn, "steel", 7, 2)
	DesignTokens.apply_mono(_coop_btn, 11, true, Color("#D7E6EC"))
	_coop_btn.pressed.connect(func():
		_coop_panel.visible = not _coop_panel.visible
		if _coop_panel.visible:
			_refresh_coop_members_panel()
			DesignTokens.animate_shutter_open(_coop_panel, Vector2(0, -6), 0.12)
		AudioSynth.play_click()
	)
	tb.add_child(_coop_btn)

	tb.add_child(VSeparator.new())

	# Center: Recessed #0F100E instrument cells with monochrome SVG + tabular JetBrains Mono
	var m_tr := _make_top_metric(tb, "coins", "Казна", "Казна", DesignTokens.ACCENT_AMBER)
	_treasury_box = m_tr[0]
	_treasury_lbl = m_tr[1]
	_income_lbl = Label.new()
	DesignTokens.apply_mono(_income_lbl, 11, false, DesignTokens.ACCENT_GREEN)
	(m_tr[2] as HBoxContainer).add_child(_income_lbl)

	var m_pop := _make_top_metric(tb, "users", "Нас.", "Нас.", DesignTokens.TEXT_PRIMARY)
	_pop_box = m_pop[0]
	_pop_lbl = m_pop[1]

	var m_mp := _make_top_metric(tb, "military", "Рекруты", "Рекр.", DesignTokens.TEXT_PRIMARY)
	_mp_box = m_mp[0]
	_mp_lbl = m_mp[1]

	var m_st := _make_top_metric(tb, "stability", "Стаб.", "Стаб.", DesignTokens.ACCENT_GREEN)
	_stab_box = m_st[0]
	_stab_lbl = m_st[1]

	var m_pp := _make_top_metric(tb, "crown", "Власть", "Власть", DesignTokens.TEXT_PRIMARY)
	_pp_box = m_pp[0]
	_pp_lbl = m_pp[1]

	var m_ar := _make_top_metric(tb, "shield", "Армия", "Армия", DesignTokens.TEXT_PRIMARY)
	_army_box = m_ar[0]
	_army_lbl = m_ar[1]

	var m_wr := _make_top_metric(tb, "lasso", "Войны", "Войны", DesignTokens.TEXT_SECONDARY)
	_wars_box = m_wr[0]
	_wars_lbl = m_wr[1]
	_wars_box.mouse_filter = Control.MOUSE_FILTER_STOP
	_wars_box.mouse_default_cursor_shape = Control.CURSOR_POINTING_HAND
	_wars_box.tooltip_text = "Открыть «Анализатор войны» (баланс сил, потери, капитуляция, проблемы фронта)"
	_wars_box.gui_input.connect(func(inp: InputEvent):
		if inp is InputEventMouseButton:
			var mb := inp as InputEventMouseButton
			if mb.button_index == MOUSE_BUTTON_LEFT and mb.pressed:
				if war_analyzer_dlg != null:
					war_analyzer_dlg.open_dialog()
					AudioSynth.play_click()
	)

	var m_pg := _make_top_metric(tb, "network", "", "", DesignTokens.ACCENT_BLUE)
	_ping_box = m_pg[0]
	_ping_lbl = m_pg[1]
	_ping_box.visible = false

	var spacer := Control.new()
	spacer.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	tb.add_child(spacer)

	# Right: Mechanical time switches + recessed mono date + Save & Menu
	_date_cell = PanelContainer.new()
	_date_cell.add_theme_stylebox_override("panel", DesignTokens.make_recessed_cell(7, 3))
	tb.add_child(_date_cell)

	_date_lbl = Label.new()
	_date_lbl.text = "01.01.2026"
	DesignTokens.apply_mono(_date_lbl, 12, true, DesignTokens.TEXT_PRIMARY)
	_date_cell.add_child(_date_lbl)

	_speed_wrap = PanelContainer.new()
	_speed_wrap.add_theme_stylebox_override("panel", DesignTokens.make_flat(DesignTokens.BG_RECESSED, DesignTokens.BORDER_GRID, 1, 1, 2, 2))
	tb.add_child(_speed_wrap)

	_speed_hbox = HBoxContainer.new()
	_speed_hbox.add_theme_constant_override("separation", 1)
	_speed_wrap.add_child(_speed_hbox)

	var speed_labels := ["", "1x", "2x", "3x", "4x", "5x"]
	for i in range(speed_labels.size()):
		var sb := Button.new()
		if i == 0:
			sb.icon = IconLibrary.get_icon("pause")
			sb.icon_alignment = HORIZONTAL_ALIGNMENT_CENTER
			sb.tooltip_text = "Пауза (Пробел)"
		else:
			sb.text = speed_labels[i]
			sb.tooltip_text = "Скорость времени %s" % speed_labels[i]
		sb.custom_minimum_size = Vector2(25, 24)
		DesignTokens.style_button(sb, "ghost", 3, 1)
		DesignTokens.apply_mono(sb, 11, true, DesignTokens.TEXT_SECONDARY)
		var spd_idx := i
		sb.pressed.connect(func():
			GameBridge.set_mp_game_speed(spd_idx)
			_update_speed_buttons()
			AudioSynth.play_click()
		)
		_speed_hbox.add_child(sb)
		_speed_btns.append(sb)

	# Sliding 2 px amber mechanical indicator bar below active speed switch (Node2D anchor avoids PanelContainer stretch)
	var spd_ind_anchor := Node2D.new()
	spd_ind_anchor.z_index = 2
	_speed_wrap.add_child(spd_ind_anchor)
	_speed_indicator = ColorRect.new()
	_speed_indicator.color = DesignTokens.ACCENT_AMBER
	_speed_indicator.mouse_filter = Control.MOUSE_FILTER_IGNORE
	_speed_indicator.size = Vector2(24, 2)
	_speed_indicator.position = Vector2(2, 24)
	spd_ind_anchor.add_child(_speed_indicator)
	call_deferred("_update_speed_buttons")

	_qsave_btn = Button.new()
	_qsave_btn.icon = IconLibrary.get_icon("save")
	_qsave_btn.icon_alignment = HORIZONTAL_ALIGNMENT_CENTER
	_qsave_btn.custom_minimum_size = Vector2(28, 28)
	_qsave_btn.tooltip_text = "Быстрое сохранение партии"
	DesignTokens.style_button(_qsave_btn, "recessed", 4, 2)
	_qsave_btn.pressed.connect(func(): _save_game("quicksave"))
	tb.add_child(_qsave_btn)

	_menu_btn = Button.new()
	_menu_btn.text = "Меню"
	_menu_btn.icon = IconLibrary.get_icon("menu")
	_menu_btn.custom_minimum_size = Vector2(0, 28)
	_menu_btn.tooltip_text = "Выход в главное меню"
	DesignTokens.style_button(_menu_btn, "recessed", 8, 2)
	DesignTokens.apply_ui(_menu_btn, 12, "medium", DesignTokens.TEXT_PRIMARY)
	_menu_btn.pressed.connect(func(): return_to_menu_requested.emit())
	tb.add_child(_menu_btn)

	# ==================== LEFT TACTICAL RAIL (VERTICAL SVG SWITCHES + AMBER BAR) ====================
	_left_rail = PanelContainer.new()
	_left_rail.name = "LeftSidebar"
	_left_rail.set_anchors_and_offsets_preset(Control.PRESET_LEFT_WIDE)
	_left_rail.offset_left = 0
	_left_rail.offset_top = 42
	_left_rail.offset_right = 48
	_left_rail.offset_bottom = -42
	_left_rail.add_theme_stylebox_override("panel", DesignTokens.make_backdrop_frame(5, 8))
	DesignTokens.attach_matte_grain(_left_rail, Vector4(0, 0, 1, 0), 0.94)
	add_child(_left_rail)

	var rail_vb := VBoxContainer.new()
	rail_vb.add_theme_constant_override("separation", 6)
	_left_rail.add_child(rail_vb)

	var rail_defs := [
		["economy", "Экономика, законы и строительство", 0],
		["tech", "Наука, технологии и ядерная программа", 1],
		["military", "Армия, техника и мобилизация", 2],
		["diplomacy", "Дипломатия, страны, союзы и колонии", 3],
		["save", "Сохранения и сеть", 4],
	]
	for rd in rail_defs:
		var rb := Button.new()
		rb.icon = IconLibrary.get_icon(rd[0])
		rb.tooltip_text = rd[1]
		rb.custom_minimum_size = Vector2(36, 36)
		rb.icon_alignment = HORIZONTAL_ALIGNMENT_CENTER
		DesignTokens.style_button(rb, "ghost", 4, 4)
		var tab_i: int = rd[2]
		rb.pressed.connect(func():
			_toggle_or_switch_drawer(tab_i)
			AudioSynth.play_click()
		)
		rail_vb.add_child(rb)
		_rail_btns.append(rb)

	rail_vb.add_child(HSeparator.new())

	var pass_rail_btn := Button.new()
	pass_rail_btn.icon = IconLibrary.get_icon("passport")
	pass_rail_btn.tooltip_text = "Политика и паспорт государства"
	pass_rail_btn.custom_minimum_size = Vector2(36, 36)
	pass_rail_btn.icon_alignment = HORIZONTAL_ALIGNMENT_CENTER
	DesignTokens.style_button(pass_rail_btn, "ghost", 4, 4)
	pass_rail_btn.pressed.connect(func():
		if passport_dlg: passport_dlg.open_for_country(GameBridge.player_country_id, true)
		AudioSynth.play_click()
	)
	rail_vb.add_child(pass_rail_btn)

	var war_rail_btn := Button.new()
	war_rail_btn.icon = IconLibrary.get_icon("war_analyzer")
	war_rail_btn.tooltip_text = "Анализатор войны"
	war_rail_btn.custom_minimum_size = Vector2(36, 36)
	war_rail_btn.icon_alignment = HORIZONTAL_ALIGNMENT_CENTER
	DesignTokens.style_button(war_rail_btn, "ghost", 4, 4)
	war_rail_btn.pressed.connect(func():
		if war_analyzer_dlg != null:
			war_analyzer_dlg.open_dialog()
		AudioSynth.play_click()
	)
	rail_vb.add_child(war_rail_btn)

	var un_rail_btn := Button.new()
	un_rail_btn.icon = IconLibrary.get_icon("un")
	un_rail_btn.tooltip_text = "ООН и уставы блоков (НАТО / ОДКБ)"
	un_rail_btn.custom_minimum_size = Vector2(36, 36)
	un_rail_btn.icon_alignment = HORIZONTAL_ALIGNMENT_CENTER
	DesignTokens.style_button(un_rail_btn, "ghost", 4, 4)
	un_rail_btn.pressed.connect(func():
		if un_charter_dlg != null:
			un_charter_dlg.open_dialog()
		AudioSynth.play_click()
	)
	rail_vb.add_child(un_rail_btn)

	var market_rail_btn := Button.new()
	market_rail_btn.icon = IconLibrary.get_icon("market")
	market_rail_btn.tooltip_text = "Экономика, таблица Менделеева (118), мировой рынок, кредиты, фонды и санкции"
	market_rail_btn.custom_minimum_size = Vector2(36, 36)
	market_rail_btn.icon_alignment = HORIZONTAL_ALIGNMENT_CENTER
	DesignTokens.style_button(market_rail_btn, "amber", 4, 4)
	market_rail_btn.pressed.connect(func():
		if economy_trade_dlg != null:
			economy_trade_dlg.open_dialog()
		AudioSynth.play_click()
	)
	rail_vb.add_child(market_rail_btn)

	# 3 px sliding amber vertical active bar on the left rail (Node2D anchor avoids PanelContainer stretch)
	var rail_ind_anchor := Node2D.new()
	rail_ind_anchor.z_index = 2
	_left_rail.add_child(rail_ind_anchor)
	_rail_indicator = ColorRect.new()
	_rail_indicator.color = DesignTokens.ACCENT_AMBER
	_rail_indicator.mouse_filter = Control.MOUSE_FILTER_IGNORE
	_rail_indicator.size = Vector2(3, 28)
	_rail_indicator.position = Vector2(0, 12)
	_rail_indicator.visible = false
	rail_ind_anchor.add_child(_rail_indicator)

	# ==================== HQ MANAGEMENT DRAWER (REAL GPU FROSTED GLASS + L-TICKS) ====================
	_drawer_panel = PanelContainer.new()
	_drawer_panel.name = "HQDrawer"
	_drawer_panel.set_anchors_and_offsets_preset(Control.PRESET_LEFT_WIDE)
	_drawer_panel.offset_left = -_drawer_width - 16.0
	_drawer_panel.offset_right = -16.0
	_drawer_panel.offset_top = 48
	_drawer_panel.offset_bottom = -48
	_drawer_panel.custom_minimum_size = Vector2(_drawer_width, 420.0)
	_drawer_panel.visible = false
	_drawer_panel.add_theme_stylebox_override("panel", DesignTokens.make_backdrop_frame(12, 10))
	DesignTokens.attach_glass_blur(_drawer_panel, 0.82, 1.85, DesignTokens.BORDER_GRID, true)
	DesignTokens.attach_corner_ticks(_drawer_panel, DesignTokens.BORDER_HOVER, 10.0, 1.5)
	add_child(_drawer_panel)

	var drawer_root := VBoxContainer.new()
	drawer_root.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	drawer_root.size_flags_vertical = Control.SIZE_EXPAND_FILL
	drawer_root.add_theme_constant_override("separation", 7)
	_drawer_panel.add_child(drawer_root)

	var dhdr_wrap := PanelContainer.new()
	dhdr_wrap.add_theme_stylebox_override("panel", DesignTokens.make_backdrop_frame(10, 5))
	DesignTokens.attach_chamfer_header(dhdr_wrap, DesignTokens.BG_RECESSED, DesignTokens.BORDER_HOVER, 9.0)
	drawer_root.add_child(dhdr_wrap)

	var dhdr := HBoxContainer.new()
	dhdr.add_theme_constant_override("separation", 8)
	dhdr_wrap.add_child(dhdr)

	var dtitle := Label.new()
	dtitle.text = "ШТАБ УПРАВЛЕНИЯ"
	DesignTokens.apply_display(dtitle, 13, true, DesignTokens.ACCENT_AMBER)
	dtitle.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	dhdr.add_child(dtitle)

	var dclose := Button.new()
	dclose.icon = IconLibrary.get_icon("close")
	dclose.custom_minimum_size = Vector2(26, 24)
	dclose.tooltip_text = "Свернуть панель"
	DesignTokens.style_button(dclose, "ghost", 3, 2)
	dclose.pressed.connect(func(): _set_drawer_open(false))
	dhdr.add_child(dclose)

	_drawer_tabs = TabContainer.new()
	_drawer_tabs.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_drawer_tabs.size_flags_vertical = Control.SIZE_EXPAND_FILL
	_drawer_tabs.custom_minimum_size = Vector2(420, 380)
	_drawer_tabs.tab_changed.connect(func(_i):
		_update_rail_active_indicator()
		_force_refresh_active_tab()
	)
	drawer_root.add_child(_drawer_tabs)

	_build_economy_tab()
	_build_research_tab()
	_build_military_mobilization_tab()
	_build_diplomacy_tab()
	_build_saves_net_tab()

	# ==================== BOTTOM TACTICAL BAR (COMPACT MODES + STATUS + DOCKED LOG) ====================
	_bot_bar = PanelContainer.new()
	_bot_bar.name = "BottomBar"
	_bot_bar.anchor_left = 0.0
	_bot_bar.anchor_right = 1.0
	_bot_bar.anchor_top = 1.0
	_bot_bar.anchor_bottom = 1.0
	_bot_bar.offset_left = 0
	_bot_bar.offset_right = 0
	_bot_bar.offset_top = -42
	_bot_bar.offset_bottom = 0
	_bot_bar.clip_contents = true
	_bot_bar.add_theme_stylebox_override("panel", DesignTokens.make_backdrop_frame(8, 4))
	DesignTokens.attach_matte_grain(_bot_bar, Vector4(0, 1, 0, 0), 0.94)
	add_child(_bot_bar)

	_bot_hbox = HBoxContainer.new()
	_bot_hbox.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_bot_hbox.alignment = BoxContainer.ALIGNMENT_CENTER
	_bot_hbox.add_theme_constant_override("separation", 5)
	_bot_bar.add_child(_bot_hbox)
	var bb := _bot_hbox

	var mode_defs := [
		["select", "Выбор", "Выбор", "cursor", "Режим выбора (1): ЛКМ по стране — дипломатия, по отряду — выбор, ПКМ — движение"],
		["army", "Армия", "Армия", "military", "Инструменты армии и ударов (Лассо [2], Стрела [3], Отход, ЯО [5/6])"],
		["build", "Строительство", "Стройка", "bunker", "Строительство баз, укрепрайонов и инфраструктуры"],
		["layers", "Слои карты", "Слои", "layers", "Переключение слоёв карты (Политика, Дипломатия, Рельеф, Бункеры)"],
		["deal", "Обмен землями", "Обмен", "deal", "Конструктор территориальных сделок (области, города, техника, технологии)"],
		["diplomacy", "Дипломатия", "Дипло", "diplomacy", "Открыть справочник стран и дипломатию"],
	]
	for md in mode_defs:
		var mkey: String = str(md[0])
		var mb := Button.new()
		mb.text = str(md[1])
		mb.icon = IconLibrary.get_icon(str(md[3]))
		mb.tooltip_text = str(md[4])
		mb.custom_minimum_size = Vector2(0, 28)
		DesignTokens.style_button(mb, "recessed", 8, 2)
		DesignTokens.apply_ui(mb, 12, "medium", DesignTokens.TEXT_PRIMARY)
		mb.pressed.connect(func():
			_on_bottom_mode_clicked(mkey)
			AudioSynth.play_click()
		)
		bb.add_child(mb)
		_bot_mode_btns[mkey] = mb
		_bot_tool_btns.append({"btn": mb, "wide": str(md[1]), "short": str(md[2])})
		if mkey == "deal":
			_deal_tool_btn = mb

	bb.add_child(VSeparator.new())

	# Recessed status/hover readout cleanly integrated inside BottomBar (never clips!)
	_hover_cell = PanelContainer.new()
	_hover_cell.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_hover_cell.custom_minimum_size = Vector2(120, 28)
	_hover_cell.add_theme_stylebox_override("panel", DesignTokens.make_recessed_cell(8, 3))
	bb.add_child(_hover_cell)

	var hp_hb := HBoxContainer.new()
	hp_hb.add_theme_constant_override("separation", 7)
	hp_hb.alignment = BoxContainer.ALIGNMENT_CENTER
	hp_hb.mouse_filter = Control.MOUSE_FILTER_IGNORE
	_hover_cell.add_child(hp_hb)

	_tool_lbl = Label.new()
	_tool_lbl.text = "Выбор"
	DesignTokens.apply_mono(_tool_lbl, 11, true, DesignTokens.ACCENT_AMBER)
	_tool_lbl.mouse_filter = Control.MOUSE_FILTER_IGNORE
	hp_hb.add_child(_tool_lbl)

	var hp_sep := VSeparator.new()
	hp_sep.mouse_filter = Control.MOUSE_FILTER_IGNORE
	hp_hb.add_child(hp_sep)

	_hover_lbl = DesignTokens.make_ellipsis_label("ЛКМ по стране — дипломатия", 11, DesignTokens.TEXT_SECONDARY, true)
	_hover_lbl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_hover_lbl.mouse_filter = Control.MOUSE_FILTER_IGNORE
	hp_hb.add_child(_hover_lbl)

	# Quiet docked HQ Event Log button integrated into bottom-right HUD frame (NO floating yellow pill!)
	_ev_dock_btn = Button.new()
	_ev_dock_btn.name = "EventLogDockButton"
	_ev_dock_btn.custom_minimum_size = Vector2(110, 28)
	_ev_dock_btn.tooltip_text = "Открыть или свернуть журнал «Сводка штаба»"
	DesignTokens.style_button(_ev_dock_btn, "recessed", 7, 2)
	_ev_dock_btn.pressed.connect(func():
		_set_event_feed_collapsed(not _ev_collapsed)
		AudioSynth.play_click()
	)
	bb.add_child(_ev_dock_btn)

	var evd_hb := HBoxContainer.new()
	evd_hb.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	evd_hb.offset_left = 7
	evd_hb.offset_right = -7
	evd_hb.alignment = BoxContainer.ALIGNMENT_CENTER
	evd_hb.add_theme_constant_override("separation", 5)
	evd_hb.mouse_filter = Control.MOUSE_FILTER_IGNORE
	_ev_dock_btn.add_child(evd_hb)

	var evd_ic := TextureRect.new()
	evd_ic.texture = IconLibrary.get_icon("log_feed")
	evd_ic.custom_minimum_size = Vector2(14, 14)
	evd_ic.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
	evd_ic.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
	evd_ic.modulate = DesignTokens.TEXT_SECONDARY
	evd_ic.mouse_filter = Control.MOUSE_FILTER_IGNORE
	evd_hb.add_child(evd_ic)

	var evd_txt := Label.new()
	evd_txt.text = "Сводка"
	DesignTokens.apply_ui(evd_txt, 11, "medium", DesignTokens.TEXT_PRIMARY)
	evd_txt.mouse_filter = Control.MOUSE_FILTER_IGNORE
	evd_hb.add_child(evd_txt)

	_ev_dock_dot = ColorRect.new()
	_ev_dock_dot.color = DesignTokens.ACCENT_AMBER
	_ev_dock_dot.custom_minimum_size = Vector2(6, 6)
	_ev_dock_dot.size_flags_vertical = Control.SIZE_SHRINK_CENTER
	_ev_dock_dot.visible = false
	_ev_dock_dot.mouse_filter = Control.MOUSE_FILTER_IGNORE
	evd_hb.add_child(_ev_dock_dot)

	_ev_dock_count_lbl = Label.new()
	_ev_dock_count_lbl.text = "0"
	DesignTokens.apply_mono(_ev_dock_count_lbl, 11, true, DesignTokens.TEXT_SECONDARY)
	_ev_dock_count_lbl.mouse_filter = Control.MOUSE_FILTER_IGNORE
	evd_hb.add_child(_ev_dock_count_lbl)

	# ==================== CONTEXTUAL SLIDE-UP SUB-BAR ABOVE BOTTOMBAR ====================
	_ctx_bar = PanelContainer.new()
	_ctx_bar.name = "ContextualSubBar"
	_ctx_bar.set_anchors_and_offsets_preset(Control.PRESET_BOTTOM_LEFT)
	_ctx_bar.offset_left = 54
	_ctx_bar.offset_top = -86
	_ctx_bar.offset_right = 760
	_ctx_bar.offset_bottom = -48
	_ctx_bar.visible = false
	_ctx_bar.mouse_filter = Control.MOUSE_FILTER_STOP
	_ctx_bar.add_theme_stylebox_override("panel", DesignTokens.make_backdrop_frame(8, 4))
	DesignTokens.attach_glass_blur(_ctx_bar, 0.84, 1.6, DesignTokens.BORDER_HOVER, true)
	add_child(_ctx_bar)

	var ctx_accent := ColorRect.new()
	ctx_accent.color = DesignTokens.ACCENT_AMBER
	ctx_accent.custom_minimum_size = Vector2(2, 24)
	ctx_accent.size_flags_vertical = Control.SIZE_EXPAND_FILL
	ctx_accent.mouse_filter = Control.MOUSE_FILTER_IGNORE

	_ctx_hbox = HBoxContainer.new()
	_ctx_hbox.add_theme_constant_override("separation", 6)
	_ctx_hbox.alignment = BoxContainer.ALIGNMENT_CENTER
	_ctx_bar.add_child(_ctx_hbox)
	_ctx_hbox.add_child(ctx_accent)

	# Sub-row A: Army operations (appears on "Армия" or unit selection)
	_ctx_army_row = HBoxContainer.new()
	_ctx_army_row.add_theme_constant_override("separation", 4)
	_ctx_army_row.visible = false
	_ctx_hbox.add_child(_ctx_army_row)

	var army_tools := [
		["Лассо (захват)", "lasso_poly", "lasso", "amber", "Обвести зону врага (2)"],
		["Стрела удара", "lasso_arrow", "arrow", "normal", "Направление прорыва (3)"],
		["Сброс лассо", "clear_lasso", "close", "normal", "Очистить план наступления"],
		["Отход / На базу", "retreat_base", "retreat", "steel", "Отвести выделенные дивизии в ближайшую базу"],
		["Такт. ЯО", "nuke_tac", "nuke", "danger", "Тактический ядерный удар (5)"],
		["Страт. МБР", "nuke_strat", "nuke", "danger", "Стратегическая МБР (6)"],
	]
	for at in army_tools:
		var ab := Button.new()
		ab.text = str(at[0])
		ab.icon = IconLibrary.get_icon(str(at[2]))
		ab.tooltip_text = str(at[4])
		ab.custom_minimum_size = Vector2(0, 26)
		DesignTokens.style_button(ab, str(at[3]), 7, 2)
		DesignTokens.apply_ui(ab, 11, "medium", DesignTokens.TEXT_PRIMARY)
		var acode: String = str(at[1])
		ab.pressed.connect(func():
			if acode == "clear_lasso":
				_hide_lasso_planner(false)
				GameBridge.submit_command({"action": "clear_lasso"})
				if map_ctrl:
					map_ctrl.cancel_draft_lasso()
					map_ctrl.set_tool_mode("select")
			elif acode == "retreat_base":
				_on_send_selected_to_nearest_base()
			elif map_ctrl:
				_hide_lasso_planner(false)
				map_ctrl.set_tool_mode(acode)
			AudioSynth.play_click()
		)
		_ctx_army_row.add_child(ab)

	_ctx_sel_hint_lbl = Label.new()
	_ctx_sel_hint_lbl.text = ""
	DesignTokens.apply_mono(_ctx_sel_hint_lbl, 10, true, DesignTokens.ACCENT_AMBER)
	_ctx_army_row.add_child(_ctx_sel_hint_lbl)

	# Sub-row B: Construction shortcuts
	_ctx_build_row = HBoxContainer.new()
	_ctx_build_row.add_theme_constant_override("separation", 4)
	_ctx_build_row.visible = false
	_ctx_hbox.add_child(_ctx_build_row)

	_base_tool_btn = Button.new()
	_base_tool_btn.text = "Военная база"
	_base_tool_btn.icon = IconLibrary.get_icon("base")
	_base_tool_btn.tooltip_text = "Построить военную базу на карте (320 казны, 35 стали)"
	_base_tool_btn.custom_minimum_size = Vector2(0, 26)
	DesignTokens.style_button(_base_tool_btn, "steel", 7, 2)
	DesignTokens.apply_ui(_base_tool_btn, 11, "medium", Color("#D7E6EC"))
	_base_tool_btn.pressed.connect(func():
		_hide_lasso_planner(false)
		if map_ctrl:
			map_ctrl.set_tool_mode("build_base")
		AudioSynth.play_click()
	)
	_ctx_build_row.add_child(_base_tool_btn)

	var quick_builds := [
		["Бункер", "bunker", "bunker", "Заложить Бункер / ДОТ в выбранном регионе"],
		["ПВО / ПРО", "aa_battery", "radar", "Заложить ПВО / ПРО в выбранном регионе"],
		["Гражд. завод", "civ_factory", "factory", "Заложить гражданский завод в выбранном регионе"],
		["Воен. завод", "mil_factory", "military", "Заложить военный завод в выбранном регионе"],
		["Жилые дома", "housing", "housing", "Заложить жилые дома в выбранном регионе"],
		["Инфраструктура", "infrastructure", "economy", "Улучшить инфраструктуру выбранного региона"],
	]
	for qb in quick_builds:
		var qbtn := Button.new()
		qbtn.text = str(qb[0])
		qbtn.icon = IconLibrary.get_icon(str(qb[2]))
		qbtn.tooltip_text = str(qb[3])
		qbtn.custom_minimum_size = Vector2(0, 26)
		DesignTokens.style_button(qbtn, "normal", 7, 2)
		DesignTokens.apply_ui(qbtn, 11, "medium", DesignTokens.TEXT_PRIMARY)
		var bkey: String = str(qb[1])
		qbtn.pressed.connect(func():
			_sync_country_regions(false)
			var rid := _get_selected_eco_region_id()
			if rid > 0:
				GameBridge.submit_command({"action": "build", "region_id": rid, "building": bkey, "count": 1})
				_eco_queue_sig = ""
				_refresh_construction_queue()
				_show_toast("Поставлено в очередь строительства: %s" % str(qb[0]), false)
				AudioSynth.play_click()
		)
		_ctx_build_row.add_child(qbtn)

	var open_eco_btn := Button.new()
	open_eco_btn.text = "Все объекты"
	open_eco_btn.icon = IconLibrary.get_icon("economy")
	open_eco_btn.custom_minimum_size = Vector2(0, 26)
	DesignTokens.style_button(open_eco_btn, "amber", 7, 2)
	DesignTokens.apply_ui(open_eco_btn, 11, "medium", DesignTokens.TEXT_BRIGHT)
	open_eco_btn.pressed.connect(func():
		_drawer_tabs.current_tab = 0
		_set_drawer_open(true)
		_force_refresh_active_tab()
		AudioSynth.play_click()
	)
	_ctx_build_row.add_child(open_eco_btn)

	# Sub-row C: Map Layers
	_ctx_layers_row = HBoxContainer.new()
	_ctx_layers_row.add_theme_constant_override("separation", 4)
	_ctx_layers_row.visible = false
	_ctx_hbox.add_child(_ctx_layers_row)

	var layer_names := [
		["Политическая", "globe"],
		["Дипломатия", "diplomacy"],
		["Рельеф", "layers"],
		["Бункеры и ПВО", "bunker"],
	]
	for i in range(layer_names.size()):
		var lb := Button.new()
		lb.text = str(layer_names[i][0])
		lb.icon = IconLibrary.get_icon(str(layer_names[i][1]))
		lb.custom_minimum_size = Vector2(0, 26)
		DesignTokens.style_button(lb, "amber" if i == 0 else "normal", 8, 2)
		DesignTokens.apply_ui(lb, 11, "medium", DesignTokens.TEXT_PRIMARY)
		var vm := i
		lb.pressed.connect(func():
			_active_map_view = vm
			_update_layer_button_styles()
			if map_ctrl: map_ctrl.set_map_view_mode(vm)
			AudioSynth.play_click()
		)
		_ctx_layers_row.add_child(lb)
		_ctx_layer_btns.append(lb)

	_trade_routes_layer_btn = Button.new()
	_trade_routes_layer_btn.text = "Торговые пути"
	_trade_routes_layer_btn.icon = IconLibrary.get_icon("trade_route")
	_trade_routes_layer_btn.tooltip_text = "Показать или скрыть морские конвои, сухопутные коридоры и трубопроводы"
	_trade_routes_layer_btn.custom_minimum_size = Vector2(0, 26)
	DesignTokens.style_button(_trade_routes_layer_btn, "steel", 8, 2)
	DesignTokens.apply_ui(_trade_routes_layer_btn, 11, "medium", DesignTokens.TEXT_PRIMARY)
	_trade_routes_layer_btn.pressed.connect(func():
		if GameBridge.sim != null:
			var cur: bool = bool(GameBridge.sim.call("get_show_trade_routes_layer"))
			GameBridge.sim.call("set_show_trade_routes_layer", not cur)
			DesignTokens.style_button(_trade_routes_layer_btn, "steel" if not cur else "normal", 8, 2)
			AudioSynth.play_click()
	)
	_ctx_layers_row.add_child(_trade_routes_layer_btn)

	_update_bottom_mode_styles()

	# ==================== SLIDE-UP GROUPED HQ EVENT LOG (STARTS COLLAPSED) ====================
	_ev_panel = PanelContainer.new()
	_ev_panel.name = "EventLogPanel"
	_ev_panel.set_anchors_and_offsets_preset(Control.PRESET_BOTTOM_RIGHT)
	_ev_panel.offset_left = -460
	_ev_panel.offset_top = -310
	_ev_panel.offset_right = -10
	_ev_panel.offset_bottom = -48
	_ev_panel.visible = false
	_ev_panel.mouse_filter = Control.MOUSE_FILTER_STOP
	_ev_panel.add_theme_stylebox_override("panel", DesignTokens.make_backdrop_frame(10, 8))
	DesignTokens.attach_glass_blur(_ev_panel, 0.84, 1.85, DesignTokens.BORDER_GRID, true)
	DesignTokens.attach_corner_ticks(_ev_panel, DesignTokens.BORDER_HOVER, 8.0, 1.5)
	add_child(_ev_panel)

	var ev_vb := VBoxContainer.new()
	ev_vb.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	ev_vb.size_flags_vertical = Control.SIZE_EXPAND_FILL
	ev_vb.add_theme_constant_override("separation", 6)
	_ev_panel.add_child(ev_vb)

	var ev_hdr_row := HBoxContainer.new()
	ev_hdr_row.add_theme_constant_override("separation", 4)
	ev_vb.add_child(ev_hdr_row)

	var ev_hdr := Label.new()
	ev_hdr.text = "СВОДКА ШТАБА"
	DesignTokens.apply_display(ev_hdr, 12, true, DesignTokens.ACCENT_AMBER)
	ev_hdr.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	ev_hdr_row.add_child(ev_hdr)

	var ev_read_btn := Button.new()
	ev_read_btn.text = "Прочитать всё"
	ev_read_btn.icon = IconLibrary.get_icon("check_all")
	ev_read_btn.custom_minimum_size = Vector2(0, 24)
	DesignTokens.style_button(ev_read_btn, "recessed", 6, 2)
	DesignTokens.apply_ui(ev_read_btn, 10, "medium", DesignTokens.TEXT_PRIMARY)
	ev_read_btn.pressed.connect(func():
		_mark_all_events_read()
		AudioSynth.play_click()
	)
	ev_hdr_row.add_child(ev_read_btn)

	var ev_fold_btn := Button.new()
	ev_fold_btn.icon = IconLibrary.get_icon("collapse")
	ev_fold_btn.custom_minimum_size = Vector2(24, 24)
	ev_fold_btn.tooltip_text = "Свернуть журнал сводки"
	DesignTokens.style_button(ev_fold_btn, "ghost", 3, 2)
	ev_fold_btn.pressed.connect(func():
		_set_event_feed_collapsed(true)
		AudioSynth.play_click()
	)
	ev_hdr_row.add_child(ev_fold_btn)

	# Event Log Tabs: Все | Война | Экономика | Дипломатия
	var ev_tabs_row := HBoxContainer.new()
	ev_tabs_row.add_theme_constant_override("separation", 4)
	ev_vb.add_child(ev_tabs_row)

	var filter_defs := [
		["all", "Все"],
		["wars", "Война"],
		["economy", "Экономика"],
		["diplomacy", "Дипломатия"],
	]
	for fd in filter_defs:
		var fk: String = str(fd[0])
		var fb := Button.new()
		fb.text = str(fd[1])
		fb.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		fb.custom_minimum_size = Vector2(0, 24)
		DesignTokens.apply_ui(fb, 11, "medium", DesignTokens.TEXT_PRIMARY)
		fb.pressed.connect(func():
			_set_event_filter(fk)
			AudioSynth.play_click()
		)
		ev_tabs_row.add_child(fb)
		_ev_filter_btns[fk] = fb

	_ev_aid_box = VBoxContainer.new()
	_ev_aid_box.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_ev_aid_box.add_theme_constant_override("separation", 4)
	_ev_aid_box.visible = false
	ev_vb.add_child(_ev_aid_box)

	var ev_scroll := ScrollContainer.new()
	ev_scroll.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	ev_scroll.size_flags_vertical = Control.SIZE_EXPAND_FILL
	ev_scroll.horizontal_scroll_mode = ScrollContainer.SCROLL_MODE_DISABLED
	ev_vb.add_child(ev_scroll)

	_ev_list_box = VBoxContainer.new()
	_ev_list_box.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_ev_list_box.add_theme_constant_override("separation", 4)
	ev_scroll.add_child(_ev_list_box)

	_ev_empty_lbl = Label.new()
	_ev_empty_lbl.text = "Записей в выбранной категории пока нет."
	_ev_empty_lbl.autowrap_mode = TextServer.AUTOWRAP_WORD
	DesignTokens.apply_ui(_ev_empty_lbl, 11, "regular", DesignTokens.TEXT_SECONDARY)
	_ev_list_box.add_child(_ev_empty_lbl)

	_update_event_filter_styles()
	_update_collapsed_pill_visual()

	# ==================== CORPS STACK / AIRBASE WING INSPECTOR POPUP ====================
	_stack_panel = PanelContainer.new()
	_stack_panel.set_anchors_and_offsets_preset(Control.PRESET_BOTTOM_LEFT)
	_stack_panel.offset_left = 54
	_stack_panel.offset_top = -346
	_stack_panel.offset_right = 354
	_stack_panel.offset_bottom = -92
	_stack_panel.visible = false
	_stack_panel.mouse_filter = Control.MOUSE_FILTER_STOP
	_stack_panel.add_theme_stylebox_override("panel", DesignTokens.make_backdrop_frame(10, 8))
	DesignTokens.attach_glass_blur(_stack_panel, 0.84, 1.8, DesignTokens.BORDER_HOVER, true)
	DesignTokens.attach_corner_ticks(_stack_panel, DesignTokens.ACCENT_AMBER, 8.0, 1.5)
	add_child(_stack_panel)

	var st_vb := VBoxContainer.new()
	st_vb.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	st_vb.size_flags_vertical = Control.SIZE_EXPAND_FILL
	st_vb.add_theme_constant_override("separation", 5)
	_stack_panel.add_child(st_vb)

	var st_hdr := HBoxContainer.new()
	st_hdr.add_theme_constant_override("separation", 6)
	st_vb.add_child(st_hdr)

	_stack_title_lbl = Label.new()
	_stack_title_lbl.text = "КОРПУС"
	_stack_title_lbl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	DesignTokens.apply_display(_stack_title_lbl, 12, true, DesignTokens.ACCENT_AMBER)
	st_hdr.add_child(_stack_title_lbl)

	var st_all_btn := Button.new()
	st_all_btn.text = "Все"
	st_all_btn.tooltip_text = "Выделить все соединения в этом стеке"
	DesignTokens.style_button(st_all_btn, "amber", 6, 2)
	DesignTokens.apply_ui(st_all_btn, 10, "semibold", DesignTokens.TEXT_BRIGHT)
	st_all_btn.pressed.connect(func():
		if map_ctrl != null and not _stack_cur_units.is_empty():
			var all_ids: Array[int] = []
			for su in _stack_cur_units:
				all_ids.append(int(su["id"]))
			map_ctrl.select_unit_group(all_ids)
			AudioSynth.play_click()
	)
	st_hdr.add_child(st_all_btn)

	var st_close := Button.new()
	st_close.icon = IconLibrary.get_icon("close")
	st_close.custom_minimum_size = Vector2(24, 24)
	DesignTokens.style_button(st_close, "ghost", 2, 2)
	st_close.pressed.connect(func(): _stack_panel.visible = false)
	st_hdr.add_child(st_close)

	_stack_hint_lbl = Label.new()
	_stack_hint_lbl.text = "ПКМ по карте — переместить выделенные войска"
	DesignTokens.apply_ui(_stack_hint_lbl, 10, "regular", DesignTokens.TEXT_SECONDARY)
	st_vb.add_child(_stack_hint_lbl)

	var st_scroll := ScrollContainer.new()
	st_scroll.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	st_scroll.size_flags_vertical = Control.SIZE_EXPAND_FILL
	st_scroll.horizontal_scroll_mode = ScrollContainer.SCROLL_MODE_DISABLED
	st_vb.add_child(st_scroll)

	_stack_list_box = VBoxContainer.new()
	_stack_list_box.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_stack_list_box.add_theme_constant_override("separation", 4)
	st_scroll.add_child(_stack_list_box)

	# ==================== OWN CITY / REGION CARD (FROSTED GLASS + RECESSED SLOTS) ====================
	_city_card_panel = PanelContainer.new()
	_city_card_panel.set_anchors_and_offsets_preset(Control.PRESET_TOP_RIGHT)
	_city_card_panel.offset_left = -384
	_city_card_panel.offset_right = -10
	_city_card_panel.offset_top = 50
	_city_card_panel.offset_bottom = 410
	_city_card_panel.visible = false
	_city_card_panel.mouse_filter = Control.MOUSE_FILTER_STOP
	_city_card_panel.add_theme_stylebox_override("panel", DesignTokens.make_backdrop_frame(12, 10))
	DesignTokens.attach_glass_blur(_city_card_panel, 0.84, 1.85, DesignTokens.BORDER_GRID, true)
	DesignTokens.attach_corner_ticks(_city_card_panel, DesignTokens.BORDER_HOVER, 9.0, 1.5)
	add_child(_city_card_panel)

	var cc_vb := VBoxContainer.new()
	cc_vb.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	cc_vb.size_flags_vertical = Control.SIZE_EXPAND_FILL
	cc_vb.add_theme_constant_override("separation", 7)
	_city_card_panel.add_child(cc_vb)

	var cc_hdr := HBoxContainer.new()
	cc_hdr.add_theme_constant_override("separation", 8)
	cc_vb.add_child(cc_hdr)

	var cc_ic := TextureRect.new()
	cc_ic.texture = IconLibrary.get_icon("city")
	cc_ic.custom_minimum_size = Vector2(18, 18)
	cc_ic.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
	cc_ic.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
	cc_ic.modulate = DesignTokens.ACCENT_AMBER
	cc_hdr.add_child(cc_ic)

	var cc_titles := VBoxContainer.new()
	cc_titles.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	cc_titles.add_theme_constant_override("separation", 1)
	cc_hdr.add_child(cc_titles)

	_city_card_title_lbl = DesignTokens.make_ellipsis_label("Город", 14, DesignTokens.TEXT_PRIMARY)
	DesignTokens.apply_display(_city_card_title_lbl, 14, true, DesignTokens.TEXT_PRIMARY)
	cc_titles.add_child(_city_card_title_lbl)

	_city_card_sub_lbl = DesignTokens.make_ellipsis_label("", 10, DesignTokens.TEXT_SECONDARY)
	cc_titles.add_child(_city_card_sub_lbl)

	var cc_close := Button.new()
	cc_close.icon = IconLibrary.get_icon("close")
	cc_close.custom_minimum_size = Vector2(24, 24)
	DesignTokens.style_button(cc_close, "ghost", 2, 2)
	cc_close.pressed.connect(func(): _city_card_panel.visible = false)
	cc_hdr.add_child(cc_close)

	_city_card_pop_lbl = Label.new()
	DesignTokens.apply_mono(_city_card_pop_lbl, 11, false, DesignTokens.ACCENT_GREEN)
	cc_vb.add_child(_city_card_pop_lbl)

	var slots_cap := Label.new()
	slots_cap.text = "ПОСТРОЕННЫЕ ОБЪЕКТЫ И УКРЕПЛЕНИЯ"
	DesignTokens.apply_display(slots_cap, 10, true, DesignTokens.TEXT_SECONDARY)
	cc_vb.add_child(slots_cap)

	_city_card_slots_grid = GridContainer.new()
	_city_card_slots_grid.columns = 2
	_city_card_slots_grid.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_city_card_slots_grid.size_flags_vertical = Control.SIZE_EXPAND_FILL
	_city_card_slots_grid.add_theme_constant_override("h_separation", 6)
	_city_card_slots_grid.add_theme_constant_override("v_separation", 5)
	cc_vb.add_child(_city_card_slots_grid)

	var cc_btns := HBoxContainer.new()
	cc_btns.add_theme_constant_override("separation", 6)
	cc_vb.add_child(cc_btns)

	var cc_build_btn := Button.new()
	cc_build_btn.text = "Строить здесь"
	cc_build_btn.icon = IconLibrary.get_icon("factory")
	cc_build_btn.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	DesignTokens.style_button(cc_build_btn, "sage", 8, 5)
	DesignTokens.apply_ui(cc_build_btn, 11, "semibold", Color("#DCE8DC"))
	cc_build_btn.pressed.connect(func():
		var idx := _eco_region_ids.find(_city_card_rid)
		if idx >= 0 and _eco_region_opt != null:
			_eco_region_opt.selected = idx
		_drawer_tabs.current_tab = 0
		_set_drawer_open(true)
		_force_refresh_active_tab()
		AudioSynth.play_click()
	)
	cc_btns.add_child(cc_build_btn)

	var cc_spawn_btn := Button.new()
	cc_spawn_btn.text = "Спавн войск"
	cc_spawn_btn.icon = IconLibrary.get_icon("military")
	cc_spawn_btn.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	DesignTokens.style_button(cc_spawn_btn, "amber", 8, 5)
	DesignTokens.apply_ui(cc_spawn_btn, 11, "semibold", DesignTokens.TEXT_BRIGHT)
	cc_spawn_btn.pressed.connect(func():
		_selected_spawn_id = _city_card_rid
		_sync_country_regions(false)
		var sidx := _mil_spawn_ids.find(_city_card_rid)
		if sidx >= 0 and _mil_spawn_opt != null:
			_mil_spawn_opt.selected = sidx
		_drawer_tabs.current_tab = 2
		_set_drawer_open(true)
		_force_refresh_active_tab()
		AudioSynth.play_click()
	)
	cc_btns.add_child(cc_spawn_btn)

	# ==================== COMPACT LASSO FORCE-COUNT PLANNER ====================
	_lasso_panel = PanelContainer.new()
	_lasso_panel.anchor_left = 0.5
	_lasso_panel.anchor_right = 0.5
	_lasso_panel.anchor_top = 1.0
	_lasso_panel.anchor_bottom = 1.0
	_lasso_panel.offset_left = -240
	_lasso_panel.offset_right = 240
	_lasso_panel.offset_top = -226
	_lasso_panel.offset_bottom = -92
	_lasso_panel.visible = false
	_lasso_panel.mouse_filter = Control.MOUSE_FILTER_STOP
	_lasso_panel.add_theme_stylebox_override("panel", DesignTokens.make_backdrop_frame(12, 9))
	DesignTokens.attach_glass_blur(_lasso_panel, 0.86, 1.85, DesignTokens.ACCENT_AMBER, true)
	DesignTokens.attach_corner_ticks(_lasso_panel, DesignTokens.ACCENT_AMBER, 9.0, 1.5)
	add_child(_lasso_panel)

	var lp_vb := VBoxContainer.new()
	lp_vb.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	lp_vb.add_theme_constant_override("separation", 6)
	_lasso_panel.add_child(lp_vb)

	var lp_hdr := HBoxContainer.new()
	lp_hdr.add_theme_constant_override("separation", 7)
	lp_vb.add_child(lp_hdr)

	var lp_ic := TextureRect.new()
	lp_ic.texture = IconLibrary.get_icon("lasso")
	lp_ic.custom_minimum_size = Vector2(15, 15)
	lp_ic.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
	lp_ic.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
	lp_ic.modulate = DesignTokens.ACCENT_AMBER
	lp_hdr.add_child(lp_ic)

	var lp_title := Label.new()
	lp_title.text = "ПЛАН НАСТУПЛЕНИЯ"
	DesignTokens.apply_display(lp_title, 12, true, DesignTokens.ACCENT_AMBER)
	lp_hdr.add_child(lp_title)

	_lasso_target_lbl = DesignTokens.make_ellipsis_label("", 11, DesignTokens.ACCENT_RED, false, "semibold")
	_lasso_target_lbl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	lp_hdr.add_child(_lasso_target_lbl)

	var lp_close := Button.new()
	lp_close.icon = IconLibrary.get_icon("close")
	lp_close.custom_minimum_size = Vector2(24, 24)
	DesignTokens.style_button(lp_close, "ghost", 2, 2)
	lp_close.pressed.connect(func():
		_hide_lasso_planner(true)
		AudioSynth.play_click()
	)
	lp_hdr.add_child(lp_close)

	var lp_stat_row := HBoxContainer.new()
	lp_stat_row.add_theme_constant_override("separation", 8)
	lp_vb.add_child(lp_stat_row)

	_lasso_avail_lbl = Label.new()
	_lasso_avail_lbl.text = "Доступно рядом: 0 див."
	_lasso_avail_lbl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	DesignTokens.apply_mono(_lasso_avail_lbl, 11, false, DesignTokens.TEXT_SECONDARY)
	lp_stat_row.add_child(_lasso_avail_lbl)

	_lasso_chosen_lbl = Label.new()
	_lasso_chosen_lbl.text = "Отправить: 0 див."
	DesignTokens.apply_mono(_lasso_chosen_lbl, 11, true, DesignTokens.ACCENT_AMBER)
	lp_stat_row.add_child(_lasso_chosen_lbl)

	var lp_ctl_row := HBoxContainer.new()
	lp_ctl_row.add_theme_constant_override("separation", 5)
	lp_vb.add_child(lp_ctl_row)

	_lasso_slider = HSlider.new()
	_lasso_slider.min_value = 1.0
	_lasso_slider.max_value = 1.0
	_lasso_slider.step = 1.0
	_lasso_slider.value = 1.0
	_lasso_slider.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_lasso_slider.value_changed.connect(_on_lasso_slider_changed)
	lp_ctl_row.add_child(_lasso_slider)

	for pct_def in [[0.25, "25%"], [0.50, "50%"], [1.00, "100%"]]:
		var pb := Button.new()
		pb.text = str(pct_def[1])
		pb.custom_minimum_size = Vector2(42, 24)
		DesignTokens.style_button(pb, "recessed", 4, 2)
		DesignTokens.apply_mono(pb, 10, true, DesignTokens.TEXT_PRIMARY)
		var frac: float = float(pct_def[0])
		pb.pressed.connect(func():
			_set_lasso_force_fraction(frac)
			AudioSynth.play_click()
		)
		lp_ctl_row.add_child(pb)

	var lp_btns := HBoxContainer.new()
	lp_btns.add_theme_constant_override("separation", 8)
	lp_vb.add_child(lp_btns)

	_lasso_launch_btn = Button.new()
	_lasso_launch_btn.text = "НАЧАТЬ НАСТУПЛЕНИЕ"
	_lasso_launch_btn.icon = IconLibrary.get_icon("military")
	_lasso_launch_btn.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_lasso_launch_btn.custom_minimum_size = Vector2(0, 32)
	DesignTokens.style_chamfer_cta(_lasso_launch_btn, "danger", 8.0, 12, 4)
	_lasso_launch_btn.add_theme_font_size_override("font_size", 12)
	_lasso_launch_btn.pressed.connect(_on_lasso_launch_pressed)
	lp_btns.add_child(_lasso_launch_btn)

	var lp_cancel := Button.new()
	lp_cancel.text = "Отмена"
	lp_cancel.custom_minimum_size = Vector2(88, 32)
	DesignTokens.style_button(lp_cancel, "normal", 8, 4)
	lp_cancel.pressed.connect(func():
		_hide_lasso_planner(true)
		AudioSynth.play_click()
	)
	lp_btns.add_child(lp_cancel)

	# ==================== BOTTOM SELECTED-ARMY SUMMARY BAR ====================
	_sel_bar_panel = PanelContainer.new()
	_sel_bar_panel.anchor_left = 0.5
	_sel_bar_panel.anchor_right = 0.5
	_sel_bar_panel.anchor_top = 1.0
	_sel_bar_panel.anchor_bottom = 1.0
	_sel_bar_panel.offset_left = -275
	_sel_bar_panel.offset_right = 275
	_sel_bar_panel.offset_top = -156
	_sel_bar_panel.offset_bottom = -92
	_sel_bar_panel.visible = false
	_sel_bar_panel.mouse_filter = Control.MOUSE_FILTER_STOP
	_sel_bar_panel.add_theme_stylebox_override("panel", DesignTokens.make_backdrop_frame(10, 7))
	DesignTokens.attach_glass_blur(_sel_bar_panel, 0.85, 1.75, DesignTokens.BORDER_HOVER, true)
	DesignTokens.attach_corner_ticks(_sel_bar_panel, DesignTokens.ACCENT_AMBER, 7.0, 1.5)
	add_child(_sel_bar_panel)

	var sb_vb := VBoxContainer.new()
	sb_vb.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	sb_vb.add_theme_constant_override("separation", 5)
	_sel_bar_panel.add_child(sb_vb)

	var sb_top := HBoxContainer.new()
	sb_top.add_theme_constant_override("separation", 8)
	sb_vb.add_child(sb_top)

	var sb_ic := TextureRect.new()
	sb_ic.texture = IconLibrary.get_icon("shield")
	sb_ic.custom_minimum_size = Vector2(15, 15)
	sb_ic.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
	sb_ic.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
	sb_ic.modulate = DesignTokens.ACCENT_AMBER
	sb_top.add_child(sb_ic)

	_sel_title_lbl = Label.new()
	_sel_title_lbl.text = "ВЫДЕЛЕНО: 0 див."
	DesignTokens.apply_mono(_sel_title_lbl, 11, true, DesignTokens.ACCENT_AMBER)
	sb_top.add_child(_sel_title_lbl)

	_sel_branches_lbl = DesignTokens.make_ellipsis_label("", 11, DesignTokens.TEXT_PRIMARY)
	_sel_branches_lbl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	sb_top.add_child(_sel_branches_lbl)

	_sel_stats_lbl = Label.new()
	DesignTokens.apply_mono(_sel_stats_lbl, 11, true, DesignTokens.ACCENT_GREEN)
	sb_top.add_child(_sel_stats_lbl)

	var sb_bot := HBoxContainer.new()
	sb_bot.add_theme_constant_override("separation", 5)
	sb_vb.add_child(sb_bot)

	_sel_hint_lbl = DesignTokens.make_ellipsis_label("ПКМ по карте — перебросить весь отряд строем", 10, DesignTokens.TEXT_SECONDARY)
	_sel_hint_lbl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	sb_bot.add_child(_sel_hint_lbl)

	var sb_stop_btn := Button.new()
	sb_stop_btn.text = "Стоп / Удерживать"
	sb_stop_btn.icon = IconLibrary.get_icon("pause")
	sb_stop_btn.custom_minimum_size = Vector2(0, 24)
	DesignTokens.style_button(sb_stop_btn, "amber", 7, 2)
	DesignTokens.apply_ui(sb_stop_btn, 10, "semibold", DesignTokens.TEXT_BRIGHT)
	sb_stop_btn.pressed.connect(_on_stop_selected_units_pressed)
	sb_bot.add_child(sb_stop_btn)

	var sb_base_btn := Button.new()
	sb_base_btn.text = "На базу"
	sb_base_btn.icon = IconLibrary.get_icon("base")
	sb_base_btn.tooltip_text = "Разместить выделенные дивизии в ближайшей построенной военной базе"
	sb_base_btn.custom_minimum_size = Vector2(0, 24)
	DesignTokens.style_button(sb_base_btn, "steel", 7, 2)
	DesignTokens.apply_ui(sb_base_btn, 10, "semibold", Color("#D7E6EC"))
	sb_base_btn.pressed.connect(_on_send_selected_to_nearest_base)
	sb_bot.add_child(sb_base_btn)

	var sb_list_btn := Button.new()
	sb_list_btn.text = "Состав"
	sb_list_btn.custom_minimum_size = Vector2(58, 24)
	DesignTokens.style_button(sb_list_btn, "normal", 6, 2)
	DesignTokens.apply_ui(sb_list_btn, 10, "medium", DesignTokens.TEXT_PRIMARY)
	sb_list_btn.pressed.connect(func():
		if _stack_panel != null:
			if _stack_panel.visible:
				_stack_panel.visible = false
			elif not _sel_cur_units.is_empty():
				_on_unit_stack_clicked(_sel_cur_units, false, Vector2.ZERO)
		AudioSynth.play_click()
	)
	sb_bot.add_child(sb_list_btn)

	_sel_extra_row = HBoxContainer.new()
	_sel_extra_row.add_theme_constant_override("separation", 5)
	_sel_extra_row.visible = false
	sb_vb.add_child(_sel_extra_row)

	var sb_clr := Button.new()
	sb_clr.icon = IconLibrary.get_icon("close")
	sb_clr.tooltip_text = "Снять выделение"
	sb_clr.custom_minimum_size = Vector2(24, 24)
	DesignTokens.style_button(sb_clr, "ghost", 2, 2)
	sb_clr.pressed.connect(func():
		if map_ctrl != null:
			map_ctrl.clear_selection()
		AudioSynth.play_click()
	)
	sb_bot.add_child(sb_clr)

	# ==================== TACTICAL STATUS TOAST ====================
	_toast_panel = PanelContainer.new()
	_toast_panel.anchor_left = 0.5
	_toast_panel.anchor_right = 0.5
	_toast_panel.anchor_top = 0.0
	_toast_panel.anchor_bottom = 0.0
	_toast_panel.offset_left = -250
	_toast_panel.offset_right = 250
	_toast_panel.offset_top = 50
	_toast_panel.offset_bottom = 82
	_toast_panel.visible = false
	_toast_panel.mouse_filter = Control.MOUSE_FILTER_IGNORE
	_toast_panel.add_theme_stylebox_override("panel", DesignTokens.make_flat_edges(DesignTokens.BG_ELEVATED, DesignTokens.ACCENT_AMBER, 3, 1, 1, 1, 1, 12, 6))
	add_child(_toast_panel)

	_toast_lbl = DesignTokens.make_ellipsis_label("", 12, DesignTokens.TEXT_PRIMARY, false, "medium")
	_toast_lbl.horizontal_alignment = HORIZONTAL_ALIGNMENT_CENTER
	_toast_lbl.vertical_alignment = VERTICAL_ALIGNMENT_CENTER
	_toast_lbl.mouse_filter = Control.MOUSE_FILTER_IGNORE
	_toast_panel.add_child(_toast_lbl)


func _on_bottom_mode_clicked(mkey: String) -> void:
	match mkey:
		"select":
			_hide_lasso_planner(false)
			if map_ctrl:
				map_ctrl.set_tool_mode("select")
			_set_contextual_mode("")
		"army":
			_set_contextual_mode("" if _ctx_mode == "army" else "army")
		"build":
			_set_contextual_mode("" if _ctx_mode == "build" else "build")
		"layers":
			_set_contextual_mode("" if _ctx_mode == "layers" else "layers")
		"deal":
			_hide_lasso_planner(false)
			if territory_deal_dlg != null:
				territory_deal_dlg.open_deal(0)
		"diplomacy":
			_toggle_or_switch_drawer(3)
	_update_bottom_mode_styles()


func _set_contextual_mode(mode_key: String) -> void:
	_ctx_mode = mode_key
	if _ctx_bar == null:
		return
	var show_ctx := (mode_key != "")
	_ctx_army_row.visible = (mode_key == "army")
	_ctx_build_row.visible = (mode_key == "build")
	_ctx_layers_row.visible = (mode_key == "layers")
	_update_bottom_mode_styles()
	if show_ctx:
		var was_vis := _ctx_bar.visible
		_ctx_bar.visible = true
		call_deferred("_fit_contextual_bar")
		if not was_vis:
			DesignTokens.animate_shutter_open(_ctx_bar, Vector2(0, 10), 0.13)
	else:
		_ctx_bar.visible = false


func _fit_contextual_bar() -> void:
	if _ctx_bar == null or not _ctx_bar.visible or not is_inside_tree():
		return
	var vp_w := get_viewport_rect().size.x
	var want_w := clampf(_ctx_hbox.get_combined_minimum_size().x + 22.0, 260.0, vp_w - 64.0)
	_ctx_bar.offset_left = 54.0
	_ctx_bar.offset_right = minf(54.0 + want_w, vp_w - 10.0)
	_ctx_bar.offset_bottom = -48.0
	_ctx_bar.offset_top = -86.0


func _update_bottom_mode_styles() -> void:
	for mkey: String in _bot_mode_btns.keys():
		var mb: Button = _bot_mode_btns[mkey]
		var is_active := (mkey == _ctx_mode) or (mkey == "select" and _ctx_mode == "" and _active_tool_mode == "select")
		DesignTokens.style_button(mb, "amber" if is_active else "recessed", 7 if _layout_tier <= 1 else 5, 2)


func _update_layer_button_styles() -> void:
	for i in range(_ctx_layer_btns.size()):
		DesignTokens.style_button(_ctx_layer_btns[i], "amber" if i == _active_map_view else "normal", 8, 2)


func _update_rail_active_indicator() -> void:
	if _rail_indicator == null:
		return
	for i in range(_rail_btns.size()):
		var active := _drawer_open and _drawer_tabs != null and _drawer_tabs.current_tab == i
		DesignTokens.style_button(_rail_btns[i], "amber" if active else "ghost", 4, 4)
	if not _drawer_open or _drawer_tabs == null:
		_rail_indicator.visible = false
		return
	var idx := clampi(_drawer_tabs.current_tab, 0, _rail_btns.size() - 1)
	var target_btn := _rail_btns[idx]
	var target_y := target_btn.position.y + 8.0 + 4.0
	_rail_indicator.visible = true
	if _rail_ind_tween != null and _rail_ind_tween.is_running():
		_rail_ind_tween.kill()
	_rail_ind_tween = create_tween().set_trans(Tween.TRANS_EXPO).set_ease(Tween.EASE_OUT)
	_rail_ind_tween.tween_property(_rail_indicator, "position:y", target_y, 0.13)


func _toggle_or_switch_drawer(tab_idx: int) -> void:
	if _drawer_open and _drawer_tabs.current_tab == tab_idx:
		_set_drawer_open(false)
	else:
		_drawer_tabs.current_tab = tab_idx
		_set_drawer_open(true)
		_force_refresh_active_tab()
	_update_rail_active_indicator()


func _set_drawer_open(open_state: bool) -> void:
	_drawer_open = open_state
	if _drawer_tween != null and _drawer_tween.is_running():
		_drawer_tween.kill()
	_drawer_tween = create_tween().set_trans(Tween.TRANS_EXPO).set_ease(Tween.EASE_OUT)
	if open_state:
		_drawer_panel.visible = true
		_drawer_tween.parallel().tween_property(_drawer_panel, "offset_left", 52.0, 0.145)
		_drawer_tween.parallel().tween_property(_drawer_panel, "offset_right", 52.0 + _drawer_width, 0.145)
	else:
		_drawer_tween.parallel().tween_property(_drawer_panel, "offset_left", -_drawer_width - 16.0, 0.125)
		_drawer_tween.parallel().tween_property(_drawer_panel, "offset_right", -16.0, 0.125)
		_drawer_tween.chain().tween_callback(func():
			if not _drawer_open:
				_drawer_panel.visible = false
		)
	_update_rail_active_indicator()


func _build_economy_tab() -> void:
	var scroll := ScrollContainer.new()
	scroll.name = "Экономика"
	scroll.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	scroll.size_flags_vertical = Control.SIZE_EXPAND_FILL
	scroll.custom_minimum_size = Vector2(410, 420)
	scroll.horizontal_scroll_mode = ScrollContainer.SCROLL_MODE_DISABLED
	_drawer_tabs.add_child(scroll)
	var vb := VBoxContainer.new()
	vb.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	vb.add_theme_constant_override("separation", 7)
	scroll.add_child(vb)

	var open_market_btn := Button.new()
	open_market_btn.text = "Мировой рынок, таблица (118), кредиты и санкции"
	open_market_btn.icon = IconLibrary.get_icon("market")
	open_market_btn.custom_minimum_size = Vector2(0, 32)
	DesignTokens.style_button(open_market_btn, "amber", 10, 5)
	DesignTokens.apply_ui(open_market_btn, 11, "semibold", DesignTokens.TEXT_BRIGHT)
	open_market_btn.pressed.connect(func():
		if economy_trade_dlg != null:
			economy_trade_dlg.open_dialog()
		AudioSynth.play_click()
	)
	vb.add_child(open_market_btn)

	var h1 := Label.new(); h1.text = "ФОРМА ПРАВЛЕНИЯ И ЗАКОНЫ"; DesignTokens.apply_display(h1, 11, true, DesignTokens.ACCENT_AMBER)
	vb.add_child(h1)

	_gov_opt = OptionButton.new()
	for g in GOV_NAMES: _gov_opt.add_item(g)
	_consc_opt = OptionButton.new()
	for c in CONSC_NAMES: _consc_opt.add_item(c)
	_tax_opt = OptionButton.new()
	for t in TAX_NAMES: _tax_opt.add_item(t)
	vb.add_child(_gov_opt)
	vb.add_child(_consc_opt)
	vb.add_child(_tax_opt)

	var apply_law := Button.new()
	apply_law.text = "Применить законы"
	apply_law.icon = IconLibrary.get_icon("check")
	DesignTokens.style_button(apply_law, "amber", 10, 6)
	apply_law.pressed.connect(func():
		GameBridge.submit_command({
			"action": "law_change",
			"gov": GOV_KEYS[clampi(_gov_opt.selected, 0, GOV_KEYS.size() - 1)],
			"conscription": _consc_opt.selected,
			"tax": _tax_opt.selected,
		})
		AudioSynth.play_confirm()
	)
	vb.add_child(apply_law)
	vb.add_child(HSeparator.new())

	var h2 := Label.new(); h2.text = "СТРОИТЕЛЬСТВО В РЕГИОНЕ"; DesignTokens.apply_display(h2, 11, true, DesignTokens.ACCENT_GREEN)
	vb.add_child(h2)

	_eco_region_opt = OptionButton.new()
	_eco_region_opt.item_selected.connect(func(i):
		if _mil_spawn_opt != null and i >= 0 and i < _eco_region_ids.size():
			var sidx := _mil_spawn_ids.find(_eco_region_ids[i])
			if sidx >= 0:
				_mil_spawn_opt.selected = sidx
		_refresh_region_stats()
	)
	vb.add_child(_eco_region_opt)

	var reg_stat_box := PanelContainer.new()
	reg_stat_box.add_theme_stylebox_override("panel", DesignTokens.make_recessed_cell(8, 6))
	vb.add_child(reg_stat_box)

	_eco_region_stats = Label.new()
	_eco_region_stats.autowrap_mode = TextServer.AUTOWRAP_WORD
	DesignTokens.apply_mono(_eco_region_stats, 11, false, DesignTokens.TEXT_PRIMARY)
	reg_stat_box.add_child(_eco_region_stats)

	var house_hint := Label.new()
	house_hint.text = "Жилые дома дают +420 000 мест жилого фонда, ускоряют прирост населения и повышают стабильность."
	house_hint.autowrap_mode = TextServer.AUTOWRAP_WORD
	DesignTokens.apply_ui(house_hint, 10, "regular", DesignTokens.TEXT_SECONDARY)
	vb.add_child(house_hint)

	var grid := GridContainer.new()
	grid.columns = 2
	grid.add_theme_constant_override("h_separation", 6)
	grid.add_theme_constant_override("v_separation", 6)
	vb.add_child(grid)

	var buildings := [
		["Жилые дома (90 | 4 дн.)", "housing", "housing", "Цена: 90 казны, 10 стали | Стройка: 4 дн.\n+420 000 вместимости, +1.5% счастья, +0.8% стабильности"],
		["Гражд. завод (220 | 10 дн.)", "civ_factory", "factory", "Цена: 220 казны, 30 стали | Стройка: 10 дн.\nУвеличивает доход казны и рост ВВП"],
		["Военный завод (240 | 11 дн.)", "mil_factory", "military", "Цена: 240 казны, 35 стали | Стройка: 11 дн.\nУсиливает военное производство страны"],
		["Верфь (260 | 12 дн.)", "dockyard", "layers", "Цена: 260 казны, 40 стали | Стройка: 12 дн.\nТолько в прибрежных регионах"],
		["Электростанция (180 | 8 дн.)", "power_plant", "power", "Цена: 180 казны, 20 стали | Стройка: 8 дн.\n+6.5 энергии для заводов и урановых центрифуг"],
		["Инфраструктура (140 | 6 дн.)", "infrastructure", "economy", "Цена: 140 казны, 20 стали | Стройка: 6 дн.\nУлучшает снабжение фронта и логистику"],
		["Бункер / ДОТ (170 | 8 дн.)", "bunker", "bunker", "Цена: 170 казны, 35 стали | Стройка: 8 дн.\nСильно замедляет захват региона врагом"],
		["ПВО / ПРО (340 | 10 дн.)", "aa_battery", "radar", "Цена: 340 казны, 40 стали, 14 вольфрама (электроника) | Стройка: 10 дн.\nПерехватывает авиацию и ядерные ракеты"],
		["Убежище ГО (150 | 6 дн.)", "shelter", "shelter", "Цена: 150 казны, 20 стали | Стройка: 6 дн.\nСнижает потери населения при ударах"],
		["Ядерная шахта (850 | 18 дн.)", "nuclear_silo", "nuke", "Цена: 850 казны, 120 стали | Стройка: 18 дн.\nТребует изучения ядерной ветки"],
		["Нефтяная вышка (160 | 6 дн.)", "oil_well", "oil", "Цена: 160 казны, 18 стали | Стройка: 6 дн.\nДобыча нефти для техники и флота"],
		["Стальной рудник (160 | 6 дн.)", "steel_mine", "steel", "Цена: 160 казны, 18 стали | Стройка: 6 дн.\nДобыча стали для строительства и танков"],
		["Вольфрам (160 | 6 дн.)", "tungsten_mine", "steel", "Цена: 160 казны, 18 стали | Стройка: 6 дн.\nДобыча вольфрама для тяжёлой бронетехники"],
		["Урановая шахта (160 | 6 дн.)", "uranium_mine", "nuke", "Цена: 160 казны, 18 стали | Стройка: 6 дн.\nДобыча урана для ядерной программы"],
		["Агрокомплекс (160 | 6 дн.)", "farm", "housing", "Цена: 160 казны, 18 стали | Стройка: 6 дн.\nПродовольствие для роста населения"],
	]
	for bdef in buildings:
		var btn := Button.new()
		btn.text = str(bdef[0])
		btn.tooltip_text = str(bdef[3])
		btn.icon = IconLibrary.get_icon(str(bdef[2]))
		btn.alignment = HORIZONTAL_ALIGNMENT_LEFT
		btn.add_theme_font_size_override("font_size", 11)
		btn.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		var bkey: String = str(bdef[1])
		btn.pressed.connect(func():
			var rid := _get_selected_eco_region_id()
			if rid > 0:
				GameBridge.submit_command({"action": "build", "region_id": rid, "building": bkey, "count": 1})
				_eco_queue_sig = ""
				_refresh_construction_queue()
				AudioSynth.play_click()
		)
		grid.add_child(btn)

	vb.add_child(HSeparator.new())
	var qh := Label.new()
	qh.text = "ОЧЕРЕДЬ СТРОИТЕЛЬСТВА"
	DesignTokens.apply_display(qh, 11, true, DesignTokens.ACCENT_AMBER)
	vb.add_child(qh)

	_eco_queue_box = VBoxContainer.new()
	_eco_queue_box.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_eco_queue_box.add_theme_constant_override("separation", 5)
	vb.add_child(_eco_queue_box)


func _build_research_tab() -> void:
	var vb := VBoxContainer.new()
	vb.name = "Наука"
	vb.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	vb.size_flags_vertical = Control.SIZE_EXPAND_FILL
	vb.custom_minimum_size = Vector2(410, 400)
	vb.add_theme_constant_override("separation", 6)
	_drawer_tabs.add_child(vb)

	var act_card := PanelContainer.new()
	act_card.add_theme_stylebox_override("panel", DesignTokens.make_recessed_cell(8, 6))
	vb.add_child(act_card)
	var act_vb := VBoxContainer.new()
	act_vb.add_theme_constant_override("separation", 5)
	act_card.add_child(act_vb)

	var act_row := HBoxContainer.new()
	act_row.add_theme_constant_override("separation", 6)
	act_vb.add_child(act_row)

	_tech_active_lbl = Label.new()
	_tech_active_lbl.text = "Нет активного исследования"
	_tech_active_lbl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_tech_active_lbl.autowrap_mode = TextServer.AUTOWRAP_WORD
	DesignTokens.apply_ui(_tech_active_lbl, 12, "semibold", DesignTokens.ACCENT_BLUE)
	act_row.add_child(_tech_active_lbl)

	_tech_cancel_btn = Button.new()
	_tech_cancel_btn.text = "Отменить"
	_tech_cancel_btn.icon = IconLibrary.get_icon("close")
	_tech_cancel_btn.visible = false
	_tech_cancel_btn.custom_minimum_size = Vector2(0, 24)
	DesignTokens.style_button(_tech_cancel_btn, "danger", 7, 2)
	DesignTokens.apply_ui(_tech_cancel_btn, 10, "semibold", Color("#F2D7D2"))
	_tech_cancel_btn.pressed.connect(func():
		GameBridge.submit_command({"action": "cancel_research"})
		_tech_dirty_sig = ""
		AudioSynth.play_click()
	)
	act_row.add_child(_tech_cancel_btn)

	_tech_progress = ProgressBar.new()
	_tech_progress.max_value = 100.0
	_tech_progress.custom_minimum_size = Vector2(0, 16)
	_tech_progress.add_theme_stylebox_override("background", DesignTokens.make_progress_bg())
	_tech_progress.add_theme_stylebox_override("fill", DesignTokens.make_progress_fill(DesignTokens.ACCENT_BLUE))
	DesignTokens.apply_mono(_tech_progress, 10, true, DesignTokens.TEXT_PRIMARY)
	act_vb.add_child(_tech_progress)

	_tech_branch_opt = OptionButton.new()
	for bn in TECH_BRANCH_NAMES:
		_tech_branch_opt.add_item(bn)
	_tech_branch_opt.item_selected.connect(func(_i):
		_tech_dirty_sig = ""
		_refresh_tech_tab()
	)
	vb.add_child(_tech_branch_opt)

	var scroll := ScrollContainer.new()
	scroll.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	scroll.size_flags_vertical = Control.SIZE_EXPAND_FILL
	scroll.custom_minimum_size = Vector2(0, 300)
	scroll.horizontal_scroll_mode = ScrollContainer.SCROLL_MODE_DISABLED
	vb.add_child(scroll)
	_tech_list_box = VBoxContainer.new()
	_tech_list_box.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_tech_list_box.add_theme_constant_override("separation", 6)
	scroll.add_child(_tech_list_box)


func _make_compact_style(bg: Color, border: Color, radius: int = 1, pad_x: float = 7.0, pad_y: float = 3.0) -> StyleBoxFlat:
	return DesignTokens.make_flat(bg, border, clampi(radius, 0, 2), 1, int(round(pad_x)), int(round(pad_y)))


func _style_compact_btn(btn: Button, bg: Color, hover_bg: Color, border: Color, pad_x: float = 7.0, pad_y: float = 3.0) -> void:
	btn.add_theme_stylebox_override("normal", _make_compact_style(bg, border, 1, pad_x, pad_y))
	btn.add_theme_stylebox_override("hover", _make_compact_style(hover_bg, border.lightened(0.18), 1, pad_x, pad_y))
	btn.add_theme_stylebox_override("pressed", _make_compact_style(bg.darkened(0.15), DesignTokens.ACCENT_AMBER, 1, pad_x, pad_y))


func _build_military_mobilization_tab() -> void:
	var root_vb := VBoxContainer.new()
	root_vb.name = "Армия"
	root_vb.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	root_vb.size_flags_vertical = Control.SIZE_EXPAND_FILL
	root_vb.custom_minimum_size = Vector2(410, 400)
	root_vb.add_theme_constant_override("separation", 6)
	_drawer_tabs.add_child(root_vb)

	# ==================== 1. COMPACT MOBILIZATION STRIP (3 TIGHT ROWS) ====================
	var mob_card := PanelContainer.new()
	mob_card.add_theme_stylebox_override("panel", DesignTokens.make_recessed_cell(9, 6))
	root_vb.add_child(mob_card)
	var mvb := VBoxContainer.new()
	mvb.add_theme_constant_override("separation", 4)
	mob_card.add_child(mvb)

	# Row 1: Single crisp tabular status line
	_mob_summary_lbl = DesignTokens.make_ellipsis_label("Гражданские: — | Резерв (рекруты): — | В армии: —", 10, DesignTokens.TEXT_PRIMARY, true, "semibold")
	mvb.add_child(_mob_summary_lbl)

	_mob_pending_lbl = Label.new()
	DesignTokens.apply_mono(_mob_pending_lbl, 10, false, DesignTokens.ACCENT_AMBER)
	_mob_pending_lbl.visible = false
	mvb.add_child(_mob_pending_lbl)

	# Row 2: Compact slider (0% - 25%) + 4 small tag presets right beside it
	var sl_row := HBoxContainer.new()
	sl_row.add_theme_constant_override("separation", 4)
	mvb.add_child(sl_row)

	_mob_slider = HSlider.new()
	_mob_slider.min_value = 0.0
	_mob_slider.max_value = 25.0
	_mob_slider.step = 0.1
	_mob_slider.value = 1.0
	_mob_slider.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_mob_slider.tooltip_text = "Доля населения для призыва в резерв (0% – 25%)"
	_mob_slider.value_changed.connect(_on_mob_slider_changed)
	sl_row.add_child(_mob_slider)

	_mob_pct_lbl = Label.new()
	_mob_pct_lbl.text = "1.0%"
	_mob_pct_lbl.custom_minimum_size = Vector2(36, 0)
	DesignTokens.apply_mono(_mob_pct_lbl, 11, true, DesignTokens.ACCENT_AMBER)
	sl_row.add_child(_mob_pct_lbl)

	for pct_val: float in [1.0, 3.0, 7.0, 15.0]:
		var tb := Button.new()
		tb.text = "%d%%" % int(pct_val)
		tb.custom_minimum_size = Vector2(34, 24)
		DesignTokens.style_button(tb, "normal", 4, 2)
		DesignTokens.apply_mono(tb, 10, true, DesignTokens.TEXT_PRIMARY)
		var pv: float = pct_val
		tb.pressed.connect(func():
			_mob_slider.value = pv
			AudioSynth.play_click()
		)
		sl_row.add_child(tb)

	# Row 3: Exact SpinBox + "Призвать" + small "Распустить"
	var act_row := HBoxContainer.new()
	act_row.add_theme_constant_override("separation", 5)
	mvb.add_child(act_row)

	_mob_spin = SpinBox.new()
	_mob_spin.min_value = 0
	_mob_spin.max_value = 500000000
	_mob_spin.step = 10000
	_mob_spin.value = 150000
	_mob_spin.custom_minimum_size = Vector2(138, 28)
	_mob_spin.tooltip_text = "Точное количество граждан для мобилизации / роспуска"
	_mob_spin.value_changed.connect(_on_mob_spin_changed)
	act_row.add_child(_mob_spin)

	var btn_mob := Button.new()
	btn_mob.text = "Призвать"
	btn_mob.icon = IconLibrary.get_icon("military")
	btn_mob.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	btn_mob.custom_minimum_size = Vector2(0, 28)
	DesignTokens.style_button(btn_mob, "sage", 8, 3)
	DesignTokens.apply_ui(btn_mob, 11, "semibold", Color("#DCE8DC"))
	btn_mob.pressed.connect(func():
		var cnt := int(_mob_spin.value)
		if cnt > 0:
			GameBridge.submit_command({"action": "mobilize", "count": cnt})
			AudioSynth.play_confirm()
	)
	act_row.add_child(btn_mob)

	var btn_demob := Button.new()
	btn_demob.text = "Распустить"
	btn_demob.tooltip_text = "Демобилизовать выбранное число резервистов обратно в экономику"
	btn_demob.custom_minimum_size = Vector2(0, 28)
	DesignTokens.style_button(btn_demob, "normal", 8, 3)
	DesignTokens.apply_ui(btn_demob, 10, "medium", DesignTokens.TEXT_SECONDARY)
	btn_demob.pressed.connect(func():
		var cnt := int(_mob_spin.value)
		if cnt > 0:
			GameBridge.submit_command({"action": "demobilize", "count": cnt})
			AudioSynth.play_click()
	)
	act_row.add_child(btn_demob)

	_mob_preview_lbl = DesignTokens.make_ellipsis_label("", 10, DesignTokens.TEXT_SECONDARY, true)
	mvb.add_child(_mob_preview_lbl)

	# ==================== 2. COMPACT BRANCH FILTER TABS ====================
	var filter_row := HBoxContainer.new()
	filter_row.add_theme_constant_override("separation", 4)
	root_vb.add_child(filter_row)

	var mil_tabs := [
		["all", "Все"],
		["infantry", "Пехота"],
		["armor", "Техника"],
		["air", "Авиация"],
		["navy", "Флот"],
	]
	for mt in mil_tabs:
		var mkey: String = str(mt[0])
		var fb := Button.new()
		fb.text = str(mt[1])
		fb.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		fb.custom_minimum_size = Vector2(0, 26)
		DesignTokens.apply_ui(fb, 10, "medium", DesignTokens.TEXT_PRIMARY)
		fb.pressed.connect(func():
			_set_mil_filter(mkey)
			AudioSynth.play_click()
		)
		filter_row.add_child(fb)
		_mil_filter_btns[mkey] = fb
	_update_mil_filter_styles()

	# ==================== 3. SPAWN CITY ROW + PICK ON MAP ====================
	var sp_row := HBoxContainer.new()
	sp_row.add_theme_constant_override("separation", 5)
	root_vb.add_child(sp_row)

	var sp_lbl := Label.new()
	sp_lbl.text = "Спавн:"
	DesignTokens.apply_ui(sp_lbl, 11, "medium", DesignTokens.TEXT_SECONDARY)
	sp_row.add_child(sp_lbl)

	_mil_spawn_opt = OptionButton.new()
	_mil_spawn_opt.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_mil_spawn_opt.clip_text = true
	_mil_spawn_opt.text_overrun_behavior = TextServer.OVERRUN_TRIM_ELLIPSIS
	_mil_spawn_opt.add_theme_font_size_override("font_size", 11)
	_mil_spawn_opt.item_selected.connect(func(i):
		if i >= 0 and i < _mil_spawn_ids.size():
			_selected_spawn_id = _mil_spawn_ids[i]
			if _selected_spawn_id > 0 and _eco_region_opt != null:
				var eidx := _eco_region_ids.find(_selected_spawn_id)
				if eidx >= 0 and eidx < _eco_region_opt.item_count:
					_eco_region_opt.selected = eidx
	)
	sp_row.add_child(_mil_spawn_opt)

	_mil_pick_btn = Button.new()
	_mil_pick_btn.text = "Город на карте"
	_mil_pick_btn.icon = IconLibrary.get_icon("city")
	_mil_pick_btn.tooltip_text = "Выбрать дружественный город кликом прямо на карте"
	DesignTokens.style_button(_mil_pick_btn, "normal", 7, 3)
	DesignTokens.apply_ui(_mil_pick_btn, 10, "medium", DesignTokens.TEXT_PRIMARY)
	_mil_pick_btn.pressed.connect(func():
		if map_ctrl != null:
			var next_mode := "select" if map_ctrl.tool_mode == "pick_spawn" else "pick_spawn"
			map_ctrl.set_tool_mode(next_mode)
		AudioSynth.play_click()
	)
	sp_row.add_child(_mil_pick_btn)

	# Compact Supply Limit & Army Upkeep Bar
	_mil_supply_lbl = DesignTokens.make_ellipsis_label("Лимит снабжения: — | Содержание: — | В сборке: 0", 10, DesignTokens.TEXT_SECONDARY, true)
	root_vb.add_child(_mil_supply_lbl)

	_mil_feedback_lbl = Label.new()
	_mil_feedback_lbl.autowrap_mode = TextServer.AUTOWRAP_WORD
	_mil_feedback_lbl.visible = false
	DesignTokens.apply_mono(_mil_feedback_lbl, 10, false, DesignTokens.ACCENT_AMBER)
	root_vb.add_child(_mil_feedback_lbl)

	# ==================== 4. COMPACT SCROLLABLE UNIT LIST (+1 / +5) & ASSEMBLY QUEUE ====================
	var u_scroll := ScrollContainer.new()
	u_scroll.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	u_scroll.size_flags_vertical = Control.SIZE_EXPAND_FILL
	u_scroll.custom_minimum_size = Vector2(0, 200)
	u_scroll.horizontal_scroll_mode = ScrollContainer.SCROLL_MODE_DISABLED
	root_vb.add_child(u_scroll)

	var list_wrap := VBoxContainer.new()
	list_wrap.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	list_wrap.add_theme_constant_override("separation", 6)
	u_scroll.add_child(list_wrap)

	_mil_prod_box = VBoxContainer.new()
	_mil_prod_box.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_mil_prod_box.add_theme_constant_override("separation", 3)
	_mil_prod_box.visible = false
	list_wrap.add_child(_mil_prod_box)

	_mil_list_box = VBoxContainer.new()
	_mil_list_box.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_mil_list_box.add_theme_constant_override("separation", 4)
	list_wrap.add_child(_mil_list_box)

	# Collapsible KB section at the bottom
	_kb_toggle_btn = Button.new()
	_kb_toggle_btn.text = "КБ: разработать свою модель техники (300 казны)"
	_kb_toggle_btn.icon = IconLibrary.get_icon("star")
	_kb_toggle_btn.alignment = HORIZONTAL_ALIGNMENT_LEFT
	DesignTokens.style_button(_kb_toggle_btn, "recessed", 8, 4)
	DesignTokens.apply_ui(_kb_toggle_btn, 10, "medium", DesignTokens.TEXT_SECONDARY)
	_kb_toggle_btn.pressed.connect(func():
		_kb_body.visible = not _kb_body.visible
		AudioSynth.play_click()
	)
	list_wrap.add_child(_kb_toggle_btn)

	_kb_body = VBoxContainer.new()
	_kb_body.add_theme_constant_override("separation", 5)
	_kb_body.visible = false
	list_wrap.add_child(_kb_body)

	_var_base_opt = OptionButton.new()
	_var_base_opt.add_theme_font_size_override("font_size", 11)
	for bt in VARIANT_BASES:
		_var_base_opt.add_item(IconLibrary.unit_base_to_ru(bt))
	_kb_body.add_child(_var_base_opt)

	var vrow := HBoxContainer.new()
	vrow.add_theme_constant_override("separation", 5)
	_kb_body.add_child(vrow)
	_var_name_edit = LineEdit.new()
	_var_name_edit.placeholder_text = "Название (например, Т-14М2)"
	_var_name_edit.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	vrow.add_child(_var_name_edit)

	var vbtn := Button.new()
	vbtn.text = "Создать"
	vbtn.icon = IconLibrary.get_icon("plus")
	vbtn.pressed.connect(func():
		var nm := _var_name_edit.text.strip_edges()
		if nm == "": nm = "Модель-X"
		var base_key: String = VARIANT_BASES[clampi(_var_base_opt.selected, 0, VARIANT_BASES.size() - 1)]
		GameBridge.submit_command({
			"action": "create_unit_variant",
			"base_type": base_key,
			"name": nm,
			"atk_bonus": 1.15,
			"def_bonus": 1.12,
			"spd_bonus": 1.06,
		})
		_var_name_edit.text = ""
		_mil_dirty_sig = ""
		AudioSynth.play_confirm()
	)
	vrow.add_child(vbtn)


func _set_mil_filter(f_key: String) -> void:
	_mil_filter = f_key
	_update_mil_filter_styles()
	_mil_dirty_sig = ""
	_refresh_military_tab()


func _update_mil_filter_styles() -> void:
	for k: String in _mil_filter_btns.keys():
		var b: Button = _mil_filter_btns[k]
		DesignTokens.style_button(b, "amber" if k == _mil_filter else "recessed", 5, 3)


func _on_spawn_region_picked(rid: int) -> void:
	_selected_spawn_id = rid
	_sync_country_regions(false)
	var idx := _eco_region_ids.find(rid)
	var sidx := _mil_spawn_ids.find(rid)
	if sidx >= 0 and _mil_spawn_opt != null:
		_mil_spawn_opt.selected = sidx
	if idx >= 0:
		if _eco_region_opt != null and idx < _eco_region_opt.item_count:
			_eco_region_opt.selected = idx
		_refresh_region_stats()


func _on_train_unit_feedback(ok: bool, message: String, spawn_x: float, spawn_y: float, is_queued: bool) -> void:
	if _mil_feedback_lbl != null and message != "":
		_mil_feedback_lbl.visible = true
		_mil_feedback_lbl.text = message
		if ok:
			_mil_feedback_lbl.add_theme_color_override("font_color", DesignTokens.ACCENT_AMBER if is_queued else DesignTokens.ACCENT_GREEN)
		else:
			_mil_feedback_lbl.add_theme_color_override("font_color", DesignTokens.ACCENT_RED)
	if ok and not is_queued and map_ctrl != null and (spawn_x > 1.0 or spawn_y > 1.0):
		map_ctrl.trigger_spawn_ping(spawn_x, spawn_y)
	if not ok:
		AudioSynth.play_diplo_reject()
	_mil_prod_sig = ""
	if _drawer_open and _drawer_tabs != null and _drawer_tabs.current_tab == 2:
		_refresh_military_tab()


func _unit_matches_filter(u: Dictionary) -> bool:
	if _mil_filter == "all":
		return true
	var dom := int(u.get("domain", 0))
	var cat := str(u.get("category", ""))
	match _mil_filter:
		"infantry":
			return dom == 0 and cat == "infantry"
		"armor":
			return dom == 0 and cat != "infantry"
		"air":
			return dom == 1
		"navy":
			return dom == 2
	return true


func _train_units_batch(utype: String, count: int, variant_name: String = "") -> void:
	var rid := _get_selected_spawn_region_id()
	if rid == 0:
		if _mil_feedback_lbl != null:
			_mil_feedback_lbl.visible = true
			_mil_feedback_lbl.text = "Выберите город или военную базу для спавна войск."
			_mil_feedback_lbl.add_theme_color_override("font_color", DesignTokens.ACCENT_RED)
		return
	for _k in range(count):
		GameBridge.submit_command({
			"action": "train_unit",
			"unit_type": utype,
			"region_id": rid,
			"variant_name": variant_name,
		})
	AudioSynth.play_confirm()


func _on_mob_slider_changed(val: float) -> void:
	if _mob_sync_guard:
		return
	_mob_sync_guard = true
	_mob_pct_lbl.text = "%.1f%%" % val
	var exact := int(round(float(_last_total_pop) * (val / 100.0)))
	_mob_spin.value = exact
	_mob_sync_guard = false
	_update_mobilization_preview()


func _on_mob_spin_changed(val: float) -> void:
	if _mob_sync_guard:
		return
	_mob_sync_guard = true
	var pct := clampf((val / maxf(1.0, float(_last_total_pop))) * 100.0, 0.0, 25.0)
	_mob_slider.value = pct
	_mob_pct_lbl.text = "%.1f%%" % pct
	_mob_sync_guard = false
	_update_mobilization_preview()


func _update_mobilization_preview() -> void:
	if GameBridge.sim == null or _mob_preview_lbl == null:
		return
	var cnt := int(_mob_spin.value)
	var prev: Dictionary = GameBridge.sim.call("get_mobilization_preview", GameBridge.player_country_id, cnt)
	if prev.is_empty():
		return
	var actual := int(prev.get("recruits_delta", 0))
	var days := int(prev.get("days_required", 0))
	var fpen := float(prev.get("factory_penalty_pct", 0.0))
	var sdelta := float(prev.get("stability_delta", 0.0))
	var ratio := float(prev.get("new_ratio_pct", 0.0))
	_mob_preview_lbl.text = "Прогноз: +%s чел. (%d дн.) | Итого: %.1f%% | Заводы: -%.1f%% | Стаб.: %+.1f%%" % [
		IconLibrary.format_int(actual), days, ratio, fpen, sdelta
	]


func _build_diplomacy_tab() -> void:
	var vb := VBoxContainer.new()
	vb.name = "Дипломатия"
	vb.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	vb.size_flags_vertical = Control.SIZE_EXPAND_FILL
	vb.custom_minimum_size = Vector2(410, 420)
	vb.add_theme_constant_override("separation", 7)
	_drawer_tabs.add_child(vb)

	var sr := HBoxContainer.new()
	sr.add_theme_constant_override("separation", 6)
	vb.add_child(sr)
	var sic := TextureRect.new()
	sic.texture = IconLibrary.get_icon("search")
	sic.custom_minimum_size = Vector2(16, 16)
	sic.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
	sr.add_child(sic)
	_diplo_search_edit = LineEdit.new()
	_diplo_search_edit.placeholder_text = "Найти страну для дипломатии / войны..."
	_diplo_search_edit.clear_button_enabled = true
	_diplo_search_edit.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_diplo_search_edit.text_changed.connect(func(_t): _filter_diplo_countries())
	sr.add_child(_diplo_search_edit)

	var un_diplo_btn := Button.new()
	un_diplo_btn.text = "ООН"
	un_diplo_btn.icon = IconLibrary.get_icon("un")
	un_diplo_btn.tooltip_text = "Открыть Совет Безопасности ООН и уставы НАТО / ОДКБ"
	DesignTokens.style_button(un_diplo_btn, "steel", 8, 5)
	un_diplo_btn.pressed.connect(func():
		if un_charter_dlg != null:
			un_charter_dlg.open_dialog()
		AudioSynth.play_click()
	)
	sr.add_child(un_diplo_btn)

	var c_scroll := ScrollContainer.new()
	c_scroll.size_flags_vertical = Control.SIZE_EXPAND_FILL
	c_scroll.custom_minimum_size = Vector2(0, 260)
	c_scroll.horizontal_scroll_mode = ScrollContainer.SCROLL_MODE_DISABLED
	vb.add_child(c_scroll)
	_diplo_countries_box = VBoxContainer.new()
	_diplo_countries_box.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_diplo_countries_box.add_theme_constant_override("separation", 4)
	c_scroll.add_child(_diplo_countries_box)

	vb.add_child(HSeparator.new())

	# Alliances & Colonies compact footer
	var bot_scroll := ScrollContainer.new()
	bot_scroll.custom_minimum_size = Vector2(0, 175)
	bot_scroll.horizontal_scroll_mode = ScrollContainer.SCROLL_MODE_DISABLED
	vb.add_child(bot_scroll)
	var bvb := VBoxContainer.new()
	bvb.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	bvb.add_theme_constant_override("separation", 6)
	bot_scroll.add_child(bvb)

	var aid_hdr := Label.new()
	aid_hdr.text = "ЗАПРОСЫ О ПОМОЩИ И ЭКСПЕДИЦИОННЫЕ СИЛЫ"
	DesignTokens.apply_display(aid_hdr, 11, true, DesignTokens.ACCENT_AMBER)
	bvb.add_child(aid_hdr)
	_aid_requests_box = VBoxContainer.new()
	_aid_requests_box.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_aid_requests_box.add_theme_constant_override("separation", 4)
	bvb.add_child(_aid_requests_box)

	var ah := Label.new(); ah.text = "ВОЕННО-ЭКОНОМИЧЕСКИЕ СОЮЗЫ"; DesignTokens.apply_display(ah, 11, true, DesignTokens.ACCENT_BLUE)
	bvb.add_child(ah)
	var arow := HBoxContainer.new()
	arow.add_theme_constant_override("separation", 6)
	bvb.add_child(arow)
	_alliance_name_edit = LineEdit.new()
	_alliance_name_edit.placeholder_text = "Название блока"
	_alliance_name_edit.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	arow.add_child(_alliance_name_edit)
	var abtn := Button.new()
	abtn.text = "Создать"
	abtn.icon = IconLibrary.get_icon("plus")
	DesignTokens.style_button(abtn, "steel", 8, 5)
	abtn.pressed.connect(func():
		var nm := _alliance_name_edit.text.strip_edges()
		if nm == "": nm = "Военный Альянс"
		GameBridge.submit_command({"action": "create_alliance", "name": nm, "emblem": "shield", "color": "#5E8C61"})
		_diplo_dirty_sig = ""
		AudioSynth.play_confirm()
	)
	arow.add_child(abtn)

	_alliances_box = VBoxContainer.new()
	_alliances_box.add_theme_constant_override("separation", 3)
	bvb.add_child(_alliances_box)

	var ch := Label.new(); ch.text = "ВАШИ КОЛОНИИ"; DesignTokens.apply_display(ch, 11, true, DesignTokens.ACCENT_AMBER)
	bvb.add_child(ch)
	_colonies_box = VBoxContainer.new()
	_colonies_box.add_theme_constant_override("separation", 4)
	bvb.add_child(_colonies_box)


func _build_saves_net_tab() -> void:
	var scroll := ScrollContainer.new()
	scroll.name = "Сохранения"
	scroll.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	scroll.size_flags_vertical = Control.SIZE_EXPAND_FILL
	scroll.custom_minimum_size = Vector2(410, 400)
	scroll.horizontal_scroll_mode = ScrollContainer.SCROLL_MODE_DISABLED
	_drawer_tabs.add_child(scroll)
	var vb := VBoxContainer.new()
	vb.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	vb.add_theme_constant_override("separation", 8)
	scroll.add_child(vb)

	var h1 := Label.new(); h1.text = "СОХРАНЕНИЕ ПАРТИИ"; DesignTokens.apply_display(h1, 11, true, DesignTokens.ACCENT_AMBER)
	vb.add_child(h1)

	var srow := HBoxContainer.new()
	srow.add_theme_constant_override("separation", 6)
	vb.add_child(srow)
	_save_name_edit = LineEdit.new()
	_save_name_edit.text = "world_2026"
	_save_name_edit.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	srow.add_child(_save_name_edit)
	var sbtn := Button.new()
	sbtn.text = "Сохранить"
	sbtn.icon = IconLibrary.get_icon("save")
	DesignTokens.style_button(sbtn, "amber", 8, 5)
	sbtn.pressed.connect(func(): _save_game(_save_name_edit.text.strip_edges()))
	srow.add_child(sbtn)

	_saves_box = VBoxContainer.new()
	_saves_box.add_theme_constant_override("separation", 4)
	vb.add_child(_saves_box)

	vb.add_child(HSeparator.new())
	var h2 := Label.new(); h2.text = "СЕТЕВАЯ СЕССИЯ"; DesignTokens.apply_display(h2, 11, true, DesignTokens.ACCENT_GREEN)
	vb.add_child(h2)
	var net_card := PanelContainer.new()
	net_card.add_theme_stylebox_override("panel", DesignTokens.make_recessed_cell(8, 6))
	vb.add_child(net_card)
	_net_info_lbl = Label.new()
	_net_info_lbl.autowrap_mode = TextServer.AUTOWRAP_WORD
	DesignTokens.apply_mono(_net_info_lbl, 11, false, DesignTokens.TEXT_PRIMARY)
	net_card.add_child(_net_info_lbl)

	var sync_btn := Button.new()
	sync_btn.text = "Синхронизировать мир с игроками"
	sync_btn.icon = IconLibrary.get_icon("refresh")
	sync_btn.pressed.connect(func():
		if GameBridge.is_multiplayer and GameBridge.is_host and GameBridge.net and GameBridge.sim:
			var snap: PackedByteArray = GameBridge.sim.call("serialize_world_bytes")
			GameBridge.net.call("broadcast_full_snapshot", snap)
			_push_ticker_event("network", "Состояние мира синхронизировано с игроками.")
	)
	vb.add_child(sync_btn)


func _save_game(slot_name: String) -> void:
	if GameBridge.sim == null:
		return
	var clean := slot_name if slot_name != "" else "autosave"
	DirAccess.make_dir_recursive_absolute("user://saves")
	var path := "user://saves/%s.pwsave" % clean
	var ok: bool = GameBridge.sim.call("save_world_to_file", path)
	if ok:
		_push_ticker_event("save", "Партия сохранена: %s" % clean)
		AudioSynth.play_confirm()
		_refresh_saves_list()


func _load_game_in_session(path: String) -> void:
	if GameBridge.sim == null:
		return
	var ok: bool = GameBridge.sim.call("load_world_from_file", path)
	if ok:
		if map_ctrl: map_ctrl.bind_world_from_sim("res://data/world_map/terrain.png", true)
		if GameBridge.is_multiplayer and GameBridge.is_host and GameBridge.net:
			var snap: PackedByteArray = GameBridge.sim.call("serialize_world_bytes")
			GameBridge.net.call("broadcast_full_snapshot", snap)
		_push_ticker_event("save", "Загружено сохранение: %s" % path.get_file().get_basename())
		_force_refresh_active_tab()
		refresh_hud()


func _refresh_saves_list() -> void:
	for ch in _saves_box.get_children():
		_saves_box.remove_child(ch)
		ch.queue_free()
	DirAccess.make_dir_recursive_absolute("user://saves")
	var d := DirAccess.open("user://saves")
	if d == null: return
	d.list_dir_begin()
	var fn := d.get_next()
	while fn != "":
		if not d.current_is_dir() and fn.ends_with(".pwsave"):
			var full: String = "user://saves/" + fn
			var row := HBoxContainer.new()
			var l := Label.new(); l.text = fn.get_basename(); l.size_flags_horizontal = Control.SIZE_EXPAND_FILL
			var b := Button.new(); b.text = "Загрузить"; b.icon = IconLibrary.get_icon("load")
			b.pressed.connect(func(): _load_game_in_session(full))
			row.add_child(l); row.add_child(b)
			_saves_box.add_child(row)
		fn = d.get_next()


func _update_speed_buttons() -> void:
	var active_idx := clampi(GameBridge.game_speed, 0, maxi(0, _speed_btns.size() - 1))
	for i in range(_speed_btns.size()):
		var sb := _speed_btns[i]
		var is_act := (i == active_idx)
		DesignTokens.style_button(sb, "amber" if is_act else "ghost", 3 if _layout_tier == 0 else 2, 1)
		sb.add_theme_color_override("font_color", DesignTokens.ACCENT_AMBER if is_act else DesignTokens.TEXT_SECONDARY)
		sb.add_theme_color_override("icon_normal_color", DesignTokens.ACCENT_AMBER if is_act else DesignTokens.TEXT_SECONDARY)
	if _speed_indicator != null and active_idx < _speed_btns.size():
		var target_btn := _speed_btns[active_idx]
		var tx := target_btn.position.x + 2.0
		var tw := maxf(18.0, target_btn.size.x)
		_speed_indicator.size = Vector2(tw, 2.0)
		_speed_indicator.position.y = maxf(24.0, _speed_wrap.size.y - 3.0)
		if _speed_ind_tween != null and _speed_ind_tween.is_running():
			_speed_ind_tween.kill()
		if is_inside_tree() and visible:
			_speed_ind_tween = create_tween().set_trans(Tween.TRANS_EXPO).set_ease(Tween.EASE_OUT)
			_speed_ind_tween.tween_property(_speed_indicator, "position:x", tx, 0.12)
		else:
			_speed_indicator.position.x = tx


func _on_map_country_selected(cid: int, rid: int) -> void:
	if cid == GameBridge.player_country_id:
		if country_action_dlg != null:
			country_action_dlg.visible = false
		_sync_country_regions(false)
		var idx := _eco_region_ids.find(rid)
		if idx >= 0:
			_eco_region_opt.selected = idx
			var sidx := _mil_spawn_ids.find(rid)
			if _mil_spawn_opt != null and sidx >= 0:
				_mil_spawn_opt.selected = sidx
			_refresh_region_stats()
		if rid > 0:
			_open_city_card(rid)
	else:
		if _city_card_panel != null:
			_city_card_panel.visible = false
		# Open clean Country Diplomacy & War Window directly on left click!
		if country_action_dlg != null:
			country_action_dlg.open_for_country(cid, false)


func _open_city_card(rid: int) -> void:
	if _city_card_panel == null or GameBridge.sim == null or rid <= 0:
		return
	_city_card_rid = rid
	_city_card_panel.visible = true
	_refresh_city_card()


func _refresh_city_card() -> void:
	if _city_card_panel == null or not _city_card_panel.visible or _city_card_rid <= 0 or GameBridge.sim == null:
		return
	var r: Dictionary = GameBridge.sim.call("get_region_info", _city_card_rid)
	if r.is_empty() or int(r.get("owner_id", 0)) != GameBridge.player_country_id:
		_city_card_panel.visible = false
		return
	var cap_tag := " [Столица]" if bool(r.get("is_capital", false)) else ""
	var coast_tag := " | Порт" if bool(r.get("is_coastal", false)) else ""
	var flvl := int(r.get("fallout_level", 0))
	var rad_tag := (" | РАДИАЦИЯ %d%%" % int(round(float(flvl) / 15.0 * 100.0))) if flvl > 0 else ""
	_city_card_title_lbl.text = "г. %s%s" % [str(r.get("city", "")), cap_tag]
	_city_card_sub_lbl.text = "%s%s%s" % [str(r.get("name", "")), coast_tag, rad_tag]
	var c_info_cc: Dictionary = GameBridge.sim.call("get_hud_fast_snapshot", GameBridge.player_country_id)
	var mt_inc := float(c_info_cc.get("maritime_trade_income", 0.0))
	var mt_cnt := int(c_info_cc.get("active_trade_routes", 0))
	var trade_str := (" | Мор. торг.: +%.1f/д (%d)" % [mt_inc, mt_cnt]) if (bool(r.get("is_coastal", false)) and (mt_cnt > 0 or mt_inc > 0.05)) else ""
	_city_card_pop_lbl.text = "Население: %s / Жильё: %s%s" % [
		IconLibrary.format_int(int(r.get("population", 0))),
		IconLibrary.format_int(int(r.get("housing_capacity", 0))),
		trade_str
	]

	for ch in _city_card_slots_grid.get_children():
		_city_card_slots_grid.remove_child(ch)
		ch.queue_free()

	var slots := [
		["housing", "Жилые дома", "%d кв." % int(r.get("housing_districts", 0)), DesignTokens.ACCENT_GREEN],
		["factory", "Гражд. заводы", "%d" % int(r.get("civ_factories", 0)), DesignTokens.TEXT_PRIMARY],
		["military", "Воен. заводы", "%d" % int(r.get("mil_factories", 0)), DesignTokens.ACCENT_AMBER],
		["layers", "Верфи", "%d" % int(r.get("dockyards", 0)), DesignTokens.ACCENT_BLUE],
		["power", "Электростанции", "%d" % int(r.get("power_plants", 0)), DesignTokens.ACCENT_AMBER],
		["economy", "Инфраструктура", "%d / 10" % int(r.get("infrastructure", 0)), DesignTokens.TEXT_PRIMARY],
		["bunker", "Бункеры / ДОТы", "%d / 5" % int(r.get("bunkers", 0)), DesignTokens.ACCENT_AMBER],
		["radar", "ПВО / ПРО", "%d / 5" % int(r.get("aa_batteries", 0)), DesignTokens.ACCENT_BLUE],
		["shelter", "Убежища ГО", "%d / 10" % int(r.get("shelters", 0)), DesignTokens.ACCENT_GREEN],
		["nuke", "Ядерные шахты", "%d" % int(r.get("nuclear_silos", 0)), DesignTokens.ACCENT_RED],
	]
	for sd in slots:
		var slot_pc := PanelContainer.new()
		slot_pc.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		slot_pc.add_theme_stylebox_override("panel", DesignTokens.make_recessed_cell(7, 4))
		var sh := HBoxContainer.new()
		sh.add_theme_constant_override("separation", 6)
		slot_pc.add_child(sh)
		var sic := TextureRect.new()
		sic.texture = IconLibrary.get_icon(str(sd[0]))
		sic.custom_minimum_size = Vector2(14, 14)
		sic.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
		sic.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
		sic.modulate = DesignTokens.TEXT_SECONDARY
		sh.add_child(sic)
		var sl := DesignTokens.make_ellipsis_label(str(sd[1]), 10, DesignTokens.TEXT_SECONDARY)
		sl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		sh.add_child(sl)
		var sv := Label.new()
		sv.text = str(sd[2])
		DesignTokens.apply_mono(sv, 11, true, sd[3])
		sh.add_child(sv)
		_city_card_slots_grid.add_child(slot_pc)


func _on_unit_stack_clicked(units_list: Array, is_airbase: bool, _screen_pos: Vector2) -> void:
	_stack_cur_units = units_list.duplicate()
	if _stack_panel == null:
		return
	if units_list.is_empty():
		_stack_panel.visible = false
		return
	_stack_panel.visible = true
	if is_airbase:
		_stack_title_lbl.text = "АВИАКРЫЛО БАЗЫ (%d эск.)" % units_list.size()
		_stack_hint_lbl.text = "ПКМ по карте — вылет на патруль / удар"
	else:
		_stack_title_lbl.text = "КОРПУС (%d див.)" % units_list.size() if units_list.size() > 1 else "ДИВИЗИЯ"
		_stack_hint_lbl.text = "ПКМ по карте — переместить | Клик по строке — выбрать одну"

	for ch in _stack_list_box.get_children():
		_stack_list_box.remove_child(ch)
		ch.queue_free()

	for u in units_list:
		var uid := int(u.get("id", 0))
		var utype := str(u.get("type", "infantry"))
		var umodel := str(u.get("model", utype))
		var hp_pct := int(round(clampf(float(u.get("hp", 100.0)) / maxf(1.0, float(u.get("max_hp", 100.0))), 0.0, 1.0) * 100.0))
		var org_pct := int(round(clampf(float(u.get("org", 100.0)) / maxf(1.0, float(u.get("max_org", 100.0))), 0.0, 1.0) * 100.0))

		var row_btn := Button.new()
		row_btn.alignment = HORIZONTAL_ALIGNMENT_LEFT
		row_btn.custom_minimum_size = Vector2(0, 34)
		DesignTokens.style_button(row_btn, "recessed", 6, 3)
		var cap_uid := uid
		row_btn.pressed.connect(func():
			if map_ctrl != null:
				map_ctrl.select_single_unit(cap_uid)
				AudioSynth.play_click()
		)

		var rh := HBoxContainer.new()
		rh.mouse_filter = Control.MOUSE_FILTER_IGNORE
		rh.add_theme_constant_override("separation", 6)
		rh.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
		rh.offset_left = 6
		rh.offset_right = -6
		row_btn.add_child(rh)

		var uic := TextureRect.new()
		uic.texture = IconLibrary.get_sprite("unit_" + utype)
		uic.custom_minimum_size = Vector2(26, 26)
		uic.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
		uic.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
		uic.texture_filter = CanvasItem.TEXTURE_FILTER_NEAREST
		uic.mouse_filter = Control.MOUSE_FILTER_IGNORE
		rh.add_child(uic)

		var ul := DesignTokens.make_ellipsis_label(umodel, 11, DesignTokens.TEXT_PRIMARY)
		ul.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		ul.mouse_filter = Control.MOUSE_FILTER_IGNORE
		rh.add_child(ul)

		var ust := Label.new()
		var udom := int(u.get("domain", 0))
		if udom == 1:
			var ammo_p := int(round(clampf(float(u.get("air_ammo", 100.0)), 0.0, 100.0)))
			var fuel_p := int(round(clampf(float(u.get("air_fuel", 100.0)), 0.0, 100.0)))
			var am_code := int(u.get("air_mission", 0))
			var am_tag := "База"
			if am_code == 1: am_tag = "Госп."
			elif am_code == 2: am_tag = "Штурм"
			elif am_code == 3: am_tag = "Прикр."
			elif am_code == 4: am_tag = "RTB"
			ust.text = "HP %d%% | БК %d%% | Т %d%% [%s]" % [hp_pct, ammo_p, fuel_p, am_tag]
		elif utype == "transport_ship":
			ust.text = "HP %d%% | Десант %d/5" % [hp_pct, int(u.get("cargo_count", 0))]
		elif utype == "trade_ship":
			var has_tr := int(u.get("trade_route_id", 0)) > 0
			ust.text = "HP %d%% | %s" % [hp_pct, "Маршрут" if has_tr else "Порт"]
		else:
			ust.text = "HP %d%% | Орг %d%%" % [hp_pct, org_pct]
		DesignTokens.apply_mono(ust, 10, false, DesignTokens.ACCENT_GREEN if hp_pct >= 60 else DesignTokens.ACCENT_RED)
		ust.mouse_filter = Control.MOUSE_FILTER_IGNORE
		rh.add_child(ust)

		_stack_list_box.add_child(row_btn)


func _on_lasso_draft_ready(preview_info: Dictionary, _points: PackedVector2Array, _arrow_mode: bool) -> void:
	if _lasso_panel == null:
		return
	var raw_ids: PackedInt64Array = preview_info.get("nearby_unit_ids", PackedInt64Array())
	_lasso_candidate_ids.clear()

	# If player had already selected divisions beforehand, prioritize them first in candidate list!
	var preferred_set: Dictionary = {}
	var pre_sel_count := 0
	if map_ctrl != null and not map_ctrl.selected_unit_ids.is_empty():
		var raw_lookup: Dictionary = {}
		for i in range(raw_ids.size()):
			raw_lookup[int(raw_ids[i])] = true
		for sid in map_ctrl.selected_unit_ids:
			if raw_lookup.has(sid) and not preferred_set.has(sid):
				preferred_set[sid] = true
				_lasso_candidate_ids.append(sid)
				pre_sel_count += 1
	for i in range(raw_ids.size()):
		var uid := int(raw_ids[i])
		if not preferred_set.has(uid):
			_lasso_candidate_ids.append(uid)

	var total_avail := _lasso_candidate_ids.size()
	var enames: Array = preview_info.get("enemy_names", [])
	var ename_strs: Array[String] = []
	for en in enames:
		ename_strs.append(str(en))
	_lasso_target_lbl.text = ("Цель: " + ", ".join(ename_strs)) if not ename_strs.is_empty() else ""
	_lasso_avail_lbl.text = "Доступно рядом: %d див." % total_avail

	_lasso_sync_guard = true
	if total_avail <= 0:
		_lasso_slider.min_value = 0.0
		_lasso_slider.max_value = 0.0
		_lasso_slider.value = 0.0
		_lasso_slider.editable = false
		_lasso_chosen_lbl.text = "Нет доступных дивизий"
		_lasso_launch_btn.disabled = true
	else:
		_lasso_slider.min_value = 1.0
		_lasso_slider.max_value = float(total_avail)
		var def_cnt := pre_sel_count if pre_sel_count > 0 else maxi(1, int(ceil(float(total_avail) * 0.5)))
		_lasso_slider.value = float(clampi(def_cnt, 1, total_avail))
		_lasso_slider.editable = true
		_lasso_launch_btn.disabled = false
	_lasso_sync_guard = false
	_update_lasso_chosen_label()

	if _sel_bar_panel != null:
		_sel_bar_panel.visible = false
	_lasso_panel.visible = true


func _on_lasso_slider_changed(_val: float) -> void:
	if _lasso_sync_guard:
		return
	_update_lasso_chosen_label()


func _set_lasso_force_fraction(frac: float) -> void:
	var total := _lasso_candidate_ids.size()
	if total <= 0:
		return
	var target := clampi(int(round(float(total) * frac)), 1, total)
	_lasso_sync_guard = true
	_lasso_slider.value = float(target)
	_lasso_sync_guard = false
	_update_lasso_chosen_label()


func _update_lasso_chosen_label() -> void:
	var total := _lasso_candidate_ids.size()
	if total <= 0:
		_lasso_chosen_lbl.text = "Нет доступных дивизий"
		return
	var chosen := clampi(int(round(_lasso_slider.value)), 1, total)
	var pct := int(round(float(chosen) / float(total) * 100.0))
	_lasso_chosen_lbl.text = "Отправить: %d див. (%d%%)" % [chosen, pct]


func _on_lasso_launch_pressed() -> void:
	var total := _lasso_candidate_ids.size()
	if total <= 0 or map_ctrl == null:
		return
	var chosen := clampi(int(round(_lasso_slider.value)), 1, total)
	var picked: Array[int] = []
	for i in range(chosen):
		picked.append(_lasso_candidate_ids[i])
	_lasso_panel.visible = false
	map_ctrl.confirm_draft_lasso(picked)
	if not _sel_cur_units.is_empty() and _sel_bar_panel != null:
		_sel_bar_panel.visible = true


func _hide_lasso_planner(cancel_map_draft: bool = true) -> void:
	if _lasso_panel != null:
		_lasso_panel.visible = false
	_lasso_candidate_ids.clear()
	if cancel_map_draft and map_ctrl != null:
		map_ctrl.cancel_draft_lasso()
	if not _sel_cur_units.is_empty() and _sel_bar_panel != null:
		_sel_bar_panel.visible = true


func _on_selection_changed(selected_units: Array) -> void:
	_sel_cur_units = selected_units.duplicate()
	if _sel_bar_panel == null:
		return
	if selected_units.is_empty():
		_sel_bar_panel.visible = false
		if _stack_panel != null:
			_stack_panel.visible = false
		if _ctx_sel_hint_lbl != null:
			_ctx_sel_hint_lbl.text = ""
		if _ctx_mode == "army" and _active_tool_mode == "select":
			_set_contextual_mode("")
		return

	var cnt := selected_units.size()
	var inf_c := 0
	var tank_c := 0
	var art_c := 0
	var air_c := 0
	var nav_c := 0
	var hp_sum := 0.0
	var org_sum := 0.0
	for u in selected_units:
		var ut := str(u.get("type", "infantry"))
		var dom := int(u.get("domain", 0))
		if dom == 1:
			air_c += 1
		elif dom == 2:
			nav_c += 1
		elif ut in ["artillery", "mlrs"]:
			art_c += 1
		elif ut in ["ifv", "light_tank", "medium_tank", "mbt"]:
			tank_c += 1
		else:
			inf_c += 1
		hp_sum += clampf(float(u.get("hp", 100.0)) / maxf(1.0, float(u.get("max_hp", 100.0))), 0.0, 1.0)
		org_sum += clampf(float(u.get("org", 100.0)) / maxf(1.0, float(u.get("max_org", 100.0))), 0.0, 1.0)

	var parts: Array[String] = []
	if inf_c > 0: parts.append("Пехота: %d" % inf_c)
	if tank_c > 0: parts.append("Танки: %d" % tank_c)
	if art_c > 0: parts.append("Арт.: %d" % art_c)
	if air_c > 0: parts.append("Авиация: %d" % air_c)
	if nav_c > 0: parts.append("Флот: %d" % nav_c)

	var avg_hp := int(round((hp_sum / float(cnt)) * 100.0))
	var avg_org := int(round((org_sum / float(cnt)) * 100.0))
	_sel_title_lbl.text = "ВЫДЕЛЕНО: %d див." % cnt
	_sel_branches_lbl.text = "  |  ".join(parts)
	_sel_stats_lbl.text = "Боесп.: %d%% | Орг.: %d%%" % [avg_hp, avg_org]
	_sel_stats_lbl.add_theme_color_override("font_color", DesignTokens.ACCENT_GREEN if avg_hp >= 65 else (DesignTokens.ACCENT_AMBER if avg_hp >= 35 else DesignTokens.ACCENT_RED))
	if _ctx_sel_hint_lbl != null:
		_ctx_sel_hint_lbl.text = "[%d див.]" % cnt

	_rebuild_selection_extra_actions(selected_units)

	# Automatically open contextual Army sub-bar when units are selected
	if _ctx_mode != "army":
		_set_contextual_mode("army")
	if _lasso_panel == null or not _lasso_panel.visible:
		_sel_bar_panel.visible = true


func _air_mission_name_ru(m: int) -> String:
	match m:
		1: return "Господство"
		2: return "Штурмовка"
		3: return "Прикрытие"
		4: return "Возврат (RTB)"
		_: return "Резерв"


func _rebuild_selection_extra_actions(selected_units: Array) -> void:
	if _sel_extra_row == null:
		return
	for ch in _sel_extra_row.get_children():
		_sel_extra_row.remove_child(ch)
		ch.queue_free()

	var air_ids: Array[int] = []
	var land_ids: Array[int] = []
	var warship_ids: Array[int] = []
	var lead_transport: Dictionary = {}
	var lead_trade: Dictionary = {}
	var ammo_sum := 0.0
	var fuel_sum := 0.0
	var lead_air_m := 0

	for u in selected_units:
		var uid := int(u.get("id", 0))
		var dom := int(u.get("domain", 0))
		var ut := str(u.get("type", ""))
		if dom == 1:
			if air_ids.is_empty():
				lead_air_m = int(u.get("air_mission", 0))
			air_ids.append(uid)
			ammo_sum += float(u.get("air_ammo", 100.0))
			fuel_sum += float(u.get("air_fuel", 100.0))
		elif dom == 2:
			if ut == "transport_ship":
				if lead_transport.is_empty():
					lead_transport = u
			elif ut == "trade_ship":
				if lead_trade.is_empty():
					lead_trade = u
			else:
				warship_ids.append(uid)
		else:
			land_ids.append(uid)

	var show_extra := false
	if not air_ids.is_empty():
		show_extra = true
		var avg_ammo := int(round(clampf(ammo_sum / float(air_ids.size()), 0.0, 100.0)))
		var avg_fuel := int(round(clampf(fuel_sum / float(air_ids.size()), 0.0, 100.0)))
		var st_lbl := DesignTokens.make_ellipsis_label("БК %d%% | Топл. %d%% | %s" % [avg_ammo, avg_fuel, _air_mission_name_ru(lead_air_m)], 10, DesignTokens.TEXT_PRIMARY)
		st_lbl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		DesignTokens.apply_mono(st_lbl, 10, false, DesignTokens.TEXT_PRIMARY)
		_sel_extra_row.add_child(st_lbl)
		if _sel_hint_lbl != null:
			_sel_hint_lbl.text = "ПКМ по зоне — вылет авиации | Кнопки ниже задают задачу"

		var air_specs := [
			["Господство", 1, "jet", "steel", "Перехват вражеской авиации и прикрытие неба в секторе"],
			["Штурмовка", 2, "jet", "amber", "Удары по наземным войскам, артиллерии и подавление обороны"],
			["Прикрытие", 3, "shield", "normal", "Воздушный зонтик над дружественными войсками и флотом"],
		]
		for sp in air_specs:
			var b := Button.new()
			b.text = str(sp[0])
			b.icon = IconLibrary.get_icon(str(sp[2]))
			b.tooltip_text = str(sp[4])
			b.custom_minimum_size = Vector2(0, 23)
			DesignTokens.style_button(b, str(sp[3]), 6, 2)
			DesignTokens.apply_ui(b, 10, "semibold", DesignTokens.TEXT_BRIGHT)
			var cap_m := int(sp[1])
			var cap_ids := air_ids.duplicate()
			b.pressed.connect(func():
				if map_ctrl != null:
					map_ctrl.start_air_mission_target_mode(cap_ids, cap_m)
					_show_toast("Кликните ЛКМ по сектору для задачи авиации: %s" % _air_mission_name_ru(cap_m), false)
					AudioSynth.play_click()
			)
			_sel_extra_row.add_child(b)
	elif not lead_transport.is_empty():
		show_extra = true
		var sid := int(lead_transport.get("id", 0))
		var ccnt := int(lead_transport.get("cargo_count", 0))
		var st_lbl := DesignTokens.make_ellipsis_label("Десант на борту: %d / 5 див." % ccnt, 10, DesignTokens.ACCENT_AMBER if ccnt > 0 else DesignTokens.TEXT_PRIMARY)
		st_lbl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		DesignTokens.apply_mono(st_lbl, 10, true, DesignTokens.ACCENT_AMBER if ccnt > 0 else DesignTokens.TEXT_PRIMARY)
		_sel_extra_row.add_child(st_lbl)
		if _sel_hint_lbl != null:
			_sel_hint_lbl.text = "ПКМ по воде — плыть | ПКМ по берегу — высадить десант"

		var b_load := Button.new()
		b_load.text = "Погрузить рядом"
		b_load.icon = IconLibrary.get_icon("ship_cargo")
		b_load.tooltip_text = "Погрузить ближайшие ваши наземные дивизии у побережья на этот БДК"
		b_load.custom_minimum_size = Vector2(0, 23)
		DesignTokens.style_button(b_load, "steel", 6, 2)
		DesignTokens.apply_ui(b_load, 10, "semibold", Color("#D7E6EC"))
		b_load.pressed.connect(func():
			_on_load_nearby_onto_transport(sid, float(lead_transport.get("x", 0.0)), float(lead_transport.get("y", 0.0)))
		)
		_sel_extra_row.add_child(b_load)

		var b_dis := Button.new()
		b_dis.text = "Высадить десант"
		b_dis.icon = IconLibrary.get_icon("anchor")
		b_dis.tooltip_text = "Указать точку на побережье для высадки морского десанта"
		b_dis.disabled = (ccnt <= 0)
		b_dis.custom_minimum_size = Vector2(0, 23)
		DesignTokens.style_button(b_dis, "amber", 6, 2)
		DesignTokens.apply_ui(b_dis, 10, "semibold", DesignTokens.TEXT_BRIGHT)
		b_dis.pressed.connect(func():
			if map_ctrl != null:
				map_ctrl.start_disembark_target_mode(sid)
				_show_toast("Кликните ЛКМ по побережью для высадки десанта", false)
				AudioSynth.play_click()
		)
		_sel_extra_row.add_child(b_dis)
	elif not lead_trade.is_empty():
		show_extra = true
		var sid := int(lead_trade.get("id", 0))
		var tr_id := int(lead_trade.get("trade_route_id", 0))
		var st_lbl := DesignTokens.make_ellipsis_label("Торговый конвой: %s" % ("Активный маршрут" if tr_id > 0 else "Ожидает маршрут"), 10, DesignTokens.ACCENT_BLUE if tr_id > 0 else DesignTokens.TEXT_PRIMARY)
		st_lbl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		DesignTokens.apply_mono(st_lbl, 10, false, DesignTokens.ACCENT_BLUE if tr_id > 0 else DesignTokens.TEXT_PRIMARY)
		_sel_extra_row.add_child(st_lbl)
		if _sel_hint_lbl != null:
			_sel_hint_lbl.text = "Назначьте порт назначения для регулярного дохода в казну"

		var b_tr := Button.new()
		b_tr.text = "Торговый маршрут"
		b_tr.icon = IconLibrary.get_icon("trade_route")
		b_tr.custom_minimum_size = Vector2(0, 23)
		DesignTokens.style_button(b_tr, "steel", 6, 2)
		DesignTokens.apply_ui(b_tr, 10, "semibold", Color("#D7E6EC"))
		b_tr.pressed.connect(func():
			if map_ctrl != null:
				map_ctrl.start_trade_port_target_mode(sid)
				_show_toast("Кликните ЛКМ по прибрежному порту назначения для запуска торгового маршрута", false)
				AudioSynth.play_click()
		)
		_sel_extra_row.add_child(b_tr)

		if tr_id > 0:
			var b_can := Button.new()
			b_can.text = "Отменить"
			b_can.custom_minimum_size = Vector2(0, 23)
			DesignTokens.style_button(b_can, "danger", 6, 2)
			DesignTokens.apply_ui(b_can, 10, "semibold", DesignTokens.TEXT_BRIGHT)
			b_can.pressed.connect(func():
				GameBridge.submit_command({"action": "cancel_trade_route", "route_id": tr_id})
				AudioSynth.play_click()
			)
			_sel_extra_row.add_child(b_can)
	elif not warship_ids.is_empty():
		show_extra = true
		var st_lbl := DesignTokens.make_ellipsis_label("Боевой флот (%d кор.) — обстрел берега, эскорт, блокада" % warship_ids.size(), 10, DesignTokens.TEXT_SECONDARY)
		st_lbl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		_sel_extra_row.add_child(st_lbl)
		if _sel_hint_lbl != null:
			_sel_hint_lbl.text = "ПКМ по воде — переход флота (автообход берегов)"

		var b_esc := Button.new()
		b_esc.text = "Эскорт"
		b_esc.icon = IconLibrary.get_icon("shield")
		b_esc.custom_minimum_size = Vector2(0, 23)
		DesignTokens.style_button(b_esc, "steel", 6, 2)
		DesignTokens.apply_ui(b_esc, 10, "semibold", Color("#D7E6EC"))
		var cap_w1 := warship_ids.duplicate()
		b_esc.pressed.connect(func():
			if map_ctrl != null:
				map_ctrl.start_naval_escort_target_mode(cap_w1)
				_show_toast("Кликните ЛКМ по вашему транспортному или торговому кораблю для эскорта", false)
				AudioSynth.play_click()
		)
		_sel_extra_row.add_child(b_esc)

		var b_blk := Button.new()
		b_blk.text = "Блокада"
		b_blk.icon = IconLibrary.get_icon("anchor")
		b_blk.custom_minimum_size = Vector2(0, 23)
		DesignTokens.style_button(b_blk, "amber", 6, 2)
		DesignTokens.apply_ui(b_blk, 10, "semibold", DesignTokens.TEXT_BRIGHT)
		var cap_w2 := warship_ids.duplicate()
		b_blk.pressed.connect(func():
			if map_ctrl != null:
				map_ctrl.start_naval_blockade_target_mode(cap_w2)
				_show_toast("Кликните ЛКМ по вражескому порту или проливу для морской блокады", false)
				AudioSynth.play_click()
		)
		_sel_extra_row.add_child(b_blk)
	elif not land_ids.is_empty():
		if _sel_hint_lbl != null:
			_sel_hint_lbl.text = "ПКМ по карте — марш | ПКМ по БДК — погрузка в десант"
		# Show compact Embark button if player owns at least one transport ship
		var has_trans := false
		if GameBridge.sim != null:
			var my_u: Array = GameBridge.sim.call("get_units_snapshot")
			for mu in my_u:
				if int(mu.get("country_id", 0)) != GameBridge.player_country_id:
					continue
				if str(mu.get("type", "")) == "transport_ship" and int(mu.get("cargo_count", 0)) < 5:
					has_trans = true
					break
		if has_trans:
			show_extra = true
			var st_lbl := DesignTokens.make_ellipsis_label("Морской десант: доступны свободные БДК", 10, DesignTokens.TEXT_SECONDARY)
			st_lbl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
			_sel_extra_row.add_child(st_lbl)
			var b_emb := Button.new()
			b_emb.text = "На транспорт (БДК)"
			b_emb.icon = IconLibrary.get_icon("ship_cargo")
			b_emb.custom_minimum_size = Vector2(0, 23)
			DesignTokens.style_button(b_emb, "steel", 6, 2)
			DesignTokens.apply_ui(b_emb, 10, "semibold", Color("#D7E6EC"))
			var cap_l := land_ids.duplicate()
			b_emb.pressed.connect(func():
				_on_embark_selected_onto_nearest_transport(cap_l)
			)
			_sel_extra_row.add_child(b_emb)

	_sel_extra_row.visible = show_extra
	_update_sel_bar_height()


func _update_sel_bar_height() -> void:
	if _sel_bar_panel == null:
		return
	var h := 94.0 if (_sel_extra_row != null and _sel_extra_row.visible) else 64.0
	_sel_bar_panel.offset_bottom = -92.0
	_sel_bar_panel.offset_top = -92.0 - h


func _on_embark_selected_onto_nearest_transport(land_ids: Array[int]) -> void:
	if GameBridge.sim == null or land_ids.is_empty():
		return
	var my_u: Array = GameBridge.sim.call("get_units_snapshot")
	var ref_x := 0.0
	var ref_y := 0.0
	var ref_n := 0
	for u in _sel_cur_units:
		if int(u.get("domain", 0)) == 0:
			ref_x += float(u.get("x", 0.0))
			ref_y += float(u.get("y", 0.0))
			ref_n += 1
	if ref_n > 0:
		ref_x /= float(ref_n)
		ref_y /= float(ref_n)
	var best_sid := -1
	var best_d := 1e18
	for mu in my_u:
		if int(mu.get("country_id", 0)) != GameBridge.player_country_id:
			continue
		if str(mu.get("type", "")) != "transport_ship" or int(mu.get("cargo_count", 0)) >= 5:
			continue
		var dx := float(mu.get("x", 0.0)) - ref_x
		var dy := float(mu.get("y", 0.0)) - ref_y
		var d2 := dx * dx + dy * dy
		if d2 < best_d:
			best_d = d2
			best_sid = int(mu.get("id", -1))
	if best_sid <= 0:
		_show_toast("Нет свободных десантных кораблей (БДК). Постройте БДК в верфи.", true)
		return
	GameBridge.submit_command({
		"action": "embark_units",
		"unit_ids": land_ids.duplicate(),
		"ship_id": best_sid,
	})
	AudioSynth.play_confirm()


func _on_load_nearby_onto_transport(ship_id: int, sx: float, sy: float) -> void:
	if GameBridge.sim == null or ship_id <= 0:
		return
	var my_u: Array = GameBridge.sim.call("get_units_snapshot")
	var candidates: Array = []
	for mu in my_u:
		if int(mu.get("country_id", 0)) != GameBridge.player_country_id:
			continue
		if int(mu.get("domain", 0)) != 0 or int(mu.get("garrison_base_id", 0)) > 0 or int(mu.get("embarked_ship_id", 0)) > 0:
			continue
		var dx := float(mu.get("x", 0.0)) - sx
		var dy := float(mu.get("y", 0.0)) - sy
		candidates.append([dx * dx + dy * dy, int(mu.get("id", 0))])
	candidates.sort_custom(func(a: Array, b: Array) -> bool: return float(a[0]) < float(b[0]))
	var pick_ids: Array[int] = []
	for i in range(mini(5, candidates.size())):
		pick_ids.append(int(candidates[i][1]))
	if pick_ids.is_empty():
		_show_toast("Рядом с побережьем нет свободных наземных дивизий для погрузки.", true)
		return
	GameBridge.submit_command({
		"action": "embark_units",
		"unit_ids": pick_ids,
		"ship_id": ship_id,
	})
	AudioSynth.play_confirm()


func _on_stop_selected_units_pressed() -> void:
	if map_ctrl == null or map_ctrl.selected_unit_ids.is_empty():
		return
	GameBridge.submit_command({
		"action": "stop_units",
		"unit_ids": map_ctrl.selected_unit_ids.duplicate(),
	})
	_show_toast("Отдан приказ: удерживать текущую позицию (%d див.)" % map_ctrl.selected_unit_ids.size(), false)
	AudioSynth.play_click()


func _on_send_selected_to_nearest_base() -> void:
	if map_ctrl == null or map_ctrl.selected_unit_ids.is_empty() or GameBridge.sim == null:
		return
	var bases: Array = GameBridge.sim.call("get_military_bases_snapshot")
	var best_bid := -1
	var best_name := ""
	var best_d := 1e18
	var ref_x := 0.0
	var ref_y := 0.0
	if not _sel_cur_units.is_empty():
		ref_x = float(_sel_cur_units[0].get("x", 0.0))
		ref_y = float(_sel_cur_units[0].get("y", 0.0))
	for mb in bases:
		if int(mb.get("owner_id", 0)) != GameBridge.player_country_id:
			continue
		if int(mb.get("build_days_left", 0)) > 0:
			continue
		if int(mb.get("garrison_count", 0)) >= int(mb.get("capacity", 15)):
			continue
		var d := Vector2(float(mb.get("x", 0.0)) - ref_x, float(mb.get("y", 0.0)) - ref_y).length_squared()
		if d < best_d:
			best_d = d
			best_bid = int(mb.get("id", 0))
			best_name = str(mb.get("name", "Военная база"))
	if best_bid <= 0:
		_show_toast("Нет готовой военной базы со свободными местами. Постройте базу кнопкой «Военная база» внизу.", true)
		AudioSynth.play_diplo_reject()
		return
	GameBridge.submit_command({
		"action": "garrison_to_base",
		"unit_ids": map_ctrl.selected_unit_ids.duplicate(),
		"base_id": best_bid,
	})
	_show_toast("Отряды направлены в гарнизон: " + best_name, false)
	AudioSynth.play_confirm()


func _on_military_base_clicked(base_id: int) -> void:
	if _city_card_panel != null:
		_city_card_panel.visible = false
	if country_action_dlg != null:
		country_action_dlg.visible = false
	if military_base_dlg != null:
		military_base_dlg.open_for_base(base_id)


func _on_base_deploy_target_requested(base_id: int, unit_ids: Array) -> void:
	if map_ctrl != null:
		map_ctrl.set_deploy_base_target_mode(base_id, unit_ids)
	_show_toast("Укажите кликом ЛКМ на карте точку развёртывания гарнизона", false)


func _on_battle_clicked(attacker_id: int, defender_id: int) -> void:
	if war_analyzer_dlg != null:
		war_analyzer_dlg.open_dialog(attacker_id, defender_id)


func _show_toast(msg: String, is_warning: bool = true) -> void:
	if _toast_panel == null or _toast_lbl == null or msg == "":
		return
	_toast_lbl.text = msg
	var acc := DesignTokens.ACCENT_AMBER if is_warning else DesignTokens.ACCENT_BLUE
	_toast_panel.add_theme_stylebox_override("panel", DesignTokens.make_flat_edges(DesignTokens.BG_ELEVATED, acc, 3, 1, 1, 1, 1, 12, 6))
	_toast_panel.modulate = Color(1.0, 1.0, 1.0, 1.0)
	_toast_panel.visible = true
	if _toast_tween != null and _toast_tween.is_running():
		_toast_tween.kill()
	_toast_tween = create_tween()
	_toast_tween.tween_interval(2.8)
	_toast_tween.tween_property(_toast_panel, "modulate:a", 0.0, 0.45)
	_toast_tween.tween_callback(func(): _toast_panel.visible = false)


func _on_map_cell_hovered(cid: int, rid: int, _cell: Vector2i) -> void:
	if cid == _last_hov_cid and rid == _last_hov_rid:
		return
	_last_hov_cid = cid
	_last_hov_rid = rid
	if GameBridge.sim == null or cid <= 0:
		_hover_lbl.text = "Океан / Международные воды"
		return
	var hinfo: Dictionary = GameBridge.sim.get_country_hover_info(cid, rid)
	if hinfo.is_empty():
		_hover_lbl.text = "Океан / Международные воды"
		return
	_hover_lbl.text = "%s  |  %s (г. %s)  |  Нас.: %s  |  Бункеры: %d  ПВО: %d" % [
		str(hinfo.get("country_name", "")), str(hinfo.get("region_name", "")), str(hinfo.get("city", "")),
		IconLibrary.format_int(int(hinfo.get("population", 0))),
		int(hinfo.get("bunkers", 0)), int(hinfo.get("aa_batteries", 0))
	]


func _on_tool_changed(t: String) -> void:
	_active_tool_mode = t
	match t:
		"select": _tool_lbl.text = "Выбор"
		"lasso_poly":
			_tool_lbl.text = "Лассо"
			if _ctx_mode != "army": _set_contextual_mode("army")
		"lasso_arrow":
			_tool_lbl.text = "Стрела"
			if _ctx_mode != "army": _set_contextual_mode("army")
		"pick_spawn": _tool_lbl.text = "Точка спавна"
		"build_base":
			_tool_lbl.text = "Военная база"
			if _ctx_mode != "build": _set_contextual_mode("build")
		"deploy_base_target": _tool_lbl.text = "Развёртывание"
		"deal_region": _tool_lbl.text = "Сделка (области)"
		"deal_lasso": _tool_lbl.text = "Сделка (лассо)"
		"nuke_tac":
			_tool_lbl.text = "Такт. ЯО"
			if _ctx_mode != "army": _set_contextual_mode("army")
		"nuke_strat":
			_tool_lbl.text = "Страт. МБР"
			if _ctx_mode != "army": _set_contextual_mode("army")
		"disembark_target": _tool_lbl.text = "Высадка десанта"
		"trade_port_target": _tool_lbl.text = "Порт маршрута"
		"naval_escort_target": _tool_lbl.text = "Эскорт судна"
		"naval_blockade_target": _tool_lbl.text = "Морская блокада"
		"air_mission_target": _tool_lbl.text = "Зона авиации"
	_update_bottom_mode_styles()
	if _mil_pick_btn != null:
		DesignTokens.style_button(_mil_pick_btn, "amber" if t == "pick_spawn" else "normal", 7, 3)


func _get_selected_eco_region_id() -> int:
	if _eco_region_opt != null and _eco_region_opt.selected >= 0 and _eco_region_opt.selected < _eco_region_ids.size():
		return _eco_region_ids[_eco_region_opt.selected]
	return _eco_region_ids[0] if _eco_region_ids.size() > 0 else -1


func _get_selected_spawn_region_id() -> int:
	if _mil_spawn_opt != null and _mil_spawn_opt.selected >= 0 and _mil_spawn_opt.selected < _mil_spawn_ids.size():
		return _mil_spawn_ids[_mil_spawn_opt.selected]
	if _selected_spawn_id != 0 and _mil_spawn_ids.has(_selected_spawn_id):
		return _selected_spawn_id
	return _get_selected_eco_region_id()


func _sync_country_regions(force: bool = false) -> void:
	var s := GameBridge.sim
	if s == null or not s.is_initialized():
		return
	var cur_cid := GameBridge.player_country_id
	var vers: PackedInt64Array = s.get_regions_and_bases_version()
	var rver: int = int(vers[0]) if vers.size() >= 2 else -1
	var bver: int = int(vers[1]) if vers.size() >= 2 else -1
	if not force and _last_regions_cid == cur_cid and rver == _last_regions_ver and bver == _last_bases_ver and _eco_region_ids.size() > 0:
		return
	_last_regions_ver = rver
	_last_bases_ver = bver
	var regs: Array = s.get_country_regions(cur_cid)
	var bases: Array = s.get_military_bases_snapshot()
	var my_bases: Array = []
	var bparts: PackedStringArray = PackedStringArray()
	for mb in bases:
		if int(mb.get("owner_id", 0)) == cur_cid and int(mb.get("build_days_left", 0)) <= 0:
			my_bases.append(mb)
			bparts.append("%d:%d" % [int(mb.get("id", 0)), int(mb.get("level", 1))])
	var bsig := ",".join(bparts)

	if not force and _last_regions_cid == cur_cid and regs.size() == _eco_region_ids.size() and _eco_region_ids.size() > 0 and bsig == _mil_bases_sig:
		return
	_last_regions_cid = cur_cid
	_mil_bases_sig = bsig
	regs.sort_custom(func(a: Dictionary, b: Dictionary) -> bool:
		var ca := 1 if bool(a.get("is_capital", false)) else 0
		var cb := 1 if bool(b.get("is_capital", false)) else 0
		if ca != cb:
			return ca > cb
		return int(a.get("population", 0)) > int(b.get("population", 0))
	)
	var country_switched := (_last_regions_cid != cur_cid)
	var prev_eco := -1 if country_switched else _get_selected_eco_region_id()
	var prev_spawn := 0 if country_switched else (_selected_spawn_id if _selected_spawn_id != 0 else _get_selected_spawn_region_id())
	if country_switched:
		_selected_spawn_id = 0
	_eco_region_opt.clear()
	if _mil_spawn_opt != null:
		_mil_spawn_opt.clear()
	_eco_region_ids.clear()
	_mil_spawn_ids.clear()

	var pick_eco := 0
	var pick_spawn := -1
	var capital_spawn_idx := 0
	# Put player's operational Military Bases right at the top of the Army spawn dropdown!
	if _mil_spawn_opt != null:
		for mb in my_bases:
			var neg_id := -int(mb.get("id", 0))
			var blbl := "[База] %s (%d/%d)" % [str(mb.get("name", "")), int(mb.get("garrison_count", 0)), int(mb.get("capacity", 15))]
			_mil_spawn_ids.append(neg_id)
			_mil_spawn_opt.add_item(blbl)
			if neg_id == prev_spawn:
				pick_spawn = _mil_spawn_ids.size() - 1

	for i in range(regs.size()):
		var r: Dictionary = regs[i]
		var rid := int(r["id"])
		var label_txt := "%s (г. %s)%s" % [
			str(r["name"]), str(r["city"]),
			" [Столица]" if bool(r.get("is_capital", false)) else ""
		]
		_eco_region_ids.append(rid)
		_eco_region_opt.add_item(label_txt)
		if rid == prev_eco:
			pick_eco = i
		if _mil_spawn_opt != null:
			_mil_spawn_ids.append(rid)
			_mil_spawn_opt.add_item(label_txt)
			if i == 0:
				capital_spawn_idx = _mil_spawn_ids.size() - 1
			if rid == prev_spawn:
				pick_spawn = _mil_spawn_ids.size() - 1
	if _eco_region_ids.size() > 0:
		_eco_region_opt.selected = pick_eco
	if _mil_spawn_opt != null and _mil_spawn_ids.size() > 0:
		if pick_spawn < 0:
			pick_spawn = clampi(capital_spawn_idx, 0, _mil_spawn_ids.size() - 1)
		_mil_spawn_opt.selected = pick_spawn
		_selected_spawn_id = _mil_spawn_ids[pick_spawn]


func _force_refresh_active_tab() -> void:
	_tech_dirty_sig = ""
	_mil_dirty_sig = ""
	_diplo_dirty_sig = ""
	_eco_queue_sig = ""
	if not visible or GameBridge.sim == null:
		return
	_sync_country_regions(false)
	match _drawer_tabs.current_tab:
		0:
			_sync_laws_from_country()
			_refresh_region_stats()
			_refresh_construction_queue()
		1: _refresh_tech_tab()
		2: _refresh_military_tab()
		3: _refresh_diplomacy_tab()
		4:
			_refresh_saves_list()
			_refresh_net_info()


func refresh_hud() -> void:
	var s := GameBridge.sim
	if not visible or s == null or not s.is_initialized():
		return
	var cid := GameBridge.player_country_id
	var c: Dictionary = s.get_hud_fast_snapshot(cid)
	if c.is_empty():
		return

	var iso := str(c.get("iso", ""))
	var fsig := "%s|%s|%s|%s|%s|%s" % [iso, str(c.get("flag_layout", "")), str(c.get("flag_c1", "")), str(c.get("flag_c2", "")), str(c.get("flag_c3", "")), str(c.get("flag_emblem", ""))]
	if fsig != _last_flag_sig:
		_last_flag_sig = fsig
		_flag_btn.texture_normal = FlagGenerator.get_flag_texture(
			str(c.get("flag_layout", "h_tri")), str(c.get("flag_c1", "#FFFFFF")),
			str(c.get("flag_c2", "#0039A6")), str(c.get("flag_c3", "#D52B1E")),
			str(c.get("flag_emblem", "none")), 48, 32, iso
		)

	var full_cname := ("%s — %s" % [GameBridge.player_nickname, str(c.get("name", ""))]) if GameBridge.is_multiplayer else str(c.get("name", ""))
	_country_name_lbl.text = full_cname
	_country_name_lbl.tooltip_text = full_cname
	if _coop_btn != null:
		_coop_btn.visible = GameBridge.is_multiplayer
		if GameBridge.is_multiplayer:
			var mcnt := maxi(1, GameBridge.get_country_players(cid).size())
			if _layout_tier >= 2:
				_coop_btn.text = "(%d)" % mcnt
			elif _layout_tier == 1:
				_coop_btn.text = "Кооп (%d)" % mcnt
			else:
				_coop_btn.text = "Страна (%d)" % mcnt

	# 1. Казна (+доход/д) + detailed resource tooltip
	var inc := float(c.get("daily_income", 0.0))
	_treasury_lbl.text = IconLibrary.format_int(int(c.get("treasury", 0.0)))
	_income_lbl.text = "(%+.1f)" % inc
	_income_lbl.add_theme_color_override("font_color", DesignTokens.ACCENT_GREEN if inc >= 0.0 else DesignTokens.ACCENT_RED)
	_treasury_box.tooltip_text = (
		"Казна государства: %s (доход %+.1f/день)\n" +
		"ВВП: $%.1f млрд\n" +
		"Запасы сырья: Нефть %.0f | Сталь %.0f | Вольфрам %.0f | Уран %.0f | Энергия %+.0f"
	) % [
		IconLibrary.format_int(int(c.get("treasury", 0.0))), inc, float(c.get("gdp", 0.0)),
		float(c.get("oil", 0.0)), float(c.get("steel", 0.0)), float(c.get("tungsten", 0.0)),
		float(c.get("uranium", 0.0)), float(c.get("power", 0.0))
	]

	# 2. Население (compact on narrow viewports, exact in tooltip and wide screens)
	var tot_pop := int(c.get("population", 0))
	var civ_pop := int(c.get("civilian_population", tot_pop))
	var mp := int(c.get("manpower", 0))
	var army_p := int(c.get("army_personnel", 0))
	_last_total_pop = maxi(100, tot_pop)
	var vp_w_now := get_viewport_rect().size.x if is_inside_tree() else 1600.0
	_pop_lbl.text = IconLibrary.format_int(tot_pop) if vp_w_now >= 1480.0 else IconLibrary.format_pop_short(tot_pop)
	_pop_box.tooltip_text = (
		"Общее население: %s чел.\n" +
		"Гражданское население: %s чел.\n" +
		"В резерве (рекруты): %s чел.\n" +
		"Действующая армия: %s чел.\n" +
		"Вместимость жилых домов: %s мест"
	) % [
		IconLibrary.format_int(tot_pop), IconLibrary.format_int(civ_pop),
		IconLibrary.format_int(mp), IconLibrary.format_int(army_p),
		IconLibrary.format_int(int(c.get("housing_capacity", 0)))
	]

	# 3. Рекруты
	_mp_lbl.text = IconLibrary.format_pop_short(mp)
	var pend := int(c.get("pending_mobilization", 0))
	var pdays := int(c.get("mobilization_days_left", 0))
	_mp_box.tooltip_text = (
		"Доступный военный резерв (рекруты): %s чел.\n" +
		"Уровень мобилизации: %.1f%%\n%s"
	) % [
		IconLibrary.format_int(mp), float(c.get("mobilization_ratio_pct", 0.0)),
		("Идёт призыв: +%s чел. (осталось %d дн.)" % [IconLibrary.format_int(pend), pdays]) if pend > 0 else "Откройте вкладку «Армия и население» для выборочной мобилизации"
	]

	# 4. Стабильность
	_stab_lbl.text = "%.0f%%" % float(c.get("stability", 0.0))
	_stab_box.tooltip_text = "Стабильность: %.1f%%\nСчастье граждан: %.1f%%\nВлияние мобилизации на заводы: -%.1f%%" % [
		float(c.get("stability", 0.0)), float(c.get("happiness", 0.0)), float(c.get("mobilization_factory_penalty_pct", 0.0))
	]

	# 5. Политическая власть
	_pp_lbl.text = "%.0f" % float(c.get("political_power", 0.0))
	_pp_box.tooltip_text = "Политическая власть государства (используется для реформ и дипломатии)"

	# 6. Дивизии / Лимит снабжения
	var ucnt := int(c.get("unit_count", 0))
	var sup_lim := int(c.get("supply_limit", 12))
	var upk_d := float(c.get("army_upkeep_daily", 0.0))
	var oil_d := float(c.get("army_oil_daily", 0.0))
	var over_pen := float(c.get("over_supply_penalty_pct", 0.0))
	var nt := int(c.get("nukes_tactical", 0))
	var ns := int(c.get("nukes_strategic", 0))
	_army_lbl.text = "%d/%d" % [ucnt, sup_lim]
	_army_lbl.add_theme_color_override("font_color", DesignTokens.ACCENT_RED if ucnt > sup_lim else DesignTokens.TEXT_PRIMARY)
	var over_note := ("\nПРЕВЫШЕН ЛИМИТ СНАБЖЕНИЯ (+%.0f%%): содержание резко выросло, боеспособность снижена!" % over_pen) if ucnt > sup_lim else "\nСнабжение в норме (лимит растёт от военных заводов и инфраструктуры)"
	_army_box.tooltip_text = "Дивизий: %d / лимит снабжения %d\nЛичный состав: %s чел.\nСодержание армии: -%.1f казны/д, -%.1f нефти/д\nЯдерный арсенал: %d такт., %d страт.%s" % [
		ucnt, sup_lim, IconLibrary.format_int(army_p), upk_d, oil_d, nt, ns, over_note
	]

	# 7. Активные войны
	var my_wars: Array = c.get("war_details", [])
	var at_war_now := my_wars.size() > 0
	_wars_lbl.text = str(my_wars.size())
	_wars_lbl.add_theme_color_override("font_color", DesignTokens.ACCENT_RED if at_war_now else DesignTokens.TEXT_SECONDARY)
	if _wars_box is PanelContainer:
		var wkey: int = (_layout_tier << 1) | (1 if at_war_now else 0)
		if wkey != _wars_box_last_key:
			_wars_box_last_key = wkey
			if not _wars_sb_cache.has(wkey):
				_wars_sb_cache[wkey] = DesignTokens.make_recessed_cell(6 if _layout_tier <= 1 else 4, 2, DesignTokens.ACCENT_RED if at_war_now else DesignTokens.BORDER_GRID)
			(_wars_box as PanelContainer).add_theme_stylebox_override("panel", _wars_sb_cache[wkey])
	if my_wars.is_empty():
		_wars_box.tooltip_text = "Ваша страна находится в состоянии мира.\nВсего войн в мире: %d" % int(c.get("active_wars", 0))
	else:
		var wlines: Array[String] = []
		for w in my_wars:
			wlines.append("%s (%s)" % [str(w.get("name", "")), str(w.get("goal_ru", ""))])
		_wars_box.tooltip_text = "Активные войны вашей страны:\n- " + "\n- ".join(wlines)

	_date_lbl.text = str(c.get("date", "01.01.2026"))

	_ping_box.visible = GameBridge.is_multiplayer and GameBridge.net != null
	if _ping_box.visible:
		_ping_lbl.text = "%d мс" % int(GameBridge.net.call("get_ping_ms"))
	_refresh_net_diag()

	if _drawer_open:
		var tab_idx := _drawer_tabs.current_tab
		if tab_idx == 0:
			_sync_country_regions(false)
			_refresh_region_stats()
			_refresh_construction_queue()
		elif tab_idx == 1:
			_refresh_tech_tab()
		elif tab_idx == 2:
			_sync_country_regions(false)
			_refresh_military_tab(c)
		elif tab_idx == 3:
			_refresh_diplomacy_tab()
		elif tab_idx == 4:
			_refresh_net_info()

	if country_action_dlg != null and country_action_dlg.visible:
		if _city_card_panel != null and _city_card_panel.visible:
			_city_card_panel.visible = false
		country_action_dlg.refresh_content()
	if passport_dlg != null and passport_dlg.visible:
		passport_dlg.refresh_content(false)
	if _city_card_panel != null and _city_card_panel.visible:
		_refresh_city_card()
	_refresh_aid_requests_cards()


func _sync_laws_from_country() -> void:
	if GameBridge.sim == null:
		return
	var cid := GameBridge.player_country_id
	if _laws_synced_cid == cid:
		return
	var c: Dictionary = GameBridge.sim.call("get_country_info", cid)
	if c.is_empty():
		return
	_laws_synced_cid = cid
	var gidx := GOV_KEYS.find(str(c.get("government", "democracy")))
	if gidx >= 0 and _gov_opt != null:
		_gov_opt.selected = gidx
	if _consc_opt != null:
		_consc_opt.selected = clampi(int(c.get("conscription_law", 1)), 0, CONSC_NAMES.size() - 1)
	if _tax_opt != null:
		_tax_opt.selected = clampi(int(c.get("tax_law", 2)), 0, TAX_NAMES.size() - 1)


func _refresh_region_stats() -> void:
	var rid := _get_selected_eco_region_id()
	if rid <= 0 or GameBridge.sim == null: return
	var r: Dictionary = GameBridge.sim.call("get_region_info", rid)
	if r.is_empty(): return
	var c_fast: Dictionary = GameBridge.sim.call("get_hud_fast_snapshot", GameBridge.player_country_id)
	var flvl := int(r.get("fallout_level", 0))
	var rad_line := ("\nРадиационное заражение: %d%% (снижает выпуск и рост населения)" % int(round(float(flvl) / 15.0 * 100.0))) if flvl > 0 else ""
	var mt_inc := float(c_fast.get("maritime_trade_income", 0.0))
	var mt_cnt := int(c_fast.get("active_trade_routes", 0))
	var trade_line := ("\nМорская торговля страны: +%.1f/д (%d активн. марш.)" % [mt_inc, mt_cnt]) if (mt_cnt > 0 or mt_inc > 0.05) else ""
	_eco_region_stats.text = (
		"Население: %s / Жилой фонд: %s (%d кв. домов)\n" +
		"Заводы: %d гражд. / %d воен. / %d верфей | Электро: %d\n" +
		"Оборона: Бункеры %d/5 | ПВО %d/5 | Убежища %d/10 | Шахты: %d%s%s"
	) % [
		IconLibrary.format_int(int(r.get("population", 0))),
		IconLibrary.format_int(int(r.get("housing_capacity", 0))),
		int(r.get("housing_districts", 0)),
		int(r.get("civ_factories", 0)), int(r.get("mil_factories", 0)), int(r.get("dockyards", 0)),
		int(r.get("power_plants", 0)),
		int(r.get("bunkers", 0)), int(r.get("aa_batteries", 0)), int(r.get("shelters", 0)), int(r.get("nuclear_silos", 0)),
		rad_line, trade_line
	]


func _refresh_construction_queue() -> void:
	if _eco_queue_box == null or GameBridge.sim == null:
		return
	var q: Array = GameBridge.sim.call("get_construction_queue", GameBridge.player_country_id)
	var parts: Array[String] = []
	for item in q:
		parts.append("%d:%d:%s" % [int(item.get("id", 0)), int(item.get("days_left", 0)), str(item.get("started_by", ""))])
	var sig := ",".join(parts)
	if sig == _eco_queue_sig:
		return
	_eco_queue_sig = sig

	for ch in _eco_queue_box.get_children():
		_eco_queue_box.remove_child(ch)
		ch.queue_free()

	if q.is_empty():
		var empty_l := Label.new()
		empty_l.text = "Очередь пуста — выберите объект выше для начала строительства."
		empty_l.autowrap_mode = TextServer.AUTOWRAP_WORD
		empty_l.add_theme_font_size_override("font_size", 11)
		empty_l.add_theme_color_override("font_color", Color(0.56, 0.66, 0.78))
		_eco_queue_box.add_child(empty_l)
		return

	for item in q:
		var card := PanelContainer.new()
		card.add_theme_stylebox_override("panel", DesignTokens.make_recessed_cell(8, 6))
		var cvb := VBoxContainer.new()
		cvb.add_theme_constant_override("separation", 3)
		card.add_child(cvb)
		var hdr := Label.new()
		var by_nick := str(item.get("started_by", ""))
		var by_suffix := ("  |  Запущено: %s" % by_nick) if by_nick != "" else ""
		hdr.text = "%s — г. %s (осталось %d/%d дн.)%s" % [
			str(item.get("building_name", "")),
			str(item.get("city_name", "")),
			int(item.get("days_left", 0)),
			int(item.get("total_days", 1)),
			by_suffix
		]
		hdr.autowrap_mode = TextServer.AUTOWRAP_WORD
		DesignTokens.apply_ui(hdr, 11, "medium", DesignTokens.TEXT_PRIMARY)
		cvb.add_child(hdr)
		var pb := ProgressBar.new()
		pb.max_value = 100.0
		pb.value = float(item.get("progress_pct", 0.0))
		pb.custom_minimum_size = Vector2(0, 10)
		pb.show_percentage = false
		pb.add_theme_stylebox_override("background", DesignTokens.make_progress_bg())
		pb.add_theme_stylebox_override("fill", DesignTokens.make_progress_fill(DesignTokens.ACCENT_AMBER))
		cvb.add_child(pb)
		_eco_queue_box.add_child(card)


func _refresh_tech_tab() -> void:
	var cid := GameBridge.player_country_id
	var c: Dictionary = GameBridge.sim.call("get_country_info", cid)
	var techs: Array = GameBridge.sim.call("get_tech_tree_for_country", cid)
	var active_id := str(c.get("active_research", ""))
	var active_by := str(c.get("active_research_by", ""))
	var active_ru := active_id
	for t in techs:
		if str(t.get("id", "")) == active_id:
			active_ru = str(t.get("name", active_id))
			break
	if active_id != "":
		var pct := clampf(float(c.get("research_progress", 0.0)) / maxf(1.0, float(c.get("research_cost", 100.0))) * 100.0, 0.0, 100.0)
		var by_str := (" | Запущено: %s" % active_by) if active_by != "" else ""
		_tech_active_lbl.text = "Изучается: %s (%.1f%%)%s" % [active_ru, pct, by_str]
		_tech_progress.value = pct
		if _tech_cancel_btn != null:
			_tech_cancel_btn.visible = true
	else:
		_tech_active_lbl.text = "Выберите технологию для изучения:"
		_tech_progress.value = 0.0
		if _tech_cancel_btn != null:
			_tech_cancel_btn.visible = false

	var br_filter: String = TECH_BRANCHES[clampi(_tech_branch_opt.selected, 0, TECH_BRANCHES.size() - 1)]
	var done_cnt := 0
	for t in techs:
		if bool(t.get("completed", false)): done_cnt += 1
	var sig := "%s|%s|%d" % [br_filter, active_id, done_cnt]
	if sig == _tech_dirty_sig:
		return
	_tech_dirty_sig = sig

	for ch in _tech_list_box.get_children():
		_tech_list_box.remove_child(ch)
		ch.queue_free()

	for t in techs:
		if br_filter != "all" and str(t.get("branch", "")) != br_filter:
			continue
		var card := PanelContainer.new()
		var done := bool(t.get("completed", false))
		var act := bool(t.get("active", false))
		var unl := bool(t.get("unlockable", false))
		card.add_theme_stylebox_override("panel", DesignTokens.make_flat(
			DesignTokens.BG_ELEVATED if (unl or act or done) else DesignTokens.BG_RECESSED,
			DesignTokens.ACCENT_BLUE if act else (DesignTokens.ACCENT_GREEN if done else DesignTokens.BORDER_GRID),
			1, 1, 9, 7))
		var cvb := VBoxContainer.new()
		cvb.add_theme_constant_override("separation", 4)
		card.add_child(cvb)
		var row := HBoxContainer.new()
		row.add_theme_constant_override("separation", 6)
		cvb.add_child(row)
		var nm := DesignTokens.make_ellipsis_label("[Ур.%d] %s" % [int(t.get("tier", 1)), str(t.get("name", ""))], 12,
			DesignTokens.ACCENT_GREEN if done else (DesignTokens.ACCENT_BLUE if act else (DesignTokens.TEXT_PRIMARY if unl else DesignTokens.TEXT_DISABLED)),
			false, "semibold")
		nm.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		row.add_child(nm)

		var btn := Button.new()
		if done:
			btn.text = "Изучено"; btn.icon = IconLibrary.get_icon("check"); btn.disabled = true
			DesignTokens.style_button(btn, "sage", 7, 3)
		elif act:
			btn.text = "В процессе"; btn.icon = IconLibrary.get_icon("tech"); btn.disabled = true
			DesignTokens.style_button(btn, "steel", 7, 3)
		elif unl:
			btn.text = "Изучить (%.0f)" % float(t.get("cost", 100.0))
			DesignTokens.style_button(btn, "amber", 8, 3)
			var tid := str(t.get("id", ""))
			btn.pressed.connect(func():
				GameBridge.submit_command({"action": "research", "tech_id": tid})
				_tech_dirty_sig = ""
				AudioSynth.play_confirm()
			)
		else:
			btn.text = "Закрыто"; btn.icon = IconLibrary.get_icon("lock"); btn.disabled = true
			DesignTokens.style_button(btn, "recessed", 7, 3)
		row.add_child(btn)

		var desc := Label.new()
		desc.text = str(t.get("desc", ""))
		desc.autowrap_mode = TextServer.AUTOWRAP_WORD
		DesignTokens.apply_ui(desc, 11, "regular", DesignTokens.TEXT_SECONDARY)
		cvb.add_child(desc)
		_tech_list_box.add_child(card)


func _refresh_military_tab(hud_snap: Dictionary = {}) -> void:
	var s := GameBridge.sim
	if s == null:
		return
	var cid := GameBridge.player_country_id
	var cinfo: Dictionary = hud_snap if not hud_snap.is_empty() else s.get_hud_fast_snapshot(cid)
	if not cinfo.is_empty():
		var tot := maxi(100, int(cinfo.get("population", 100)))
		var civ := int(cinfo.get("civilian_population", tot))
		var mp := int(cinfo.get("manpower", 0))
		var army_p := int(cinfo.get("army_personnel", 0))
		_last_total_pop = tot
		_mob_summary_lbl.text = "Гражданские: %s | Резерв (рекруты): %s | В армии: %s" % [
			IconLibrary.format_pop_short(civ),
			IconLibrary.format_pop_short(mp),
			IconLibrary.format_int(army_p)
		]
		var pend := int(cinfo.get("pending_mobilization", 0))
		var pdays := int(cinfo.get("mobilization_days_left", 0))
		_mob_pending_lbl.visible = pend > 0
		if pend > 0:
			_mob_pending_lbl.text = "Идёт призыв: +%s чел. (осталось %d дн.)" % [IconLibrary.format_int(pend), pdays]
		var max_mob_spin := maxi(100, int(floor(float(tot) * 0.25)))
		_mob_spin.max_value = max_mob_spin
		_mob_spin.step = 10000 if tot >= 1000000 else (1000 if tot >= 50000 else 50)
		_update_mobilization_preview()

		if _mil_supply_lbl != null:
			var ucnt_m := int(cinfo.get("unit_count", 0))
			var slim_m := int(cinfo.get("supply_limit", 12))
			var upk_m := float(cinfo.get("army_upkeep_daily", 0.0))
			var pcnt_m := int(cinfo.get("unit_prod_count", 0))
			var pcap_m := int(cinfo.get("unit_prod_cap", 4))
			_mil_supply_lbl.text = "Лимит: %d/%d див. | Содерж.: -%.1f к./д | Сборка: %d/%d" % [ucnt_m, slim_m, upk_m, pcnt_m, pcap_m]
			_mil_supply_lbl.add_theme_color_override("font_color", Color(0.98, 0.46, 0.36) if ucnt_m > slim_m else Color(0.68, 0.82, 0.96))

	# Refresh Unit Assembly Queue (armor, aviation, navy)
	if _mil_prod_box != null:
		var uq: Array = s.get_unit_production_queue(cid)
		var qparts: Array[String] = []
		for qi in uq:
			qparts.append("%d:%d" % [int(qi.get("id", 0)), int(qi.get("days_left", 0))])
		var qsig := ",".join(qparts)
		if qsig != _mil_prod_sig:
			_mil_prod_sig = qsig
			for ch in _mil_prod_box.get_children():
				_mil_prod_box.remove_child(ch)
				ch.queue_free()
			_mil_prod_box.visible = not uq.is_empty()
			if not uq.is_empty():
				var qhdr := Label.new()
				qhdr.text = "Очередь сборки техники (%d)" % uq.size()
				qhdr.add_theme_font_size_override("font_size", 10)
				qhdr.add_theme_color_override("font_color", Color(0.96, 0.82, 0.36))
				_mil_prod_box.add_child(qhdr)
				for idx_q in range(mini(uq.size(), 8)):
					var item: Dictionary = uq[idx_q]
					var ql := Label.new()
					ql.text = "  %s — г. %s (%d/%d дн.)" % [
						str(item.get("unit_name", "")), str(item.get("city_name", "")),
						int(item.get("days_left", 1)), int(item.get("total_days", 1))
					]
					ql.add_theme_font_override("font", IconLibrary.get_mono_font(false))
					ql.add_theme_font_size_override("font_size", 10)
					ql.add_theme_color_override("font_color", Color(0.76, 0.88, 0.98))
					_mil_prod_box.add_child(ql)
				if uq.size() > 8:
					var ml := Label.new()
					ml.text = "  ... и ещё %d в производстве" % (uq.size() - 8)
					ml.add_theme_font_size_override("font_size", 10)
					ml.add_theme_color_override("font_color", Color(0.58, 0.70, 0.84))
					_mil_prod_box.add_child(ml)

	# Quick signature check BEFORE fetching full catalog & custom_variants!
	var mil_have := int(cinfo.get("mil_factories_total", 0))
	var cvar_cnt := int(cinfo.get("custom_variants_count", 0))
	var quick_sig := "%d|%s|%d|%d|%s" % [cid, _mil_filter, cvar_cnt, mil_have, str(cinfo.get("active_research", ""))]
	if quick_sig == _mil_dirty_sig:
		return
	var cat: Array = s.get_unit_catalog_for_country(cid)
	var custom_vars: Array = []
	if cvar_cnt > 0:
		custom_vars = s.get_country_info(cid).get("custom_variants", [])
	_mil_dirty_sig = quick_sig

	for ch in _mil_list_box.get_children():
		_mil_list_box.remove_child(ch)
		ch.queue_free()

	for u in cat:
		if not _unit_matches_filter(u):
			continue
		var utype := str(u.get("id", "infantry"))
		var uname := str(u.get("name", ""))
		var umodel := str(u.get("model_name", ""))
		var unl := bool(u.get("unlocked", true))

		var card := PanelContainer.new()
		card.add_theme_stylebox_override("panel", DesignTokens.make_flat(
			DesignTokens.BG_ELEVATED if unl else DesignTokens.BG_RECESSED,
			DesignTokens.BORDER_GRID if unl else Color(0.14, 0.15, 0.13, 0.75),
			1, 1, 7, 4))
		var h := HBoxContainer.new()
		h.add_theme_constant_override("separation", 7)
		h.alignment = BoxContainer.ALIGNMENT_CENTER
		card.add_child(h)

		# Pixel-art equipment model preview (38x38 Nearest — preserved crisp pixel art!)
		var icon_frame := PanelContainer.new()
		icon_frame.custom_minimum_size = Vector2(40, 40)
		icon_frame.add_theme_stylebox_override("panel", DesignTokens.make_recessed_cell(2, 2))
		var sp_rect := TextureRect.new()
		sp_rect.texture = IconLibrary.get_sprite("unit_" + utype)
		sp_rect.custom_minimum_size = Vector2(36, 36)
		sp_rect.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
		sp_rect.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
		sp_rect.texture_filter = CanvasItem.TEXTURE_FILTER_NEAREST
		if not unl:
			sp_rect.modulate = Color(0.55, 0.56, 0.52, 0.72)
		icon_frame.add_child(sp_rect)
		h.add_child(icon_frame)

		# Compact 2-line info: Title + 3 main stats (Attack, Defense, Cost & Recruits)
		var info_vb := VBoxContainer.new()
		info_vb.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		info_vb.add_theme_constant_override("separation", 2)
		h.add_child(info_vb)

		var l1 := DesignTokens.make_ellipsis_label(
			("%s — %s" % [uname, umodel]) if (umodel != "" and umodel != uname) else uname,
			11, DesignTokens.TEXT_PRIMARY if unl else DesignTokens.TEXT_DISABLED, false, "semibold")
		l1.tooltip_text = l1.text
		info_vb.add_child(l1)

		var l2 := DesignTokens.make_ellipsis_label("", 10, DesignTokens.TEXT_SECONDARY, true)
		var b_days := int(u.get("build_days", 0))
		var req_mf := int(u.get("req_mil_factories", 0))
		var d_tag := (" | %d дн." % b_days) if b_days > 0 else ""
		l2.text = "Атк %.0f | Защ %.0f | %.0f к., %s%s" % [
			float(u.get("attack", 0)), float(u.get("defense", 0)),
			float(u.get("cost_treasury", 0)), IconLibrary.format_pop_short(int(u.get("cost_manpower", 0))), d_tag
		]
		info_vb.add_child(l2)

		var full_tip := "%s\nЦена: %.0f казны, %.0f стали, %.0f нефти, %.0f вольфрама | Рекруты: %s\nСодержание: -%.1f к./д, -%.2f нефти/д | Сборка: %s | Воен. заводы: %d/%d" % [
			l1.text, float(u.get("cost_treasury", 0)), float(u.get("cost_steel", 0)),
			float(u.get("cost_oil", 0)), float(u.get("cost_tungsten", 0)),
			IconLibrary.format_int(int(u.get("cost_manpower", 0))),
			float(u.get("daily_upkeep", 2.6)), float(u.get("daily_oil", 0.15)),
			("%d дн." % b_days) if b_days > 0 else "сразу", mil_have, req_mf
		]
		card.tooltip_text = full_tip

		# Quick-order buttons: +1 and +5
		var fac_ok := (mil_have >= req_mf)
		if unl and fac_ok:
			var b1 := Button.new()
			b1.text = "+1"
			b1.tooltip_text = full_tip
			b1.custom_minimum_size = Vector2(36, 30)
			DesignTokens.style_button(b1, "normal", 4, 2)
			DesignTokens.apply_mono(b1, 11, true, DesignTokens.TEXT_PRIMARY)
			var cap_u := utype
			b1.pressed.connect(func(): _train_units_batch(cap_u, 1))
			h.add_child(b1)

			var b5 := Button.new()
			b5.text = "+5"
			b5.tooltip_text = "Заказать 5 ед. (с учётом ресурсов и линий сборки)"
			b5.custom_minimum_size = Vector2(36, 30)
			DesignTokens.style_button(b5, "amber", 4, 2)
			DesignTokens.apply_mono(b5, 11, true, DesignTokens.TEXT_BRIGHT)
			b5.pressed.connect(func(): _train_units_batch(cap_u, 5))
			h.add_child(b5)
		else:
			var lock_b := Button.new()
			lock_b.text = ("Зав. %d/%d" % [mil_have, req_mf]) if unl else "Закрыто"
			lock_b.icon = IconLibrary.get_icon("lock")
			lock_b.disabled = true
			lock_b.tooltip_text = ("Требуется минимум %d военных заводов (сейчас: %d)" % [req_mf, mil_have]) if unl else "Требуется исследование в разделе «Наука»"
			DesignTokens.style_button(lock_b, "recessed", 5, 2)
			lock_b.add_theme_font_size_override("font_size", 10)
			h.add_child(lock_b)

		_mil_list_box.add_child(card)

		for v in custom_vars:
			if str(v.get("base_type", "")) == utype:
				var vrow_card := PanelContainer.new()
				vrow_card.add_theme_stylebox_override("panel", DesignTokens.make_flat(DesignTokens.BG_AMBER_DIM, DesignTokens.ACCENT_AMBER, 1, 1, 7, 3))
				var vh := HBoxContainer.new()
				vh.add_theme_constant_override("separation", 5)
				vrow_card.add_child(vh)
				var vl := DesignTokens.make_ellipsis_label("КБ: %s (атака x%.2f)" % [str(v["name"]), float(v["atk_mult"])], 10, DesignTokens.ACCENT_AMBER, true)
				vl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
				vh.add_child(vl)
				var vn := str(v["name"])
				var cap_ut := utype
				var vb1 := Button.new()
				vb1.text = "+1"
				vb1.custom_minimum_size = Vector2(32, 24)
				DesignTokens.style_button(vb1, "normal", 4, 2)
				DesignTokens.apply_mono(vb1, 10, true, DesignTokens.TEXT_PRIMARY)
				vb1.pressed.connect(func(): _train_units_batch(cap_ut, 1, vn))
				vh.add_child(vb1)
				var vb5 := Button.new()
				vb5.text = "+5"
				vb5.custom_minimum_size = Vector2(32, 24)
				DesignTokens.style_button(vb5, "amber", 4, 2)
				DesignTokens.apply_mono(vb5, 10, true, DesignTokens.TEXT_BRIGHT)
				vb5.pressed.connect(func(): _train_units_batch(cap_ut, 5, vn))
				vh.add_child(vb5)
				_mil_list_box.add_child(vrow_card)


func _refresh_diplomacy_tab() -> void:
	if GameBridge.sim == null: return
	var me: Dictionary = GameBridge.sim.call("get_country_info", GameBridge.player_country_id)
	var all_c: Array = GameBridge.sim.call("get_all_countries_summary")
	var als: Array = GameBridge.sim.call("get_alliances_list")
	var cols: Array = me.get("colonies", [])
	var my_wars: Array = me.get("wars", [])
	var sig := "%d|%d|%d|%d" % [all_c.size(), als.size(), cols.size(), my_wars.size()]
	if sig == _diplo_dirty_sig:
		return
	_diplo_dirty_sig = sig

	# Sort countries: enemies first, then major powers by GDP
	all_c.sort_custom(func(a: Dictionary, b: Dictionary) -> bool:
		var wa := 1 if bool(a.get("at_war_with_player", false)) else 0
		var wb := 1 if bool(b.get("at_war_with_player", false)) else 0
		if wa != wb:
			return wa > wb
		return float(a.get("gdp", 0.0)) > float(b.get("gdp", 0.0))
	)

	for ch in _diplo_countries_box.get_children():
		_diplo_countries_box.remove_child(ch)
		ch.queue_free()
	_diplo_country_rows.clear()

	for c in all_c:
		var cid := int(c.get("id", 0))
		if cid == GameBridge.player_country_id:
			continue
		var nm := str(c.get("name", ""))
		var cap := str(c.get("capital", ""))
		var at_war := bool(c.get("at_war_with_player", false))
		var is_ally := bool(c.get("ally_with_player", false))

		var row := HBoxContainer.new()
		row.add_theme_constant_override("separation", 5)

		var fl := TextureRect.new()
		fl.texture = FlagGenerator.get_flag_texture(
			str(c.get("flag_layout", "h_tri")), str(c.get("flag_c1", "#FFFFFF")),
			str(c.get("flag_c2", "#0039A6")), str(c.get("flag_c3", "#D52B1E")),
			str(c.get("flag_emblem", "none")), 28, 18, str(c.get("iso", ""))
		)
		fl.custom_minimum_size = Vector2(28, 18)
		fl.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
		fl.texture_filter = CanvasItem.TEXTURE_FILTER_NEAREST
		row.add_child(fl)

		var open_b := Button.new()
		open_b.alignment = HORIZONTAL_ALIGNMENT_LEFT
		open_b.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		open_b.clip_text = true
		open_b.text_overrun_behavior = TextServer.OVERRUN_TRIM_ELLIPSIS
		open_b.add_theme_font_size_override("font_size", 11)
		open_b.text = ("%s [Война]" % nm) if at_war else (("%s [Союз]" % nm) if is_ally else nm)
		var cap_cid := cid
		open_b.pressed.connect(func():
			if country_action_dlg: country_action_dlg.open_for_country(cap_cid, false)
			if map_ctrl: map_ctrl.focus_on_country(cap_cid, false)
			AudioSynth.play_click()
		)
		row.add_child(open_b)

		var war_b := Button.new()
		war_b.add_theme_font_size_override("font_size", 10)
		if at_war:
			war_b.text = "Мир"
			DesignTokens.style_button(war_b, "sage", 8, 3)
			war_b.pressed.connect(func():
				_on_peace_conference_open(GameBridge.player_country_id, cap_cid)
				AudioSynth.play_click()
			)
		elif is_ally:
			var ainfo: Dictionary = GameBridge.sim.call("get_country_info", cap_cid)
			if bool(ainfo.get("can_join_ally_war", false)):
				war_b.text = "Поддержать"
				war_b.tooltip_text = "Вступить в войну на стороне союзника (1 клик)"
				DesignTokens.style_button(war_b, "amber", 8, 3)
				war_b.pressed.connect(func():
					GameBridge.submit_command({"action": "join_ally_war", "ally_id": cap_cid, "enemy_id": 0})
					_diplo_dirty_sig = ""
					AudioSynth.play_war_horn()
				)
			else:
				war_b.text = "Помощь"
				war_b.tooltip_text = "Открыть меню помощи союзнику по блоку"
				DesignTokens.style_button(war_b, "normal", 8, 3)
				war_b.pressed.connect(func():
					if country_action_dlg: country_action_dlg.open_for_country(cap_cid, false)
					AudioSynth.play_click()
				)
		else:
			war_b.text = "Война"
			DesignTokens.style_button(war_b, "danger", 8, 3)
			war_b.pressed.connect(func():
				if country_action_dlg: country_action_dlg.open_for_country(cap_cid, true)
				AudioSynth.play_click()
			)
		row.add_child(war_b)

		_diplo_countries_box.add_child(row)
		_diplo_country_rows.append({"node": row, "search": (nm + " " + cap).to_lower()})

	_filter_diplo_countries()

	for ch in _alliances_box.get_children():
		_alliances_box.remove_child(ch)
		ch.queue_free()
	for a in als:
		var mem_names: Array[String] = []
		for m in a.get("members", []):
			mem_names.append(str(m.get("name", "")))
		var l := Label.new()
		l.autowrap_mode = TextServer.AUTOWRAP_WORD
		l.add_theme_font_size_override("font_size", 11)
		l.text = "%s (%d): %s" % [str(a.get("name", "")), mem_names.size(), ", ".join(mem_names)]
		_alliances_box.add_child(l)

	for ch in _colonies_box.get_children():
		_colonies_box.remove_child(ch)
		ch.queue_free()
	if cols.is_empty():
		var nl := Label.new(); nl.text = "У вас пока нет колоний."; nl.add_theme_font_size_override("font_size", 11)
		_colonies_box.add_child(nl)
	else:
		for col in cols:
			var row := HBoxContainer.new()
			var cl := Label.new()
			cl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
			cl.add_theme_font_size_override("font_size", 11)
			cl.text = "%s | Автон.: %.0f%% | Бунт: %.0f%%" % [str(col["name"]), float(col["autonomy"]), float(col["rebellion_risk"])]
			var sbtn := Button.new(); sbtn.text = "Подавить"
			var col_id := int(col["id"])
			sbtn.pressed.connect(func():
				GameBridge.submit_command({"action": "suppress_colony", "colony_id": col_id})
				_diplo_dirty_sig = ""
				AudioSynth.play_confirm()
			)
			var abtn := Button.new(); abtn.text = "Интеграция"
			abtn.pressed.connect(func():
				GameBridge.submit_command({"action": "diplomacy", "target_id": col_id, "diplo_type": "annex_colony"})
				_diplo_dirty_sig = ""
				AudioSynth.play_confirm()
			)
			row.add_child(cl); row.add_child(sbtn); row.add_child(abtn)
			_colonies_box.add_child(row)


func _filter_diplo_countries() -> void:
	var q := _diplo_search_edit.text.strip_edges().to_lower() if _diplo_search_edit != null else ""
	for entry in _diplo_country_rows:
		var node: Control = entry["node"]
		var s: String = entry["search"]
		node.visible = (q == "" or s.contains(q))


func _refresh_net_info() -> void:
	if not GameBridge.is_multiplayer or GameBridge.net == null:
		_net_info_lbl.text = "Одиночная игра"
		return
	var ip_str := "127.0.0.1"
	if GameBridge.radmin != null:
		var scan: Dictionary = GameBridge.radmin.call("scan_network_adapters")
		ip_str = str(scan.get("radmin_ip", scan.get("lan_ip", "127.0.0.1")))
	var peers: Array = GameBridge.net.call("get_connected_peers")
	_net_info_lbl.text = "Ваш IP Radmin VPN: %s\nИгроков в комнате: %d\nЗадержка: %d мс" % [
		ip_str, peers.size() + 1, int(GameBridge.net.call("get_ping_ms"))
	]


func _set_event_filter(f_key: String) -> void:
	_ev_filter = f_key
	_update_event_filter_styles()
	_rebuild_event_feed()


func _update_event_filter_styles() -> void:
	for k: String in _ev_filter_btns.keys():
		var b: Button = _ev_filter_btns[k]
		DesignTokens.style_button(b, "amber" if k == _ev_filter else "recessed", 6, 2)


func _set_event_feed_collapsed(collapsed: bool) -> void:
	_ev_collapsed = collapsed
	if _ev_panel != null:
		_ev_panel.visible = not collapsed
		if not collapsed:
			DesignTokens.animate_shutter_open(_ev_panel, Vector2(0, 12), 0.13)
	if not collapsed:
		_ev_unread_count = 0
		_rebuild_event_feed()
	_update_collapsed_pill_visual()


func _mark_all_events_read() -> void:
	_ev_unread_count = 0
	for ev in _ev_history:
		ev["_read"] = true
	_update_collapsed_pill_visual()
	_rebuild_event_feed()


func _update_collapsed_pill_visual() -> void:
	if _ev_dock_btn == null:
		return
	var has_unread := _ev_unread_count > 0
	if _ev_dock_dot != null:
		_ev_dock_dot.visible = has_unread
	if _ev_dock_count_lbl != null:
		_ev_dock_count_lbl.text = str(_ev_unread_count) if has_unread else str(_ev_history.size())
		_ev_dock_count_lbl.add_theme_color_override("font_color", DesignTokens.ACCENT_AMBER if has_unread else DesignTokens.TEXT_SECONDARY)
	var open_flag: int = 0 if _ev_collapsed else 1
	if open_flag != _ev_pill_last_open:
		_ev_pill_last_open = open_flag
		DesignTokens.style_button(_ev_dock_btn, "amber" if (not _ev_collapsed) else "recessed", 7, 2)


func _event_matches_filter(ev: Dictionary) -> bool:
	var cat := str(ev.get("category", "info"))
	match _ev_filter:
		"wars":
			return cat in ["war", "peace", "capitulation_ready", "capture", "battle", "nuke", "nuke_intercepted", "rebellion", "military"]
		"economy":
			return cat in ["build_complete", "research", "economy", "save"]
		"diplomacy":
			return cat in ["diplo_alliance", "diplomacy", "peace", "unification", "colony", "diplo_rejected", "border_blocked"]
		_:
			return true


func _event_tag_meta(cat: String) -> Dictionary:
	match cat:
		"war":
			return {"tag": "ВОЙНА", "hex": "#C84232", "border": DesignTokens.ACCENT_RED, "group_fmt": "%d новых объявлений войны"}
		"peace":
			return {"tag": "МИР", "hex": "#5E8C61", "border": DesignTokens.ACCENT_GREEN, "group_fmt": "%d мирных соглашений"}
		"capitulation_ready":
			return {"tag": "КАПИТУЛЯЦИЯ", "hex": "#5E8C61", "border": DesignTokens.ACCENT_GREEN, "group_fmt": "%d капитуляций"}
		"capture", "battle":
			return {"tag": "ФРОНТ", "hex": "#D99B26", "border": DesignTokens.ACCENT_AMBER, "group_fmt": "%d новых сражений и сдвигов фронта"}
		"diplo_alliance", "unification":
			return {"tag": "СОЮЗ", "hex": "#4B7A8C", "border": DesignTokens.ACCENT_BLUE, "group_fmt": "%d событий в союзах"}
		"colony":
			return {"tag": "КОЛОНИЯ", "hex": "#D99B26", "border": DesignTokens.ACCENT_AMBER, "group_fmt": "%d колониальных сводок"}
		"diplomacy", "diplo_rejected":
			return {"tag": "ДИПЛО", "hex": "#4B7A8C", "border": DesignTokens.ACCENT_BLUE, "group_fmt": "%d дипломатических нот"}
		"research":
			return {"tag": "НАУКА", "hex": "#4B7A8C", "border": DesignTokens.ACCENT_BLUE, "group_fmt": "%d завершённых исследований"}
		"build_complete":
			return {"tag": "СТРОЙКА", "hex": "#5E8C61", "border": DesignTokens.ACCENT_GREEN, "group_fmt": "%d завершённых построек"}
		"military":
			return {"tag": "АРМИЯ", "hex": "#D99B26", "border": DesignTokens.ACCENT_AMBER, "group_fmt": "%d сводок формирования войск"}
		"nuke", "nuke_intercepted":
			return {"tag": "ЯО", "hex": "#C84232", "border": DesignTokens.ACCENT_RED, "group_fmt": "%d ядерных тревог"}
		"rebellion":
			return {"tag": "БУНТ", "hex": "#C84232", "border": DesignTokens.ACCENT_RED, "group_fmt": "%d очагов восстания"}
		"border_blocked":
			return {"tag": "ГРАНИЦА", "hex": "#D99B26", "border": DesignTokens.ACCENT_AMBER, "group_fmt": "%d пограничных предупреждений"}
	return {"tag": "ШТАБ", "hex": "#8A897E", "border": DesignTokens.BORDER_HOVER, "group_fmt": "%d служебных сообщений"}


func _on_legacy_notification(category: String, msg: String) -> void:
	if category == "network":
		_push_ticker_event(category, msg)
	elif category == "border_blocked":
		_show_toast(msg, true)
	elif category == "info_toast":
		_show_toast(msg, false)


func _push_ticker_event(category: String, msg: String) -> void:
	var date_s := _date_lbl.text if _date_lbl != null and _date_lbl.text != "" else "01.01.2026"
	var wx := 0.0
	var wy := 0.0
	if GameBridge.sim != null and GameBridge.sim.call("is_initialized"):
		var ci: Dictionary = GameBridge.sim.call("get_country_info", GameBridge.player_country_id)
		wx = float(ci.get("cap_x", 0.0))
		wy = float(ci.get("cap_y", 0.0))
	_on_structured_event({
		"category": category,
		"message": msg,
		"date": date_s,
		"x": wx,
		"y": wy,
		"actor_id": GameBridge.player_country_id,
		"target_id": 0,
		"important": true,
	})


func _on_structured_event(ev: Dictionary) -> void:
	var copy_ev := ev.duplicate()
	copy_ev["_read"] = not _ev_collapsed
	_ev_history.push_front(copy_ev)
	while _ev_history.size() > 96:
		_ev_history.pop_back()
	if _ev_collapsed:
		_ev_unread_count += 1
	else:
		_ev_feed_dirty = true
	# Batch bursts of events into ONE single deferred UI update per frame (609 ms -> < 1 ms!)
	if not _ev_flush_scheduled:
		_ev_flush_scheduled = true
		call_deferred("_flush_event_feed")


func _flush_event_feed() -> void:
	_ev_flush_scheduled = false
	_update_collapsed_pill_visual()
	if not _ev_collapsed and _ev_feed_dirty:
		_ev_feed_dirty = false
		_rebuild_event_feed()


func _on_event_card_clicked(ev: Dictionary) -> void:
	if map_ctrl == null:
		return
	var wx := float(ev.get("x", 0.0))
	var wy := float(ev.get("y", 0.0))
	if wx > 0.5 or wy > 0.5:
		map_ctrl.focus_on_world_point(wx, wy, 2.5)
	else:
		var cid := int(ev.get("target_id", 0))
		if cid <= 0:
			cid = int(ev.get("actor_id", GameBridge.player_country_id))
		if cid > 0:
			map_ctrl.focus_on_country(cid, false)
	AudioSynth.play_click()


func _group_filtered_events() -> Array[Dictionary]:
	# Collapse consecutive same-category events (e.g. "5 новых сражений", "12 завершённых построек")
	var groups: Array[Dictionary] = []
	for ev in _ev_history:
		if not _event_matches_filter(ev):
			continue
		var cat := str(ev.get("category", "info"))
		var norm_cat := "capture" if cat == "battle" else cat
		if not groups.is_empty() and str(groups[groups.size() - 1]["norm_cat"]) == norm_cat:
			var g: Dictionary = groups[groups.size() - 1]
			g["count"] = int(g["count"]) + 1
		else:
			groups.append({
				"norm_cat": norm_cat,
				"category": cat,
				"latest": ev,
				"count": 1,
			})
		if groups.size() >= 28:
			break
	return groups


func _ru_plural(n: int, form1: String, form2: String, form5: String) -> String:
	var m100: int = absi(n) % 100
	var m10: int = absi(n) % 10
	if m100 >= 11 and m100 <= 19:
		return "%d %s" % [n, form5]
	if m10 == 1:
		return "%d %s" % [n, form1]
	if m10 >= 2 and m10 <= 4:
		return "%d %s" % [n, form2]
	return "%d %s" % [n, form5]


func _event_group_label(cat: String, n: int) -> String:
	match cat:
		"war": return _ru_plural(n, "новое объявление войны", "новых объявления войны", "новых объявлений войны")
		"peace": return _ru_plural(n, "мирное соглашение", "мирных соглашения", "мирных соглашений")
		"capitulation_ready": return _ru_plural(n, "капитуляция", "капитуляции", "капитуляций")
		"capture", "battle": return _ru_plural(n, "новое сражение", "новых сражения", "новых сражений")
		"diplo_alliance", "unification": return _ru_plural(n, "событие в союзах", "события в союзах", "событий в союзах")
		"colony": return _ru_plural(n, "колониальная сводка", "колониальные сводки", "колониальных сводок")
		"diplomacy", "diplo_rejected": return _ru_plural(n, "дипломатическая нота", "дипломатические ноты", "дипломатических нот")
		"research": return _ru_plural(n, "завершённое исследование", "завершённых исследования", "завершённых исследований")
		"build_complete": return _ru_plural(n, "завершённая постройка", "завершённые постройки", "завершённых построек")
		"military": return _ru_plural(n, "сводка формирования войск", "сводки формирования войск", "сводок формирования войск")
		"nuke", "nuke_intercepted": return _ru_plural(n, "ядерная тревога", "ядерные тревоги", "ядерных тревог")
		"rebellion": return _ru_plural(n, "очаг восстания", "очага восстания", "очагов восстания")
		"border_blocked": return _ru_plural(n, "пограничное предупреждение", "пограничных предупреждения", "пограничных предупреждений")
	return _ru_plural(n, "служебное сообщение", "служебных сообщения", "служебных сообщений")


func _get_ev_styleboxes(b_col: Color) -> Array:
	var k := b_col.to_html(false)
	if not _ev_sb_cache.has(k):
		_ev_sb_cache[k] = [
			DesignTokens.make_flat_edges(DesignTokens.BG_RECESSED, b_col, 2, 1, 1, 1, 1, 8, 5),
			DesignTokens.make_flat_edges(DesignTokens.BG_HOVER, b_col, 3, 1, 1, 1, 1, 8, 5),
		]
	return _ev_sb_cache[k]


func _ensure_ev_card_pool(need: int) -> void:
	while _ev_card_pool.size() < need:
		var slot_idx := _ev_card_pool.size()
		var card := PanelContainer.new()
		card.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		card.mouse_filter = Control.MOUSE_FILTER_STOP
		card.mouse_default_cursor_shape = Control.CURSOR_POINTING_HAND
		card.tooltip_text = "Клик — перейти камерой к месту события"

		var rtl := RichTextLabel.new()
		rtl.bbcode_enabled = true
		rtl.fit_content = true
		rtl.scroll_active = false
		rtl.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
		rtl.mouse_filter = Control.MOUSE_FILTER_IGNORE
		rtl.add_theme_font_size_override("normal_font_size", 11)
		rtl.add_theme_font_size_override("bold_font_size", 11)
		card.add_child(rtl)

		var entry := {"card": card, "rtl": rtl, "ev": {}, "norm_sb": null, "hov_sb": null}
		card.mouse_entered.connect(func():
			var e: Dictionary = _ev_card_pool[slot_idx]
			if e["hov_sb"] != null:
				(e["card"] as PanelContainer).add_theme_stylebox_override("panel", e["hov_sb"])
		)
		card.mouse_exited.connect(func():
			var e: Dictionary = _ev_card_pool[slot_idx]
			if e["norm_sb"] != null:
				(e["card"] as PanelContainer).add_theme_stylebox_override("panel", e["norm_sb"])
		)
		card.gui_input.connect(func(inp: InputEvent):
			if inp is InputEventMouseButton:
				var mb := inp as InputEventMouseButton
				if mb.button_index == MOUSE_BUTTON_LEFT and mb.pressed:
					var e: Dictionary = _ev_card_pool[slot_idx]
					_on_event_card_clicked(e["ev"])
					(e["card"] as PanelContainer).accept_event()
		)
		_ev_list_box.add_child(card)
		_ev_card_pool.append(entry)


func _rebuild_event_feed() -> void:
	if _ev_list_box == null:
		return
	_ev_feed_dirty = false
	var grouped := _group_filtered_events()
	var n := grouped.size()
	_ensure_ev_card_pool(n)

	for i in range(_ev_card_pool.size()):
		var entry: Dictionary = _ev_card_pool[i]
		var card: PanelContainer = entry["card"]
		if i >= n:
			card.visible = false
			continue
		var grp: Dictionary = grouped[i]
		var ev: Dictionary = grp["latest"]
		var cnt: int = int(grp["count"])
		var cat := str(grp["category"])
		var msg := str(ev.get("message", ""))
		var dstr := str(ev.get("date", ""))
		var meta := _event_tag_meta(cat)
		var sbs: Array = _get_ev_styleboxes(meta["border"] as Color)
		entry["ev"] = ev
		entry["norm_sb"] = sbs[0]
		entry["hov_sb"] = sbs[1]
		card.add_theme_stylebox_override("panel", sbs[0])
		card.visible = true

		var rtl: RichTextLabel = entry["rtl"]
		var safe_msg := msg.replace("[", "[lb]")
		var new_txt: String
		if cnt > 1:
			var summary_line := _event_group_label(cat, cnt)
			new_txt = "[color=%s][b][%s x%d][/b][/color] [color=#8A897E]%s[/color] — [color=#E6E2D8][b]%s[/b][/color]\n[color=#8A897E]Последнее: %s[/color]" % [
				str(meta["hex"]), str(meta["tag"]), cnt, dstr, summary_line, safe_msg
			]
		else:
			new_txt = "[color=%s][b][%s][/b][/color] [color=#8A897E]%s[/color] — [color=#E6E2D8]%s[/color]" % [
				str(meta["hex"]), str(meta["tag"]), dstr, safe_msg
			]
		if rtl.text != new_txt:
			rtl.text = new_txt

	if _ev_empty_lbl != null:
		_ev_empty_lbl.visible = grouped.is_empty()
		if grouped.is_empty():
			match _ev_filter:
				"wars":
					_ev_empty_lbl.text = "Военных событий пока нет."
				"economy":
					_ev_empty_lbl.text = "Экономических и научных сводок пока нет."
				"diplomacy":
					_ev_empty_lbl.text = "Дипломатических событий пока нет."
				_:
					_ev_empty_lbl.text = "Журнал сводки пуст."


func _unhandled_key_input(event: InputEvent) -> void:
	if not visible or not (event is InputEventKey):
		return
	var k := event as InputEventKey
	if not k.pressed or k.echo:
		return
	var foc := get_viewport().gui_get_focus_owner()
	if foc is LineEdit or foc is TextEdit or foc is SpinBox:
		return
	match k.keycode:
		KEY_F9:
			if GameBridge.is_multiplayer:
				_toggle_net_diag()
		KEY_SPACE:
			GameBridge.set_mp_game_speed(0 if GameBridge.game_speed > 0 else 1)
			_update_speed_buttons()
		KEY_ESCAPE:
			if _lasso_panel != null and _lasso_panel.visible:
				_hide_lasso_planner(true)
			if war_analyzer_dlg != null and war_analyzer_dlg.visible:
				war_analyzer_dlg.visible = false
			if un_charter_dlg != null and un_charter_dlg.visible:
				un_charter_dlg.visible = false
			if military_base_dlg != null and military_base_dlg.visible:
				military_base_dlg.visible = false
			if peace_treaty_dlg != null and peace_treaty_dlg.visible:
				peace_treaty_dlg.visible = false
			if territory_deal_dlg != null and territory_deal_dlg.visible:
				territory_deal_dlg.close_dialog()
			if economy_trade_dlg != null and economy_trade_dlg.visible:
				economy_trade_dlg.close_dialog()
			if country_action_dlg != null and country_action_dlg.visible:
				country_action_dlg.visible = false
			if _city_card_panel != null and _city_card_panel.visible:
				_city_card_panel.visible = false
			if _stack_panel != null and _stack_panel.visible:
				_stack_panel.visible = false
			if map_ctrl != null and not map_ctrl.selected_unit_ids.is_empty():
				map_ctrl.clear_selection()
		KEY_1:
			if map_ctrl: map_ctrl.set_tool_mode("select")
		KEY_2:
			if map_ctrl: map_ctrl.set_tool_mode("lasso_poly")
		KEY_3:
			if map_ctrl: map_ctrl.set_tool_mode("lasso_arrow")
		KEY_5:
			if map_ctrl: map_ctrl.set_tool_mode("nuke_tac")
		KEY_6:
			if map_ctrl: map_ctrl.set_tool_mode("nuke_strat")


func _on_peace_requested_for_target(target_cid: int) -> void:
	_on_peace_conference_open(GameBridge.player_country_id, target_cid)


func _on_peace_conference_open(winner_id: int, loser_id: int) -> void:
	if peace_treaty_dlg != null:
		if country_action_dlg != null:
			country_action_dlg.visible = false
		peace_treaty_dlg.open_for_war(winner_id, loser_id)


func _on_auto_capitulation_ready(conf: Dictionary) -> void:
	var wid := int(conf.get("winner_id", GameBridge.player_country_id))
	var lid := int(conf.get("loser_id", 0))
	if lid > 0 and peace_treaty_dlg != null and not peace_treaty_dlg.visible:
		peace_treaty_dlg.open_for_war(wid, lid)


func _on_peace_treaty_signed(_target_id: int, _treaty_type: String) -> void:
	if war_analyzer_dlg != null and war_analyzer_dlg.visible:
		war_analyzer_dlg.refresh()
	if country_action_dlg != null and country_action_dlg.visible:
		country_action_dlg.refresh_content()
	refresh_hud()


func _on_territory_deal_requested(target_cid: int) -> void:
	if territory_deal_dlg != null:
		territory_deal_dlg.open_deal(target_cid)


func _on_incoming_territory_deal(deal: Dictionary, _from_peer_id: int) -> void:
	if territory_deal_dlg != null:
		AudioSynth.play_confirm()
		territory_deal_dlg.open_incoming_proposal(deal)


func _build_coop_management_ui() -> void:
	_coop_panel = PanelContainer.new()
	_coop_panel.visible = false
	_coop_panel.set_anchors_and_offsets_preset(Control.PRESET_TOP_LEFT)
	_coop_panel.offset_left = 54
	_coop_panel.offset_right = 390
	_coop_panel.offset_top = 46
	_coop_panel.offset_bottom = 266
	_coop_panel.add_theme_stylebox_override("panel", DesignTokens.make_backdrop_frame(12, 10))
	DesignTokens.attach_glass_blur(_coop_panel, 0.86, 1.85, DesignTokens.ACCENT_BLUE, true)
	DesignTokens.attach_corner_ticks(_coop_panel, DesignTokens.ACCENT_BLUE, 8.0, 1.5)
	add_child(_coop_panel)

	var cvb := VBoxContainer.new()
	cvb.add_theme_constant_override("separation", 8)
	_coop_panel.add_child(cvb)

	var ch := HBoxContainer.new()
	cvb.add_child(ch)
	var ct := Label.new()
	ct.text = "УЧАСТНИКИ УПРАВЛЕНИЯ СТРАНОЙ"
	ct.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	DesignTokens.apply_display(ct, 11, true, DesignTokens.ACCENT_BLUE)
	ch.add_child(ct)
	var cclose := Button.new()
	cclose.icon = IconLibrary.get_icon("close")
	cclose.custom_minimum_size = Vector2(24, 24)
	DesignTokens.style_button(cclose, "ghost", 2, 2)
	cclose.pressed.connect(func(): _coop_panel.visible = false)
	ch.add_child(cclose)

	_coop_members_box = VBoxContainer.new()
	_coop_members_box.add_theme_constant_override("separation", 6)
	cvb.add_child(_coop_members_box)

	_inmatch_coop_modal = PanelContainer.new()
	_inmatch_coop_modal.visible = false
	_inmatch_coop_modal.set_anchors_and_offsets_preset(Control.PRESET_CENTER)
	_inmatch_coop_modal.offset_left = -220
	_inmatch_coop_modal.offset_right = 220
	_inmatch_coop_modal.offset_top = -96
	_inmatch_coop_modal.offset_bottom = 96
	_inmatch_coop_modal.add_theme_stylebox_override("panel", DesignTokens.make_backdrop_frame(16, 14))
	DesignTokens.attach_glass_blur(_inmatch_coop_modal, 0.88, 2.0, DesignTokens.ACCENT_AMBER, true)
	DesignTokens.attach_corner_ticks(_inmatch_coop_modal, DesignTokens.ACCENT_AMBER, 10.0, 1.5)
	add_child(_inmatch_coop_modal)

	var mvb := VBoxContainer.new()
	mvb.add_theme_constant_override("separation", 10)
	_inmatch_coop_modal.add_child(mvb)
	var mh := Label.new()
	mh.text = "ЗАПРОС НА СОВМЕСТНУЮ ИГРУ"
	DesignTokens.apply_display(mh, 13, true, DesignTokens.ACCENT_AMBER)
	mvb.add_child(mh)
	_inmatch_coop_msg = Label.new()
	_inmatch_coop_msg.autowrap_mode = TextServer.AUTOWRAP_WORD
	DesignTokens.apply_ui(_inmatch_coop_msg, 13, "regular", DesignTokens.TEXT_PRIMARY)
	mvb.add_child(_inmatch_coop_msg)
	var mrow := HBoxContainer.new()
	mrow.add_theme_constant_override("separation", 10)
	mvb.add_child(mrow)
	var mdec := Button.new()
	mdec.text = "Отклонить"
	mdec.icon = IconLibrary.get_icon("close")
	mdec.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	mdec.custom_minimum_size = Vector2(0, 36)
	DesignTokens.style_button(mdec, "normal", 10, 6)
	mdec.pressed.connect(func():
		_inmatch_coop_modal.visible = false
		GameBridge.respond_coop_request(
			int(_inmatch_coop_req.get("requester_peer_id", -1)),
			int(_inmatch_coop_req.get("country_id", 0)),
			false,
			str(_inmatch_coop_req.get("country_name", ""))
		)
		AudioSynth.play_diplo_reject()
	)
	mrow.add_child(mdec)
	var macc := Button.new()
	macc.text = "ПРИНЯТЬ"
	macc.icon = IconLibrary.get_icon("check")
	macc.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	macc.custom_minimum_size = Vector2(0, 36)
	DesignTokens.style_chamfer_cta(macc, "sage", 8.0, 12, 6)
	macc.pressed.connect(func():
		_inmatch_coop_modal.visible = false
		GameBridge.respond_coop_request(
			int(_inmatch_coop_req.get("requester_peer_id", -1)),
			int(_inmatch_coop_req.get("country_id", 0)),
			true,
			str(_inmatch_coop_req.get("country_name", ""))
		)
		AudioSynth.play_alliance()
	)
	mrow.add_child(macc)


func _refresh_coop_members_panel() -> void:
	if _coop_members_box == null:
		return
	for ch in _coop_members_box.get_children():
		_coop_members_box.remove_child(ch)
		ch.queue_free()
	var plist := GameBridge.get_country_players(GameBridge.player_country_id)
	var am_leader := GameBridge.is_country_leader(GameBridge.player_country_id)
	if plist.is_empty():
		var el := Label.new()
		el.text = "Вы не привязаны к управлению страной."
		DesignTokens.apply_ui(el, 11, "regular", DesignTokens.TEXT_SECONDARY)
		_coop_members_box.add_child(el)
		return
	for p in plist:
		var pid := int(p.get("id", 0))
		var role_ru := "Лидер" if str(p.get("role", "")) == "leader" else "Соправитель"
		var row := HBoxContainer.new()
		row.add_theme_constant_override("separation", 6)
		var lbl := DesignTokens.make_ellipsis_label("%s (%s)" % [str(p.get("name", "Игрок")), role_ru], 12, DesignTokens.TEXT_PRIMARY)
		lbl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		row.add_child(lbl)
		if am_leader and pid != GameBridge.my_peer_id:
			var rev_b := Button.new()
			rev_b.text = "Отозвать доступ"
			rev_b.icon = IconLibrary.get_icon("close")
			rev_b.custom_minimum_size = Vector2(126, 26)
			DesignTokens.style_button(rev_b, "danger", 7, 2)
			var cap_pid := pid
			rev_b.pressed.connect(func():
				GameBridge.revoke_coop_member(cap_pid)
				AudioSynth.play_click()
			)
			row.add_child(rev_b)
		_coop_members_box.add_child(row)


func _on_inmatch_coop_request(req: Dictionary) -> void:
	if not visible:
		return
	_inmatch_coop_req = req
	var rnick := str(req.get("requester_nick", "Игрок"))
	var cname := str(req.get("country_name", ""))
	_inmatch_coop_msg.text = "Игрок %s просит разрешения играть вместе с вами за %s." % [rnick, cname]
	_inmatch_coop_modal.visible = true
	AudioSynth.play_alliance()


func _on_inmatch_coop_revoked(_cid: int, reason: String) -> void:
	if not visible:
		return
	_show_toast(reason, true)
	_refresh_coop_members_panel()


func _on_mp_speed_changed(new_speed: int, changed_by: String) -> void:
	_update_speed_buttons()
	if visible and GameBridge.is_multiplayer and changed_by != GameBridge.player_nickname:
		var txt := ("Игрок %s поставил игру на паузу" % changed_by) if new_speed == 0 else ("Игрок %s установил скорость %dx" % [changed_by, new_speed])
		_show_toast(txt, false)


func _on_country_context_changed(_new_cid: int) -> void:
	# Rebind all HQ tabs, region lists, laws and bottom tools to the newly authorized country (e.g. Co-op approval!)
	_last_regions_cid = -1
	_laws_synced_cid = -1
	_last_flag_sig = ""
	_eco_queue_sig = ""
	_tech_dirty_sig = ""
	_mil_dirty_sig = ""
	_diplo_dirty_sig = ""
	_sync_country_regions(true)
	_sync_laws_from_country()
	_refresh_coop_members_panel()
	if _drawer_open:
		_force_refresh_active_tab()
	refresh_hud()


func _apply_responsive_layout() -> void:
	if _top_bar == null or _bot_bar == null or not is_inside_tree():
		return
	var vp := get_viewport_rect().size
	var vp_w: float = vp.x
	var vp_h: float = vp.y
	if vp_w <= 10.0 or vp_h <= 10.0:
		return
	var tier := 0 if vp_w >= 1600.0 else (1 if vp_w >= 1360.0 else 2)
	_layout_tier = tier

	# Strict full-viewport anchoring (0.0 .. 1.0, zero clipping on 1280x720..4K & 125%/150%)
	_top_bar.anchor_left = 0.0
	_top_bar.anchor_right = 1.0
	_top_bar.offset_left = 0.0
	_top_bar.offset_right = 0.0
	_top_bar.offset_bottom = 42.0
	_bot_bar.anchor_left = 0.0
	_bot_bar.anchor_right = 1.0
	_bot_bar.offset_left = 0.0
	_bot_bar.offset_right = 0.0
	_bot_bar.offset_top = -42.0

	var top_sep := 6 if tier == 0 else (4 if tier == 1 else 3)
	var top_pad_x := 8 if tier == 0 else (6 if tier == 1 else 4)
	_top_hbox.add_theme_constant_override("separation", top_sep)
	_top_bar.add_theme_stylebox_override("panel", DesignTokens.make_backdrop_frame(top_pad_x, 4))

	if _flag_btn != null:
		_flag_btn.custom_minimum_size = Vector2(36, 24) if tier == 0 else (Vector2(32, 22) if tier == 1 else Vector2(28, 20))
	if _country_name_lbl != null:
		_country_name_lbl.add_theme_font_size_override("font_size", 13 if tier == 0 else (12 if tier == 1 else 11))
		_country_name_lbl.clip_text = true
		if tier == 0:
			_country_name_lbl.custom_minimum_size = Vector2(160 if vp_w >= 1800.0 else 128, 0)
		elif tier == 1:
			_country_name_lbl.custom_minimum_size = Vector2(102, 0)
		else:
			_country_name_lbl.custom_minimum_size = Vector2(74, 0)

	var cell_px := 6 if tier == 0 else (5 if tier == 1 else 4)
	var m_sep := 4 if tier == 0 else 3
	for mcell in _metric_boxes:
		if mcell is PanelContainer and mcell != _wars_box:
			(mcell as PanelContainer).add_theme_stylebox_override("panel", DesignTokens.make_recessed_cell(cell_px, 2))
	for mhb in _metric_hboxes:
		mhb.add_theme_constant_override("separation", m_sep)
	for mp in _metric_prefixes:
		var lbl: Label = mp["lbl"]
		if tier == 0:
			lbl.visible = true
			lbl.text = str(mp["wide"])
			lbl.add_theme_font_size_override("font_size", 10)
		elif tier == 1:
			lbl.visible = true
			lbl.text = str(mp["med"])
			lbl.add_theme_font_size_override("font_size", 9)
		else:
			lbl.visible = false
	var val_fs := 12 if tier == 0 else (11 if tier == 1 else 10)
	for vl in _metric_vals:
		vl.add_theme_font_size_override("font_size", val_fs)

	if _income_lbl != null:
		_income_lbl.visible = (vp_w >= 1460.0)
		_income_lbl.add_theme_font_size_override("font_size", 10)
	if _date_lbl != null:
		_date_lbl.add_theme_font_size_override("font_size", 12 if tier == 0 else (11 if tier == 1 else 10))
	if _date_cell != null:
		_date_cell.add_theme_stylebox_override("panel", DesignTokens.make_recessed_cell(7 if tier == 0 else 5, 3))

	var spd_w := 26.0 if tier == 0 else (23.0 if tier == 1 else 21.0)
	var spd_fs := 11 if tier <= 1 else 10
	for sb in _speed_btns:
		sb.custom_minimum_size = Vector2(spd_w, 24)
		sb.add_theme_font_size_override("font_size", spd_fs)
	call_deferred("_update_speed_buttons")

	if _coop_btn != null:
		_coop_btn.add_theme_font_size_override("font_size", 11 if tier <= 1 else 10)
		DesignTokens.style_button(_coop_btn, "steel", 7 if tier <= 1 else 4, 2)
	if _qsave_btn != null:
		_qsave_btn.custom_minimum_size = Vector2(28 if tier <= 1 else 25, 28)
	if _menu_btn != null:
		_menu_btn.text = "Меню" if vp_w >= 1340.0 else ""
		_menu_btn.icon_alignment = HORIZONTAL_ALIGNMENT_LEFT if vp_w >= 1340.0 else HORIZONTAL_ALIGNMENT_CENTER
		_menu_btn.custom_minimum_size = Vector2(0 if vp_w >= 1340.0 else 28, 28)
		_menu_btn.add_theme_font_size_override("font_size", 12 if tier == 0 else 11)
		DesignTokens.style_button(_menu_btn, "recessed", 7 if vp_w >= 1340.0 else 4, 2)

	# Bottom bar compact mode strip + embedded status cell + docked log button
	var bot_sep := 5 if tier == 0 else (4 if tier == 1 else 3)
	var bot_fs := 12 if tier == 0 else (11 if tier == 1 else 10)
	var use_short_bot := (vp_w < 1540.0)
	_bot_hbox.add_theme_constant_override("separation", bot_sep)
	_bot_bar.add_theme_stylebox_override("panel", DesignTokens.make_backdrop_frame(top_pad_x, 4))
	for td in _bot_tool_btns:
		var b: Button = td["btn"]
		b.text = str(td["short"]) if use_short_bot else str(td["wide"])
		b.add_theme_font_size_override("font_size", bot_fs)
	_update_bottom_mode_styles()

	# Fit drawer width cleanly on narrow 1280x720 screens
	_drawer_width = clampf(472.0, 360.0, vp_w - 68.0)
	if _drawer_panel != null:
		_drawer_panel.custom_minimum_size = Vector2(_drawer_width, minf(420.0, vp_h - 110.0))
		if _drawer_open:
			_drawer_panel.offset_left = 52.0
			_drawer_panel.offset_right = 52.0 + _drawer_width
		else:
			_drawer_panel.offset_left = -_drawer_width - 16.0
			_drawer_panel.offset_right = -16.0

	if _ctx_bar != null and _ctx_bar.visible:
		call_deferred("_fit_contextual_bar")

	if _ev_panel != null:
		var ev_w := clampf(450.0, 340.0, vp_w - 68.0)
		var ev_h := clampf(276.0, 200.0, vp_h - 120.0)
		_ev_panel.offset_right = -10.0
		_ev_panel.offset_left = -10.0 - ev_w
		_ev_panel.offset_bottom = -48.0
		_ev_panel.offset_top = -48.0 - ev_h

	if _sel_bar_panel != null:
		var sel_w := clampf(560.0, 440.0, vp_w - 140.0)
		_sel_bar_panel.offset_left = -sel_w * 0.5
		_sel_bar_panel.offset_right = sel_w * 0.5
		_update_sel_bar_height()

	if _stack_panel != null:
		var st_w := 290.0 if vp_w < 1380.0 else 320.0
		_stack_panel.offset_left = 54.0
		_stack_panel.offset_right = 54.0 + st_w
		_stack_panel.offset_bottom = -162.0 if vp_w < 1380.0 else -92.0
		_stack_panel.offset_top = _stack_panel.offset_bottom - 246.0

	if visible and GameBridge.is_multiplayer:
		var mcnt := maxi(1, GameBridge.get_country_players(GameBridge.player_country_id).size())
		if _coop_btn != null:
			_coop_btn.text = ("(%d)" % mcnt) if tier >= 2 else (("Кооп (%d)" % mcnt) if tier == 1 else ("Страна (%d)" % mcnt))


func _refresh_aid_requests_cards() -> void:
	if GameBridge.sim == null or not GameBridge.sim.has_method("get_aid_requests_snapshot"):
		return
	var cid := GameBridge.player_country_id
	var snap: Dictionary = GameBridge.sim.call("get_aid_requests_snapshot", cid)
	var inc: Array = snap.get("incoming", [])
	var outg: Array = snap.get("outgoing", [])
	var exp_arr: Array = snap.get("expeditionary_sent", [])
	var exp_cnt: int = exp_arr.size()
	var ult_inc: Array = []
	var ult_out: Array = []
	if GameBridge.sim.has_method("get_ultimatums_snapshot"):
		var usnap: Dictionary = GameBridge.sim.call("get_ultimatums_snapshot", cid)
		ult_inc = usnap.get("incoming", [])
		ult_out = usnap.get("outgoing", [])

	var sig_parts: Array[String] = [str(inc.size()), str(outg.size()), str(exp_cnt), str(ult_inc.size()), str(ult_out.size())]
	for r in inc:
		sig_parts.append("%d:%d:%d" % [int(r.get("id", 0)), int(r.get("status", 0)), int(r.get("days_left", 0))])
	for r in outg:
		sig_parts.append("o%d:%d" % [int(r.get("id", 0)), int(r.get("status", 0))])
	for u in ult_inc:
		sig_parts.append("ui%d:%d" % [int(u.get("id", 0)), int(u.get("days_left", 0))])
	for u in ult_out:
		sig_parts.append("uo%d:%d" % [int(u.get("id", 0)), int(u.get("days_left", 0))])
	var sig := "|".join(sig_parts)
	if sig == _aid_sig:
		return
	_aid_sig = sig

	if _ev_aid_box != null:
		for ch in _ev_aid_box.get_children():
			ch.queue_free()
		_ev_aid_box.visible = (not inc.is_empty()) or (not ult_inc.is_empty())
		for u in ult_inc:
			_ev_aid_box.add_child(_build_ultimatum_card(u, true))
		for r in inc:
			_ev_aid_box.add_child(_build_aid_request_card(r, true))
		if not ult_inc.is_empty() and _ev_panel != null and not _ev_panel.visible:
			_set_event_feed_collapsed(false)

	if _aid_requests_box != null:
		for ch in _aid_requests_box.get_children():
			ch.queue_free()
		if inc.is_empty() and outg.is_empty() and exp_cnt <= 0 and ult_inc.is_empty() and ult_out.is_empty():
			var nl := Label.new()
			nl.text = "Входящих и исходящих запросов о помощи и ультиматумов сейчас нет."
			DesignTokens.apply_ui(nl, 10, "regular", DesignTokens.TEXT_SECONDARY)
			_aid_requests_box.add_child(nl)
		else:
			for u in ult_inc:
				_aid_requests_box.add_child(_build_ultimatum_card(u, true))
			for u in ult_out:
				_aid_requests_box.add_child(_build_ultimatum_card(u, false))
			for r in inc:
				_aid_requests_box.add_child(_build_aid_request_card(r, true))
			for r in outg:
				_aid_requests_box.add_child(_build_aid_request_card(r, false))
			if exp_cnt > 0:
				var rec_b := Button.new()
				rec_b.text = "Отозвать все экспедиционные дивизии (%d)" % exp_cnt
				rec_b.icon = IconLibrary.get_icon("retreat")
				DesignTokens.style_button(rec_b, "amber", 8, 4)
				rec_b.pressed.connect(func():
					GameBridge.submit_command({"action": "recall_expeditionary", "host_id": 0})
					_aid_sig = ""
					AudioSynth.play_click()
				)
				_aid_requests_box.add_child(rec_b)


func _build_ultimatum_card(ult: Dictionary, is_incoming: bool) -> PanelContainer:
	var pc := PanelContainer.new()
	pc.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	pc.add_theme_stylebox_override("panel", DesignTokens.make_flat_edges(DesignTokens.BG_RECESSED, DesignTokens.ACCENT_RED if is_incoming else DesignTokens.ACCENT_AMBER, 3, 1, 1, 1, 1, 8, 6))
	var vb := VBoxContainer.new()
	vb.add_theme_constant_override("separation", 4)
	pc.add_child(vb)

	var uid := int(ult.get("id", 0))
	var days_l := int(ult.get("days_left", 0))
	var hdr := Label.new()
	hdr.autowrap_mode = TextServer.AUTOWRAP_WORD
	hdr.text = ("УЛЬТИМАТУМ ОТ %s (осталось %d дн.)" % [str(ult.get("actor_name", "")), days_l]) if is_incoming else ("Ультиматум -> %s (ожидание, %d дн.)" % [str(ult.get("target_name", "")), days_l])
	DesignTokens.apply_display(hdr, 10, true, DesignTokens.ACCENT_RED if is_incoming else DesignTokens.ACCENT_AMBER)
	vb.add_child(hdr)

	var body := Label.new()
	body.autowrap_mode = TextServer.AUTOWRAP_WORD
	body.text = "Требования: %s. При отказе начнётся война." % str(ult.get("summary_ru", ""))
	DesignTokens.apply_ui(body, 10, "regular", DesignTokens.TEXT_PRIMARY)
	vb.add_child(body)

	if is_incoming:
		var brow := HBoxContainer.new()
		brow.add_theme_constant_override("separation", 6)
		vb.add_child(brow)
		var acc_b := Button.new()
		acc_b.text = "Уступить"
		acc_b.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		acc_b.custom_minimum_size = Vector2(0, 26)
		DesignTokens.style_button(acc_b, "amber", 6, 3)
		acc_b.pressed.connect(func():
			GameBridge.submit_command({"action": "respond_ultimatum", "ultimatum_id": uid, "accept": true})
			_aid_sig = ""
			AudioSynth.play_confirm()
		)
		brow.add_child(acc_b)

		var rej_b := Button.new()
		rej_b.text = "Отклонить (Война!)"
		rej_b.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		rej_b.custom_minimum_size = Vector2(0, 26)
		DesignTokens.style_button(rej_b, "danger", 6, 3)
		rej_b.pressed.connect(func():
			GameBridge.submit_command({"action": "respond_ultimatum", "ultimatum_id": uid, "accept": false})
			_aid_sig = ""
			AudioSynth.play_click()
		)
		brow.add_child(rej_b)
	return pc


func _build_aid_request_card(req: Dictionary, is_incoming: bool) -> PanelContainer:
	var urg := int(req.get("urgency", 0))
	var urg_ru := "Столица под угрозой" if urg >= 2 else ("Срочно" if urg == 1 else "Предупреждение")
	var bcol := DesignTokens.ACCENT_RED if urg >= 2 else (DesignTokens.ACCENT_AMBER if urg == 1 else DesignTokens.ACCENT_BLUE)
	var pc := PanelContainer.new()
	pc.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	pc.add_theme_stylebox_override("panel", DesignTokens.make_flat_edges(DesignTokens.BG_RECESSED, bcol, 3, 1, 1, 1, 1, 8, 6))
	var vb := VBoxContainer.new()
	vb.add_theme_constant_override("separation", 4)
	pc.add_child(vb)

	var rid := int(req.get("id", 0))
	var hdr := Label.new()
	hdr.autowrap_mode = TextServer.AUTOWRAP_WORD
	if is_incoming:
		hdr.text = "[%s | %d дн.] Запрос помощи от %s: %s" % [
			urg_ru, int(req.get("days_left", 0)), str(req.get("requester_name", "")), str(req.get("reason_ru", ""))
		]
	else:
		hdr.text = "[Исходящий | %d дн.] К %s: %s" % [
			int(req.get("days_left", 0)), str(req.get("recipient_name", "")), str(req.get("reason_ru", ""))
		]
	DesignTokens.apply_mono(hdr, 10, true, bcol if is_incoming else DesignTokens.TEXT_PRIMARY)
	vb.add_child(hdr)

	if is_incoming:
		var btns := HFlowContainer.new()
		btns.add_theme_constant_override("h_separation", 4)
		btns.add_theme_constant_override("v_separation", 4)
		vb.add_child(btns)

		var add_act := func(txt: String, variant: String, payload: Dictionary):
			var b := Button.new()
			b.text = txt
			DesignTokens.style_button(b, variant, 6, 2)
			DesignTokens.apply_ui(b, 10, "semibold", DesignTokens.TEXT_PRIMARY)
			b.pressed.connect(func():
				GameBridge.submit_command({"action": "respond_aid_request", "req_id": rid, "response": payload})
				_aid_sig = ""
				AudioSynth.play_confirm()
			)
			btns.add_child(b)

		var want_div := maxi(1, int(req.get("wanted_divisions", 1)))
		var want_comm := int(req.get("wanted_commodity_id", 120))
		var want_qty := maxi(2000, int(req.get("wanted_commodity_qty", 2500)))
		var want_m := maxi(15000, int(req.get("wanted_money_cents", 20000)))
		add_act.call("Войска (ручн.)", "amber", {"accept": true, "divisions": want_div, "control_mode": 1})
		add_act.call("Войска (союзн.)", "sage", {"accept": true, "divisions": want_div, "control_mode": 2})
		add_act.call("Ресурсы", "steel", {"accept": true, "commodity_id": want_comm, "commodity_qty": want_qty})
		add_act.call("Деньги/Кредит", "normal", {"accept": true, "money_cents": want_m, "as_loan": false})
		add_act.call("Санкции агрессору", "danger", {"accept": true, "impose_sanctions": true})
		add_act.call("Отклонить", "ghost", {"accept": false})
	return pc


# =============================================================================
# COMPACT DIGITAL HQ NETWORK DIAGNOSTICS PANEL (MP ONLY, F9 TOGGLE)
# =============================================================================
func _build_net_diagnostics_ui() -> void:
	_net_diag_pill = Button.new()
	_net_diag_pill.name = "NetDiagPill"
	_net_diag_pill.visible = false
	_net_diag_pill.anchor_left = 1.0
	_net_diag_pill.anchor_right = 1.0
	_net_diag_pill.anchor_top = 0.0
	_net_diag_pill.anchor_bottom = 0.0
	_net_diag_pill.offset_left = -168
	_net_diag_pill.offset_right = -10
	_net_diag_pill.offset_top = 48
	_net_diag_pill.offset_bottom = 72
	_net_diag_pill.icon = IconLibrary.get_icon("network")
	_net_diag_pill.text = "0 мс | Синхр."
	_net_diag_pill.tooltip_text = "Диагностика сети и синхронизации (F9)"
	DesignTokens.style_button(_net_diag_pill, "recessed", 8, 2)
	DesignTokens.apply_mono(_net_diag_pill, 10, true, DesignTokens.ACCENT_GREEN)
	_net_diag_pill.pressed.connect(_toggle_net_diag)
	add_child(_net_diag_pill)

	_net_diag_panel = PanelContainer.new()
	_net_diag_panel.name = "NetDiagPanel"
	_net_diag_panel.visible = false
	_net_diag_panel.anchor_left = 1.0
	_net_diag_panel.anchor_right = 1.0
	_net_diag_panel.anchor_top = 0.0
	_net_diag_panel.anchor_bottom = 0.0
	_net_diag_panel.offset_left = -346
	_net_diag_panel.offset_right = -10
	_net_diag_panel.offset_top = 76
	_net_diag_panel.offset_bottom = 76
	_net_diag_panel.add_theme_stylebox_override("panel", DesignTokens.make_flat(DesignTokens.BG_BASE, DesignTokens.ACCENT_AMBER, 1, 2, 10, 8))
	add_child(_net_diag_panel)

	var vb := VBoxContainer.new()
	vb.add_theme_constant_override("separation", 4)
	_net_diag_panel.add_child(vb)

	var hdr := HBoxContainer.new()
	vb.add_child(hdr)
	var hl := Label.new()
	hl.text = "СЕТЬ И СИНХРОНИЗАЦИЯ [F9]"
	hl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	DesignTokens.apply_display(hl, 11, true, DesignTokens.ACCENT_AMBER)
	hdr.add_child(hl)
	var xb := Button.new()
	xb.icon = IconLibrary.get_icon("close")
	xb.custom_minimum_size = Vector2(22, 22)
	DesignTokens.style_button(xb, "ghost", 2, 2)
	xb.pressed.connect(_toggle_net_diag)
	hdr.add_child(xb)

	var add_row := func(k_txt: String) -> Label:
		var hb := HBoxContainer.new()
		vb.add_child(hb)
		var kl := Label.new()
		kl.text = k_txt
		kl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		DesignTokens.apply_ui(kl, 10, "regular", DesignTokens.TEXT_SECONDARY)
		hb.add_child(kl)
		var vl := Label.new()
		vl.text = "-"
		vl.horizontal_alignment = HORIZONTAL_ALIGNMENT_RIGHT
		DesignTokens.apply_mono(vl, 10, true, DesignTokens.TEXT_PRIMARY)
		hb.add_child(vl)
		return vl

	_net_diag_rtt_lbl = add_row.call("Ping (RTT) / Jitter:")
	_net_diag_loss_lbl = add_row.call("Потери пакетов:")
	_net_diag_bw_lbl = add_row.call("Трафик вх / исх:")
	_net_diag_ch_lbl = add_row.call("Каналы 0 / 1 / 2:")
	_net_diag_burst_lbl = add_row.call("Пик пакетов / кадр:")
	_net_diag_vis_hz_lbl = add_row.call("Юниты в кадре (Гц):")
	_net_diag_err_lbl = add_row.call("Сглаживание (ошибка):")
	_net_diag_queue_lbl = add_row.call("В полёте / Чанки:")
	_net_diag_tick_lbl = add_row.call("Тик (разница):")
	_net_diag_cmd_lbl = add_row.call("Отклик команд:")
	_net_diag_sync_lbl = add_row.call("Статус:")

	_net_diag_prog_bar = ProgressBar.new()
	_net_diag_prog_bar.min_value = 0.0
	_net_diag_prog_bar.max_value = 100.0
	_net_diag_prog_bar.value = 100.0
	_net_diag_prog_bar.custom_minimum_size = Vector2(0, 12)
	_net_diag_prog_bar.show_percentage = false
	vb.add_child(_net_diag_prog_bar)

	_net_diag_resync_btn = Button.new()
	_net_diag_resync_btn.text = "Синхронизировать"
	_net_diag_resync_btn.icon = IconLibrary.get_icon("refresh")
	_net_diag_resync_btn.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	DesignTokens.style_button(_net_diag_resync_btn, "amber", 8, 4)
	_net_diag_resync_btn.pressed.connect(func():
		AudioSynth.play_click()
		if GameBridge.is_host:
			GameBridge.host_broadcast_paced_resync("Принудительная синхронизация")
		else:
			GameBridge.request_manual_resync("Ручная синхронизация")
	)
	vb.add_child(_net_diag_resync_btn)


func _toggle_net_diag() -> void:
	_net_diag_expanded = not _net_diag_expanded
	if _net_diag_panel != null:
		_net_diag_panel.visible = _net_diag_expanded and GameBridge.is_multiplayer
	if _net_diag_expanded:
		_refresh_net_diag()


func _refresh_net_diag() -> void:
	if _net_diag_pill == null or _net_diag_panel == null:
		return
	if not GameBridge.is_multiplayer or GameBridge.net == null:
		_net_diag_pill.visible = false
		_net_diag_panel.visible = false
		return
	_net_diag_pill.visible = true
	var st: Dictionary = GameBridge.net.call("get_network_stats")
	var rtt := int(st.get("rtt_ms", 0))
	var jit := int(st.get("jitter_ms", 0))
	var loss := float(st.get("packet_loss_pct", 0.0))
	var sync_ok := (GameBridge.mp_sync_status == "Синхронно")
	var short_st := "Синхр." if sync_ok else ("Синх..." if GameBridge.mp_sync_status.begins_with("Синх") else "Рассинхр.")
	_net_diag_pill.text = "%d мс | %s" % [rtt, short_st]
	var pill_col := DesignTokens.ACCENT_GREEN if (sync_ok and rtt < 160 and loss < 4.0) else (
		DesignTokens.ACCENT_AMBER if (sync_ok or GameBridge.mp_sync_status.begins_with("Синх")) else DesignTokens.ACCENT_RED
	)
	_net_diag_pill.add_theme_color_override("font_color", pill_col)

	if not _net_diag_expanded:
		_net_diag_panel.visible = false
		return
	_net_diag_panel.visible = true
	_net_diag_rtt_lbl.text = "%d мс / %d мс" % [rtt, jit]
	_net_diag_loss_lbl.text = "%.1f%%" % loss
	_net_diag_loss_lbl.add_theme_color_override("font_color", DesignTokens.ACCENT_RED if loss >= 5.0 else (DesignTokens.ACCENT_AMBER if loss >= 1.5 else DesignTokens.ACCENT_GREEN))
	_net_diag_bw_lbl.text = "%.1f / %.1f КБ/с" % [float(st.get("rx_kbps", 0.0)), float(st.get("tx_kbps", 0.0))]
	var ch0_k: float = float(st.get("ch0_tx_kbps" if GameBridge.is_host else "ch0_rx_kbps", 0.0))
	var ch1_k: float = float(st.get("ch1_tx_kbps" if GameBridge.is_host else "ch1_rx_kbps", 0.0))
	var ch2_k: float = float(st.get("ch2_tx_kbps" if GameBridge.is_host else "ch2_rx_kbps", 0.0))
	_net_diag_ch_lbl.text = "%.1f / %.1f / %.1f КБ/с" % [ch0_k, ch1_k, ch2_k]
	var max_pf: int = int(st.get("max_tx_pkts_per_frame" if GameBridge.is_host else "max_rx_pkts_per_frame", 0))
	_net_diag_burst_lbl.text = "%d пак/к" % max_pf
	_net_diag_burst_lbl.add_theme_color_override("font_color", DesignTokens.ACCENT_RED if max_pf > 18 else (DesignTokens.ACCENT_AMBER if max_pf > 10 else DesignTokens.ACCENT_GREEN))
	var mt: Dictionary = GameBridge.sim.call("get_mp_smoothness_telemetry") if (GameBridge.sim != null and GameBridge.sim.has_method("get_mp_smoothness_telemetry")) else {}
	if GameBridge.is_host:
		_net_diag_vis_hz_lbl.text = "Хост (%.0f т/с)" % float(mt.get("host_eff_tps", 12.0))
		_net_diag_vis_hz_lbl.add_theme_color_override("font_color", DesignTokens.TEXT_PRIMARY)
		_net_diag_err_lbl.text = "0.0 px (хост)"
		_net_diag_err_lbl.add_theme_color_override("font_color", DesignTokens.ACCENT_GREEN)
	else:
		var vhz: float = float(mt.get("visible_update_hz", 0.0))
		var eff_tps: float = maxf(6.0, float(mt.get("client_eff_tps", 10.0)))
		var green_hz: float = minf(14.0, eff_tps * 0.65)
		var amber_hz: float = minf(7.0, eff_tps * 0.35)
		_net_diag_vis_hz_lbl.text = "%.1f Гц" % vhz
		_net_diag_vis_hz_lbl.add_theme_color_override("font_color", DesignTokens.ACCENT_GREEN if vhz >= green_hz else (DesignTokens.ACCENT_AMBER if vhz >= amber_hz else DesignTokens.ACCENT_RED))
		var e_avg: float = float(mt.get("avg_err_px", 0.0))
		var e_max: float = float(mt.get("max_err_px", 0.0))
		_net_diag_err_lbl.text = "%.1f px (макс %.1f)" % [e_avg, e_max]
		_net_diag_err_lbl.add_theme_color_override("font_color", DesignTokens.ACCENT_GREEN if e_avg < 2.8 else (DesignTokens.ACCENT_AMBER if e_avg < 7.0 else DesignTokens.ACCENT_RED))
	_net_diag_queue_lbl.text = "%d Б / %d" % [int(st.get("reliable_in_transit", 0)), int(st.get("chunks_pending", 0))]
	var loc_tick := int(GameBridge.sim.call("get_sim_tick")) if GameBridge.sim != null else 0
	var tick_diff := maxi(0, GameBridge.mp_last_host_tick - loc_tick) if not GameBridge.is_host else 0
	_net_diag_tick_lbl.text = "%d (отст. %d)" % [loc_tick, tick_diff]
	_net_diag_cmd_lbl.text = ("%d мс" % GameBridge.mp_last_cmd_rtt_ms) if (not GameBridge.is_host and GameBridge.mp_last_cmd_rtt_ms > 0) else ("Хост" if GameBridge.is_host else "-")
	_net_diag_sync_lbl.text = GameBridge.mp_sync_status
	_net_diag_sync_lbl.add_theme_color_override("font_color", DesignTokens.ACCENT_GREEN if sync_ok else (DesignTokens.ACCENT_AMBER if GameBridge.mp_sync_status.begins_with("Синх") else DesignTokens.ACCENT_RED))
	var prog := float(st.get("snapshot_progress_pct", 100.0))
	_net_diag_prog_bar.value = clampf(prog, 0.0, 100.0)
