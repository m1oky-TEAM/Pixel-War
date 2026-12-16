class_name TerritoryDealDialog
extends PanelContainer
## Two-Column Interactive Territory Deal & Land Exchange Constructor.
## Supports on-map selection by Regions/Cities OR Freehand Deal Lasso (with 2-color highlighting),
## plus Money, Military Hardware, and Technology Blueprints in singleplayer & multiplayer.

signal deal_closed()
signal deal_executed(ok: bool, message: String)

var map_ctrl: WorldMapController = null

var _partner_id: int = 0
var _partner_ids: Array[int] = []
var _incoming_mode: bool = false
var _incoming_deal: Dictionary = {}

var _give_regions: Array[int] = []
var _take_regions: Array[int] = []
var _give_polygons: Array = [] # Array of PackedVector2Array
var _take_polygons: Array = []

var _give_money_slider: HSlider
var _give_money_spin: SpinBox
var _take_money_slider: HSlider
var _take_money_spin: SpinBox
var _syncing_money: bool = false

var _give_unit_spins: Dictionary = {} # type_id -> SpinBox
var _take_unit_spins: Dictionary = {}
var _give_tech_checks: Dictionary = {} # tech_id -> CheckBox
var _take_tech_checks: Dictionary = {}

var _title_lbl: Label
var _partner_opt: OptionButton
var _partner_row: HBoxContainer
var _mode_bar: HBoxContainer
var _btn_mode_region: Button
var _btn_mode_lasso: Button
var _btn_clear_sel: Button
var _hint_lbl: Label

var _give_land_box: VBoxContainer
var _take_land_box: VBoxContainer
var _give_units_box: VBoxContainer
var _take_units_box: VBoxContainer
var _give_techs_box: VBoxContainer
var _take_techs_box: VBoxContainer

var _balance_bar: ProgressBar
var _balance_val_lbl: Label
var _summary_lbl: Label

var _normal_ftr: HBoxContainer
var _btn_send: Button
var _incoming_ftr: HBoxContainer


func _ready() -> void:
	visible = false
	custom_minimum_size = Vector2(580, 620)
	set_anchors_and_offsets_preset(Control.PRESET_RIGHT_WIDE)
	offset_left = -596
	offset_right = -14
	offset_top = 60
	offset_bottom = -64
	add_theme_stylebox_override("panel", _sb(Color(0.050, 0.068, 0.106, 0.96), Color(0.24, 0.36, 0.54, 1.0), 14, 14.0, 12.0))
	_build_ui()
	GameBridge.territory_deal_resolved.connect(_on_deal_resolved)


func _sb(bg: Color, border: Color, rad: int = 10, px: float = 10.0, py: float = 7.0) -> StyleBoxFlat:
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


func _style_btn(btn: Button, bg: Color, hov: Color, border: Color) -> void:
	btn.add_theme_stylebox_override("normal", _sb(bg, border, 8, 10.0, 6.0))
	btn.add_theme_stylebox_override("hover", _sb(hov, border.lightened(0.2), 8, 10.0, 6.0))
	btn.add_theme_stylebox_override("pressed", _sb(bg.darkened(0.16), border, 8, 10.0, 6.0))


