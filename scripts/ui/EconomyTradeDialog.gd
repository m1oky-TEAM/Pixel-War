class_name EconomyTradeDialog
extends PanelContainer
## Clean, Clip-Free Digital HQ Economy, Resources, Market, Finance & Sanctions Window.
## 6 tabs strictly backed by the C++20 authoritative simulation via GameBridge.submit_command:
## 0. Ресурсы и бюджет (10 key strategic resource cards FIRST + budget % forecast + flexible spot trade)
## 1. Химия и таблица (118) (horizontal-scroll-safe Periodic Table + alloys + detailed element card)
## 2. Мировой рынок (tariffs, pipelines, customs unions, live spot quotes)
## 3. Контракты и торг (bilateral deals, barter, arms export, parallel transit)
## 4. Фонды и кредиты (unified reserves, domestic & external loans, sovereign/coalition funds)
## 5. Санкции и заморозка (sanction packages, frozen asset management, parallel import monitor)

var _active_tab: int = 0
var _tab_btns: Array[Button] = []
var _tab_pages: Array[Control] = []
var _feedback_lbl: Label = null
var _refresh_accum: float = 0.0
var _dirty_refresh: bool = false

# Cached periodic table static catalog (1..127)
var _pt_catalog: Array = []
var _pt_by_id: Dictionary = {}
var _selected_comm_id: int = 120 # Default Fuel/Oil
var _res_filter: String = "strategic"
var _res_filter_btns: Dictionary = {}
var _cached_by_k: Dictionary = {}

# Tab 0 widgets (Key 10 Resources & Budget)
var _t0_summary_lbl: Label = null
var _t0_alerts_lbl: Label = null
var _t0_tax_spin: SpinBox = null
var _t0_mil_spin: SpinBox = null
var _t0_soc_spin: SpinBox = null
var _t0_inf_spin: SpinBox = null
var _t0_sub_spin: SpinBox = null
var _t0_budget_forecast_lbl: Label = null
var _t0_auto_imp_chk: CheckBox = null
var _t0_emit_spin: SpinBox = null
var _t0_fiscal_synced_cid: int = -1
var _t0_key_grid: GridContainer = null
var _t0_trade_title: Label = null
var _t0_trade_meta: Label = null
var _t0_trade_slider: HSlider = null
var _t0_trade_spin: SpinBox = null
var _t0_syncing_qty: bool = false
var _t0_buy_btn: Button = null
var _t0_sell_btn: Button = null

# Tab 1 widgets (Periodic Table 118)
var _t1_pt_wrapper: VBoxContainer = null
var _t1_pt_cells: Dictionary = {} # comm_id -> Button
var _t1_detail_title: Label = null
var _t1_detail_meta: Label = null
var _t1_detail_nums: Label = null
var _t1_detail_role: Label = null
var _t1_qty_spin: SpinBox = null
var _t1_detail_buy_btn: Button = null
var _t1_detail_sell_btn: Button = null
var _t1_stock_list: VBoxContainer = null

# Tab 2 widgets (Market & Trade Policy)
var _t2_cat_opt: OptionButton = null
var _t2_search_edit: LineEdit = null
var _t2_market_list: VBoxContainer = null
var _t2_pipe_lbl: Label = null
var _t2_tariff_spin: SpinBox = null
var _t2_transit_spin: SpinBox = null
var _t2_partner_opt: OptionButton = null
var _t2_partner_ids: Array[int] = []
var _t2_ban_comm_opt: OptionButton = null
var _t2_ban_comm_ids: Array[int] = []
var _t2_cu_name_edit: LineEdit = null
var _t2_cu_list: VBoxContainer = null

# Tab 3 widgets (Contracts & Negotiation)
var _t3_partner_opt: OptionButton = null
var _t3_partner_ids: Array[int] = []
var _t3_deal_type_opt: OptionButton = null
var _t3_comm_opt: OptionButton = null
var _t3_comm_ids: Array[int] = []
var _t3_barter_opt: OptionButton = null
var _t3_qty_spin: SpinBox = null
var _t3_price_spin: SpinBox = null
var _t3_dur_opt: OptionButton = null
var _t3_pay_opt: OptionButton = null
var _t3_risk_opt: OptionButton = null
var _t3_broker_opt: OptionButton = null
var _t3_broker_ids: Array[int] = []
var _t3_offers_box: VBoxContainer = null
var _t3_contracts_box: VBoxContainer = null

# Tab 4 widgets (Funds, Loans & Reserves)
var _t4_reserves_lbl: Label = null
var _t4_hub_opt: OptionButton = null
var _t4_hub_ids: Array[int] = []
var _t4_dep_gold_chk: CheckBox = null
var _t4_dep_amt_spin: SpinBox = null
var _t4_clearing_opt: OptionButton = null
var _t4_deposits_box: VBoxContainer = null
var _t4_dom_pool_lbl: Label = null
var _t4_dom_amt_spin: SpinBox = null
var _t4_dom_term_opt: OptionButton = null
var _t4_dom_mon_chk: CheckBox = null
var _t4_ext_partner_opt: OptionButton = null
var _t4_ext_partner_ids: Array[int] = []
var _t4_ext_dir_opt: OptionButton = null
var _t4_ext_amt_spin: SpinBox = null
var _t4_ext_rate_spin: SpinBox = null
var _t4_ext_term_opt: OptionButton = null
var _t4_ext_collat_opt: OptionButton = null
var _t4_loans_box: VBoxContainer = null
var _t4_fund_name_edit: LineEdit = null
var _t4_fund_kind_opt: OptionButton = null
var _t4_fund_strat_opt: OptionButton = null
var _t4_funds_box: VBoxContainer = null

# Tab 5 widgets (Sanctions & Frozen Assets)
var _t5_target_opt: OptionButton = null
var _t5_target_ids: Array[int] = []
var _t5_chk_freeze: CheckBox = null
var _t5_chk_tech: CheckBox = null
var _t5_chk_strat: CheckBox = null
var _t5_chk_fuel: CheckBox = null
var _t5_chk_clear: CheckBox = null
var _t5_chk_transit: CheckBox = null
var _t5_chk_sec: CheckBox = null
var _t5_chk_counter: CheckBox = null
var _t5_chk_goldpay: CheckBox = null
var _t5_benef_opt: OptionButton = null
var _t5_benef_ids: Array[int] = []
var _t5_frozen_by_me_box: VBoxContainer = null
var _t5_frozen_mine_box: VBoxContainer = null
var _t5_sanctions_box: VBoxContainer = null
var _t5_parallel_box: VBoxContainer = null

const STRATEGIC_CORE_IDS := [
	120, 121, 123, 124, 92, 127, 79, 125, 122, 119, 126,
	47, 78, 46, 26, 22, 13, 28, 24, 74, 29, 3, 27, 14, 94
]
const PRECIOUS_IDS := [79, 47, 78, 46, 45, 77, 76, 44]
const FERROUS_ALLOY_IDS := [26, 119, 121, 22, 122, 13, 28, 24, 74, 25, 23, 42]
const NONFERROUS_VPK_IDS := [29, 3, 27, 14, 124, 127, 30, 50, 82, 12, 31, 32, 49, 73, 41]
const REE_NUCLEAR_IDS := [126, 92, 94, 90, 60, 66, 39, 57, 58, 59, 62, 63, 64, 65, 67, 68, 69, 70, 71]


func _ready() -> void:
	visible = false
	z_index = 22
	mouse_filter = Control.MOUSE_FILTER_STOP
	add_theme_stylebox_override("panel", DesignTokens.make_backdrop_frame(14, 12))
	DesignTokens.attach_glass_blur(self, 0.90, 2.0, DesignTokens.BORDER_HOVER, true)
	DesignTokens.attach_corner_ticks(self, DesignTokens.ACCENT_AMBER, 12.0, 1.5)
	_build_shell()
	get_viewport().size_changed.connect(_fit_to_viewport)
	_fit_to_viewport()
	GameBridge.state_updated.connect(_on_sim_updated)
	GameBridge.geo_action_feedback.connect(_on_geo_feedback)


func _process(delta: float) -> void:
	if not visible or not _dirty_refresh:
		return
	_refresh_accum += delta
	if _refresh_accum >= 0.40:
		_refresh_accum = 0.0
		_dirty_refresh = false
		_refresh_active_tab()


func _on_sim_updated() -> void:
	if visible:
		_dirty_refresh = true


func _on_geo_feedback(ok: bool, msg: String) -> void:
	if _feedback_lbl != null and not msg.is_empty():
		_feedback_lbl.text = msg
		_feedback_lbl.add_theme_color_override("font_color", DesignTokens.ACCENT_GREEN if ok else DesignTokens.ACCENT_RED)
		_feedback_lbl.visible = true
	if visible:
		_dirty_refresh = true
		_refresh_accum = 0.40


func _fit_to_viewport() -> void:
	var vp := get_viewport_rect().size
	if vp.x < 100.0 or vp.y < 100.0:
		vp = Vector2(1600, 900)
	var w := clampf(vp.x - 96.0, 760.0, 1200.0)
	var h := clampf(vp.y - 96.0, 500.0, 800.0)
	var x0 := floorf((vp.x - w) * 0.5)
	var y0 := floorf(maxf(44.0, (vp.y - h) * 0.5))
	set_anchors_preset(Control.PRESET_TOP_LEFT)
	offset_left = x0
	offset_top = y0
	offset_right = x0 + w
	offset_bottom = y0 + h


func open_dialog(initial_tab: int = -1) -> void:
	if GameBridge.sim == null or not GameBridge.sim.call("is_initialized"):
		return
	_ensure_catalog_loaded()
	if initial_tab >= 0 and initial_tab < _tab_pages.size():
		_active_tab = initial_tab
	_fit_to_viewport()
	visible = true
	_t0_fiscal_synced_cid = -1
	_populate_country_dropdowns()
	_select_tab(_active_tab)
	DesignTokens.animate_shutter_open(self, Vector2(0, 10), 0.14)


func open_on_commodity(comm_id: int) -> void:
	_selected_comm_id = clampi(comm_id, 1, 127)
	open_dialog(0)
	_refresh_t0_trade_bar()


func close_dialog() -> void:
	visible = false


func _ensure_catalog_loaded() -> void:
	if not _pt_catalog.is_empty() or GameBridge.sim == null:
		return
	_pt_catalog = GameBridge.sim.call("get_periodic_table_catalog")
	_pt_by_id.clear()
	for entry in _pt_catalog:
		if entry is Dictionary:
			_pt_by_id[int(entry.get("id", 0))] = entry
	_build_periodic_table_grid()
	_populate_commodity_dropdowns()


func _make_card(pad_h: int = 10, pad_v: int = 8) -> PanelContainer:
	var pc := PanelContainer.new()
	pc.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	pc.add_theme_stylebox_override("panel", DesignTokens.make_card(true, DesignTokens.BORDER_GRID, pad_h, pad_v))
	return pc


func _make_recessed(pad_h: int = 8, pad_v: int = 6) -> PanelContainer:
	var pc := PanelContainer.new()
	pc.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	pc.add_theme_stylebox_override("panel", DesignTokens.make_recessed_cell(pad_h, pad_v))
	return pc


func _make_section_hdr(text: String, col: Color = DesignTokens.ACCENT_AMBER) -> Label:
	var l := Label.new()
	l.text = text.to_upper()
	DesignTokens.apply_display(l, 11, true, col)
	return l


func _fmt_money(cents: int) -> String:
	return "%.2f" % (float(cents) / 100.0)


func _fmt_qty(q: int) -> String:
	return "%.1f" % (float(q) / 100.0)


func _tier_ru(tier: int) -> String:
	match tier:
		0: return "Стратегический"
		1: return "Промышленный"
		2: return "Специальный"
		_: return "Лабораторный"


func _build_shell() -> void:
	var root := VBoxContainer.new()
	root.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	root.size_flags_vertical = Control.SIZE_EXPAND_FILL
	root.add_theme_constant_override("separation", 7)
	add_child(root)

	# Header
	var hdr_wrap := PanelContainer.new()
	hdr_wrap.add_theme_stylebox_override("panel", DesignTokens.make_backdrop_frame(12, 6))
	DesignTokens.attach_chamfer_header(hdr_wrap, DesignTokens.BG_RECESSED, DesignTokens.BORDER_HOVER, 9.0)
	root.add_child(hdr_wrap)

	var hdr := HBoxContainer.new()
	hdr.add_theme_constant_override("separation", 10)
	hdr_wrap.add_child(hdr)

	var ico := TextureRect.new()
	ico.texture = IconLibrary.get_icon("market")
	ico.custom_minimum_size = Vector2(20, 20)
	ico.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
	ico.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
	ico.modulate = DesignTokens.ACCENT_AMBER
	hdr.add_child(ico)

	var title := Label.new()
	title.text = "ЭКОНОМИКА, СТРАТЕГИЧЕСКИЕ РЕСУРСЫ, РЫНОК И ФИНАНСЫ"
	title.clip_text = true
	DesignTokens.apply_display(title, 14, true, DesignTokens.TEXT_BRIGHT)
	title.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	hdr.add_child(title)

	var close_btn := Button.new()
	close_btn.icon = IconLibrary.get_icon("close")
	close_btn.tooltip_text = "Закрыть окно (Esc)"
	close_btn.custom_minimum_size = Vector2(28, 26)
	DesignTokens.style_button(close_btn, "ghost", 4, 2)
	close_btn.pressed.connect(func():
		close_dialog()
		AudioSynth.play_click()
	)
	hdr.add_child(close_btn)

	# 6-Tab Bar
	var tabs_row := HBoxContainer.new()
	tabs_row.add_theme_constant_override("separation", 4)
	root.add_child(tabs_row)

	var tab_defs := [
		["Ресурсы и бюджет", "coins"],
		["Химия и таблица (118)", "periodic_table"],
		["Мировой рынок", "market"],
		["Контракты и торг", "trade_route"],
		["Фонды и кредиты", "loan"],
		["Санкции и заморозка", "freeze"],
	]
	for i in range(tab_defs.size()):
		var tb := Button.new()
		tb.text = str(tab_defs[i][0])
		tb.icon = IconLibrary.get_icon(str(tab_defs[i][1]))
		tb.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		tb.clip_text = true
		tb.text_overrun_behavior = TextServer.OVERRUN_TRIM_ELLIPSIS
		tb.custom_minimum_size = Vector2(0, 30)
		DesignTokens.style_button(tb, "recessed", 6, 4)
		DesignTokens.apply_ui(tb, 10, "semibold", DesignTokens.TEXT_PRIMARY)
		var idx := i
		tb.pressed.connect(func():
			_select_tab(idx)
			AudioSynth.play_click()
		)
		tabs_row.add_child(tb)
		_tab_btns.append(tb)

	_feedback_lbl = Label.new()
	_feedback_lbl.visible = false
	_feedback_lbl.autowrap_mode = TextServer.AUTOWRAP_WORD
	DesignTokens.apply_ui(_feedback_lbl, 11, "semibold", DesignTokens.ACCENT_GREEN)
	root.add_child(_feedback_lbl)

	var body_host := Control.new()
	body_host.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	body_host.size_flags_vertical = Control.SIZE_EXPAND_FILL
	root.add_child(body_host)

	for i in range(6):
		var sc := ScrollContainer.new()
		sc.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
		sc.horizontal_scroll_mode = ScrollContainer.SCROLL_MODE_DISABLED
		sc.visible = (i == 0)
		body_host.add_child(sc)
		var vb := VBoxContainer.new()
		vb.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		vb.add_theme_constant_override("separation", 8)
		sc.add_child(vb)
		_tab_pages.append(sc)
		match i:
			0: _build_tab0_key_resources_budget(vb)
			1: _build_tab1_periodic_table(vb)
			2: _build_tab2_world_market(vb)
			3: _build_tab3_contracts(vb)
			4: _build_tab4_finance_funds(vb)
			5: _build_tab5_sanctions_freeze(vb)


