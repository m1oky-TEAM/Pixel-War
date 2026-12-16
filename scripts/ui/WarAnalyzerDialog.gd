class_name WarAnalyzerDialog
extends PanelContainer
## Comprehensive War Analyzer ("Анализатор войны") Modal:
## - Lists active global & player wars, sides with exact charter join reasons (Инициатор, Статья 5 НАТО, Статья 4 ОДКБ)
## - Real-time Tug-of-War force balance bars (Divisions, Front Manpower, Tanks, Aviation, Supply)
## - Exact casualties, captured key cities, territory lost & capitulation progress bar
## - Dynamic tactical frontline analysis diagnostics.

signal peace_requested(winner_id: int, loser_id: int)

var _selected_war_id: int = -1
var _primary_enemy_id: int = 0
var _btn_peace_sign: Button
var _wars_list_box: VBoxContainer
var _title_lbl: Label
var _meta_lbl: Label
var _atk_box: VBoxContainer
var _def_box: VBoxContainer
var _balance_box: VBoxContainer
var _casualties_box: VBoxContainer
var _cities_lbl: Label
var _cap_atk_bar: ProgressBar
var _cap_def_bar: ProgressBar
var _cap_atk_lbl: Label
var _cap_def_lbl: Label
var _diag_box: VBoxContainer
var _empty_lbl: Label
var _content_split: HBoxContainer


func _ready() -> void:
	visible = false
	custom_minimum_size = Vector2(940, 640)
	anchor_left = 0.5
	anchor_right = 0.5
	anchor_top = 0.5
	anchor_bottom = 0.5
	offset_left = -480
	offset_right = 480
	offset_top = -335
	offset_bottom = 335
	mouse_filter = Control.MOUSE_FILTER_STOP
	add_theme_stylebox_override("panel", _make_style(Color(0.050, 0.068, 0.106, 0.97), Color(0.76, 0.28, 0.26, 0.96), 12, 14.0, 12.0))
	_build_ui()
	GameBridge.state_updated.connect(_on_state_tick)


func _make_style(bg: Color, border: Color, radius: int = 8, px: float = 10.0, py: float = 7.0) -> StyleBoxFlat:
	var sb := StyleBoxFlat.new()
	sb.bg_color = bg
	sb.border_color = border
	sb.set_border_width_all(1)
	sb.set_corner_radius_all(radius)
	sb.content_margin_left = px
	sb.content_margin_right = px
	sb.content_margin_top = py
	sb.content_margin_bottom = py
	return sb


