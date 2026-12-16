class_name UNCharterDialog
extends PanelContainer
## United Nations Security Council, NPT, and NATO / CSTO Charter Dialog:
## - Displays player's international status (infamy, UN sanctions, NPT isolation, NATO sanctions, CSTO exercises)
## - Lists active UN resolutions & lets player propose Sanctions, Peacekeeping Ceasefire, or NPT resolutions
## - Displays live NATO (Article 5) and CSTO (Article 4 + Joint Command) charters with interactive actions.

var _status_lbl: Label
var _reply_lbl: Label
var _res_box: VBoxContainer
var _blocs_box: VBoxContainer
var _sanc_target_opt: OptionButton
var _sanc_target_ids: Array[int] = []
var _war_target_opt: OptionButton
var _war_target_ids: Array[int] = []


func _ready() -> void:
	visible = false
	custom_minimum_size = Vector2(860, 610)
	anchor_left = 0.5
	anchor_right = 0.5
	anchor_top = 0.5
	anchor_bottom = 0.5
	offset_left = -440
	offset_right = 440
	offset_top = -315
	offset_bottom = 315
	mouse_filter = Control.MOUSE_FILTER_STOP
	add_theme_stylebox_override("panel", _make_style(Color(0.050, 0.072, 0.114, 0.97), Color(0.26, 0.54, 0.88, 0.96), 12, 14.0, 12.0))
	_build_ui()
	GameBridge.state_updated.connect(func():
		if visible:
			refresh()
	)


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


func _style_btn(b: Button, bg: Color, hov: Color, brd: Color) -> void:
	b.add_theme_stylebox_override("normal", _make_style(bg, brd, 7, 10.0, 5.0))
	b.add_theme_stylebox_override("hover", _make_style(hov, brd.lightened(0.2), 7, 10.0, 5.0))
	b.add_theme_stylebox_override("pressed", _make_style(bg.darkened(0.15), brd, 7, 10.0, 5.0))