func bind_map(ctrl: WorldMapController) -> void:
	map_ctrl = ctrl
	if map_ctrl != null:
		if not map_ctrl.deal_region_toggled.is_connected(_on_map_region_toggled):
			map_ctrl.deal_region_toggled.connect(_on_map_region_toggled)
		if not map_ctrl.deal_polygon_added.is_connected(_on_map_polygon_added):
			map_ctrl.deal_polygon_added.connect(_on_map_polygon_added)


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
	ic.texture = IconLibrary.get_icon("deal")
	ic.custom_minimum_size = Vector2(20, 20)
	ic.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
	ic.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
	hdr.add_child(ic)

	_title_lbl = Label.new()
	_title_lbl.text = "ТЕРРИТОРИАЛЬНАЯ СДЕЛКА И ОБМЕН"
	_title_lbl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_title_lbl.add_theme_font_override("font", IconLibrary.get_mono_font(true))
	_title_lbl.add_theme_font_size_override("font_size", 14)
	_title_lbl.add_theme_color_override("font_color", Color(0.96, 0.98, 1.0))
	hdr.add_child(_title_lbl)

	var close_b := Button.new()
	close_b.icon = IconLibrary.get_icon("close")
	close_b.tooltip_text = "Закрыть окно сделки"
	close_b.pressed.connect(close_dialog)
	hdr.add_child(close_b)

	# Partner selector row
	_partner_row = HBoxContainer.new()
	_partner_row.add_theme_constant_override("separation", 8)
	root.add_child(_partner_row)

	var plbl := Label.new()
	plbl.text = "Партнёр:"
	plbl.add_theme_font_size_override("font_size", 12)
	plbl.add_theme_color_override("font_color", Color(0.72, 0.80, 0.92))
	_partner_row.add_child(plbl)

	_partner_opt = OptionButton.new()
	_partner_opt.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_partner_opt.custom_minimum_size = Vector2(0, 32)
	_partner_opt.item_selected.connect(_on_partner_selected)
	_partner_row.add_child(_partner_opt)

	# On-map selection mode bar
	_mode_bar = HBoxContainer.new()
	_mode_bar.add_theme_constant_override("separation", 6)
	root.add_child(_mode_bar)

	_btn_mode_region = Button.new()
	_btn_mode_region.text = "По областям / городам"
	_btn_mode_region.icon = IconLibrary.get_icon("city")
	_btn_mode_region.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_btn_mode_region.custom_minimum_size = Vector2(0, 32)
	_btn_mode_region.pressed.connect(func(): _set_map_selection_mode("deal_region"))
	_mode_bar.add_child(_btn_mode_region)

	_btn_mode_lasso = Button.new()
	_btn_mode_lasso.text = "Лассо сделки"
	_btn_mode_lasso.icon = IconLibrary.get_icon("lasso")
	_btn_mode_lasso.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_btn_mode_lasso.custom_minimum_size = Vector2(0, 32)
	_btn_mode_lasso.pressed.connect(func(): _set_map_selection_mode("deal_lasso"))
	_mode_bar.add_child(_btn_mode_lasso)

	_btn_clear_sel = Button.new()
	_btn_clear_sel.text = "Очистить"
	_btn_clear_sel.icon = IconLibrary.get_icon("close")
	_btn_clear_sel.custom_minimum_size = Vector2(98, 32)
	_btn_clear_sel.pressed.connect(_clear_land_selections)
	_mode_bar.add_child(_btn_clear_sel)

	_hint_lbl = Label.new()
	_hint_lbl.autowrap_mode = TextServer.AUTOWRAP_WORD
	_hint_lbl.add_theme_font_size_override("font_size", 11)
	_hint_lbl.add_theme_color_override("font_color", Color(0.64, 0.78, 0.94))
	_hint_lbl.text = "Кликайте по карте или обводите Лассо: бирюзовый — отдаёте вы, золотой — получаете себе."
	root.add_child(_hint_lbl)

	# Two-Column Deal Conditions Area
	var cols := HBoxContainer.new()
	cols.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	cols.size_flags_vertical = Control.SIZE_EXPAND_FILL
	cols.add_theme_constant_override("separation", 8)
	root.add_child(cols)

	# Left Column: GIVE
	var give_card := _make_column_card("ВАШЕ ПРЕДЛОЖЕНИЕ (ОТДАЮ)", Color(0.24, 0.86, 0.72), Color(0.055, 0.115, 0.125, 0.92), Color(0.20, 0.58, 0.56, 0.92))
	cols.add_child(give_card["panel"])
	var gvb: VBoxContainer = give_card["vb"]

	_give_land_box = _make_section(gvb, "Территории на карте (бирюзовый контур)")
	var gm := _make_money_section(gvb, "Деньги из казны")
	_give_money_slider = gm["slider"]
	_give_money_spin = gm["spin"]
	_give_money_slider.value_changed.connect(func(v: float):
		if _syncing_money:
			return
		_syncing_money = true
		_give_money_spin.value = v
		_syncing_money = false
		_reevaluate()
	)
	_give_money_spin.value_changed.connect(func(v: float):
		if _syncing_money:
			return
		_syncing_money = true
		_give_money_slider.value = v
		_syncing_money = false
		_reevaluate()
	)
	_give_units_box = _make_section(gvb, "Военная техника")
	_give_techs_box = _make_section(gvb, "Технологии (чертежи)")

	# Right Column: TAKE
	var take_card := _make_column_card("ВАШИ ТРЕБОВАНИЯ (ПОЛУЧАЮ)", Color(0.98, 0.78, 0.28), Color(0.115, 0.095, 0.055, 0.92), Color(0.66, 0.50, 0.20, 0.92))
	cols.add_child(take_card["panel"])
	var tvb: VBoxContainer = take_card["vb"]

	_take_land_box = _make_section(tvb, "Территории партнёра (золотой контур)")
	var tm := _make_money_section(tvb, "Запрос средств из казны")
	_take_money_slider = tm["slider"]
	_take_money_spin = tm["spin"]
	_take_money_slider.value_changed.connect(func(v: float):
		if _syncing_money:
			return
		_syncing_money = true
		_take_money_spin.value = v
		_syncing_money = false
		_reevaluate()
	)
	_take_money_spin.value_changed.connect(func(v: float):
		if _syncing_money:
			return
		_syncing_money = true
		_take_money_slider.value = v
		_syncing_money = false
		_reevaluate()
	)
	_take_units_box = _make_section(tvb, "Запрос военной техники")
	_take_techs_box = _make_section(tvb, "Запрос технологий")

	# Bottom Balance Meter
	var bal_card := PanelContainer.new()
	bal_card.add_theme_stylebox_override("panel", _sb(Color(0.068, 0.092, 0.142, 0.96), Color(0.20, 0.30, 0.44, 1.0), 10, 10.0, 8.0))
	root.add_child(bal_card)
	var bvb := VBoxContainer.new()
	bvb.add_theme_constant_override("separation", 5)
	bal_card.add_child(bvb)

	var bh := HBoxContainer.new()
	bvb.add_child(bh)
	var btitle := Label.new()
	btitle.text = "БАЛАНС СДЕЛКИ"
	btitle.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	btitle.add_theme_font_override("font", IconLibrary.get_mono_font(true))
	btitle.add_theme_font_size_override("font_size", 11)
	btitle.add_theme_color_override("font_color", Color(0.76, 0.86, 0.96))
	bh.add_child(btitle)

	_balance_val_lbl = Label.new()
	_balance_val_lbl.add_theme_font_override("font", IconLibrary.get_mono_font(true))
	_balance_val_lbl.add_theme_font_size_override("font_size", 11)
	_balance_val_lbl.add_theme_color_override("font_color", Color(0.95, 0.97, 1.0))
	bh.add_child(_balance_val_lbl)

	_balance_bar = ProgressBar.new()
	_balance_bar.min_value = 0.0
	_balance_bar.max_value = 100.0
	_balance_bar.value = 50.0
	_balance_bar.show_percentage = false
	_balance_bar.custom_minimum_size = Vector2(0, 12)
	bvb.add_child(_balance_bar)

	_summary_lbl = Label.new()
	_summary_lbl.autowrap_mode = TextServer.AUTOWRAP_WORD
	_summary_lbl.add_theme_font_size_override("font_size", 11)
	_summary_lbl.add_theme_color_override("font_color", Color(0.84, 0.90, 0.96))
	bvb.add_child(_summary_lbl)

	# Normal Footer
	_normal_ftr = HBoxContainer.new()
	_normal_ftr.add_theme_constant_override("separation", 8)
	root.add_child(_normal_ftr)

	var cancel_b := Button.new()
	cancel_b.text = "Отмена"
	cancel_b.icon = IconLibrary.get_icon("back")
	cancel_b.custom_minimum_size = Vector2(116, 40)
	cancel_b.pressed.connect(close_dialog)
	_normal_ftr.add_child(cancel_b)

	_btn_send = Button.new()
	_btn_send.text = "Отправить предложение"
	_btn_send.icon = IconLibrary.get_icon("deal")
	_btn_send.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_btn_send.custom_minimum_size = Vector2(0, 40)
	_btn_send.add_theme_font_size_override("font_size", 13)
	_style_btn(_btn_send, Color(0.08, 0.34, 0.24, 0.96), Color(0.11, 0.44, 0.31, 1.0), Color(0.28, 0.84, 0.58, 1.0))
	_btn_send.pressed.connect(_on_send_pressed)
	_normal_ftr.add_child(_btn_send)

	# Incoming Multiplayer Proposal Footer
	_incoming_ftr = HBoxContainer.new()
	_incoming_ftr.visible = false
	_incoming_ftr.add_theme_constant_override("separation", 8)
	root.add_child(_incoming_ftr)

	var decl_b := Button.new()
	decl_b.text = "Отклонить"
	decl_b.icon = IconLibrary.get_icon("close")
	decl_b.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	decl_b.custom_minimum_size = Vector2(0, 40)
	_style_btn(decl_b, Color(0.42, 0.10, 0.12, 0.96), Color(0.54, 0.14, 0.16, 1.0), Color(0.92, 0.30, 0.30, 1.0))
	decl_b.pressed.connect(func():
		GameBridge.respond_territory_deal(_incoming_deal, false)
		close_dialog()
	)
	_incoming_ftr.add_child(decl_b)

	var acc_b := Button.new()
	acc_b.text = "Принять сделку"
	acc_b.icon = IconLibrary.get_icon("check")
	acc_b.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	acc_b.custom_minimum_size = Vector2(0, 40)
	_style_btn(acc_b, Color(0.08, 0.38, 0.22, 0.98), Color(0.11, 0.48, 0.29, 1.0), Color(0.30, 0.86, 0.56, 1.0))
	acc_b.pressed.connect(func():
		GameBridge.respond_territory_deal(_incoming_deal, true)
		AudioSynth.play_alliance()
		close_dialog()
	)
	_incoming_ftr.add_child(acc_b)