func _build_ui() -> void:
	var root := VBoxContainer.new()
	root.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	root.size_flags_vertical = Control.SIZE_EXPAND_FILL
	root.add_theme_constant_override("separation", 10)
	add_child(root)

	# Header
	var hdr := HBoxContainer.new()
	hdr.add_theme_constant_override("separation", 8)
	root.add_child(hdr)

	var hic := TextureRect.new()
	hic.texture = IconLibrary.get_icon("war_analyzer")
	hic.custom_minimum_size = Vector2(22, 22)
	hic.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
	hic.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
	hdr.add_child(hic)

	var htitle := Label.new()
	htitle.text = "АНАЛИЗАТОР ВОЙНЫ"
	htitle.add_theme_font_override("font", IconLibrary.get_mono_font(true))
	htitle.add_theme_font_size_override("font_size", 15)
	htitle.add_theme_color_override("font_color", Color(0.98, 0.48, 0.44))
	hdr.add_child(htitle)

	_title_lbl = Label.new()
	_title_lbl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_title_lbl.add_theme_font_size_override("font_size", 13)
	_title_lbl.add_theme_color_override("font_color", Color(0.94, 0.96, 1.0))
	hdr.add_child(_title_lbl)

	_meta_lbl = Label.new()
	_meta_lbl.add_theme_font_override("font", IconLibrary.get_mono_font(false))
	_meta_lbl.add_theme_font_size_override("font_size", 11)
	_meta_lbl.add_theme_color_override("font_color", Color(0.66, 0.78, 0.92))
	hdr.add_child(_meta_lbl)

	_btn_peace_sign = Button.new()
	_btn_peace_sign.text = "Подписать мир / Завершить войну"
	_btn_peace_sign.icon = IconLibrary.get_icon("peace")
	_btn_peace_sign.visible = false
	_btn_peace_sign.custom_minimum_size = Vector2(236, 32)
	_btn_peace_sign.add_theme_stylebox_override("normal", _make_style(Color(0.08, 0.34, 0.22, 0.96), Color(0.28, 0.84, 0.54, 1.0), 8, 10.0, 5.0))
	_btn_peace_sign.add_theme_stylebox_override("hover", _make_style(Color(0.11, 0.44, 0.29, 1.0), Color(0.36, 0.92, 0.62, 1.0), 8, 10.0, 5.0))
	_btn_peace_sign.pressed.connect(func():
		if _primary_enemy_id > 0:
			AudioSynth.play_click()
			peace_requested.emit(GameBridge.player_country_id, _primary_enemy_id)
	)
	hdr.add_child(_btn_peace_sign)

	var close_b := Button.new()
	close_b.icon = IconLibrary.get_icon("close")
	close_b.custom_minimum_size = Vector2(28, 28)
	close_b.pressed.connect(func():
		visible = false
		AudioSynth.play_click()
	)
	hdr.add_child(close_b)

	_empty_lbl = Label.new()
	_empty_lbl.text = "В настоящий момент активных войн нет. Мир находится в состоянии перемирия."
	_empty_lbl.horizontal_alignment = HORIZONTAL_ALIGNMENT_CENTER
	_empty_lbl.vertical_alignment = VERTICAL_ALIGNMENT_CENTER
	_empty_lbl.size_flags_vertical = Control.SIZE_EXPAND_FILL
	_empty_lbl.add_theme_font_size_override("font_size", 13)
	_empty_lbl.add_theme_color_override("font_color", Color(0.62, 0.74, 0.86))
	_empty_lbl.visible = false
	root.add_child(_empty_lbl)

	# Main split: Left conflict list | Right analytical dashboard
	_content_split = HBoxContainer.new()
	_content_split.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_content_split.size_flags_vertical = Control.SIZE_EXPAND_FILL
	_content_split.add_theme_constant_override("separation", 10)
	root.add_child(_content_split)

	var left_panel := PanelContainer.new()
	left_panel.custom_minimum_size = Vector2(210, 0)
	left_panel.size_flags_vertical = Control.SIZE_EXPAND_FILL
	left_panel.add_theme_stylebox_override("panel", _make_style(Color(0.062, 0.086, 0.132, 0.94), Color(0.18, 0.26, 0.38, 0.9), 8, 8.0, 8.0))
	_content_split.add_child(left_panel)

	var lvb := VBoxContainer.new()
	lvb.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	lvb.size_flags_vertical = Control.SIZE_EXPAND_FILL
	lvb.add_theme_constant_override("separation", 6)
	left_panel.add_child(lvb)

	var lcap := Label.new()
	lcap.text = "АКТИВНЫЕ КОНФЛИКТЫ"
	lcap.add_theme_font_override("font", IconLibrary.get_mono_font(true))
	lcap.add_theme_font_size_override("font_size", 10)
	lcap.add_theme_color_override("font_color", Color(0.56, 0.78, 1.0))
	lvb.add_child(lcap)

	var lscroll := ScrollContainer.new()
	lscroll.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	lscroll.size_flags_vertical = Control.SIZE_EXPAND_FILL
	lscroll.horizontal_scroll_mode = ScrollContainer.SCROLL_MODE_DISABLED
	lvb.add_child(lscroll)

	_wars_list_box = VBoxContainer.new()
	_wars_list_box.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_wars_list_box.add_theme_constant_override("separation", 4)
	lscroll.add_child(_wars_list_box)

	# Right analytics scroll
	var rscroll := ScrollContainer.new()
	rscroll.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	rscroll.size_flags_vertical = Control.SIZE_EXPAND_FILL
	rscroll.horizontal_scroll_mode = ScrollContainer.SCROLL_MODE_DISABLED
	_content_split.add_child(rscroll)

	var rvb := VBoxContainer.new()
	rvb.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	rvb.add_theme_constant_override("separation", 10)
	rscroll.add_child(rvb)

	# 1. Two-column Belligerents (Attackers vs Defenders with Join Reasons!)
	var sides_row := HBoxContainer.new()
	sides_row.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	sides_row.add_theme_constant_override("separation", 10)
	rvb.add_child(sides_row)

	var atk_card := PanelContainer.new()
	atk_card.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	atk_card.add_theme_stylebox_override("panel", _make_style(Color(0.11, 0.064, 0.078, 0.92), Color(0.68, 0.24, 0.24, 0.90), 8, 9.0, 7.0))
	sides_row.add_child(atk_card)
	var avb := VBoxContainer.new()
	avb.add_theme_constant_override("separation", 5)
	atk_card.add_child(avb)
	var ah := Label.new()
	ah.text = "АГРЕССОРЫ (НАСТУПАЮЩИЕ)"
	ah.add_theme_font_override("font", IconLibrary.get_mono_font(true))
	ah.add_theme_font_size_override("font_size", 10)
	ah.add_theme_color_override("font_color", Color(0.98, 0.46, 0.44))
	avb.add_child(ah)
	var asc := ScrollContainer.new()
	asc.custom_minimum_size = Vector2(0, 146)
	asc.horizontal_scroll_mode = ScrollContainer.SCROLL_MODE_DISABLED
	avb.add_child(asc)
	_atk_box = VBoxContainer.new()
	_atk_box.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_atk_box.add_theme_constant_override("separation", 4)
	asc.add_child(_atk_box)

	var def_card := PanelContainer.new()
	def_card.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	def_card.add_theme_stylebox_override("panel", _make_style(Color(0.062, 0.094, 0.140, 0.92), Color(0.24, 0.48, 0.78, 0.90), 8, 9.0, 7.0))
	sides_row.add_child(def_card)
	var dvb := VBoxContainer.new()
	dvb.add_theme_constant_override("separation", 5)
	def_card.add_child(dvb)
	var dh := Label.new()
	dh.text = "ОБОРОНЯЮЩИЕСЯ"
	dh.add_theme_font_override("font", IconLibrary.get_mono_font(true))
	dh.add_theme_font_size_override("font_size", 10)
	dh.add_theme_color_override("font_color", Color(0.46, 0.80, 1.0))
	dvb.add_child(dh)
	var dsc := ScrollContainer.new()
	dsc.custom_minimum_size = Vector2(0, 146)
	dsc.horizontal_scroll_mode = ScrollContainer.SCROLL_MODE_DISABLED
	dvb.add_child(dsc)
	_def_box = VBoxContainer.new()
	_def_box.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_def_box.add_theme_constant_override("separation", 4)
	dsc.add_child(_def_box)

	# 2. Live Force Balance Bars
	var bal_card := PanelContainer.new()
	bal_card.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	bal_card.add_theme_stylebox_override("panel", _make_style(Color(0.064, 0.088, 0.132, 0.94), Color(0.20, 0.29, 0.42, 0.9), 8, 10.0, 8.0))
	rvb.add_child(bal_card)
	var bvb := VBoxContainer.new()
	bvb.add_theme_constant_override("separation", 6)
	bal_card.add_child(bvb)
	var bh := Label.new()
	bh.text = "СРАВНЕНИЕ СИЛ В РЕАЛЬНОМ ВРЕМЕНИ"
	bh.add_theme_font_override("font", IconLibrary.get_mono_font(true))
	bh.add_theme_font_size_override("font_size", 10)
	bh.add_theme_color_override("font_color", Color(0.96, 0.84, 0.36))
	bvb.add_child(bh)
	_balance_box = VBoxContainer.new()
	_balance_box.add_theme_constant_override("separation", 5)
	bvb.add_child(_balance_box)

	# 3. Casualties & Capitulation Progress
	var cas_card := PanelContainer.new()
	cas_card.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	cas_card.add_theme_stylebox_override("panel", _make_style(Color(0.064, 0.088, 0.132, 0.94), Color(0.20, 0.29, 0.42, 0.9), 8, 10.0, 8.0))
	rvb.add_child(cas_card)
	var cvb := VBoxContainer.new()
	cvb.add_theme_constant_override("separation", 6)
	cas_card.add_child(cvb)
	var ch := Label.new()
	ch.text = "ПОТЕРИ, КЛЮЧЕВЫЕ ГОРОДА И ПРОГРЕСС КАПИТУЛЯЦИИ"
	ch.add_theme_font_override("font", IconLibrary.get_mono_font(true))
	ch.add_theme_font_size_override("font_size", 10)
	ch.add_theme_color_override("font_color", Color(0.98, 0.64, 0.38))
	cvb.add_child(ch)
	_casualties_box = VBoxContainer.new()
	_casualties_box.add_theme_constant_override("separation", 4)
	cvb.add_child(_casualties_box)

	var cap_grid := GridContainer.new()
	cap_grid.columns = 2
	cap_grid.add_theme_constant_override("h_separation", 12)
	cap_grid.add_theme_constant_override("v_separation", 4)
	cvb.add_child(cap_grid)

	var ca_vb := VBoxContainer.new()
	ca_vb.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_cap_atk_lbl = Label.new()
	_cap_atk_lbl.add_theme_font_size_override("font_size", 10)
	_cap_atk_lbl.add_theme_color_override("font_color", Color(0.96, 0.64, 0.60))
	_cap_atk_bar = ProgressBar.new()
	_cap_atk_bar.max_value = 100.0
	_cap_atk_bar.custom_minimum_size = Vector2(0, 14)
	ca_vb.add_child(_cap_atk_lbl)
	ca_vb.add_child(_cap_atk_bar)
	cap_grid.add_child(ca_vb)

	var cd_vb := VBoxContainer.new()
	cd_vb.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_cap_def_lbl = Label.new()
	_cap_def_lbl.add_theme_font_size_override("font_size", 10)
	_cap_def_lbl.add_theme_color_override("font_color", Color(0.54, 0.84, 1.0))
	_cap_def_bar = ProgressBar.new()
	_cap_def_bar.max_value = 100.0
	_cap_def_bar.custom_minimum_size = Vector2(0, 14)
	cd_vb.add_child(_cap_def_lbl)
	cd_vb.add_child(_cap_def_bar)
	cap_grid.add_child(cd_vb)

	_cities_lbl = Label.new()
	_cities_lbl.autowrap_mode = TextServer.AUTOWRAP_WORD
	_cities_lbl.add_theme_font_size_override("font_size", 11)
	_cities_lbl.add_theme_color_override("font_color", Color(0.84, 0.90, 0.96))
	cvb.add_child(_cities_lbl)

	# 4. Tactical Frontline Problems Analysis
	var diag_card := PanelContainer.new()
	diag_card.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	diag_card.add_theme_stylebox_override("panel", _make_style(Color(0.064, 0.088, 0.132, 0.94), Color(0.20, 0.29, 0.42, 0.9), 8, 10.0, 8.0))
	rvb.add_child(diag_card)
	var dcvb := VBoxContainer.new()
	dcvb.add_theme_constant_override("separation", 5)
	diag_card.add_child(dcvb)
	var dch := Label.new()
	dch.text = "АНАЛИЗ ПРОБЛЕМ ФРОНТА"
	dch.add_theme_font_override("font", IconLibrary.get_mono_font(true))
	dch.add_theme_font_size_override("font_size", 10)
	dch.add_theme_color_override("font_color", Color(0.46, 0.92, 0.72))
	dcvb.add_child(dch)
	_diag_box = VBoxContainer.new()
	_diag_box.add_theme_constant_override("separation", 4)
	dcvb.add_child(_diag_box)


