class_name PeaceTreatyDialog
extends DossierPanel
## War Outcome & Peace Treaty Conference Dossier («Итоги войны и Мирный договор»).
## Built on reusable DossierPanel archive-paper shell (#E4DEC8 / #1F1E1A / #8E342A wax seal)
## with 2.5D cursor tilt, seal parallax, and 45-degree chamfered ratification CTA.

signal treaty_signed(target_id: int, treaty_type: String)
signal war_goal_highlight_changed(rids: PackedInt32Array)

var _winner_id: int = 0
var _loser_id: int = 0
var _selected_treaty: String = "keep_occupied"
var _preview: Dictionary = {}

var _w_flag: TextureRect
var _l_flag: TextureRect
var _w_name: Label
var _l_name: Label
var _stats_lbl: Label
var _cities_lbl: Label
var _wg_card: PanelContainer
var _wg_icon: TextureRect
var _wg_title_lbl: Label
var _wg_meta_lbl: Label
var _wg_prog_bar: ProgressBar
var _option_btns: Dictionary = {}
var _option_descs: Dictionary = {}
var _status_lbl: Label
var _btn_confirm: Button
var _chk_unfreeze: CheckBox
var _chk_lift_sanc: CheckBox
var _chk_forgive_debt: CheckBox
var _chk_trade_pact: CheckBox


func _ready() -> void:
	super._ready()
	close_requested.connect(func():
		war_goal_highlight_changed.emit(PackedInt32Array())
		close_dossier()
		AudioSynth.play_click()
	)
	configure_dossier(
		Vector2(760, 596),
		"ДОСЬЕ № МД-01 // ИТОГИ ВОЙНЫ И МИРНЫЙ ДОГОВОР",
		"МИРНЫЙ ДОГОВОР",
		"Условия прекращения боевых действий и территориального урегулирования",
		"РАТИФИКАЦИЯ",
		true,
		""
	)
	_build_treaty_body()
	visibility_changed.connect(func():
		if not visible:
			war_goal_highlight_changed.emit(PackedInt32Array())
	)


