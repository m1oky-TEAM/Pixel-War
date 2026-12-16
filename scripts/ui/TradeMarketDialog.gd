class_name TradeMarketDialog
extends PanelContainer
## International Trade & World Arms Market Window:
## - Tab 1: Long-term Resource Contracts (Oil, Natural Gas, Coal, Iron Ore/Steel, Rare Metals)
##   with live trade route check (Land Transit / Sea Route) and active contract management.
## - Tab 2: Arms, Aviation, Naval Fleet (including Submarines) & Infantry Mercenary/Volunteer Market
##   supporting both purchasing into Military Bases/Ports/Airfields (2-5 days transit) and selling own stockpiles.
## - Full Multiplayer & Co-op proposal support with Accept / Decline banner.

signal market_closed()

var _partner_ids: Array[int] = []
var _selected_partner_id: int = 0
var _res_direction: String = "import" # "import" or "export"
var _res_type: String = "oil"
var _arms_mode: String = "buy" # "buy" or "sell"
var _arms_cat: String = "land" # "land", "air", "navy", "merc"
var _selected_unit_type: String = "mbt"
var _dest_ids: Array[int] = []

var _incoming_offer: Dictionary = {}
var _incoming_banner: PanelContainer
var _incoming_lbl: Label

var _tabs: TabContainer
var _partner_opt: OptionButton
var _route_lbl: Label
var _status_lbl: Label

# Tab 1: Resources
var _dir_import_btn: Button
var _dir_export_btn: Button
var _res_btns: Dictionary = {}
var _res_amt_spin: SpinBox
var _res_quote_lbl: Label
var _res_sign_btn: Button
var _contracts_box: VBoxContainer

# Tab 2: Arms / Fleet / Mercenaries
var _arms_buy_btn: Button
var _arms_sell_btn: Button
var _arms_cat_btns: Dictionary = {}
var _arms_unit_opt: OptionButton
var _arms_unit_ids: Array[String] = []
var _arms_cnt_spin: SpinBox
var _arms_dest_opt: OptionButton
var _arms_dest_row: HBoxContainer
var _arms_quote_lbl: Label
var _arms_exec_btn: Button
var _shipments_box: VBoxContainer

const RES_DEFS := [
	["oil", "Нефть", "oil", Color(0.76, 0.82, 0.90)],
	["gas", "Газ", "gas", Color(0.36, 0.82, 1.0)],
	["coal", "Уголь", "coal", Color(0.68, 0.72, 0.78)],
	["steel", "Сталь", "steel", Color(0.84, 0.88, 0.94)],
	["rare", "Редк. мет.", "rare", Color(0.72, 0.58, 1.0)],
]

const ARMS_CATS := [
	["land", "Техника и ПВО", ["mbt", "medium_tank", "light_tank", "ifv", "artillery", "mlrs", "sam"]],
	["air", "Авиация и БПЛА", ["fighter", "ground_attack", "bomber", "attack_heli", "transport_heli", "uav"]],
	["navy", "Флот и подлодки", ["frigate", "destroyer", "cruiser", "carrier", "submarine"]],
	["merc", "Пехота (наёмники)", ["infantry", "motorized"]],
]


func _ready() -> void:
	visible = false
	custom_minimum_size = Vector2(640, 620)
	set_anchors_and_offsets_preset(Control.PRESET_CENTER)
	offset_left = -335
	offset_right = 335
	offset_top = -318
	offset_bottom = 318
	mouse_filter = Control.MOUSE_FILTER_STOP
	add_theme_stylebox_override("panel", _sb(Color(0.050, 0.070, 0.108, 0.97), Color(0.22, 0.56, 0.48, 0.96), 14, 14.0, 12.0))
	_build_ui()
	GameBridge.trade_offer_resolved.connect(_on_trade_resolved)
	GameBridge.incoming_trade_offer.connect(_on_incoming_trade_offer)
	GameBridge.state_updated.connect(func():
		if visible:
			_refresh_dynamic_lists()
	)


func _sb(bg: Color, border: Color, rad: int = 8, px: float = 10.0, py: float = 6.0) -> StyleBoxFlat:
	var sb := StyleBoxFlat.new()
	sb.bg_color = bg
	sb.border_color = border
	sb.set_border_width_all(1)
	sb.set_corner_radius_all(rad)
	sb.content_margin_left = px
	sb.content_margin_right = px
	sb.content_margin_top = py
	sb.content_margin_bottom = py
	return sb


func _style_btn(btn: Button, bg: Color, hov: Color, brd: Color) -> void:
	btn.add_theme_stylebox_override("normal", _sb(bg, brd, 7, 9.0, 5.0))
	btn.add_theme_stylebox_override("hover", _sb(hov, brd.lightened(0.2), 7, 9.0, 5.0))
	btn.add_theme_stylebox_override("pressed", _sb(bg.darkened(0.15), brd, 7, 9.0, 5.0))


