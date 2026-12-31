class_name WarAnalyzerDialog
extends PanelContainer
## Comprehensive War Analyzer ("Анализатор войны") Modal:
## - Lists active global & player wars, sides with exact charter join reasons (Инициатор, Статья 5 НАТО, Статья 4 ОДКБ)
## - Real-time Tug-of-War force balance bars (Divisions, Front Manpower, Tanks, Aviation, Supply)
## - Exact casualties, captured key cities, territory lost & capitulation progress bar
## - Dynamic tactical frontline analysis diagnostics.

signal peace_requested(winner_id: int, loser_id: int)
signal country_dossier_requested(cid: int)
signal ally_help_requested(cid: int)
signal war_goal_highlight_changed(rids: PackedInt32Array)

var _selected_war_id: int = -1
var _primary_enemy_id: int = 0
var _last_refresh_msec: int = 0
var _last_wars_sig: String = ""
var _last_detail_sig: String = ""
var _btn_peace_sign: Button
var _wars_list_box: VBoxContainer
var _title_lbl: Label
var _meta_lbl: Label
var _wg_card: PanelContainer
var _wg_icon: TextureRect
var _wg_title_lbl: Label
var _wg_status_lbl: Label
var _wg_score_lbl: Label
var _wg_prog_bar: ProgressBar
var _atk_box: VBoxContainer
var _def_box: VBoxContainer
var _balance_box: VBoxContainer
var _casualties_box: VBoxContainer
var _cities_lbl: Label
var _cap_atk_bar: ProgressBar
var _cap_def_bar: ProgressBar
var _cap_atk_lbl: Label
var _cap_def_lbl: Label
var _env_box: VBoxContainer
var _diag_box: VBoxContainer
var _empty_lbl: Label
var _content_split: HBoxContainer


func _ready() -> void:
	visible = false
	custom_minimum_size = Vector2(760, 520)
	anchor_left = 0.5
	anchor_right = 0.5
	anchor_top = 0.5
	anchor_bottom = 0.5
	mouse_filter = Control.MOUSE_FILTER_STOP
	add_theme_stylebox_override("panel", DesignTokens.make_backdrop_frame(14, 12))
	DesignTokens.attach_glass_blur(self, 0.86, 1.9, DesignTokens.ACCENT_RED, true)
	DesignTokens.attach_corner_ticks(self, DesignTokens.ACCENT_RED, 11.0, 1.5)
	_build_ui()
	get_viewport().size_changed.connect(_fit_to_viewport)
	_fit_to_viewport()
	GameBridge.state_updated.connect(_on_state_tick)
	visibility_changed.connect(func():
		if not visible:
			war_goal_highlight_changed.emit(PackedInt32Array())
	)


func _fit_to_viewport() -> void:
	var vp := get_viewport_rect().size
	if vp.x < 100.0 or vp.y < 100.0:
		vp = Vector2(1600, 900)
	var w := minf(960.0, vp.x - 40.0)
	var h := minf(560.0, vp.y - 160.0)
	offset_left = -w * 0.5
	offset_right = w * 0.5
	offset_top = -h * 0.5 - 38.0
	offset_bottom = h * 0.5 - 38.0


func _make_style(bg: Color, border: Color, radius: int = 1, px: float = 10.0, py: float = 7.0) -> StyleBoxFlat:
	return DesignTokens.make_flat(bg, border, clampi(radius, 0, 2), 1, int(round(px)), int(round(py)))