func _build_treaty_body() -> void:
	# Belligerents Banner (archival inset card #DAD2B7)
	var banner := make_inset_panel(14, 10)
	content_vbox.add_child(banner)

	var bvb := VBoxContainer.new()
	bvb.add_theme_constant_override("separation", 6)
	banner.add_child(bvb)

	var brow := HBoxContainer.new()
	brow.add_theme_constant_override("separation", 12)
	brow.alignment = BoxContainer.ALIGNMENT_CENTER
	bvb.add_child(brow)

	var wf_wrap := PanelContainer.new()
	wf_wrap.add_theme_stylebox_override("panel", DesignTokens.make_flat(DesignTokens.PAPER_BG, DesignTokens.PAPER_INK, 0, 1, 1, 1))
	brow.add_child(wf_wrap)
	_w_flag = TextureRect.new()
	_w_flag.custom_minimum_size = Vector2(54, 34)
	_w_flag.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
	_w_flag.texture_filter = CanvasItem.TEXTURE_FILTER_NEAREST
	wf_wrap.add_child(_w_flag)

	_w_name = Label.new()
	_w_name.text = "Победитель"
	DesignTokens.apply_display(_w_name, 15, true, DesignTokens.PAPER_INK)
	brow.add_child(_w_name)

	var vs_lbl := Label.new()
	vs_lbl.text = "—"
	DesignTokens.apply_mono(vs_lbl, 14, true, DesignTokens.PAPER_INK_MUTED)
	brow.add_child(vs_lbl)

	_l_name = Label.new()
	_l_name.text = "Противник"
	DesignTokens.apply_display(_l_name, 15, true, DesignTokens.PAPER_SEAL_RED)
	brow.add_child(_l_name)

	var lf_wrap := PanelContainer.new()
	lf_wrap.add_theme_stylebox_override("panel", DesignTokens.make_flat(DesignTokens.PAPER_BG, DesignTokens.PAPER_INK, 0, 1, 1, 1))
	brow.add_child(lf_wrap)
	_l_flag = TextureRect.new()
	_l_flag.custom_minimum_size = Vector2(54, 34)
	_l_flag.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
	_l_flag.texture_filter = CanvasItem.TEXTURE_FILTER_NEAREST
	lf_wrap.add_child(_l_flag)

	_stats_lbl = Label.new()
	_stats_lbl.horizontal_alignment = HORIZONTAL_ALIGNMENT_CENTER
	_stats_lbl.autowrap_mode = TextServer.AUTOWRAP_WORD
	DesignTokens.apply_mono(_stats_lbl, 11, false, DesignTokens.PAPER_INK)
	bvb.add_child(_stats_lbl)

	_cities_lbl = Label.new()
	_cities_lbl.horizontal_alignment = HORIZONTAL_ALIGNMENT_CENTER
	_cities_lbl.autowrap_mode = TextServer.AUTOWRAP_WORD
	DesignTokens.apply_ui(_cities_lbl, 11, "semibold", DesignTokens.PAPER_SEAL_RED)
	bvb.add_child(_cities_lbl)

	# Active War Goal inset card
	_wg_card = make_inset_panel(12, 8)
	_wg_card.visible = false
	content_vbox.add_child(_wg_card)

	var wg_vb := VBoxContainer.new()
	wg_vb.add_theme_constant_override("separation", 4)
	_wg_card.add_child(wg_vb)

	var wg_top := HBoxContainer.new()
	wg_top.add_theme_constant_override("separation", 8)
	wg_vb.add_child(wg_top)

	_wg_icon = TextureRect.new()
	_wg_icon.texture = IconLibrary.get_icon("wargoal_conquer")
	_wg_icon.custom_minimum_size = Vector2(18, 18)
	_wg_icon.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
	_wg_icon.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
	_wg_icon.modulate = DesignTokens.PAPER_SEAL_RED
	wg_top.add_child(_wg_icon)

	_wg_title_lbl = Label.new()
	_wg_title_lbl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_wg_title_lbl.autowrap_mode = TextServer.AUTOWRAP_WORD
	DesignTokens.apply_display(_wg_title_lbl, 12, true, DesignTokens.PAPER_INK)
	wg_top.add_child(_wg_title_lbl)

	_wg_meta_lbl = Label.new()
	DesignTokens.apply_mono(_wg_meta_lbl, 11, true, DesignTokens.PAPER_SEAL_RED)
	wg_top.add_child(_wg_meta_lbl)

	_wg_prog_bar = ProgressBar.new()
	_wg_prog_bar.max_value = 100.0
	_wg_prog_bar.show_percentage = false
	_wg_prog_bar.custom_minimum_size = Vector2(0, 8)
	_wg_prog_bar.add_theme_stylebox_override("background", DesignTokens.make_flat(DesignTokens.PAPER_BG.darkened(0.08), DesignTokens.PAPER_INK_MUTED, 0, 1, 0, 0))
	_wg_prog_bar.add_theme_stylebox_override("fill", DesignTokens.make_flat(DesignTokens.PAPER_SEAL_RED, DesignTokens.PAPER_SEAL_RED, 0, 0, 0, 0))
	wg_vb.add_child(_wg_prog_bar)

	add_section_title("Статьи мирного урегулирования")

	var defs := [
		["enforce_war_goal", "Исполнить цель войны", "Применить заявленную цель кампании и закрепить итоги на карте и в дипломатии.", "wargoal_conquer"],
		["keep_occupied", "Присоединить захваченные территории", "Закрепить все занятые вашими войсками земли и города за собой, завершить войну.", "check"],
		["full_annex", "Полная аннексия государства", "Полностью включить побеждённое государство и все его области в свой состав.", "crown"],
		["make_colony", "Сделать колонией (марионеткой)", "Восстановить границы страны, подчинив её в статусе вашей зависимой колонии с правом прохода.", "shield"],
		["regime_reparations", "Смена власти и репарации", "Установить вашу форму правления, получить репарации из казны, технику и чертежи технологий; вернуть границы.", "coins"],
		["white_peace", "Белый мир", "Немедленно прекратить боевые действия, отвести войска и восстановить довоенные границы.", "peace"],
	]

	for d in defs:
		var key: String = str(d[0])
		var btn := Button.new()
		btn.alignment = HORIZONTAL_ALIGNMENT_LEFT
		btn.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		btn.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
		btn.custom_minimum_size = Vector2(0, 48)
		btn.icon = IconLibrary.get_icon(str(d[3]))
		btn.text = "%s\n%s" % [str(d[1]), str(d[2])]
		DesignTokens.style_button(btn, "dossier", 12, 6)
		DesignTokens.apply_ui(btn, 12, "medium", DesignTokens.PAPER_INK)
		btn.pressed.connect(func():
			_selected_treaty = key
			_update_option_styles()
			AudioSynth.play_click()
		)
		content_vbox.add_child(btn)
		_option_btns[key] = btn
		_option_descs[key] = str(d[1])

	add_section_title("Экономические и финансовые статьи мирного договора")
	var eco_box := make_inset_panel(10, 6)
	content_vbox.add_child(eco_box)
	var egrid := GridContainer.new()
	egrid.columns = 2
	egrid.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	egrid.add_theme_constant_override("h_separation", 8)
	egrid.add_theme_constant_override("v_separation", 4)
	eco_box.add_child(egrid)

	_chk_unfreeze = _make_paper_chk(egrid, "Разморозить резервы и золото сторон", true)
	_chk_lift_sanc = _make_paper_chk(egrid, "Снять экономические санкции", true)
	_chk_forgive_debt = _make_paper_chk(egrid, "Списать просроченные взаимные долги", false)
	_chk_trade_pact = _make_paper_chk(egrid, "Восстановить торговый пакт и транзит", false)

	# Status note above signature footer
	_status_lbl = Label.new()
	_status_lbl.autowrap_mode = TextServer.AUTOWRAP_WORD
	DesignTokens.apply_ui(_status_lbl, 11, "semibold", DesignTokens.PAPER_INK_MUTED)
	content_vbox.add_child(_status_lbl)

	# Signature / Ratification Footer
	var sign_note := Label.new()
	sign_note.text = "Подпись сторон: _______________"
	DesignTokens.apply_mono(sign_note, 10, false, DesignTokens.PAPER_INK_MUTED)
	footer_hbox.add_child(sign_note)

	var sp := Control.new()
	sp.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	footer_hbox.add_child(sp)

	var cancel_b := Button.new()
	cancel_b.text = "Отложить"
	cancel_b.icon = IconLibrary.get_icon("back")
	cancel_b.custom_minimum_size = Vector2(124, 40)
	DesignTokens.style_button(cancel_b, "dossier", 10, 6)
	cancel_b.pressed.connect(func():
		war_goal_highlight_changed.emit(PackedInt32Array())
		close_dossier()
		AudioSynth.play_click()
	)
	footer_hbox.add_child(cancel_b)

	_btn_confirm = Button.new()
	_btn_confirm.text = "ПОДПИСАТЬ МИРНЫЙ ДОГОВОР"
	_btn_confirm.icon = IconLibrary.get_icon("peace")
	_btn_confirm.custom_minimum_size = Vector2(260, 40)
	DesignTokens.style_chamfer_cta(_btn_confirm, "dossier_stamp", 9.0, 14, 6)
	_btn_confirm.add_theme_font_size_override("font_size", 13)
	_btn_confirm.pressed.connect(_on_confirm_pressed)
	footer_hbox.add_child(_btn_confirm)