func _make_column_card(title: String, title_col: Color, bg: Color, border: Color) -> Dictionary:
	var pc := PanelContainer.new()
	pc.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	pc.size_flags_vertical = Control.SIZE_EXPAND_FILL
	pc.add_theme_stylebox_override("panel", _sb(bg, border, 10, 8.0, 8.0))
	var outer := VBoxContainer.new()
	outer.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	outer.size_flags_vertical = Control.SIZE_EXPAND_FILL
	outer.add_theme_constant_override("separation", 6)
	pc.add_child(outer)

	var lbl := Label.new()
	lbl.text = title
	lbl.add_theme_font_override("font", IconLibrary.get_mono_font(true))
	lbl.add_theme_font_size_override("font_size", 11)
	lbl.add_theme_color_override("font_color", title_col)
	outer.add_child(lbl)

	var sc := ScrollContainer.new()
	sc.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	sc.size_flags_vertical = Control.SIZE_EXPAND_FILL
	sc.horizontal_scroll_mode = ScrollContainer.SCROLL_MODE_DISABLED
	outer.add_child(sc)

	var vb := VBoxContainer.new()
	vb.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	vb.add_theme_constant_override("separation", 8)
	sc.add_child(vb)
	return {"panel": pc, "vb": vb}


func _make_section(parent: VBoxContainer, title: String) -> VBoxContainer:
	var wrap := VBoxContainer.new()
	wrap.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	wrap.add_theme_constant_override("separation", 4)
	parent.add_child(wrap)

	var lbl := Label.new()
	lbl.text = title
	lbl.add_theme_font_size_override("font_size", 11)
	lbl.add_theme_color_override("font_color", Color(0.68, 0.78, 0.90))
	wrap.add_child(lbl)

	var inner := VBoxContainer.new()
	inner.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	inner.add_theme_constant_override("separation", 4)
	wrap.add_child(inner)
	return inner


