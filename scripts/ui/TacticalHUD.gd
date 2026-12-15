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

# Top bar widgets (clear labeled blocks + tooltips)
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
var _speed_btns: Array[Button] = []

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

# Tech tab controls
var _tech_active_lbl: Label
var _tech_progress: ProgressBar
var _tech_branch_opt: OptionButton
var _tech_list_box: VBoxContainer
var _tech_dirty_sig: String = ""

# Army & Selective Mobilization tab controls
var _mob_civ_lbl: Label
var _mob_res_lbl: Label
var _mob_army_lbl: Label
var _mob_pending_lbl: Label
var _mob_slider: HSlider
var _mob_pct_lbl: Label
var _mob_spin: SpinBox
var _mob_preview_lbl: Label
var _mob_sync_guard: bool = false
var _last_total_pop: int = 1000000

var _mil_spawn_opt: OptionButton
var _mil_domain_opt: OptionButton
var _mil_list_box: VBoxContainer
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

# Bottom bar & fixed 5-slot event ticker
var _hover_lbl: Label
var _tool_lbl: Label
var _ticker_labels: Array[Label] = []
var _ticker_messages: Array[Dictionary] = []
var _last_flag_sig: String = ""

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
	GameBridge.state_updated.connect(refresh_hud)
	GameBridge.notification_received.connect(_push_ticker_event)


func bind_controllers(ctrl: WorldMapController, pdlg: CountryPassportDialog, adlg: CountryActionDialog = null) -> void:
	map_ctrl = ctrl
	passport_dlg = pdlg
	country_action_dlg = adlg
	if country_action_dlg != null:
		country_action_dlg.map_ctrl = map_ctrl
		country_action_dlg.passport_dlg = passport_dlg
		if not country_action_dlg.action_completed.is_connected(_on_diplo_action_completed):
			country_action_dlg.action_completed.connect(_on_diplo_action_completed)
	if not map_ctrl.country_selected.is_connected(_on_map_country_selected):
		map_ctrl.country_selected.connect(_on_map_country_selected)
	if not map_ctrl.cell_hovered.is_connected(_on_map_cell_hovered):
		map_ctrl.cell_hovered.connect(_on_map_cell_hovered)
	if not map_ctrl.tool_changed.is_connected(_on_tool_changed):
		map_ctrl.tool_changed.connect(_on_tool_changed)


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


func _make_top_metric(parent: Control, icon_name: String, label_prefix: String, val_col: Color) -> Array:
	var hb := HBoxContainer.new()
	hb.add_theme_constant_override("separation", 5)
	parent.add_child(hb)

	var ic := TextureRect.new()
	ic.texture = IconLibrary.get_icon(icon_name)
	ic.custom_minimum_size = Vector2(16, 16)
	ic.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
	ic.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
	hb.add_child(ic)

	if label_prefix != "":
		var pl := Label.new()
		pl.text = label_prefix
		pl.add_theme_font_size_override("font_size", 11)
		pl.add_theme_color_override("font_color", Color(0.58, 0.68, 0.80))
		hb.add_child(pl)

	var vl := Label.new()
	vl.add_theme_font_override("font", IconLibrary.get_mono_font(true))
	vl.add_theme_font_size_override("font_size", 13)
	vl.add_theme_color_override("font_color", val_col)
	hb.add_child(vl)
	return [hb, vl]