func _build_ui() -> void:
	var root := VBoxContainer.new()
	root.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	root.size_flags_vertical = Control.SIZE_EXPAND_FILL
	root.add_theme_constant_override("separation", 8)
	add_child(root)

	# Header
	var hdr := HBoxContainer.new()
	hdr.add_theme_constant_override("separation", 8)
	root.add_child(hdr)

	var ic := TextureRect.new()
	ic.texture = IconLibrary.get_icon("trade")
	ic.custom_minimum_size = Vector2(20, 20)
	ic.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
	ic.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
	hdr.add_child(ic)

	var title := Label.new()
	title.text = "ТОРГОВЛЯ И МИРОВОЙ РЫНОК"
	title.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	title.add_theme_font_override("font", IconLibrary.get_mono_font(true))
	title.add_theme_font_size_override("font_size", 14)
	title.add_theme_color_override("font_color", Color(0.38, 0.94, 0.68))
	hdr.add_child(title)

	var close_b := Button.new()
	close_b.icon = IconLibrary.get_icon("close")
	close_b.custom_minimum_size = Vector2(28, 28)
	close_b.pressed.connect(func():
		visible = false
		market_closed.emit()
		AudioSynth.play_click()
	)
	hdr.add_child(close_b)

	# Incoming Multiplayer Trade Proposal Banner (hidden unless another human player sends an offer)
	_incoming_banner = PanelContainer.new()
	_incoming_banner.visible = false
	_incoming_banner.add_theme_stylebox_override("panel", _sb(Color(0.08, 0.16, 0.24, 0.98), Color(0.34, 0.78, 0.98, 1.0), 8, 10.0, 7.0))
	root.add_child(_incoming_banner)
	var ib_vb := VBoxContainer.new()
	ib_vb.add_theme_constant_override("separation", 6)
	_incoming_banner.add_child(ib_vb)
	_incoming_lbl = Label.new()
	_incoming_lbl.autowrap_mode = TextServer.AUTOWRAP_WORD
	_incoming_lbl.add_theme_font_size_override("font_size", 11)
	_incoming_lbl.add_theme_color_override("font_color", Color(0.94, 0.98, 1.0))
	ib_vb.add_child(_incoming_lbl)
	var ib_row := HBoxContainer.new()
	ib_row.add_theme_constant_override("separation", 8)
	ib_vb.add_child(ib_row)
	var acc_b := Button.new()
	acc_b.text = "Принять"
	acc_b.icon = IconLibrary.get_icon("check")
	acc_b.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_style_btn(acc_b, Color(0.08, 0.34, 0.22, 0.96), Color(0.12, 0.46, 0.30, 1.0), Color(0.28, 0.84, 0.54, 1.0))
	acc_b.pressed.connect(func():
		var off := _incoming_offer.duplicate(true)
		_incoming_offer.clear()
		_incoming_banner.visible = false
		GameBridge.respond_trade_offer(off, true)
		AudioSynth.play_confirm()
	)
	ib_row.add_child(acc_b)
	var rej_b := Button.new()
	rej_b.text = "Отклонить"
	rej_b.icon = IconLibrary.get_icon("close")
	rej_b.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_style_btn(rej_b, Color(0.34, 0.10, 0.12, 0.96), Color(0.46, 0.14, 0.16, 1.0), Color(0.88, 0.32, 0.30, 1.0))
	rej_b.pressed.connect(func():
		var off := _incoming_offer.duplicate(true)
		_incoming_offer.clear()
		_incoming_banner.visible = false
		GameBridge.respond_trade_offer(off, false)
		AudioSynth.play_diplo_reject()
	)
	ib_row.add_child(rej_b)

	# Partner selector bar
	var p_row := HBoxContainer.new()
	p_row.add_theme_constant_override("separation", 8)
	root.add_child(p_row)

	var pl := Label.new()
	pl.text = "Торговый партнёр:"
	pl.add_theme_font_size_override("font_size", 12)
	pl.add_theme_color_override("font_color", Color(0.72, 0.82, 0.94))
	p_row.add_child(pl)

	_partner_opt = OptionButton.new()
	_partner_opt.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_partner_opt.custom_minimum_size = Vector2(0, 32)
	_partner_opt.item_selected.connect(_on_partner_selected)
	p_row.add_child(_partner_opt)

	_route_lbl = Label.new()
	_route_lbl.add_theme_font_override("font", IconLibrary.get_mono_font(false))
	_route_lbl.add_theme_font_size_override("font_size", 11)
	_route_lbl.add_theme_color_override("font_color", Color(0.56, 0.82, 0.98))
	root.add_child(_route_lbl)

	# Two main sections
	_tabs = TabContainer.new()
	_tabs.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_tabs.size_flags_vertical = Control.SIZE_EXPAND_FILL
	_tabs.tab_changed.connect(func(_i): _refresh_quotes())
	root.add_child(_tabs)

	_build_resources_tab()
	_build_arms_tab()

	_status_lbl = Label.new()
	_status_lbl.autowrap_mode = TextServer.AUTOWRAP_WORD
	_status_lbl.add_theme_font_size_override("font_size", 11)
	_status_lbl.add_theme_color_override("font_color", Color(0.95, 0.84, 0.36))
	root.add_child(_status_lbl)


