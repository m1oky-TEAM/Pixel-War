class_name UNCharterDialog
extends DossierPanel
## United Nations Security Council, NPT, and NATO / CSTO Charters Dossier.
## Uses the contrasting "Штабное досье" archive-paper visual system (#E4DEC8 / #1F1E1A)
## with dark official seal (#2A2B27), 2.5D cursor tilt, and seal parallax.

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
var _war_target_opt: OptionButton
var _war_target_ids: Array[int] = []
var _active_section: int = 0


func _ready() -> void:
	super._ready()
	close_requested.connect(func():
		close_dossier()
		AudioSynth.play_click()
	)
	configure_dossier(
		Vector2(860, 620),
		"СВОД МЕЖДУНАРОДНОГО ПРАВА // УСТАВЫ И РЕЗОЛЮЦИИ",
		"ООН И УСТАВЫ ВОЕННЫХ БЛОКОВ",
		"Совет Безопасности ООН, ДНЯО, Статья 5 НАТО и Статья 4 ОДКБ",
		"СБ ООН",
		false,
		""
	)
	_build_charter_body()
	GameBridge.state_updated.connect(func():
		if visible:
			refresh()
	)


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

	# Archival folder section switches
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
	_tab_blocs_btn.text = "Уставы НАТО и ОДКБ"
	_tab_blocs_btn.icon = IconLibrary.get_icon("constitution")
	_tab_blocs_btn.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_tab_blocs_btn.custom_minimum_size = Vector2(0, 32)
	_tab_blocs_btn.pressed.connect(func():
		_set_section(1)
		AudioSynth.play_click()
	)
	tab_row.add_child(_tab_blocs_btn)

	# SECTION 1: UN Security Council & Resolutions
	_un_section = VBoxContainer.new()
	_un_section.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_un_section.add_theme_constant_override("separation", 8)
	content_vbox.add_child(_un_section)

	var prop_card := make_inset_panel(12, 9)
	_un_section.add_child(prop_card)
	var pvb := VBoxContainer.new()
	pvb.add_theme_constant_override("separation", 7)
	prop_card.add_child(pvb)

	var ph := Label.new()
	ph.text = "ВНЕСТИ РЕЗОЛЮЦИЮ В СОВЕТ БЕЗОПАСНОСТИ ООН (40 ПОЛИТ. ВЛАСТИ)"
	DesignTokens.apply_display(ph, 11, true, DesignTokens.PAPER_INK)
	pvb.add_child(ph)

	# Row 1: Sanctions & NPT
	var r1 := HBoxContainer.new()
	r1.add_theme_constant_override("separation", 6)
	pvb.add_child(r1)
	_sanc_target_opt = OptionButton.new()
	_sanc_target_opt.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_sanc_target_opt.clip_text = true
	_style_paper_option(_sanc_target_opt)
	r1.add_child(_sanc_target_opt)

	var b_sanc := Button.new()
	b_sanc.text = "Санкции за агрессию"
	DesignTokens.style_button(b_sanc, "dossier_stamp", 10, 5)
	DesignTokens.apply_ui(b_sanc, 11, "semibold", DesignTokens.PAPER_BG)
	b_sanc.pressed.connect(func(): _submit_un("sanctions"))
	r1.add_child(b_sanc)

	var b_npt := Button.new()
	b_npt.text = "Резолюция ДНЯО"
	DesignTokens.style_button(b_npt, "dossier", 10, 5)
	DesignTokens.apply_ui(b_npt, 11, "semibold", DesignTokens.PAPER_INK)
	b_npt.pressed.connect(func(): _submit_un("npt_condemn"))
	r1.add_child(b_npt)

	# Row 2: Peacekeeping / Ceasefire
	var r2 := HBoxContainer.new()
	r2.add_theme_constant_override("separation", 6)
	pvb.add_child(r2)
	_war_target_opt = OptionButton.new()
	_war_target_opt.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_war_target_opt.clip_text = true
	_style_paper_option(_war_target_opt)
	r2.add_child(_war_target_opt)

	var b_pk := Button.new()
	b_pk.text = "Миротворческая миссия"
	DesignTokens.style_button(b_pk, "dossier", 10, 5)
	DesignTokens.apply_ui(b_pk, 11, "semibold", DesignTokens.PAPER_INK)
	b_pk.pressed.connect(func(): _submit_un("peacekeeping"))
	r2.add_child(b_pk)

	# Row 3: UN Recovery Fund & Asset Unfreeze Resolution
	var r3 := HBoxContainer.new()
	r3.add_theme_constant_override("separation", 6)
	pvb.add_child(r3)

	var b_rec := Button.new()
	b_rec.text = "Транш Фонда восстановления ООН"
	b_rec.icon = IconLibrary.get_icon("fund")
	b_rec.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	DesignTokens.style_button(b_rec, "dossier", 10, 5)
	DesignTokens.apply_ui(b_rec, 11, "semibold", DesignTokens.PAPER_INK)
	b_rec.pressed.connect(func(): _submit_un("un_recovery_fund"))
	r3.add_child(b_rec)

	var b_unf := Button.new()
	b_unf.text = "Резолюция о разморозке активов"
	b_unf.icon = IconLibrary.get_icon("freeze")
	b_unf.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	DesignTokens.style_button(b_unf, "dossier", 10, 5)
	DesignTokens.apply_ui(b_unf, 11, "semibold", DesignTokens.PAPER_INK)
	b_unf.pressed.connect(func(): _submit_un("un_unfreeze_assets"))
	r3.add_child(b_unf)

	var rcap := Label.new()
	rcap.text = "ДЕЙСТВУЮЩИЕ РЕЗОЛЮЦИИ СБ ООН"
	DesignTokens.apply_display(rcap, 11, true, DesignTokens.PAPER_INK)
	_un_section.add_child(rcap)

	_res_box = VBoxContainer.new()
	_res_box.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_res_box.add_theme_constant_override("separation", 6)
	_un_section.add_child(_res_box)

	# SECTION 2: NATO & CSTO Military Charters
	_blocs_section = VBoxContainer.new()
	_blocs_section.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_blocs_section.add_theme_constant_override("separation", 9)
	_blocs_section.visible = false
	content_vbox.add_child(_blocs_section)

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