func _build_ui() -> void:
	var root := VBoxContainer.new()
	root.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	root.size_flags_vertical = Control.SIZE_EXPAND_FILL
	root.add_theme_constant_override("separation", 9)
	add_child(root)

	# Header
	var hdr := HBoxContainer.new()
	hdr.add_theme_constant_override("separation", 8)
	root.add_child(hdr)

	var ic := TextureRect.new()
	ic.texture = IconLibrary.get_icon("un")
	ic.custom_minimum_size = Vector2(22, 22)
	ic.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
	ic.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
	hdr.add_child(ic)

	var title := Label.new()
	title.text = "ООН И УСТАВЫ ВОЕННЫХ БЛОКОВ (НАТО / ОДКБ)"
	title.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	title.add_theme_font_override("font", IconLibrary.get_mono_font(true))
	title.add_theme_font_size_override("font_size", 14)
	title.add_theme_color_override("font_color", Color(0.54, 0.82, 1.0))
	hdr.add_child(title)

	var close_b := Button.new()
	close_b.icon = IconLibrary.get_icon("close")
	close_b.custom_minimum_size = Vector2(28, 28)
	close_b.pressed.connect(func():
		visible = false
		AudioSynth.play_click()
	)
	hdr.add_child(close_b)

	# Player International Status bar
	var st_card := PanelContainer.new()
	st_card.add_theme_stylebox_override("panel", _make_style(Color(0.068, 0.096, 0.148, 0.94), Color(0.22, 0.34, 0.50, 0.92), 8, 10.0, 7.0))
	root.add_child(st_card)
	_status_lbl = Label.new()
	_status_lbl.autowrap_mode = TextServer.AUTOWRAP_WORD
	_status_lbl.add_theme_font_override("font", IconLibrary.get_mono_font(false))
	_status_lbl.add_theme_font_size_override("font_size", 11)
	_status_lbl.add_theme_color_override("font_color", Color(0.88, 0.94, 1.0))
	st_card.add_child(_status_lbl)

	_reply_lbl = Label.new()
	_reply_lbl.visible = false
	_reply_lbl.autowrap_mode = TextServer.AUTOWRAP_WORD
	_reply_lbl.add_theme_font_size_override("font_size", 11)
	_reply_lbl.add_theme_color_override("font_color", Color(0.98, 0.88, 0.42))
	root.add_child(_reply_lbl)

	# Tabs: Security Council & Resolutions | NATO / CSTO Charters
	var tabs := TabContainer.new()
	tabs.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	tabs.size_flags_vertical = Control.SIZE_EXPAND_FILL
	root.add_child(tabs)

	# TAB 1: UN Security Council & Resolutions
	var t_un := VBoxContainer.new()
	t_un.name = "Совет Безопасности ООН"
	t_un.add_theme_constant_override("separation", 8)
	tabs.add_child(t_un)

	var prop_card := PanelContainer.new()
	prop_card.add_theme_stylebox_override("panel", _make_style(Color(0.064, 0.088, 0.134, 0.94), Color(0.20, 0.32, 0.48, 0.90), 8, 10.0, 8.0))
	t_un.add_child(prop_card)
	var pvb := VBoxContainer.new()
	pvb.add_theme_constant_override("separation", 7)
	prop_card.add_child(pvb)

	var ph := Label.new()
	ph.text = "ВНЕСТИ РЕЗОЛЮЦИЮ В СОВЕТ БЕЗОПАСНОСТИ ООН (40 ПОЛИТ. ВЛАСТИ)"
	ph.add_theme_font_override("font", IconLibrary.get_mono_font(true))
	ph.add_theme_font_size_override("font_size", 10)
	ph.add_theme_color_override("font_color", Color(0.96, 0.82, 0.36))
	pvb.add_child(ph)

	# Row 1: Sanctions & NPT
	var r1 := HBoxContainer.new()
	r1.add_theme_constant_override("separation", 6)
	pvb.add_child(r1)
	_sanc_target_opt = OptionButton.new()
	_sanc_target_opt.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	r1.add_child(_sanc_target_opt)

	var b_sanc := Button.new()
	b_sanc.text = "Санкции за агрессию"
	b_sanc.add_theme_font_size_override("font_size", 11)
	_style_btn(b_sanc, Color(0.40, 0.16, 0.12, 0.96), Color(0.54, 0.22, 0.16, 1.0), Color(0.92, 0.44, 0.30, 1.0))
	b_sanc.pressed.connect(func(): _submit_un("sanctions"))
	r1.add_child(b_sanc)

	var b_npt := Button.new()
	b_npt.text = "Резолюция ДНЯО"
	b_npt.add_theme_font_size_override("font_size", 11)
	_style_btn(b_npt, Color(0.36, 0.12, 0.26, 0.96), Color(0.48, 0.16, 0.34, 1.0), Color(0.88, 0.34, 0.62, 1.0))
	b_npt.pressed.connect(func(): _submit_un("npt_condemn"))
	r1.add_child(b_npt)

	# Row 2: Peacekeeping / Ceasefire
	var r2 := HBoxContainer.new()
	r2.add_theme_constant_override("separation", 6)
	pvb.add_child(r2)
	_war_target_opt = OptionButton.new()
	_war_target_opt.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	r2.add_child(_war_target_opt)

	var b_pk := Button.new()
	b_pk.text = "Миротворческая миссия (перемирие)"
	b_pk.add_theme_font_size_override("font_size", 11)
	_style_btn(b_pk, Color(0.10, 0.28, 0.42, 0.96), Color(0.14, 0.38, 0.56, 1.0), Color(0.34, 0.72, 0.98, 1.0))
	b_pk.pressed.connect(func(): _submit_un("peacekeeping"))
	r2.add_child(b_pk)

	var rcap := Label.new()
	rcap.text = "ДЕЙСТВУЮЩИЕ РЕЗОЛЮЦИИ СБ ООН"
	rcap.add_theme_font_override("font", IconLibrary.get_mono_font(true))
	rcap.add_theme_font_size_override("font_size", 10)
	rcap.add_theme_color_override("font_color", Color(0.56, 0.78, 1.0))
	t_un.add_child(rcap)

	var rsc := ScrollContainer.new()
	rsc.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	rsc.size_flags_vertical = Control.SIZE_EXPAND_FILL
	rsc.horizontal_scroll_mode = ScrollContainer.SCROLL_MODE_DISABLED
	t_un.add_child(rsc)
	_res_box = VBoxContainer.new()
	_res_box.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_res_box.add_theme_constant_override("separation", 6)
	rsc.add_child(_res_box)

	# TAB 2: NATO & CSTO Military Charters
	var t_blocs := ScrollContainer.new()
	t_blocs.name = "Уставы НАТО и ОДКБ"
	t_blocs.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	t_blocs.size_flags_vertical = Control.SIZE_EXPAND_FILL
	t_blocs.horizontal_scroll_mode = ScrollContainer.SCROLL_MODE_DISABLED
	tabs.add_child(t_blocs)

	_blocs_box = VBoxContainer.new()
	_blocs_box.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_blocs_box.add_theme_constant_override("separation", 10)
	t_blocs.add_child(_blocs_box)