func _make_money_section(parent: VBoxContainer, title: String) -> Dictionary:
	var wrap := VBoxContainer.new()
	wrap.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	wrap.add_theme_constant_override("separation", 3)
	parent.add_child(wrap)

	var lbl := Label.new()
	lbl.text = title
	lbl.add_theme_font_size_override("font_size", 11)
	lbl.add_theme_color_override("font_color", Color(0.68, 0.78, 0.90))
	wrap.add_child(lbl)

	var row := HBoxContainer.new()
	row.add_theme_constant_override("separation", 6)
	wrap.add_child(row)

	var sl := HSlider.new()
	sl.min_value = 0.0
	sl.max_value = 5000.0
	sl.step = 50.0
	sl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	row.add_child(sl)

	var sp := SpinBox.new()
	sp.min_value = 0.0
	sp.max_value = 5000.0
	sp.step = 50.0
	sp.custom_minimum_size = Vector2(92, 28)
	row.add_child(sp)
	return {"slider": sl, "spin": sp}


func open_deal(partner_cid: int = 0) -> void:
	if GameBridge.sim == null:
		return
	_incoming_mode = false
	_incoming_deal = {}
	_title_lbl.text = "ТЕРРИТОРИАЛЬНАЯ СДЕЛКА И ОБМЕН"
	_partner_row.visible = true
	_mode_bar.visible = true
	_normal_ftr.visible = true
	_incoming_ftr.visible = false

	_populate_partners(partner_cid)
	_clear_land_selections(false)
	_rebuild_assets_ui()
	visible = true
	_set_map_selection_mode("deal_region")
	_sync_map_highlights()
	_reevaluate()


