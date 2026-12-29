class_name UNCharterDialog
extends DossierPanel
## Readable International Law, UN Security Council & Military Blocs Dossier («ООН и военные блоки [U]»).
## Eliminates per-tick UI rebuilds (throttled + dirty signature), protects open OptionButton popups,
## uses unified authoritative GameBridge.submit_command for both SP and ENet MP with live host feedback,
## and presents clear plain-Russian UN resolution cards and structured bloc member rows.

signal transfer_aid_requested(target_cid: int)
signal country_dossier_requested(target_cid: int)

var _status_lbl: Label
var _reply_lbl: Label
var _tab_un_btn: Button
var _tab_blocs_btn: Button
var _un_section: VBoxContainer
var _blocs_section: VBoxContainer
var _res_box: VBoxContainer
var _blocs_box: VBoxContainer
var _sanc_target_opt: OptionButton
var _sanc_target_ids: Array[int] = []
var _sanc_target_meta: Dictionary = {} # cid -> target dict
var _sanc_forecast_lbl: Label
var _war_target_opt: OptionButton
var _war_target_ids: Array[int] = []

var _bloc_filter: String = "all" # "all" | "humans" | "at_war"
var _bloc_filter_btns: Dictionary = {}

var _last_un_sig: String = ""
var _last_blocs_sig: String = ""
var _last_targets_sig: String = ""
var _last_wars_sig: String = ""
var _refresh_accum: float = 0.0
var _dirty_refresh: bool = false


func _ready() -> void:
	super._ready()
	close_requested.connect(func():
		close_dossier()
		AudioSynth.play_click()
	)
	configure_dossier(
		Vector2(880, 620),
		"СВОД МЕЖДУНАРОДНОГО ПРАВА // УСТАВЫ И РЕЗОЛЮЦИИ",
		"ООН И УСТАВЫ ВОЕННЫХ БЛОКОВ",
		"Совет Безопасности ООН, нераспространение ЯО, Статья 5 НАТО и Статья 4 ОДКБ",
		"СБ ООН",
		false,
		""
	)
	_build_charter_body()
	GameBridge.state_updated.connect(func():
		if visible:
			_dirty_refresh = true
	)
	GameBridge.un_action_feedback.connect(_on_un_feedback)


func _process(delta: float) -> void:
	if not visible or not _dirty_refresh:
		return
	_refresh_accum += delta
	if _refresh_accum >= 0.35:
		_refresh_accum = 0.0
		_dirty_refresh = false
		refresh(false)


func _on_un_feedback(ok: bool, message: String) -> void:
	if _reply_lbl != null and message != "":
		_reply_lbl.text = message
		_reply_lbl.add_theme_color_override("font_color", DesignTokens.ACCENT_GREEN.darkened(0.35) if ok else DesignTokens.PAPER_SEAL_RED)
		_reply_lbl.visible = true
	if ok:
		AudioSynth.play_confirm()
	else:
		AudioSynth.play_diplo_reject()
	if visible:
		refresh(true)


func _style_paper_option(opt: OptionButton) -> void:
	DesignTokens.style_button(opt, "dossier", 8, 5)
	DesignTokens.apply_ui(opt, 11, "medium", DesignTokens.PAPER_INK)