func _build_ui() -> void:
	# ==================== FLOATING GLASS TOP RESOURCE BAR ====================
	var top_bar := PanelContainer.new()
	top_bar.set_anchors_and_offsets_preset(Control.PRESET_TOP_WIDE)
	top_bar.offset_left = 10
	top_bar.offset_top = 8
	top_bar.offset_right = -10
	top_bar.offset_bottom = 54
	add_child(top_bar)

	var tb := HBoxContainer.new()
	tb.add_theme_constant_override("separation", 12)
	top_bar.add_child(tb)

	_flag_btn = TextureButton.new()
	_flag_btn.custom_minimum_size = Vector2(46, 30)
	_flag_btn.ignore_texture_size = true
	_flag_btn.stretch_mode = TextureButton.STRETCH_KEEP_ASPECT_CENTERED
	_flag_btn.texture_filter = CanvasItem.TEXTURE_FILTER_NEAREST
	_flag_btn.tooltip_text = "Открыть Паспорт государства"
	_flag_btn.pressed.connect(func():
		if passport_dlg: passport_dlg.open_for_country(GameBridge.player_country_id, true)
	)
	tb.add_child(_flag_btn)

	_country_name_lbl = Label.new()
	_country_name_lbl.add_theme_font_size_override("font_size", 14)
	_country_name_lbl.add_theme_color_override("font_color", Color(0.98, 0.96, 0.88))
	tb.add_child(_country_name_lbl)

	tb.add_child(VSeparator.new())

	# 1. Казна (+доход/д)
	var m_tr := _make_top_metric(tb, "coins", "Казна:", Color(0.98, 0.84, 0.30))
	_treasury_box = m_tr[0]
	_treasury_lbl = m_tr[1]
	_income_lbl = Label.new()
	_income_lbl.add_theme_font_override("font", IconLibrary.get_mono_font(false))
	_income_lbl.add_theme_font_size_override("font_size", 11)
	_treasury_box.add_child(_income_lbl)

	# 2. Население (точное)
	var m_pop := _make_top_metric(tb, "users", "Нас.:", Color(0.38, 0.92, 0.58))
	_pop_box = m_pop[0]
	_pop_lbl = m_pop[1]

	# 3. Рекруты
	var m_mp := _make_top_metric(tb, "military", "Рекруты:", Color(0.54, 0.82, 1.0))
	_mp_box = m_mp[0]
	_mp_lbl = m_mp[1]

	# 4. Стабильность
	var m_st := _make_top_metric(tb, "stability", "Стаб.:", Color(0.42, 0.90, 0.84))
	_stab_box = m_st[0]
	_stab_lbl = m_st[1]

	# 5. Политическая власть
	var m_pp := _make_top_metric(tb, "crown", "Власть:", Color(0.96, 0.78, 0.36))
	_pp_box = m_pp[0]
	_pp_lbl = m_pp[1]

	# 6. Дивизии / Техника
	var m_ar := _make_top_metric(tb, "shield", "Армия:", Color(0.82, 0.88, 0.96))
	_army_box = m_ar[0]
	_army_lbl = m_ar[1]

	# 7. Активные войны
	var m_wr := _make_top_metric(tb, "lasso", "Войны:", Color(0.96, 0.44, 0.40))
	_wars_box = m_wr[0]
	_wars_lbl = m_wr[1]

	var spacer := Control.new()
	spacer.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	tb.add_child(spacer)

	var m_pg := _make_top_metric(tb, "network", "", Color(0.48, 0.86, 1.0))
	_ping_box = m_pg[0]
	_ping_lbl = m_pg[1]
	_ping_box.visible = false

	_date_lbl = Label.new()
	_date_lbl.add_theme_font_override("font", IconLibrary.get_mono_font(true))
	_date_lbl.add_theme_font_size_override("font_size", 13)
	_date_lbl.add_theme_color_override("font_color", Color(0.96, 0.95, 0.86))
	tb.add_child(_date_lbl)

	var spd_box := HBoxContainer.new()
	spd_box.add_theme_constant_override("separation", 3)
	tb.add_child(spd_box)
	var speed_labels := ["", "1x", "2x", "3x", "4x", "5x"]
	for i in range(speed_labels.size()):
		var sb := Button.new()
		if i == 0:
			sb.icon = IconLibrary.get_icon("pause")
			sb.tooltip_text = "Пауза (Пробел)"
		else:
			sb.text = speed_labels[i]
		sb.custom_minimum_size = Vector2(30, 28)
		var spd_idx := i
		sb.pressed.connect(func():
			GameBridge.game_speed = spd_idx
			_update_speed_buttons()
			AudioSynth.play_click()
		)
		spd_box.add_child(sb)
		_speed_btns.append(sb)
	_update_speed_buttons()

	var qsave_btn := Button.new()
	qsave_btn.icon = IconLibrary.get_icon("save")
	qsave_btn.tooltip_text = "Быстрое сохранение партии"
	qsave_btn.pressed.connect(func(): _save_game("quicksave"))
	tb.add_child(qsave_btn)

	var menu_btn := Button.new()
	menu_btn.text = "Меню"
	menu_btn.icon = IconLibrary.get_icon("menu")
	menu_btn.pressed.connect(func(): return_to_menu_requested.emit())
	tb.add_child(menu_btn)

	# ==================== LEFT COMPACT ICON RAIL + TWEEN SLIDE DRAWER ====================
	var rail := PanelContainer.new()
	rail.set_anchors_and_offsets_preset(Control.PRESET_LEFT_WIDE)
	rail.offset_left = 10
	rail.offset_top = 64
	rail.offset_right = 62
	rail.offset_bottom = -64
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

	_drawer_panel = PanelContainer.new()
	_drawer_panel.set_anchors_and_offsets_preset(Control.PRESET_LEFT_WIDE)
	_drawer_panel.offset_left = -_drawer_width - 20.0
	_drawer_panel.offset_right = -20.0
	_drawer_panel.offset_top = 64
	_drawer_panel.offset_bottom = -64
	_drawer_panel.custom_minimum_size = Vector2(_drawer_width, 500.0)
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

	# ==================== FLOATING GLASS BOTTOM TACTICAL BAR ====================
	var bot_bar := PanelContainer.new()
	bot_bar.set_anchors_and_offsets_preset(Control.PRESET_BOTTOM_WIDE)
	bot_bar.offset_left = 10
	bot_bar.offset_right = -10
	bot_bar.offset_top = -54
	bot_bar.offset_bottom = -8
	add_child(bot_bar)

	var bb := HBoxContainer.new()
	bb.add_theme_constant_override("separation", 6)
	bot_bar.add_child(bb)

	var tools := [
		["Выбор", "select", "cursor", Color(0.88, 0.92, 0.98)],
		["Лассо (захват)", "lasso_poly", "lasso", Color(0.98, 0.42, 0.38)],
		["Стрела удара", "lasso_arrow", "arrow", Color(0.98, 0.76, 0.26)],
		["Сброс лассо", "clear_lasso", "close", Color(0.72, 0.78, 0.86)],
		["Такт. ЯО", "nuke_tac", "nuke", Color(0.98, 0.84, 0.24)],
		["Страт. МБР", "nuke_strat", "nuke", Color(0.98, 0.32, 0.30)],
	]
	for tdef in tools:
		var b := Button.new()
		b.text = tdef[0]
		b.icon = IconLibrary.get_icon(tdef[2])
		b.add_theme_color_override("font_color", tdef[3])
		var tcode: String = tdef[1]
		b.pressed.connect(func():
			if tcode == "clear_lasso":
				if GameBridge.sim: GameBridge.sim.call("cmd_clear_lasso_orders", GameBridge.player_country_id)
				if map_ctrl: map_ctrl.set_tool_mode("select")
			elif map_ctrl:
				map_ctrl.set_tool_mode(tcode)
			AudioSynth.play_click()
		)
		bb.add_child(b)

	bb.add_child(VSeparator.new())

	var views := ["Политика", "Дипломатия", "Рельеф", "Бункеры"]
	for i in range(views.size()):
		var vb := Button.new()
		vb.text = views[i]
		if i == 0:
			vb.icon = IconLibrary.get_icon("layers")
		var vm := i
		vb.pressed.connect(func():
			if map_ctrl: map_ctrl.set_map_view_mode(vm)
			AudioSynth.play_click()
		)
		bb.add_child(vb)

	_tool_lbl = Label.new()
	_tool_lbl.text = "Режим: Выбор"
	_tool_lbl.add_theme_color_override("font_color", Color(0.95, 0.84, 0.36))
	bb.add_child(_tool_lbl)

	var bsp := Control.new()
	bsp.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	bb.add_child(bsp)

	_hover_lbl = Label.new()
	_hover_lbl.text = "ЛКМ по стране — дипломатия"
	_hover_lbl.add_theme_font_override("font", IconLibrary.get_mono_font(false))
	_hover_lbl.add_theme_font_size_override("font_size", 11)
	_hover_lbl.add_theme_color_override("font_color", Color(0.76, 0.86, 0.96))
	bb.add_child(_hover_lbl)

	# ==================== FIXED 5-SLOT ZERO-LEAK EVENT TICKER ====================
	var ev_panel := PanelContainer.new()
	ev_panel.set_anchors_and_offsets_preset(Control.PRESET_BOTTOM_RIGHT)
	ev_panel.offset_left = -396
	ev_panel.offset_top = -196
	ev_panel.offset_right = -10
	ev_panel.offset_bottom = -62
	ev_panel.mouse_filter = Control.MOUSE_FILTER_IGNORE
	add_child(ev_panel)

	var ev_vb := VBoxContainer.new()
	ev_vb.mouse_filter = Control.MOUSE_FILTER_IGNORE
	ev_vb.add_theme_constant_override("separation", 3)
	ev_panel.add_child(ev_vb)

	var ev_hdr := Label.new()
	ev_hdr.text = "СВОДКА ШТАБА"
	ev_hdr.add_theme_font_size_override("font_size", 11)
	ev_hdr.add_theme_color_override("font_color", Color(0.50, 0.76, 0.98))
	ev_vb.add_child(ev_hdr)

	for _s in range(5):
		var tl := Label.new()
		tl.text = ""
		tl.autowrap_mode = TextServer.AUTOWRAP_WORD
		tl.add_theme_font_size_override("font_size", 11)
		tl.mouse_filter = Control.MOUSE_FILTER_IGNORE
		tl.visible = false
		ev_vb.add_child(tl)
		_ticker_labels.append(tl)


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
		if _mil_spawn_opt != null and i >= 0 and i < _mil_spawn_opt.item_count:
			_mil_spawn_opt.selected = i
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
		["ПВО / ПРО (190 | 7 дн.)", "aa_battery", "radar", "Цена: 190 казны, 25 стали | Стройка: 7 дн.\nПерехватывает авиацию и ядерные ракеты"],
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

	_tech_active_lbl = Label.new()
	_tech_active_lbl.text = "Нет активного исследования"
	_tech_active_lbl.add_theme_color_override("font_color", Color(0.45, 0.85, 1.0))
	vb.add_child(_tech_active_lbl)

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