func _build_ui() -> void:
	var root := VBoxContainer.new()
	root.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	root.size_flags_vertical = Control.SIZE_EXPAND_FILL
	root.add_theme_constant_override("separation", 10)
	add_child(root)

	# Header
	var hdr_plate := PanelContainer.new()
	hdr_plate.add_theme_stylebox_override("panel", DesignTokens.make_backdrop_frame(10, 6))
	DesignTokens.attach_chamfer_header(hdr_plate, DesignTokens.BG_RECESSED, DesignTokens.ACCENT_RED, 10.0)
	root.add_child(hdr_plate)

	var hdr := HBoxContainer.new()
	hdr.add_theme_constant_override("separation", 8)
	hdr_plate.add_child(hdr)

	var hic := TextureRect.new()
	hic.texture = IconLibrary.get_icon("war_analyzer")
	hic.custom_minimum_size = Vector2(20, 20)
	hic.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
	hic.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
	hic.modulate = DesignTokens.ACCENT_RED
	hdr.add_child(hic)

	var htitle := Label.new()
	htitle.text = "АНАЛИЗАТОР ВОЙНЫ"
	DesignTokens.apply_display(htitle, 15, true, DesignTokens.ACCENT_RED)
	hdr.add_child(htitle)

	_title_lbl = DesignTokens.make_ellipsis_label("", 13, DesignTokens.TEXT_PRIMARY, false, "semibold")
	_title_lbl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	hdr.add_child(_title_lbl)

	_meta_lbl = Label.new()
	DesignTokens.apply_mono(_meta_lbl, 11, false, DesignTokens.TEXT_SECONDARY)
	hdr.add_child(_meta_lbl)

	_btn_peace_sign = Button.new()
	_btn_peace_sign.text = "ПОДПИСАТЬ МИР"
	_btn_peace_sign.icon = IconLibrary.get_icon("peace")
	_btn_peace_sign.visible = false
	_btn_peace_sign.custom_minimum_size = Vector2(180, 32)
	DesignTokens.style_chamfer_cta(_btn_peace_sign, "sage", 8.0, 12, 4)
	_btn_peace_sign.pressed.connect(func():
		if _primary_enemy_id > 0:
			AudioSynth.play_click()
			peace_requested.emit(GameBridge.player_country_id, _primary_enemy_id)
	)
	hdr.add_child(_btn_peace_sign)

	var close_b := Button.new()
	close_b.icon = IconLibrary.get_icon("close")
	close_b.custom_minimum_size = Vector2(26, 26)
	DesignTokens.style_button(close_b, "ghost", 3, 2)
	close_b.pressed.connect(func():
		visible = false
		war_goal_highlight_changed.emit(PackedInt32Array())
		AudioSynth.play_click()
	)
	hdr.add_child(close_b)

	_empty_lbl = Label.new()
	_empty_lbl.text = "В настоящий момент активных войн нет. Мир находится в состоянии перемирия."
	_empty_lbl.horizontal_alignment = HORIZONTAL_ALIGNMENT_CENTER
	_empty_lbl.vertical_alignment = VERTICAL_ALIGNMENT_CENTER
	_empty_lbl.size_flags_vertical = Control.SIZE_EXPAND_FILL
	DesignTokens.apply_ui(_empty_lbl, 13, "regular", DesignTokens.TEXT_SECONDARY)
	_empty_lbl.visible = false
	root.add_child(_empty_lbl)

	# Main split: Left conflict list | Right analytical dashboard
	_content_split = HBoxContainer.new()
	_content_split.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_content_split.size_flags_vertical = Control.SIZE_EXPAND_FILL
	_content_split.add_theme_constant_override("separation", 10)
	root.add_child(_content_split)

	var left_panel := PanelContainer.new()
	left_panel.custom_minimum_size = Vector2(204, 0)
	left_panel.size_flags_vertical = Control.SIZE_EXPAND_FILL
	left_panel.add_theme_stylebox_override("panel", DesignTokens.make_recessed_cell(8, 8))
	_content_split.add_child(left_panel)

	var lvb := VBoxContainer.new()
	lvb.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	lvb.size_flags_vertical = Control.SIZE_EXPAND_FILL
	lvb.add_theme_constant_override("separation", 6)
	left_panel.add_child(lvb)

	var lcap := Label.new()
	lcap.text = "АКТИВНЫЕ КОНФЛИКТЫ"
	DesignTokens.apply_display(lcap, 10, true, DesignTokens.TEXT_SECONDARY)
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

	# 0. Active War Goal Progress Card
	_wg_card = PanelContainer.new()
	_wg_card.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_wg_card.add_theme_stylebox_override("panel", DesignTokens.make_flat_edges(DesignTokens.BG_RECESSED, DesignTokens.ACCENT_AMBER, 3, 1, 1, 1, 1, 10, 7))
	rvb.add_child(_wg_card)

	var wg_vb := VBoxContainer.new()
	wg_vb.add_theme_constant_override("separation", 5)
	_wg_card.add_child(wg_vb)

	var wg_hdr := HBoxContainer.new()
	wg_hdr.add_theme_constant_override("separation", 8)
	wg_vb.add_child(wg_hdr)

	_wg_icon = TextureRect.new()
	_wg_icon.texture = IconLibrary.get_icon("wargoal_conquer")
	_wg_icon.custom_minimum_size = Vector2(18, 18)
	_wg_icon.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
	_wg_icon.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
	_wg_icon.modulate = DesignTokens.ACCENT_AMBER
	wg_hdr.add_child(_wg_icon)

	_wg_title_lbl = Label.new()
	_wg_title_lbl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_wg_title_lbl.autowrap_mode = TextServer.AUTOWRAP_WORD
	DesignTokens.apply_display(_wg_title_lbl, 11, true, DesignTokens.TEXT_PRIMARY)
	wg_hdr.add_child(_wg_title_lbl)

	_wg_status_lbl = Label.new()
	DesignTokens.apply_mono(_wg_status_lbl, 10, true, DesignTokens.ACCENT_AMBER)
	wg_hdr.add_child(_wg_status_lbl)

	_wg_prog_bar = ProgressBar.new()
	_wg_prog_bar.max_value = 100.0
	_wg_prog_bar.show_percentage = false
	_wg_prog_bar.custom_minimum_size = Vector2(0, 9)
	_wg_prog_bar.add_theme_stylebox_override("background", DesignTokens.make_progress_bg())
	_wg_prog_bar.add_theme_stylebox_override("fill", DesignTokens.make_progress_fill(DesignTokens.ACCENT_AMBER))
	wg_vb.add_child(_wg_prog_bar)

	_wg_score_lbl = Label.new()
	DesignTokens.apply_mono(_wg_score_lbl, 10, false, DesignTokens.TEXT_SECONDARY)
	wg_vb.add_child(_wg_score_lbl)

	# 0.5. Combat Environment Modifiers (Terrain / Weather / Season / Time / Wind) — visible immediately without scrolling!
	var env_card := PanelContainer.new()
	env_card.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	env_card.add_theme_stylebox_override("panel", DesignTokens.make_recessed_cell(10, 7))
	rvb.add_child(env_card)
	var evb := VBoxContainer.new()
	evb.add_theme_constant_override("separation", 4)
	env_card.add_child(evb)
	var eh := Label.new()
	eh.text = "УСЛОВИЯ БОЯ НА ФРОНТЕ (РЕЛЬЕФ / ПОГОДА / СЕЗОН / ВРЕМЯ СУТОК)"
	DesignTokens.apply_display(eh, 10, true, DesignTokens.ACCENT_AMBER)
	evb.add_child(eh)
	_env_box = VBoxContainer.new()
	_env_box.add_theme_constant_override("separation", 4)
	evb.add_child(_env_box)

	# 1. Two-column Belligerents (Attackers vs Defenders with Join Reasons!)
	var sides_row := HBoxContainer.new()
	sides_row.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	sides_row.add_theme_constant_override("separation", 10)
	rvb.add_child(sides_row)

	var atk_card := PanelContainer.new()
	atk_card.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	atk_card.add_theme_stylebox_override("panel", DesignTokens.make_flat_edges(DesignTokens.BG_RECESSED, DesignTokens.ACCENT_RED, 2, 1, 1, 1, 1, 9, 7))
	sides_row.add_child(atk_card)
	var avb := VBoxContainer.new()
	avb.add_theme_constant_override("separation", 5)
	atk_card.add_child(avb)
	var ah := Label.new()
	ah.text = "АГРЕССОРЫ (НАСТУПАЮЩИЕ)"
	DesignTokens.apply_display(ah, 10, true, DesignTokens.ACCENT_RED)
	avb.add_child(ah)
	var asc := ScrollContainer.new()
	asc.custom_minimum_size = Vector2(0, 140)
	asc.horizontal_scroll_mode = ScrollContainer.SCROLL_MODE_DISABLED
	avb.add_child(asc)
	_atk_box = VBoxContainer.new()
	_atk_box.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_atk_box.add_theme_constant_override("separation", 4)
	asc.add_child(_atk_box)

	var def_card := PanelContainer.new()
	def_card.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	def_card.add_theme_stylebox_override("panel", DesignTokens.make_flat_edges(DesignTokens.BG_RECESSED, DesignTokens.ACCENT_BLUE, 2, 1, 1, 1, 1, 9, 7))
	sides_row.add_child(def_card)
	var dvb := VBoxContainer.new()
	dvb.add_theme_constant_override("separation", 5)
	def_card.add_child(dvb)
	var dh := Label.new()
	dh.text = "ОБОРОНЯЮЩИЕСЯ"
	DesignTokens.apply_display(dh, 10, true, DesignTokens.ACCENT_BLUE)
	dvb.add_child(dh)
	var dsc := ScrollContainer.new()
	dsc.custom_minimum_size = Vector2(0, 140)
	dsc.horizontal_scroll_mode = ScrollContainer.SCROLL_MODE_DISABLED
	dvb.add_child(dsc)
	_def_box = VBoxContainer.new()
	_def_box.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_def_box.add_theme_constant_override("separation", 4)
	dsc.add_child(_def_box)

	# 2. Live Force Balance Bars
	var bal_card := PanelContainer.new()
	bal_card.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	bal_card.add_theme_stylebox_override("panel", DesignTokens.make_recessed_cell(10, 8))
	rvb.add_child(bal_card)
	var bvb := VBoxContainer.new()
	bvb.add_theme_constant_override("separation", 6)
	bal_card.add_child(bvb)
	var bh := Label.new()
	bh.text = "СРАВНЕНИЕ СИЛ В РЕАЛЬНОМ ВРЕМЕНИ"
	DesignTokens.apply_display(bh, 10, true, DesignTokens.ACCENT_AMBER)
	bvb.add_child(bh)
	_balance_box = VBoxContainer.new()
	_balance_box.add_theme_constant_override("separation", 5)
	bvb.add_child(_balance_box)

	# 3. Casualties & Capitulation Progress
	var cas_card := PanelContainer.new()
	cas_card.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	cas_card.add_theme_stylebox_override("panel", DesignTokens.make_recessed_cell(10, 8))
	rvb.add_child(cas_card)
	var cvb := VBoxContainer.new()
	cvb.add_theme_constant_override("separation", 6)
	cas_card.add_child(cvb)
	var ch := Label.new()
	ch.text = "ПОТЕРИ, КЛЮЧЕВЫЕ ГОРОДА И ПРОГРЕСС КАПИТУЛЯЦИИ"
	DesignTokens.apply_display(ch, 10, true, DesignTokens.ACCENT_AMBER)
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
	DesignTokens.apply_mono(_cap_atk_lbl, 10, false, DesignTokens.ACCENT_RED)
	_cap_atk_bar = ProgressBar.new()
	_cap_atk_bar.max_value = 100.0
	_cap_atk_bar.custom_minimum_size = Vector2(0, 12)
	_cap_atk_bar.add_theme_stylebox_override("background", DesignTokens.make_progress_bg())
	_cap_atk_bar.add_theme_stylebox_override("fill", DesignTokens.make_progress_fill(DesignTokens.ACCENT_RED))
	ca_vb.add_child(_cap_atk_lbl)
	ca_vb.add_child(_cap_atk_bar)
	cap_grid.add_child(ca_vb)

	var cd_vb := VBoxContainer.new()
	cd_vb.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_cap_def_lbl = Label.new()
	DesignTokens.apply_mono(_cap_def_lbl, 10, false, DesignTokens.ACCENT_BLUE)
	_cap_def_bar = ProgressBar.new()
	_cap_def_bar.max_value = 100.0
	_cap_def_bar.custom_minimum_size = Vector2(0, 12)
	_cap_def_bar.add_theme_stylebox_override("background", DesignTokens.make_progress_bg())
	_cap_def_bar.add_theme_stylebox_override("fill", DesignTokens.make_progress_fill(DesignTokens.ACCENT_BLUE))
	cd_vb.add_child(_cap_def_lbl)
	cd_vb.add_child(_cap_def_bar)
	cap_grid.add_child(cd_vb)

	_cities_lbl = Label.new()
	_cities_lbl.autowrap_mode = TextServer.AUTOWRAP_WORD
	DesignTokens.apply_ui(_cities_lbl, 11, "regular", DesignTokens.TEXT_PRIMARY)
	cvb.add_child(_cities_lbl)

	# 4. Tactical Frontline Problems Analysis
	var diag_card := PanelContainer.new()
	diag_card.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	diag_card.add_theme_stylebox_override("panel", DesignTokens.make_recessed_cell(10, 8))
	rvb.add_child(diag_card)
	var dcvb := VBoxContainer.new()
	dcvb.add_theme_constant_override("separation", 5)
	diag_card.add_child(dcvb)
	var dch := Label.new()
	dch.text = "АНАЛИЗ ПРОБЛЕМ ФРОНТА"
	DesignTokens.apply_display(dch, 10, true, DesignTokens.ACCENT_GREEN)
	dcvb.add_child(dch)
	_diag_box = VBoxContainer.new()
	_diag_box.add_theme_constant_override("separation", 4)
	dcvb.add_child(_diag_box)