func _build_charter_body() -> void:
	# Player International Status strip
	var st_card := make_inset_panel(12, 8)
	content_vbox.add_child(st_card)
	_status_lbl = Label.new()
	_status_lbl.autowrap_mode = TextServer.AUTOWRAP_WORD
	DesignTokens.apply_mono(_status_lbl, 11, true, DesignTokens.PAPER_INK)
	st_card.add_child(_status_lbl)

	_reply_lbl = Label.new()
	_reply_lbl.visible = false
	_reply_lbl.autowrap_mode = TextServer.AUTOWRAP_WORD
	DesignTokens.apply_ui(_reply_lbl, 11, "semibold", DesignTokens.PAPER_SEAL_RED)
	content_vbox.add_child(_reply_lbl)

	# Section tabs
	var tab_row := HBoxContainer.new()
	tab_row.add_theme_constant_override("separation", 6)
	content_vbox.add_child(tab_row)

	_tab_un_btn = Button.new()
	_tab_un_btn.text = "Совет Безопасности ООН"
	_tab_un_btn.icon = IconLibrary.get_icon("un")
	_tab_un_btn.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_tab_un_btn.custom_minimum_size = Vector2(0, 32)
	_tab_un_btn.pressed.connect(func():
		_set_section(0)
		AudioSynth.play_click()
	)
	tab_row.add_child(_tab_un_btn)

	_tab_blocs_btn = Button.new()
	_tab_blocs_btn.text = "Военные блоки (НАТО / ОДКБ)"
	_tab_blocs_btn.icon = IconLibrary.get_icon("constitution")
	_tab_blocs_btn.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_tab_blocs_btn.custom_minimum_size = Vector2(0, 32)
	_tab_blocs_btn.pressed.connect(func():
		_set_section(1)
		AudioSynth.play_click()
	)
	tab_row.add_child(_tab_blocs_btn)

	# ==================== SECTION 1: UN SECURITY COUNCIL ====================
	_un_section = VBoxContainer.new()
	_un_section.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_un_section.add_theme_constant_override("separation", 8)
	content_vbox.add_child(_un_section)

	# Target country card (explicitly labeled + live vote forecast!)
	var target_card := make_inset_panel(12, 8)
	_un_section.add_child(target_card)
	var tvb := VBoxContainer.new()
	tvb.add_theme_constant_override("separation", 6)
	target_card.add_child(tvb)

	var t_hdr := Label.new()
	t_hdr.text = "ИНИЦИАТИВЫ В СОВЕТЕ БЕЗОПАСНОСТИ ООН (ЦЕНА: 40 ПОЛИТ. ВЛАСТИ)"
	DesignTokens.apply_display(t_hdr, 11, true, DesignTokens.PAPER_INK)
	tvb.add_child(t_hdr)

	var trow := HBoxContainer.new()
	trow.add_theme_constant_override("separation", 8)
	tvb.add_child(trow)
	var tlbl := Label.new()
	tlbl.text = "Страна-цель:"
	DesignTokens.apply_ui(tlbl, 11, "semibold", DesignTokens.PAPER_INK)
	trow.add_child(tlbl)

	_sanc_target_opt = OptionButton.new()
	_sanc_target_opt.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_sanc_target_opt.clip_text = true
	_style_paper_option(_sanc_target_opt)
	_sanc_target_opt.item_selected.connect(func(_i): _update_vote_forecast())
	trow.add_child(_sanc_target_opt)

	_sanc_forecast_lbl = Label.new()
	_sanc_forecast_lbl.autowrap_mode = TextServer.AUTOWRAP_WORD
	DesignTokens.apply_mono(_sanc_forecast_lbl, 10, true, DesignTokens.PAPER_INK_MUTED)
	tvb.add_child(_sanc_forecast_lbl)

	# 4 Plain-Russian UN Action Cards (2x2 grid)
	var act_grid := GridContainer.new()
	act_grid.columns = 2
	act_grid.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	act_grid.add_theme_constant_override("h_separation", 8)
	act_grid.add_theme_constant_override("v_separation", 8)
	_un_section.add_child(act_grid)

	_add_un_action_card(act_grid, "Санкции за агрессию",
		"Вводит международное эмбарго против выбранной страны-агрессора (снижает её доход и торговлю на 180 дней).",
		"Внести санкции (40 власти)", "dossier_stamp", func(): _submit_un("sanctions"))

	_add_un_action_card(act_grid, "Осуждение ядерного удара (ДНЯО)",
		"Международный договор о нераспространении ядерного оружия: осуждает применение ЯО и вводит жёсткую изоляцию нарушителя.",
		"Внести осуждение ДНЯО (40 власти)", "dossier", func(): _submit_un("npt_condemn"))

	_add_un_action_card(act_grid, "Фонд восстановления ООН",
		"Выделяет целевой гуманитарный транш из резервов ООН на восстановление экономики пострадавшей страны.",
		"Запросить транш ООН (40 власти)", "dossier", func(): _submit_un("un_recovery_fund"))

	_add_un_action_card(act_grid, "Разморозка зарубежных активов",
		"Требует от стран-хранителей вернуть замороженные золотовалютные резервы выбранного государства.",
		"Внести разморозку (40 власти)", "dossier", func(): _submit_un("un_unfreeze_assets"))

	# Peacekeeping mission card (explicit Active War label)
	var pk_card := make_inset_panel(12, 8)
	_un_section.add_child(pk_card)
	var pkvb := VBoxContainer.new()
	pkvb.add_theme_constant_override("separation", 5)
	pk_card.add_child(pkvb)

	var pkh := Label.new()
	pkh.text = "МИРОТВОРЧЕСКАЯ МИССИЯ ООН (ОСТАНОВКА БОЁВ И ВВОД ГОЛУБЫХ КАСОК)"
	DesignTokens.apply_display(pkh, 11, true, DesignTokens.PAPER_INK)
	pkvb.add_child(pkh)

	var pkd := Label.new()
	pkd.autowrap_mode = TextServer.AUTOWRAP_WORD
	pkd.text = "Принуждает стороны выбранного конфликта к прекращению огня и снижает потери мирного населения."
	DesignTokens.apply_ui(pkd, 10, "regular", DesignTokens.PAPER_INK_MUTED)
	pkvb.add_child(pkd)

	var pkrow := HBoxContainer.new()
	pkrow.add_theme_constant_override("separation", 8)
	pkvb.add_child(pkrow)

	var wlbl := Label.new()
	wlbl.text = "Активная война:"
	DesignTokens.apply_ui(wlbl, 11, "semibold", DesignTokens.PAPER_INK)
	pkrow.add_child(wlbl)

	_war_target_opt = OptionButton.new()
	_war_target_opt.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_war_target_opt.clip_text = true
	_style_paper_option(_war_target_opt)
	pkrow.add_child(_war_target_opt)

	var b_pk := Button.new()
	b_pk.text = "Направить миротворцев (40 власти)"
	DesignTokens.style_button(b_pk, "dossier", 10, 5)
	DesignTokens.apply_ui(b_pk, 11, "semibold", DesignTokens.PAPER_INK)
	b_pk.pressed.connect(func(): _submit_un("peacekeeping"))
	pkrow.add_child(b_pk)

	# Active UN Resolutions Table
	var rcap := Label.new()
	rcap.text = "ДЕЙСТВУЮЩИЕ РЕЗОЛЮЦИИ СБ ООН (ТИП | ЦЕЛЬ | ИНИЦИАТОР | ГОЛОСА | ОСТАЛОСЬ)"
	DesignTokens.apply_display(rcap, 10, true, DesignTokens.PAPER_INK)
	_un_section.add_child(rcap)

	_res_box = VBoxContainer.new()
	_res_box.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_res_box.add_theme_constant_override("separation", 5)
	_un_section.add_child(_res_box)

	# ==================== SECTION 2: MILITARY BLOCS ====================
	_blocs_section = VBoxContainer.new()
	_blocs_section.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_blocs_section.add_theme_constant_override("separation", 8)
	_blocs_section.visible = false
	content_vbox.add_child(_blocs_section)

	var bfilt := HBoxContainer.new()
	bfilt.add_theme_constant_override("separation", 6)
	_blocs_section.add_child(bfilt)
	var bfl := Label.new()
	bfl.text = "Показать участников:"
	DesignTokens.apply_ui(bfl, 11, "semibold", DesignTokens.PAPER_INK)
	bfilt.add_child(bfl)

	for bf in [["all", "Все"], ["humans", "Игроки"], ["at_war", "В войне"]]:
		var fk := str(bf[0])
		var fb := Button.new()
		fb.text = str(bf[1])
		fb.custom_minimum_size = Vector2(96, 26)
		fb.pressed.connect(func():
			_bloc_filter = fk
			_style_bloc_filter_btns()
			_last_blocs_sig = ""
			refresh(true)
			AudioSynth.play_click()
		)
		bfilt.add_child(fb)
		_bloc_filter_btns[fk] = fb
	_style_bloc_filter_btns()

	_blocs_box = VBoxContainer.new()
	_blocs_box.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_blocs_box.add_theme_constant_override("separation", 9)
	_blocs_section.add_child(_blocs_box)

	# Footer
	var fnote := Label.new()
	fnote.text = "Канцелярия международных договоров // Заверено печатью"
	DesignTokens.apply_mono(fnote, 10, false, DesignTokens.PAPER_INK_MUTED)
	fnote.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	footer_hbox.add_child(fnote)

	var ok_b := Button.new()
	ok_b.text = "Закрыть досье"
	ok_b.icon = IconLibrary.get_icon("check")
	ok_b.custom_minimum_size = Vector2(150, 34)
	DesignTokens.style_button(ok_b, "dossier", 10, 5)
	ok_b.pressed.connect(func():
		close_dossier()
		AudioSynth.play_click()
	)
	footer_hbox.add_child(ok_b)

	_set_section(0)