func _build_resources_tab() -> void:
	var vb := VBoxContainer.new()
	vb.name = "Сырьё и контракты"
	vb.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	vb.size_flags_vertical = Control.SIZE_EXPAND_FILL
	vb.add_theme_constant_override("separation", 8)
	_tabs.add_child(vb)

	var dir_row := HBoxContainer.new()
	dir_row.add_theme_constant_override("separation", 6)
	vb.add_child(dir_row)

	_dir_import_btn = Button.new()
	_dir_import_btn.text = "Импорт (Закупить сырьё)"
	_dir_import_btn.icon = IconLibrary.get_icon("load")
	_dir_import_btn.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_dir_import_btn.pressed.connect(func():
		_res_direction = "import"
		_update_res_styles()
		_refresh_quotes()
		AudioSynth.play_click()
	)
	dir_row.add_child(_dir_import_btn)

	_dir_export_btn = Button.new()
	_dir_export_btn.text = "Экспорт (Продать сырьё)"
	_dir_export_btn.icon = IconLibrary.get_icon("coins")
	_dir_export_btn.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_dir_export_btn.pressed.connect(func():
		_res_direction = "export"
		_update_res_styles()
		_refresh_quotes()
		AudioSynth.play_click()
	)
	dir_row.add_child(_dir_export_btn)

	# 5 strategic resource selector pills
	var rrow := HBoxContainer.new()
	rrow.add_theme_constant_override("separation", 5)
	vb.add_child(rrow)
	for rd in RES_DEFS:
		var rk: String = str(rd[0])
		var rb := Button.new()
		rb.text = str(rd[1])
		rb.icon = IconLibrary.get_icon(str(rd[2]))
		rb.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		rb.add_theme_font_size_override("font_size", 11)
		rb.pressed.connect(func():
			_res_type = rk
			_update_res_styles()
			_refresh_quotes()
			AudioSynth.play_click()
		)
		rrow.add_child(rb)
		_res_btns[rk] = rb

	var amt_row := HBoxContainer.new()
	amt_row.add_theme_constant_override("separation", 8)
	vb.add_child(amt_row)
	var al := Label.new()
	al.text = "Объём поставки в сутки:"
	al.add_theme_font_size_override("font_size", 11)
	amt_row.add_child(al)
	_res_amt_spin = SpinBox.new()
	_res_amt_spin.min_value = 5.0
	_res_amt_spin.max_value = 80.0
	_res_amt_spin.step = 5.0
	_res_amt_spin.value = 15.0
	_res_amt_spin.suffix = " ед./д"
	_res_amt_spin.custom_minimum_size = Vector2(130, 30)
	_res_amt_spin.value_changed.connect(func(_v): _refresh_quotes())
	amt_row.add_child(_res_amt_spin)

	_res_sign_btn = Button.new()
	_res_sign_btn.text = "Заключить контракт"
	_res_sign_btn.icon = IconLibrary.get_icon("check")
	_res_sign_btn.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_res_sign_btn.custom_minimum_size = Vector2(0, 32)
	_style_btn(_res_sign_btn, Color(0.08, 0.34, 0.24, 0.96), Color(0.12, 0.46, 0.32, 1.0), Color(0.28, 0.84, 0.56, 1.0))
	_res_sign_btn.pressed.connect(_on_sign_resource_contract)
	amt_row.add_child(_res_sign_btn)

	var qcard := PanelContainer.new()
	qcard.add_theme_stylebox_override("panel", _sb(Color(0.068, 0.094, 0.140, 0.95), Color(0.18, 0.28, 0.42, 0.90), 8, 10.0, 7.0))
	vb.add_child(qcard)
	_res_quote_lbl = Label.new()
	_res_quote_lbl.autowrap_mode = TextServer.AUTOWRAP_WORD
	_res_quote_lbl.add_theme_font_override("font", IconLibrary.get_mono_font(false))
	_res_quote_lbl.add_theme_font_size_override("font_size", 11)
	qcard.add_child(_res_quote_lbl)

	var clbl := Label.new()
	clbl.text = "АКТИВНЫЕ ТОРГОВЫЕ КОНТРАКТЫ"
	clbl.add_theme_font_override("font", IconLibrary.get_mono_font(true))
	clbl.add_theme_font_size_override("font_size", 11)
	clbl.add_theme_color_override("font_color", Color(0.56, 0.82, 0.98))
	vb.add_child(clbl)

	var sc := ScrollContainer.new()
	sc.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	sc.size_flags_vertical = Control.SIZE_EXPAND_FILL
	sc.horizontal_scroll_mode = ScrollContainer.SCROLL_MODE_DISABLED
	vb.add_child(sc)
	_contracts_box = VBoxContainer.new()
	_contracts_box.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_contracts_box.add_theme_constant_override("separation", 5)
	sc.add_child(_contracts_box)
	_update_res_styles()