func _select_tab(idx: int) -> void:
	_active_tab = clampi(idx, 0, _tab_pages.size() - 1)
	for i in range(_tab_pages.size()):
		_tab_pages[i].visible = (i == _active_tab)
		DesignTokens.style_button(_tab_btns[i], "amber" if i == _active_tab else "recessed", 6, 4)
	_refresh_active_tab()


# =============================================================================
# TAB 0: 10 KEY RESOURCES CARDS FIRST + BUDGET % FORECAST + FLEXIBLE SPOT TRADE
# =============================================================================
func _build_tab0_key_resources_budget(vb: VBoxContainer) -> void:
	var sum_card := _make_recessed(10, 7)
	vb.add_child(sum_card)
	var svb := VBoxContainer.new()
	svb.add_theme_constant_override("separation", 4)
	sum_card.add_child(svb)

	_t0_summary_lbl = Label.new()
	_t0_summary_lbl.autowrap_mode = TextServer.AUTOWRAP_WORD
	DesignTokens.apply_mono(_t0_summary_lbl, 11, true, DesignTokens.TEXT_PRIMARY)
	svb.add_child(_t0_summary_lbl)

	_t0_alerts_lbl = Label.new()
	_t0_alerts_lbl.autowrap_mode = TextServer.AUTOWRAP_WORD
	DesignTokens.apply_ui(_t0_alerts_lbl, 11, "semibold", DesignTokens.ACCENT_GREEN)
	svb.add_child(_t0_alerts_lbl)

	# 10 Key Strategic Resource Cards Grid (2 columns, zero clipping!)
	var kr_card := _make_card(10, 8)
	vb.add_child(kr_card)
	var kr_vb := VBoxContainer.new()
	kr_vb.add_theme_constant_override("separation", 6)
	kr_card.add_child(kr_vb)
	kr_vb.add_child(_make_section_hdr("10 ключевых стратегических ресурсов (нажмите для быстрой торговли)"))

	_t0_key_grid = GridContainer.new()
	_t0_key_grid.columns = 2
	_t0_key_grid.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_t0_key_grid.add_theme_constant_override("h_separation", 8)
	_t0_key_grid.add_theme_constant_override("v_separation", 6)
	kr_vb.add_child(_t0_key_grid)

	# Flexible Spot Trade Bar (Slider + SpinBox + 10 / 25 / 100 / Макс presets — ZERO hardcoded 25!)
	var tr_card := _make_recessed(10, 8)
	vb.add_child(tr_card)
	var tr_vb := VBoxContainer.new()
	tr_vb.add_theme_constant_override("separation", 6)
	tr_card.add_child(tr_vb)

	_t0_trade_title = Label.new()
	_t0_trade_title.text = "Быстрая сделка на мировом рынке: Топливо (нефть и газ)"
	DesignTokens.apply_display(_t0_trade_title, 12, true, DesignTokens.ACCENT_AMBER)
	tr_vb.add_child(_t0_trade_title)

	_t0_trade_meta = Label.new()
	_t0_trade_meta.autowrap_mode = TextServer.AUTOWRAP_WORD
	DesignTokens.apply_mono(_t0_trade_meta, 10, false, DesignTokens.TEXT_PRIMARY)
	tr_vb.add_child(_t0_trade_meta)

	var q_row := HFlowContainer.new()
	q_row.add_theme_constant_override("h_separation", 6)
	q_row.add_theme_constant_override("v_separation", 5)
	tr_vb.add_child(q_row)

	var ql := Label.new()
	ql.text = "Объём:"
	DesignTokens.apply_ui(ql, 11, "medium", DesignTokens.TEXT_SECONDARY)
	q_row.add_child(ql)

	_t0_trade_slider = HSlider.new()
	_t0_trade_slider.min_value = 1.0
	_t0_trade_slider.max_value = 500.0
	_t0_trade_slider.value = 25.0
	_t0_trade_slider.step = 1.0
	_t0_trade_slider.custom_minimum_size = Vector2(150, 24)
	_t0_trade_slider.value_changed.connect(func(v: float):
		if _t0_syncing_qty:
			return
		_t0_syncing_qty = true
		_t0_trade_spin.value = v
		_t0_syncing_qty = false
		_update_t0_trade_btn_labels()
	)
	q_row.add_child(_t0_trade_slider)

	_t0_trade_spin = SpinBox.new()
	_t0_trade_spin.min_value = 1
	_t0_trade_spin.max_value = 5000
	_t0_trade_spin.value = 25
	_t0_trade_spin.custom_minimum_size = Vector2(88, 26)
	_t0_trade_spin.value_changed.connect(func(v: float):
		if _t0_syncing_qty:
			return
		_t0_syncing_qty = true
		_t0_trade_slider.value = clampf(v, _t0_trade_slider.min_value, _t0_trade_slider.max_value)
		_t0_syncing_qty = false
		_update_t0_trade_btn_labels()
	)
	q_row.add_child(_t0_trade_spin)

	for pv in [[10, "10"], [25, "25"], [100, "100"], [-1, "Макс"]]:
		var pb := Button.new()
		pb.text = str(pv[1])
		pb.custom_minimum_size = Vector2(44, 26)
		DesignTokens.style_button(pb, "normal", 6, 3)
		DesignTokens.apply_mono(pb, 10, true, DesignTokens.TEXT_PRIMARY)
		var v_cap: int = int(pv[0])
		pb.pressed.connect(func():
			var val := float(v_cap)
			if v_cap < 0:
				var sd: Dictionary = _cached_by_k.get(_selected_comm_id, {})
				val = clampf(floorf(float(int(sd.get("stock", 2500))) / 100.0), 1.0, 5000.0)
			_t0_trade_spin.value = val
			AudioSynth.play_click()
		)
		q_row.add_child(pb)

	_t0_buy_btn = Button.new()
	_t0_buy_btn.text = "Купить 25"
	_t0_buy_btn.custom_minimum_size = Vector2(118, 28)
	DesignTokens.style_button(_t0_buy_btn, "sage", 10, 4)
	_t0_buy_btn.pressed.connect(func():
		var qty_raw := int(round(_t0_trade_spin.value * 100.0))
		GameBridge.submit_command({"action": "spot_trade", "commodity_id": _selected_comm_id, "qty_units": qty_raw, "is_buy": true})
		AudioSynth.play_click()
	)
	q_row.add_child(_t0_buy_btn)

	_t0_sell_btn = Button.new()
	_t0_sell_btn.text = "Продать 25"
	_t0_sell_btn.custom_minimum_size = Vector2(118, 28)
	DesignTokens.style_button(_t0_sell_btn, "amber", 10, 4)
	_t0_sell_btn.pressed.connect(func():
		var qty_raw := int(round(_t0_trade_spin.value * 100.0))
		GameBridge.submit_command({"action": "spot_trade", "commodity_id": _selected_comm_id, "qty_units": qty_raw, "is_buy": false})
		AudioSynth.play_click()
	)
	q_row.add_child(_t0_sell_btn)

	# Budget Levers + Live % Sum / Free Remainder / Forecast (responsive HFlowContainer!)
	var bud_card := _make_card(10, 8)
	vb.add_child(bud_card)
	var bvb := VBoxContainer.new()
	bvb.add_theme_constant_override("separation", 6)
	bud_card.add_child(bvb)
	bvb.add_child(_make_section_hdr("Бюджетная политика, расходы (%) и эмиссия"))

	var brow := HFlowContainer.new()
	brow.add_theme_constant_override("h_separation", 10)
	brow.add_theme_constant_override("v_separation", 5)
	bvb.add_child(brow)

	_t0_tax_spin = _add_labeled_spin(brow, "Налоги %", 5, 55, 22)
	_t0_mil_spin = _add_labeled_spin(brow, "Армия %", 5, 45, 18)
	_t0_soc_spin = _add_labeled_spin(brow, "Соц. %", 0, 35, 14)
	_t0_inf_spin = _add_labeled_spin(brow, "Наука/Инфра %", 0, 35, 12)
	_t0_sub_spin = _add_labeled_spin(brow, "Субсидии %", 0, 30, 8)
	for sp in [_t0_tax_spin, _t0_mil_spin, _t0_soc_spin, _t0_inf_spin, _t0_sub_spin]:
		sp.value_changed.connect(func(_v): _update_budget_forecast_lbl())

	_t0_budget_forecast_lbl = Label.new()
	_t0_budget_forecast_lbl.autowrap_mode = TextServer.AUTOWRAP_WORD
	DesignTokens.apply_mono(_t0_budget_forecast_lbl, 10, true, DesignTokens.TEXT_SECONDARY)
	bvb.add_child(_t0_budget_forecast_lbl)
	_update_budget_forecast_lbl()

	var brow2 := HFlowContainer.new()
	brow2.add_theme_constant_override("h_separation", 10)
	brow2.add_theme_constant_override("v_separation", 5)
	bvb.add_child(brow2)

	_t0_auto_imp_chk = CheckBox.new()
	_t0_auto_imp_chk.text = "Автозакупка дефицита на рынке"
	_t0_auto_imp_chk.button_pressed = true
	DesignTokens.apply_ui(_t0_auto_imp_chk, 11, "medium", DesignTokens.TEXT_PRIMARY)
	brow2.add_child(_t0_auto_imp_chk)

	var apply_bud_btn := Button.new()
	apply_bud_btn.text = "Применить бюджет"
	apply_bud_btn.icon = IconLibrary.get_icon("check")
	DesignTokens.style_button(apply_bud_btn, "sage", 10, 4)
	apply_bud_btn.pressed.connect(func():
		GameBridge.submit_command({
			"action": "set_fiscal_policy",
			"tax_pct": int(_t0_tax_spin.value),
			"mil_pct": int(_t0_mil_spin.value),
			"social_pct": int(_t0_soc_spin.value),
			"infra_pct": int(_t0_inf_spin.value),
			"subsidy_pct": int(_t0_sub_spin.value),
			"auto_import": _t0_auto_imp_chk.button_pressed,
		})
		AudioSynth.play_click()
	)
	brow2.add_child(apply_bud_btn)

	_t0_emit_spin = _add_labeled_spin(brow2, "Эмиссия у.е.", 50, 5000, 300)
	var emit_btn := Button.new()
	emit_btn.text = "Выпустить эмиссию"
	emit_btn.tooltip_text = "Пополняет казну, но разгоняет инфляцию и снижает доверие к валюте."
	DesignTokens.style_button(emit_btn, "danger", 10, 4)
	emit_btn.pressed.connect(func():
		GameBridge.submit_command({"action": "issue_emission", "amount_cents": int(_t0_emit_spin.value) * 100})
		AudioSynth.play_click()
	)
	brow2.add_child(emit_btn)


func _update_budget_forecast_lbl() -> void:
	if _t0_budget_forecast_lbl == null:
		return
	var tax := int(_t0_tax_spin.value)
	var spend_sum := int(_t0_mil_spin.value) + int(_t0_soc_spin.value) + int(_t0_inf_spin.value) + int(_t0_sub_spin.value)
	var free_rem := 100 - spend_sum
	var stab_hint := "+стаб." if (int(_t0_soc_spin.value) >= 14 and tax <= 28) else ("-стаб." if tax >= 36 else "нейтр.")
	var growth_hint := "+рост ВВП" if int(_t0_inf_spin.value) >= 14 else "умеренный рост"
	var cash_hint := "профицит" if (tax * 2 >= spend_sum) else "риск дефицита казны"
	_t0_budget_forecast_lbl.text = "Сумма статей расходов: %d%%  |  Свободный остаток: %d%%  |  Налоги: %d%%  |  Прогноз: %s, %s, %s" % [
		spend_sum, free_rem, tax, cash_hint, stab_hint, growth_hint
	]
	_t0_budget_forecast_lbl.add_theme_color_override("font_color",
		DesignTokens.ACCENT_RED if free_rem < 0 else (DesignTokens.ACCENT_AMBER if free_rem < 15 else DesignTokens.ACCENT_GREEN))


func _update_t0_trade_btn_labels() -> void:
	var q := int(round(_t0_trade_spin.value)) if _t0_trade_spin != null else 25
	if _t0_buy_btn != null:
		_t0_buy_btn.text = "Купить %d" % q
	if _t0_sell_btn != null:
		_t0_sell_btn.text = "Продать %d" % q