func open_for_war(winner_id: int, loser_id: int) -> void:
	if GameBridge.sim == null or winner_id <= 0 or loser_id <= 0:
		return
	_winner_id = winner_id
	_loser_id = loser_id
	_preview = GameBridge.sim.call("get_peace_conference_preview", winner_id, loser_id)
	if not bool(_preview.get("valid", false)):
		visible = false
		return

	var forced := bool(_preview.get("forced_capitulation", false))
	var can_impose := bool(_preview.get("can_impose_terms", false))
	var can_enforce := bool(_preview.get("can_enforce_war_goal", false))
	_selected_treaty = "enforce_war_goal" if can_enforce else ("keep_occupied" if can_impose else "white_peace")

	var ws: Dictionary = GameBridge.sim.call("get_world_summary")
	var date_s := str(ws.get("date", ""))
	var sub_txt := (
		"%s капитулировала — продиктуйте условия мира" % str(_preview.get("loser_name", ""))
	) if forced else (
		"Мирные переговоры: %s (капитуляция врага: %d%%)" % [str(_preview.get("war_name", "")), int(_preview.get("loser_cap_pct", 0))]
	)
	configure_dossier(
		Vector2(760, 596),
		"ДОСЬЕ № МД-01 // %s" % ("АКТ КАПИТУЛЯЦИИ" if forced else "МИРНАЯ КОНФЕРЕНЦИЯ"),
		"МИРНЫЙ ДОГОВОР",
		sub_txt,
		"КАПИТУЛЯЦИЯ" if forced else "РАТИФИКАЦИЯ",
		true,
		date_s
	)

	_w_name.text = str(_preview.get("winner_name", ""))
	_l_name.text = str(_preview.get("loser_name", ""))
	_w_flag.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
	_w_flag.texture = FlagGenerator.get_flag_texture(
		str(_preview.get("winner_flag_layout", "h_tri")), str(_preview.get("winner_flag_c1", "#FFFFFF")),
		str(_preview.get("winner_flag_c2", "#0039A6")), str(_preview.get("winner_flag_c3", "#D52B1E")),
		str(_preview.get("winner_flag_emblem", "none")), 96, 64, str(_preview.get("winner_iso", "")),
		bool(_preview.get("winner_has_custom_flag", false))
	)
	_l_flag.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
	_l_flag.texture = FlagGenerator.get_flag_texture(
		str(_preview.get("loser_flag_layout", "h_tri")), str(_preview.get("loser_flag_c1", "#FFFFFF")),
		str(_preview.get("loser_flag_c2", "#0039A6")), str(_preview.get("loser_flag_c3", "#D52B1E")),
		str(_preview.get("loser_flag_emblem", "none")), 96, 64, str(_preview.get("loser_iso", "")),
		bool(_preview.get("loser_has_custom_flag", false))
	)

	_stats_lbl.text = "Длительность: %d дн.  |  Потери: %s / %s  |  Занято: %.1f%%  |  Капитуляция: %d%%" % [
		int(_preview.get("duration_days", 0)),
		IconLibrary.format_pop_short(int(_preview.get("winner_mp_lost", 0))),
		IconLibrary.format_pop_short(int(_preview.get("loser_mp_lost", 0))),
		float(_preview.get("loser_lost_terr_pct", 0.0)),
		int(_preview.get("loser_cap_pct", 0)),
	]

	var occ: Array = _preview.get("occupied_cities", [])
	if occ.is_empty():
		_cities_lbl.text = "Захваченные ключевые города: нет"
	else:
		var shown: Array[String] = []
		for i in range(mini(occ.size(), 8)):
			shown.append(str(occ[i]))
		var more := (" и ещё %d" % (occ.size() - 8)) if occ.size() > 8 else ""
		_cities_lbl.text = "Контролируемые города врага: " + ", ".join(shown) + more

	var rep_m := int(_preview.get("reparations_money", 150))
	var rep_u := int(_preview.get("reparations_units", 0))
	var rep_t: Array = _preview.get("reparations_techs", [])
	var gov_ru := str(_preview.get("winner_gov_ru", "Авторитаризм"))
	var reg_btn: Button = _option_btns["regime_reparations"]
	reg_btn.text = "Смена власти и репарации\nУстановить «%s», +%d казны, +%d див. техники, +%d техн.; вернуть границы." % [gov_ru, rep_m, rep_u, rep_t.size()]

	# War Goal summary card & enforce_war_goal button
	var wg_info: Dictionary = _preview.get("war_goal_info", {})
	var wg_valid := bool(wg_info.get("valid", false))
	var wg_short := str(_preview.get("war_goal_short_ru", wg_info.get("short_ru", "")))
	var wg_type := int(_preview.get("war_goal_type", 0))
	var wg_req := int(_preview.get("war_goal_required_score", 50))
	var wg_prog := float(_preview.get("war_goal_progress", 0.0))
	var eff_ws := int(_preview.get("effective_warscore", 0))
	var wg_rids: PackedInt32Array = _preview.get("war_goal_target_regions", PackedInt32Array())
	var wg_icons := ["wargoal_conquer", "wargoal_annex", "wargoal_puppet", "wargoal_reparations", "wargoal_liberate"]
	var wg_icon_name: String = wg_icons[clampi(wg_type, 0, wg_icons.size() - 1)]

	if _wg_card != null:
		_wg_card.visible = wg_valid
		if wg_valid:
			_wg_icon.texture = IconLibrary.get_icon(wg_icon_name)
			var st_ru := str(wg_info.get("status_ru", "Активна"))
			_wg_title_lbl.text = "ЦЕЛЬ ВОЙНЫ: %s  [%s]" % [wg_short, st_ru]
			_wg_meta_lbl.text = "Счёт: %d%% / %d%% (тикающий: %+.1f%%)" % [eff_ws, wg_req, wg_prog]
			_wg_prog_bar.value = clampf((float(eff_ws) / maxf(1.0, float(wg_req))) * 100.0, 0.0, 100.0)
	war_goal_highlight_changed.emit(wg_rids if wg_valid else PackedInt32Array())

	if _option_btns.has("enforce_war_goal"):
		var enf_btn: Button = _option_btns["enforce_war_goal"]
		enf_btn.visible = wg_valid
		enf_btn.icon = IconLibrary.get_icon(wg_icon_name)
		var hold_txt := "удерживается (+тикающий счёт)" if bool(wg_info.get("goal_held_by_attacker", false)) else "не удерживается"
		enf_btn.text = "Исполнить цель войны: %s\nСчёт войны: %d%% из %d%% | Прогресс цели: %+.1f%% (%s)." % [
			wg_short, eff_ws, wg_req, wg_prog, hold_txt
		]

	for k: String in _option_btns.keys():
		var b: Button = _option_btns[k]
		if k == "white_peace":
			b.disabled = false
		elif k == "enforce_war_goal":
			b.disabled = not can_enforce
			b.tooltip_text = "" if can_enforce else ("Требуется счёт войны >= %d%% (сейчас %d%%)" % [wg_req, eff_ws])
		else:
			b.disabled = not can_impose
			b.tooltip_text = "" if can_impose else "Требуется капитуляция врага или перевес от 70%"

	# Populate bilateral financial clauses with real amounts / disable inapplicable ones
	var frz_cash := int(_preview.get("frozen_cash_cents", 0))
	var frz_gold := int(_preview.get("frozen_gold_qty", 0))
	var has_frz := (frz_cash > 0 or frz_gold > 0)
	_chk_unfreeze.disabled = not has_frz
	_chk_unfreeze.button_pressed = has_frz
	if has_frz:
		_chk_unfreeze.text = "Разморозить активы (%.1f у.е., %.1f Au)" % [float(frz_cash) / 100.0, float(frz_gold) / 100.0]
	else:
		_chk_unfreeze.text = "Разморозить активы (нет замороженных)"

	var sanc_cnt := int(_preview.get("active_sanctions_count", 0))
	_chk_lift_sanc.disabled = (sanc_cnt <= 0)
	_chk_lift_sanc.button_pressed = (sanc_cnt > 0)
	_chk_lift_sanc.text = ("Снять экономические санкции (%d шт.)" % sanc_cnt) if sanc_cnt > 0 else "Снять экономические санкции (нет активных)"

	var debt_c := int(_preview.get("overdue_debt_cents", 0))
	_chk_forgive_debt.disabled = (debt_c <= 0)
	_chk_forgive_debt.button_pressed = false
	_chk_forgive_debt.text = ("Списать взаимные долги (%.1f у.е.)" % (float(debt_c) / 100.0)) if debt_c > 0 else "Списать взаимные долги (нет долгов)"

	var has_emb := bool(_preview.get("has_trade_embargo", false))
	_chk_trade_pact.disabled = false
	_chk_trade_pact.button_pressed = has_emb
	_chk_trade_pact.text = "Восстановить торговый пакт (снять эмбарго)" if has_emb else "Заключить послевоенный торговый пакт"

	var can_sign := bool(_preview.get("can_sign_peace", false)) or can_enforce
	_btn_confirm.disabled = not can_sign
	var ok_ink := DesignTokens.ACCENT_GREEN.darkened(0.35)
	if forced:
		_status_lbl.text = "Противник полностью разгромлен и обязан принять выбранные условия."
		_status_lbl.add_theme_color_override("font_color", ok_ink)
	elif can_enforce and not can_impose:
		_status_lbl.text = "Счёт войны достаточен (%d%% / %d%%) — можно немедленно исполнить заявленную цель войны." % [eff_ws, wg_req]
		_status_lbl.add_theme_color_override("font_color", ok_ink)
	elif can_impose:
		_status_lbl.text = "Перевес >= 70%: вы можете исполнить цель войны или продиктовать любой итог."
		_status_lbl.add_theme_color_override("font_color", ok_ink)
	elif can_sign:
		_status_lbl.text = "Противник готов к Белому миру. Для исполнения цели войны наберите %d%% счёта." % wg_req
		_status_lbl.add_theme_color_override("font_color", DesignTokens.PAPER_INK_MUTED)
	else:
		_status_lbl.text = "Противник ещё не сломлен (требуется %d%% для цели войны или перевес >= 70%%)." % wg_req
		_status_lbl.add_theme_color_override("font_color", DesignTokens.PAPER_SEAL_RED)

	_update_option_styles()
	open_dossier()


