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
var _give_poly_labels: Array[String] = []
var _take_poly_labels: Array[String] = []
var _minimized_for_map: bool = false
var _current_sel_mode: String = "deal_lasso_take"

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
var _btn_mode_lasso_give: Button
var _btn_mode_lasso_take: Button
var _btn_mode_region: Button
var _btn_clear_sel: Button
var _btn_minimize: Button
var _chk_whole_regions: CheckBox
var _body_container: VBoxContainer
var _hint_lbl: Label

var _give_land_box: VBoxContainer
var _take_land_box: VBoxContainer
var _give_units_box: VBoxContainer
var _take_units_box: VBoxContainer
var _give_techs_box: VBoxContainer
var _take_techs_box: VBoxContainer

var _balance_bar: ProgressBar
var _balance_val_lbl: Label
var _breakdown_lbl: Label
var _share_lbl: Label
var _summary_lbl: Label

var _normal_ftr: HBoxContainer
var _btn_send: Button
var _incoming_ftr: HBoxContainer
var _top_offset: float = 74.0


func set_top_offset(y_px: float) -> void:
	var clamped := maxf(48.0, y_px)
	if absf(clamped - _top_offset) < 1.0:
		return
	_top_offset = clamped
	_fit_to_viewport()


func _ready() -> void:
	visible = false
	custom_minimum_size = Vector2(540, 520)
	set_anchors_and_offsets_preset(Control.PRESET_RIGHT_WIDE)
	add_theme_stylebox_override("panel", DesignTokens.make_backdrop_frame(14, 12))
	DesignTokens.attach_glass_blur(self, 0.86, 1.9, DesignTokens.BORDER_HOVER, true)
	DesignTokens.attach_corner_ticks(self, DesignTokens.ACCENT_AMBER, 10.0, 1.5)
	_build_ui()
	get_viewport().size_changed.connect(_fit_to_viewport)
	_fit_to_viewport()
	GameBridge.territory_deal_resolved.connect(_on_deal_resolved)


func _fit_to_viewport() -> void:
	var vp := get_viewport_rect().size
	if vp.x < 100.0 or vp.y < 100.0:
		vp = Vector2(1600, 900)
	if _minimized_for_map:
		var mw := minf(480.0, vp.x - 66.0)
		offset_right = -10.0
		offset_left = -10.0 - mw
		offset_top = _top_offset
		offset_bottom = (_top_offset + 130.0) - vp.y
		return
	var w := minf(560.0, vp.x - 66.0)
	offset_right = -10.0
	offset_left = -10.0 - w
	offset_top = _top_offset
	offset_bottom = -48.0


func _sb(bg: Color, border: Color, rad: int = 1, px: float = 10.0, py: float = 7.0) -> StyleBoxFlat:
	return DesignTokens.make_flat(bg, border, clampi(rad, 0, 2), 1, int(round(px)), int(round(py)))


func _style_btn(btn: Button, bg: Color, hov: Color, border: Color) -> void:
	btn.add_theme_stylebox_override("normal", _sb(bg, border, 1, 10.0, 6.0))
	btn.add_theme_stylebox_override("hover", _sb(hov, border.lightened(0.18), 1, 10.0, 6.0))
	btn.add_theme_stylebox_override("pressed", _sb(bg.darkened(0.16), DesignTokens.ACCENT_AMBER, 1, 10.0, 6.0))