func open_dialog(focus_cid_a: int = 0, focus_cid_b: int = 0) -> void:
	visible = true
	if focus_cid_a > 0 and GameBridge.sim != null:
		var wars: Array = GameBridge.sim.call("get_wars_analyzer_data")
		for w in wars:
			var has_a := false
			var has_b := (focus_cid_b <= 0)
			for p in w.get("attackers", []):
				if int(p.get("country_id", 0)) == focus_cid_a: has_a = true
				if int(p.get("country_id", 0)) == focus_cid_b: has_b = true
			for p in w.get("defenders", []):
				if int(p.get("country_id", 0)) == focus_cid_a: has_a = true
				if int(p.get("country_id", 0)) == focus_cid_b: has_b = true
			if has_a and has_b:
				_selected_war_id = int(w.get("id", -1))
				break
	refresh()


func _on_state_tick() -> void:
	if visible:
		refresh()


func _clear_box(box: Control) -> void:
	for ch in box.get_children():
		box.remove_child(ch)
		ch.queue_free()


func _add_balance_row(label: String, atk_val: float, def_val: float, atk_txt: String, def_txt: String) -> void:
	var hb := HBoxContainer.new()
	hb.add_theme_constant_override("separation", 8)

	var la := Label.new()
	la.text = atk_txt
	la.custom_minimum_size = Vector2(96, 0)
	la.horizontal_alignment = HORIZONTAL_ALIGNMENT_RIGHT
	la.add_theme_font_override("font", IconLibrary.get_mono_font(true))
	la.add_theme_font_size_override("font_size", 11)
	la.add_theme_color_override("font_color", Color(0.98, 0.56, 0.52))
	hb.add_child(la)

	var mid := VBoxContainer.new()
	mid.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	mid.add_theme_constant_override("separation", 2)
	var cl := Label.new()
	cl.text = label
	cl.horizontal_alignment = HORIZONTAL_ALIGNMENT_CENTER
	cl.add_theme_font_size_override("font_size", 10)
	cl.add_theme_color_override("font_color", Color(0.76, 0.84, 0.94))
	mid.add_child(cl)

	var pb := ProgressBar.new()
	pb.show_percentage = false
	pb.max_value = 100.0
	var tot := maxf(0.001, atk_val + def_val)
	pb.value = clampf((atk_val / tot) * 100.0, 2.0, 98.0) if (atk_val + def_val) > 0.0 else 50.0
	pb.custom_minimum_size = Vector2(0, 10)
	var fill_sb := StyleBoxFlat.new()
	fill_sb.bg_color = Color(0.84, 0.26, 0.24, 0.96)
	fill_sb.set_corner_radius_all(4)
	var bg_sb := StyleBoxFlat.new()
	bg_sb.bg_color = Color(0.20, 0.50, 0.86, 0.96)
	bg_sb.set_corner_radius_all(4)
	pb.add_theme_stylebox_override("fill", fill_sb)
	pb.add_theme_stylebox_override("background", bg_sb)
	mid.add_child(pb)
	hb.add_child(mid)

	var ld := Label.new()
	ld.text = def_txt
	ld.custom_minimum_size = Vector2(96, 0)
	ld.horizontal_alignment = HORIZONTAL_ALIGNMENT_LEFT
	ld.add_theme_font_override("font", IconLibrary.get_mono_font(true))
	ld.add_theme_font_size_override("font_size", 11)
	ld.add_theme_color_override("font_color", Color(0.50, 0.82, 1.0))
	hb.add_child(ld)

	_balance_box.add_child(hb)