func _build_arms_tab() -> void:
	var vb := VBoxContainer.new()
	vb.name = "Вооружения, флот и пехота"
	vb.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	vb.size_flags_vertical = Control.SIZE_EXPAND_FILL
	vb.add_theme_constant_override("separation", 8)
	_tabs.add_child(vb)

	var mrow := HBoxContainer.new()
	mrow.add_theme_constant_override("separation", 6)
	vb.add_child(mrow)
	_arms_buy_btn = Button.new()
	_arms_buy_btn.text = "Закупка у партнёра"
	_arms_buy_btn.icon = IconLibrary.get_icon("military")
	_arms_buy_btn.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_arms_buy_btn.pressed.connect(func():
		_arms_mode = "buy"
		_update_arms_styles()
		_rebuild_arms_unit_dropdown()
		_refresh_quotes()
		AudioSynth.play_click()
	)
	mrow.add_child(_arms_buy_btn)

	_arms_sell_btn = Button.new()
	_arms_sell_btn.text = "Продажа со своих складов"
	_arms_sell_btn.icon = IconLibrary.get_icon("coins")
	_arms_sell_btn.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_arms_sell_btn.pressed.connect(func():
		_arms_mode = "sell"
		_update_arms_styles()
		_rebuild_arms_unit_dropdown()
		_refresh_quotes()
		AudioSynth.play_click()
	)
	mrow.add_child(_arms_sell_btn)

	# Category filter pills
	var crow := HBoxContainer.new()
	crow.add_theme_constant_override("separation", 5)
	vb.add_child(crow)
	for cd in ARMS_CATS:
		var ck: String = str(cd[0])
		var cb := Button.new()
		cb.text = str(cd[1])
		cb.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		cb.add_theme_font_size_override("font_size", 11)
		cb.pressed.connect(func():
			_arms_cat = ck
			_update_arms_styles()
			_rebuild_arms_unit_dropdown()
			_refresh_quotes()
			AudioSynth.play_click()
		)
		crow.add_child(cb)
		_arms_cat_btns[ck] = cb

	var urow := HBoxContainer.new()
	urow.add_theme_constant_override("separation", 8)
	vb.add_child(urow)

	_arms_unit_opt = OptionButton.new()
	_arms_unit_opt.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_arms_unit_opt.custom_minimum_size = Vector2(0, 32)
	_arms_unit_opt.item_selected.connect(func(i):
		if i >= 0 and i < _arms_unit_ids.size():
			_selected_unit_type = _arms_unit_ids[i]
		_refresh_quotes()
	)
	urow.add_child(_arms_unit_opt)

	_arms_cnt_spin = SpinBox.new()
	_arms_cnt_spin.min_value = 1.0
	_arms_cnt_spin.max_value = 10.0
	_arms_cnt_spin.step = 1.0
	_arms_cnt_spin.value = 1.0
	_arms_cnt_spin.suffix = " ед."
	_arms_cnt_spin.custom_minimum_size = Vector2(96, 32)
	_arms_cnt_spin.value_changed.connect(func(_v): _refresh_quotes())
	urow.add_child(_arms_cnt_spin)

	_arms_dest_row = HBoxContainer.new()
	_arms_dest_row.add_theme_constant_override("separation", 8)
	vb.add_child(_arms_dest_row)
	var dl := Label.new()
	dl.text = "Пункт прибытия (База / Порт / Аэродром):"
	dl.add_theme_font_size_override("font_size", 11)
	_arms_dest_row.add_child(dl)
	_arms_dest_opt = OptionButton.new()
	_arms_dest_opt.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_arms_dest_opt.custom_minimum_size = Vector2(0, 30)
	_arms_dest_row.add_child(_arms_dest_opt)

	var qcard2 := PanelContainer.new()
	qcard2.add_theme_stylebox_override("panel", _sb(Color(0.068, 0.094, 0.140, 0.95), Color(0.18, 0.28, 0.42, 0.90), 8, 10.0, 7.0))
	vb.add_child(qcard2)
	_arms_quote_lbl = Label.new()
	_arms_quote_lbl.autowrap_mode = TextServer.AUTOWRAP_WORD
	_arms_quote_lbl.add_theme_font_override("font", IconLibrary.get_mono_font(false))
	_arms_quote_lbl.add_theme_font_size_override("font_size", 11)
	qcard2.add_child(_arms_quote_lbl)

	_arms_exec_btn = Button.new()
	_arms_exec_btn.text = "Оформить военный контракт"
	_arms_exec_btn.icon = IconLibrary.get_icon("check")
	_arms_exec_btn.custom_minimum_size = Vector2(0, 36)
	_style_btn(_arms_exec_btn, Color(0.08, 0.34, 0.24, 0.96), Color(0.12, 0.46, 0.32, 1.0), Color(0.28, 0.84, 0.56, 1.0))
	_arms_exec_btn.pressed.connect(_on_exec_arms_trade)
	vb.add_child(_arms_exec_btn)

	var slbl := Label.new()
	slbl.text = "ПОСТАВКИ ВООРУЖЕНИЙ В ПУТИ (2-5 ДН.)"
	slbl.add_theme_font_override("font", IconLibrary.get_mono_font(true))
	slbl.add_theme_font_size_override("font_size", 11)
	slbl.add_theme_color_override("font_color", Color(0.98, 0.80, 0.34))
	vb.add_child(slbl)

	var sc2 := ScrollContainer.new()
	sc2.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	sc2.size_flags_vertical = Control.SIZE_EXPAND_FILL
	sc2.horizontal_scroll_mode = ScrollContainer.SCROLL_MODE_DISABLED
	vb.add_child(sc2)
	_shipments_box = VBoxContainer.new()
	_shipments_box.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_shipments_box.add_theme_constant_override("separation", 5)
	sc2.add_child(_shipments_box)
	_update_arms_styles()