func bind_map(ctrl: WorldMapController) -> void:
	map_ctrl = ctrl
	if map_ctrl != null:
		if not map_ctrl.deal_region_toggled.is_connected(_on_map_region_toggled):
			map_ctrl.deal_region_toggled.connect(_on_map_region_toggled)
		if not map_ctrl.deal_polygon_added.is_connected(_on_map_polygon_added):
			map_ctrl.deal_polygon_added.connect(_on_map_polygon_added)
		if map_ctrl.has_signal("deal_lasso_completed") and not map_ctrl.deal_lasso_completed.is_connected(_on_map_lasso_completed):
			map_ctrl.deal_lasso_completed.connect(_on_map_lasso_completed)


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

	_btn_minimize = Button.new()
	_btn_minimize.text = "На карту"
	_btn_minimize.tooltip_text = "Свернуть панель, чтобы удобно обводить территории лассо на карте"
	_btn_minimize.custom_minimum_size = Vector2(88, 28)
	DesignTokens.style_button(_btn_minimize, "recessed", 8, 4)
	_btn_minimize.pressed.connect(_toggle_minimize)
	hdr.add_child(_btn_minimize)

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

	# On-map selection mode bar (Dedicated Give-Lasso, Take-Lasso, and Region Click!)
	_mode_bar = HBoxContainer.new()
	_mode_bar.add_theme_constant_override("separation", 6)
	root.add_child(_mode_bar)

	_btn_mode_lasso_give = Button.new()
	_btn_mode_lasso_give.text = "Лассо: Отдать"
	_btn_mode_lasso_give.icon = IconLibrary.get_icon("lasso")
	_btn_mode_lasso_give.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_btn_mode_lasso_give.custom_minimum_size = Vector2(0, 32)
	_btn_mode_lasso_give.pressed.connect(func(): _set_map_selection_mode("deal_lasso_give"))
	_mode_bar.add_child(_btn_mode_lasso_give)

	_btn_mode_lasso_take = Button.new()
	_btn_mode_lasso_take.text = "Лассо: Взять"
	_btn_mode_lasso_take.icon = IconLibrary.get_icon("lasso")
	_btn_mode_lasso_take.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_btn_mode_lasso_take.custom_minimum_size = Vector2(0, 32)
	_btn_mode_lasso_take.pressed.connect(func(): _set_map_selection_mode("deal_lasso_take"))
	_mode_bar.add_child(_btn_mode_lasso_take)

	_btn_mode_region = Button.new()
	_btn_mode_region.text = "Области"
	_btn_mode_region.icon = IconLibrary.get_icon("city")
	_btn_mode_region.custom_minimum_size = Vector2(102, 32)
	_btn_mode_region.pressed.connect(func(): _set_map_selection_mode("deal_region"))
	_mode_bar.add_child(_btn_mode_region)

	_btn_clear_sel = Button.new()
	_btn_clear_sel.text = "Сброс"
	_btn_clear_sel.icon = IconLibrary.get_icon("close")
	_btn_clear_sel.custom_minimum_size = Vector2(82, 32)
	_btn_clear_sel.pressed.connect(_clear_land_selections)
	_mode_bar.add_child(_btn_clear_sel)

	_chk_whole_regions = CheckBox.new()
	_chk_whole_regions.text = "Захватывать лассом целые области (иначе — точный контур границ)"
	_chk_whole_regions.button_pressed = false
	_chk_whole_regions.add_theme_font_size_override("font_size", 11)
	_chk_whole_regions.add_theme_color_override("font_color", Color(0.76, 0.84, 0.94))
	root.add_child(_chk_whole_regions)

	_hint_lbl = Label.new()
	_hint_lbl.autowrap_mode = TextServer.AUTOWRAP_WORD
	_hint_lbl.add_theme_font_size_override("font_size", 11)
	_hint_lbl.add_theme_color_override("font_color", Color(0.64, 0.78, 0.94))
	_hint_lbl.text = "Зажмите ЛКМ и обведите территории лассо (ПКМ — двигать карту). Затем нажмите «Спросить / Отправить»."
	root.add_child(_hint_lbl)

	_body_container = VBoxContainer.new()
	_body_container.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_body_container.size_flags_vertical = Control.SIZE_EXPAND_FILL
	_body_container.add_theme_constant_override("separation", 8)
	root.add_child(_body_container)

	# Two-Column Deal Conditions Area
	var cols := HBoxContainer.new()
	cols.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	cols.size_flags_vertical = Control.SIZE_EXPAND_FILL
	cols.add_theme_constant_override("separation", 8)
	_body_container.add_child(cols)

	# Left Column: GIVE
	var give_card := _make_column_card("ВАШЕ ПРЕДЛОЖЕНИЕ (ОТДАЮ)", DesignTokens.ACCENT_BLUE, DesignTokens.BG_RECESSED, DesignTokens.ACCENT_BLUE)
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
	var take_card := _make_column_card("ВАШИ ТРЕБОВАНИЯ (ПОЛУЧАЮ)", DesignTokens.ACCENT_AMBER, DesignTokens.BG_RECESSED, DesignTokens.ACCENT_AMBER)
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
	bal_card.add_theme_stylebox_override("panel", DesignTokens.make_recessed_cell(10, 8))
	_body_container.add_child(bal_card)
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

	_share_lbl = Label.new()
	_share_lbl.visible = false
	_share_lbl.add_theme_font_override("font", IconLibrary.get_mono_font(true))
	_share_lbl.add_theme_font_size_override("font_size", 11)
	_share_lbl.add_theme_color_override("font_color", DesignTokens.ACCENT_AMBER)
	bvb.add_child(_share_lbl)

	_breakdown_lbl = Label.new()
	_breakdown_lbl.visible = false
	_breakdown_lbl.autowrap_mode = TextServer.AUTOWRAP_WORD
	_breakdown_lbl.add_theme_font_override("font", IconLibrary.get_mono_font(false))
	_breakdown_lbl.add_theme_font_size_override("font_size", 10)
	_breakdown_lbl.add_theme_color_override("font_color", DesignTokens.TEXT_SECONDARY)
	bvb.add_child(_breakdown_lbl)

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
	_btn_send.text = "СПРОСИТЬ / ОТПРАВИТЬ ПРЕДЛОЖЕНИЕ"
	_btn_send.icon = IconLibrary.get_icon("deal")
	_btn_send.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_btn_send.custom_minimum_size = Vector2(0, 38)
	DesignTokens.style_chamfer_cta(_btn_send, "sage", 9.0, 12, 6)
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
	pc.add_theme_stylebox_override("panel", _sb(bg, border, 1, 8.0, 8.0))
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