# =============================================================================
# TAB 1: CHEMISTRY & PERIODIC TABLE (118 ELEMENTS + 9 ALLOYS — ZERO CLIPPING!)
# =============================================================================
func _build_tab1_periodic_table(vb: VBoxContainer) -> void:
	var frow := HFlowContainer.new()
	frow.add_theme_constant_override("h_separation", 5)
	frow.add_theme_constant_override("v_separation", 4)
	vb.add_child(frow)
	var filters := [
		["strategic", "Стратегические"],
		["precious", "Драгметаллы"],
		["ferrous", "Сплавы и чёрные"],
		["vpk", "Цветные и ВПК"],
		["ree_nuc", "РЗМ и ядерка"],
		["all118", "Вся таблица (118)"],
	]
	for fd in filters:
		var fk: String = str(fd[0])
		var fb := Button.new()
		fb.text = str(fd[1])
		fb.custom_minimum_size = Vector2(118, 26)
		DesignTokens.style_button(fb, "amber" if fk == _res_filter else "normal", 7, 3)
		DesignTokens.apply_ui(fb, 10, "semibold", DesignTokens.TEXT_PRIMARY)
		fb.pressed.connect(func():
			_res_filter = fk
			for k in _res_filter_btns.keys():
				DesignTokens.style_button(_res_filter_btns[k], "amber" if k == _res_filter else "normal", 7, 3)
			_refresh_tab1_periodic()
			AudioSynth.play_click()
		)
		frow.add_child(fb)
		_res_filter_btns[fk] = fb

	# Interactive Periodic Table wrapped in HORIZONTAL-SCROLL-SAFE container!
	var pt_card := _make_card(8, 8)
	vb.add_child(pt_card)
	var pt_outer := VBoxContainer.new()
	pt_outer.add_theme_constant_override("separation", 6)
	pt_card.add_child(pt_outer)
	pt_outer.add_child(_make_section_hdr("Интерактивная периодическая таблица (118 элементов) и сплавы"))

	var pt_hscroll := ScrollContainer.new()
	pt_hscroll.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	pt_hscroll.horizontal_scroll_mode = ScrollContainer.SCROLL_MODE_AUTO
	pt_hscroll.vertical_scroll_mode = ScrollContainer.SCROLL_MODE_DISABLED
	pt_hscroll.custom_minimum_size = Vector2(0, 368)
	pt_outer.add_child(pt_hscroll)

	_t1_pt_wrapper = VBoxContainer.new()
	_t1_pt_wrapper.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_t1_pt_wrapper.add_theme_constant_override("separation", 4)
	pt_hscroll.add_child(_t1_pt_wrapper)

	# Selected Element Detail Card — CLEAN VERTICAL/FLOW LAYOUT SO ZERO RIGHT-EDGE CLIPPING!
	var det_card := _make_recessed(10, 8)
	vb.add_child(det_card)
	var det_vb := VBoxContainer.new()
	det_vb.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	det_vb.add_theme_constant_override("separation", 4)
	det_card.add_child(det_vb)

	_t1_detail_title = Label.new()
	_t1_detail_title.autowrap_mode = TextServer.AUTOWRAP_WORD
	DesignTokens.apply_display(_t1_detail_title, 13, true, DesignTokens.ACCENT_AMBER)
	det_vb.add_child(_t1_detail_title)

	_t1_detail_meta = Label.new()
	_t1_detail_meta.autowrap_mode = TextServer.AUTOWRAP_WORD
	DesignTokens.apply_ui(_t1_detail_meta, 11, "medium", DesignTokens.TEXT_SECONDARY)
	det_vb.add_child(_t1_detail_meta)

	_t1_detail_nums = Label.new()
	_t1_detail_nums.autowrap_mode = TextServer.AUTOWRAP_WORD
	DesignTokens.apply_mono(_t1_detail_nums, 11, true, DesignTokens.TEXT_PRIMARY)
	det_vb.add_child(_t1_detail_nums)

	_t1_detail_role = Label.new()
	_t1_detail_role.autowrap_mode = TextServer.AUTOWRAP_WORD
	DesignTokens.apply_ui(_t1_detail_role, 11, "regular", DesignTokens.TEXT_PRIMARY)
	det_vb.add_child(_t1_detail_role)

	var det_act := HFlowContainer.new()
	det_act.add_theme_constant_override("h_separation", 6)
	det_act.add_theme_constant_override("v_separation", 4)
	det_vb.add_child(det_act)

	_t1_qty_spin = _add_labeled_spin(det_act, "Объём:", 1, 5000, 25)
	for pv in [[10, "10"], [25, "25"], [100, "100"], [-1, "Макс"]]:
		var pb := Button.new()
		pb.text = str(pv[1])
		pb.custom_minimum_size = Vector2(44, 26)
		DesignTokens.style_button(pb, "normal", 6, 3)
		DesignTokens.apply_mono(pb, 10, true, DesignTokens.TEXT_PRIMARY)
		var v_cap: int = int(pv[0])
		pb.pressed.connect(func():
			if v_cap < 0:
				var sd: Dictionary = _cached_by_k.get(_selected_comm_id, {})
				_t1_qty_spin.value = clampf(floorf(float(int(sd.get("stock", 2500))) / 100.0), 1.0, 5000.0)
			else:
				_t1_qty_spin.value = float(v_cap)
			AudioSynth.play_click()
		)
		det_act.add_child(pb)

	_t1_detail_buy_btn = Button.new()
	_t1_detail_buy_btn.text = "Купить на рынке"
	DesignTokens.style_button(_t1_detail_buy_btn, "sage", 10, 4)
	_t1_detail_buy_btn.pressed.connect(func():
		GameBridge.submit_command({"action": "spot_trade", "commodity_id": _selected_comm_id, "qty_units": int(round(_t1_qty_spin.value * 100.0)), "is_buy": true})
		AudioSynth.play_click()
	)
	det_act.add_child(_t1_detail_buy_btn)

	_t1_detail_sell_btn = Button.new()
	_t1_detail_sell_btn.text = "Продать на рынке"
	DesignTokens.style_button(_t1_detail_sell_btn, "amber", 10, 4)
	_t1_detail_sell_btn.pressed.connect(func():
		GameBridge.submit_command({"action": "spot_trade", "commodity_id": _selected_comm_id, "qty_units": int(round(_t1_qty_spin.value * 100.0)), "is_buy": false})
		AudioSynth.play_click()
	)
	det_act.add_child(_t1_detail_sell_btn)

	var st_card := _make_card(10, 8)
	vb.add_child(st_card)
	var st_vb := VBoxContainer.new()
	st_vb.add_theme_constant_override("separation", 4)
	st_card.add_child(st_vb)
	st_vb.add_child(_make_section_hdr("Склады и суточный баланс по выбранной категории"))
	_t1_stock_list = VBoxContainer.new()
	_t1_stock_list.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_t1_stock_list.add_theme_constant_override("separation", 3)
	st_vb.add_child(_t1_stock_list)


func _build_periodic_table_grid() -> void:
	if _t1_pt_wrapper == null:
		return
	for ch in _t1_pt_wrapper.get_children():
		ch.queue_free()
	_t1_pt_cells.clear()

	var grid_map: Dictionary = {}
	for entry in _pt_catalog:
		var cid := int(entry.get("id", 0))
		if cid < 1 or cid > 118:
			continue
		var p := int(entry.get("period", 1))
		var g := int(entry.get("group", 1))
		if cid >= 57 and cid <= 71:
			grid_map["8_%d" % (3 + (cid - 57))] = entry
		elif cid >= 89 and cid <= 103:
			grid_map["9_%d" % (3 + (cid - 89))] = entry
		else:
			grid_map["%d_%d" % [p, g]] = entry

	var main_grid := GridContainer.new()
	main_grid.columns = 18
	main_grid.add_theme_constant_override("h_separation", 2)
	main_grid.add_theme_constant_override("v_separation", 2)
	_t1_pt_wrapper.add_child(main_grid)

	for r in range(1, 10):
		for c in range(1, 19):
			var key := "%d_%d" % [r, c]
			if grid_map.has(key):
				var e: Dictionary = grid_map[key]
				var cid := int(e.get("id", 0))
				var b := Button.new()
				b.text = "%s\n%d" % [str(e.get("symbol", "")), cid]
				b.tooltip_text = "%d %s (%s)" % [cid, str(e.get("name_ru", "")), _tier_ru(int(e.get("tier", 3)))]
				b.custom_minimum_size = Vector2(36, 28)
				DesignTokens.style_button(b, "recessed", 1, 1)
				DesignTokens.apply_mono(b, 9, true, DesignTokens.TEXT_PRIMARY)
				b.pressed.connect(func():
					_selected_comm_id = cid
					_refresh_tab1_detail(_cached_by_k)
					AudioSynth.play_click()
				)
				main_grid.add_child(b)
				_t1_pt_cells[cid] = b
			else:
				var sp := Control.new()
				sp.custom_minimum_size = Vector2(36, 24)
				main_grid.add_child(sp)

	var al_hdr := Label.new()
	al_hdr.text = "СПЛАВЫ, ЭНЕРГОНОСИТЕЛИ И ПРОДУКЦИЯ ВПК / ТЫЛА"
	DesignTokens.apply_display(al_hdr, 10, true, DesignTokens.TEXT_SECONDARY)
	_t1_pt_wrapper.add_child(al_hdr)

	var al_flow := HFlowContainer.new()
	al_flow.add_theme_constant_override("h_separation", 4)
	al_flow.add_theme_constant_override("v_separation", 4)
	_t1_pt_wrapper.add_child(al_flow)
	for cid in range(119, 128):
		if not _pt_by_id.has(cid):
			continue
		var e: Dictionary = _pt_by_id[cid]
		var ab := Button.new()
		ab.text = str(e.get("name_ru", ""))
		ab.custom_minimum_size = Vector2(96, 26)
		DesignTokens.style_button(ab, "normal", 6, 2)
		DesignTokens.apply_ui(ab, 10, "semibold", DesignTokens.TEXT_PRIMARY)
		var cid_cap := cid
		ab.pressed.connect(func():
			_selected_comm_id = cid_cap
			_refresh_tab1_detail(_cached_by_k)
			AudioSynth.play_click()
		)
		al_flow.add_child(ab)
		_t1_pt_cells[cid] = ab


# =============================================================================
# TAB 2: WORLD MARKET, LOGISTICS CORRIDORS & TRADE POLICY
# =============================================================================
func _build_tab2_world_market(vb: VBoxContainer) -> void:
	var pol_card := _make_card(10, 8)
	vb.add_child(pol_card)
	var pvb := VBoxContainer.new()
	pvb.add_theme_constant_override("separation", 6)
	pol_card.add_child(pvb)
	pvb.add_child(_make_section_hdr("Магистрали, трубопроводы, пошлины и Таможенный союз"))

	var pipe_row := HFlowContainer.new()
	pipe_row.add_theme_constant_override("h_separation", 8)
	pipe_row.add_theme_constant_override("v_separation", 5)
	pvb.add_child(pipe_row)
	_t2_pipe_lbl = Label.new()
	_t2_pipe_lbl.autowrap_mode = TextServer.AUTOWRAP_WORD
	_t2_pipe_lbl.custom_minimum_size = Vector2(360, 0)
	DesignTokens.apply_mono(_t2_pipe_lbl, 11, true, DesignTokens.TEXT_PRIMARY)
	pipe_row.add_child(_t2_pipe_lbl)

	var up_pipe_btn := Button.new()
	up_pipe_btn.text = "Улучшить трубопроводы и ж/д"
	up_pipe_btn.icon = IconLibrary.get_icon("pipeline")
	DesignTokens.style_button(up_pipe_btn, "amber", 10, 4)
	up_pipe_btn.pressed.connect(func():
		GameBridge.submit_command({"action": "upgrade_pipeline"})
		AudioSynth.play_click()
	)
	pipe_row.add_child(up_pipe_btn)

	var t_row := HFlowContainer.new()
	t_row.add_theme_constant_override("h_separation", 8)
	t_row.add_theme_constant_override("v_separation", 5)
	pvb.add_child(t_row)
	_t2_tariff_spin = _add_labeled_spin(t_row, "Баз. пошлина %", 0, 50, 5)
	_t2_transit_spin = _add_labeled_spin(t_row, "Транзит %", 0, 25, 3)

	var apply_tar_btn := Button.new()
	apply_tar_btn.text = "Установить тарифы"
	DesignTokens.style_button(apply_tar_btn, "sage", 8, 4)
	apply_tar_btn.pressed.connect(func():
		GameBridge.submit_command({
			"action": "set_trade_policy",
			"base_tariff_bps": int(_t2_tariff_spin.value) * 100,
			"transit_fee_bps": int(_t2_transit_spin.value) * 100,
		})
		AudioSynth.play_click()
	)
	t_row.add_child(apply_tar_btn)

	var ban_row := HFlowContainer.new()
	ban_row.add_theme_constant_override("h_separation", 6)
	ban_row.add_theme_constant_override("v_separation", 5)
	pvb.add_child(ban_row)
	_t2_ban_comm_opt = OptionButton.new()
	_t2_ban_comm_opt.custom_minimum_size = Vector2(180, 26)
	_t2_ban_comm_opt.clip_text = true
	DesignTokens.style_button(_t2_ban_comm_opt, "recessed", 6, 3)
	ban_row.add_child(_t2_ban_comm_opt)

	var b_ban_on := Button.new()
	b_ban_on.text = "Запретить вывоз"
	DesignTokens.style_button(b_ban_on, "danger", 8, 3)
	b_ban_on.pressed.connect(func():
		var cid_k := _opt_selected_id(_t2_ban_comm_opt, _t2_ban_comm_ids)
		if cid_k > 0:
			GameBridge.submit_command({"action": "set_trade_policy", "export_ban_cid": cid_k, "ban_val": true})
	)
	ban_row.add_child(b_ban_on)

	var b_ban_off := Button.new()
	b_ban_off.text = "Разрешить вывоз"
	DesignTokens.style_button(b_ban_off, "normal", 8, 3)
	b_ban_off.pressed.connect(func():
		var cid_k := _opt_selected_id(_t2_ban_comm_opt, _t2_ban_comm_ids)
		if cid_k > 0:
			GameBridge.submit_command({"action": "set_trade_policy", "export_ban_cid": cid_k, "ban_val": false})
	)
	ban_row.add_child(b_ban_off)

	_t2_partner_opt = OptionButton.new()
	_t2_partner_opt.custom_minimum_size = Vector2(170, 26)
	_t2_partner_opt.clip_text = true
	DesignTokens.style_button(_t2_partner_opt, "recessed", 6, 3)
	ban_row.add_child(_t2_partner_opt)

	var b_tr_close := Button.new()
	b_tr_close.text = "Перекрыть транзит"
	DesignTokens.style_button(b_tr_close, "danger", 8, 3)
	b_tr_close.pressed.connect(func():
		var pid := _opt_selected_id(_t2_partner_opt, _t2_partner_ids)
		if pid > 0:
			GameBridge.submit_command({"action": "set_trade_policy", "close_transit_cid": pid, "close_val": true})
	)
	ban_row.add_child(b_tr_close)

	var b_tr_open := Button.new()
	b_tr_open.text = "Открыть транзит"
	DesignTokens.style_button(b_tr_open, "normal", 8, 3)
	b_tr_open.pressed.connect(func():
		var pid := _opt_selected_id(_t2_partner_opt, _t2_partner_ids)
		if pid > 0:
			GameBridge.submit_command({"action": "set_trade_policy", "close_transit_cid": pid, "close_val": false})
	)
	ban_row.add_child(b_tr_open)

	var cu_row := HBoxContainer.new()
	cu_row.add_theme_constant_override("separation", 6)
	pvb.add_child(cu_row)
	_t2_cu_name_edit = LineEdit.new()
	_t2_cu_name_edit.placeholder_text = "Название Таможенного союза / ЗСТ..."
	_t2_cu_name_edit.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	cu_row.add_child(_t2_cu_name_edit)
	var b_cu := Button.new()
	b_cu.text = "Создать ЗСТ / Таможенный союз"
	DesignTokens.style_button(b_cu, "steel", 10, 4)
	b_cu.pressed.connect(func():
		var nm := _t2_cu_name_edit.text.strip_edges()
		if nm == "":
			nm = "Единая таможенная зона"
		GameBridge.submit_command({"action": "customs_union", "name": nm, "join_union_id": 0, "ext_tariff_bps": 1200})
		AudioSynth.play_click()
	)
	cu_row.add_child(b_cu)

	_t2_cu_list = VBoxContainer.new()
	_t2_cu_list.add_theme_constant_override("separation", 3)
	pvb.add_child(_t2_cu_list)

	# Spot market table
	var m_card := _make_card(10, 8)
	vb.add_child(m_card)
	var mvb := VBoxContainer.new()
	mvb.add_theme_constant_override("separation", 6)
	m_card.add_child(mvb)
	mvb.add_child(_make_section_hdr("Мировые котировки (спотовый рынок)"))

	var mfilt := HBoxContainer.new()
	mfilt.add_theme_constant_override("separation", 8)
	mvb.add_child(mfilt)
	_t2_cat_opt = OptionButton.new()
	_t2_cat_opt.add_item("Стратегическое ядро")
	_t2_cat_opt.add_item("Драгоценные металлы")
	_t2_cat_opt.add_item("Все торгуемые ресурсы")
	DesignTokens.style_button(_t2_cat_opt, "recessed", 8, 3)
	_t2_cat_opt.item_selected.connect(func(_i): _refresh_tab2())
	mfilt.add_child(_t2_cat_opt)

	_t2_search_edit = LineEdit.new()
	_t2_search_edit.placeholder_text = "Поиск элемента или сплава..."
	_t2_search_edit.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_t2_search_edit.text_changed.connect(func(_t): _refresh_tab2())
	mfilt.add_child(_t2_search_edit)

	_t2_market_list = VBoxContainer.new()
	_t2_market_list.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_t2_market_list.add_theme_constant_override("separation", 3)
	mvb.add_child(_t2_market_list)