func _add_un_action_card(parent: Control, title_txt: String, desc_txt: String, btn_txt: String, btn_style: String, cb: Callable) -> void:
	var card := make_inset_panel(10, 8)
	card.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	parent.add_child(card)
	var vb := VBoxContainer.new()
	vb.add_theme_constant_override("separation", 5)
	card.add_child(vb)

	var tl := Label.new()
	tl.text = title_txt
	DesignTokens.apply_display(tl, 11, true, DesignTokens.PAPER_INK)
	vb.add_child(tl)

	var dl := Label.new()
	dl.text = desc_txt
	dl.autowrap_mode = TextServer.AUTOWRAP_WORD
	dl.size_flags_vertical = Control.SIZE_EXPAND_FILL
	DesignTokens.apply_ui(dl, 10, "regular", DesignTokens.PAPER_INK_MUTED)
	vb.add_child(dl)

	var b := Button.new()
	b.text = btn_txt
	b.clip_text = true
	b.custom_minimum_size = Vector2(0, 28)
	DesignTokens.style_button(b, btn_style, 8, 4)
	DesignTokens.apply_ui(b, 10, "semibold", DesignTokens.PAPER_BG if btn_style == "dossier_stamp" else DesignTokens.PAPER_INK)
	b.pressed.connect(cb)
	vb.add_child(b)


func _style_bloc_filter_btns() -> void:
	for k in _bloc_filter_btns.keys():
		var b: Button = _bloc_filter_btns[k]
		var active := (str(k) == _bloc_filter)
		DesignTokens.style_button(b, "dossier_stamp" if active else "dossier", 8, 3)
		DesignTokens.apply_ui(b, 10, "semibold", DesignTokens.PAPER_BG if active else DesignTokens.PAPER_INK)