func open_market(preselect_partner_id: int = 0, initial_tab: int = 0) -> void:
	if GameBridge.sim == null or not GameBridge.sim.call("is_initialized"):
		return
	visible = true
	_status_lbl.text = ""
	if initial_tab >= 0 and initial_tab < _tabs.get_tab_count():
		_tabs.current_tab = initial_tab
	_populate_partners_and_dests(preselect_partner_id)
	_rebuild_arms_unit_dropdown()
	_refresh_quotes()
	_refresh_dynamic_lists()


func _populate_partners_and_dests(preferred_cid: int) -> void:
	var info: Dictionary = GameBridge.sim.call("get_world_market_info", GameBridge.player_country_id)
	var partners: Array = info.get("partners", [])
	partners.sort_custom(func(a: Dictionary, b: Dictionary) -> bool:
		var aw := 1 if bool(a.get("at_war", false)) else 0
		var bw := 1 if bool(b.get("at_war", false)) else 0
		if aw != bw:
			return aw < bw
		var aa := 1 if bool(a.get("ally", false)) else 0
		var ba := 1 if bool(b.get("ally", false)) else 0
		if aa != ba:
			return aa > ba
		return float(a.get("gdp", 0.0)) > float(b.get("gdp", 0.0))
	)
	_partner_opt.clear()
	_partner_ids.clear()
	var pick_idx := 0
	for i in range(partners.size()):
		var p: Dictionary = partners[i]
		var pid := int(p.get("id", 0))
		var tag := " [Союзник]" if bool(p.get("ally", false)) else (" [Война]" if bool(p.get("at_war", false)) else (" [Санкции]" if bool(p.get("sanctioned", false)) else ""))
		var txt := "%s%s | Отн: %+d | Нефть:%d Газ:%d Сталь:%d Редк:%d" % [
			str(p.get("name", "")), tag, int(p.get("relations", 0)),
			int(p.get("oil", 0)), int(p.get("gas", 0)), int(p.get("steel", 0)), int(p.get("rare", 0))
		]
		_partner_ids.append(pid)
		_partner_opt.add_item(txt)
		if preferred_cid > 0 and pid == preferred_cid:
			pick_idx = i
		elif preferred_cid <= 0 and pid == _selected_partner_id:
			pick_idx = i
	if not _partner_ids.is_empty():
		_partner_opt.selected = pick_idx
		_selected_partner_id = _partner_ids[pick_idx]
	else:
		_selected_partner_id = 0

	var dests: Array = info.get("destinations", [])
	_arms_dest_opt.clear()
	_dest_ids.clear()
	for dd in dests:
		_dest_ids.append(int(dd.get("id", 0)))
		_arms_dest_opt.add_item(str(dd.get("name", "Столица")))
	if not _dest_ids.is_empty():
		_arms_dest_opt.selected = 0


func _on_partner_selected(idx: int) -> void:
	if idx >= 0 and idx < _partner_ids.size():
		_selected_partner_id = _partner_ids[idx]
		_refresh_quotes()


func _update_res_styles() -> void:
	var on_bg := Color(0.10, 0.30, 0.44, 0.96)
	var on_br := Color(0.34, 0.78, 1.0, 1.0)
	var off_bg := Color(0.08, 0.11, 0.16, 0.94)
	var off_br := Color(0.20, 0.28, 0.40, 0.92)
	_style_btn(_dir_import_btn, on_bg if _res_direction == "import" else off_bg, on_bg.lightened(0.08), on_br if _res_direction == "import" else off_br)
	_style_btn(_dir_export_btn, on_bg if _res_direction == "export" else off_bg, on_bg.lightened(0.08), on_br if _res_direction == "export" else off_br)
	for k in _res_btns.keys():
		var b: Button = _res_btns[k]
		var act := (str(k) == _res_type)
		_style_btn(b, Color(0.12, 0.26, 0.38, 0.96) if act else off_bg, Color(0.16, 0.34, 0.48, 1.0), Color(0.36, 0.80, 1.0, 1.0) if act else off_br)