func _toggle_minimize() -> void:
	_minimized_for_map = not _minimized_for_map
	if _body_container != null:
		_body_container.visible = not _minimized_for_map
	if _partner_row != null and not _incoming_mode:
		_partner_row.visible = not _minimized_for_map
	if _chk_whole_regions != null and not _incoming_mode:
		_chk_whole_regions.visible = not _minimized_for_map
	if _btn_minimize != null:
		_btn_minimize.text = "Развернуть" if _minimized_for_map else "На карту"
		DesignTokens.style_button(_btn_minimize, "amber" if _minimized_for_map else "recessed", 8, 4)
	_fit_to_viewport()
	AudioSynth.play_click()


func _decode_polys_array(raw_polys: Array) -> Array:
	var out: Array = []
	for rp in raw_polys:
		var pv := PackedVector2Array()
		if rp is PackedVector2Array:
			pv = rp.duplicate()
		elif rp is Array:
			for pt in rp:
				if pt is Vector2:
					pv.append(pt)
				elif pt is Array and (pt as Array).size() >= 2:
					pv.append(Vector2(float(pt[0]), float(pt[1])))
		if pv.size() >= 3:
			out.append(pv)
	return out


func open_deal(partner_cid: int = 0, initial_mode: String = "deal_lasso_take") -> void:
	if GameBridge.sim == null:
		return
	_incoming_mode = false
	_incoming_deal = {}
	_minimized_for_map = false
	_body_container.visible = true
	_btn_minimize.visible = true
	_btn_minimize.text = "На карту"
	DesignTokens.style_button(_btn_minimize, "recessed", 8, 4)
	_title_lbl.text = "ПЕРЕДАЧА И ОБМЕН ТЕРРИТОРИЯМИ"
	_partner_row.visible = true
	_mode_bar.visible = true
	_chk_whole_regions.visible = true
	_normal_ftr.visible = true
	_incoming_ftr.visible = false
	_fit_to_viewport()

	_populate_partners(partner_cid)
	_clear_land_selections(false)
	_rebuild_assets_ui()
	visible = true
	_set_map_selection_mode(initial_mode)
	_sync_map_highlights()
	_reevaluate()