func open_incoming_proposal(deal: Dictionary) -> void:
	if GameBridge.sim == null:
		return
	_incoming_mode = true
	_incoming_deal = deal.duplicate(true)
	var prop_id := int(deal.get("proposer_id", 0))
	var pinfo: Dictionary = GameBridge.sim.call("get_country_info", prop_id)
	_title_lbl.text = "ВХОДЯЩАЯ СДЕЛКА ОТ: %s" % str(pinfo.get("name", "Игрок"))
	_partner_id = prop_id
	_partner_row.visible = false
	_mode_bar.visible = false
	_normal_ftr.visible = false
	_incoming_ftr.visible = true

	# From receiver's perspective, proposer's take = what receiver GIVES, proposer's give = what receiver GETS
	_give_regions.clear()
	for r in deal.get("take_regions", []):
		_give_regions.append(int(r))
	_take_regions.clear()
	for r in deal.get("give_regions", []):
		_take_regions.append(int(r))
	_give_polygons = deal.get("take_polygons", []).duplicate()
	_take_polygons = deal.get("give_polygons", []).duplicate()

	_rebuild_assets_ui()
	_syncing_money = true
	_give_money_spin.value = float(deal.get("take_money", 0.0))
	_give_money_slider.value = float(deal.get("take_money", 0.0))
	_take_money_spin.value = float(deal.get("give_money", 0.0))
	_take_money_slider.value = float(deal.get("give_money", 0.0))
	_syncing_money = false

	_rebuild_land_lists()
	_sync_map_highlights()
	var ev: Dictionary = GameBridge.sim.call("evaluate_territory_deal", _incoming_deal)
	_apply_eval_display(ev)
	visible = true


func close_dialog() -> void:
	visible = false
	_incoming_mode = false
	if map_ctrl != null:
		map_ctrl.clear_deal_highlights()
		if map_ctrl.tool_mode == "deal_region" or map_ctrl.tool_mode == "deal_lasso":
			map_ctrl.set_tool_mode("select")
	deal_closed.emit()


func _populate_partners(preferred_cid: int) -> void:
	_partner_opt.clear()
	_partner_ids.clear()
	if GameBridge.sim == null:
		return
	var all_c: Array = GameBridge.sim.call("get_all_countries_summary")
	var my_id := GameBridge.player_country_id
	var neighbors: Array = []
	var others: Array = []
	for c in all_c:
		var cid := int(c.get("id", 0))
		if cid <= 0 or cid == my_id or not bool(c.get("alive", true)):
			continue
		if bool(c.get("at_war_with_player", false)):
			continue
		var ci: Dictionary = GameBridge.sim.call("get_country_info", cid)
		if bool(ci.get("is_neighbor_of_player", false)):
			neighbors.append(c)
		else:
			others.append(c)
	var ordered: Array = []
	ordered.append_array(neighbors)
	ordered.append_array(others)
	var sel_idx := 0
	for i in range(ordered.size()):
		var c: Dictionary = ordered[i]
		var cid := int(c.get("id", 0))
		var prefix := "[Сосед] " if i < neighbors.size() else ""
		_partner_opt.add_item("%s%s" % [prefix, str(c.get("name", ""))])
		_partner_ids.append(cid)
		if cid == preferred_cid:
			sel_idx = i
	if not _partner_ids.is_empty():
		_partner_opt.select(sel_idx)
		_partner_id = _partner_ids[sel_idx]
	else:
		_partner_id = 0


func _on_partner_selected(idx: int) -> void:
	if idx < 0 or idx >= _partner_ids.size():
		return
	_partner_id = _partner_ids[idx]
	_clear_land_selections(false)
	_rebuild_assets_ui()
	_sync_map_highlights()
	_reevaluate()
	AudioSynth.play_click()