func _update_arms_styles() -> void:
	var on_bg := Color(0.10, 0.30, 0.44, 0.96)
	var on_br := Color(0.34, 0.78, 1.0, 1.0)
	var off_bg := Color(0.08, 0.11, 0.16, 0.94)
	var off_br := Color(0.20, 0.28, 0.40, 0.92)
	_style_btn(_arms_buy_btn, on_bg if _arms_mode == "buy" else off_bg, on_bg.lightened(0.08), on_br if _arms_mode == "buy" else off_br)
	_style_btn(_arms_sell_btn, on_bg if _arms_mode == "sell" else off_bg, on_bg.lightened(0.08), on_br if _arms_mode == "sell" else off_br)
	if _arms_dest_row != null:
		_arms_dest_row.visible = (_arms_mode == "buy")
	for k in _arms_cat_btns.keys():
		var b: Button = _arms_cat_btns[k]
		var act := (str(k) == _arms_cat)
		_style_btn(b, Color(0.12, 0.26, 0.38, 0.96) if act else off_bg, Color(0.16, 0.34, 0.48, 1.0), Color(0.36, 0.80, 1.0, 1.0) if act else off_br)


func _rebuild_arms_unit_dropdown() -> void:
	if GameBridge.sim == null:
		return
	var catalog: Array = GameBridge.sim.call("get_unit_catalog_for_country", _selected_partner_id if _arms_mode == "buy" and _selected_partner_id > 0 else GameBridge.player_country_id)
	var by_id: Dictionary = {}
	for u in catalog:
		by_id[str(u.get("id", ""))] = u
	var m_info: Dictionary = GameBridge.sim.call("get_world_market_info", GameBridge.player_country_id)
	var own_sell: Dictionary = m_info.get("own_sellable_units", {})

	var allowed: Array = []
	for cd in ARMS_CATS:
		if str(cd[0]) == _arms_cat:
			allowed = cd[2]
			break

	_arms_unit_opt.clear()
	_arms_unit_ids.clear()
	for uid_k in allowed:
		var uinfo: Dictionary = by_id.get(str(uid_k), {})
		var uname := str(uinfo.get("name", uid_k))
		var umodel := str(uinfo.get("model", ""))
		var label_t := "%s — %s" % [uname, umodel] if umodel != "" and umodel != uname else uname
		if _arms_mode == "sell":
			var have := int(own_sell.get(str(uid_k), 0))
			label_t += " [На складе: %d]" % have
		elif _arms_cat == "merc":
			label_t += " [Наёмники: 0 рекрутов]"
		_arms_unit_ids.append(str(uid_k))
		_arms_unit_opt.add_item(label_t)
	if not _arms_unit_ids.is_empty():
		_arms_unit_opt.selected = 0
		_selected_unit_type = _arms_unit_ids[0]