func _set_section(idx: int) -> void:
	if _un_section != null:
		_un_section.visible = (idx == 0)
	if _blocs_section != null:
		_blocs_section.visible = (idx == 1)
	if _tab_un_btn != null and _tab_blocs_btn != null:
		var sb_act := DesignTokens.make_flat_edges(DesignTokens.PAPER_HOVER, DesignTokens.PAPER_SEAL_DARK, 1, 1, 1, 3, 0, 10, 5)
		for pair in [[_tab_un_btn, idx == 0], [_tab_blocs_btn, idx == 1]]:
			var tb: Button = pair[0]
			var is_on: bool = bool(pair[1])
			DesignTokens.style_button(tb, "dossier", 10, 5)
			if is_on:
				tb.add_theme_stylebox_override("normal", sb_act)
				tb.add_theme_stylebox_override("hover", sb_act)
				tb.add_theme_color_override("font_color", DesignTokens.PAPER_INK)
				tb.add_theme_color_override("icon_normal_color", DesignTokens.PAPER_INK)


func open_dialog() -> void:
	_reply_lbl.visible = false
	if GameBridge.sim != null and GameBridge.sim.call("is_initialized"):
		var ws: Dictionary = GameBridge.sim.call("get_world_summary")
		if doc_date_label != null:
			doc_date_label.text = str(ws.get("date", ""))
	open_dossier()
	refresh(true)


func _submit_un(res_type: String) -> void:
	if GameBridge.sim == null:
		return
	var target_id := 0
	if res_type == "peacekeeping":
		if _war_target_opt.selected >= 0 and _war_target_opt.selected < _war_target_ids.size():
			target_id = _war_target_ids[_war_target_opt.selected]
	else:
		if _sanc_target_opt.selected >= 0 and _sanc_target_opt.selected < _sanc_target_ids.size():
			target_id = _sanc_target_ids[_sanc_target_opt.selected]
	# Unified authoritative pipeline for BOTH SP and ENet MP!
	GameBridge.submit_command({
		"action": "un_propose",
		"res_type": res_type,
		"target_cid": target_id,
		"secondary_cid": 0,
	})
	AudioSynth.play_click()


func _run_charter_action(act: String) -> void:
	if GameBridge.sim == null:
		return
	GameBridge.submit_command({
		"action": "charter_action",
		"charter_action": act,
	})
	AudioSynth.play_click()


func _update_vote_forecast() -> void:
	if _sanc_forecast_lbl == null:
		return
	if _sanc_target_opt.selected < 0 or _sanc_target_opt.selected >= _sanc_target_ids.size():
		_sanc_forecast_lbl.text = "Прогноз голосования СБ ООН: выберите государство-цель."
		return
	var tid := _sanc_target_ids[_sanc_target_opt.selected]
	var td: Dictionary = _sanc_target_meta.get(tid, {})
	if td.is_empty():
		_sanc_forecast_lbl.text = "Прогноз голосования СБ ООН: зависит от агрессии и отношений в Совете Безопасности."
		return
	var vf := int(td.get("votes_for_sanc", 0))
	var va := int(td.get("votes_against_sanc", 0))
	var vab := int(td.get("votes_abstain_sanc", 0))
	var notes: Array[String] = []
	if bool(td.get("has_frozen_assets", false)):
		notes.append("есть замороженные активы")
	if bool(td.get("has_npt_violation", false)):
		notes.append("нарушение ДНЯО")
	if bool(td.get("sanctioned", false)):
		notes.append("уже под санкциями")
	var extra := ("  |  " + ", ".join(notes)) if not notes.is_empty() else ""
	_sanc_forecast_lbl.text = "Прогноз СБ по санкциям: За %d / Против %d / Воздерж. %d%s" % [vf, va, vab, extra]


