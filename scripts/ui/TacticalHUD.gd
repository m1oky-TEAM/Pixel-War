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

# Top bar widgets (clear labeled blocks + tooltips + responsive layout refs)
var _top_bar: PanelContainer
var _top_hbox: HBoxContainer
var _bot_bar: PanelContainer
var _bot_hbox: HBoxContainer
var _hover_pill: PanelContainer
var _flag_btn: TextureButton
var _country_name_lbl: Label
var _treasury_box: HBoxContainer
var _treasury_lbl: Label
var _income_lbl: Label
var _pop_box: HBoxContainer
var _pop_lbl: Label
var _mp_box: HBoxContainer
var _mp_lbl: Label
var _stab_box: HBoxContainer
var _stab_lbl: Label
var _pp_box: HBoxContainer
var _pp_lbl: Label
var _army_box: HBoxContainer
var _army_lbl: Label
var _wars_box: HBoxContainer
var _wars_lbl: Label
var _date_lbl: Label
var _ping_box: HBoxContainer
var _ping_lbl: Label
var _coop_btn: Button
var _coop_panel: PanelContainer
var _coop_members_box: VBoxContainer
var _inmatch_coop_modal: Control
var _inmatch_coop_msg: Label
var _inmatch_coop_req: Dictionary = {}
var _speed_btns: Array[Button] = []
var _qsave_btn: Button
var _menu_btn: Button
var _base_tool_btn: Button
var _deal_tool_btn: Button
var _bot_tool_btns: Array = [] # Array of {"btn": Button, "wide": String, "short": String}
var _metric_boxes: Array[HBoxContainer] = []
var _metric_prefixes: Array = [] # Array of {"lbl": Label, "wide": String, "med": String}
var _metric_vals: Array[Label] = []
var _layout_tier: int = -1 # 0=wide (>=1640), 1=medium (1360..1639), 2=compact (<1360)

# Left icon rail + Tween slide-out drawer
var _drawer_panel: PanelContainer
var _drawer_tabs: TabContainer
var _drawer_open: bool = false
var _drawer_tween: Tween = null
var _rail_btns: Array[Button] = []
var _drawer_width: float = 476.0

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
var _mil_bases_sig: String = ""
var _mil_pick_btn: Button
var _mil_supply_lbl: Label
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

# Bottom bar & interactive filtered HQ Event Feed
var _hover_lbl: Label
var _tool_lbl: Label
var _ev_panel: PanelContainer
var _ev_collapsed_btn: Button
var _ev_list_box: VBoxContainer
var _ev_empty_lbl: Label
var _ev_filter: String = "important"
var _ev_filter_btns: Dictionary = {}
var _ev_history: Array[Dictionary] = []
var _ev_collapsed: bool = false
var _ev_unread_important: int = 0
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
var _sel_cur_units: Array = []

# Short top-center tactical toast (e.g. neutral border access blocked)
var _toast_panel: PanelContainer
var _toast_lbl: Label
var _toast_tween: Tween = null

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
	GameBridge.state_updated.connect(refresh_hud)
	GameBridge.country_context_changed.connect(_on_country_context_changed)
	GameBridge.event_received.connect(_on_structured_event)
	GameBridge.notification_received.connect(_on_legacy_notification)
	GameBridge.mp_speed_changed.connect(_on_mp_speed_changed)
	GameBridge.mp_roster_changed.connect(_refresh_coop_members_panel)
	GameBridge.coop_request_received.connect(_on_inmatch_coop_request)
	GameBridge.coop_access_revoked.connect(_on_inmatch_coop_revoked)
	get_viewport().size_changed.connect(_apply_responsive_layout)
	call_deferred("_apply_responsive_layout")


func bind_controllers(ctrl: WorldMapController, pdlg: CountryPassportDialog, adlg: CountryActionDialog = null,
		wdlg: WarAnalyzerDialog = null, udlg: UNCharterDialog = null, bdlg: MilitaryBaseDialog = null,
		peacedlg: PeaceTreatyDialog = null, dealdlg: TerritoryDealDialog = null) -> void:
	map_ctrl = ctrl
	passport_dlg = pdlg
	country_action_dlg = adlg
	war_analyzer_dlg = wdlg
	un_charter_dlg = udlg
	military_base_dlg = bdlg
	peace_treaty_dlg = peacedlg
	territory_deal_dlg = dealdlg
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


func _make_card_style(bg: Color, border: Color, radius: int = 8) -> StyleBoxFlat:
	var sb := StyleBoxFlat.new()
	sb.bg_color = bg
	sb.border_color = border
	sb.set_border_width_all(1)
	sb.set_corner_radius_all(radius)
	sb.content_margin_left = 10.0
	sb.content_margin_right = 10.0
	sb.content_margin_top = 7.0
	sb.content_margin_bottom = 7.0
	return sb


func _style_btn(btn: Button, bg: Color, hover_bg: Color, border: Color) -> void:
	btn.add_theme_stylebox_override("normal", _make_card_style(bg, border, 8))
	btn.add_theme_stylebox_override("hover", _make_card_style(hover_bg, border.lightened(0.2), 8))
	btn.add_theme_stylebox_override("pressed", _make_card_style(bg.darkened(0.15), border, 8))


func _make_top_metric(parent: Control, icon_name: String, label_wide: String, label_med: String, val_col: Color) -> Array:
	var hb := HBoxContainer.new()
	hb.add_theme_constant_override("separation", 4)
	parent.add_child(hb)
	_metric_boxes.append(hb)

	var ic := TextureRect.new()
	ic.texture = IconLibrary.get_icon(icon_name)
	ic.custom_minimum_size = Vector2(15, 15)
	ic.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
	ic.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
	hb.add_child(ic)

	if label_wide != "":
		var pl := Label.new()
		pl.text = label_wide
		pl.add_theme_font_size_override("font_size", 11)
		pl.add_theme_color_override("font_color", Color(0.58, 0.68, 0.80))
		hb.add_child(pl)
		_metric_prefixes.append({"lbl": pl, "wide": label_wide, "med": label_med})

	var vl := Label.new()
	vl.add_theme_font_override("font", IconLibrary.get_mono_font(true))
	vl.add_theme_font_size_override("font_size", 13)
	vl.add_theme_color_override("font_color", val_col)
	hb.add_child(vl)
	_metric_vals.append(vl)
	return [hb, vl]