func open_incoming_proposal(deal: Dictionary) -> void:
	if GameBridge.sim == null:
		return
	_incoming_mode = true
	_incoming_deal = deal.duplicate(true)
	_minimized_for_map = false
	_body_container.visible = true
	_btn_minimize.visible = true
	_btn_minimize.text = "На карту"
	DesignTokens.style_button(_btn_minimize, "recessed", 8, 4)
	var prop_id := int(deal.get("proposer_id", 0))
	var pinfo: Dictionary = GameBridge.sim.call("get_country_info", prop_id)
	_title_lbl.text = "ЗАПРОС НА ТЕРРИТОРИИ ОТ: %s" % str(pinfo.get("name", "Игрок"))
	_partner_id = prop_id
	_partner_row.visible = false
	_mode_bar.visible = false
	_chk_whole_regions.visible = false
	_normal_ftr.visible = false
	_incoming_ftr.visible = true
	_hint_lbl.text = "Бирюзовый контур — отдаёте вы, золотой — получаете вы. Осмотрите карту (ПКМ для сдвига) и примите решение."
	_fit_to_viewport()

	# From receiver's perspective, proposer's take = what receiver GIVES, proposer's give = what receiver GETS
	_give_regions.clear()
	for r in deal.get("take_regions", []):
		_give_regions.append(int(r))
	_take_regions.clear()
	for r in deal.get("give_regions", []):
		_take_regions.append(int(r))
	_give_polygons = _decode_polys_array(deal.get("take_polygons", []))
	_take_polygons = _decode_polys_array(deal.get("give_polygons", []))
	_give_poly_labels.clear()
	for gp in _give_polygons:
		var pr_g: Dictionary = GameBridge.sim.call("preview_deal_lasso_polygon", GameBridge.player_country_id, _partner_id, gp, "give")
		_give_poly_labels.append(str(pr_g.get("give_summary", "Зона Лассо")))
	_take_poly_labels.clear()
	for tp in _take_polygons:
		var pr_t: Dictionary = GameBridge.sim.call("preview_deal_lasso_polygon", GameBridge.player_country_id, _partner_id, tp, "take")
		_take_poly_labels.append(str(pr_t.get("take_summary", "Зона Лассо")))

	_rebuild_assets_ui()
	_syncing_money = true
	_give_money_spin.value = float(deal.get("take_money", 0.0))
	_give_money_slider.value = float(deal.get("take_money", 0.0))
	_take_money_spin.value = float(deal.get("give_money", 0.0))
	_take_money_slider.value = float(deal.get("give_money", 0.0))
	_syncing_money = false

	# Mirror requested/offered units & techs into UI controls so receiver sees full deal details!
	var in_give_units: Dictionary = deal.get("take_units", {})
	for k in in_give_units.keys():
		if _give_unit_spins.has(k):
			(_give_unit_spins[k] as SpinBox).value = float(in_give_units[k])
	var in_take_units: Dictionary = deal.get("give_units", {})
	for k in in_take_units.keys():
		if _take_unit_spins.has(k):
			(_take_unit_spins[k] as SpinBox).value = float(in_take_units[k])
	for tk in deal.get("take_techs", []):
		if _give_tech_checks.has(str(tk)):
			(_give_tech_checks[str(tk)] as CheckBox).button_pressed = true
	for tk in deal.get("give_techs", []):
		if _take_tech_checks.has(str(tk)):
			(_take_tech_checks[str(tk)] as CheckBox).button_pressed = true

	_rebuild_land_lists()
	_sync_map_highlights()
	if map_ctrl != null and map_ctrl.has_method("focus_on_deal_zones"):
		map_ctrl.call("focus_on_deal_zones")
	var ev: Dictionary = GameBridge.sim.call("evaluate_territory_deal", _incoming_deal)
	_apply_eval_display(ev)
	visible = true