func open_dialog(focus_cid_a: int = 0, focus_cid_b: int = 0) -> void:
	visible = true
	_last_wars_sig = ""
	_last_detail_sig = ""
	_last_refresh_msec = 0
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
	refresh(true)


func _on_state_tick() -> void:
	if not visible:
		return
	var now := Time.get_ticks_msec()
	if now - _last_refresh_msec < 350:
		return
	_last_refresh_msec = now
	refresh(false)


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
	DesignTokens.apply_mono(la, 11, true, DesignTokens.ACCENT_RED)
	hb.add_child(la)

	var mid := VBoxContainer.new()
	mid.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	mid.add_theme_constant_override("separation", 2)
	var cl := Label.new()
	cl.text = label
	cl.horizontal_alignment = HORIZONTAL_ALIGNMENT_CENTER
	DesignTokens.apply_ui(cl, 10, "medium", DesignTokens.TEXT_SECONDARY)
	mid.add_child(cl)

	var pb := ProgressBar.new()
	pb.show_percentage = false
	pb.max_value = 100.0
	var tot := maxf(0.001, atk_val + def_val)
	pb.value = clampf((atk_val / tot) * 100.0, 2.0, 98.0) if (atk_val + def_val) > 0.0 else 50.0
	pb.custom_minimum_size = Vector2(0, 9)
	pb.add_theme_stylebox_override("fill", DesignTokens.make_progress_fill(DesignTokens.ACCENT_RED))
	pb.add_theme_stylebox_override("background", DesignTokens.make_progress_fill(DesignTokens.ACCENT_BLUE))
	mid.add_child(pb)
	hb.add_child(mid)

	var ld := Label.new()
	ld.text = def_txt
	ld.custom_minimum_size = Vector2(96, 0)
	ld.horizontal_alignment = HORIZONTAL_ALIGNMENT_LEFT
	DesignTokens.apply_mono(ld, 11, true, DesignTokens.ACCENT_BLUE)
	hb.add_child(ld)

	_balance_box.add_child(hb)