func refresh(force: bool = false) -> void:
	if GameBridge.sim == null or not GameBridge.sim.call("is_initialized"):
		return
	var my_cid := GameBridge.player_country_id
	var info: Dictionary = GameBridge.sim.call("get_un_and_charters_info", my_cid)

	var pp := int(info.get("player_pp", 0))
	var parts: Array[String] = []
	parts.append("Полит. власть: %d" % pp)
	parts.append("Агрессия: %d/100" % int(info.get("aggression_infamy", 0)))
	var uns := int(info.get("un_sanctions_days", 0))
	var npt := int(info.get("npt_isolation_days", 0))
	var nat := int(info.get("nato_sanctions_days", 0))
	var cst := int(info.get("csto_exercise_bonus_days", 0))
	parts.append(("Санкции ООН: %d дн." % uns) if uns > 0 else "Санкции ООН: нет")
	if npt > 0:
		parts.append("Изоляция ДНЯО: %d дн." % npt)
	if nat > 0:
		parts.append("Санкции НАТО: %d дн." % nat)
	if cst > 0:
		parts.append("Учения ОДКБ: +6%% опыт (%d дн.)" % cst)
	_status_lbl.text = "Статус:  " + "  |  ".join(parts)

	# 1. Targets dropdown (NEVER reset while open!)
	var tlist: Array = info.get("sanction_targets", [])
	var tsig := "%d" % tlist.size()
	for td in tlist:
		tsig += "|%d:%d:%d" % [int(td.get("id", 0)), int(td.get("infamy", 0)), int(td.get("votes_for_sanc", 0))]
	if (force or tsig != _last_targets_sig) and not _sanc_target_opt.get_popup().visible:
		_last_targets_sig = tsig
		var prev_s := _sanc_target_ids[_sanc_target_opt.selected] if (_sanc_target_opt.selected >= 0 and _sanc_target_opt.selected < _sanc_target_ids.size()) else -1
		_sanc_target_opt.clear()
		_sanc_target_ids.clear()
		_sanc_target_meta.clear()
		for td in tlist:
			var tid := int(td.get("id", 0))
			if tid <= 0:
				continue
			_sanc_target_ids.append(tid)
			_sanc_target_meta[tid] = td
			var tags: Array[String] = []
			if int(td.get("infamy", 0)) > 0:
				tags.append("агрессия %d" % int(td.get("infamy", 0)))
			if bool(td.get("sanctioned", false)):
				tags.append("санкции")
			if bool(td.get("has_frozen_assets", false)):
				tags.append("заморозка")
			if bool(td.get("is_human", false)):
				tags.append("Игрок")
			var suf := (" [" + ", ".join(tags) + "]") if not tags.is_empty() else ""
			_sanc_target_opt.add_item("%s%s" % [str(td.get("name", "")), suf])
			if tid == prev_s:
				_sanc_target_opt.selected = _sanc_target_ids.size() - 1
		if _sanc_target_ids.is_empty():
			_sanc_target_opt.add_item("Нет доступных стран")
	_update_vote_forecast()

	# 2. Active wars dropdown (NEVER reset while open!)
	var wars: Array = GameBridge.sim.call("get_wars_analyzer_data")
	var wsig := "%d" % wars.size()
	for wd in wars:
		wsig += "|%d" % int(wd.get("id", 0))
	if (force or wsig != _last_wars_sig) and not _war_target_opt.get_popup().visible:
		_last_wars_sig = wsig
		var prev_w := _war_target_ids[_war_target_opt.selected] if (_war_target_opt.selected >= 0 and _war_target_opt.selected < _war_target_ids.size()) else -1
		_war_target_opt.clear()
		_war_target_ids.clear()
		if wars.is_empty():
			_war_target_opt.add_item("Нет активных войн для миротворцев ООН")
		else:
			for idx_w in range(wars.size()):
				var wd: Dictionary = wars[idx_w]
				var wid := int(wd.get("id", 0))
				_war_target_ids.append(wid)
				_war_target_opt.add_item("%s (%d дн.)" % [str(wd.get("name", "")), int(wd.get("duration_days", 0))])
				if wid == prev_w:
					_war_target_opt.selected = idx_w

	# 3. Active UN Resolutions Table (dirty-gated!)
	var res_list: Array = info.get("resolutions", [])
	var rsig := "%d" % res_list.size()
	for rd in res_list:
		rsig += "|%s:%s:%d" % [str(rd.get("type", "")), str(rd.get("title", "")), int(rd.get("days_remaining", 0))]
	if force or rsig != _last_un_sig:
		_last_un_sig = rsig
		for ch in _res_box.get_children():
			_res_box.remove_child(ch)
			ch.queue_free()
		if res_list.is_empty():
			var nl := Label.new()
			nl.text = "Активных резолюций Совета Безопасности ООН пока нет."
			nl.autowrap_mode = TextServer.AUTOWRAP_WORD
			DesignTokens.apply_ui(nl, 11, "regular", DesignTokens.PAPER_INK_MUTED)
			_res_box.add_child(nl)
		else:
			for rd in res_list:
				var rtype := str(rd.get("type", "sanctions"))
				var brd := DesignTokens.PAPER_SEAL_RED if rtype == "npt_condemn" else (DesignTokens.ACCENT_BLUE if rtype == "peacekeeping" else DesignTokens.PAPER_SEAL_DARK)
				var pc := PanelContainer.new()
				pc.add_theme_stylebox_override("panel", DesignTokens.make_flat_edges(DesignTokens.PAPER_INSET, brd, 3, 1, 1, 1, 0, 10, 6))
				var rvb := VBoxContainer.new()
				rvb.add_theme_constant_override("separation", 2)
				pc.add_child(rvb)
				var l1 := Label.new()
				l1.autowrap_mode = TextServer.AUTOWRAP_WORD
				l1.text = "%s  |  Инициатор: %s  |  За %d / Против %d / Воздерж. %d  |  Осталось: %d дн." % [
					str(rd.get("title", "")), str(rd.get("proposer_name", "СБ ООН")),
					int(rd.get("votes_for", 0)), int(rd.get("votes_against", 0)), int(rd.get("votes_abstain", 0)),
					int(rd.get("days_remaining", 0)),
				]
				DesignTokens.apply_mono(l1, 10, true, brd)
				rvb.add_child(l1)
				var l2 := Label.new()
				l2.text = str(rd.get("desc", ""))
				l2.autowrap_mode = TextServer.AUTOWRAP_WORD
				DesignTokens.apply_ui(l2, 10, "regular", DesignTokens.PAPER_INK)
				rvb.add_child(l2)
				_res_box.add_child(pc)

	# 4. Military Blocs with Structured Member Rows (dirty-gated!)
	var blocs: Array = info.get("blocs", [])
	var bsig := "%s|%d" % [_bloc_filter, blocs.size()]
	var ordered_blocs := blocs.duplicate()
	ordered_blocs.sort_custom(func(a: Dictionary, b: Dictionary) -> bool:
		var ma := 1 if bool(a.get("is_member", false)) else 0
		var mb := 1 if bool(b.get("is_member", false)) else 0
		if ma != mb:
			return ma > mb
		return int(a.get("member_count", 0)) > int(b.get("member_count", 0))
	)
	for bd in ordered_blocs:
		bsig += "|%s:%d:%d:%d" % [str(bd.get("name", "")), int(bd.get("member_count", 0)), int(bd.get("council_cooldown_days", 0)), int(bd.get("exercises_cooldown_days", 0))]
		for mb in bd.get("members", []):
			bsig += ",%d:%d:%d:%d" % [int(mb.get("id", 0)), 1 if bool(mb.get("at_war", false)) else 0, 1 if bool(mb.get("can_join_war", false)) else 0, int(mb.get("army_count", 0))]
	if force or bsig != _last_blocs_sig:
		_last_blocs_sig = bsig
		_rebuild_blocs_section(ordered_blocs, my_cid)