func _set_map_selection_mode(mode: String) -> void:
	if map_ctrl != null:
		map_ctrl.set_deal_context(_partner_id, _give_regions, _take_regions, _give_polygons, _take_polygons)
		map_ctrl.set_tool_mode(mode)
	var is_reg := (mode == "deal_region")
	_style_btn(_btn_mode_region,
		Color(0.10, 0.28, 0.42, 0.96) if is_reg else Color(0.08, 0.11, 0.16, 0.92),
		Color(0.14, 0.36, 0.54, 1.0),
		Color(0.32, 0.78, 0.98, 1.0) if is_reg else Color(0.20, 0.28, 0.40, 1.0))
	_style_btn(_btn_mode_lasso,
		Color(0.38, 0.22, 0.08, 0.96) if not is_reg else Color(0.08, 0.11, 0.16, 0.92),
		Color(0.48, 0.28, 0.10, 1.0),
		Color(0.98, 0.72, 0.24, 1.0) if not is_reg else Color(0.20, 0.28, 0.40, 1.0))
	_hint_lbl.text = (
		"Режим «По областям»: кликните ЛКМ по вашей области (бирюзовый) или области партнёра (золотой). Повторный клик снимает выделение."
		if is_reg else
		"Режим «Лассо сделки»: зажмите ЛКМ и обведите произвольный участок своей или чужой земли на карте."
	)


func _clear_land_selections(play_snd: bool = true) -> void:
	_give_regions.clear()
	_take_regions.clear()
	_give_polygons.clear()
	_take_polygons.clear()
	_rebuild_land_lists()
	_sync_map_highlights()
	_reevaluate()
	if play_snd:
		AudioSynth.play_click()


func _sync_map_highlights() -> void:
	if map_ctrl != null:
		map_ctrl.set_deal_context(_partner_id, _give_regions, _take_regions, _give_polygons, _take_polygons)


func _on_map_region_toggled(rid: int, is_give: bool) -> void:
	if not visible or _incoming_mode or rid <= 0:
		return
	var arr := _give_regions if is_give else _take_regions
	var idx := arr.find(rid)
	if idx >= 0:
		arr.remove_at(idx)
	else:
		arr.append(rid)
	_rebuild_land_lists()
	_sync_map_highlights()
	_reevaluate()
	AudioSynth.play_click()


func _on_map_polygon_added(poly: PackedVector2Array, is_give: bool) -> void:
	if not visible or _incoming_mode or poly.size() < 3:
		return
	if is_give:
		_give_polygons.append(poly)
	else:
		_take_polygons.append(poly)
	_rebuild_land_lists()
	_sync_map_highlights()
	_reevaluate()
	AudioSynth.play_confirm()


func _rebuild_land_lists() -> void:
	for ch in _give_land_box.get_children():
		ch.queue_free()
	for ch in _take_land_box.get_children():
		ch.queue_free()

	_populate_land_box(_give_land_box, _give_regions, _give_polygons, true)
	_populate_land_box(_take_land_box, _take_regions, _take_polygons, false)


func _populate_land_box(box: VBoxContainer, regs: Array[int], polys: Array, is_give: bool) -> void:
	if regs.is_empty() and polys.is_empty():
		var empty := Label.new()
		empty.text = "Нет выделенных земель — кликните по карте"
		empty.add_theme_font_size_override("font_size", 10)
		empty.add_theme_color_override("font_color", Color(0.50, 0.58, 0.70))
		box.add_child(empty)
		return
	for rid in regs:
		var rinfo: Dictionary = GameBridge.sim.call("get_region_info", rid) if GameBridge.sim != null else {}
		var rname := "%s (г. %s)" % [str(rinfo.get("name", "Область")), str(rinfo.get("city_name", ""))]
		var row := _make_chip_row(rname, is_give)
		var del_b: Button = row["del"]
		del_b.visible = not _incoming_mode
		del_b.pressed.connect(func():
			regs.erase(rid)
			_rebuild_land_lists()
			_sync_map_highlights()
			_reevaluate()
		)
		box.add_child(row["node"])
	for pi in range(polys.size()):
		var row_p := _make_chip_row("Зона Лассо #%d" % (pi + 1), is_give)
		var del_p: Button = row_p["del"]
		del_p.visible = not _incoming_mode
		var cap_idx := pi
		del_p.pressed.connect(func():
			if cap_idx < polys.size():
				polys.remove_at(cap_idx)
			_rebuild_land_lists()
			_sync_map_highlights()
			_reevaluate()
		)
		box.add_child(row_p["node"])