func close_dialog() -> void:
	visible = false
	_incoming_mode = false
	_minimized_for_map = false
	if map_ctrl != null:
		map_ctrl.clear_deal_highlights()
		if map_ctrl.tool_mode in ["deal_region", "deal_lasso", "deal_lasso_give", "deal_lasso_take"]:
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
		if bool(c.get("is_neighbor_of_player", false)):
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
	_current_sel_mode = mode
	if map_ctrl != null:
		map_ctrl.set_deal_context(_partner_id, _give_regions, _take_regions, _give_polygons, _take_polygons)
		map_ctrl.set_tool_mode(mode)
	DesignTokens.style_button(_btn_mode_lasso_give, "steel" if mode == "deal_lasso_give" else "recessed", 8, 4)
	DesignTokens.style_button(_btn_mode_lasso_take, "amber" if mode == "deal_lasso_take" else "recessed", 8, 4)
	DesignTokens.style_button(_btn_mode_region, "steel" if mode == "deal_region" else "recessed", 8, 4)
	if mode == "deal_lasso_give":
		_hint_lbl.text = "ЛАССО ОТДАТЬ (бирюзовый): зажмите ЛКМ и обведите СВОИ земли, которые хотите передать партнёру (ПКМ — двигать карту). Затем нажмите «Спросить»."
	elif mode == "deal_lasso_take":
		_hint_lbl.text = "ЛАССО ВЗЯТЬ (золотой): зажмите ЛКМ и обведите земли ПАРТНЁРА, которые хотите запросить себе (ПКМ — двигать карту). Затем нажмите «Спросить»."
	else:
		_hint_lbl.text = "ПО ОБЛАСТЯМ: кликайте ЛКМ по своим областям (отдать) или областям партнёра (взять). Повторный клик снимает выделение."


func _clear_land_selections(play_snd: bool = true) -> void:
	_give_regions.clear()
	_take_regions.clear()
	_give_polygons.clear()
	_take_polygons.clear()
	_give_poly_labels.clear()
	_take_poly_labels.clear()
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
		_give_poly_labels.append("Зона Лассо #%d" % _give_polygons.size())
	else:
		_take_polygons.append(poly)
		_take_poly_labels.append("Зона Лассо #%d" % _take_polygons.size())
	_rebuild_land_lists()
	_sync_map_highlights()
	_reevaluate()
	AudioSynth.play_confirm()


func _on_map_lasso_completed(poly: PackedVector2Array, preview: Dictionary, mode: String) -> void:
	if not visible or _incoming_mode or poly.size() < 3:
		return
	var whole_regs := _chk_whole_regions != null and _chk_whole_regions.button_pressed
	var added_any := false
	var g_cells := int(preview.get("give_cells", 0))
	var t_cells := int(preview.get("take_cells", 0))

	if (mode == "give" or mode == "auto") and g_cells > 0:
		if whole_regs:
			var g_rids: PackedInt32Array = preview.get("give_region_ids", PackedInt32Array())
			for rid in g_rids:
				if rid > 0 and _give_regions.find(rid) < 0:
					_give_regions.append(rid)
					added_any = true
			if not added_any:
				_give_polygons.append(poly)
				_give_poly_labels.append(str(preview.get("give_summary", "Участок")))
				added_any = true
		else:
			_give_polygons.append(poly)
			_give_poly_labels.append(str(preview.get("give_summary", "Участок")))
			added_any = true

	if (mode == "take" or mode == "auto") and t_cells > 0:
		if whole_regs:
			var t_rids: PackedInt32Array = preview.get("take_region_ids", PackedInt32Array())
			for rid in t_rids:
				if rid > 0 and _take_regions.find(rid) < 0:
					_take_regions.append(rid)
					added_any = true
			if not added_any:
				_take_polygons.append(poly)
				_take_poly_labels.append(str(preview.get("take_summary", "Участок")))
				added_any = true
		else:
			_take_polygons.append(poly)
			_take_poly_labels.append(str(preview.get("take_summary", "Участок")))
			added_any = true

	if added_any:
		_rebuild_land_lists()
		_sync_map_highlights()
		_reevaluate()
		AudioSynth.play_confirm()
		if _minimized_for_map:
			var g_cnt := _give_regions.size() + _give_polygons.size()
			var t_cnt := _take_regions.size() + _take_polygons.size()
			_hint_lbl.text = "Выделено зон — Отдать: %d | Взять: %d. Обведите ещё или нажмите «Развернуть», чтобы спросить страну." % [g_cnt, t_cnt]


func _rebuild_land_lists() -> void:
	for ch in _give_land_box.get_children():
		ch.queue_free()
	for ch in _take_land_box.get_children():
		ch.queue_free()

	_populate_land_box(_give_land_box, _give_regions, _give_polygons, _give_poly_labels, true)
	_populate_land_box(_take_land_box, _take_regions, _take_polygons, _take_poly_labels, false)