func _rebuild_blocs_section(blocs: Array, my_cid: int) -> void:
	for ch in _blocs_box.get_children():
		_blocs_box.remove_child(ch)
		ch.queue_free()
	var g_badge: String = KeybindManager.get_badge("ui_transfer_aid")

	for bd in blocs:
		var ct := str(bd.get("charter_type", "custom"))
		var is_mem := bool(bd.get("is_member", false))
		var b_col := DesignTokens.ACCENT_BLUE if ct == "nato" else (DesignTokens.ACCENT_GREEN.darkened(0.32) if ct == "csto" else DesignTokens.PAPER_SEAL_DARK)
		var card := PanelContainer.new()
		card.add_theme_stylebox_override("panel", DesignTokens.make_flat_edges(DesignTokens.PAPER_INSET, b_col, 4, 1, 1, 1, 0, 12, 9))
		var cvb := VBoxContainer.new()
		cvb.add_theme_constant_override("separation", 6)
		card.add_child(cvb)

		var hdr_l := Label.new()
		hdr_l.text = "%s (%d участников)  |  Лидер: %s%s" % [
			str(bd.get("name", "")), int(bd.get("member_count", 0)),
			str(bd.get("leader_name", "")), "  [ВАШ БЛОК]" if is_mem else ""
		]
		hdr_l.autowrap_mode = TextServer.AUTOWRAP_WORD
		DesignTokens.apply_display(hdr_l, 12, true, b_col)
		cvb.add_child(hdr_l)

		# 2 concise rules bullets
		var rules_txt := ""
		if ct == "nato":
			rules_txt = "- Статья 5: коллективная оборона срабатывает при нападении на члена НАТО.\n- Против агрессоров вне НАТО блок вводит санкции и направляет ленд-лиз. Вступление в войне запрещено."
		elif ct == "csto":
			rules_txt = "- Статья 4: при нападении на участника ОДКБ союзники обязаны поддержать оборону.\n- Автоматическое право прохода войск и совместные учения (+6% к боевому опыту)."
		else:
			rules_txt = "- Коллективная оборона при нападении на участника и свободный проход войск.\n- Совместные исследования (+15% темпа науки). Вступление в войне запрещено."
		var ll := Label.new()
		ll.text = rules_txt
		ll.autowrap_mode = TextServer.AUTOWRAP_WORD
		DesignTokens.apply_ui(ll, 10, "regular", DesignTokens.PAPER_INK)
		cvb.add_child(ll)

		var al_id := int(bd.get("id", 0))
		if is_mem:
			var abox := HFlowContainer.new()
			abox.add_theme_constant_override("h_separation", 8)
			abox.add_theme_constant_override("v_separation", 5)
			cvb.add_child(abox)

			var c_cd := int(bd.get("council_cooldown_days", 0))
			var b_cn := Button.new()
			b_cn.text = ("Созвать совет блока (30 власти, +отношения)" if c_cd <= 0 else "Совет блока (через %d дн.)" % c_cd)
			b_cn.disabled = (c_cd > 0)
			DesignTokens.style_button(b_cn, "dossier", 10, 5)
			DesignTokens.apply_ui(b_cn, 10, "semibold", DesignTokens.PAPER_INK)
			b_cn.pressed.connect(func(): _run_charter_action("summon_council"))
			abox.add_child(b_cn)

			var e_cd := int(bd.get("exercises_cooldown_days", 0))
			var b_ex := Button.new()
			b_ex.text = ("Совместные учения (250 казны, +6% опыт)" if e_cd <= 0 else "Учения блока (через %d дн.)" % e_cd)
			b_ex.disabled = (e_cd > 0)
			DesignTokens.style_button(b_ex, "dossier_stamp", 10, 5)
			DesignTokens.apply_ui(b_ex, 10, "semibold", DesignTokens.PAPER_BG)
			b_ex.pressed.connect(func(): _run_charter_action("joint_exercises"))
			abox.add_child(b_ex)

			if bool(bd.get("can_leave", true)):
				var b_lv := Button.new()
				b_lv.text = "Выйти из блока"
				DesignTokens.style_button(b_lv, "danger", 10, 5)
				DesignTokens.apply_ui(b_lv, 10, "semibold", DesignTokens.TEXT_BRIGHT)
				var lv_al_id := al_id
				var lv_al_name := str(bd.get("name", ""))
				b_lv.pressed.connect(func():
					_confirm_bloc_action("Выход из блока", "Вы действительно хотите выйти из блока «%s»? Право прохода по уставу будет отозвано, а союзники получат штраф к отношениям." % lv_al_name, func():
						GameBridge.submit_command({"action": "leave_alliance", "alliance_id": lv_al_id})
						_last_blocs_sig = ""
						AudioSynth.play_click()
					)
				)
				abox.add_child(b_lv)

		# Structured Member Rows (replaces unreadable comma paragraphs!)
		var members: Array = bd.get("members", [])
		var shown_m := 0
		for mb in members:
			var mcid := int(mb.get("id", 0))
			var m_hum := bool(mb.get("is_human", false))
			var m_war := bool(mb.get("at_war", false))
			if _bloc_filter == "humans" and not m_hum:
				continue
			if _bloc_filter == "at_war" and not m_war:
				continue
			shown_m += 1

			var row_p := PanelContainer.new()
			row_p.add_theme_stylebox_override("panel", DesignTokens.make_flat(DesignTokens.PAPER_BG, DesignTokens.PAPER_RULE, 0, 1, 7, 4))
			cvb.add_child(row_p)

			var rhb := HBoxContainer.new()
			rhb.add_theme_constant_override("separation", 7)
			row_p.add_child(rhb)

			var fl := TextureRect.new()
			fl.custom_minimum_size = Vector2(28, 18)
			fl.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
			fl.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
			fl.texture_filter = CanvasItem.TEXTURE_FILTER_NEAREST
			fl.texture = FlagGenerator.get_flag_texture(
				str(mb.get("flag_layout", "h_tri")), str(mb.get("flag_c1", "#FFFFFF")),
				str(mb.get("flag_c2", "#0039A6")), str(mb.get("flag_c3", "#D52B1E")),
				str(mb.get("flag_emblem", "none")), 96, 64, str(mb.get("iso", "")),
				bool(mb.get("has_custom_flag", false))
			)
			rhb.add_child(fl)

			var badges: Array[String] = []
			if m_hum:
				badges.append("Игрок")
			if bool(mb.get("is_leader", false)):
				badges.append("Лидер")
			if bool(mb.get("under_attack", false)):
				badges.append("Под атакой")
			elif m_war:
				badges.append("В войне")
			var btag := ("  [" + ", ".join(badges) + "]") if not badges.is_empty() else ""

			var info_l := Label.new()
			info_l.size_flags_horizontal = Control.SIZE_EXPAND_FILL
			info_l.clip_text = true
			info_l.text_overrun_behavior = TextServer.OVERRUN_TRIM_ELLIPSIS
			var rel_s := "" if mcid == my_cid else ("  |  Отн.: %+d" % int(mb.get("relation", 0)))
			info_l.text = "%s%s  |  Армия: %d див.%s" % [str(mb.get("name", "")), btag, int(mb.get("army_count", 0)), rel_s]
			DesignTokens.apply_ui(info_l, 10, "semibold" if m_hum or mcid == my_cid else "medium",
				DesignTokens.PAPER_SEAL_RED if m_war else DesignTokens.PAPER_INK)
			rhb.add_child(info_l)

			if mcid != my_cid:
				if bool(mb.get("can_join_war", false)):
					var b_jw := Button.new()
					b_jw.text = "Поддержать в войне"
					DesignTokens.style_button(b_jw, "dossier_stamp", 7, 2)
					DesignTokens.apply_ui(b_jw, 10, "semibold", DesignTokens.PAPER_BG)
					var ally_cap := mcid
					b_jw.pressed.connect(func():
						GameBridge.submit_command({"action": "join_ally_war", "ally_id": ally_cap, "enemy_id": 0})
						AudioSynth.play_war_horn()
					)
					rhb.add_child(b_jw)

				var b_hlp := Button.new()
				b_hlp.text = "Помочь [%s]" % g_badge
				DesignTokens.style_button(b_hlp, "dossier", 7, 2)
				DesignTokens.apply_ui(b_hlp, 10, "semibold", DesignTokens.PAPER_INK)
				var h_cap := mcid
				b_hlp.pressed.connect(func():
					AudioSynth.play_click()
					transfer_aid_requested.emit(h_cap)
				)
				rhb.add_child(b_hlp)

				var b_dos := Button.new()
				b_dos.text = "Досье"
				DesignTokens.style_button(b_dos, "dossier", 7, 2)
				DesignTokens.apply_ui(b_dos, 10, "medium", DesignTokens.PAPER_INK)
				var d_cap := mcid
				b_dos.pressed.connect(func():
					AudioSynth.play_click()
					country_dossier_requested.emit(d_cap)
				)
				rhb.add_child(b_dos)

				if bool(mb.get("can_kick", false)):
					var b_kick := Button.new()
					b_kick.text = "Исключить"
					DesignTokens.style_button(b_kick, "danger", 7, 2)
					DesignTokens.apply_ui(b_kick, 10, "semibold", DesignTokens.TEXT_BRIGHT)
					var k_cid := mcid
					var k_name := str(mb.get("name", ""))
					var k_al := al_id
					var k_al_name := str(bd.get("name", ""))
					b_kick.pressed.connect(func():
						_confirm_bloc_action("Исключение из блока", "Исключить «%s» из блока «%s»? Право прохода будет снято, установится 30-дневное перемирие и штраф к отношениям." % [k_name, k_al_name], func():
							GameBridge.submit_command({"action": "kick_alliance_member", "alliance_id": k_al, "target_cid": k_cid})
							_last_blocs_sig = ""
							AudioSynth.play_click()
						)
					)
					rhb.add_child(b_kick)

		if shown_m == 0:
			var empty_m := Label.new()
			empty_m.text = "Нет участников, подходящих под выбранный фильтр."
			DesignTokens.apply_ui(empty_m, 10, "regular", DesignTokens.PAPER_INK_MUTED)
			cvb.add_child(empty_m)

		_blocs_box.add_child(card)