func _make_chip_row(label_txt: String, is_give: bool) -> Dictionary:
	var pc := PanelContainer.new()
	var col := Color(0.10, 0.24, 0.26, 0.90) if is_give else Color(0.26, 0.20, 0.08, 0.90)
	var brd := Color(0.26, 0.78, 0.72, 0.90) if is_give else Color(0.94, 0.72, 0.24, 0.90)
	pc.add_theme_stylebox_override("panel", _sb(col, brd, 6, 6.0, 3.0))
	var hb := HBoxContainer.new()
	hb.add_theme_constant_override("separation", 4)
	pc.add_child(hb)
	var lbl := Label.new()
	lbl.text = label_txt
	lbl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	lbl.text_overrun_behavior = TextServer.OVERRUN_TRIM_ELLIPSIS
	lbl.add_theme_font_size_override("font_size", 11)
	hb.add_child(lbl)
	var del := Button.new()
	del.icon = IconLibrary.get_icon("close")
	del.custom_minimum_size = Vector2(22, 22)
	del.flat = true
	hb.add_child(del)
	return {"node": pc, "del": del}


func _rebuild_assets_ui() -> void:
	_give_unit_spins.clear()
	_take_unit_spins.clear()
	_give_tech_checks.clear()
	_take_tech_checks.clear()
	for ch in _give_units_box.get_children():
		ch.queue_free()
	for ch in _take_units_box.get_children():
		ch.queue_free()
	for ch in _give_techs_box.get_children():
		ch.queue_free()
	for ch in _take_techs_box.get_children():
		ch.queue_free()

	if GameBridge.sim == null or _partner_id <= 0:
		return
	var assets: Dictionary = GameBridge.sim.call("get_territory_deal_assets", GameBridge.player_country_id, _partner_id)
	if not bool(assets.get("valid", false)):
		return

	var prop: Dictionary = assets.get("proposer", {})
	var part: Dictionary = assets.get("partner", {})

	var my_tr := maxf(0.0, float(prop.get("treasury", 0.0)))
	var pa_tr := maxf(0.0, float(part.get("treasury", 0.0)))
	_syncing_money = true
	_give_money_slider.max_value = maxf(100.0, my_tr)
	_give_money_spin.max_value = maxf(100.0, my_tr)
	_give_money_slider.value = 0.0
	_give_money_spin.value = 0.0
	_give_money_slider.editable = not _incoming_mode and my_tr > 0.0
	_give_money_spin.editable = not _incoming_mode and my_tr > 0.0

	_take_money_slider.max_value = maxf(100.0, pa_tr)
	_take_money_spin.max_value = maxf(100.0, pa_tr)
	_take_money_slider.value = 0.0
	_take_money_spin.value = 0.0
	_take_money_slider.editable = not _incoming_mode and pa_tr > 0.0
	_take_money_spin.editable = not _incoming_mode and pa_tr > 0.0
	_syncing_money = false

	_populate_units_box(_give_units_box, prop.get("units", []), _give_unit_spins)
	_populate_units_box(_take_units_box, part.get("units", []), _take_unit_spins)
	_populate_techs_box(_give_techs_box, prop.get("techs", []), _give_tech_checks)
	_populate_techs_box(_take_techs_box, part.get("techs", []), _take_tech_checks)


func _populate_units_box(box: VBoxContainer, uarr: Array, store: Dictionary) -> void:
	if uarr.is_empty():
		var l := Label.new()
		l.text = "Нет доступной техники"
		l.add_theme_font_size_override("font_size", 10)
		l.add_theme_color_override("font_color", Color(0.50, 0.58, 0.70))
		box.add_child(l)
		return
	for u in uarr:
		var tid := str(u.get("type_id", ""))
		var cnt := int(u.get("count", 0))
		var row := HBoxContainer.new()
		row.add_theme_constant_override("separation", 4)
		box.add_child(row)
		var lbl := Label.new()
		lbl.text = "%s (%d)" % [str(u.get("name", tid)), cnt]
		lbl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		lbl.text_overrun_behavior = TextServer.OVERRUN_TRIM_ELLIPSIS
		lbl.add_theme_font_size_override("font_size", 10)
		row.add_child(lbl)
		var sp := SpinBox.new()
		sp.min_value = 0
		sp.max_value = cnt
		sp.step = 1
		sp.custom_minimum_size = Vector2(66, 24)
		sp.editable = not _incoming_mode
		sp.value_changed.connect(func(_v: float): _reevaluate())
		row.add_child(sp)
		store[tid] = sp


func _populate_techs_box(box: VBoxContainer, tarr: Array, store: Dictionary) -> void:
	if tarr.is_empty():
		var l := Label.new()
		l.text = "Нет уникальных технологий"
		l.add_theme_font_size_override("font_size", 10)
		l.add_theme_color_override("font_color", Color(0.50, 0.58, 0.70))
		box.add_child(l)
		return
	for t in tarr:
		var tid := str(t.get("id", ""))
		var cb := CheckBox.new()
		cb.text = str(t.get("name", tid))
		cb.add_theme_font_size_override("font_size", 10)
		cb.disabled = _incoming_mode
		cb.toggled.connect(func(_on: bool): _reevaluate())
		box.add_child(cb)
		store[tid] = cb