# =============================================================================
# TAB 3: BILATERAL CONTRACTS & NEGOTIATION
# =============================================================================
func _build_tab3_contracts(vb: VBoxContainer) -> void:
	var bld := _make_card(10, 8)
	vb.add_child(bld)
	var cvb := VBoxContainer.new()
	cvb.add_theme_constant_override("separation", 6)
	bld.add_child(cvb)
	cvb.add_child(_make_section_hdr("Конструктор торговой сделки (игрок или ИИ)"))

	var r1 := HFlowContainer.new()
	r1.add_theme_constant_override("h_separation", 6)
	r1.add_theme_constant_override("v_separation", 5)
	cvb.add_child(r1)
	_t3_partner_opt = OptionButton.new()
	_t3_partner_opt.custom_minimum_size = Vector2(210, 26)
	_t3_partner_opt.clip_text = true
	DesignTokens.style_button(_t3_partner_opt, "recessed", 6, 3)
	r1.add_child(_t3_partner_opt)

	_t3_deal_type_opt = OptionButton.new()
	_t3_deal_type_opt.add_item("Купить сырьё / сплав")
	_t3_deal_type_opt.add_item("Продать сырьё / сплав")
	_t3_deal_type_opt.add_item("Бартер (обмен ресурсами)")
	_t3_deal_type_opt.add_item("Экспорт вооружений")
	_t3_deal_type_opt.add_item("Право транзита")
	DesignTokens.style_button(_t3_deal_type_opt, "recessed", 6, 3)
	r1.add_child(_t3_deal_type_opt)

	_t3_comm_opt = OptionButton.new()
	_t3_comm_opt.custom_minimum_size = Vector2(200, 26)
	_t3_comm_opt.clip_text = true
	DesignTokens.style_button(_t3_comm_opt, "recessed", 6, 3)
	r1.add_child(_t3_comm_opt)

	var r2 := HFlowContainer.new()
	r2.add_theme_constant_override("h_separation", 6)
	r2.add_theme_constant_override("v_separation", 5)
	cvb.add_child(r2)
	_t3_qty_spin = _add_labeled_spin(r2, "Объём/день", 1, 500, 15)
	_t3_price_spin = _add_labeled_spin(r2, "Цена у.е.", 1, 5000, 15)

	_t3_dur_opt = OptionButton.new()
	for d_lbl in ["30 дн.", "90 дн.", "180 дн.", "365 дн.", "Бессрочно"]:
		_t3_dur_opt.add_item(d_lbl)
	_t3_dur_opt.selected = 1
	DesignTokens.style_button(_t3_dur_opt, "recessed", 6, 3)
	r2.add_child(_t3_dur_opt)

	_t3_pay_opt = OptionButton.new()
	for p_lbl in ["Предоплата", "По доставке", "В кредит", "Физическим золотом"]:
		_t3_pay_opt.add_item(p_lbl)
	_t3_pay_opt.selected = 1
	DesignTokens.style_button(_t3_pay_opt, "recessed", 6, 3)
	r2.add_child(_t3_pay_opt)

	var r3 := HFlowContainer.new()
	r3.add_theme_constant_override("h_separation", 6)
	r3.add_theme_constant_override("v_separation", 5)
	cvb.add_child(r3)

	var blbl := Label.new()
	blbl.text = "Бартер:"
	DesignTokens.apply_ui(blbl, 10, "medium", DesignTokens.TEXT_SECONDARY)
	r3.add_child(blbl)

	_t3_barter_opt = OptionButton.new()
	_t3_barter_opt.custom_minimum_size = Vector2(180, 26)
	_t3_barter_opt.clip_text = true
	DesignTokens.style_button(_t3_barter_opt, "recessed", 6, 3)
	r3.add_child(_t3_barter_opt)

	_t3_risk_opt = OptionButton.new()
	_t3_risk_opt.add_item("Риск покупателя")
	_t3_risk_opt.add_item("Риск продавца")
	_t3_risk_opt.add_item("Застрахованный груз")
	DesignTokens.style_button(_t3_risk_opt, "recessed", 6, 3)
	r3.add_child(_t3_risk_opt)

	_t3_broker_opt = OptionButton.new()
	_t3_broker_opt.custom_minimum_size = Vector2(190, 26)
	_t3_broker_opt.clip_text = true
	DesignTokens.style_button(_t3_broker_opt, "recessed", 6, 3)
	r3.add_child(_t3_broker_opt)

	var send_offer_btn := Button.new()
	send_offer_btn.text = "Отправить предложение"
	send_offer_btn.icon = IconLibrary.get_icon("trade_route")
	DesignTokens.style_button(send_offer_btn, "amber", 10, 4)
	send_offer_btn.pressed.connect(_on_propose_trade_offer)
	r3.add_child(send_offer_btn)

	var off_card := _make_card(10, 8)
	vb.add_child(off_card)
	var ovb := VBoxContainer.new()
	ovb.add_theme_constant_override("separation", 4)
	off_card.add_child(ovb)
	ovb.add_child(_make_section_hdr("Переговоры и входящие предложения"))
	_t3_offers_box = VBoxContainer.new()
	_t3_offers_box.add_theme_constant_override("separation", 4)
	ovb.add_child(_t3_offers_box)

	var act_card := _make_card(10, 8)
	vb.add_child(act_card)
	var avb := VBoxContainer.new()
	avb.add_theme_constant_override("separation", 4)
	act_card.add_child(avb)
	avb.add_child(_make_section_hdr("Действующие контракты, маршруты и транзит"))
	_t3_contracts_box = VBoxContainer.new()
	_t3_contracts_box.add_theme_constant_override("separation", 4)
	avb.add_child(_t3_contracts_box)


func _on_propose_trade_offer() -> void:
	var pid := _opt_selected_id(_t3_partner_opt, _t3_partner_ids)
	var comm_id := _opt_selected_id(_t3_comm_opt, _t3_comm_ids)
	if pid <= 0 or comm_id <= 0:
		return
	var d_idx := _t3_deal_type_opt.selected
	var dur_map := [30, 90, 180, 365, 0]
	var dur_days: int = dur_map[clampi(_t3_dur_opt.selected, 0, 4)]
	var actor_is_seller := (d_idx != 0)
	var dtype := 0
	if d_idx == 2:
		dtype = 1
	elif d_idx == 3:
		dtype = 2
		comm_id = 127
	elif d_idx == 4:
		dtype = 3
	var barter_cid := _opt_selected_id(_t3_barter_opt, _t3_comm_ids)
	var broker_id := _opt_selected_id(_t3_broker_opt, _t3_broker_ids)
	GameBridge.submit_command({
		"action": "propose_trade_offer",
		"offer": {
			"target_id": pid,
			"actor_is_seller": actor_is_seller,
			"kind": dtype,
			"commodity_id": comm_id,
			"qty": int(_t3_qty_spin.value) * 100,
			"unit_price_cents": int(_t3_price_spin.value) * 100,
			"barter_commodity_id": barter_cid if dtype == 1 else 0,
			"barter_qty": int(_t3_qty_spin.value) * 100 if dtype == 1 else 0,
			"duration_days": dur_days,
			"pay_mode": _t3_pay_opt.selected,
			"incoterm": _t3_risk_opt.selected,
			"parallel_broker_id": broker_id,
		}
	})
	AudioSynth.play_click()


# =============================================================================
# TAB 4: FUNDS, DOMESTIC & EXTERNAL LOANS, RESERVES & CLEARING
# =============================================================================
func _build_tab4_finance_funds(vb: VBoxContainer) -> void:
	var res_card := _make_card(10, 8)
	vb.add_child(res_card)
	var rvb := VBoxContainer.new()
	rvb.add_theme_constant_override("separation", 6)
	res_card.add_child(rvb)
	rvb.add_child(_make_section_hdr("Единая структура резервов (Казна / Золото дома / За рубежом / Заморожено)"))

	_t4_reserves_lbl = Label.new()
	_t4_reserves_lbl.autowrap_mode = TextServer.AUTOWRAP_WORD
	DesignTokens.apply_mono(_t4_reserves_lbl, 11, true, DesignTokens.TEXT_PRIMARY)
	rvb.add_child(_t4_reserves_lbl)

	var drow := HFlowContainer.new()
	drow.add_theme_constant_override("h_separation", 6)
	drow.add_theme_constant_override("v_separation", 5)
	rvb.add_child(drow)
	_t4_hub_opt = OptionButton.new()
	_t4_hub_opt.custom_minimum_size = Vector2(185, 26)
	_t4_hub_opt.clip_text = true
	DesignTokens.style_button(_t4_hub_opt, "recessed", 6, 3)
	drow.add_child(_t4_hub_opt)

	_t4_dep_gold_chk = CheckBox.new()
	_t4_dep_gold_chk.text = "Слитки золота (Au)"
	DesignTokens.apply_ui(_t4_dep_gold_chk, 11, "medium", DesignTokens.ACCENT_AMBER)
	drow.add_child(_t4_dep_gold_chk)

	_t4_dep_amt_spin = _add_labeled_spin(drow, "Сумма / ед.", 10, 20000, 100)
	var b_dep := Button.new()
	b_dep.text = "Разместить за рубежом"
	b_dep.icon = IconLibrary.get_icon("gold_bar")
	DesignTokens.style_button(b_dep, "steel", 8, 4)
	b_dep.pressed.connect(func():
		var hid := _opt_selected_id(_t4_hub_opt, _t4_hub_ids)
		if hid > 0:
			GameBridge.submit_command({
				"action": "deposit_foreign_reserve",
				"custodian_id": hid,
				"is_gold": _t4_dep_gold_chk.button_pressed,
				"amount": int(_t4_dep_amt_spin.value) * 100,
			})
			AudioSynth.play_click()
	)
	drow.add_child(b_dep)

	_t4_clearing_opt = OptionButton.new()
	_t4_clearing_opt.add_item("Мировая расчётная сеть")
	_t4_clearing_opt.add_item("Альтернативная расчётная сеть")
	_t4_clearing_opt.add_item("Прямые расчёты золотом и бартером")
	DesignTokens.style_button(_t4_clearing_opt, "recessed", 6, 3)
	_t4_clearing_opt.item_selected.connect(func(i):
		GameBridge.submit_command({"action": "switch_clearing", "network_id": i + 1})
		AudioSynth.play_click()
	)
	drow.add_child(_t4_clearing_opt)

	_t4_deposits_box = VBoxContainer.new()
	_t4_deposits_box.add_theme_constant_override("separation", 3)
	rvb.add_child(_t4_deposits_box)

	var dom_card := _make_card(10, 8)
	vb.add_child(dom_card)
	var dmvb := VBoxContainer.new()
	dmvb.add_theme_constant_override("separation", 6)
	dom_card.add_child(dmvb)
	dmvb.add_child(_make_section_hdr("Внутренние кредиты и гособлигации"))

	_t4_dom_pool_lbl = Label.new()
	_t4_dom_pool_lbl.autowrap_mode = TextServer.AUTOWRAP_WORD
	DesignTokens.apply_mono(_t4_dom_pool_lbl, 11, true, DesignTokens.TEXT_PRIMARY)
	dmvb.add_child(_t4_dom_pool_lbl)

	var dm_row := HFlowContainer.new()
	dm_row.add_theme_constant_override("h_separation", 8)
	dm_row.add_theme_constant_override("v_separation", 5)
	dmvb.add_child(dm_row)
	_t4_dom_amt_spin = _add_labeled_spin(dm_row, "Займ у.е.", 50, 20000, 300)
	_t4_dom_term_opt = OptionButton.new()
	for tl in ["90 дн.", "180 дн.", "365 дн."]:
		_t4_dom_term_opt.add_item(tl)
	_t4_dom_term_opt.selected = 1
	DesignTokens.style_button(_t4_dom_term_opt, "recessed", 6, 3)
	dm_row.add_child(_t4_dom_term_opt)
	_t4_dom_mon_chk = CheckBox.new()
	_t4_dom_mon_chk.text = "Выкуп ЦБ (разгоняет инфляцию)"
	DesignTokens.apply_ui(_t4_dom_mon_chk, 11, "regular", DesignTokens.TEXT_SECONDARY)
	dm_row.add_child(_t4_dom_mon_chk)
	var b_dom := Button.new()
	b_dom.text = "Привлечь внутренний займ"
	b_dom.icon = IconLibrary.get_icon("loan")
	DesignTokens.style_button(b_dom, "amber", 8, 4)
	b_dom.pressed.connect(func():
		var terms := [90, 180, 365]
		GameBridge.submit_command({
			"action": "take_domestic_loan",
			"amount_cents": int(_t4_dom_amt_spin.value) * 100,
			"term_days": terms[clampi(_t4_dom_term_opt.selected, 0, 2)],
			"monetize_cb": _t4_dom_mon_chk.button_pressed,
		})
		AudioSynth.play_click()
	)
	dm_row.add_child(b_dom)

	var ext_card := _make_card(10, 8)
	vb.add_child(ext_card)
	var exvb := VBoxContainer.new()
	exvb.add_theme_constant_override("separation", 6)
	ext_card.add_child(exvb)
	exvb.add_child(_make_section_hdr("Внешние кредиты и займы"))

	var ex_row1 := HFlowContainer.new()
	ex_row1.add_theme_constant_override("h_separation", 6)
	ex_row1.add_theme_constant_override("v_separation", 5)
	exvb.add_child(ex_row1)
	_t4_ext_partner_opt = OptionButton.new()
	_t4_ext_partner_opt.custom_minimum_size = Vector2(185, 26)
	_t4_ext_partner_opt.clip_text = true
	DesignTokens.style_button(_t4_ext_partner_opt, "recessed", 6, 3)
	ex_row1.add_child(_t4_ext_partner_opt)

	_t4_ext_dir_opt = OptionButton.new()
	_t4_ext_dir_opt.add_item("Запросить кредит у страны")
	_t4_ext_dir_opt.add_item("Выдать кредит стране")
	DesignTokens.style_button(_t4_ext_dir_opt, "recessed", 6, 3)
	ex_row1.add_child(_t4_ext_dir_opt)

	_t4_ext_amt_spin = _add_labeled_spin(ex_row1, "Сумма у.е.", 50, 50000, 500)
	_t4_ext_rate_spin = _add_labeled_spin(ex_row1, "Ставка %", 0, 35, 7)

	var ex_row2 := HFlowContainer.new()
	ex_row2.add_theme_constant_override("h_separation", 6)
	ex_row2.add_theme_constant_override("v_separation", 5)
	exvb.add_child(ex_row2)
	_t4_ext_term_opt = OptionButton.new()
	for et in ["90 дн.", "180 дн.", "365 дн.", "730 дн."]:
		_t4_ext_term_opt.add_item(et)
	_t4_ext_term_opt.selected = 2
	DesignTokens.style_button(_t4_ext_term_opt, "recessed", 6, 3)
	ex_row2.add_child(_t4_ext_term_opt)

	_t4_ext_collat_opt = OptionButton.new()
	_t4_ext_collat_opt.add_item("Без залога")
	_t4_ext_collat_opt.add_item("Залог: золото на хранении")
	_t4_ext_collat_opt.add_item("Залог: дисконт на сырьё")
	DesignTokens.style_button(_t4_ext_collat_opt, "recessed", 6, 3)
	ex_row2.add_child(_t4_ext_collat_opt)

	var b_ext := Button.new()
	b_ext.text = "Отправить кредитное предложение"
	DesignTokens.style_button(b_ext, "steel", 8, 4)
	b_ext.pressed.connect(func():
		var pid := _opt_selected_id(_t4_ext_partner_opt, _t4_ext_partner_ids)
		if pid <= 0:
			return
		var my_cid := GameBridge.player_country_id
		var is_borrow := (_t4_ext_dir_opt.selected == 0)
		var terms := [90, 180, 365, 730]
		GameBridge.submit_command({
			"action": "propose_external_loan",
			"loan": {
				"lender_id": pid if is_borrow else my_cid,
				"borrower_id": my_cid if is_borrow else pid,
				"principal_cents": int(_t4_ext_amt_spin.value) * 100,
				"rate_bps": int(_t4_ext_rate_spin.value) * 100,
				"term_days": terms[clampi(_t4_ext_term_opt.selected, 0, 3)],
				"grace_days": 15,
				"collateral_kind": _t4_ext_collat_opt.selected,
				"collateral_amount": 500 if _t4_ext_collat_opt.selected == 1 else 0,
			}
		})
		AudioSynth.play_click()
	)
	ex_row2.add_child(b_ext)

	_t4_loans_box = VBoxContainer.new()
	_t4_loans_box.add_theme_constant_override("separation", 4)
	exvb.add_child(_t4_loans_box)

	var f_card := _make_card(10, 8)
	vb.add_child(f_card)
	var fvb := VBoxContainer.new()
	fvb.add_theme_constant_override("separation", 6)
	f_card.add_child(fvb)
	fvb.add_child(_make_section_hdr("Национальные, коалиционные и международные фонды"))

	var frow := HFlowContainer.new()
	frow.add_theme_constant_override("h_separation", 6)
	frow.add_theme_constant_override("v_separation", 5)
	fvb.add_child(frow)
	_t4_fund_name_edit = LineEdit.new()
	_t4_fund_name_edit.placeholder_text = "Название фонда..."
	_t4_fund_name_edit.custom_minimum_size = Vector2(180, 26)
	frow.add_child(_t4_fund_name_edit)

	_t4_fund_kind_opt = OptionButton.new()
	for fk in ["Суверенный резервный", "Фонд обороны", "Фонд восстановления", "Гуманитарный", "Фонд альянса"]:
		_t4_fund_kind_opt.add_item(fk)
	DesignTokens.style_button(_t4_fund_kind_opt, "recessed", 6, 3)
	frow.add_child(_t4_fund_kind_opt)

	_t4_fund_strat_opt = OptionButton.new()
	_t4_fund_strat_opt.add_item("Консервативная (золото дома)")
	_t4_fund_strat_opt.add_item("Доходная (зарубежные активы)")
	DesignTokens.style_button(_t4_fund_strat_opt, "recessed", 6, 3)
	frow.add_child(_t4_fund_strat_opt)

	var b_cfund := Button.new()
	b_cfund.text = "Учредить фонд"
	b_cfund.icon = IconLibrary.get_icon("fund")
	DesignTokens.style_button(b_cfund, "sage", 8, 4)
	b_cfund.pressed.connect(func():
		var fnm := _t4_fund_name_edit.text.strip_edges()
		if fnm == "":
			fnm = "Национальный фонд"
		var hub_id := _opt_selected_id(_t4_hub_opt, _t4_hub_ids)
		GameBridge.submit_command({
			"action": "create_fund",
			"name": fnm,
			"kind": _t4_fund_kind_opt.selected,
			"strategy": _t4_fund_strat_opt.selected,
			"custodian_hub_id": hub_id,
			"auto_bps": 600,
			"voting_mode": 0,
		})
		AudioSynth.play_click()
	)
	frow.add_child(b_cfund)

	_t4_funds_box = VBoxContainer.new()
	_t4_funds_box.add_theme_constant_override("separation", 4)
	fvb.add_child(_t4_funds_box)