func _make_mob_stat_box(parent: Control, caption: String, col: Color) -> Label:
	var pc := PanelContainer.new()
	pc.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	pc.add_theme_stylebox_override("panel", _make_card_style(Color(0.068, 0.092, 0.138, 0.94), Color(0.18, 0.25, 0.36, 1.0), 8))
	parent.add_child(pc)
	var vb := VBoxContainer.new()
	vb.add_theme_constant_override("separation", 2)
	pc.add_child(vb)
	var cl := Label.new()
	cl.text = caption
	cl.add_theme_font_size_override("font_size", 10)
	cl.add_theme_color_override("font_color", Color(0.58, 0.68, 0.82))
	cl.autowrap_mode = TextServer.AUTOWRAP_WORD
	vb.add_child(cl)
	var vl := Label.new()
	vl.add_theme_font_override("font", IconLibrary.get_mono_font(true))
	vl.add_theme_font_size_override("font_size", 12)
	vl.add_theme_color_override("font_color", col)
	vb.add_child(vl)
	return vl


func _build_military_mobilization_tab() -> void:
	var scroll := ScrollContainer.new()
	scroll.name = "Армия"
	scroll.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	scroll.size_flags_vertical = Control.SIZE_EXPAND_FILL
	scroll.custom_minimum_size = Vector2(410, 420)
	scroll.horizontal_scroll_mode = ScrollContainer.SCROLL_MODE_DISABLED
	_drawer_tabs.add_child(scroll)

	var vb := VBoxContainer.new()
	vb.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	vb.add_theme_constant_override("separation", 8)
	scroll.add_child(vb)

	# ==================== SELECTIVE POPULATION MOBILIZATION ====================
	var mob_card := PanelContainer.new()
	mob_card.add_theme_stylebox_override("panel", _make_card_style(Color(0.062, 0.086, 0.130, 0.95), Color(0.22, 0.32, 0.48, 1.0), 10))
	vb.add_child(mob_card)
	var mvb := VBoxContainer.new()
	mvb.add_theme_constant_override("separation", 7)
	mob_card.add_child(mvb)

	var mh := Label.new()
	mh.text = "ВЫБОРОЧНАЯ МОБИЛИЗАЦИЯ НАСЕЛЕНИЯ"
	mh.add_theme_font_override("font", IconLibrary.get_mono_font(true))
	mh.add_theme_font_size_override("font_size", 12)
	mh.add_theme_color_override("font_color", Color(0.98, 0.82, 0.34))
	mvb.add_child(mh)

	var stats_row := HBoxContainer.new()
	stats_row.add_theme_constant_override("separation", 6)
	mvb.add_child(stats_row)
	_mob_civ_lbl = _make_mob_stat_box(stats_row, "Гражданское население", Color(0.42, 0.92, 0.60))
	_mob_res_lbl = _make_mob_stat_box(stats_row, "Мобилизовано в резерв", Color(0.50, 0.82, 1.0))
	_mob_army_lbl = _make_mob_stat_box(stats_row, "Действующая армия", Color(0.98, 0.72, 0.36))

	_mob_pending_lbl = Label.new()
	_mob_pending_lbl.add_theme_font_size_override("font_size", 11)
	_mob_pending_lbl.add_theme_color_override("font_color", Color(0.55, 0.84, 1.0))
	_mob_pending_lbl.visible = false
	mvb.add_child(_mob_pending_lbl)

	# Slider 0%..25%
	var sl_row := HBoxContainer.new()
	sl_row.add_theme_constant_override("separation", 8)
	mvb.add_child(sl_row)
	var sl_cap := Label.new()
	sl_cap.text = "Доля населения:"
	sl_cap.add_theme_font_size_override("font_size", 11)
	sl_row.add_child(sl_cap)
	_mob_slider = HSlider.new()
	_mob_slider.min_value = 0.0
	_mob_slider.max_value = 25.0
	_mob_slider.step = 0.1
	_mob_slider.value = 1.0
	_mob_slider.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_mob_slider.value_changed.connect(_on_mob_slider_changed)
	sl_row.add_child(_mob_slider)
	_mob_pct_lbl = Label.new()
	_mob_pct_lbl.text = "1.0%"
	_mob_pct_lbl.custom_minimum_size = Vector2(46, 0)
	_mob_pct_lbl.add_theme_font_override("font", IconLibrary.get_mono_font(true))
	_mob_pct_lbl.add_theme_font_size_override("font_size", 12)
	sl_row.add_child(_mob_pct_lbl)

	# Exact integer input
	var num_row := HBoxContainer.new()
	num_row.add_theme_constant_override("separation", 8)
	mvb.add_child(num_row)
	var nl := Label.new()
	nl.text = "Точное число (чел.):"
	nl.add_theme_font_size_override("font_size", 11)
	num_row.add_child(nl)
	_mob_spin = SpinBox.new()
	_mob_spin.min_value = 0
	_mob_spin.max_value = 500000000
	_mob_spin.step = 10000
	_mob_spin.value = 150000
	_mob_spin.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_mob_spin.value_changed.connect(_on_mob_spin_changed)
	num_row.add_child(_mob_spin)

	# 4 Quick Presets (1%, 3%, 7%, 15%)
	var preset_grid := GridContainer.new()
	preset_grid.columns = 2
	preset_grid.add_theme_constant_override("h_separation", 5)
	preset_grid.add_theme_constant_override("v_separation", 5)
	mvb.add_child(preset_grid)
	var presets := [
		["1% Добровольцы", 1.0],
		["3% Частичная", 3.0],
		["7% Расширенная", 7.0],
		["15% Всеобщая", 15.0],
	]
	for pdef in presets:
		var pb := Button.new()
		pb.text = str(pdef[0])
		pb.add_theme_font_size_override("font_size", 11)
		pb.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		var pct: float = float(pdef[1])
		pb.pressed.connect(func():
			_mob_slider.value = pct
			AudioSynth.play_click()
		)
		preset_grid.add_child(pb)

	_mob_preview_lbl = Label.new()
	_mob_preview_lbl.autowrap_mode = TextServer.AUTOWRAP_WORD
	_mob_preview_lbl.add_theme_font_override("font", IconLibrary.get_mono_font(false))
	_mob_preview_lbl.add_theme_font_size_override("font_size", 11)
	_mob_preview_lbl.add_theme_color_override("font_color", Color(0.84, 0.90, 0.98))
	mvb.add_child(_mob_preview_lbl)

	var mob_btns := HBoxContainer.new()
	mob_btns.add_theme_constant_override("separation", 6)
	mvb.add_child(mob_btns)

	var btn_mob := Button.new()
	btn_mob.text = "Мобилизовать выбранное число"
	btn_mob.icon = IconLibrary.get_icon("military")
	btn_mob.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	btn_mob.add_theme_font_size_override("font_size", 11)
	_style_btn(btn_mob, Color(0.10, 0.34, 0.22, 0.96), Color(0.14, 0.45, 0.28, 1.0), Color(0.24, 0.78, 0.48, 1.0))
	btn_mob.pressed.connect(func():
		var cnt := int(_mob_spin.value)
		if cnt > 0:
			GameBridge.submit_command({"action": "mobilize", "count": cnt})
			AudioSynth.play_confirm()
	)
	mob_btns.add_child(btn_mob)

	var btn_demob := Button.new()
	btn_demob.text = "Демобилизовать"
	btn_demob.tooltip_text = "Демобилизовать выбранное число из резерва обратно в гражданскую экономику"
	btn_demob.icon = IconLibrary.get_icon("back")
	btn_demob.add_theme_font_size_override("font_size", 11)
	btn_demob.pressed.connect(func():
		var cnt := int(_mob_spin.value)
		if cnt > 0:
			GameBridge.submit_command({"action": "demobilize", "count": cnt})
			AudioSynth.play_click()
	)
	mob_btns.add_child(btn_demob)

	vb.add_child(HSeparator.new())

	# ==================== UNIT TRAINING & KБ ====================
	var uh := Label.new()
	uh.text = "Формирование дивизий и техники"
	uh.add_theme_color_override("font_color", Color(0.48, 0.82, 1.0))
	vb.add_child(uh)

	var uhint := Label.new()
	uhint.text = "ЛКМ (или рамка) — выделить дивизии  |  ПКМ — переместить  |  Лассо — план наступления"
	uhint.autowrap_mode = TextServer.AUTOWRAP_WORD
	uhint.add_theme_font_size_override("font_size", 10)
	uhint.add_theme_color_override("font_color", Color(0.62, 0.74, 0.88))
	vb.add_child(uhint)

	var sp_row := HBoxContainer.new()
	sp_row.add_theme_constant_override("separation", 6)
	vb.add_child(sp_row)
	var sp_lbl := Label.new()
	sp_lbl.text = "Точка спавна:"
	sp_lbl.add_theme_font_size_override("font_size", 11)
	sp_row.add_child(sp_lbl)
	_mil_spawn_opt = OptionButton.new()
	_mil_spawn_opt.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_mil_spawn_opt.item_selected.connect(func(i):
		if _eco_region_opt != null and i >= 0 and i < _eco_region_opt.item_count:
			_eco_region_opt.selected = i
	)
	sp_row.add_child(_mil_spawn_opt)

	_mil_domain_opt = OptionButton.new()
	for lbl in ["Все рода войск", "Сухопутные войска", "Авиация, вертолёты и БПЛА", "Военно-морской флот"]:
		_mil_domain_opt.add_item(lbl)
	_mil_domain_opt.item_selected.connect(func(_i):
		_mil_dirty_sig = ""
		_refresh_military_tab()
	)
	vb.add_child(_mil_domain_opt)

	_mil_list_box = VBoxContainer.new()
	_mil_list_box.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_mil_list_box.add_theme_constant_override("separation", 5)
	vb.add_child(_mil_list_box)

	vb.add_child(HSeparator.new())
	var vh := Label.new()
	vh.text = "КБ: разработка новой модели техники (300 казны)"
	vh.add_theme_color_override("font_color", Color(0.95, 0.80, 0.35))
	vb.add_child(vh)

	_var_base_opt = OptionButton.new()
	for bt in VARIANT_BASES:
		_var_base_opt.add_item(IconLibrary.unit_base_to_ru(bt))
	vb.add_child(_var_base_opt)

	var vrow := HBoxContainer.new()
	vrow.add_theme_constant_override("separation", 6)
	vb.add_child(vrow)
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
	_mob_preview_lbl.text = (
		"Прогноз призыва: +%s чел.  |  Срок: %d дн.\n" +
		"Итого в армии/резерве: %.1f%%  |  Заводы: -%.1f%%  |  Стаб.: %+.1f%%"
	) % [IconLibrary.format_int(actual), days, ratio, fpen, sdelta]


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
		var idx := _eco_region_ids.find(rid)
		if idx >= 0:
			_eco_region_opt.selected = idx
			if _mil_spawn_opt != null and idx < _mil_spawn_opt.item_count:
				_mil_spawn_opt.selected = idx
			_refresh_region_stats()
	else:
		# Open clear Country Diplomacy & War Window directly on left click!
		if country_action_dlg != null:
			country_action_dlg.open_for_country(cid, false)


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
		"nuke_tac": _tool_lbl.text = "Тактический ядерный удар: укажите цель"
		"nuke_strat": _tool_lbl.text = "Стратегическая МБР: укажите цель"