func open_dialog() -> void:
	_reply_lbl.visible = false
	visible = true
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
	_reply_lbl.add_theme_color_override("font_color", Color(0.38, 0.92, 0.58) if bool(res.get("passed", false)) else Color(0.98, 0.56, 0.44))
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
	_reply_lbl.add_theme_color_override("font_color", Color(0.38, 0.92, 0.58) if bool(res.get("ok", false)) else Color(0.98, 0.62, 0.36))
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
	_status_lbl.text = "Ваш международный статус:  " + "  |  ".join(parts)

	# Populate sanction targets dropdown (preserve selection)
	var prev_s := _sanc_target_ids[_sanc_target_opt.selected] if (_sanc_target_opt.selected >= 0 and _sanc_target_opt.selected < _sanc_target_ids.size()) else -1
	_sanc_target_opt.clear()
	_sanc_target_ids.clear()
	var tlist: Array = info.get("sanction_targets", [])
	if tlist.is_empty():
		_sanc_target_opt.add_item("Нет стран-нарушителей для санкций")
	else:
		for idx_t in range(tlist.size()):
			var td: Dictionary = tlist[idx_t]
			var tid := int(td.get("id", 0))
			_sanc_target_ids.append(tid)
			var stag := " [под санкциями]" if bool(td.get("sanctioned", false)) else ""
			_sanc_target_opt.add_item("%s (агрессия: %d)%s" % [str(td.get("name", "")), int(td.get("infamy", 0)), stag])
			if tid == prev_s:
				_sanc_target_opt.selected = idx_t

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
		nl.add_theme_font_size_override("font_size", 11)
		nl.add_theme_color_override("font_color", Color(0.60, 0.72, 0.84))
		_res_box.add_child(nl)
	else:
		for rd in res_list:
			var rtype := str(rd.get("type", "sanctions"))
			var brd := Color(0.92, 0.34, 0.30, 0.85) if rtype == "npt_condemn" else (Color(0.32, 0.78, 0.98, 0.85) if rtype == "peacekeeping" else Color(0.94, 0.66, 0.24, 0.85))
			var pc := PanelContainer.new()
			pc.add_theme_stylebox_override("panel", _make_style(Color(0.068, 0.094, 0.142, 0.94), brd, 7, 9.0, 6.0))
			var rvb := VBoxContainer.new()
			rvb.add_theme_constant_override("separation", 3)
			pc.add_child(rvb)
			var l1 := Label.new()
			l1.text = "%s  |  %s  |  За: %d / Против: %d / Воздерж.: %d  |  Осталось: %d дн." % [
				str(rd.get("title", "")), str(rd.get("date", "")),
				int(rd.get("votes_for", 0)), int(rd.get("votes_against", 0)), int(rd.get("votes_abstain", 0)),
				int(rd.get("days_remaining", 0))
			]
			l1.add_theme_font_override("font", IconLibrary.get_mono_font(true))
			l1.add_theme_font_size_override("font_size", 11)
			l1.add_theme_color_override("font_color", brd.lightened(0.35))
			rvb.add_child(l1)
			var l2 := Label.new()
			l2.text = str(rd.get("desc", ""))
			l2.autowrap_mode = TextServer.AUTOWRAP_WORD
			l2.add_theme_font_size_override("font_size", 11)
			l2.add_theme_color_override("font_color", Color(0.84, 0.90, 0.96))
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
		var b_col := Color(0.28, 0.56, 0.94, 0.92) if ct == "nato" else (Color(0.26, 0.78, 0.48, 0.92) if ct == "csto" else Color(0.76, 0.60, 0.28, 0.92))
		var card := PanelContainer.new()
		card.add_theme_stylebox_override("panel", _make_style(Color(0.062, 0.086, 0.132, 0.95), b_col, 9, 12.0, 9.0))
		var cvb := VBoxContainer.new()
		cvb.add_theme_constant_override("separation", 5)
		card.add_child(cvb)

		var hdr_l := Label.new()
		hdr_l.text = "%s (%d участников)  |  Лидер: %s%s" % [
			str(bd.get("name", "")), int(bd.get("member_count", 0)),
			str(bd.get("leader_name", "")), "  [Ваш блок]" if is_mem else ""
		]
		hdr_l.add_theme_font_override("font", IconLibrary.get_mono_font(true))
		hdr_l.add_theme_font_size_override("font_size", 12)
		hdr_l.add_theme_color_override("font_color", b_col.lightened(0.32))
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
		ll.add_theme_font_size_override("font_size", 11)
		ll.add_theme_color_override("font_color", Color(0.84, 0.90, 0.96))
		cvb.add_child(ll)

		var mnames: Array[String] = []
		for mn in bd.get("member_names", []):
			mnames.append(str(mn))
		var ml := Label.new()
		ml.text = "Участники: " + ", ".join(mnames)
		ml.autowrap_mode = TextServer.AUTOWRAP_WORD
		ml.add_theme_font_size_override("font_size", 10)
		ml.add_theme_color_override("font_color", Color(0.60, 0.74, 0.88))
		cvb.add_child(ml)

		if is_mem:
			var abox := HBoxContainer.new()
			abox.add_theme_constant_override("separation", 8)
			cvb.add_child(abox)

			var c_cd := int(bd.get("council_cooldown_days", 0))
			var b_cn := Button.new()
			b_cn.text = ("Созвать совет альянса (30 власти)" if c_cd <= 0 else "Совет альянса (через %d дн.)" % c_cd)
			b_cn.disabled = (c_cd > 0)
			b_cn.add_theme_font_size_override("font_size", 11)
			_style_btn(b_cn, Color(0.10, 0.24, 0.40, 0.96), Color(0.14, 0.34, 0.56, 1.0), Color(0.32, 0.62, 0.94, 1.0))
			b_cn.pressed.connect(func(): _run_charter_action("summon_council"))
			abox.add_child(b_cn)

			var e_cd := int(bd.get("exercises_cooldown_days", 0))
			var b_ex := Button.new()
			b_ex.text = ("Совместные учения (250 казны, +6%% опыт)" if e_cd <= 0 else "Учения блока (через %d дн.)" % e_cd)
			b_ex.disabled = (e_cd > 0)
			b_ex.add_theme_font_size_override("font_size", 11)
			_style_btn(b_ex, Color(0.10, 0.34, 0.22, 0.96), Color(0.14, 0.46, 0.30, 1.0), Color(0.26, 0.78, 0.48, 1.0))
			b_ex.pressed.connect(func(): _run_charter_action("joint_exercises"))
			abox.add_child(b_ex)

		_blocs_box.add_child(card)