# =============================================================================
# TAB 5: SANCTIONS, ASSET FREEZE, CONFISCATION & PARALLEL IMPORT
# =============================================================================
func _build_tab5_sanctions_freeze(vb: VBoxContainer) -> void:
	var s_card := _make_card(10, 8)
	vb.add_child(s_card)
	var svb := VBoxContainer.new()
	svb.add_theme_constant_override("separation", 6)
	s_card.add_child(svb)
	svb.add_child(_make_section_hdr("Конструктор санкционного пакета и контрсанкций"))

	var srow := HFlowContainer.new()
	srow.add_theme_constant_override("h_separation", 8)
	srow.add_theme_constant_override("v_separation", 5)
	svb.add_child(srow)
	_t5_target_opt = OptionButton.new()
	_t5_target_opt.custom_minimum_size = Vector2(220, 28)
	_t5_target_opt.clip_text = true
	DesignTokens.style_button(_t5_target_opt, "recessed", 6, 3)
	srow.add_child(_t5_target_opt)

	var b_imp := Button.new()
	b_imp.text = "Ввести пакет санкций"
	b_imp.icon = IconLibrary.get_icon("sanctions")
	DesignTokens.style_button(b_imp, "danger", 10, 4)
	b_imp.pressed.connect(_on_impose_sanctions)
	srow.add_child(b_imp)

	var b_lift := Button.new()
	b_lift.text = "Снять санкции"
	DesignTokens.style_button(b_lift, "normal", 8, 4)
	b_lift.pressed.connect(func():
		var tid := _opt_selected_id(_t5_target_opt, _t5_target_ids)
		if tid > 0:
			GameBridge.submit_command({"action": "lift_sanctions", "target_id": tid})
			AudioSynth.play_click()
	)
	srow.add_child(b_lift)

	var cflow := HFlowContainer.new()
	cflow.add_theme_constant_override("h_separation", 12)
	cflow.add_theme_constant_override("v_separation", 4)
	svb.add_child(cflow)

	_t5_chk_freeze = _add_chk(cflow, "Заморозка резервов и золота", true)
	_t5_chk_tech = _add_chk(cflow, "Эмбарго на технологии и РЗМ", true)
	_t5_chk_strat = _add_chk(cflow, "Эмбарго на Ti / Pd / уран / оружие", false)
	_t5_chk_fuel = _add_chk(cflow, "Эмбарго / потолок на топливо", false)
	_t5_chk_clear = _add_chk(cflow, "Отключение от клиринга", false)
	_t5_chk_transit = _add_chk(cflow, "Закрытие транзита и портов", false)
	_t5_chk_sec = _add_chk(cflow, "Вторичные санкции против посредников", false)
	_t5_chk_counter = _add_chk(cflow, "Зеркальные контрсанкции", false)
	_t5_chk_goldpay = _add_chk(cflow, "Оплата только золотом / бартером", false)

	var fb_card := _make_card(10, 8)
	vb.add_child(fb_card)
	var fbvb := VBoxContainer.new()
	fbvb.add_theme_constant_override("separation", 6)
	fb_card.add_child(fbvb)

	var fb_hdr := HFlowContainer.new()
	fb_hdr.add_theme_constant_override("h_separation", 8)
	fb_hdr.add_theme_constant_override("v_separation", 4)
	fbvb.add_child(fb_hdr)
	fb_hdr.add_child(_make_section_hdr("Замороженные активы в нашей юрисдикции", DesignTokens.ACCENT_AMBER))
	var b_lbl := Label.new()
	b_lbl.text = "Получатель процентов:"
	DesignTokens.apply_ui(b_lbl, 10, "medium", DesignTokens.TEXT_SECONDARY)
	fb_hdr.add_child(b_lbl)
	_t5_benef_opt = OptionButton.new()
	_t5_benef_opt.custom_minimum_size = Vector2(180, 24)
	_t5_benef_opt.clip_text = true
	DesignTokens.style_button(_t5_benef_opt, "recessed", 6, 2)
	fb_hdr.add_child(_t5_benef_opt)

	_t5_frozen_by_me_box = VBoxContainer.new()
	_t5_frozen_by_me_box.add_theme_constant_override("separation", 4)
	fbvb.add_child(_t5_frozen_by_me_box)

	var fm_card := _make_card(10, 8)
	vb.add_child(fm_card)
	var fmvb := VBoxContainer.new()
	fmvb.add_theme_constant_override("separation", 5)
	fm_card.add_child(fmvb)
	fmvb.add_child(_make_section_hdr("Наши замороженные активы за рубежом"))
	_t5_frozen_mine_box = VBoxContainer.new()
	_t5_frozen_mine_box.add_theme_constant_override("separation", 3)
	fmvb.add_child(_t5_frozen_mine_box)

	fmvb.add_child(_make_section_hdr("Действующие пакеты санкций и мониторинг параллельного импорта"))
	_t5_sanctions_box = VBoxContainer.new()
	_t5_sanctions_box.add_theme_constant_override("separation", 3)
	fmvb.add_child(_t5_sanctions_box)
	_t5_parallel_box = VBoxContainer.new()
	_t5_parallel_box.add_theme_constant_override("separation", 3)
	fmvb.add_child(_t5_parallel_box)


func _on_impose_sanctions() -> void:
	var tid := _opt_selected_id(_t5_target_opt, _t5_target_ids)
	if tid <= 0:
		return
	var flags := 0
	if _t5_chk_freeze.button_pressed: flags |= 0x01
	if _t5_chk_tech.button_pressed: flags |= 0x02
	if _t5_chk_strat.button_pressed: flags |= 0x04
	if _t5_chk_fuel.button_pressed: flags |= 0x08
	if _t5_chk_clear.button_pressed: flags |= 0x10
	if _t5_chk_transit.button_pressed: flags |= 0x20
	if _t5_chk_sec.button_pressed: flags |= 0x40
	if flags == 0:
		flags = 0x01
	GameBridge.submit_command({
		"action": "impose_sanctions",
		"target_id": tid,
		"flags": flags,
		"is_counter": _t5_chk_counter.button_pressed,
		"require_gold": _t5_chk_goldpay.button_pressed,
	})
	AudioSynth.play_click()


# =============================================================================
# DROPDOWN & DATA REFRESH HELPERS
# =============================================================================
func _add_labeled_spin(parent: Control, lbl_txt: String, min_v: int, max_v: int, val: int) -> SpinBox:
	var hb := HBoxContainer.new()
	hb.add_theme_constant_override("separation", 4)
	parent.add_child(hb)
	var lb := Label.new()
	lb.text = lbl_txt
	DesignTokens.apply_ui(lb, 10, "medium", DesignTokens.TEXT_SECONDARY)
	hb.add_child(lb)
	var sp := SpinBox.new()
	sp.min_value = min_v
	sp.max_value = max_v
	sp.value = val
	sp.custom_minimum_size = Vector2(72, 26)
	hb.add_child(sp)
	return sp


func _add_chk(parent: Control, txt: String, def_on: bool) -> CheckBox:
	var c := CheckBox.new()
	c.text = txt
	c.button_pressed = def_on
	DesignTokens.apply_ui(c, 11, "regular", DesignTokens.TEXT_PRIMARY)
	parent.add_child(c)
	return c


func _opt_selected_id(opt: OptionButton, ids: Array[int]) -> int:
	if opt == null or opt.selected < 0 or opt.selected >= ids.size():
		return 0
	return ids[opt.selected]


func _populate_commodity_dropdowns() -> void:
	if _t3_comm_opt == null:
		return
	_t3_comm_opt.clear()
	_t3_barter_opt.clear()
	_t2_ban_comm_opt.clear()
	_t3_comm_ids.clear()
	_t2_ban_comm_ids.clear()

	for cid in STRATEGIC_CORE_IDS:
		if not _pt_by_id.has(cid):
			continue
		var e: Dictionary = _pt_by_id[cid]
		var lbl := "%s — %s" % [str(e.get("symbol", "")), str(e.get("name_ru", ""))]
		_t3_comm_opt.add_item(lbl)
		_t3_barter_opt.add_item(lbl)
		_t2_ban_comm_opt.add_item(lbl)
		_t3_comm_ids.append(cid)
		_t2_ban_comm_ids.append(cid)
	for entry in _pt_catalog:
		var cid := int(entry.get("id", 0))
		if cid in STRATEGIC_CORE_IDS or int(entry.get("tier", 3)) == 3:
			continue
		var lbl := "%s — %s" % [str(entry.get("symbol", "")), str(entry.get("name_ru", ""))]
		_t3_comm_opt.add_item(lbl)
		_t3_barter_opt.add_item(lbl)
		_t2_ban_comm_opt.add_item(lbl)
		_t3_comm_ids.append(cid)
		_t2_ban_comm_ids.append(cid)


func _populate_country_dropdowns() -> void:
	if GameBridge.sim == null:
		return
	var my_cid := GameBridge.player_country_id
	var all_c: Array = GameBridge.sim.call("get_all_countries_summary")
	var items: Array = []
	for c in all_c:
		if c is Dictionary and bool(c.get("alive", true)) and int(c.get("id", 0)) != my_cid:
			items.append(c)
	items.sort_custom(func(a, b): return float(a.get("gdp", 0.0)) > float(b.get("gdp", 0.0)))

	var fill_opt := func(opt: OptionButton, arr_ids: Array[int], include_none: bool, none_lbl: String):
		if opt == null or opt.get_popup().visible:
			return
		var prev_id := _opt_selected_id(opt, arr_ids)
		opt.clear()
		arr_ids.clear()
		if include_none:
			opt.add_item(none_lbl)
			arr_ids.append(0)
		for idx_i in range(items.size()):
			var cd: Dictionary = items[idx_i]
			var cid := int(cd.get("id", 0))
			opt.add_item("%s (%s)" % [str(cd.get("name", "")), str(cd.get("iso", ""))])
			arr_ids.append(cid)
			if cid == prev_id:
				opt.selected = arr_ids.size() - 1

	fill_opt.call(_t2_partner_opt, _t2_partner_ids, false, "")
	fill_opt.call(_t3_partner_opt, _t3_partner_ids, false, "")
	fill_opt.call(_t3_broker_opt, _t3_broker_ids, true, "Прямая доставка (без посредника)")
	fill_opt.call(_t4_hub_opt, _t4_hub_ids, false, "")
	fill_opt.call(_t4_ext_partner_opt, _t4_ext_partner_ids, false, "")
	fill_opt.call(_t5_target_opt, _t5_target_ids, false, "")
	fill_opt.call(_t5_benef_opt, _t5_benef_ids, true, "Фонд восстановления ООН")