func _set_section(idx: int) -> void:
	_active_section = idx
	if _un_section != null:
		_un_section.visible = (idx == 0)
	if _blocs_section != null:
		_blocs_section.visible = (idx == 1)
	if _tab_un_btn != null and _tab_blocs_btn != null:
		if idx == 0:
			DesignTokens.style_button(_tab_un_btn, "dossier", 10, 5)
			_tab_un_btn.add_theme_stylebox_override("normal", DesignTokens.make_flat_edges(DesignTokens.PAPER_HOVER, DesignTokens.PAPER_SEAL_DARK, 1, 1, 1, 3, 0, 10, 5))
			_tab_un_btn.add_theme_color_override("font_color", DesignTokens.PAPER_INK)
			_tab_un_btn.add_theme_color_override("icon_normal_color", DesignTokens.PAPER_INK)
			DesignTokens.style_button(_tab_blocs_btn, "dossier", 10, 5)
		else:
			DesignTokens.style_button(_tab_un_btn, "dossier", 10, 5)
			DesignTokens.style_button(_tab_blocs_btn, "dossier", 10, 5)
			_tab_blocs_btn.add_theme_stylebox_override("normal", DesignTokens.make_flat_edges(DesignTokens.PAPER_HOVER, DesignTokens.PAPER_SEAL_DARK, 1, 1, 1, 3, 0, 10, 5))
			_tab_blocs_btn.add_theme_color_override("font_color", DesignTokens.PAPER_INK)
			_tab_blocs_btn.add_theme_color_override("icon_normal_color", DesignTokens.PAPER_INK)


func open_dialog() -> void:
	_reply_lbl.visible = false
	if GameBridge.sim != null and GameBridge.sim.call("is_initialized"):
		var ws: Dictionary = GameBridge.sim.call("get_world_summary")
		if doc_date_label != null:
			doc_date_label.text = str(ws.get("date", ""))
	open_dossier()
	refresh()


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

	if GameBridge.is_multiplayer and not GameBridge.is_host:
		GameBridge.submit_command({"action": "un_propose", "res_type": res_type, "target_cid": target_id, "secondary_cid": 0})
		_reply_lbl.text = "Запрос на резолюцию ООН отправлен на сервер..."
		_reply_lbl.visible = true
		AudioSynth.play_click()
		return

	var res: Dictionary = GameBridge.sim.call("cmd_un_propose_resolution", GameBridge.player_country_id, res_type, target_id, 0)
	_reply_lbl.text = str(res.get("message", ""))
	_reply_lbl.add_theme_color_override("font_color", Color("#2B5930") if bool(res.get("passed", false)) else DesignTokens.PAPER_SEAL_RED)
	_reply_lbl.visible = true
	if bool(res.get("passed", false)):
		AudioSynth.play_confirm()
	else:
		AudioSynth.play_diplo_reject()
	refresh()