func _refresh_quotes() -> void:
	if GameBridge.sim == null or _selected_partner_id <= 0:
		return
	var me_id := GameBridge.player_country_id
	var route: Dictionary = GameBridge.sim.call("check_trade_route", me_id, _selected_partner_id)
	var r_ok := bool(route.get("valid", false))
	_route_lbl.text = "Торговый маршрут: %s (доставка: %d дн.) — %s" % [
		str(route.get("route_ru", "Нет маршрута")), int(route.get("transit_days", 3)), str(route.get("reason", ""))
	]
	_route_lbl.add_theme_color_override("font_color", Color(0.38, 0.92, 0.60) if r_ok else Color(0.96, 0.42, 0.38))

	# Resource quote
	var buyer_r := me_id if _res_direction == "import" else _selected_partner_id
	var seller_r := _selected_partner_id if _res_direction == "import" else me_id
	var ev_r: Dictionary = GameBridge.sim.call("evaluate_resource_trade", buyer_r, seller_r, _res_type, float(_res_amt_spin.value))
	var acc_r := bool(ev_r.get("accepted", false))
	_res_quote_lbl.text = "Цена: %.2f казны/ед. | Оплата: %.1f казны/день | Запас продавца: %.0f (добыча %.1f/д)\nСтатус: %s" % [
		float(ev_r.get("unit_price", 0.0)), float(ev_r.get("daily_cost", 0.0)),
		float(ev_r.get("seller_stock", 0.0)), float(ev_r.get("seller_prod", 0.0)),
		str(ev_r.get("reason", ""))
	]
	_res_quote_lbl.add_theme_color_override("font_color", Color(0.86, 0.96, 0.90) if acc_r else Color(0.96, 0.66, 0.56))
	_res_sign_btn.disabled = not r_ok

	# Arms quote
	var cnt := int(_arms_cnt_spin.value)
	var is_merc := (_arms_cat == "merc" and _arms_mode == "buy")
	if _arms_mode == "buy":
		var ev_a: Dictionary = GameBridge.sim.call("evaluate_arms_deal", me_id, _selected_partner_id, _selected_unit_type, cnt, is_merc)
		var acc_a := bool(ev_a.get("accepted", false))
		var extra_m := "\nНаём готового батальона: не расходует ваших рекрутов (повышенная оплата казной)." if is_merc else ""
		_arms_quote_lbl.text = "Заказ: %dx %s | Стоимость: %s казны | Прибытие: %d дн.\nСтатус: %s%s" % [
			cnt, str(ev_a.get("unit_name", _selected_unit_type)),
			IconLibrary.format_int(int(ev_a.get("total_cost", 0.0))),
			int(ev_a.get("transit_days", 3)),
			str(ev_a.get("reason", "")), extra_m
		]
		_arms_quote_lbl.add_theme_color_override("font_color", Color(0.86, 0.96, 0.90) if acc_a else Color(0.96, 0.66, 0.56))
		_arms_exec_btn.text = "Оформить закупку (%s казны)" % IconLibrary.format_int(int(ev_a.get("total_cost", 0.0)))
		_arms_exec_btn.disabled = not r_ok
	else:
		var m_info: Dictionary = GameBridge.sim.call("get_world_market_info", me_id)
		var own_sell: Dictionary = m_info.get("own_sellable_units", {})
		var have := int(own_sell.get(_selected_unit_type, 0))
		_arms_quote_lbl.text = "Продажа со своих складов: %dx %s (доступно в резерве: %d)\nПокупатель оплатит партию в казну, войска будут переброшены за %d дн." % [
			cnt, _selected_unit_type, have, int(route.get("transit_days", 3))
		]
		_arms_quote_lbl.add_theme_color_override("font_color", Color(0.96, 0.88, 0.60) if have >= cnt else Color(0.96, 0.54, 0.50))
		_arms_exec_btn.text = "Продать партию партнёру"
		_arms_exec_btn.disabled = (not r_ok or have < cnt)


func _refresh_dynamic_lists() -> void:
	if GameBridge.sim == null:
		return
	var me_id := GameBridge.player_country_id
	var contracts: Array = GameBridge.sim.call("get_trade_contracts", me_id)
	for ch in _contracts_box.get_children():
		_contracts_box.remove_child(ch)
		ch.queue_free()
	if contracts.is_empty():
		var el := Label.new()
		el.text = "Активных сырьевых контрактов нет."
		el.add_theme_font_size_override("font_size", 11)
		el.add_theme_color_override("font_color", Color(0.56, 0.66, 0.78))
		_contracts_box.add_child(el)
	else:
		for tc in contracts:
			var pc := PanelContainer.new()
			pc.add_theme_stylebox_override("panel", _sb(Color(0.068, 0.096, 0.145, 0.94), Color(0.18, 0.28, 0.42, 0.90), 7, 8.0, 5.0))
			var hb := HBoxContainer.new()
			hb.add_theme_constant_override("separation", 8)
			pc.add_child(hb)
			var is_imp := bool(tc.get("is_import", true))
			var partner_n := str(tc.get("seller_name", "")) if is_imp else str(tc.get("buyer_name", ""))
			var lbl := Label.new()
			lbl.text = "%s %s: %.0f/д (%s %.1f/д) — %s [%s]" % [
				"Импорт" if is_imp else "Экспорт",
				str(tc.get("resource_ru", "")),
				float(tc.get("daily_amount", 0.0)),
				"-" if is_imp else "+",
				float(tc.get("daily_cost", 0.0)),
				partner_n,
				str(tc.get("route_ru", ""))
			]
			lbl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
			lbl.add_theme_font_size_override("font_size", 11)
			lbl.add_theme_color_override("font_color", Color(0.46, 0.90, 0.98) if is_imp else Color(0.42, 0.92, 0.58))
			hb.add_child(lbl)
			var cb := Button.new()
			cb.text = "Расторгнуть"
			cb.add_theme_font_size_override("font_size", 10)
			var cid_c := int(tc.get("id", 0))
			cb.pressed.connect(func():
				GameBridge.submit_command({"action": "cancel_trade_contract", "contract_id": cid_c})
				AudioSynth.play_click()
			)
			hb.add_child(cb)
			_contracts_box.add_child(pc)

	var shipments: Array = GameBridge.sim.call("get_arms_shipments", me_id)
	for ch in _shipments_box.get_children():
		_shipments_box.remove_child(ch)
		ch.queue_free()
	if shipments.is_empty():
		var el2 := Label.new()
		el2.text = "Поставок вооружений в пути нет."
		el2.add_theme_font_size_override("font_size", 11)
		el2.add_theme_color_override("font_color", Color(0.56, 0.66, 0.78))
		_shipments_box.add_child(el2)
	else:
		for sh in shipments:
			var pc2 := PanelContainer.new()
			pc2.add_theme_stylebox_override("panel", _sb(Color(0.068, 0.096, 0.145, 0.94), Color(0.32, 0.44, 0.60, 0.90), 7, 8.0, 5.0))
			var sl := Label.new()
			var is_in := bool(sh.get("is_incoming", true))
			sl.text = "%s: %dx %s (%s) -> %s | Осталось %d из %d дн." % [
				"Входящая поставка" if is_in else "Экспорт",
				int(sh.get("count", 1)), str(sh.get("model_name", "")),
				str(sh.get("seller_name", "")) if is_in else str(sh.get("buyer_name", "")),
				str(sh.get("dest_name", "Столица")),
				int(sh.get("days_left", 1)), int(sh.get("total_days", 3))
			]
			sl.add_theme_font_override("font", IconLibrary.get_mono_font(false))
			sl.add_theme_font_size_override("font_size", 11)
			sl.add_theme_color_override("font_color", Color(0.96, 0.88, 0.48))
			pc2.add_child(sl)
			_shipments_box.add_child(pc2)