func _get_selected_eco_region_id() -> int:
	if _eco_region_opt != null and _eco_region_opt.selected >= 0 and _eco_region_opt.selected < _eco_region_ids.size():
		return _eco_region_ids[_eco_region_opt.selected]
	return _eco_region_ids[0] if _eco_region_ids.size() > 0 else -1


func _get_selected_spawn_region_id() -> int:
	if _mil_spawn_opt != null and _mil_spawn_opt.selected >= 0 and _mil_spawn_opt.selected < _eco_region_ids.size():
		return _eco_region_ids[_mil_spawn_opt.selected]
	return _get_selected_eco_region_id()


func _sync_country_regions(force: bool = false) -> void:
	if GameBridge.sim == null:
		return
	var regs: Array = GameBridge.sim.call("get_country_regions", GameBridge.player_country_id)
	if not force and regs.size() == _eco_region_ids.size() and _eco_region_ids.size() > 0:
		return
	regs.sort_custom(func(a: Dictionary, b: Dictionary) -> bool:
		var ca := 1 if bool(a.get("is_capital", false)) else 0
		var cb := 1 if bool(b.get("is_capital", false)) else 0
		if ca != cb:
			return ca > cb
		return int(a.get("population", 0)) > int(b.get("population", 0))
	)
	var prev := _get_selected_eco_region_id()
	_eco_region_opt.clear()
	if _mil_spawn_opt != null:
		_mil_spawn_opt.clear()
	_eco_region_ids.clear()
	var pick := 0
	for i in range(regs.size()):
		var r: Dictionary = regs[i]
		var rid := int(r["id"])
		var label_txt := "%s (г. %s)%s" % [
			str(r["name"]), str(r["city"]),
			" [Столица]" if bool(r.get("is_capital", false)) else ""
		]
		_eco_region_ids.append(rid)
		_eco_region_opt.add_item(label_txt)
		if _mil_spawn_opt != null:
			_mil_spawn_opt.add_item(label_txt)
		if rid == prev:
			pick = i
	if _eco_region_ids.size() > 0:
		_eco_region_opt.selected = pick
		if _mil_spawn_opt != null:
			_mil_spawn_opt.selected = pick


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

	_country_name_lbl.text = str(c.get("name", ""))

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

	# 6. Дивизии / Техника
	var ucnt := int(c.get("unit_count", 0))
	var nt := int(c.get("nukes_tactical", 0))
	var ns := int(c.get("nukes_strategic", 0))
	_army_lbl.text = "%d див." % ucnt
	_army_box.tooltip_text = "Активных дивизий и соединений: %d\nЛичный состав в строю: %s чел.\nЯдерный арсенал: %d тактических, %d стратегических" % [
		ucnt, IconLibrary.format_int(army_p), nt, ns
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
		country_action_dlg.refresh_content()
	if passport_dlg != null and passport_dlg.visible:
		passport_dlg.refresh_content(false)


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
		parts.append("%d:%d" % [int(item.get("id", 0)), int(item.get("days_left", 0))])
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
		hdr.text = "%s — г. %s (осталось %d/%d дн.)" % [
			str(item.get("building_name", "")),
			str(item.get("city_name", "")),
			int(item.get("days_left", 0)),
			int(item.get("total_days", 1))
		]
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
	var active_ru := active_id
	for t in techs:
		if str(t.get("id", "")) == active_id:
			active_ru = str(t.get("name", active_id))
			break
	if active_id != "":
		var pct := clampf(float(c.get("research_progress", 0.0)) / maxf(1.0, float(c.get("research_cost", 100.0))) * 100.0, 0.0, 100.0)
		_tech_active_lbl.text = "Изучается: %s (%.1f%%)" % [active_ru, pct]
		_tech_progress.value = pct
	else:
		_tech_active_lbl.text = "Выберите технологию для изучения:"
		_tech_progress.value = 0.0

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
		_last_total_pop = tot
		_mob_civ_lbl.text = IconLibrary.format_int(int(cinfo.get("civilian_population", tot)))
		_mob_res_lbl.text = IconLibrary.format_int(int(cinfo.get("manpower", 0)))
		_mob_army_lbl.text = IconLibrary.format_int(int(cinfo.get("army_personnel", 0)))
		var pend := int(cinfo.get("pending_mobilization", 0))
		var pdays := int(cinfo.get("mobilization_days_left", 0))
		_mob_pending_lbl.visible = pend > 0
		if pend > 0:
			_mob_pending_lbl.text = "Идёт призыв в резерв: +%s чел. (осталось %d дн.)" % [IconLibrary.format_int(pend), pdays]
		var max_mob_spin := maxi(100, int(floor(float(tot) * 0.25)))
		_mob_spin.max_value = max_mob_spin
		_mob_spin.step = 10000 if tot >= 1000000 else (1000 if tot >= 50000 else 50)
		_update_mobilization_preview()

	var dom_filter := _mil_domain_opt.selected - 1
	var cat: Array = GameBridge.sim.call("get_unit_catalog_for_country", cid)
	var custom_vars: Array = cinfo.get("custom_variants", [])

	var unl_cnt := 0
	for u in cat:
		if bool(u.get("unlocked", true)): unl_cnt += 1
	var sig := "%d|%d|%d" % [dom_filter, unl_cnt, custom_vars.size()]
	if sig == _mil_dirty_sig:
		return
	_mil_dirty_sig = sig

	for ch in _mil_list_box.get_children():
		_mil_list_box.remove_child(ch)
		ch.queue_free()

	for u in cat:
		if dom_filter >= 0 and int(u.get("domain", 0)) != dom_filter:
			continue
		var card := PanelContainer.new()
		var h := HBoxContainer.new()
		card.add_child(h)
		var info_vb := VBoxContainer.new()
		info_vb.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		h.add_child(info_vb)
		var l1 := Label.new()
		l1.text = "%s — %s" % [str(u.get("name", "")), str(u.get("model_name", ""))]
		l1.add_theme_font_size_override("font_size", 12)
		info_vb.add_child(l1)
		var l2 := Label.new()
		l2.text = "Атака: %.0f | Защита: %.0f | Казна: %.0f | Рекр.: %s" % [
			float(u.get("attack", 0)), float(u.get("defense", 0)),
			float(u.get("cost_treasury", 0)), IconLibrary.format_pop_short(int(u.get("cost_manpower", 0)))
		]
		l2.add_theme_font_override("font", IconLibrary.get_mono_font(false))
		l2.add_theme_font_size_override("font_size", 10)
		l2.add_theme_color_override("font_color", Color(0.66, 0.76, 0.86))
		info_vb.add_child(l2)

		var btn := Button.new()
		var unl := bool(u.get("unlocked", true))
		var utype := str(u.get("id", "infantry"))
		if unl:
			btn.text = "Создать"
			btn.icon = IconLibrary.get_icon("plus")
			btn.pressed.connect(func():
				GameBridge.submit_command({"action": "train_unit", "unit_type": utype, "region_id": _get_selected_spawn_region_id(), "variant_name": ""})
				AudioSynth.play_confirm()
			)
		else:
			btn.text = "Закрыто"
			btn.icon = IconLibrary.get_icon("lock")
			btn.disabled = true
		h.add_child(btn)
		_mil_list_box.add_child(card)

		for v in custom_vars:
			if str(v.get("base_type", "")) == utype:
				var vbtn := Button.new()
				vbtn.text = "Произвести КБ модель: %s (x%.2f атака)" % [str(v["name"]), float(v["atk_mult"])]
				vbtn.icon = IconLibrary.get_icon("star")
				var vn := str(v["name"])
				vbtn.pressed.connect(func():
					GameBridge.submit_command({"action": "train_unit", "unit_type": utype, "region_id": _get_selected_spawn_region_id(), "variant_name": vn})
					AudioSynth.play_confirm()
				)
				_mil_list_box.add_child(vbtn)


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
				GameBridge.submit_command({"action": "diplomacy", "target_id": cap_cid, "diplo_type": "make_peace"})
				_diplo_dirty_sig = ""
				AudioSynth.play_confirm()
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


func _push_ticker_event(category: String, msg: String) -> void:
	var col := Color(0.78, 0.88, 0.94)
	match category:
		"war", "nuke", "rebellion": col = Color(0.98, 0.38, 0.34)
		"capture", "unification": col = Color(0.96, 0.84, 0.32)
		"research", "network": col = Color(0.42, 0.86, 1.0)
	_ticker_messages.push_front({"msg": msg, "col": col})
	while _ticker_messages.size() > _ticker_labels.size():
		_ticker_messages.pop_back()
	for i in range(_ticker_labels.size()):
		if i < _ticker_messages.size():
			_ticker_labels[i].text = str(_ticker_messages[i]["msg"])
			_ticker_labels[i].add_theme_color_override("font_color", _ticker_messages[i]["col"])
			_ticker_labels[i].visible = true
		else:
			_ticker_labels[i].visible = false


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
			GameBridge.game_speed = 0 if GameBridge.game_speed > 0 else 1
			_update_speed_buttons()
		KEY_ESCAPE:
			if country_action_dlg != null and country_action_dlg.visible:
				country_action_dlg.visible = false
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