func build_deal_dict() -> Dictionary:
	var g_units: Dictionary = {}
	for k: String in _give_unit_spins.keys():
		var v := int((_give_unit_spins[k] as SpinBox).value)
		if v > 0:
			g_units[k] = v
	var t_units: Dictionary = {}
	for k: String in _take_unit_spins.keys():
		var v := int((_take_unit_spins[k] as SpinBox).value)
		if v > 0:
			t_units[k] = v
	var g_techs: Array = []
	for k: String in _give_tech_checks.keys():
		if (_give_tech_checks[k] as CheckBox).button_pressed:
			g_techs.append(k)
	var t_techs: Array = []
	for k: String in _take_tech_checks.keys():
		if (_take_tech_checks[k] as CheckBox).button_pressed:
			t_techs.append(k)

	# Serialize polygons cleanly so they work identically locally and over JSON/ENet multiplayer!
	var g_polys_ser: Array = []
	for poly in _give_polygons:
		var arr: Array = []
		for p in poly:
			arr.append([p.x, p.y])
		g_polys_ser.append(arr)
	var t_polys_ser: Array = []
	for poly in _take_polygons:
		var arr: Array = []
		for p in poly:
			arr.append([p.x, p.y])
		t_polys_ser.append(arr)

	return {
		"proposer_id": GameBridge.player_country_id,
		"target_id": _partner_id,
		"give_regions": _give_regions.duplicate(),
		"take_regions": _take_regions.duplicate(),
		"give_polygons": g_polys_ser,
		"take_polygons": t_polys_ser,
		"give_money": _give_money_spin.value,
		"take_money": _take_money_spin.value,
		"give_units": g_units,
		"take_units": t_units,
		"give_techs": g_techs,
		"take_techs": t_techs,
	}


func _reevaluate() -> void:
	if _incoming_mode or GameBridge.sim == null or _partner_id <= 0:
		return
	var ev: Dictionary = GameBridge.sim.call("evaluate_territory_deal", build_deal_dict())
	_apply_eval_display(ev)


func _apply_eval_display(ev: Dictionary) -> void:
	var bal := float(ev.get("balance_pct", 50.0))
	var acc := bool(ev.get("accepted", false))
	var valid := bool(ev.get("valid", false))
	var ov := int(ev.get("offer_value", 0))
	var rv := int(ev.get("request_value", 0))
	_balance_bar.value = bal
	_balance_val_lbl.text = "Отдаю: %d  |  Получаю: %d" % [ov, rv]
	_summary_lbl.text = str(ev.get("summary", ""))

	var fill_col := Color(0.24, 0.84, 0.54) if acc else (Color(0.95, 0.72, 0.24) if bal >= 38.0 else Color(0.92, 0.32, 0.30))
	var fill_sb := StyleBoxFlat.new()
	fill_sb.bg_color = fill_col
	fill_sb.set_corner_radius_all(5)
	_balance_bar.add_theme_stylebox_override("fill", fill_sb)
	_summary_lbl.add_theme_color_override("font_color", fill_col.lightened(0.25))

	if not _incoming_mode:
		_btn_send.disabled = not valid


func _on_send_pressed() -> void:
	if GameBridge.sim == null or _partner_id <= 0:
		return
	var deal := build_deal_dict()
	var res: Dictionary = GameBridge.propose_territory_deal(deal)
	if bool(res.get("ok", false)):
		AudioSynth.play_alliance()
		if bool(res.get("pending_mp", false)):
			_summary_lbl.text = str(res.get("message", "Предложение отправлено..."))
			_summary_lbl.add_theme_color_override("font_color", Color(0.45, 0.82, 1.0))
		else:
			close_dialog()
	else:
		AudioSynth.play_diplo_reject()
		_summary_lbl.text = str(res.get("message", "Сделка отклонена."))
		_summary_lbl.add_theme_color_override("font_color", Color(0.96, 0.44, 0.40))


func _on_deal_resolved(ok: bool, msg: String) -> void:
	deal_executed.emit(ok, msg)
	if visible and not ok and msg != "":
		_summary_lbl.text = msg
		_summary_lbl.add_theme_color_override("font_color", Color(0.96, 0.44, 0.40))