func _on_sign_resource_contract() -> void:
	if _selected_partner_id <= 0:
		return
	var me_id := GameBridge.player_country_id
	var offer := {
		"offer_kind": "resource",
		"buyer_id": me_id if _res_direction == "import" else _selected_partner_id,
		"seller_id": _selected_partner_id if _res_direction == "import" else me_id,
		"target_id": _selected_partner_id,
		"res_type": _res_type,
		"daily_amount": float(_res_amt_spin.value),
	}
	var res := GameBridge.propose_trade_offer(offer)
	_status_lbl.text = str(res.get("message", ""))
	if bool(res.get("ok", false)):
		AudioSynth.play_confirm()
	else:
		AudioSynth.play_diplo_reject()
	_refresh_quotes()
	_refresh_dynamic_lists()


func _on_exec_arms_trade() -> void:
	if _selected_partner_id <= 0:
		return
	var me_id := GameBridge.player_country_id
	var dest_id := _dest_ids[_arms_dest_opt.selected] if (_arms_dest_opt.selected >= 0 and _arms_dest_opt.selected < _dest_ids.size()) else 0
	var offer: Dictionary
	if _arms_mode == "buy":
		offer = {
			"offer_kind": "arms_buy",
			"buyer_id": me_id,
			"seller_id": _selected_partner_id,
			"target_id": _selected_partner_id,
			"unit_type": _selected_unit_type,
			"count": int(_arms_cnt_spin.value),
			"dest_region_id": dest_id,
			"is_mercenary": (_arms_cat == "merc"),
		}
	else:
		offer = {
			"offer_kind": "arms_sell",
			"seller_id": me_id,
			"buyer_id": _selected_partner_id,
			"target_id": _selected_partner_id,
			"unit_type": _selected_unit_type,
			"count": int(_arms_cnt_spin.value),
		}
	var res := GameBridge.propose_trade_offer(offer)
	_status_lbl.text = str(res.get("message", ""))
	if bool(res.get("ok", false)):
		AudioSynth.play_confirm()
	else:
		AudioSynth.play_diplo_reject()
	_rebuild_arms_unit_dropdown()
	_refresh_quotes()
	_refresh_dynamic_lists()


func _on_trade_resolved(ok: bool, msg: String) -> void:
	if _status_lbl != null and msg != "":
		_status_lbl.text = msg
		_status_lbl.add_theme_color_override("font_color", Color(0.38, 0.92, 0.58) if ok else Color(0.96, 0.44, 0.40))
	if visible:
		_refresh_quotes()
		_refresh_dynamic_lists()


func _on_incoming_trade_offer(offer: Dictionary, _from_peer: int) -> void:
	_incoming_offer = offer.duplicate(true)
	var kind := str(offer.get("offer_kind", "resource"))
	var other_id := int(offer.get("buyer_id", 0))
	if other_id == GameBridge.player_country_id:
		other_id = int(offer.get("seller_id", 0))
	var other_name := "Игрок"
	if GameBridge.sim != null and other_id > 0:
		var oi: Dictionary = GameBridge.sim.call("get_country_info", other_id)
		other_name = str(oi.get("name", "Игрок"))
	if kind == "resource":
		_incoming_lbl.text = "Входящее торговое предложение от %s: контракт на сырьё (%s, %.0f ед./день)." % [
			other_name, str(offer.get("res_type", "")), float(offer.get("daily_amount", 10.0))
		]
	elif kind == "arms_buy":
		_incoming_lbl.text = "Входящий заказ вооружений от %s: покупка %dx %s." % [
			other_name, int(offer.get("count", 1)), str(offer.get("unit_type", ""))
		]
	else:
		_incoming_lbl.text = "Предложение о продаже техники от %s: %dx %s." % [
			other_name, int(offer.get("count", 1)), str(offer.get("unit_type", ""))
		]
	_incoming_banner.visible = true
	visible = true
	AudioSynth.play_confirm()