func _refresh_active_tab() -> void:
	if not visible or GameBridge.sim == null or not GameBridge.sim.call("is_initialized"):
		return
	match _active_tab:
		0: _refresh_tab0_key_resources()
		1: _refresh_tab1_periodic()
		2: _refresh_tab2()
		3: _refresh_tab3()
		4: _refresh_tab4()
		5: _refresh_tab5()


func _load_economy_cache(cid: int) -> Dictionary:
	var snap: Dictionary = GameBridge.sim.call("get_country_economy_snapshot", cid)
	if snap.is_empty():
		return {}
	var stocks_arr: PackedInt64Array = snap.get("stocks", PackedInt64Array())
	var prods_arr: PackedInt64Array = snap.get("daily_prod", PackedInt64Array())
	var conss_arr: PackedInt64Array = snap.get("daily_cons", PackedInt64Array())
	var nets_arr: PackedInt64Array = snap.get("daily_net", PackedInt64Array())
	var prices_arr: PackedInt64Array = snap.get("spot_prices", PackedInt64Array())
	var gres_arr: PackedInt64Array = snap.get("global_reserves", PackedInt64Array())
	var def_arr: PackedInt32Array = snap.get("deficits", PackedInt32Array())
	_cached_by_k.clear()
	for k in range(1, mini(128, stocks_arr.size())):
		_cached_by_k[k] = {
			"stock": int(stocks_arr[k]),
			"prod": int(prods_arr[k]) if k < prods_arr.size() else 0,
			"cons": int(conss_arr[k]) if k < conss_arr.size() else 0,
			"net": int(nets_arr[k]) if k < nets_arr.size() else 0,
			"spot_price_cents": int(prices_arr[k]) if k < prices_arr.size() else 100,
			"global_reserves": int(gres_arr[k]) if k < gres_arr.size() else 0,
			"deficit_flag": int(def_arr[k]) if k < def_arr.size() else 0,
		}
	return snap


func _refresh_tab0_key_resources() -> void:
	var cid := GameBridge.player_country_id
	var snap := _load_economy_cache(cid)
	if snap.is_empty():
		return

	var tr_c := int(snap.get("treasury_cents", 0))
	var net_c := int(snap.get("daily_net_cents", 0))
	var inf_bps := int(snap.get("inflation_bps", 250))
	var rating := str(snap.get("rating_grade", "A"))
	var dom_debt := int(snap.get("domestic_debt_cents", 0))
	var g_home := int(snap.get("gold_home_qty", 0))
	var g_for := int(snap.get("gold_foreign_qty", 0))
	var g_frz := int(snap.get("gold_frozen_qty", 0))
	var union_cur_suffix := ""
	if bool(snap.get("union_currency_active", false)):
		var uc_code := str(snap.get("union_currency_code", ""))
		var uc_name := str(snap.get("union_currency_name", ""))
		var uc_disc := int(snap.get("union_currency_fx_discount_pct", 50))
		var uc_eff := int(snap.get("union_currency_trade_bonus_pct", 3))
		union_cur_suffix = "\nЕдиная валюта союза (%s): %s (%s) — скидка -%d%% на расчётные комиссии союза, +%d%% к торговой эффективности" % [
			str(snap.get("union_name", "")), uc_name if uc_name != "" else uc_code, uc_code, uc_disc, uc_eff
		]
	_t0_summary_lbl.text = "Казна: %s (%s%s/д)  |  Золото (дом/заруб/замор): %.1f / %.1f / %.1f  |  Инфляция: %.1f%%  |  Рейтинг: %s  |  Внутр. долг: %s%s" % [
		_fmt_money(tr_c), "+" if net_c >= 0 else "", _fmt_money(net_c),
		float(g_home) / 100.0, float(g_for) / 100.0, float(g_frz) / 100.0,
		float(inf_bps) / 100.0, rating, _fmt_money(dom_debt), union_cur_suffix
	]

	var strip: Dictionary = GameBridge.sim.call("get_resource_strip_snapshot", cid) if GameBridge.sim.has_method("get_resource_strip_snapshot") else {}
	var fuel_def := bool(strip.get("fuel_deficit_active", false))
	if fuel_def:
		_t0_alerts_lbl.text = "Дефицит топлива: техника -%d%% скорости, -%d%% боеспособности, авиация ограничена!" % [
			int(strip.get("fuel_speed_pen_pct", 55)), int(strip.get("fuel_combat_pen_pct", 40))
		]
		_t0_alerts_lbl.add_theme_color_override("font_color", DesignTokens.ACCENT_RED)
	else:
		_t0_alerts_lbl.text = "Топливный баланс и ключевые цепочки снабжения работают в штатном режиме."
		_t0_alerts_lbl.add_theme_color_override("font_color", DesignTokens.ACCENT_GREEN)

	if _t0_fiscal_synced_cid != cid:
		_t0_fiscal_synced_cid = cid
		_t0_tax_spin.value = int(snap.get("tax_rate_pct", 22))
		_t0_mil_spin.value = int(snap.get("mil_budget_pct", 18))
		_t0_soc_spin.value = int(snap.get("social_budget_pct", 14))
		_t0_inf_spin.value = int(snap.get("infra_rd_budget_pct", 12))
		_t0_sub_spin.value = int(snap.get("subsidy_pct", 8))
		_t0_auto_imp_chk.button_pressed = bool(snap.get("auto_import_deficit", true))
		_update_budget_forecast_lbl()

	# Rebuild 10 Key Resource Cards cleanly
	for ch in _t0_key_grid.get_children():
		_t0_key_grid.remove_child(ch)
		ch.queue_free()

	var items: Array = strip.get("items", [])
	for it in items:
		var k := int(it.get("id", 0))
		var stock_r := int(it.get("stock", 0))
		var cap_r := maxi(100, int(it.get("storage_cap", 10000)))
		var prod_r := int(it.get("daily_prod", 0))
		var cons_r := int(it.get("daily_cons", 0))
		var army_r := int(it.get("daily_army_cons", 0))
		var ind_r := int(it.get("daily_ind_cons", 0))
		var tr_r := int(it.get("daily_trade_net", 0))
		var aid_r := int(it.get("daily_aid_net", 0))
		var net_r := int(it.get("daily_net", 0))
		var days_left := int(it.get("days_left", -1))
		var def_f := int(it.get("deficit_flag", 0))
		var critical := (def_f >= 2) or (k == 120 and stock_r < 100)
		var low := (not critical) and ((days_left >= 0 and days_left < 14) or def_f == 1)
		var is_sel := (k == _selected_comm_id)

		var brd := DesignTokens.ACCENT_AMBER if is_sel else (DesignTokens.ACCENT_RED if critical else (DesignTokens.ACCENT_AMBER if low else DesignTokens.BORDER_GRID))
		var bg := DesignTokens.BG_RED_DIM if critical else (DesignTokens.BG_AMBER_DIM if is_sel else DesignTokens.BG_RECESSED)

		var pc := PanelContainer.new()
		pc.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		pc.mouse_default_cursor_shape = Control.CURSOR_POINTING_HAND
		pc.add_theme_stylebox_override("panel", DesignTokens.make_flat_edges(bg, brd, 3 if (is_sel or critical) else 1, 1, 1, 1, 1, 9, 6))
		var days_s := ("хватит на %d дн." % days_left) if days_left >= 0 else "запас стабилен"
		if k == 123:
			var fb_base := int(strip.get("food_base_prod", 0))
			var fb_farm := int(strip.get("food_farm_prod", 0))
			var fb_civ := int(strip.get("food_civ_cons", 0))
			var fb_army := int(strip.get("food_army_cons", 0))
			var fb_ind := int(strip.get("food_ind_cons", 0))
			var farms_n := int(strip.get("farms_total", 0))
			pc.tooltip_text = "%s\nБазовое / регионы: +%s/д\nАгрокомплексы (%d шт.): +%s/д\nИмпорт / Экспорт: %s%s/д\nСоюзная помощь: %s%s/д\nПотребление гражданских: -%s/д\nПотребление армии: -%s/д\nПереработка в товары (излишек): -%s/д\nИтого/день: %s%s/д\nСклад: %s / %s\nПрогноз: %s" % [
				str(it.get("name_ru", "Продовольствие")), _fmt_qty(fb_base), farms_n, _fmt_qty(fb_farm),
				"+" if tr_r >= 0 else "", _fmt_qty(tr_r),
				"+" if aid_r >= 0 else "", _fmt_qty(aid_r),
				_fmt_qty(fb_civ), _fmt_qty(fb_army), _fmt_qty(fb_ind),
				"+" if net_r >= 0 else "", _fmt_qty(net_r),
				_fmt_qty(stock_r), _fmt_qty(cap_r), days_s,
			]
		else:
			pc.tooltip_text = "%s\nДобыча: +%s/д\nКонтракты: %s%s/д\nСоюзная помощь: %s%s/д\nРасход армии: -%s/д\nРасход заводов: -%s/д\nИтого: %s%s/д\nСклад: %s / %s\nПрогноз: %s" % [
				str(it.get("name_ru", "")), _fmt_qty(prod_r),
				"+" if tr_r >= 0 else "", _fmt_qty(tr_r),
				"+" if aid_r >= 0 else "", _fmt_qty(aid_r),
				_fmt_qty(army_r), _fmt_qty(ind_r),
				"+" if net_r >= 0 else "", _fmt_qty(net_r),
				_fmt_qty(stock_r), _fmt_qty(cap_r), days_s,
			]
		var k_cap := k
		pc.gui_input.connect(func(ev: InputEvent):
			if ev is InputEventMouseButton and (ev as InputEventMouseButton).button_index == MOUSE_BUTTON_LEFT and (ev as InputEventMouseButton).pressed:
				_selected_comm_id = k_cap
				_refresh_tab0_key_resources()
				AudioSynth.play_click()
		)
		_t0_key_grid.add_child(pc)

		var cvb := VBoxContainer.new()
		cvb.mouse_filter = Control.MOUSE_FILTER_IGNORE
		cvb.add_theme_constant_override("separation", 3)
		pc.add_child(cvb)

		var top_r := HBoxContainer.new()
		top_r.mouse_filter = Control.MOUSE_FILTER_IGNORE
		top_r.add_theme_constant_override("separation", 6)
		cvb.add_child(top_r)

		var ic := TextureRect.new()
		ic.mouse_filter = Control.MOUSE_FILTER_IGNORE
		ic.texture = IconLibrary.get_icon(str(it.get("icon", "coins")))
		ic.custom_minimum_size = Vector2(16, 16)
		ic.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
		ic.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
		ic.modulate = DesignTokens.ACCENT_RED if critical else (DesignTokens.ACCENT_AMBER if (low or is_sel) else DesignTokens.TEXT_PRIMARY)
		top_r.add_child(ic)

		var nl := Label.new()
		nl.mouse_filter = Control.MOUSE_FILTER_IGNORE
		nl.text = str(it.get("name_ru", ""))
		nl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		nl.clip_text = true
		DesignTokens.apply_ui(nl, 11, "semibold", DesignTokens.TEXT_BRIGHT if is_sel else DesignTokens.TEXT_PRIMARY)
		top_r.add_child(nl)

		var net_l := Label.new()
		net_l.mouse_filter = Control.MOUSE_FILTER_IGNORE
		net_l.text = "%s%s/д" % ["+" if net_r >= 0 else "", _fmt_qty(net_r)]
		var ncol := DesignTokens.ACCENT_RED if net_r < 0 else (DesignTokens.ACCENT_GREEN if net_r > 0 else DesignTokens.TEXT_SECONDARY)
		DesignTokens.apply_mono(net_l, 11, true, ncol)
		top_r.add_child(net_l)

		var mid_l := Label.new()
		mid_l.mouse_filter = Control.MOUSE_FILTER_IGNORE
		mid_l.clip_text = true
		mid_l.text = "Запас: %s / %s  |  +%s / -%s  |  %s" % [
			_fmt_qty(stock_r), _fmt_qty(cap_r), _fmt_qty(prod_r), _fmt_qty(cons_r), days_s
		]
		DesignTokens.apply_mono(mid_l, 9, false, DesignTokens.ACCENT_RED if critical else (DesignTokens.ACCENT_AMBER if low else DesignTokens.TEXT_SECONDARY))
		cvb.add_child(mid_l)

		var bar := ProgressBar.new()
		bar.mouse_filter = Control.MOUSE_FILTER_IGNORE
		bar.min_value = 0.0
		bar.max_value = float(cap_r)
		bar.value = clampf(float(stock_r), 0.0, float(cap_r))
		bar.show_percentage = false
		bar.custom_minimum_size = Vector2(0, 5)
		bar.add_theme_stylebox_override("background", DesignTokens.make_flat(DesignTokens.BG_BASE, DesignTokens.BORDER_GRID, 0, 1, 0, 0))
		var bcol := DesignTokens.ACCENT_RED if critical else (DesignTokens.ACCENT_AMBER if low else DesignTokens.ACCENT_GREEN)
		bar.add_theme_stylebox_override("fill", DesignTokens.make_flat(bcol, bcol, 0, 0, 0, 0))
		cvb.add_child(bar)

	_refresh_t0_trade_bar()


func _refresh_t0_trade_bar() -> void:
	if _t0_trade_title == null or not _pt_by_id.has(_selected_comm_id):
		return
	var e: Dictionary = _pt_by_id[_selected_comm_id]
	var sd: Dictionary = _cached_by_k.get(_selected_comm_id, {})
	var pr_c := int(sd.get("spot_price_cents", e.get("base_price_cents", 100)))
	var st_r := int(sd.get("stock", 0))
	var net_r := int(sd.get("net", 0))
	var tier := int(e.get("tier", 0))
	_t0_trade_title.text = "Быстрая торговля: %s (%s)" % [str(e.get("name_ru", "")), str(e.get("symbol", ""))]
	_t0_trade_meta.text = "Наш запас: %s ед.  |  Баланс: %s%s/д  |  Цена рынка: %s у.е./ед." % [
		_fmt_qty(st_r), "+" if net_r >= 0 else "", _fmt_qty(net_r), _fmt_money(pr_c)
	]
	_t0_buy_btn.disabled = (tier == 3)
	_t0_sell_btn.disabled = (tier == 3 or st_r <= 0)
	_update_t0_trade_btn_labels()