func _populate_side_box(box: VBoxContainer, members: Array) -> void:
	_clear_box(box)
	var help_badge := KeybindManager.get_bracket_badge("ui_transfer_aid")
	for p in members:
		var cid := int(p.get("country_id", 0))
		var row := HBoxContainer.new()
		row.add_theme_constant_override("separation", 5)

		var fl := TextureRect.new()
		fl.custom_minimum_size = Vector2(26, 17)
		fl.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
		fl.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
		fl.texture_filter = CanvasItem.TEXTURE_FILTER_NEAREST
		fl.texture = FlagGenerator.get_flag_texture(
			str(p.get("flag_layout", "h_tri")), str(p.get("flag_c1", "#FFFFFF")),
			str(p.get("flag_c2", "#0039A6")), str(p.get("flag_c3", "#D52B1E")),
			str(p.get("flag_emblem", "none")), 96, 64, str(p.get("iso", "")),
			bool(p.get("has_custom_flag", false))
		)
		row.add_child(fl)

		var nm := Label.new()
		nm.text = str(p.get("name", ""))
		nm.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		nm.clip_text = true
		nm.text_overrun_behavior = TextServer.OVERRUN_TRIM_ELLIPSIS
		DesignTokens.apply_ui(nm, 11, "medium", DesignTokens.TEXT_PRIMARY)
		row.add_child(nm)

		var tag_pc := PanelContainer.new()
		var reason := str(p.get("join_reason", ""))
		var tc := DesignTokens.ACCENT_RED if reason.contains("Инициатор") else (DesignTokens.ACCENT_BLUE if reason.contains("НАТО") else DesignTokens.ACCENT_GREEN)
		var tbg := DesignTokens.BG_RED_DIM if reason.contains("Инициатор") else (DesignTokens.BG_BLUE_DIM if reason.contains("НАТО") else DesignTokens.BG_GREEN_DIM)
		tag_pc.add_theme_stylebox_override("panel", _make_style(tbg, tc, 1, 6.0, 2.0))
		var tl := Label.new()
		tl.text = reason
		DesignTokens.apply_ui(tl, 9, "semibold", tc)
		tag_pc.add_child(tl)
		row.add_child(tag_pc)

		if cid > 0 and cid != GameBridge.player_country_id:
			var cap_cid := cid
			var is_ally_side := GameBridge.sim != null and bool(GameBridge.sim.call("is_country_ally_with_player", cid))
			if is_ally_side:
				var hb_btn := Button.new()
				hb_btn.text = "Помочь %s" % help_badge if help_badge != "" else "Помочь"
				hb_btn.custom_minimum_size = Vector2(0, 22)
				DesignTokens.style_button(hb_btn, "amber", 6, 1)
				DesignTokens.apply_ui(hb_btn, 9, "semibold", DesignTokens.TEXT_BRIGHT)
				hb_btn.pressed.connect(func():
					visible = false
					ally_help_requested.emit(cap_cid)
					AudioSynth.play_click()
				)
				row.add_child(hb_btn)
			var dos_btn := Button.new()
			dos_btn.text = "Досье"
			dos_btn.custom_minimum_size = Vector2(0, 22)
			DesignTokens.style_button(dos_btn, "recessed", 6, 1)
			DesignTokens.apply_ui(dos_btn, 9, "medium", DesignTokens.TEXT_SECONDARY)
			dos_btn.pressed.connect(func():
				visible = false
				country_dossier_requested.emit(cap_cid)
				AudioSynth.play_click()
			)
			row.add_child(dos_btn)

		box.add_child(row)