func _run_charter_action(act: String) -> void:
	if GameBridge.sim == null:
		return
	if GameBridge.is_multiplayer and not GameBridge.is_host:
		GameBridge.submit_command({"action": "charter_action", "charter_action": act})
		AudioSynth.play_click()
		return
	var res: Dictionary = GameBridge.sim.call("cmd_alliance_charter_action", GameBridge.player_country_id, act)
	_reply_lbl.text = str(res.get("message", ""))
	_reply_lbl.add_theme_color_override("font_color", Color("#2B5930") if bool(res.get("ok", false)) else DesignTokens.PAPER_SEAL_RED)
	_reply_lbl.visible = true
	if bool(res.get("ok", false)):
		AudioSynth.play_confirm()
	else:
		AudioSynth.play_diplo_reject()
	refresh()


func refresh() -> void:
	if GameBridge.sim == null or not GameBridge.sim.call("is_initialized"):
		return
	var info: Dictionary = GameBridge.sim.call("get_un_and_charters_info", GameBridge.player_country_id)
	var parts: Array[String] = []
	parts.append("Индекс агрессии: %d/100" % int(info.get("aggression_infamy", 0)))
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
	_status_lbl.text = "Международный статус:  " + "  |  ".join(parts)

	# Populate targets dropdown (violators first, then remaining alive countries for Recovery Fund / Unfreeze)
	var prev_s := _sanc_target_ids[_sanc_target_opt.selected] if (_sanc_target_opt.selected >= 0 and _sanc_target_opt.selected < _sanc_target_ids.size()) else -1
	_sanc_target_opt.clear()
	_sanc_target_ids.clear()
	var seen_t: Dictionary = {}
	var tlist: Array = info.get("sanction_targets", [])
	for td in tlist:
		var tid := int(td.get("id", 0))
		if tid <= 0:
			continue
		seen_t[tid] = true
		_sanc_target_ids.append(tid)
		var stag := " [под санкциями]" if bool(td.get("sanctioned", false)) else ""
		_sanc_target_opt.add_item("%s (агрессия: %d)%s" % [str(td.get("name", "")), int(td.get("infamy", 0)), stag])
		if tid == prev_s:
			_sanc_target_opt.selected = _sanc_target_ids.size() - 1
	var all_c: Array = GameBridge.sim.call("get_all_countries_summary")
	for c in all_c:
		if not (c is Dictionary) or not bool(c.get("alive", true)):
			continue
		var tid := int(c.get("id", 0))
		if tid <= 0 or seen_t.has(tid):
			continue
		seen_t[tid] = true
		_sanc_target_ids.append(tid)
		_sanc_target_opt.add_item(str(c.get("name", "")))
		if tid == prev_s:
			_sanc_target_opt.selected = _sanc_target_ids.size() - 1
	if _sanc_target_ids.is_empty():
		_sanc_target_opt.add_item("Нет доступных стран")

	# Populate active wars dropdown for peacekeeping
	var prev_w := _war_target_ids[_war_target_opt.selected] if (_war_target_opt.selected >= 0 and _war_target_opt.selected < _war_target_ids.size()) else -1
	_war_target_opt.clear()
	_war_target_ids.clear()
	var wars: Array = GameBridge.sim.call("get_wars_analyzer_data")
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

	# Active UN resolutions list
	for ch in _res_box.get_children():
		_res_box.remove_child(ch)
		ch.queue_free()
	var res_list: Array = info.get("resolutions", [])
	if res_list.is_empty():
		var nl := Label.new()
		nl.text = "Активных резолюций Совета Безопасности ООН пока нет. Нарушение мира против нейтралов или применение ЯО без угрозы стране автоматически запускает санкции."
		nl.autowrap_mode = TextServer.AUTOWRAP_WORD
		DesignTokens.apply_ui(nl, 11, "regular", DesignTokens.PAPER_INK_MUTED)
		_res_box.add_child(nl)
	else:
		for rd in res_list:
			var rtype := str(rd.get("type", "sanctions"))
			var brd := DesignTokens.PAPER_SEAL_RED if rtype == "npt_condemn" else (DesignTokens.ACCENT_BLUE if rtype == "peacekeeping" else DesignTokens.PAPER_SEAL_DARK)
			var pc := PanelContainer.new()
			pc.add_theme_stylebox_override("panel", DesignTokens.make_flat_edges(DesignTokens.PAPER_INSET, brd, 3, 1, 1, 1, 0, 10, 7))
			var rvb := VBoxContainer.new()
			rvb.add_theme_constant_override("separation", 3)
			pc.add_child(rvb)
			var l1 := Label.new()
			l1.text = "%s  |  %s  |  За: %d / Против: %d / Воздерж.: %d  |  Осталось: %d дн." % [
				str(rd.get("title", "")), str(rd.get("date", "")),
				int(rd.get("votes_for", 0)), int(rd.get("votes_against", 0)), int(rd.get("votes_abstain", 0)),
				int(rd.get("days_remaining", 0))
			]
			l1.autowrap_mode = TextServer.AUTOWRAP_WORD
			DesignTokens.apply_mono(l1, 11, true, brd)
			rvb.add_child(l1)
			var l2 := Label.new()
			l2.text = str(rd.get("desc", ""))
			l2.autowrap_mode = TextServer.AUTOWRAP_WORD
			DesignTokens.apply_ui(l2, 11, "regular", DesignTokens.PAPER_INK)
			rvb.add_child(l2)
			_res_box.add_child(pc)

	# Blocs Charter Cards (NATO / CSTO / Custom)
	for ch in _blocs_box.get_children():
		_blocs_box.remove_child(ch)
		ch.queue_free()
	var blocs: Array = info.get("blocs", [])
	for bd in blocs:
		var ct := str(bd.get("charter_type", "custom"))
		var is_mem := bool(bd.get("is_member", false))
		var b_col := DesignTokens.ACCENT_BLUE if ct == "nato" else (Color("#2E5D33") if ct == "csto" else DesignTokens.PAPER_SEAL_DARK)
		var card := PanelContainer.new()
		card.add_theme_stylebox_override("panel", DesignTokens.make_flat_edges(DesignTokens.PAPER_INSET, b_col, 4, 1, 1, 1, 0, 12, 9))
		var cvb := VBoxContainer.new()
		cvb.add_theme_constant_override("separation", 5)
		card.add_child(cvb)

		var hdr_l := Label.new()
		hdr_l.text = "%s (%d участников)  |  Лидер: %s%s" % [
			str(bd.get("name", "")), int(bd.get("member_count", 0)),
			str(bd.get("leader_name", "")), "  [ВАШ БЛОК]" if is_mem else ""
		]
		hdr_l.autowrap_mode = TextServer.AUTOWRAP_WORD
		DesignTokens.apply_display(hdr_l, 12, true, b_col)
		cvb.add_child(hdr_l)

		var law_txt := ""
		if ct == "nato":
			law_txt = "Статья 5 (Коллективная оборона): срабатывает ТОЛЬКО при нападении на официального члена НАТО. Нападение на страну вне НАТО НЕ вызывает войну с блоком — вместо этого НАТО вводит экономические санкции и отправляет ленд-лиз техникой. Вступление во время войны запрещено."
		elif ct == "csto":
			law_txt = "Статья 4 (Коллективная защита): при нападении на любого участника ОДКБ остальные союзники вступают в оборонительную войну. Объединённое командование: автоматическое право прохода войск между всеми участниками и совместные учения (+6% к боевому опыту дивизий)."
		else:
			law_txt = "Военно-политический союз: коллективная оборона при нападении на участника, право прохода войск, совместные исследования (+15% к скорости науки). Вступление во время активной войны запрещено."
		var ll := Label.new()
		ll.text = law_txt
		ll.autowrap_mode = TextServer.AUTOWRAP_WORD
		DesignTokens.apply_ui(ll, 11, "regular", DesignTokens.PAPER_INK)
		cvb.add_child(ll)

		var mnames: Array[String] = []
		for mn in bd.get("member_names", []):
			mnames.append(str(mn))
		var ml := Label.new()
		ml.text = "Участники: " + ", ".join(mnames)
		ml.autowrap_mode = TextServer.AUTOWRAP_WORD
		DesignTokens.apply_ui(ml, 10, "medium", DesignTokens.PAPER_INK_MUTED)
		cvb.add_child(ml)

		if is_mem:
			var abox := HBoxContainer.new()
			abox.add_theme_constant_override("separation", 8)
			cvb.add_child(abox)

			var c_cd := int(bd.get("council_cooldown_days", 0))
			var b_cn := Button.new()
			b_cn.text = ("Созвать совет альянса (30 власти)" if c_cd <= 0 else "Совет альянса (через %d дн.)" % c_cd)
			b_cn.disabled = (c_cd > 0)
			DesignTokens.style_button(b_cn, "dossier", 10, 5)
			DesignTokens.apply_ui(b_cn, 11, "semibold", DesignTokens.PAPER_INK)
			b_cn.pressed.connect(func(): _run_charter_action("summon_council"))
			abox.add_child(b_cn)

			var e_cd := int(bd.get("exercises_cooldown_days", 0))
			var b_ex := Button.new()
			b_ex.text = ("Совместные учения (250 казны, +6%% опыт)" if e_cd <= 0 else "Учения блока (через %d дн.)" % e_cd)
			b_ex.disabled = (e_cd > 0)
			DesignTokens.style_button(b_ex, "dossier_stamp", 10, 5)
			DesignTokens.apply_ui(b_ex, 11, "semibold", DesignTokens.PAPER_BG)
			b_ex.pressed.connect(func(): _run_charter_action("joint_exercises"))
			abox.add_child(b_ex)

		_blocs_box.add_child(card)