func _confirm_bloc_action(title_ru: String, body_ru: String, on_yes: Callable) -> void:
	var prev := find_child("BlocConfirmOverlay", true, false)
	if prev != null:
		prev.queue_free()
	var ov := ColorRect.new()
	ov.name = "BlocConfirmOverlay"
	ov.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	ov.color = Color(0.03, 0.04, 0.06, 0.65)
	add_child(ov)

	var pc := PanelContainer.new()
	pc.anchor_left = 0.5
	pc.anchor_right = 0.5
	pc.anchor_top = 0.5
	pc.anchor_bottom = 0.5
	pc.offset_left = -220
	pc.offset_right = 220
	pc.offset_top = -90
	pc.offset_bottom = 90
	pc.add_theme_stylebox_override("panel", DesignTokens.make_flat(DesignTokens.BG_BASE, DesignTokens.ACCENT_RED, 2, 1, 14, 12))
	ov.add_child(pc)

	var vb := VBoxContainer.new()
	vb.add_theme_constant_override("separation", 10)
	pc.add_child(vb)

	var tl := Label.new()
	tl.text = title_ru.to_upper()
	DesignTokens.apply_display(tl, 12, true, DesignTokens.ACCENT_RED)
	vb.add_child(tl)

	var bl := Label.new()
	bl.text = body_ru
	bl.autowrap_mode = TextServer.AUTOWRAP_WORD
	bl.size_flags_vertical = Control.SIZE_EXPAND_FILL
	DesignTokens.apply_ui(bl, 11, "regular", DesignTokens.TEXT_PRIMARY)
	vb.add_child(bl)

	var brow := HBoxContainer.new()
	brow.add_theme_constant_override("separation", 8)
	vb.add_child(brow)

	var b_yes := Button.new()
	b_yes.text = "Подтвердить"
	b_yes.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	b_yes.custom_minimum_size = Vector2(0, 32)
	DesignTokens.style_button(b_yes, "danger", 10, 4)
	b_yes.pressed.connect(func():
		ov.queue_free()
		on_yes.call()
	)
	brow.add_child(b_yes)

	var b_no := Button.new()
	b_no.text = "Отмена"
	b_no.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	b_no.custom_minimum_size = Vector2(0, 32)
	DesignTokens.style_button(b_no, "normal", 10, 4)
	b_no.pressed.connect(func():
		ov.queue_free()
		AudioSynth.play_click()
	)
	brow.add_child(b_no)


func dismiss_confirm_overlay() -> bool:
	var prev := find_child("BlocConfirmOverlay", true, false)
	if prev != null:
		prev.queue_free()
		return true
	return false


func close_dossier() -> void:
	dismiss_confirm_overlay()
	super.close_dossier()