func refresh(force: bool = false) -> void:
	if GameBridge.sim == null or not GameBridge.sim.call("is_initialized"):
		return
	var wars: Array = GameBridge.sim.call("get_wars_analyzer_data")
	if wars.is_empty():
		_empty_lbl.visible = true
		_content_split.visible = false
		_title_lbl.text = ""
		_meta_lbl.text = ""
		_btn_peace_sign.visible = false
		_primary_enemy_id = 0
		_selected_war_id = -1
		_last_wars_sig = "empty"
		_last_detail_sig = "empty"
		war_goal_highlight_changed.emit(PackedInt32Array())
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

	var wlist_parts: PackedStringArray = PackedStringArray([str(_selected_war_id)])
	for w in wars:
		wlist_parts.append("%d:%s:%d" % [int(w.get("id", -1)), str(w.get("name", "")), 1 if bool(w.get("player_involved", false)) else 0])
	var wlist_sig := "|".join(wlist_parts)
	if force or wlist_sig != _last_wars_sig:
		_last_wars_sig = wlist_sig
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
			DesignTokens.style_button(wb, "danger" if active_b else "recessed", 8, 4)
			var cap_wid := wid
			wb.pressed.connect(func():
				_selected_war_id = cap_wid
				refresh(true)
				AudioSynth.play_click()
			)
			_wars_list_box.add_child(wb)

	var at: Dictionary = cur_war.get("atk_totals", {})
	var dt: Dictionary = cur_war.get("def_totals", {})
	var caps: Array = cur_war.get("captured_cities", [])
	var diags: Array = cur_war.get("front_analysis", [])
	var wg_info: Dictionary = cur_war.get("war_goal_info", {})
	var battles: Array = GameBridge.sim.call("get_active_battles") if GameBridge.sim.has_method("get_active_battles") else []
	var detail_sig := "%d|%d|%d|%d|%d|%d|%d|%d|%d|%d|%d|%d|%d|%d|%d|%d|%d|%d|%d|%d|%d|%d|%d|%d|%d|%d" % [
		_selected_war_id,
		int(cur_war.get("duration_days", 0)),
		(cur_war.get("attackers", []) as Array).size(),
		(cur_war.get("defenders", []) as Array).size(),
		int(at.get("divisions", 0)), int(dt.get("divisions", 0)),
		int(at.get("front_manpower", 0)), int(dt.get("front_manpower", 0)),
		int(at.get("reserve_manpower", 0)), int(dt.get("reserve_manpower", 0)),
		int(at.get("tanks", 0)), int(dt.get("tanks", 0)),
		int(at.get("aviation", 0)), int(dt.get("aviation", 0)),
		int(at.get("supply_pct", 100)), int(dt.get("supply_pct", 100)),
		int(at.get("manpower_lost", 0)), int(dt.get("manpower_lost", 0)),
		int(at.get("equipment_lost", 0)), int(dt.get("equipment_lost", 0)),
		int(at.get("capitulation_pct", 0.0)), int(dt.get("capitulation_pct", 0.0)),
		(caps.size() * 100 + diags.size() * 2 + (1 if bool(cur_war.get("can_sign_peace", false)) else 0)),
		int(round(float(wg_info.get("war_goal_progress", 0.0)) * 10.0)),
		int(wg_info.get("effective_warscore", 0)),
		battles.size()
	]
	if not force and detail_sig == _last_detail_sig:
		return
	_last_detail_sig = detail_sig

	_title_lbl.text = str(cur_war.get("name", ""))
	_meta_lbl.text = "Начало: %s (%d дн.)" % [
		str(cur_war.get("started_date", "")), int(cur_war.get("duration_days", 0))
	]

	# Populate War Goal card + target region map highlight
	var wg_valid := bool(wg_info.get("valid", false))
	if _wg_card != null:
		_wg_card.visible = wg_valid
		if wg_valid:
			var wgt := int(wg_info.get("type", 0))
			var wg_icons := ["wargoal_conquer", "wargoal_annex", "wargoal_puppet", "wargoal_reparations", "wargoal_liberate"]
			_wg_icon.texture = IconLibrary.get_icon(wg_icons[clampi(wgt, 0, wg_icons.size() - 1)])
			_wg_title_lbl.text = "ЦЕЛЬ ВОЙНЫ: %s" % str(wg_info.get("short_ru", cur_war.get("war_goal_ru", "")))
			var st_ru := str(wg_info.get("status_ru", "Активна"))
			var st_code := int(wg_info.get("status", 0))
			_wg_status_lbl.text = st_ru.to_upper()
			_wg_status_lbl.add_theme_color_override("font_color", DesignTokens.ACCENT_GREEN if st_code == 1 else (DesignTokens.ACCENT_RED if st_code == 2 else DesignTokens.ACCENT_AMBER))
			var wg_prog := float(wg_info.get("war_goal_progress", 0.0))
			var eff_ws := int(wg_info.get("effective_warscore", 0))
			var req_ws := int(wg_info.get("required_warscore", 50))
			var held := bool(wg_info.get("goal_held_by_attacker", false))
			_wg_prog_bar.value = clampf((float(eff_ws) / maxf(1.0, float(req_ws))) * 100.0, 0.0, 100.0)
			_wg_score_lbl.text = "Счёт войны: %d%% / требуется %d%%  |  Тикающий бонус цели: %+.1f%% (%s)" % [
				eff_ws, req_ws, wg_prog, "цель удерживается" if held else "цель не захвачена"
			]
	if visible:
		var hl_rids: PackedInt32Array = wg_info.get("target_region_ids", PackedInt32Array()) if wg_valid else PackedInt32Array()
		war_goal_highlight_changed.emit(hl_rids)

	_populate_side_box(_atk_box, cur_war.get("attackers", []))
	_populate_side_box(_def_box, cur_war.get("defenders", []))

	_clear_box(_balance_box)
	_add_balance_row("Активные дивизии", float(at.get("divisions", 0)), float(dt.get("divisions", 0)),
		"%d див." % int(at.get("divisions", 0)), "%d див." % int(dt.get("divisions", 0)))
	_add_balance_row("Действующая армия (на фронте)", float(at.get("front_manpower", 0)), float(dt.get("front_manpower", 0)),
		IconLibrary.format_pop_short(int(at.get("front_manpower", 0))), IconLibrary.format_pop_short(int(dt.get("front_manpower", 0))))
	_add_balance_row("Резерв (мобилиз. пул)", float(at.get("reserve_manpower", 0)), float(dt.get("reserve_manpower", 0)),
		IconLibrary.format_pop_short(int(at.get("reserve_manpower", 0))), IconLibrary.format_pop_short(int(dt.get("reserve_manpower", 0))))
	_add_balance_row("Бронетехника и танки", float(at.get("tanks", 0)), float(dt.get("tanks", 0)),
		"%d див." % int(at.get("tanks", 0)), "%d див." % int(dt.get("tanks", 0)))
	_add_balance_row("Авиация и БПЛА", float(at.get("aviation", 0)), float(dt.get("aviation", 0)),
		"%d эск." % int(at.get("aviation", 0)), "%d эск." % int(dt.get("aviation", 0)))
	_add_balance_row("Средний уровень снабжения", float(at.get("supply_pct", 100)), float(dt.get("supply_pct", 100)),
		"%d%%" % int(at.get("supply_pct", 100)), "%d%%" % int(dt.get("supply_pct", 100)))

	_clear_box(_casualties_box)
	var cl1 := Label.new()
	DesignTokens.apply_mono(cl1, 11, false, DesignTokens.TEXT_PRIMARY)
	cl1.text = "Потери личного состава:   Агрессоры %s чел.  |  Обороняющиеся %s чел." % [
		IconLibrary.format_int(int(at.get("manpower_lost", 0))),
		IconLibrary.format_int(int(dt.get("manpower_lost", 0)))
	]
	_casualties_box.add_child(cl1)

	var cl2 := Label.new()
	DesignTokens.apply_mono(cl2, 11, false, DesignTokens.TEXT_SECONDARY)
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
		_btn_peace_sign.tooltip_text = "Доступно при перевесе >= 70%% или готовности врага к миру (сейчас: %d%%)" % int(cur_war.get("primary_enemy_cap_pct", 0))

	# Populate Frontline Combat Environment Modifiers
	if _env_box != null:
		_clear_box(_env_box)
		var side_ids: Dictionary = {}
		for p in cur_war.get("attackers", []):
			side_ids[int(p.get("country_id", 0))] = true
		for p in cur_war.get("defenders", []):
			side_ids[int(p.get("country_id", 0))] = true
		var war_battles: Array = []
		for b in battles:
			if side_ids.has(int(b.get("attacker_id", 0))) and side_ids.has(int(b.get("defender_id", 0))):
				war_battles.append(b)
		if war_battles.is_empty():
			# Fallback: show current environmental modifiers in the primary war theater (defender capital)
			var def_list: Array = cur_war.get("defenders", [])
			var theater_env: Dictionary = {}
			if not def_list.is_empty():
				var dcid := int(def_list[0].get("country_id", 0))
				var dcinfo: Dictionary = GameBridge.sim.call("get_country_info", dcid)
				if not dcinfo.is_empty() and GameBridge.sim.has_method("get_env_modifiers_at_cell"):
					theater_env = GameBridge.sim.call("get_env_modifiers_at_cell", float(dcinfo.get("cap_x", 0.0)), float(dcinfo.get("cap_y", 0.0)), 0, false, false, 1, true, 100.0)
			var rtl := RichTextLabel.new()
			rtl.bbcode_enabled = true
			rtl.fit_content = true
			rtl.scroll_active = false
			rtl.add_theme_font_override("normal_font", IconLibrary.get_mono_font(false))
			rtl.add_theme_font_size_override("normal_font_size", 11)
			if not theater_env.is_empty():
				rtl.text = "ТВД (нет активных боёв сейчас): " + _format_env_line_bbcode(theater_env)
			else:
				rtl.text = "[color=#9BA398]Активных столкновений в данном тике нет.[/color]"
			_env_box.add_child(rtl)
		else:
			for i in range(mini(war_battles.size(), 4)):
				var b: Dictionary = war_battles[i]
				var env: Dictionary = b.get("env", {})
				var pc := PanelContainer.new()
				pc.add_theme_stylebox_override("panel", DesignTokens.make_flat_edges(DesignTokens.BG_ELEVATED, DesignTokens.BORDER_GRID, 2, 1, 1, 1, 1, 8, 4))
				var rtl := RichTextLabel.new()
				rtl.bbcode_enabled = true
				rtl.fit_content = true
				rtl.scroll_active = false
				rtl.add_theme_font_override("normal_font", IconLibrary.get_mono_font(false))
				rtl.add_theme_font_size_override("normal_font_size", 10)
				rtl.text = "Сектор #%d: %s" % [i + 1, _format_env_line_bbcode(env)]
				pc.add_child(rtl)
				_env_box.add_child(pc)

	_clear_box(_diag_box)
	for dg in diags:
		var kind := str(dg.get("kind", "warn"))
		var col := DesignTokens.ACCENT_GREEN if kind == "good" else (DesignTokens.ACCENT_RED if kind == "bad" else DesignTokens.ACCENT_AMBER)
		var pc := PanelContainer.new()
		pc.add_theme_stylebox_override("panel", DesignTokens.make_flat_edges(DesignTokens.BG_ELEVATED, col, 3, 1, 1, 1, 1, 8, 4))
		var dl := Label.new()
		dl.text = str(dg.get("text", ""))
		dl.autowrap_mode = TextServer.AUTOWRAP_WORD
		DesignTokens.apply_ui(dl, 11, "regular", DesignTokens.TEXT_PRIMARY)
		pc.add_child(dl)
		_diag_box.add_child(pc)