func _update_option_styles() -> void:
	for k: String in _option_btns.keys():
		var b: Button = _option_btns[k]
		if k == _selected_treaty and not b.disabled:
			b.add_theme_stylebox_override("normal", DesignTokens.make_flat_edges(DesignTokens.PAPER_HOVER, DesignTokens.PAPER_SEAL_RED, 4, 1, 1, 1, 0, 12, 8))
			b.add_theme_stylebox_override("hover", DesignTokens.make_flat_edges(DesignTokens.PAPER_HOVER, DesignTokens.PAPER_SEAL_RED, 4, 1, 1, 1, 0, 12, 8))
			b.add_theme_color_override("font_color", DesignTokens.PAPER_INK)
			b.add_theme_color_override("icon_normal_color", DesignTokens.PAPER_SEAL_RED)
		else:
			DesignTokens.style_button(b, "dossier", 12, 8)


func _make_paper_chk(parent: Control, txt: String, def_on: bool) -> CheckBox:
	var c := CheckBox.new()
	c.text = txt
	c.button_pressed = def_on
	c.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	c.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	c.custom_minimum_size = Vector2(0, 30)
	DesignTokens.style_button(c, "dossier", 8, 4)
	var sb_on := DesignTokens.make_flat_edges(DesignTokens.PAPER_HOVER, DesignTokens.PAPER_SEAL_RED, 3, 1, 1, 1, 0, 8, 4)
	c.add_theme_stylebox_override("pressed", sb_on)
	c.add_theme_stylebox_override("hover_pressed", sb_on)
	DesignTokens.apply_ui(c, 11, "medium", DesignTokens.PAPER_INK)
	c.add_theme_color_override("font_color", DesignTokens.PAPER_INK)
	c.add_theme_color_override("font_hover_color", DesignTokens.PAPER_INK)
	c.add_theme_color_override("font_pressed_color", DesignTokens.PAPER_INK)
	c.add_theme_color_override("font_hover_pressed_color", DesignTokens.PAPER_INK)
	parent.add_child(c)
	return c


func _on_confirm_pressed() -> void:
	if GameBridge.sim == null or _loser_id <= 0:
		return
	GameBridge.submit_command({
		"action": "sign_peace_treaty_ex",
		"country_id": _winner_id,
		"target_id": _loser_id,
		"treaty_type": _selected_treaty,
		"clauses": {
			"unfreeze_assets": _chk_unfreeze.button_pressed if _chk_unfreeze != null else false,
			"lift_sanctions": _chk_lift_sanc.button_pressed if _chk_lift_sanc != null else false,
			"forgive_debts": _chk_forgive_debt.button_pressed if _chk_forgive_debt != null else false,
			"trade_pact": _chk_trade_pact.button_pressed if _chk_trade_pact != null else false,
		},
	})
	AudioSynth.play_alliance()
	war_goal_highlight_changed.emit(PackedInt32Array())
	close_dossier()
	treaty_signed.emit(_loser_id, _selected_treaty)