func _populate_land_box(box: VBoxContainer, regs: Array[int], polys: Array, poly_labels: Array[String], is_give: bool) -> void:
	if regs.is_empty() and polys.is_empty():
		var empty := Label.new()
		empty.text = "Обведите лассо на карте или кликните по области"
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
		var plbl := poly_labels[pi] if pi < poly_labels.size() and poly_labels[pi] != "" else ("Зона Лассо #%d" % (pi + 1))
		var row_p := _make_chip_row("Лассо #%d: %s" % [pi + 1, plbl], is_give)
		var del_p: Button = row_p["del"]
		del_p.visible = not _incoming_mode
		var cap_idx := pi
		del_p.pressed.connect(func():
			if cap_idx < polys.size():
				polys.remove_at(cap_idx)
			if cap_idx < poly_labels.size():
				poly_labels.remove_at(cap_idx)
			_rebuild_land_lists()
			_sync_map_highlights()
			_reevaluate()
		)
		box.add_child(row_p["node"])


func _make_chip_row(label_txt: String, is_give: bool) -> Dictionary:
	var pc := PanelContainer.new()
	var col := Color(0.10, 0.24, 0.26, 0.90) if is_give else Color(0.26, 0.20, 0.08, 0.90)
	var brd := Color(0.26, 0.78, 0.72, 0.90) if is_give else Color(0.94, 0.72, 0.24, 0.90)
	pc.add_theme_stylebox_override("panel", _sb(col, brd, 1, 6.0, 3.0))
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
	var is_hum := bool(ev.get("target_is_human", false))
	var ov := int(ev.get("offer_value", 0))
	var rv := int(ev.get("request_value", 0))
	var req_ov := int(ev.get("required_offer", rv))
	_balance_bar.value = 100.0 if (is_hum and valid) else bal
	_balance_val_lbl.text = "Отдаю: %d  |  Требуется: %d%s" % [ov, req_ov, "  [ИГРОК]" if is_hum else ""]

	var share_pct := float(ev.get("homeland_share_pct", 0.0))
	var markup := float(ev.get("homeland_markup_mult", 1.0))
	var b_pop := int(ev.get("breakdown_pop_gdp", 0))
	var b_bld := int(ev.get("breakdown_buildings", 0))
	var b_res := int(ev.get("breakdown_resources", 0))
	var b_geo := int(ev.get("breakdown_geo", 0))
	var has_take_land := int(ev.get("take_cells", 0)) > 0
	if _share_lbl != null:
		_share_lbl.visible = has_take_land
		if has_take_land:
			_share_lbl.text = "Доля от территории и ВВП продавца: %.1f%%  |  Наценка за родину: x%.2f" % [share_pct, markup]
			_share_lbl.add_theme_color_override("font_color", DesignTokens.ACCENT_RED if share_pct > 25.0 else (DesignTokens.ACCENT_AMBER if share_pct > 3.0 else DesignTokens.ACCENT_GREEN))
	if _breakdown_lbl != null:
		_breakdown_lbl.visible = has_take_land
		if has_take_land:
			_breakdown_lbl.text = "Оценка земли: Население и ВВП %d | Заводы и оборона %d | Недра %d | Порты/стратег. %d" % [b_pop, b_bld, b_res, b_geo]

	_summary_lbl.text = str(ev.get("summary", ""))

	var fill_col := DesignTokens.ACCENT_BLUE if (is_hum and valid) else (DesignTokens.ACCENT_GREEN if acc else (DesignTokens.ACCENT_AMBER if bal >= 38.0 else DesignTokens.ACCENT_RED))
	_balance_bar.add_theme_stylebox_override("background", DesignTokens.make_progress_bg())
	_balance_bar.add_theme_stylebox_override("fill", DesignTokens.make_progress_fill(fill_col))
	_summary_lbl.add_theme_color_override("font_color", fill_col)

	if not _incoming_mode:
		_btn_send.disabled = not valid
		_btn_send.text = "СПРОСИТЬ ИГРОКА (ОТПРАВИТЬ)" if is_hum else "СПРОСИТЬ / ОТПРАВИТЬ ПРЕДЛОЖЕНИЕ"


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
	if visible:
		if ok:
			close_dialog()
		elif msg != "":
			_summary_lbl.text = msg
			_summary_lbl.add_theme_color_override("font_color", Color(0.96, 0.44, 0.40))