func _build_ui() -> void:
	# ==================== FLOATING GLASS TOP RESOURCE BAR (FULL-VIEWPORT RESPONSIVE) ====================
	_top_bar = PanelContainer.new()
	_top_bar.anchor_left = 0.0
	_top_bar.anchor_right = 1.0
	_top_bar.anchor_top = 0.0
	_top_bar.anchor_bottom = 0.0
	_top_bar.offset_left = 0
	_top_bar.offset_top = 0
	_top_bar.offset_right = 0
	_top_bar.offset_bottom = 46
	_top_bar.clip_contents = true
	_top_bar.add_theme_stylebox_override("panel", _make_compact_style(Color(0.052, 0.070, 0.106, 0.94), Color(0.18, 0.25, 0.36, 0.95), 0, 8.0, 5.0))
	add_child(_top_bar)

	_top_hbox = HBoxContainer.new()
	_top_hbox.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_top_hbox.add_theme_constant_override("separation", 8)
	_top_bar.add_child(_top_hbox)
	var tb := _top_hbox

	_flag_btn = TextureButton.new()
	_flag_btn.custom_minimum_size = Vector2(40, 26)
	_flag_btn.ignore_texture_size = true
	_flag_btn.stretch_mode = TextureButton.STRETCH_KEEP_ASPECT_CENTERED
	_flag_btn.texture_filter = CanvasItem.TEXTURE_FILTER_NEAREST
	_flag_btn.tooltip_text = "Открыть Паспорт государства"
	_flag_btn.pressed.connect(func():
		if passport_dlg: passport_dlg.open_for_country(GameBridge.player_country_id, true)
	)
	tb.add_child(_flag_btn)

	_country_name_lbl = Label.new()
	_country_name_lbl.add_theme_font_size_override("font_size", 13)
	_country_name_lbl.add_theme_color_override("font_color", Color(0.98, 0.96, 0.88))
	_country_name_lbl.text_overrun_behavior = TextServer.OVERRUN_TRIM_ELLIPSIS
	tb.add_child(_country_name_lbl)

	tb.add_child(VSeparator.new())

	# 1. Казна (+доход/д)
	var m_tr := _make_top_metric(tb, "coins", "Казна:", "Казна", Color(0.98, 0.84, 0.30))
	_treasury_box = m_tr[0]
	_treasury_lbl = m_tr[1]
	_income_lbl = Label.new()
	_income_lbl.add_theme_font_override("font", IconLibrary.get_mono_font(false))
	_income_lbl.add_theme_font_size_override("font_size", 11)
	_treasury_box.add_child(_income_lbl)

	# 2. Население (точное)
	var m_pop := _make_top_metric(tb, "users", "Нас.:", "Нас.", Color(0.38, 0.92, 0.58))
	_pop_box = m_pop[0]
	_pop_lbl = m_pop[1]

	# 3. Рекруты
	var m_mp := _make_top_metric(tb, "military", "Рекруты:", "Рекр.", Color(0.54, 0.82, 1.0))
	_mp_box = m_mp[0]
	_mp_lbl = m_mp[1]

	# 4. Стабильность
	var m_st := _make_top_metric(tb, "stability", "Стаб.:", "Стаб.", Color(0.42, 0.90, 0.84))
	_stab_box = m_st[0]
	_stab_lbl = m_st[1]

	# 5. Политическая власть
	var m_pp := _make_top_metric(tb, "crown", "Власть:", "Власть", Color(0.96, 0.78, 0.36))
	_pp_box = m_pp[0]
	_pp_lbl = m_pp[1]

	# 6. Дивизии / Техника
	var m_ar := _make_top_metric(tb, "shield", "Армия:", "Армия", Color(0.82, 0.88, 0.96))
	_army_box = m_ar[0]
	_army_lbl = m_ar[1]

	# 7. Активные войны (клик открывает «Анализатор войны»!)
	var m_wr := _make_top_metric(tb, "lasso", "Войны:", "Войны", Color(0.96, 0.44, 0.40))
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

	var spacer := Control.new()
	spacer.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	tb.add_child(spacer)

	var m_pg := _make_top_metric(tb, "network", "", "", Color(0.48, 0.86, 1.0))
	_ping_box = m_pg[0]
	_ping_lbl = m_pg[1]
	_ping_box.visible = false

	_coop_btn = Button.new()
	_coop_btn.text = "Страна (1)"
	_coop_btn.icon = IconLibrary.get_icon("users")
	_coop_btn.tooltip_text = "Участники совместного управления страной (лидер может отозвать доступ)"
	_coop_btn.visible = false
	_coop_btn.custom_minimum_size = Vector2(0, 26)
	_coop_btn.pressed.connect(func():
		_coop_panel.visible = not _coop_panel.visible
		if _coop_panel.visible:
			_refresh_coop_members_panel()
		AudioSynth.play_click()
	)
	tb.add_child(_coop_btn)

	_date_lbl = Label.new()
	_date_lbl.add_theme_font_override("font", IconLibrary.get_mono_font(true))
	_date_lbl.add_theme_font_size_override("font_size", 12)
	_date_lbl.add_theme_color_override("font_color", Color(0.96, 0.95, 0.86))
	tb.add_child(_date_lbl)

	var spd_box := HBoxContainer.new()
	spd_box.add_theme_constant_override("separation", 2)
	tb.add_child(spd_box)
	var speed_labels := ["", "1x", "2x", "3x", "4x", "5x"]
	for i in range(speed_labels.size()):
		var sb := Button.new()
		if i == 0:
			sb.icon = IconLibrary.get_icon("pause")
			sb.icon_alignment = HORIZONTAL_ALIGNMENT_CENTER
			sb.tooltip_text = "Пауза (Пробел)"
		else:
			sb.text = speed_labels[i]
		sb.custom_minimum_size = Vector2(26, 26)
		sb.add_theme_font_size_override("font_size", 11)
		var spd_idx := i
		sb.pressed.connect(func():
			GameBridge.set_mp_game_speed(spd_idx)
			_update_speed_buttons()
			AudioSynth.play_click()
		)
		spd_box.add_child(sb)
		_speed_btns.append(sb)
	_update_speed_buttons()

	_qsave_btn = Button.new()
	_qsave_btn.icon = IconLibrary.get_icon("save")
	_qsave_btn.icon_alignment = HORIZONTAL_ALIGNMENT_CENTER
	_qsave_btn.custom_minimum_size = Vector2(28, 26)
	_qsave_btn.tooltip_text = "Быстрое сохранение партии"
	_qsave_btn.pressed.connect(func(): _save_game("quicksave"))
	tb.add_child(_qsave_btn)

	_menu_btn = Button.new()
	_menu_btn.text = "Меню"
	_menu_btn.icon = IconLibrary.get_icon("menu")
	_menu_btn.custom_minimum_size = Vector2(0, 26)
	_menu_btn.pressed.connect(func(): return_to_menu_requested.emit())
	tb.add_child(_menu_btn)

	# ==================== LEFT COMPACT ICON RAIL + TWEEN SLIDE DRAWER ====================
	var rail := PanelContainer.new()
	rail.set_anchors_and_offsets_preset(Control.PRESET_LEFT_WIDE)
	rail.offset_left = 10
	rail.offset_top = 54
	rail.offset_right = 62
	rail.offset_bottom = -86
	add_child(rail)

	var rail_vb := VBoxContainer.new()
	rail_vb.add_theme_constant_override("separation", 8)
	rail.add_child(rail_vb)

	var rail_defs := [
		["economy", "Экономика, законы и жилые дома", 0],
		["tech", "Исследования и ядерное оружие", 1],
		["military", "Армия, техника и мобилизация населения", 2],
		["diplomacy", "Дипломатия, страны, союзы и колонии", 3],
		["save", "Сохранения и сетевая игра", 4],
	]
	for rd in rail_defs:
		var rb := Button.new()
		rb.icon = IconLibrary.get_icon(rd[0])
		rb.tooltip_text = rd[1]
		rb.custom_minimum_size = Vector2(36, 38)
		rb.icon_alignment = HORIZONTAL_ALIGNMENT_CENTER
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
	pass_rail_btn.tooltip_text = "Паспорт государства"
	pass_rail_btn.custom_minimum_size = Vector2(36, 38)
	pass_rail_btn.icon_alignment = HORIZONTAL_ALIGNMENT_CENTER
	pass_rail_btn.pressed.connect(func():
		if passport_dlg: passport_dlg.open_for_country(GameBridge.player_country_id, true)
		AudioSynth.play_click()
	)
	rail_vb.add_child(pass_rail_btn)

	var un_rail_btn := Button.new()
	un_rail_btn.icon = IconLibrary.get_icon("un")
	un_rail_btn.tooltip_text = "ООН и уставы военных блоков (НАТО / ОДКБ)"
	un_rail_btn.custom_minimum_size = Vector2(36, 38)
	un_rail_btn.icon_alignment = HORIZONTAL_ALIGNMENT_CENTER
	un_rail_btn.pressed.connect(func():
		if un_charter_dlg != null:
			un_charter_dlg.open_dialog()
		AudioSynth.play_click()
	)
	rail_vb.add_child(un_rail_btn)

	var war_rail_btn := Button.new()
	war_rail_btn.icon = IconLibrary.get_icon("war_analyzer")
	war_rail_btn.tooltip_text = "Анализатор войны"
	war_rail_btn.custom_minimum_size = Vector2(36, 38)
	war_rail_btn.icon_alignment = HORIZONTAL_ALIGNMENT_CENTER
	war_rail_btn.pressed.connect(func():
		if war_analyzer_dlg != null:
			war_analyzer_dlg.open_dialog()
		AudioSynth.play_click()
	)
	rail_vb.add_child(war_rail_btn)

	_drawer_panel = PanelContainer.new()
	_drawer_panel.set_anchors_and_offsets_preset(Control.PRESET_LEFT_WIDE)
	_drawer_panel.offset_left = -_drawer_width - 20.0
	_drawer_panel.offset_right = -20.0
	_drawer_panel.offset_top = 54
	_drawer_panel.offset_bottom = -86
	_drawer_panel.custom_minimum_size = Vector2(_drawer_width, 460.0)
	_drawer_panel.visible = false
	add_child(_drawer_panel)

	var drawer_root := VBoxContainer.new()
	drawer_root.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	drawer_root.size_flags_vertical = Control.SIZE_EXPAND_FILL
	drawer_root.add_theme_constant_override("separation", 6)
	_drawer_panel.add_child(drawer_root)

	var dhdr := HBoxContainer.new()
	drawer_root.add_child(dhdr)
	var dtitle := Label.new()
	dtitle.text = "ШТАБ УПРАВЛЕНИЯ"
	dtitle.add_theme_font_size_override("font_size", 12)
	dtitle.add_theme_color_override("font_color", Color(0.55, 0.78, 1.0))
	dtitle.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	dhdr.add_child(dtitle)
	var dclose := Button.new()
	dclose.icon = IconLibrary.get_icon("close")
	dclose.tooltip_text = "Свернуть панель"
	dclose.pressed.connect(func(): _set_drawer_open(false))
	dhdr.add_child(dclose)

	_drawer_tabs = TabContainer.new()
	_drawer_tabs.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_drawer_tabs.size_flags_vertical = Control.SIZE_EXPAND_FILL
	_drawer_tabs.custom_minimum_size = Vector2(430, 460)
	_drawer_tabs.tab_changed.connect(func(_i): _force_refresh_active_tab())
	drawer_root.add_child(_drawer_tabs)

	_build_economy_tab()
	_build_research_tab()
	_build_military_mobilization_tab()
	_build_diplomacy_tab()
	_build_saves_net_tab()

	# ==================== FLOATING GLASS BOTTOM TACTICAL BAR (FULL-VIEWPORT RESPONSIVE) ====================
	_bot_bar = PanelContainer.new()
	_bot_bar.anchor_left = 0.0
	_bot_bar.anchor_right = 1.0
	_bot_bar.anchor_top = 1.0
	_bot_bar.anchor_bottom = 1.0
	_bot_bar.offset_left = 0
	_bot_bar.offset_right = 0
	_bot_bar.offset_top = -46
	_bot_bar.offset_bottom = 0
	_bot_bar.clip_contents = true
	_bot_bar.add_theme_stylebox_override("panel", _make_compact_style(Color(0.052, 0.070, 0.106, 0.94), Color(0.18, 0.25, 0.36, 0.95), 0, 8.0, 5.0))
	add_child(_bot_bar)

	_bot_hbox = HBoxContainer.new()
	_bot_hbox.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_bot_hbox.add_theme_constant_override("separation", 5)
	_bot_bar.add_child(_bot_hbox)
	var bb := _bot_hbox

	var tools := [
		["Выбор", "Выбор", "select", "cursor", Color(0.88, 0.92, 0.98)],
		["Лассо (захват)", "Лассо", "lasso_poly", "lasso", Color(0.98, 0.42, 0.38)],
		["Стрела удара", "Стрела", "lasso_arrow", "arrow", Color(0.98, 0.76, 0.26)],
		["Сброс лассо", "Сброс", "clear_lasso", "close", Color(0.72, 0.78, 0.86)],
		["Такт. ЯО", "Такт.ЯО", "nuke_tac", "nuke", Color(0.98, 0.84, 0.24)],
		["Страт. МБР", "МБР", "nuke_strat", "nuke", Color(0.98, 0.32, 0.30)],
	]
	for tdef in tools:
		var b := Button.new()
		b.text = tdef[0]
		b.icon = IconLibrary.get_icon(tdef[3])
		b.add_theme_color_override("font_color", tdef[4])
		var tcode: String = tdef[2]
		b.pressed.connect(func():
			if tcode == "clear_lasso":
				_hide_lasso_planner(false)
				GameBridge.submit_command({"action": "clear_lasso"})
				if map_ctrl:
					map_ctrl.cancel_draft_lasso()
					map_ctrl.set_tool_mode("select")
			elif map_ctrl:
				_hide_lasso_planner(false)
				map_ctrl.set_tool_mode(tcode)
			AudioSynth.play_click()
		)
		bb.add_child(b)
		_bot_tool_btns.append({"btn": b, "wide": tdef[0], "short": tdef[1]})

	bb.add_child(VSeparator.new())

	var views := [
		["Политика", "Полит."],
		["Дипломатия", "Дипло"],
		["Рельеф", "Рельеф"],
		["Бункеры", "Бункеры"],
	]
	for i in range(views.size()):
		var vb := Button.new()
		vb.text = views[i][0]
		if i == 0:
			vb.icon = IconLibrary.get_icon("layers")
		var vm := i
		vb.pressed.connect(func():
			if map_ctrl: map_ctrl.set_map_view_mode(vm)
			AudioSynth.play_click()
		)
		bb.add_child(vb)
		_bot_tool_btns.append({"btn": vb, "wide": views[i][0], "short": views[i][1]})

	_base_tool_btn = Button.new()
	_base_tool_btn.text = "Военная база"
	_base_tool_btn.icon = IconLibrary.get_icon("base")
	_base_tool_btn.tooltip_text = "Построить военную базу в любой точке своей/союзной территории (320 казны, 35 стали)"
	_base_tool_btn.add_theme_color_override("font_color", Color(0.46, 0.86, 1.0))
	_base_tool_btn.pressed.connect(func():
		_hide_lasso_planner(false)
		if map_ctrl:
			map_ctrl.set_tool_mode("build_base")
		AudioSynth.play_click()
	)
	bb.add_child(_base_tool_btn)
	_bot_tool_btns.append({"btn": _base_tool_btn, "wide": "Военная база", "short": "База"})

	_deal_tool_btn = Button.new()
	_deal_tool_btn.text = "Обмен землями"
	_deal_tool_btn.icon = IconLibrary.get_icon("deal")
	_deal_tool_btn.tooltip_text = "Открыть конструктор территориальных сделок (покупка, продажа и обмен областями, городами, техникой и технологиями)"
	_deal_tool_btn.add_theme_color_override("font_color", Color(0.98, 0.80, 0.34))
	_deal_tool_btn.pressed.connect(func():
		_hide_lasso_planner(false)
		if territory_deal_dlg != null:
			territory_deal_dlg.open_deal(0)
		AudioSynth.play_click()
	)
	bb.add_child(_deal_tool_btn)
	_bot_tool_btns.append({"btn": _deal_tool_btn, "wide": "Обмен землями", "short": "Обмен"})

	# Compact floating region/mode info pill above BottomBar (so long region names never overflow BottomBar!)
	_hover_pill = PanelContainer.new()
	_hover_pill.set_anchors_and_offsets_preset(Control.PRESET_BOTTOM_LEFT)
	_hover_pill.offset_left = 10
	_hover_pill.offset_top = -80
	_hover_pill.offset_right = 520
	_hover_pill.offset_bottom = -52
	_hover_pill.mouse_filter = Control.MOUSE_FILTER_IGNORE
	_hover_pill.add_theme_stylebox_override("panel", _make_compact_style(Color(0.052, 0.072, 0.110, 0.88), Color(0.18, 0.26, 0.38, 0.90), 8, 9.0, 3.0))
	add_child(_hover_pill)

	var hp_hb := HBoxContainer.new()
	hp_hb.add_theme_constant_override("separation", 8)
	hp_hb.mouse_filter = Control.MOUSE_FILTER_IGNORE
	_hover_pill.add_child(hp_hb)

	_tool_lbl = Label.new()
	_tool_lbl.text = "Режим: Выбор"
	_tool_lbl.add_theme_font_size_override("font_size", 11)
	_tool_lbl.add_theme_color_override("font_color", Color(0.95, 0.84, 0.36))
	_tool_lbl.mouse_filter = Control.MOUSE_FILTER_IGNORE
	hp_hb.add_child(_tool_lbl)

	var hp_sep := VSeparator.new()
	hp_sep.mouse_filter = Control.MOUSE_FILTER_IGNORE
	hp_hb.add_child(hp_sep)

	_hover_lbl = Label.new()
	_hover_lbl.text = "ЛКМ по стране — дипломатия"
	_hover_lbl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_hover_lbl.clip_text = true
	_hover_lbl.text_overrun_behavior = TextServer.OVERRUN_TRIM_ELLIPSIS
	_hover_lbl.add_theme_font_override("font", IconLibrary.get_mono_font(false))
	_hover_lbl.add_theme_font_size_override("font_size", 11)
	_hover_lbl.add_theme_color_override("font_color", Color(0.76, 0.86, 0.96))
	_hover_lbl.mouse_filter = Control.MOUSE_FILTER_IGNORE
	hp_hb.add_child(_hover_lbl)

	# ==================== INTERACTIVE FILTERED HQ EVENT FEED ====================
	_ev_panel = PanelContainer.new()
	_ev_panel.set_anchors_and_offsets_preset(Control.PRESET_BOTTOM_RIGHT)
	_ev_panel.offset_left = -480
	_ev_panel.offset_top = -256
	_ev_panel.offset_right = -16
	_ev_panel.offset_bottom = -52
	_ev_panel.mouse_filter = Control.MOUSE_FILTER_STOP
	_ev_panel.add_theme_stylebox_override("panel", _make_card_style(Color(0.055, 0.074, 0.112, 0.92), Color(0.20, 0.28, 0.42, 0.95), 10))
	add_child(_ev_panel)

	var ev_vb := VBoxContainer.new()
	ev_vb.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	ev_vb.size_flags_vertical = Control.SIZE_EXPAND_FILL
	ev_vb.add_theme_constant_override("separation", 5)
	_ev_panel.add_child(ev_vb)

	var ev_hdr_row := HBoxContainer.new()
	ev_hdr_row.add_theme_constant_override("separation", 4)
	ev_vb.add_child(ev_hdr_row)

	var ev_hdr := Label.new()
	ev_hdr.text = "СВОДКА"
	ev_hdr.add_theme_font_override("font", IconLibrary.get_mono_font(true))
	ev_hdr.add_theme_font_size_override("font_size", 11)
	ev_hdr.add_theme_color_override("font_color", Color(0.54, 0.80, 1.0))
	ev_hdr_row.add_child(ev_hdr)

	var filter_defs := [
		["important", "Важное"],
		["wars", "Войны"],
		["diplomacy", "Дипломатия"],
		["all", "Все"],
	]
	for fd in filter_defs:
		var fk: String = str(fd[0])
		var fb := Button.new()
		fb.text = str(fd[1])
		fb.add_theme_font_size_override("font_size", 10)
		fb.custom_minimum_size = Vector2(0, 24)
		fb.pressed.connect(func():
			_set_event_filter(fk)
			AudioSynth.play_click()
		)
		ev_hdr_row.add_child(fb)
		_ev_filter_btns[fk] = fb

	var ev_sp := Control.new()
	ev_sp.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	ev_hdr_row.add_child(ev_sp)

	var ev_fold_btn := Button.new()
	ev_fold_btn.text = "Свернуть"
	ev_fold_btn.add_theme_font_size_override("font_size", 10)
	ev_fold_btn.custom_minimum_size = Vector2(0, 24)
	ev_fold_btn.tooltip_text = "Свернуть сводку штаба в компактную плашку"
	_style_compact_btn(ev_fold_btn, Color(0.09, 0.12, 0.18, 0.94), Color(0.14, 0.19, 0.28, 1.0), Color(0.24, 0.34, 0.48, 0.9))
	ev_fold_btn.pressed.connect(func():
		_set_event_feed_collapsed(true)
		AudioSynth.play_click()
	)
	ev_hdr_row.add_child(ev_fold_btn)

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
	_ev_empty_lbl.text = "Важных событий пока нет. Здесь отображаются события вашей страны, союзников и границ."
	_ev_empty_lbl.autowrap_mode = TextServer.AUTOWRAP_WORD
	_ev_empty_lbl.add_theme_font_size_override("font_size", 11)
	_ev_empty_lbl.add_theme_color_override("font_color", Color(0.56, 0.66, 0.78))
	_ev_list_box.add_child(_ev_empty_lbl)

	# Compact collapsed pill strictly in bottom-right corner above BottomBar
	_ev_collapsed_btn = Button.new()
	_ev_collapsed_btn.set_anchors_and_offsets_preset(Control.PRESET_BOTTOM_RIGHT)
	_ev_collapsed_btn.offset_left = -212
	_ev_collapsed_btn.offset_top = -86
	_ev_collapsed_btn.offset_right = -16
	_ev_collapsed_btn.offset_bottom = -52
	_ev_collapsed_btn.text = "Сводка штаба"
	_ev_collapsed_btn.icon = IconLibrary.get_icon("layers")
	_ev_collapsed_btn.add_theme_font_size_override("font_size", 11)
	_ev_collapsed_btn.visible = false
	_ev_collapsed_btn.mouse_filter = Control.MOUSE_FILTER_STOP
	_ev_collapsed_btn.pressed.connect(func():
		_set_event_feed_collapsed(false)
		AudioSynth.play_click()
	)
	add_child(_ev_collapsed_btn)
	_update_event_filter_styles()
	_update_collapsed_pill_visual()

	# ==================== CORPS STACK / AIRBASE WING INSPECTOR POPUP ====================
	_stack_panel = PanelContainer.new()
	_stack_panel.set_anchors_and_offsets_preset(Control.PRESET_BOTTOM_LEFT)
	_stack_panel.offset_left = 72
	_stack_panel.offset_top = -342
	_stack_panel.offset_right = 412
	_stack_panel.offset_bottom = -86
	_stack_panel.visible = false
	_stack_panel.mouse_filter = Control.MOUSE_FILTER_STOP
	_stack_panel.add_theme_stylebox_override("panel", _make_card_style(Color(0.055, 0.075, 0.115, 0.96), Color(0.26, 0.42, 0.64, 0.96), 10))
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
	_stack_title_lbl.add_theme_font_override("font", IconLibrary.get_mono_font(true))
	_stack_title_lbl.add_theme_font_size_override("font_size", 11)
	_stack_title_lbl.add_theme_color_override("font_color", Color(0.98, 0.86, 0.36))
	st_hdr.add_child(_stack_title_lbl)

	var st_all_btn := Button.new()
	st_all_btn.text = "Все"
	st_all_btn.tooltip_text = "Выделить все соединения в этом стеке"
	st_all_btn.add_theme_font_size_override("font_size", 10)
	_style_compact_btn(st_all_btn, Color(0.10, 0.24, 0.38, 0.95), Color(0.14, 0.34, 0.54, 1.0), Color(0.30, 0.58, 0.86, 1.0), 6.0, 2.0)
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
	st_close.pressed.connect(func(): _stack_panel.visible = false)
	st_hdr.add_child(st_close)

	_stack_hint_lbl = Label.new()
	_stack_hint_lbl.text = "ПКМ по карте — переместить выделенные войска"
	_stack_hint_lbl.add_theme_font_size_override("font_size", 10)
	_stack_hint_lbl.add_theme_color_override("font_color", Color(0.60, 0.74, 0.88))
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

	# ==================== OWN CITY / REGION CARD (CLEAN BUILDING SLOTS) ====================
	_city_card_panel = PanelContainer.new()
	_city_card_panel.set_anchors_and_offsets_preset(Control.PRESET_TOP_RIGHT)
	_city_card_panel.offset_left = -396
	_city_card_panel.offset_right = -12
	_city_card_panel.offset_top = 64
	_city_card_panel.offset_bottom = 424
	_city_card_panel.visible = false
	_city_card_panel.mouse_filter = Control.MOUSE_FILTER_STOP
	_city_card_panel.add_theme_stylebox_override("panel", _make_card_style(Color(0.054, 0.074, 0.112, 0.96), Color(0.22, 0.34, 0.50, 0.96), 12))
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
	cc_ic.custom_minimum_size = Vector2(20, 20)
	cc_ic.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
	cc_ic.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
	cc_hdr.add_child(cc_ic)

	var cc_titles := VBoxContainer.new()
	cc_titles.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	cc_titles.add_theme_constant_override("separation", 1)
	cc_hdr.add_child(cc_titles)

	_city_card_title_lbl = Label.new()
	_city_card_title_lbl.add_theme_font_override("font", IconLibrary.get_mono_font(true))
	_city_card_title_lbl.add_theme_font_size_override("font_size", 14)
	_city_card_title_lbl.add_theme_color_override("font_color", Color(0.98, 0.96, 0.86))
	cc_titles.add_child(_city_card_title_lbl)

	_city_card_sub_lbl = Label.new()
	_city_card_sub_lbl.add_theme_font_size_override("font_size", 10)
	_city_card_sub_lbl.add_theme_color_override("font_color", Color(0.60, 0.72, 0.86))
	cc_titles.add_child(_city_card_sub_lbl)

	var cc_close := Button.new()
	cc_close.icon = IconLibrary.get_icon("close")
	cc_close.custom_minimum_size = Vector2(26, 26)
	cc_close.pressed.connect(func(): _city_card_panel.visible = false)
	cc_hdr.add_child(cc_close)

	_city_card_pop_lbl = Label.new()
	_city_card_pop_lbl.add_theme_font_override("font", IconLibrary.get_mono_font(false))
	_city_card_pop_lbl.add_theme_font_size_override("font_size", 11)
	_city_card_pop_lbl.add_theme_color_override("font_color", Color(0.42, 0.92, 0.62))
	cc_vb.add_child(_city_card_pop_lbl)

	var slots_cap := Label.new()
	slots_cap.text = "ПОСТРОЕННЫЕ ОБЪЕКТЫ И УКРЕПЛЕНИЯ"
	slots_cap.add_theme_font_override("font", IconLibrary.get_mono_font(true))
	slots_cap.add_theme_font_size_override("font_size", 10)
	slots_cap.add_theme_color_override("font_color", Color(0.56, 0.78, 0.98))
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
	cc_build_btn.add_theme_font_size_override("font_size", 11)
	_style_compact_btn(cc_build_btn, Color(0.10, 0.30, 0.22, 0.95), Color(0.14, 0.42, 0.30, 1.0), Color(0.24, 0.74, 0.48, 1.0), 8.0, 4.0)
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
	cc_spawn_btn.add_theme_font_size_override("font_size", 11)
	_style_compact_btn(cc_spawn_btn, Color(0.10, 0.22, 0.36, 0.95), Color(0.14, 0.32, 0.50, 1.0), Color(0.28, 0.56, 0.84, 1.0), 8.0, 4.0)
	cc_spawn_btn.pressed.connect(func():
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
	_lasso_panel.offset_left = -245
	_lasso_panel.offset_right = 245
	_lasso_panel.offset_top = -196
	_lasso_panel.offset_bottom = -64
	_lasso_panel.visible = false
	_lasso_panel.mouse_filter = Control.MOUSE_FILTER_STOP
	_lasso_panel.add_theme_stylebox_override("panel", _make_card_style(Color(0.058, 0.076, 0.118, 0.97), Color(0.88, 0.56, 0.22, 0.96), 10))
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
	lp_ic.custom_minimum_size = Vector2(16, 16)
	lp_ic.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
	lp_ic.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
	lp_hdr.add_child(lp_ic)

	var lp_title := Label.new()
	lp_title.text = "ПЛАН НАСТУПЛЕНИЯ (ЛАССО)"
	lp_title.add_theme_font_override("font", IconLibrary.get_mono_font(true))
	lp_title.add_theme_font_size_override("font_size", 11)
	lp_title.add_theme_color_override("font_color", Color(0.98, 0.80, 0.32))
	lp_hdr.add_child(lp_title)

	_lasso_target_lbl = Label.new()
	_lasso_target_lbl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_lasso_target_lbl.clip_text = true
	_lasso_target_lbl.text_overrun_behavior = TextServer.OVERRUN_TRIM_ELLIPSIS
	_lasso_target_lbl.add_theme_font_size_override("font_size", 11)
	_lasso_target_lbl.add_theme_color_override("font_color", Color(0.96, 0.56, 0.50))
	lp_hdr.add_child(_lasso_target_lbl)

	var lp_close := Button.new()
	lp_close.icon = IconLibrary.get_icon("close")
	lp_close.custom_minimum_size = Vector2(24, 24)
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
	_lasso_avail_lbl.add_theme_font_override("font", IconLibrary.get_mono_font(false))
	_lasso_avail_lbl.add_theme_font_size_override("font_size", 11)
	_lasso_avail_lbl.add_theme_color_override("font_color", Color(0.68, 0.84, 0.98))
	lp_stat_row.add_child(_lasso_avail_lbl)

	_lasso_chosen_lbl = Label.new()
	_lasso_chosen_lbl.text = "Отправить: 0 див."
	_lasso_chosen_lbl.add_theme_font_override("font", IconLibrary.get_mono_font(true))
	_lasso_chosen_lbl.add_theme_font_size_override("font_size", 11)
	_lasso_chosen_lbl.add_theme_color_override("font_color", Color(0.98, 0.90, 0.44))
	lp_stat_row.add_child(_lasso_chosen_lbl)

	var lp_ctl_row := HBoxContainer.new()
	lp_ctl_row.add_theme_constant_override("separation", 6)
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
		pb.custom_minimum_size = Vector2(44, 24)
		pb.add_theme_font_override("font", IconLibrary.get_mono_font(true))
		pb.add_theme_font_size_override("font_size", 10)
		_style_compact_btn(pb, Color(0.10, 0.16, 0.26, 0.96), Color(0.16, 0.25, 0.40, 1.0), Color(0.32, 0.50, 0.76, 0.95), 5.0, 2.0)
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
	_lasso_launch_btn.text = "Начать наступление"
	_lasso_launch_btn.icon = IconLibrary.get_icon("military")
	_lasso_launch_btn.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_lasso_launch_btn.custom_minimum_size = Vector2(0, 30)
	_lasso_launch_btn.add_theme_font_size_override("font_size", 12)
	_style_compact_btn(_lasso_launch_btn, Color(0.46, 0.14, 0.14, 0.97), Color(0.60, 0.18, 0.18, 1.0), Color(0.94, 0.36, 0.30, 1.0), 10.0, 4.0)
	_lasso_launch_btn.pressed.connect(_on_lasso_launch_pressed)
	lp_btns.add_child(_lasso_launch_btn)

	var lp_cancel := Button.new()
	lp_cancel.text = "Отмена"
	lp_cancel.custom_minimum_size = Vector2(92, 30)
	lp_cancel.add_theme_font_size_override("font_size", 11)
	_style_compact_btn(lp_cancel, Color(0.10, 0.13, 0.20, 0.95), Color(0.16, 0.20, 0.30, 1.0), Color(0.28, 0.36, 0.48, 0.95), 8.0, 4.0)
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
	_sel_bar_panel.offset_left = -306
	_sel_bar_panel.offset_right = 306
	_sel_bar_panel.offset_top = -132
	_sel_bar_panel.offset_bottom = -64
	_sel_bar_panel.visible = false
	_sel_bar_panel.mouse_filter = Control.MOUSE_FILTER_STOP
	_sel_bar_panel.add_theme_stylebox_override("panel", _make_card_style(Color(0.054, 0.078, 0.120, 0.96), Color(0.26, 0.48, 0.76, 0.96), 10))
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
	sb_ic.custom_minimum_size = Vector2(16, 16)
	sb_ic.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
	sb_ic.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
	sb_top.add_child(sb_ic)

	_sel_title_lbl = Label.new()
	_sel_title_lbl.text = "ВЫДЕЛЕНО: 0 див."
	_sel_title_lbl.add_theme_font_override("font", IconLibrary.get_mono_font(true))
	_sel_title_lbl.add_theme_font_size_override("font_size", 11)
	_sel_title_lbl.add_theme_color_override("font_color", Color(0.98, 0.88, 0.36))
	sb_top.add_child(_sel_title_lbl)

	_sel_branches_lbl = Label.new()
	_sel_branches_lbl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_sel_branches_lbl.clip_text = true
	_sel_branches_lbl.text_overrun_behavior = TextServer.OVERRUN_TRIM_ELLIPSIS
	_sel_branches_lbl.add_theme_font_size_override("font_size", 11)
	_sel_branches_lbl.add_theme_color_override("font_color", Color(0.84, 0.92, 1.0))
	sb_top.add_child(_sel_branches_lbl)

	_sel_stats_lbl = Label.new()
	_sel_stats_lbl.add_theme_font_override("font", IconLibrary.get_mono_font(true))
	_sel_stats_lbl.add_theme_font_size_override("font_size", 11)
	_sel_stats_lbl.add_theme_color_override("font_color", Color(0.36, 0.92, 0.56))
	sb_top.add_child(_sel_stats_lbl)

	var sb_bot := HBoxContainer.new()
	sb_bot.add_theme_constant_override("separation", 6)
	sb_vb.add_child(sb_bot)

	var sb_hint := Label.new()
	sb_hint.text = "ПКМ по карте — перебросить весь отряд строем"
	sb_hint.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	sb_hint.add_theme_font_size_override("font_size", 10)
	sb_hint.add_theme_color_override("font_color", Color(0.58, 0.72, 0.86))
	sb_bot.add_child(sb_hint)

	var sb_stop_btn := Button.new()
	sb_stop_btn.text = "Стоп / Удерживать позицию"
	sb_stop_btn.icon = IconLibrary.get_icon("pause")
	sb_stop_btn.add_theme_font_size_override("font_size", 10)
	sb_stop_btn.custom_minimum_size = Vector2(0, 26)
	_style_compact_btn(sb_stop_btn, Color(0.34, 0.22, 0.08, 0.96), Color(0.46, 0.30, 0.11, 1.0), Color(0.92, 0.68, 0.24, 1.0), 8.0, 2.0)
	sb_stop_btn.pressed.connect(_on_stop_selected_units_pressed)
	sb_bot.add_child(sb_stop_btn)

	var sb_base_btn := Button.new()
	sb_base_btn.text = "На базу"
	sb_base_btn.icon = IconLibrary.get_icon("base")
	sb_base_btn.tooltip_text = "Разместить выделенные дивизии в ближайшей построенной военной базе"
	sb_base_btn.add_theme_font_size_override("font_size", 10)
	sb_base_btn.custom_minimum_size = Vector2(0, 26)
	_style_compact_btn(sb_base_btn, Color(0.08, 0.24, 0.34, 0.96), Color(0.12, 0.34, 0.48, 1.0), Color(0.32, 0.72, 0.96, 1.0), 8.0, 2.0)
	sb_base_btn.pressed.connect(_on_send_selected_to_nearest_base)
	sb_bot.add_child(sb_base_btn)

	var sb_list_btn := Button.new()
	sb_list_btn.text = "Состав"
	sb_list_btn.add_theme_font_size_override("font_size", 10)
	sb_list_btn.custom_minimum_size = Vector2(64, 26)
	_style_compact_btn(sb_list_btn, Color(0.10, 0.18, 0.30, 0.96), Color(0.15, 0.26, 0.44, 1.0), Color(0.28, 0.48, 0.74, 0.95), 7.0, 2.0)
	sb_list_btn.pressed.connect(func():
		if _stack_panel != null:
			if _stack_panel.visible:
				_stack_panel.visible = false
			elif not _sel_cur_units.is_empty():
				_on_unit_stack_clicked(_sel_cur_units, false, Vector2.ZERO)
		AudioSynth.play_click()
	)
	sb_bot.add_child(sb_list_btn)

	var sb_clr := Button.new()
	sb_clr.icon = IconLibrary.get_icon("close")
	sb_clr.tooltip_text = "Снять выделение"
	sb_clr.custom_minimum_size = Vector2(26, 26)
	sb_clr.pressed.connect(func():
		if map_ctrl != null:
			map_ctrl.clear_selection()
		AudioSynth.play_click()
	)
	sb_bot.add_child(sb_clr)

	# ==================== TACTICAL STATUS TOAST (NEUTRAL BORDER BLOCKED, ETC.) ====================
	_toast_panel = PanelContainer.new()
	_toast_panel.anchor_left = 0.5
	_toast_panel.anchor_right = 0.5
	_toast_panel.anchor_top = 0.0
	_toast_panel.anchor_bottom = 0.0
	_toast_panel.offset_left = -260
	_toast_panel.offset_right = 260
	_toast_panel.offset_top = 62
	_toast_panel.offset_bottom = 96
	_toast_panel.visible = false
	_toast_panel.mouse_filter = Control.MOUSE_FILTER_IGNORE
	_toast_panel.add_theme_stylebox_override("panel", _make_card_style(Color(0.22, 0.12, 0.06, 0.95), Color(0.94, 0.62, 0.22, 0.98), 8))
	add_child(_toast_panel)

	_toast_lbl = Label.new()
	_toast_lbl.horizontal_alignment = HORIZONTAL_ALIGNMENT_CENTER
	_toast_lbl.vertical_alignment = VERTICAL_ALIGNMENT_CENTER
	_toast_lbl.add_theme_font_size_override("font_size", 12)
	_toast_lbl.add_theme_color_override("font_color", Color(1.0, 0.94, 0.82))
	_toast_lbl.mouse_filter = Control.MOUSE_FILTER_IGNORE
	_toast_panel.add_child(_toast_lbl)


func _toggle_or_switch_drawer(tab_idx: int) -> void:
	if _drawer_open and _drawer_tabs.current_tab == tab_idx:
		_set_drawer_open(false)
	else:
		_drawer_tabs.current_tab = tab_idx
		_set_drawer_open(true)
		_force_refresh_active_tab()


func _set_drawer_open(open_state: bool) -> void:
	_drawer_open = open_state
	if _drawer_tween != null and _drawer_tween.is_running():
		_drawer_tween.kill()
	_drawer_tween = create_tween().set_trans(Tween.TRANS_CUBIC).set_ease(Tween.EASE_OUT)
	if open_state:
		_drawer_panel.visible = true
		_drawer_tween.parallel().tween_property(_drawer_panel, "offset_left", 70.0, 0.22)
		_drawer_tween.parallel().tween_property(_drawer_panel, "offset_right", 70.0 + _drawer_width, 0.22)
	else:
		_drawer_tween.parallel().tween_property(_drawer_panel, "offset_left", -_drawer_width - 20.0, 0.18)
		_drawer_tween.parallel().tween_property(_drawer_panel, "offset_right", -20.0, 0.18)
		_drawer_tween.chain().tween_callback(func():
			if not _drawer_open:
				_drawer_panel.visible = false
		)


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

	var h1 := Label.new(); h1.text = "Форма правления и законы"; h1.add_theme_color_override("font_color", Color(0.48, 0.80, 1.0))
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

	var h2 := Label.new(); h2.text = "Строительство в регионе (дома, заводы, бункеры)"; h2.add_theme_color_override("font_color", Color(0.36, 0.90, 0.56))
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

	_eco_region_stats = Label.new()
	_eco_region_stats.autowrap_mode = TextServer.AUTOWRAP_WORD
	_eco_region_stats.add_theme_font_override("font", IconLibrary.get_mono_font(false))
	_eco_region_stats.add_theme_font_size_override("font_size", 11)
	vb.add_child(_eco_region_stats)

	var house_hint := Label.new()
	house_hint.text = "Жилые дома дают +420 000 мест жилого фонда, ускоряют прирост населения и повышают стабильность."
	house_hint.autowrap_mode = TextServer.AUTOWRAP_WORD
	house_hint.add_theme_font_size_override("font_size", 10)
	house_hint.add_theme_color_override("font_color", Color(0.56, 0.84, 0.68))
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
	qh.text = "Очередь строительства"
	qh.add_theme_color_override("font_color", Color(0.95, 0.82, 0.34))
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
	vb.custom_minimum_size = Vector2(410, 420)
	vb.add_theme_constant_override("separation", 6)
	_drawer_tabs.add_child(vb)

	var act_row := HBoxContainer.new()
	act_row.add_theme_constant_override("separation", 6)
	vb.add_child(act_row)

	_tech_active_lbl = Label.new()
	_tech_active_lbl.text = "Нет активного исследования"
	_tech_active_lbl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_tech_active_lbl.autowrap_mode = TextServer.AUTOWRAP_WORD
	_tech_active_lbl.add_theme_color_override("font_color", Color(0.45, 0.85, 1.0))
	act_row.add_child(_tech_active_lbl)

	_tech_cancel_btn = Button.new()
	_tech_cancel_btn.text = "Отменить"
	_tech_cancel_btn.icon = IconLibrary.get_icon("close")
	_tech_cancel_btn.visible = false
	_tech_cancel_btn.custom_minimum_size = Vector2(0, 26)
	_tech_cancel_btn.add_theme_font_size_override("font_size", 10)
	_style_compact_btn(_tech_cancel_btn, Color(0.32, 0.12, 0.12, 0.94), Color(0.44, 0.16, 0.16, 1.0), Color(0.76, 0.28, 0.28, 0.95), 7.0, 2.0)
	_tech_cancel_btn.pressed.connect(func():
		GameBridge.submit_command({"action": "cancel_research"})
		_tech_dirty_sig = ""
		AudioSynth.play_click()
	)
	act_row.add_child(_tech_cancel_btn)

	_tech_progress = ProgressBar.new()
	_tech_progress.max_value = 100.0
	_tech_progress.custom_minimum_size = Vector2(0, 20)
	vb.add_child(_tech_progress)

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
	scroll.custom_minimum_size = Vector2(0, 320)
	scroll.horizontal_scroll_mode = ScrollContainer.SCROLL_MODE_DISABLED
	vb.add_child(scroll)
	_tech_list_box = VBoxContainer.new()
	_tech_list_box.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_tech_list_box.add_theme_constant_override("separation", 6)
	scroll.add_child(_tech_list_box)


func _make_compact_style(bg: Color, border: Color, radius: int = 6, pad_x: float = 7.0, pad_y: float = 3.0) -> StyleBoxFlat:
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


func _style_compact_btn(btn: Button, bg: Color, hover_bg: Color, border: Color, pad_x: float = 7.0, pad_y: float = 3.0) -> void:
	btn.add_theme_stylebox_override("normal", _make_compact_style(bg, border, 6, pad_x, pad_y))
	btn.add_theme_stylebox_override("hover", _make_compact_style(hover_bg, border.lightened(0.22), 6, pad_x, pad_y))
	btn.add_theme_stylebox_override("pressed", _make_compact_style(bg.darkened(0.15), border, 6, pad_x, pad_y))


func _build_military_mobilization_tab() -> void:
	var root_vb := VBoxContainer.new()
	root_vb.name = "Армия"
	root_vb.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	root_vb.size_flags_vertical = Control.SIZE_EXPAND_FILL
	root_vb.custom_minimum_size = Vector2(410, 420)
	root_vb.add_theme_constant_override("separation", 6)
	_drawer_tabs.add_child(root_vb)

	# ==================== 1. COMPACT MOBILIZATION STRIP (3 TIGHT ROWS) ====================
	var mob_card := PanelContainer.new()
	mob_card.add_theme_stylebox_override("panel", _make_compact_style(Color(0.062, 0.086, 0.130, 0.96), Color(0.20, 0.30, 0.45, 1.0), 8, 9.0, 6.0))
	root_vb.add_child(mob_card)
	var mvb := VBoxContainer.new()
	mvb.add_theme_constant_override("separation", 4)
	mob_card.add_child(mvb)

	# Row 1: Single crisp status line
	_mob_summary_lbl = Label.new()
	_mob_summary_lbl.text = "Гражданские: — | Резерв (рекруты): — | В армии: —"
	_mob_summary_lbl.add_theme_font_override("font", IconLibrary.get_mono_font(true))
	_mob_summary_lbl.add_theme_font_size_override("font_size", 10)
	_mob_summary_lbl.add_theme_color_override("font_color", Color(0.86, 0.93, 1.0))
	_mob_summary_lbl.clip_text = true
	_mob_summary_lbl.text_overrun_behavior = TextServer.OVERRUN_TRIM_ELLIPSIS
	mvb.add_child(_mob_summary_lbl)

	_mob_pending_lbl = Label.new()
	_mob_pending_lbl.add_theme_font_override("font", IconLibrary.get_mono_font(false))
	_mob_pending_lbl.add_theme_font_size_override("font_size", 10)
	_mob_pending_lbl.add_theme_color_override("font_color", Color(0.45, 0.86, 1.0))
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
	_mob_pct_lbl.add_theme_font_override("font", IconLibrary.get_mono_font(true))
	_mob_pct_lbl.add_theme_font_size_override("font_size", 11)
	_mob_pct_lbl.add_theme_color_override("font_color", Color(0.96, 0.84, 0.36))
	sl_row.add_child(_mob_pct_lbl)

	for pct_val: float in [1.0, 3.0, 7.0, 15.0]:
		var tb := Button.new()
		tb.text = "%d%%" % int(pct_val)
		tb.custom_minimum_size = Vector2(34, 24)
		tb.add_theme_font_size_override("font_size", 10)
		_style_compact_btn(tb, Color(0.09, 0.13, 0.20, 0.94), Color(0.15, 0.22, 0.34, 1.0), Color(0.24, 0.34, 0.50, 0.9), 4.0, 2.0)
		var pv: float = pct_val
		tb.pressed.connect(func():
			_mob_slider.value = pv
			AudioSynth.play_click()
		)
		sl_row.add_child(tb)

	# Row 3: Exact SpinBox + one clear green "Призвать" + small "Распустить"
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
	btn_mob.add_theme_font_size_override("font_size", 11)
	_style_compact_btn(btn_mob, Color(0.10, 0.36, 0.22, 0.96), Color(0.14, 0.48, 0.30, 1.0), Color(0.24, 0.80, 0.48, 1.0), 8.0, 3.0)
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
	btn_demob.add_theme_font_size_override("font_size", 10)
	_style_compact_btn(btn_demob, Color(0.11, 0.14, 0.20, 0.94), Color(0.17, 0.22, 0.32, 1.0), Color(0.28, 0.36, 0.50, 0.9), 8.0, 3.0)
	btn_demob.pressed.connect(func():
		var cnt := int(_mob_spin.value)
		if cnt > 0:
			GameBridge.submit_command({"action": "demobilize", "count": cnt})
			AudioSynth.play_click()
	)
	act_row.add_child(btn_demob)

	_mob_preview_lbl = Label.new()
	_mob_preview_lbl.add_theme_font_override("font", IconLibrary.get_mono_font(false))
	_mob_preview_lbl.add_theme_font_size_override("font_size", 10)
	_mob_preview_lbl.add_theme_color_override("font_color", Color(0.64, 0.76, 0.90))
	_mob_preview_lbl.clip_text = true
	_mob_preview_lbl.text_overrun_behavior = TextServer.OVERRUN_TRIM_ELLIPSIS
	mvb.add_child(_mob_preview_lbl)

	# ==================== 2. COMPACT BRANCH FILTER TABS ====================
	var filter_row := HBoxContainer.new()
	filter_row.add_theme_constant_override("separation", 4)
	root_vb.add_child(filter_row)

	var mil_tabs := [
		["all", "Все"],
		["infantry", "Пехота"],
		["armor", "Танки и техника"],
		["air", "Авиация и БПЛА"],
		["navy", "Флот"],
	]
	for mt in mil_tabs:
		var mkey: String = str(mt[0])
		var fb := Button.new()
		fb.text = str(mt[1])
		fb.add_theme_font_size_override("font_size", 10)
		fb.custom_minimum_size = Vector2(0, 26)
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
	sp_lbl.add_theme_font_size_override("font_size", 11)
	sp_lbl.add_theme_color_override("font_color", Color(0.66, 0.78, 0.90))
	sp_row.add_child(sp_lbl)

	_mil_spawn_opt = OptionButton.new()
	_mil_spawn_opt.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_mil_spawn_opt.clip_text = true
	_mil_spawn_opt.text_overrun_behavior = TextServer.OVERRUN_TRIM_ELLIPSIS
	_mil_spawn_opt.add_theme_font_size_override("font_size", 11)
	_mil_spawn_opt.item_selected.connect(func(i):
		if _eco_region_opt != null and i >= 0 and i < _eco_region_opt.item_count:
			_eco_region_opt.selected = i
	)
	sp_row.add_child(_mil_spawn_opt)

	_mil_pick_btn = Button.new()
	_mil_pick_btn.text = "Город на карте"
	_mil_pick_btn.icon = IconLibrary.get_icon("city")
	_mil_pick_btn.add_theme_font_size_override("font_size", 10)
	_mil_pick_btn.tooltip_text = "Выбрать дружественный город кликом прямо на карте"
	_style_compact_btn(_mil_pick_btn, Color(0.09, 0.15, 0.24, 0.95), Color(0.14, 0.23, 0.36, 1.0), Color(0.28, 0.44, 0.66, 0.95), 7.0, 3.0)
	_mil_pick_btn.pressed.connect(func():
		if map_ctrl != null:
			var next_mode := "select" if map_ctrl.tool_mode == "pick_spawn" else "pick_spawn"
			map_ctrl.set_tool_mode(next_mode)
		AudioSynth.play_click()
	)
	sp_row.add_child(_mil_pick_btn)

	# Compact Supply Limit & Army Upkeep Bar
	_mil_supply_lbl = Label.new()
	_mil_supply_lbl.text = "Лимит снабжения: — | Содержание: — | В сборке: 0"
	_mil_supply_lbl.add_theme_font_override("font", IconLibrary.get_mono_font(false))
	_mil_supply_lbl.add_theme_font_size_override("font_size", 10)
	_mil_supply_lbl.add_theme_color_override("font_color", Color(0.68, 0.82, 0.96))
	_mil_supply_lbl.clip_text = true
	_mil_supply_lbl.text_overrun_behavior = TextServer.OVERRUN_TRIM_ELLIPSIS
	root_vb.add_child(_mil_supply_lbl)

	# ==================== 4. COMPACT SCROLLABLE UNIT LIST (+1 / +5) & ASSEMBLY QUEUE ====================
	var u_scroll := ScrollContainer.new()
	u_scroll.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	u_scroll.size_flags_vertical = Control.SIZE_EXPAND_FILL
	u_scroll.custom_minimum_size = Vector2(0, 220)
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

	# Collapsible KB section at the bottom (clean, out of the way until opened)
	_kb_toggle_btn = Button.new()
	_kb_toggle_btn.text = "КБ: разработать свою модель техники (300 казны)"
	_kb_toggle_btn.icon = IconLibrary.get_icon("star")
	_kb_toggle_btn.alignment = HORIZONTAL_ALIGNMENT_LEFT
	_kb_toggle_btn.add_theme_font_size_override("font_size", 10)
	_style_compact_btn(_kb_toggle_btn, Color(0.08, 0.11, 0.16, 0.92), Color(0.12, 0.17, 0.25, 1.0), Color(0.24, 0.30, 0.42, 0.85), 8.0, 4.0)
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
		if k == _mil_filter:
			_style_compact_btn(b, Color(0.14, 0.30, 0.52, 0.98), Color(0.18, 0.38, 0.64, 1.0), Color(0.38, 0.68, 1.0, 1.0), 6.0, 3.0)
			b.add_theme_color_override("font_color", Color(0.96, 0.98, 1.0))
		else:
			_style_compact_btn(b, Color(0.08, 0.11, 0.17, 0.90), Color(0.13, 0.18, 0.27, 1.0), Color(0.20, 0.28, 0.40, 0.85), 6.0, 3.0)
			b.add_theme_color_override("font_color", Color(0.70, 0.78, 0.88))


func _on_spawn_region_picked(rid: int) -> void:
	_sync_country_regions(false)
	var idx := _eco_region_ids.find(rid)
	var sidx := _mil_spawn_ids.find(rid)
	if sidx >= 0 and _mil_spawn_opt != null:
		_mil_spawn_opt.selected = sidx
	if idx >= 0:
		if _eco_region_opt != null and idx < _eco_region_opt.item_count:
			_eco_region_opt.selected = idx
		_refresh_region_stats()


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
	if rid <= 0:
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
	_style_btn(un_diplo_btn, Color(0.10, 0.24, 0.42, 0.96), Color(0.15, 0.34, 0.58, 1.0), Color(0.34, 0.66, 0.98, 1.0))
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

	var ah := Label.new(); ah.text = "Создать военно-экономический союз"; ah.add_theme_color_override("font_color", Color(0.48, 0.82, 1.0))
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
	abtn.pressed.connect(func():
		var nm := _alliance_name_edit.text.strip_edges()
		if nm == "": nm = "Военный Альянс"
		GameBridge.submit_command({"action": "create_alliance", "name": nm, "emblem": "shield", "color": "#22C55E"})
		_diplo_dirty_sig = ""
		AudioSynth.play_confirm()
	)
	arow.add_child(abtn)

	_alliances_box = VBoxContainer.new()
	_alliances_box.add_theme_constant_override("separation", 3)
	bvb.add_child(_alliances_box)

	var ch := Label.new(); ch.text = "Ваши колонии"; ch.add_theme_color_override("font_color", Color(0.95, 0.65, 0.30))
	bvb.add_child(ch)
	_colonies_box = VBoxContainer.new()
	_colonies_box.add_theme_constant_override("separation", 4)
	bvb.add_child(_colonies_box)


func _build_saves_net_tab() -> void:
	var scroll := ScrollContainer.new()
	scroll.name = "Сохранения"
	scroll.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	scroll.size_flags_vertical = Control.SIZE_EXPAND_FILL
	scroll.custom_minimum_size = Vector2(410, 420)
	scroll.horizontal_scroll_mode = ScrollContainer.SCROLL_MODE_DISABLED
	_drawer_tabs.add_child(scroll)
	var vb := VBoxContainer.new()
	vb.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	vb.add_theme_constant_override("separation", 8)
	scroll.add_child(vb)

	var h1 := Label.new(); h1.text = "Сохранение текущей партии"; h1.add_theme_color_override("font_color", Color(0.95, 0.84, 0.35))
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
	sbtn.pressed.connect(func(): _save_game(_save_name_edit.text.strip_edges()))
	srow.add_child(sbtn)

	_saves_box = VBoxContainer.new()
	_saves_box.add_theme_constant_override("separation", 4)
	vb.add_child(_saves_box)

	vb.add_child(HSeparator.new())
	var h2 := Label.new(); h2.text = "Сетевая игра (Radmin VPN)"; h2.add_theme_color_override("font_color", Color(0.35, 0.92, 0.58))
	vb.add_child(h2)
	_net_info_lbl = Label.new()
	_net_info_lbl.autowrap_mode = TextServer.AUTOWRAP_WORD
	_net_info_lbl.add_theme_font_override("font", IconLibrary.get_mono_font(false))
	_net_info_lbl.add_theme_font_size_override("font_size", 11)
	vb.add_child(_net_info_lbl)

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
	for i in range(_speed_btns.size()):
		_speed_btns[i].modulate = Color(1.0, 0.88, 0.35) if i == GameBridge.game_speed else Color.WHITE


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
	_city_card_title_lbl.text = "г. %s%s" % [str(r.get("city", "")), cap_tag]
	_city_card_sub_lbl.text = "%s%s" % [str(r.get("name", "")), coast_tag]
	_city_card_pop_lbl.text = "Население: %s / Жильё: %s" % [
		IconLibrary.format_int(int(r.get("population", 0))),
		IconLibrary.format_int(int(r.get("housing_capacity", 0)))
	]

	for ch in _city_card_slots_grid.get_children():
		_city_card_slots_grid.remove_child(ch)
		ch.queue_free()

	var slots := [
		["housing", "Жилые дома", "%d кв." % int(r.get("housing_districts", 0)), Color(0.40, 0.90, 0.58)],
		["factory", "Гражд. заводы", "%d" % int(r.get("civ_factories", 0)), Color(0.54, 0.82, 1.0)],
		["military", "Воен. заводы", "%d" % int(r.get("mil_factories", 0)), Color(0.96, 0.78, 0.36)],
		["layers", "Верфи", "%d" % int(r.get("dockyards", 0)), Color(0.48, 0.78, 0.96)],
		["power", "Электростанции", "%d" % int(r.get("power_plants", 0)), Color(0.96, 0.88, 0.38)],
		["economy", "Инфраструктура", "%d / 10" % int(r.get("infrastructure", 0)), Color(0.76, 0.86, 0.96)],
		["bunker", "Бункеры / ДОТы", "%d / 5" % int(r.get("bunkers", 0)), Color(0.84, 0.76, 0.58)],
		["radar", "ПВО / ПРО", "%d / 5" % int(r.get("aa_batteries", 0)), Color(0.46, 0.88, 0.92)],
		["shelter", "Убежища ГО", "%d / 10" % int(r.get("shelters", 0)), Color(0.68, 0.82, 0.72)],
		["nuke", "Ядерные шахты", "%d" % int(r.get("nuclear_silos", 0)), Color(0.98, 0.44, 0.38)],
	]
	for sd in slots:
		var slot_pc := PanelContainer.new()
		slot_pc.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		slot_pc.add_theme_stylebox_override("panel", _make_compact_style(Color(0.072, 0.098, 0.148, 0.94), Color(0.18, 0.25, 0.36, 0.90), 6, 7.0, 4.0))
		var sh := HBoxContainer.new()
		sh.add_theme_constant_override("separation", 6)
		slot_pc.add_child(sh)
		var sic := TextureRect.new()
		sic.texture = IconLibrary.get_icon(str(sd[0]))
		sic.custom_minimum_size = Vector2(14, 14)
		sic.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
		sic.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
		sh.add_child(sic)
		var sl := Label.new()
		sl.text = str(sd[1])
		sl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		sl.add_theme_font_size_override("font_size", 10)
		sl.add_theme_color_override("font_color", Color(0.72, 0.80, 0.90))
		sl.clip_text = true
		sh.add_child(sl)
		var sv := Label.new()
		sv.text = str(sd[2])
		sv.add_theme_font_override("font", IconLibrary.get_mono_font(true))
		sv.add_theme_font_size_override("font_size", 11)
		sv.add_theme_color_override("font_color", sd[3])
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
		row_btn.add_theme_font_size_override("font_size", 10)
		_style_compact_btn(row_btn, Color(0.075, 0.104, 0.156, 0.94), Color(0.12, 0.18, 0.28, 1.0), Color(0.20, 0.30, 0.44, 0.90), 6.0, 3.0)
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

		var ul := Label.new()
		ul.text = umodel
		ul.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		ul.clip_text = true
		ul.text_overrun_behavior = TextServer.OVERRUN_TRIM_ELLIPSIS
		ul.add_theme_font_size_override("font_size", 11)
		ul.add_theme_color_override("font_color", Color(0.94, 0.97, 1.0))
		ul.mouse_filter = Control.MOUSE_FILTER_IGNORE
		rh.add_child(ul)

		var ust := Label.new()
		ust.text = "HP %d%% | Орг %d%%" % [hp_pct, org_pct]
		ust.add_theme_font_override("font", IconLibrary.get_mono_font(false))
		ust.add_theme_font_size_override("font_size", 10)
		ust.add_theme_color_override("font_color", Color(0.36, 0.92, 0.56) if hp_pct >= 60 else Color(0.98, 0.46, 0.36))
		ust.mouse_filter = Control.MOUSE_FILTER_IGNORE
		rh.add_child(ust)

		_stack_list_box.add_child(row_btn)


func _on_lasso_draft_ready(preview_info: Dictionary, _points: PackedVector2Array, _arrow_mode: bool) -> void:
	if _lasso_panel == null:
		return
	var raw_ids: PackedInt32Array = preview_info.get("nearby_unit_ids", PackedInt32Array())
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
	_sel_stats_lbl.text = "Боеспособность: %d%% | Орг.: %d%%" % [avg_hp, avg_org]
	_sel_stats_lbl.add_theme_color_override("font_color", Color(0.36, 0.92, 0.56) if avg_hp >= 65 else (Color(0.98, 0.78, 0.28) if avg_hp >= 35 else Color(0.96, 0.36, 0.32)))

	if _lasso_panel == null or not _lasso_panel.visible:
		_sel_bar_panel.visible = true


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
	if is_warning:
		_toast_panel.add_theme_stylebox_override("panel", _make_card_style(Color(0.24, 0.11, 0.06, 0.95), Color(0.96, 0.58, 0.20, 0.98), 8))
	else:
		_toast_panel.add_theme_stylebox_override("panel", _make_card_style(Color(0.07, 0.14, 0.22, 0.95), Color(0.34, 0.68, 0.96, 0.96), 8))
	_toast_panel.modulate = Color(1.0, 1.0, 1.0, 1.0)
	_toast_panel.visible = true
	if _toast_tween != null and _toast_tween.is_running():
		_toast_tween.kill()
	_toast_tween = create_tween()
	_toast_tween.tween_interval(2.8)
	_toast_tween.tween_property(_toast_panel, "modulate:a", 0.0, 0.6)
	_toast_tween.tween_callback(func(): _toast_panel.visible = false)


func _on_map_cell_hovered(cid: int, rid: int, _cell: Vector2i) -> void:
	if GameBridge.sim == null or cid <= 0:
		_hover_lbl.text = "Океан / Международные воды"
		return
	var cinfo: Dictionary = GameBridge.sim.call("get_country_info", cid)
	var rinfo: Dictionary = GameBridge.sim.call("get_region_info", rid)
	_hover_lbl.text = "%s  |  %s (г. %s)  |  Население: %s  |  Бункеры: %d  ПВО: %d" % [
		str(cinfo.get("name", "")), str(rinfo.get("name", "")), str(rinfo.get("city", "")),
		IconLibrary.format_int(int(rinfo.get("population", 0))),
		int(rinfo.get("bunkers", 0)), int(rinfo.get("aa_batteries", 0))
	]


func _on_tool_changed(t: String) -> void:
	match t:
		"select": _tool_lbl.text = "Режим: Выбор"
		"lasso_poly": _tool_lbl.text = "Лассо: обведите территорию врага (ЛКМ)"
		"lasso_arrow": _tool_lbl.text = "Стрела: укажите направление удара (ЛКМ)"
		"pick_spawn": _tool_lbl.text = "Выбор города спавна: кликните по вашему региону (ЛКМ)"
		"build_base": _tool_lbl.text = "Военная база: кликните по своей/союзной территории (320 к., 35 ст.)"
		"deploy_base_target": _tool_lbl.text = "Развёртывание гарнизона: укажите точку на карте (ЛКМ)"
		"deal_region": _tool_lbl.text = "Сделка (Области): кликните ЛКМ по вашей области или области партнёра"
		"deal_lasso": _tool_lbl.text = "Сделка (Лассо): обведите произвольный участок земли на карте"
		"nuke_tac": _tool_lbl.text = "Тактический ядерный удар: укажите цель"
		"nuke_strat": _tool_lbl.text = "Стратегическая МБР: укажите цель"
	if _mil_pick_btn != null:
		if t == "pick_spawn":
			_style_compact_btn(_mil_pick_btn, Color(0.45, 0.32, 0.08, 0.96), Color(0.56, 0.40, 0.10, 1.0), Color(0.98, 0.78, 0.26, 1.0), 7.0, 3.0)
		else:
			_style_compact_btn(_mil_pick_btn, Color(0.09, 0.15, 0.24, 0.95), Color(0.14, 0.23, 0.36, 1.0), Color(0.28, 0.44, 0.66, 0.95), 7.0, 3.0)


func _get_selected_eco_region_id() -> int:
	if _eco_region_opt != null and _eco_region_opt.selected >= 0 and _eco_region_opt.selected < _eco_region_ids.size():
		return _eco_region_ids[_eco_region_opt.selected]
	return _eco_region_ids[0] if _eco_region_ids.size() > 0 else -1


func _get_selected_spawn_region_id() -> int:
	if _mil_spawn_opt != null and _mil_spawn_opt.selected >= 0 and _mil_spawn_opt.selected < _mil_spawn_ids.size():
		return _mil_spawn_ids[_mil_spawn_opt.selected]
	return _get_selected_eco_region_id()


func _sync_country_regions(force: bool = false) -> void:
	if GameBridge.sim == null:
		return
	var cur_cid := GameBridge.player_country_id
	var regs: Array = GameBridge.sim.call("get_country_regions", cur_cid)
	var bases: Array = GameBridge.sim.call("get_military_bases_snapshot")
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
	var prev_eco := _get_selected_eco_region_id()
	var prev_spawn := _get_selected_spawn_region_id()
	_eco_region_opt.clear()
	if _mil_spawn_opt != null:
		_mil_spawn_opt.clear()
	_eco_region_ids.clear()
	_mil_spawn_ids.clear()

	var pick_eco := 0
	var pick_spawn := 0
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
			if rid == prev_spawn or (prev_spawn <= 0 and my_bases.is_empty() and i == 0):
				pick_spawn = _mil_spawn_ids.size() - 1
	if _eco_region_ids.size() > 0:
		_eco_region_opt.selected = pick_eco
	if _mil_spawn_opt != null and _mil_spawn_ids.size() > 0:
		_mil_spawn_opt.selected = pick_spawn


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
	if not visible or GameBridge.sim == null or not GameBridge.sim.call("is_initialized"):
		return
	var cid := GameBridge.player_country_id
	var c: Dictionary = GameBridge.sim.call("get_country_info", cid)
	var ws: Dictionary = GameBridge.sim.call("get_world_summary")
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
	_income_lbl.text = "(%+.1f/д)" % inc
	_income_lbl.add_theme_color_override("font_color", Color(0.35, 0.92, 0.56) if inc >= 0.0 else Color(0.96, 0.36, 0.34))
	_treasury_box.tooltip_text = (
		"Казна государства: %s (доход %+.1f/день)\n" +
		"ВВП: $%.1f млрд\n" +
		"Запасы сырья: Нефть %.0f | Сталь %.0f | Вольфрам %.0f | Уран %.0f | Энергия %+.0f"
	) % [
		IconLibrary.format_int(int(c.get("treasury", 0.0))), inc, float(c.get("gdp", 0.0)),
		float(c.get("oil", 0.0)), float(c.get("steel", 0.0)), float(c.get("tungsten", 0.0)),
		float(c.get("uranium", 0.0)), float(c.get("power", 0.0))
	]

	# 2. Точное население
	var tot_pop := int(c.get("population", 0))
	var civ_pop := int(c.get("civilian_population", tot_pop))
	var mp := int(c.get("manpower", 0))
	var army_p := int(c.get("army_personnel", 0))
	_last_total_pop = maxi(100, tot_pop)
	_pop_lbl.text = IconLibrary.format_int(tot_pop)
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
	_army_lbl.text = "%d / %d" % [ucnt, sup_lim]
	_army_lbl.add_theme_color_override("font_color", Color(0.98, 0.44, 0.36) if ucnt > sup_lim else Color(0.84, 0.90, 0.98))
	var over_note := ("\nПРЕВЫШЕН ЛИМИТ СНАБЖЕНИЯ (+%.0f%%): содержание резко выросло, боеспособность снижена!" % over_pen) if ucnt > sup_lim else "\nСнабжение в норме (лимит растёт от военных заводов и инфраструктуры)"
	_army_box.tooltip_text = "Дивизий: %d / лимит снабжения %d\nЛичный состав: %s чел.\nСодержание армии: -%.1f казны/д, -%.1f нефти/д\nЯдерный арсенал: %d такт., %d страт.%s" % [
		ucnt, sup_lim, IconLibrary.format_int(army_p), upk_d, oil_d, nt, ns, over_note
	]

	# 7. Активные войны
	var my_wars: Array = c.get("war_details", [])
	_wars_lbl.text = str(my_wars.size())
	_wars_lbl.add_theme_color_override("font_color", Color(0.98, 0.34, 0.32) if my_wars.size() > 0 else Color(0.62, 0.74, 0.86))
	if my_wars.is_empty():
		_wars_box.tooltip_text = "Ваша страна находится в состоянии мира.\nВсего войн в мире: %d" % int(ws.get("active_wars", 0))
	else:
		var wlines: Array[String] = []
		for w in my_wars:
			wlines.append("%s (%s)" % [str(w.get("name", "")), str(w.get("goal_ru", ""))])
		_wars_box.tooltip_text = "Активные войны вашей страны:\n- " + "\n- ".join(wlines)

	_date_lbl.text = str(ws.get("date", "01.01.2026"))

	_ping_box.visible = GameBridge.is_multiplayer and GameBridge.net != null
	if _ping_box.visible:
		_ping_lbl.text = "%d мс" % int(GameBridge.net.call("get_ping_ms"))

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
			_refresh_military_tab()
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
	_eco_region_stats.text = (
		"Население: %s / Жилой фонд: %s (%d кв. домов)\n" +
		"Заводы: %d гражд. / %d воен. / %d верфей | Электро: %d\n" +
		"Оборона: Бункеры %d/5 | ПВО %d/5 | Убежища %d/10 | Шахты: %d"
	) % [
		IconLibrary.format_int(int(r.get("population", 0))),
		IconLibrary.format_int(int(r.get("housing_capacity", 0))),
		int(r.get("housing_districts", 0)),
		int(r.get("civ_factories", 0)), int(r.get("mil_factories", 0)), int(r.get("dockyards", 0)),
		int(r.get("power_plants", 0)),
		int(r.get("bunkers", 0)), int(r.get("aa_batteries", 0)), int(r.get("shelters", 0)), int(r.get("nuclear_silos", 0))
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
		card.add_theme_stylebox_override("panel", _make_card_style(Color(0.065, 0.090, 0.138, 0.94), Color(0.20, 0.28, 0.42, 1.0), 8))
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
		hdr.add_theme_font_size_override("font_size", 11)
		hdr.add_theme_color_override("font_color", Color(0.92, 0.95, 1.0))
		cvb.add_child(hdr)
		var pb := ProgressBar.new()
		pb.max_value = 100.0
		pb.value = float(item.get("progress_pct", 0.0))
		pb.custom_minimum_size = Vector2(0, 12)
		pb.show_percentage = false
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
		var cvb := VBoxContainer.new()
		card.add_child(cvb)
		var row := HBoxContainer.new()
		cvb.add_child(row)
		var nm := Label.new()
		nm.text = "[Ур.%d] %s" % [int(t.get("tier", 1)), str(t.get("name", ""))]
		nm.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		var done := bool(t.get("completed", false))
		var act := bool(t.get("active", false))
		var unl := bool(t.get("unlockable", false))
		nm.add_theme_color_override("font_color", Color(0.35, 0.92, 0.55) if done else (Color(0.35, 0.85, 1.0) if act else (Color.WHITE if unl else Color(0.55, 0.60, 0.68))))
		row.add_child(nm)

		var btn := Button.new()
		if done:
			btn.text = "Изучено"; btn.icon = IconLibrary.get_icon("check"); btn.disabled = true
		elif act:
			btn.text = "В процессе"; btn.icon = IconLibrary.get_icon("tech"); btn.disabled = true
		elif unl:
			btn.text = "Изучить (%.0f)" % float(t.get("cost", 100.0))
			var tid := str(t.get("id", ""))
			btn.pressed.connect(func():
				GameBridge.submit_command({"action": "research", "tech_id": tid})
				_tech_dirty_sig = ""
				AudioSynth.play_confirm()
			)
		else:
			btn.text = "Закрыто"; btn.icon = IconLibrary.get_icon("lock"); btn.disabled = true
		row.add_child(btn)

		var desc := Label.new()
		desc.text = str(t.get("desc", ""))
		desc.autowrap_mode = TextServer.AUTOWRAP_WORD
		desc.add_theme_font_size_override("font_size", 11)
		desc.add_theme_color_override("font_color", Color(0.66, 0.74, 0.84))
		cvb.add_child(desc)
		_tech_list_box.add_child(card)


func _refresh_military_tab() -> void:
	var cid := GameBridge.player_country_id
	var cinfo: Dictionary = GameBridge.sim.call("get_country_info", cid)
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
		var uq: Array = GameBridge.sim.call("get_unit_production_queue", cid)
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
				for idx_q in range(mini(uq.size(), 4)):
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
				if uq.size() > 4:
					var ml := Label.new()
					ml.text = "  ... и ещё %d в производстве" % (uq.size() - 4)
					ml.add_theme_font_size_override("font_size", 10)
					ml.add_theme_color_override("font_color", Color(0.58, 0.70, 0.84))
					_mil_prod_box.add_child(ml)

	var cat: Array = GameBridge.sim.call("get_unit_catalog_for_country", cid)
	var custom_vars: Array = cinfo.get("custom_variants", [])

	var unl_cnt := 0
	var mil_have := int(cinfo.get("mil_factories_total", 0))
	for u in cat:
		if bool(u.get("unlocked", true)): unl_cnt += 1
	var sig := "%s|%d|%d|%d" % [_mil_filter, unl_cnt, custom_vars.size(), mil_have]
	if sig == _mil_dirty_sig:
		return
	_mil_dirty_sig = sig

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
		card.add_theme_stylebox_override("panel", _make_compact_style(
			Color(0.068, 0.092, 0.138, 0.94) if unl else Color(0.055, 0.068, 0.095, 0.78),
			Color(0.19, 0.27, 0.40, 0.95) if unl else Color(0.14, 0.18, 0.26, 0.70),
			7, 7.0, 4.0
		))
		var h := HBoxContainer.new()
		h.add_theme_constant_override("separation", 7)
		h.alignment = BoxContainer.ALIGNMENT_CENTER
		card.add_child(h)

		# Pixel-art equipment model preview (38x38 Nearest)
		var icon_frame := PanelContainer.new()
		icon_frame.custom_minimum_size = Vector2(40, 40)
		icon_frame.add_theme_stylebox_override("panel", _make_compact_style(Color(0.042, 0.060, 0.092, 0.96), Color(0.22, 0.30, 0.44, 0.85), 6, 2.0, 2.0))
		var sp_rect := TextureRect.new()
		sp_rect.texture = IconLibrary.get_sprite("unit_" + utype)
		sp_rect.custom_minimum_size = Vector2(36, 36)
		sp_rect.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
		sp_rect.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
		sp_rect.texture_filter = CanvasItem.TEXTURE_FILTER_NEAREST
		if not unl:
			sp_rect.modulate = Color(0.55, 0.60, 0.68, 0.75)
		icon_frame.add_child(sp_rect)
		h.add_child(icon_frame)

		# Compact 2-line info: Title + 3 main stats (Attack, Defense, Cost & Recruits)
		var info_vb := VBoxContainer.new()
		info_vb.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		info_vb.add_theme_constant_override("separation", 2)
		h.add_child(info_vb)

		var l1 := Label.new()
		l1.text = ("%s — %s" % [uname, umodel]) if (umodel != "" and umodel != uname) else uname
		l1.clip_text = true
		l1.text_overrun_behavior = TextServer.OVERRUN_TRIM_ELLIPSIS
		l1.tooltip_text = l1.text
		l1.add_theme_font_size_override("font_size", 11)
		l1.add_theme_color_override("font_color", Color(0.94, 0.97, 1.0) if unl else Color(0.58, 0.64, 0.74))
		info_vb.add_child(l1)

		var l2 := Label.new()
		var b_days := int(u.get("build_days", 0))
		var req_mf := int(u.get("req_mil_factories", 0))
		var d_tag := (" | %d дн." % b_days) if b_days > 0 else ""
		l2.text = "Атк %.0f | Защ %.0f | %.0f к., %s%s" % [
			float(u.get("attack", 0)), float(u.get("defense", 0)),
			float(u.get("cost_treasury", 0)), IconLibrary.format_pop_short(int(u.get("cost_manpower", 0))), d_tag
		]
		l2.clip_text = true
		l2.text_overrun_behavior = TextServer.OVERRUN_TRIM_ELLIPSIS
		l2.add_theme_font_override("font", IconLibrary.get_mono_font(false))
		l2.add_theme_font_size_override("font_size", 10)
		l2.add_theme_color_override("font_color", Color(0.64, 0.76, 0.88))
		info_vb.add_child(l2)

		var full_tip := "%s\nЦена: %.0f казны, %.0f стали, %.0f нефти, %.0f вольфрама | Рекруты: %s\nСодержание: -%.1f к./д, -%.2f нефти/д | Сборка: %s | Воен. заводы: %d/%d" % [
			l1.text, float(u.get("cost_treasury", 0)), float(u.get("cost_steel", 0)),
			float(u.get("cost_oil", 0)), float(u.get("cost_tungsten", 0)),
			IconLibrary.format_int(int(u.get("cost_manpower", 0))),
			float(u.get("daily_upkeep", 2.6)), float(u.get("daily_oil", 0.15)),
			("%d дн." % b_days) if b_days > 0 else "сразу", mil_have, req_mf
		]
		card.tooltip_text = full_tip

		# Quick-order buttons: +1 and +5 (check both tech unlock & military factory requirement!)
		var fac_ok := (mil_have >= req_mf)
		if unl and fac_ok:
			var b1 := Button.new()
			b1.text = "+1"
			b1.tooltip_text = full_tip
			b1.custom_minimum_size = Vector2(36, 30)
			b1.add_theme_font_override("font", IconLibrary.get_mono_font(true))
			b1.add_theme_font_size_override("font_size", 11)
			_style_compact_btn(b1, Color(0.10, 0.24, 0.38, 0.96), Color(0.15, 0.34, 0.54, 1.0), Color(0.30, 0.58, 0.86, 1.0), 4.0, 2.0)
			var cap_u := utype
			b1.pressed.connect(func(): _train_units_batch(cap_u, 1))
			h.add_child(b1)

			var b5 := Button.new()
			b5.text = "+5"
			b5.tooltip_text = "Заказать 5 ед. (с учётом ресурсов и линий сборки)"
			b5.custom_minimum_size = Vector2(36, 30)
			b5.add_theme_font_override("font", IconLibrary.get_mono_font(true))
			b5.add_theme_font_size_override("font_size", 11)
			_style_compact_btn(b5, Color(0.10, 0.34, 0.22, 0.96), Color(0.14, 0.46, 0.30, 1.0), Color(0.24, 0.78, 0.48, 1.0), 4.0, 2.0)
			b5.pressed.connect(func(): _train_units_batch(cap_u, 5))
			h.add_child(b5)
		else:
			var lock_b := Button.new()
			lock_b.text = ("Зав. %d/%d" % [mil_have, req_mf]) if unl else "Закрыто"
			lock_b.icon = IconLibrary.get_icon("lock")
			lock_b.disabled = true
			lock_b.tooltip_text = ("Требуется минимум %d военных заводов (сейчас: %d)" % [req_mf, mil_have]) if unl else "Требуется исследование в разделе «Наука»"
			lock_b.add_theme_font_size_override("font_size", 10)
			h.add_child(lock_b)

		_mil_list_box.add_child(card)

		for v in custom_vars:
			if str(v.get("base_type", "")) == utype:
				var vrow_card := PanelContainer.new()
				vrow_card.add_theme_stylebox_override("panel", _make_compact_style(Color(0.10, 0.12, 0.18, 0.92), Color(0.42, 0.34, 0.16, 0.85), 6, 7.0, 3.0))
				var vh := HBoxContainer.new()
				vh.add_theme_constant_override("separation", 5)
				vrow_card.add_child(vh)
				var vl := Label.new()
				vl.text = "КБ: %s (атака x%.2f)" % [str(v["name"]), float(v["atk_mult"])]
				vl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
				vl.add_theme_font_size_override("font_size", 10)
				vl.add_theme_color_override("font_color", Color(0.98, 0.86, 0.44))
				vh.add_child(vl)
				var vn := str(v["name"])
				var cap_ut := utype
				var vb1 := Button.new()
				vb1.text = "+1"
				vb1.custom_minimum_size = Vector2(32, 24)
				vb1.add_theme_font_size_override("font_size", 10)
				vb1.pressed.connect(func(): _train_units_batch(cap_ut, 1, vn))
				vh.add_child(vb1)
				var vb5 := Button.new()
				vb5.text = "+5"
				vb5.custom_minimum_size = Vector2(32, 24)
				vb5.add_theme_font_size_override("font_size", 10)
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
			war_b.pressed.connect(func():
				_on_peace_conference_open(GameBridge.player_country_id, cap_cid)
				AudioSynth.play_click()
			)
		else:
			war_b.text = "Война"
			war_b.disabled = is_ally
			_style_btn(war_b, Color(0.42, 0.10, 0.12, 0.94), Color(0.55, 0.14, 0.16, 1.0), Color(0.88, 0.28, 0.28, 1.0))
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
		if k == _ev_filter:
			_style_compact_btn(b, Color(0.14, 0.30, 0.52, 0.98), Color(0.18, 0.38, 0.64, 1.0), Color(0.40, 0.70, 1.0, 1.0), 6.0, 2.0)
			b.add_theme_color_override("font_color", Color(0.96, 0.99, 1.0))
		else:
			_style_compact_btn(b, Color(0.08, 0.11, 0.17, 0.88), Color(0.13, 0.18, 0.27, 1.0), Color(0.20, 0.28, 0.40, 0.82), 6.0, 2.0)
			b.add_theme_color_override("font_color", Color(0.68, 0.76, 0.86))


func _set_event_feed_collapsed(collapsed: bool) -> void:
	_ev_collapsed = collapsed
	if _ev_panel != null:
		_ev_panel.visible = not collapsed
	if _ev_collapsed_btn != null:
		_ev_collapsed_btn.visible = collapsed
	if not collapsed:
		_ev_unread_important = 0
		_rebuild_event_feed()
	_update_collapsed_pill_visual()


func _update_collapsed_pill_visual() -> void:
	if _ev_collapsed_btn == null:
		return
	if _ev_unread_important > 0:
		_ev_collapsed_btn.text = "Сводка штаба [%d новых]" % _ev_unread_important
		_style_compact_btn(_ev_collapsed_btn, Color(0.22, 0.17, 0.06, 0.96), Color(0.32, 0.24, 0.09, 1.0), Color(0.98, 0.78, 0.26, 1.0), 10.0, 5.0)
		_ev_collapsed_btn.add_theme_color_override("font_color", Color(1.0, 0.94, 0.72))
	else:
		_ev_collapsed_btn.text = "Сводка штаба"
		_style_compact_btn(_ev_collapsed_btn, Color(0.06, 0.09, 0.14, 0.94), Color(0.10, 0.15, 0.24, 1.0), Color(0.24, 0.36, 0.54, 0.95), 10.0, 5.0)
		_ev_collapsed_btn.add_theme_color_override("font_color", Color(0.84, 0.90, 0.98))


func _event_matches_filter(ev: Dictionary) -> bool:
	var cat := str(ev.get("category", "info"))
	match _ev_filter:
		"important":
			return bool(ev.get("important", false))
		"wars":
			return cat in ["war", "peace", "capitulation_ready", "capture", "nuke", "nuke_intercepted", "rebellion"]
		"diplomacy":
			return cat in ["diplo_alliance", "diplomacy", "peace", "unification", "colony", "diplo_rejected"]
		_:
			return true


func _event_tag_meta(cat: String) -> Dictionary:
	match cat:
		"war":
			return {"tag": "[ВОЙНА]", "hex": "#FA5C57", "border": Color(0.76, 0.24, 0.22, 0.85)}
		"peace":
			return {"tag": "[МИР]", "hex": "#5CEB94", "border": Color(0.20, 0.62, 0.38, 0.85)}
		"capitulation_ready":
			return {"tag": "[КАПИТУЛЯЦИЯ]", "hex": "#5CEB94", "border": Color(0.24, 0.78, 0.46, 0.92)}
		"capture":
			return {"tag": "[ФРОНТ]", "hex": "#FAC748", "border": Color(0.72, 0.56, 0.18, 0.85)}
		"diplo_alliance", "unification":
			return {"tag": "[СОЮЗ]", "hex": "#6BD1FF", "border": Color(0.22, 0.52, 0.76, 0.85)}
		"colony":
			return {"tag": "[КОЛОНИЯ]", "hex": "#F5A84C", "border": Color(0.70, 0.44, 0.18, 0.85)}
		"diplomacy", "diplo_rejected":
			return {"tag": "[ДИПЛО]", "hex": "#AEC7F0", "border": Color(0.32, 0.44, 0.62, 0.85)}
		"research":
			return {"tag": "[НАУКА]", "hex": "#61E6F5", "border": Color(0.20, 0.62, 0.72, 0.85)}
		"build_complete":
			return {"tag": "[СТРОЙКА]", "hex": "#70EB9E", "border": Color(0.22, 0.62, 0.38, 0.85)}
		"military":
			return {"tag": "[АРМИЯ]", "hex": "#F5CC6B", "border": Color(0.68, 0.52, 0.20, 0.85)}
		"nuke", "nuke_intercepted":
			return {"tag": "[ЯО]", "hex": "#FF573D", "border": Color(0.92, 0.28, 0.20, 0.95)}
		"rebellion":
			return {"tag": "[БУНТ]", "hex": "#FA7A42", "border": Color(0.82, 0.36, 0.18, 0.85)}
		"border_blocked":
			return {"tag": "[ГРАНИЦА]", "hex": "#F5A84C", "border": Color(0.84, 0.52, 0.18, 0.90)}
	return {"tag": "[ИНФО]", "hex": "#A8C2E0", "border": Color(0.24, 0.34, 0.48, 0.80)}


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
	_ev_history.push_front(ev)
	while _ev_history.size() > 64:
		_ev_history.pop_back()
	if _ev_collapsed and bool(ev.get("important", false)):
		_ev_unread_important += 1
		_update_collapsed_pill_visual()
	if not _ev_collapsed:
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


func _rebuild_event_feed() -> void:
	if _ev_list_box == null:
		return
	for ch in _ev_list_box.get_children():
		if ch != _ev_empty_lbl:
			_ev_list_box.remove_child(ch)
			ch.queue_free()

	var shown := 0
	for ev in _ev_history:
		if not _event_matches_filter(ev):
			continue
		if shown >= 28:
			break
		shown += 1

		var cat := str(ev.get("category", "info"))
		var msg := str(ev.get("message", ""))
		var dstr := str(ev.get("date", ""))
		var meta := _event_tag_meta(cat)
		var norm_sb := _make_compact_style(Color(0.072, 0.098, 0.146, 0.92), Color(0.18, 0.26, 0.38, 0.85), 6, 7.0, 4.0)
		var hov_sb := _make_compact_style(Color(0.11, 0.16, 0.25, 0.98), meta["border"], 6, 7.0, 4.0)

		var card := PanelContainer.new()
		card.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		card.mouse_filter = Control.MOUSE_FILTER_STOP
		card.mouse_default_cursor_shape = Control.CURSOR_POINTING_HAND
		card.tooltip_text = "Клик — перейти камерой к месту события"
		card.add_theme_stylebox_override("panel", norm_sb)

		var rtl := RichTextLabel.new()
		rtl.bbcode_enabled = true
		rtl.fit_content = true
		rtl.scroll_active = false
		rtl.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
		rtl.mouse_filter = Control.MOUSE_FILTER_IGNORE
		rtl.add_theme_font_size_override("normal_font_size", 11)
		rtl.add_theme_font_size_override("bold_font_size", 11)
		var safe_msg := msg.replace("[", "[lb]")
		rtl.text = "[color=%s][b]%s[/b][/color] [color=#8EA5C2]%s —[/color] [color=#ECF2FA]%s[/color]" % [
			str(meta["hex"]), str(meta["tag"]), dstr, safe_msg
		]
		card.add_child(rtl)

		var ev_copy: Dictionary = ev
		card.mouse_entered.connect(func(): card.add_theme_stylebox_override("panel", hov_sb))
		card.mouse_exited.connect(func(): card.add_theme_stylebox_override("panel", norm_sb))
		card.gui_input.connect(func(inp: InputEvent):
			if inp is InputEventMouseButton:
				var mb := inp as InputEventMouseButton
				if mb.button_index == MOUSE_BUTTON_LEFT and mb.pressed:
					_on_event_card_clicked(ev_copy)
					card.accept_event()
		)
		_ev_list_box.add_child(card)

	if _ev_empty_lbl != null:
		_ev_empty_lbl.visible = (shown == 0)
		if shown == 0:
			match _ev_filter:
				"important":
					_ev_empty_lbl.text = "Важных событий пока нет. Здесь отображаются события вашей страны, союзников и границ."
				"wars":
					_ev_empty_lbl.text = "Военных событий пока нет."
				"diplomacy":
					_ev_empty_lbl.text = "Дипломатических событий пока нет."
				_:
					_ev_empty_lbl.text = "Журнал событий пуст."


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
		territory_deal_dlg.open_incoming_proposal(deal)


func _build_coop_management_ui() -> void:
	_coop_panel = PanelContainer.new()
	_coop_panel.visible = false
	_coop_panel.set_anchors_and_offsets_preset(Control.PRESET_TOP_RIGHT)
	_coop_panel.offset_left = -360
	_coop_panel.offset_right = -14
	_coop_panel.offset_top = 56
	_coop_panel.offset_bottom = 290
	_coop_panel.add_theme_stylebox_override("panel", _make_compact_style(Color(0.052, 0.072, 0.112, 0.97), Color(0.26, 0.48, 0.78, 1.0), 12, 12.0, 10.0))
	add_child(_coop_panel)

	var cvb := VBoxContainer.new()
	cvb.add_theme_constant_override("separation", 8)
	_coop_panel.add_child(cvb)

	var ch := HBoxContainer.new()
	cvb.add_child(ch)
	var ct := Label.new()
	ct.text = "УЧАСТНИКИ УПРАВЛЕНИЯ СТРАНОЙ"
	ct.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	ct.add_theme_font_override("font", IconLibrary.get_mono_font(true))
	ct.add_theme_font_size_override("font_size", 11)
	ct.add_theme_color_override("font_color", Color(0.46, 0.84, 1.0))
	ch.add_child(ct)
	var cclose := Button.new()
	cclose.icon = IconLibrary.get_icon("close")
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
	_inmatch_coop_modal.offset_top = -95
	_inmatch_coop_modal.offset_bottom = 95
	_inmatch_coop_modal.add_theme_stylebox_override("panel", _make_compact_style(Color(0.052, 0.076, 0.122, 0.98), Color(0.30, 0.62, 0.96, 1.0), 14, 16.0, 14.0))
	add_child(_inmatch_coop_modal)

	var mvb := VBoxContainer.new()
	mvb.add_theme_constant_override("separation", 10)
	_inmatch_coop_modal.add_child(mvb)
	var mh := Label.new()
	mh.text = "ЗАПРОС НА СОВМЕСТНУЮ ИГРУ"
	mh.add_theme_font_override("font", IconLibrary.get_mono_font(true))
	mh.add_theme_font_size_override("font_size", 13)
	mh.add_theme_color_override("font_color", Color(0.46, 0.84, 1.0))
	mvb.add_child(mh)
	_inmatch_coop_msg = Label.new()
	_inmatch_coop_msg.autowrap_mode = TextServer.AUTOWRAP_WORD
	_inmatch_coop_msg.add_theme_font_size_override("font_size", 13)
	mvb.add_child(_inmatch_coop_msg)
	var mrow := HBoxContainer.new()
	mrow.add_theme_constant_override("separation", 10)
	mvb.add_child(mrow)
	var mdec := Button.new()
	mdec.text = "Отклонить"
	mdec.icon = IconLibrary.get_icon("close")
	mdec.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	mdec.custom_minimum_size = Vector2(0, 38)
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
	macc.text = "Принять"
	macc.icon = IconLibrary.get_icon("check")
	macc.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	macc.custom_minimum_size = Vector2(0, 38)
	_style_btn(macc, Color(0.08, 0.36, 0.22, 0.98), Color(0.11, 0.48, 0.30, 1.0), Color(0.24, 0.82, 0.52, 1.0))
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
		el.add_theme_font_size_override("font_size", 11)
		_coop_members_box.add_child(el)
		return
	for p in plist:
		var pid := int(p.get("id", 0))
		var role_ru := "Лидер" if str(p.get("role", "")) == "leader" else "Соправитель"
		var row := HBoxContainer.new()
		row.add_theme_constant_override("separation", 6)
		var lbl := Label.new()
		lbl.text = "%s (%s)" % [str(p.get("name", "Игрок")), role_ru]
		lbl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		lbl.add_theme_font_size_override("font_size", 12)
		row.add_child(lbl)
		if am_leader and pid != GameBridge.my_peer_id:
			var rev_b := Button.new()
			rev_b.text = "Отозвать доступ"
			rev_b.icon = IconLibrary.get_icon("close")
			rev_b.custom_minimum_size = Vector2(126, 28)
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
	var vp_w: float = get_viewport_rect().size.x
	if vp_w <= 10.0:
		return
	var tier := 0 if vp_w >= 1640.0 else (1 if vp_w >= 1360.0 else 2)
	_layout_tier = tier

	# Strict full-viewport anchoring (0.0 .. 1.0, zero overflow)
	_top_bar.anchor_left = 0.0
	_top_bar.anchor_right = 1.0
	_top_bar.offset_left = 0.0
	_top_bar.offset_right = 0.0
	_bot_bar.anchor_left = 0.0
	_bot_bar.anchor_right = 1.0
	_bot_bar.offset_left = 0.0
	_bot_bar.offset_right = 0.0

	var top_sep := 8 if tier == 0 else (5 if tier == 1 else 4)
	var top_pad_x := 8.0 if tier == 0 else (6.0 if tier == 1 else 5.0)
	_top_hbox.add_theme_constant_override("separation", top_sep)
	_top_bar.add_theme_stylebox_override("panel", _make_compact_style(Color(0.052, 0.070, 0.106, 0.94), Color(0.18, 0.25, 0.36, 0.95), 0, top_pad_x, 5.0))

	if _flag_btn != null:
		_flag_btn.custom_minimum_size = Vector2(40, 26) if tier == 0 else (Vector2(34, 24) if tier == 1 else Vector2(30, 22))
	if _country_name_lbl != null:
		_country_name_lbl.add_theme_font_size_override("font_size", 13 if tier == 0 else (12 if tier == 1 else 11))
		if tier == 0:
			_country_name_lbl.clip_text = false
			_country_name_lbl.custom_minimum_size = Vector2(0, 0)
		elif tier == 1:
			_country_name_lbl.clip_text = true
			_country_name_lbl.custom_minimum_size = Vector2(126, 0)
		else:
			_country_name_lbl.clip_text = true
			_country_name_lbl.custom_minimum_size = Vector2(92, 0)

	var m_sep := 4 if tier == 0 else 3
	for mhb in _metric_boxes:
		mhb.add_theme_constant_override("separation", m_sep)
	for mp in _metric_prefixes:
		var lbl: Label = mp["lbl"]
		if tier == 0:
			lbl.visible = true
			lbl.text = str(mp["wide"])
			lbl.add_theme_font_size_override("font_size", 11)
		elif tier == 1:
			lbl.visible = true
			lbl.text = str(mp["med"])
			lbl.add_theme_font_size_override("font_size", 10)
		else:
			lbl.visible = false
	var val_fs := 13 if tier == 0 else (12 if tier == 1 else 11)
	for vl in _metric_vals:
		vl.add_theme_font_size_override("font_size", val_fs)

	if _income_lbl != null:
		_income_lbl.visible = (vp_w >= 1460.0)
		_income_lbl.add_theme_font_size_override("font_size", 11 if tier == 0 else 10)
	if _date_lbl != null:
		_date_lbl.add_theme_font_size_override("font_size", 13 if tier == 0 else (12 if tier == 1 else 11))

	var btn_px := 7.0 if tier == 0 else (5.0 if tier == 1 else 4.0)
	var spd_w := 28.0 if tier == 0 else (25.0 if tier == 1 else 23.0)
	var spd_fs := 11 if tier <= 1 else 10
	for sb in _speed_btns:
		sb.custom_minimum_size = Vector2(spd_w, 26)
		sb.add_theme_font_size_override("font_size", spd_fs)
		_style_compact_btn(sb, Color(0.088, 0.118, 0.176, 0.94), Color(0.14, 0.20, 0.30, 1.0), Color(0.22, 0.30, 0.44, 0.92), 4.0 if tier == 0 else 2.0, 2.0)

	if _coop_btn != null:
		_coop_btn.add_theme_font_size_override("font_size", 11 if tier <= 1 else 10)
		_style_compact_btn(_coop_btn, Color(0.085, 0.140, 0.220, 0.94), Color(0.13, 0.22, 0.34, 1.0), Color(0.24, 0.44, 0.72, 0.95), btn_px, 2.0)
	if _qsave_btn != null:
		_qsave_btn.custom_minimum_size = Vector2(28 if tier <= 1 else 26, 26)
		_style_compact_btn(_qsave_btn, Color(0.088, 0.118, 0.176, 0.94), Color(0.14, 0.20, 0.30, 1.0), Color(0.22, 0.30, 0.44, 0.92), 4.0, 2.0)
	if _menu_btn != null:
		_menu_btn.add_theme_font_size_override("font_size", 12 if tier == 0 else 11)
		_style_compact_btn(_menu_btn, Color(0.10, 0.13, 0.19, 0.94), Color(0.16, 0.22, 0.32, 1.0), Color(0.26, 0.36, 0.50, 0.92), btn_px, 2.0)

	# Bottom bar adaptive buttons (all 12 tools fit cleanly even on 1280x720 and 1536x864 @125% DPI)
	var bot_sep := 6 if tier == 0 else (4 if tier == 1 else 3)
	var bot_px := 8.0 if tier == 0 else (6.0 if tier == 1 else 5.0)
	var bot_fs := 12 if tier == 0 else (11 if tier == 1 else 10)
	var use_short_bot := (vp_w < 1600.0)
	_bot_hbox.add_theme_constant_override("separation", bot_sep)
	_bot_bar.add_theme_stylebox_override("panel", _make_compact_style(Color(0.052, 0.070, 0.106, 0.94), Color(0.18, 0.25, 0.36, 0.95), 0, top_pad_x, 5.0))
	for td in _bot_tool_btns:
		var b: Button = td["btn"]
		b.text = str(td["short"]) if use_short_bot else str(td["wide"])
		b.add_theme_font_size_override("font_size", bot_fs)
		_style_compact_btn(b, Color(0.086, 0.116, 0.172, 0.94), Color(0.14, 0.20, 0.30, 1.0), Color(0.22, 0.30, 0.44, 0.92), bot_px, 3.0)

	# Hover pill & HQ Event Feed strictly inset from edges
	if _hover_pill != null:
		var pill_w := clampf(vp_w * 0.42, 340.0, 560.0)
		_hover_pill.offset_left = 10.0
		_hover_pill.offset_right = 10.0 + pill_w
		_hover_pill.offset_bottom = -52.0
		_hover_pill.offset_top = -80.0
	if _ev_collapsed_btn != null:
		_ev_collapsed_btn.offset_right = -16.0
		_ev_collapsed_btn.offset_left = -212.0
		_ev_collapsed_btn.offset_bottom = -52.0
		_ev_collapsed_btn.offset_top = -86.0
	if _ev_panel != null:
		var ev_w := 464.0 if vp_w >= 1400.0 else 390.0
		_ev_panel.offset_right = -16.0
		_ev_panel.offset_left = -16.0 - ev_w
		_ev_panel.offset_bottom = -52.0
		_ev_panel.offset_top = -256.0

	if visible and GameBridge.is_multiplayer:
		var mcnt := maxi(1, GameBridge.get_country_players(GameBridge.player_country_id).size())
		if _coop_btn != null:
			_coop_btn.text = ("(%d)" % mcnt) if tier >= 2 else (("Кооп (%d)" % mcnt) if tier == 1 else ("Страна (%d)" % mcnt))