func _refresh_tab1_periodic() -> void:
	var cid := GameBridge.player_country_id
	if _load_economy_cache(cid).is_empty():
		return

	for k in _t1_pt_cells.keys():
		var btn: Button = _t1_pt_cells[k]
		var entry: Dictionary = _pt_by_id.get(k, {})
		var tier := int(entry.get("tier", 3))
		var st_d: Dictionary = _cached_by_k.get(k, {})
		var qty := int(st_d.get("stock", 0))
		var net_q := int(st_d.get("net", 0))
		var dflag := int(st_d.get("deficit_flag", 0))
		var variant := "recessed"
		if k == _selected_comm_id:
			variant = "amber"
		elif tier == 3:
			variant = "recessed"
		elif dflag == 2 or (net_q < 0 and qty < 500):
			variant = "danger"
		elif net_q > 0 and qty > 0:
			variant = "sage"
		elif qty > 0:
			variant = "normal"
		DesignTokens.style_button(btn, variant, 1, 1)
		btn.modulate = Color(0.55, 0.56, 0.52, 0.8) if tier == 3 else Color.WHITE

	_refresh_tab1_detail(_cached_by_k)

	for ch in _t1_stock_list.get_children():
		ch.queue_free()
	var filter_ids: Array = []
	match _res_filter:
		"strategic": filter_ids = STRATEGIC_CORE_IDS
		"precious": filter_ids = PRECIOUS_IDS
		"ferrous": filter_ids = FERROUS_ALLOY_IDS
		"vpk": filter_ids = NONFERROUS_VPK_IDS
		"ree_nuc": filter_ids = REE_NUCLEAR_IDS
		_:
			for i in range(1, 128):
				filter_ids.append(i)

	var shown := 0
	for k in filter_ids:
		if not _pt_by_id.has(k):
			continue
		var entry: Dictionary = _pt_by_id[k]
		if _res_filter == "all118" and shown >= 45 and not _cached_by_k.has(k):
			continue
		var sd: Dictionary = _cached_by_k.get(k, {})
		var row := HBoxContainer.new()
		row.add_theme_constant_override("separation", 8)
		_t1_stock_list.add_child(row)

		var b_sel := Button.new()
		b_sel.text = "%s  %s" % [str(entry.get("symbol", "")), str(entry.get("name_ru", ""))]
		b_sel.alignment = HORIZONTAL_ALIGNMENT_LEFT
		b_sel.custom_minimum_size = Vector2(180, 24)
		b_sel.clip_text = true
		DesignTokens.style_button(b_sel, "amber" if k == _selected_comm_id else "ghost", 6, 2)
		var k_cap: int = int(k)
		b_sel.pressed.connect(func():
			_selected_comm_id = k_cap
			_refresh_tab1_periodic()
		)
		row.add_child(b_sel)

		var q_s := int(sd.get("stock", 0))
		var p_s := int(sd.get("prod", 0))
		var c_s := int(sd.get("cons", 0))
		var n_s := int(sd.get("net", 0))
		var pr_c := int(sd.get("spot_price_cents", entry.get("base_price_cents", 100)))
		var lbl := Label.new()
		lbl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		lbl.clip_text = true
		lbl.text = "Запас: %s  |  +%s / -%s  |  %s%s/д  |  Цена: %s" % [
			_fmt_qty(q_s), _fmt_qty(p_s), _fmt_qty(c_s), "+" if n_s >= 0 else "", _fmt_qty(n_s), _fmt_money(pr_c)
		]
		var col := DesignTokens.ACCENT_GREEN if n_s > 0 else (DesignTokens.ACCENT_RED if n_s < 0 else DesignTokens.TEXT_SECONDARY)
		DesignTokens.apply_mono(lbl, 10, false, col)
		row.add_child(lbl)
		shown += 1


func _refresh_tab1_detail(by_k: Dictionary = {}) -> void:
	if _t1_detail_title == null or not _pt_by_id.has(_selected_comm_id):
		return
	var e: Dictionary = _pt_by_id[_selected_comm_id]
	var tier := int(e.get("tier", 3))
	var sd: Dictionary = by_k.get(_selected_comm_id, {})
	_t1_detail_title.text = "№%d  %s — %s" % [int(e.get("id", _selected_comm_id)), str(e.get("symbol", "")), str(e.get("name_ru", ""))]
	var rad_s := "  |  Радиоактивен" if bool(e.get("is_radioactive", false)) else ""
	_t1_detail_meta.text = "Категория рынка: %s%s  |  Период: %d  |  Группа: %d" % [
		_tier_ru(tier), rad_s, int(e.get("period", 0)), int(e.get("group", 0))
	]
	if tier == 3:
		_t1_detail_nums.text = "Синтетический короткоживущий элемент — не добывается в шахтах и не торгуется на рынке."
		_t1_detail_buy_btn.disabled = true
		_t1_detail_sell_btn.disabled = true
	else:
		var pr_c := int(sd.get("spot_price_cents", e.get("base_price_cents", 100)))
		var g_res := int(sd.get("global_reserves", 0))
		_t1_detail_nums.text = "Наш запас: %s  |  Баланс: %s%s/д  |  Мировая цена: %s у.е.  |  Мировые запасы: %s" % [
			_fmt_qty(int(sd.get("stock", 0))),
			"+" if int(sd.get("net", 0)) >= 0 else "",
			_fmt_qty(int(sd.get("net", 0))),
			_fmt_money(pr_c),
			_fmt_qty(g_res),
		]
		_t1_detail_buy_btn.disabled = false
		_t1_detail_sell_btn.disabled = (int(sd.get("stock", 0)) <= 0)
	var rec := str(e.get("recipe_ru", ""))
	var role := str(e.get("role_ru", ""))
	_t1_detail_role.text = ("Цепочка: %s  |  " % rec if rec != "" else "") + role


func _refresh_tab2() -> void:
	var cid := GameBridge.player_country_id
	var snap: Dictionary = GameBridge.sim.call("get_world_market_snapshot", cid)
	if snap.is_empty():
		return
	var plvl := int(snap.get("pipeline_level", 1))
	_t2_pipe_lbl.text = "Трубопроводы и ж/д: Ур. %d  |  Баз. пошлина: %.1f%%  |  Транзит: %.1f%%" % [
		plvl, float(int(snap.get("base_tariff_bps", 500))) / 100.0, float(int(snap.get("transit_fee_bps", 300))) / 100.0
	]

	for ch in _t2_cu_list.get_children():
		ch.queue_free()
	var my_cu_id := int(snap.get("my_customs_union_id", 0))
	for u in snap.get("customs_unions", []):
		var uhb := HBoxContainer.new()
		uhb.add_theme_constant_override("separation", 6)
		_t2_cu_list.add_child(uhb)
		var ul := Label.new()
		ul.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		ul.clip_text = true
		ul.text = "Таможенный союз «%s» — участников: %d, внешний тариф: %.1f%%" % [
			str(u.get("name", "")), int(u.get("member_count", 0)), float(int(u.get("external_tariff_bps", 1200))) / 100.0
		]
		DesignTokens.apply_ui(ul, 11, "medium", DesignTokens.ACCENT_BLUE)
		uhb.add_child(ul)
		var uid := int(u.get("id", 0))
		if uid != my_cu_id:
			var jb := Button.new()
			jb.text = "Вступить"
			DesignTokens.style_button(jb, "steel", 8, 2)
			jb.pressed.connect(func():
				GameBridge.submit_command({"action": "customs_union", "name": "", "join_union_id": uid, "ext_tariff_bps": 1200})
			)
			uhb.add_child(jb)

	for ch in _t2_market_list.get_children():
		ch.queue_free()
	var cat_mode := _t2_cat_opt.selected
	var q_txt := _t2_search_edit.text.strip_edges().to_lower()
	var items: Array = snap.get("items", [])
	var shown := 0
	for it in items:
		var k := int(it.get("id", 0))
		if cat_mode == 0 and not (k in STRATEGIC_CORE_IDS):
			continue
		if cat_mode == 1 and not (k in PRECIOUS_IDS):
			continue
		var nm := str(it.get("name_ru", ""))
		var sym := str(it.get("symbol", ""))
		if q_txt != "" and not nm.to_lower().contains(q_txt) and not sym.to_lower().contains(q_txt):
			continue
		if shown >= 45:
			break
		var row := HBoxContainer.new()
		row.add_theme_constant_override("separation", 6)
		_t2_market_list.add_child(row)

		var l_nm := Label.new()
		l_nm.text = "%s  %s" % [sym, nm]
		l_nm.custom_minimum_size = Vector2(150, 0)
		l_nm.clip_text = true
		DesignTokens.apply_ui(l_nm, 11, "semibold", DesignTokens.TEXT_PRIMARY)
		row.add_child(l_nm)

		var pct := float(it.get("pct_change", 0.0))
		var l_pr := Label.new()
		l_pr.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		l_pr.clip_text = true
		l_pr.text = "Цена: %s (%s%.1f%%)  |  Предлож./Спрос: %s / %s  |  Запас: %s" % [
			_fmt_money(int(it.get("price_cents", 100))),
			"+" if pct >= 0.0 else "", pct,
			_fmt_qty(int(it.get("supply", 0))),
			_fmt_qty(int(it.get("demand", 0))),
			_fmt_qty(int(it.get("my_stock", 0))),
		]
		var pcol := DesignTokens.ACCENT_RED if pct > 1.5 else (DesignTokens.ACCENT_GREEN if pct < -1.5 else DesignTokens.TEXT_PRIMARY)
		DesignTokens.apply_mono(l_pr, 10, false, pcol)
		row.add_child(l_pr)

		var k_cap: int = int(k)
		var b_buy := Button.new()
		b_buy.text = "+25"
		b_buy.tooltip_text = "Купить 25 ед. на спотовом рынке"
		DesignTokens.style_button(b_buy, "sage", 7, 2)
		b_buy.pressed.connect(func():
			GameBridge.submit_command({"action": "spot_trade", "commodity_id": k_cap, "qty_units": 2500, "is_buy": true})
		)
		row.add_child(b_buy)

		var b_sell := Button.new()
		b_sell.text = "-25"
		b_sell.tooltip_text = "Продать 25 ед. на спотовом рынке"
		DesignTokens.style_button(b_sell, "amber", 7, 2)
		b_sell.pressed.connect(func():
			GameBridge.submit_command({"action": "spot_trade", "commodity_id": k_cap, "qty_units": 2500, "is_buy": false})
		)
		row.add_child(b_sell)
		shown += 1


func _refresh_tab3() -> void:
	var cid := GameBridge.player_country_id
	var snap: Dictionary = GameBridge.sim.call("get_trade_offers_and_contracts", cid)
	for ch in _t3_offers_box.get_children():
		ch.queue_free()
	for ch in _t3_contracts_box.get_children():
		ch.queue_free()

	var offers: Array = snap.get("offers", [])
	if offers.is_empty():
		var nl := Label.new()
		nl.text = "Нет активных торговых предложений."
		DesignTokens.apply_ui(nl, 11, "regular", DesignTokens.TEXT_SECONDARY)
		_t3_offers_box.add_child(nl)
	else:
		for o in offers:
			var card := _make_recessed(8, 6)
			_t3_offers_box.add_child(card)
			var hb := HBoxContainer.new()
			hb.add_theme_constant_override("separation", 6)
			card.add_child(hb)
			var oid := int(o.get("id", 0))
			var is_in := (int(o.get("last_editor_id", 0)) != cid)
			var lbl := Label.new()
			lbl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
			lbl.autowrap_mode = TextServer.AUTOWRAP_WORD
			lbl.text = "%s: %s -> %s  |  %s (%s/д)  |  Цена: %s у.е.  |  Срок: %d дн." % [
				"ВХОДЯЩЕЕ" if is_in else "ИСХОДЯЩЕЕ",
				str(o.get("seller_name", "")), str(o.get("buyer_name", "")),
				str(o.get("commodity_name", "")), _fmt_qty(int(o.get("qty", 0))),
				_fmt_money(int(o.get("unit_price_cents", 0))),
				int(o.get("duration_days", 90)),
			]
			DesignTokens.apply_mono(lbl, 10, false, DesignTokens.TEXT_PRIMARY)
			hb.add_child(lbl)

			if is_in:
				var ba := Button.new()
				ba.text = "Принять"
				DesignTokens.style_button(ba, "sage", 8, 2)
				ba.pressed.connect(func():
					GameBridge.submit_command({"action": "respond_trade_offer", "offer_id": oid, "accept": true})
				)
				hb.add_child(ba)

				var bc := Button.new()
				bc.text = "Торг (-10%)"
				DesignTokens.style_button(bc, "amber", 8, 2)
				var new_pr := maxi(50, int(int(o.get("unit_price_cents", 100)) * 90 / 100))
				bc.pressed.connect(func():
					GameBridge.submit_command({"action": "counter_trade_offer", "offer_id": oid, "counter": {"unit_price_cents": new_pr}})
				)
				hb.add_child(bc)

				var br := Button.new()
				br.text = "Отклонить"
				DesignTokens.style_button(br, "danger", 8, 2)
				br.pressed.connect(func():
					GameBridge.submit_command({"action": "respond_trade_offer", "offer_id": oid, "accept": false})
				)
				hb.add_child(br)

	var contracts: Array = snap.get("contracts", [])
	if contracts.is_empty():
		var nl2 := Label.new()
		nl2.text = "Нет действующих долгосрочных контрактов."
		DesignTokens.apply_ui(nl2, 11, "regular", DesignTokens.TEXT_SECONDARY)
		_t3_contracts_box.add_child(nl2)
	else:
		for tc in contracts:
			var card := _make_recessed(8, 6)
			_t3_contracts_box.add_child(card)
			var hb := HBoxContainer.new()
			hb.add_theme_constant_override("separation", 6)
			card.add_child(hb)
			var tcid := int(tc.get("id", 0))
			var blocked := bool(tc.get("paused_blocked", false))
			var rmode := int(tc.get("route_mode", 0))
			var r_str := "Море" if rmode == 0 else ("Трубопровод" if rmode == 2 else "Суша/ЖД")
			if int(tc.get("parallel_broker_id", 0)) > 0:
				r_str += " (серый транзит)"
			var st_s := ("БЛОКИРОВАН: " + str(tc.get("block_reason", ""))) if blocked else "Активен"
			var lbl := Label.new()
			lbl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
			lbl.autowrap_mode = TextServer.AUTOWRAP_WORD
			lbl.text = "%s -> %s  |  %s (%s/д по %s)  |  %s  |  Осталось: %d дн.  |  %s" % [
				str(tc.get("seller_name", "")), str(tc.get("buyer_name", "")),
				str(tc.get("commodity_name", "")), _fmt_qty(int(tc.get("qty_per_day", 0))),
				_fmt_money(int(tc.get("unit_price_cents", 0))), r_str, int(tc.get("days_remaining", 0)), st_s
			]
			DesignTokens.apply_mono(lbl, 10, false, DesignTokens.ACCENT_RED if blocked else DesignTokens.TEXT_PRIMARY)
			hb.add_child(lbl)

			var bcan := Button.new()
			bcan.text = "Расторгнуть"
			DesignTokens.style_button(bcan, "danger", 8, 2)
			bcan.pressed.connect(func():
				GameBridge.submit_command({"action": "cancel_trade_contract", "contract_id": tcid})
			)
			hb.add_child(bcan)