func _populate_side_box(box: VBoxContainer, members: Array) -> void:
	_clear_box(box)
	for p in members:
		var row := HBoxContainer.new()
		row.add_theme_constant_override("separation", 6)

		var fl := TextureRect.new()
		fl.texture = FlagGenerator.get_flag_texture(
			str(p.get("flag_layout", "h_tri")), str(p.get("flag_c1", "#FFFFFF")),
			str(p.get("flag_c2", "#0039A6")), str(p.get("flag_c3", "#D52B1E")),
			str(p.get("flag_emblem", "none")), 26, 17, str(p.get("iso", ""))
		)
		fl.custom_minimum_size = Vector2(26, 17)
		fl.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
		fl.texture_filter = CanvasItem.TEXTURE_FILTER_NEAREST
		row.add_child(fl)

		var nm := Label.new()
		nm.text = str(p.get("name", ""))
		nm.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		nm.clip_text = true
		nm.text_overrun_behavior = TextServer.OVERRUN_TRIM_ELLIPSIS
		nm.add_theme_font_size_override("font_size", 11)
		nm.add_theme_color_override("font_color", Color(0.94, 0.97, 1.0))
		row.add_child(nm)

		var tag_pc := PanelContainer.new()
		var reason := str(p.get("join_reason", ""))
		var tc := Color(0.86, 0.34, 0.30, 0.90) if reason.contains("Инициатор") else (Color(0.24, 0.56, 0.92, 0.90) if reason.contains("НАТО") else Color(0.28, 0.72, 0.46, 0.90))
		tag_pc.add_theme_stylebox_override("panel", _make_style(Color(tc.r * 0.22, tc.g * 0.22, tc.b * 0.22, 0.95), tc, 5, 6.0, 2.0))
		var tl := Label.new()
		tl.text = reason
		tl.add_theme_font_size_override("font_size", 9)
		tl.add_theme_color_override("font_color", tc.lightened(0.45))
		tag_pc.add_child(tl)
		row.add_child(tag_pc)

		box.add_child(row)