func _fmt_pct_chip(label: String, pct: int) -> String:
	if pct == 0:
		return "[color=#9BA398]%s: 0%%[/color]" % label
	var col := "#58B872" if pct > 0 else ("#E05252" if pct <= -20 else "#E09C28")
	return "[color=%s]%s: %+d%%[/color]" % [col, label, pct]


func _format_env_line_bbcode(env: Dictionary) -> String:
	var parts: Array[String] = []
	parts.append(_fmt_pct_chip(str(env.get("terrain_ru", "Рельеф")), int(env.get("terrain_atk_pct", 0))))
	parts.append(_fmt_pct_chip(str(env.get("weather_ru", "Погода")), int(env.get("weather_atk_pct", 0))))
	parts.append(_fmt_pct_chip(str(env.get("season_ru", "Сезон")), int(env.get("season_atk_pct", 0))))
	parts.append(_fmt_pct_chip(str(env.get("day_phase_ru", "Время")), int(env.get("time_atk_pct", 0))))
	var wms := float(env.get("wind_ms", 0.0))
	var wcol := "#E09C28" if wms >= 10.0 else "#9BA398"
	parts.append("[color=%s]Ветер: %.0f м/с[/color]" % [wcol, wms])
	var atk_m := int(round(float(env.get("atk_mult", 1.0)) * 100.0))
	var def_m := int(round(float(env.get("def_mult", 1.0)) * 100.0))
	var spd_m := int(round(float(env.get("spd_mult", 1.0)) * 100.0))
	parts.append("[color=#D6DDD2]Итог Атк %d%% / Защ %d%% / Скор %d%%[/color]" % [atk_m, def_m, spd_m])
	return "  |  ".join(parts)