func _refresh_tab4() -> void:
	var cid := GameBridge.player_country_id
	var snap: Dictionary = GameBridge.sim.call("get_finance_and_funds_snapshot", cid)
	if snap.is_empty():
		return

	_t4_reserves_lbl.text = "Казна дома: %s  |  Золото дома: %.1f  |  За рубежом: %s + %.1f Au  |  Заморожено: %s + %.1f Au  |  Доверие к банкам: %d/1000  |  Рейтинг: %s" % [
		_fmt_money(int(snap.get("treasury_cents", 0))),
		float(int(snap.get("gold_home_qty", 0))) / 100.0,
		_fmt_money(int(snap.get("cash_foreign_cents", 0))),
		float(int(snap.get("gold_foreign_qty", 0))) / 100.0,
		_fmt_money(int(snap.get("cash_frozen_cents", 0))),
		float(int(snap.get("gold_frozen_qty", 0))) / 100.0,
		int(snap.get("financial_trust", 650)),
		str(snap.get("rating_grade", "A"))
	]
	var clr_id := int(snap.get("clearing_network_id", 1))
	if clr_id >= 1 and clr_id <= 3 and not _t4_clearing_opt.get_popup().visible:
		_t4_clearing_opt.selected = clr_id - 1

	_t4_dom_pool_lbl.text = "Внутренний кредитный пул: %s у.е.  |  Внутренний долг: %s у.е.  |  Ставка: %.1f%% годовых" % [
		_fmt_money(int(snap.get("domestic_credit_pool_cents", 0))),
		_fmt_money(int(snap.get("domestic_debt_cents", 0))),
		float(int(snap.get("domestic_rate_bps", 600))) / 100.0
	]

	for ch in _t4_deposits_box.get_children():
		ch.queue_free()
	for d in snap.get("my_foreign_deposits", []):
		var hb := HBoxContainer.new()
		hb.add_theme_constant_override("separation", 6)
		_t4_deposits_box.add_child(hb)
		var did := int(d.get("id", 0))
		var is_g := bool(d.get("is_gold", false))
		var amt := int(d.get("amount", 0))
		var lb := Label.new()
		lb.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		lb.autowrap_mode = TextServer.AUTOWRAP_WORD
		lb.text = "Хранитель: %s  |  %s: %s  |  Дневной лимит вывода: %s" % [
			str(d.get("custodian_name", "")),
			"Золото (Au)" if is_g else "Валютный депозит",
			("%.1f ед." % (float(amt) / 100.0)) if is_g else (_fmt_money(amt) + " у.е."),
			_fmt_qty(int(d.get("daily_withdraw_cap", 0)))
		]
		DesignTokens.apply_mono(lb, 10, false, DesignTokens.ACCENT_AMBER if is_g else DesignTokens.TEXT_PRIMARY)
		hb.add_child(lb)
		var bw := Button.new()
		bw.text = "Вывести"
		DesignTokens.style_button(bw, "normal", 7, 2)
		bw.pressed.connect(func():
			GameBridge.submit_command({"action": "withdraw_foreign_reserve", "deposit_id": did, "amount": amt})
		)
		hb.add_child(bw)

	for ch in _t4_loans_box.get_children():
		ch.queue_free()
	var loans: Array = []
	for dl in snap.get("domestic_loans", []):
		loans.append(dl)
	for el in snap.get("external_loans", []):
		loans.append(el)
	if loans.is_empty():
		var nl := Label.new()
		nl.text = "Активных внутренних и внешних кредитов нет."
		DesignTokens.apply_ui(nl, 11, "regular", DesignTokens.TEXT_SECONDARY)
		_t4_loans_box.add_child(nl)
	else:
		for ln in loans:
			var card := _make_recessed(8, 5)
			_t4_loans_box.add_child(card)
			var hb := HBoxContainer.new()
			hb.add_theme_constant_override("separation", 6)
			card.add_child(hb)
			var lid := int(ln.get("id", 0))
			var st := int(ln.get("status", 0))
			var st_ru := str(ln.get("status_ru", "Активен"))
			var is_borr := (int(ln.get("borrower_id", 0)) == cid)
			var is_dom := bool(ln.get("is_domestic", false))
			var rem := int(ln.get("remaining_principal_cents", 0))
			var lb := Label.new()
			lb.size_flags_horizontal = Control.SIZE_EXPAND_FILL
			lb.autowrap_mode = TextServer.AUTOWRAP_WORD
			lb.text = "[%s] %s -> %s  |  Остаток: %s  |  %.1f%%  |  %d дн.  |  %s" % [
				"Внутренний" if is_dom else "Внешний",
				str(ln.get("lender_name", "")), str(ln.get("borrower_name", "")),
				_fmt_money(rem), float(int(ln.get("rate_bps", 600))) / 100.0,
				int(ln.get("days_remaining", 0)), st_ru
			]
			DesignTokens.apply_mono(lb, 10, false, DesignTokens.ACCENT_RED if st == 3 or st == 5 else DesignTokens.TEXT_PRIMARY)
			hb.add_child(lb)

			if (st == 0 or st == 1) and not is_dom:
				var ba := Button.new()
				ba.text = "Принять"
				DesignTokens.style_button(ba, "sage", 7, 2)
				ba.pressed.connect(func(): GameBridge.submit_command({"action": "respond_external_loan", "loan_id": lid, "accept": true}))
				hb.add_child(ba)
				var br := Button.new()
				br.text = "Отклонить"
				DesignTokens.style_button(br, "danger", 7, 2)
				br.pressed.connect(func(): GameBridge.submit_command({"action": "respond_external_loan", "loan_id": lid, "accept": false}))
				hb.add_child(br)
			elif (st == 2 or st == 3) and is_borr:
				var bp := Button.new()
				bp.text = "Погасить"
				DesignTokens.style_button(bp, "sage", 7, 2)
				bp.pressed.connect(func(): GameBridge.submit_command({"action": "repay_loan", "loan_id": lid, "pay_cents": rem}))
				hb.add_child(bp)
				var bd := Button.new()
				bd.text = "Дефолт"
				DesignTokens.style_button(bd, "danger", 7, 2)
				bd.pressed.connect(func(): GameBridge.submit_command({"action": "default_loan", "loan_id": lid}))
				hb.add_child(bd)
			elif (st == 2 or st == 3) and not is_borr and not is_dom:
				var brs := Button.new()
				brs.text = "Реструктуризация"
				DesignTokens.style_button(brs, "amber", 7, 2)
				brs.pressed.connect(func():
					GameBridge.submit_command({"action": "restructure_loan", "loan_id": lid, "extra_days": 180, "new_rate_bps": 450, "haircut_pct": 10})
				)
				hb.add_child(brs)

	for ch in _t4_funds_box.get_children():
		ch.queue_free()
	for fn in snap.get("funds", []):
		var card := _make_recessed(8, 6)
		_t4_funds_box.add_child(card)
		var fvb := VBoxContainer.new()
		fvb.add_theme_constant_override("separation", 4)
		card.add_child(fvb)
		var fhb := HFlowContainer.new()
		fhb.add_theme_constant_override("h_separation", 6)
		fhb.add_theme_constant_override("v_separation", 4)
		fvb.add_child(fhb)
		var fid := int(fn.get("id", 0))
		var lb := Label.new()
		lb.text = "%s  |  Капитал: %s у.е. + %.1f Au  |  Автоотчисл.: %.1f%%" % [
			str(fn.get("name", "")), _fmt_money(int(fn.get("cash_cents", 0))),
			float(int(fn.get("gold_qty", 0))) / 100.0, float(int(fn.get("auto_contrib_bps", 0))) / 100.0
		]
		DesignTokens.apply_mono(lb, 10, true, DesignTokens.TEXT_PRIMARY)
		fhb.add_child(lb)

		var b_in := Button.new()
		b_in.text = "+100 у.е."
		DesignTokens.style_button(b_in, "sage", 7, 2)
		b_in.pressed.connect(func(): GameBridge.submit_command({"action": "fund_transfer", "fund_id": fid, "is_deposit": true, "is_gold": false, "amount": 10000}))
		fhb.add_child(b_in)

		var b_out := Button.new()
		b_out.text = "-100 у.е."
		DesignTokens.style_button(b_out, "amber", 7, 2)
		b_out.pressed.connect(func(): GameBridge.submit_command({"action": "fund_transfer", "fund_id": fid, "is_deposit": false, "is_gold": false, "amount": 10000}))
		fhb.add_child(b_out)

		if int(fn.get("kind", 0)) >= 4:
			var b_tr := Button.new()
			b_tr.text = "Транш +100"
			DesignTokens.style_button(b_tr, "steel", 7, 2)
			b_tr.pressed.connect(func():
				GameBridge.submit_command({"action": "fund_propose_tranche", "fund_id": fid, "recipient_id": cid, "tranche_kind": 0, "amount_cents": 10000})
			)
			fhb.add_child(b_tr)

		for prop in fn.get("proposals", []):
			var phb := HBoxContainer.new()
			phb.add_theme_constant_override("separation", 6)
			fvb.add_child(phb)
			var prid := int(prop.get("id", 0))
			var pl := Label.new()
			pl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
			pl.autowrap_mode = TextServer.AUTOWRAP_WORD
			pl.text = "Голосование за транш #%d -> %s (%s у.е.)  |  За: %d / Против: %d" % [
				prid, str(prop.get("recipient_name", "")), _fmt_money(int(prop.get("amount_cents", 0))),
				int(prop.get("votes_for", 0)), int(prop.get("votes_against", 0))
			]
			DesignTokens.apply_ui(pl, 10, "medium", DesignTokens.ACCENT_AMBER)
			phb.add_child(pl)
			var by := Button.new()
			by.text = "За"
			DesignTokens.style_button(by, "sage", 6, 2)
			by.pressed.connect(func(): GameBridge.submit_command({"action": "fund_vote_tranche", "fund_id": fid, "prop_id": prid, "vote_yes": true}))
			phb.add_child(by)
			var bn := Button.new()
			bn.text = "Против"
			DesignTokens.style_button(bn, "danger", 6, 2)
			bn.pressed.connect(func(): GameBridge.submit_command({"action": "fund_vote_tranche", "fund_id": fid, "prop_id": prid, "vote_yes": false}))
			phb.add_child(bn)


func _refresh_tab5() -> void:
	var cid := GameBridge.player_country_id
	var snap: Dictionary = GameBridge.sim.call("get_sanctions_and_freezes_snapshot", cid)
	for box in [_t5_frozen_by_me_box, _t5_frozen_mine_box, _t5_sanctions_box, _t5_parallel_box]:
		for ch in box.get_children():
			ch.queue_free()

	var f_by_me: Array = snap.get("frozen_by_me", [])
	if f_by_me.is_empty():
		var l0 := Label.new()
		l0.text = "Замороженных активов иностранных государств в наших банках нет."
		DesignTokens.apply_ui(l0, 11, "regular", DesignTokens.TEXT_SECONDARY)
		_t5_frozen_by_me_box.add_child(l0)
	else:
		for fa in f_by_me:
			var card := _make_recessed(8, 5)
			_t5_frozen_by_me_box.add_child(card)
			var hb := HFlowContainer.new()
			hb.add_theme_constant_override("h_separation", 6)
			hb.add_theme_constant_override("v_separation", 4)
			card.add_child(hb)
			var faid := int(fa.get("id", 0))
			var st := int(fa.get("status", 1))
			var is_g := (int(fa.get("asset_kind", 0)) == 1)
			var st_ru := "Заморожено" if st == 1 else ("Проценты в фонд" if st == 2 else ("Конфисковано" if st == 3 else "Разморожено"))
			var lb := Label.new()
			lb.autowrap_mode = TextServer.AUTOWRAP_WORD
			lb.text = "Владелец: %s  |  %s: %s  |  Доход: %s  |  %s" % [
				str(fa.get("owner_name", "")),
				"Золото (Au)" if is_g else "Резервы",
				("%.1f ед." % (float(int(fa.get("principal_amount", 0))) / 100.0)) if is_g else _fmt_money(int(fa.get("principal_amount", 0))),
				_fmt_money(int(fa.get("accrued_yield_cents", 0))),
				st_ru
			]
			DesignTokens.apply_mono(lb, 10, false, DesignTokens.ACCENT_AMBER if st == 2 else (DesignTokens.ACCENT_RED if st == 3 else DesignTokens.TEXT_PRIMARY))
			hb.add_child(lb)

			if st == 1 or st == 2:
				var byr := Button.new()
				byr.text = "Проценты в фонд"
				DesignTokens.style_button(byr, "steel", 7, 2)
				byr.pressed.connect(func():
					var ben := _opt_selected_id(_t5_benef_opt, _t5_benef_ids)
					GameBridge.submit_command({"action": "manage_frozen_asset", "frozen_id": faid, "op_action": 1, "beneficiary_cid": ben, "target_fund_id": 0})
				)
				hb.add_child(byr)

				var bcf := Button.new()
				bcf.text = "Конфисковать"
				DesignTokens.style_button(bcf, "danger", 7, 2)
				bcf.pressed.connect(func():
					var ben := _opt_selected_id(_t5_benef_opt, _t5_benef_ids)
					GameBridge.submit_command({"action": "manage_frozen_asset", "frozen_id": faid, "op_action": 2, "beneficiary_cid": ben, "target_fund_id": 0})
				)
				hb.add_child(bcf)

				var bun := Button.new()
				bun.text = "Разморозить"
				DesignTokens.style_button(bun, "sage", 7, 2)
				bun.pressed.connect(func():
					GameBridge.submit_command({"action": "manage_frozen_asset", "frozen_id": faid, "op_action": 3, "beneficiary_cid": 0, "target_fund_id": 0})
				)
				hb.add_child(bun)

	var f_mine: Array = snap.get("frozen_mine", [])
	if f_mine.is_empty():
		var l1 := Label.new()
		l1.text = "Наши зарубежные резервы не заморожены."
		DesignTokens.apply_ui(l1, 11, "regular", DesignTokens.ACCENT_GREEN)
		_t5_frozen_mine_box.add_child(l1)
	else:
		for fa in f_mine:
			var l := Label.new()
			l.autowrap_mode = TextServer.AUTOWRAP_WORD
			l.text = "Юрисдикция: %s  |  Заблокировано: %s (накопл. %s)" % [
				str(fa.get("custodian_name", "")), _fmt_money(int(fa.get("principal_amount", 0))),
				_fmt_money(int(fa.get("accrued_yield_cents", 0))),
			]
			DesignTokens.apply_mono(l, 10, false, DesignTokens.ACCENT_RED)
			_t5_frozen_mine_box.add_child(l)

	var all_sanc: Array = []
	for s in snap.get("sanctions_by_me", []):
		all_sanc.append("Наши санкции -> %s%s" % [str(s.get("target_name", "")), " (контрсанкции)" if bool(s.get("is_counter", false)) else ""])
	for s in snap.get("sanctions_on_me", []):
		all_sanc.append("Санкции против нас <- %s" % str(s.get("issuer_name", "")))
	if all_sanc.is_empty():
		var ls := Label.new()
		ls.text = "Активных двусторонних санкционных пакетов нет."
		DesignTokens.apply_ui(ls, 11, "regular", DesignTokens.TEXT_SECONDARY)
		_t5_sanctions_box.add_child(ls)
	else:
		for line in all_sanc:
			var l := Label.new()
			l.text = line
			DesignTokens.apply_ui(l, 11, "medium", DesignTokens.ACCENT_AMBER)
			_t5_sanctions_box.add_child(l)

	for p in snap.get("parallel_imports", []):
		var lp := Label.new()
		lp.autowrap_mode = TextServer.AUTOWRAP_WORD
		lp.text = "Параллельный импорт (%s) через посредника %s  |  Риск вторичных санкций: %d/100" % [
			str(p.get("commodity_name", "")), str(p.get("broker_name", "")), int(p.get("heat", 0))
		]
		DesignTokens.apply_mono(lp, 10, false, DesignTokens.ACCENT_RED if int(p.get("heat", 0)) >= 50 else DesignTokens.TEXT_SECONDARY)
		_t5_parallel_box.add_child(lp)