func refresh() -> void:
	if GameBridge.sim == null or not GameBridge.sim.call("is_initialized"):
		return
	var wars: Array = GameBridge.sim.call("get_wars_analyzer_data")
	if wars.is_empty():
		_empty_lbl.visible = true
		_content_split.visible = false
		_title_lbl.text = ""
		_meta_lbl.text = ""
		return

	_empty_lbl.visible = false
	_content_split.visible = true

	var cur_war: Dictionary = wars[0]
	var found_sel := false
	for w in wars:
		if int(w.get("id", -1)) == _selected_war_id:
			cur_war = w
			found_sel = true
			break
	if not found_sel:
		_selected_war_id = int(cur_war.get("id", -1))

	_clear_box(_wars_list_box)
	for w in wars:
		var wid := int(w.get("id", -1))
		var wb := Button.new()
		wb.alignment = HORIZONTAL_ALIGNMENT_LEFT
		wb.clip_text = true
		wb.text_overrun_behavior = TextServer.OVERRUN_TRIM_ELLIPSIS
		wb.custom_minimum_size = Vector2(0, 32)
		wb.add_theme_font_size_override("font_size", 11)
		var is_pl := bool(w.get("player_involved", false))
		wb.text = ("[Ваша] " if is_pl else "") + str(w.get("name", ""))
		var active_b := (wid == _selected_war_id)
		wb.add_theme_stylebox_override("normal", _make_style(
			Color(0.30, 0.12, 0.14, 0.96) if active_b else Color(0.08, 0.11, 0.16, 0.90),
			Color(0.92, 0.36, 0.32, 1.0) if active_b else Color(0.20, 0.28, 0.40, 0.85), 6, 8.0, 4.0
		))
		var cap_wid := wid
		wb.pressed.connect(func():
			_selected_war_id = cap_wid
			refresh()
			AudioSynth.play_click()
		)
		_wars_list_box.add_child(wb)

	_title_lbl.text = str(cur_war.get("name", ""))
	_meta_lbl.text = "Цель: %s | Начало: %s (%d дн.)" % [
		str(cur_war.get("war_goal_ru", "")), str(cur_war.get("started_date", "")), int(cur_war.get("duration_days", 0))
	]

	_populate_side_box(_atk_box, cur_war.get("attackers", []))
	_populate_side_box(_def_box, cur_war.get("defenders", []))

	var at: Dictionary = cur_war.get("atk_totals", {})
	var dt: Dictionary = cur_war.get("def_totals", {})

	_clear_box(_balance_box)
	_add_balance_row("Активные дивизии", float(at.get("divisions", 0)), float(dt.get("divisions", 0)),
		"%d див." % int(at.get("divisions", 0)), "%d див." % int(dt.get("divisions", 0)))
	_add_balance_row("Живая сила на фронте", float(at.get("front_manpower", 0)), float(dt.get("front_manpower", 0)),
		IconLibrary.format_pop_short(int(at.get("front_manpower", 0))), IconLibrary.format_pop_short(int(dt.get("front_manpower", 0))))
	_add_balance_row("Бронетехника и танки", float(at.get("tanks", 0)), float(dt.get("tanks", 0)),
		"%d див." % int(at.get("tanks", 0)), "%d див." % int(dt.get("tanks", 0)))
	_add_balance_row("Авиация и БПЛА", float(at.get("aviation", 0)), float(dt.get("aviation", 0)),
		"%d эск." % int(at.get("aviation", 0)), "%d эск." % int(dt.get("aviation", 0)))
	_add_balance_row("Средний уровень снабжения", float(at.get("supply_pct", 100)), float(dt.get("supply_pct", 100)),
		"%d%%" % int(at.get("supply_pct", 100)), "%d%%" % int(dt.get("supply_pct", 100)))

	_clear_box(_casualties_box)
	var cl1 := Label.new()
	cl1.add_theme_font_override("font", IconLibrary.get_mono_font(false))
	cl1.add_theme_font_size_override("font_size", 11)
	cl1.add_theme_color_override("font_color", Color(0.92, 0.94, 0.98))
	cl1.text = "Потери личного состава:   Агрессоры %s чел.  |  Обороняющиеся %s чел." % [
		IconLibrary.format_int(int(at.get("manpower_lost", 0))),
		IconLibrary.format_int(int(dt.get("manpower_lost", 0)))
	]
	_casualties_box.add_child(cl1)

	var cl2 := Label.new()
	cl2.add_theme_font_override("font", IconLibrary.get_mono_font(false))
	cl2.add_theme_font_size_override("font_size", 11)
	cl2.add_theme_color_override("font_color", Color(0.78, 0.86, 0.95))
	cl2.text = "Потери техники / дивизий: Агрессоры %d ед. (%d див.)  |  Обороняющиеся %d ед. (%d див.)" % [
		int(at.get("equipment_lost", 0)), int(at.get("divisions_lost", 0)),
		int(dt.get("equipment_lost", 0)), int(dt.get("divisions_lost", 0))
	]
	_casualties_box.add_child(cl2)

	var atk_cap := float(at.get("capitulation_pct", 0.0))
	var def_cap := float(dt.get("capitulation_pct", 0.0))
	_cap_atk_lbl.text = "Капитуляция агрессоров: %d%% (потеряно терр.: %.1f%%)" % [int(atk_cap), float(at.get("territory_lost_pct", 0.0))]
	_cap_atk_bar.value = atk_cap
	_cap_def_lbl.text = "Капитуляция обороняющихся: %d%% (потеряно терр.: %.1f%%)" % [int(def_cap), float(dt.get("territory_lost_pct", 0.0))]
	_cap_def_bar.value = def_cap

	var caps: Array = cur_war.get("captured_cities", [])
	if caps.is_empty():
		_cities_lbl.text = "Захваченные ключевые города: пока нет"
	else:
		var cstrs: Array[String] = []
		for c_item in caps:
			cstrs.append(str(c_item))
		_cities_lbl.text = "Захваченные ключевые города: " + ", ".join(cstrs)

	_primary_enemy_id = int(cur_war.get("primary_enemy_id", 0))
	var pl_in := bool(cur_war.get("player_involved", false))
	var can_p := bool(cur_war.get("can_sign_peace", false))
	_btn_peace_sign.visible = pl_in and _primary_enemy_id > 0
	_btn_peace_sign.disabled = not can_p
	if can_p:
		_btn_peace_sign.tooltip_text = "Открыть окно Мирного договора с государством %s" % str(cur_war.get("primary_enemy_name", ""))
	else:
		_btn_peace_sign.tooltip_text = "Доступно при перевесе >= 70% или готовности врага к миру (сейчас: %d%%)" % int(cur_war.get("primary_enemy_cap_pct", 0))

	_clear_box(_diag_box)
	var diags: Array = cur_war.get("front_analysis", [])
	for dg in diags:
		var kind := str(dg.get("kind", "warn"))
		var col := Color(0.32, 0.90, 0.56) if kind == "good" else (Color(0.98, 0.44, 0.38) if kind == "bad" else Color(0.98, 0.78, 0.30))
		var pc := PanelContainer.new()
		pc.add_theme_stylebox_override("panel", _make_style(Color(col.r * 0.14, col.g * 0.14, col.b * 0.14, 0.92), Color(col.r, col.g, col.b, 0.65), 6, 8.0, 4.0))
		var dl := Label.new()
		dl.text = str(dg.get("text", ""))
		dl.autowrap_mode = TextServer.AUTOWRAP_WORD
		dl.add_theme_font_size_override("font_size", 11)
		dl.add_theme_color_override("font_color", col.lightened(0.35))
		pc.add_child(dl)
		_diag_box.add_child(pc)
