class_name PeaceTreatyDialog
extends PanelContainer
## War Outcome & Peace Treaty Conference Dialog («Итоги войны и Мирный договор»).
## Opens automatically upon enemy capitulation (100% / capital + >=85% territory) or manually
## via «Подписать мир / Завершить войну» from War Analyzer or Country Diplomacy.

signal treaty_signed(target_id: int, treaty_type: String)

var _winner_id: int = 0
var _loser_id: int = 0
var _selected_treaty: String = "keep_occupied"
var _preview: Dictionary = {}

var _title_lbl: Label
var _sub_lbl: Label
var _w_flag: TextureRect
var _l_flag: TextureRect
var _w_name: Label
var _l_name: Label
var _stats_lbl: Label
var _cities_lbl: Label
var _option_btns: Dictionary = {}
var _option_descs: Dictionary = {}
var _status_lbl: Label
var _btn_confirm: Button


func _ready() -> void:
	visible = false
	custom_minimum_size = Vector2(740, 620)
	set_anchors_and_offsets_preset(Control.PRESET_CENTER)
	offset_left = -370
	offset_right = 370
	offset_top = -310
	offset_bottom = 310
	add_theme_stylebox_override("panel", _sb(Color(0.050, 0.068, 0.105, 0.98), Color(0.26, 0.42, 0.62, 1.0), 14, 18.0, 14.0))
	_build_ui()


func _sb(bg: Color, border: Color, rad: int = 10, px: float = 12.0, py: float = 8.0) -> StyleBoxFlat:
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
	btn.add_theme_stylebox_override("normal", _sb(bg, border, 10, 12.0, 9.0))
	btn.add_theme_stylebox_override("hover", _sb(hov, border.lightened(0.22), 10, 12.0, 9.0))
	btn.add_theme_stylebox_override("pressed", _sb(bg.darkened(0.18), border, 10, 12.0, 9.0))


func _build_ui() -> void:
	var root := VBoxContainer.new()
	root.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	root.size_flags_vertical = Control.SIZE_EXPAND_FILL
	root.add_theme_constant_override("separation", 10)
	add_child(root)

	# Header
	var hdr := HBoxContainer.new()
	hdr.add_theme_constant_override("separation", 10)
	root.add_child(hdr)

	var ic := TextureRect.new()
	ic.texture = IconLibrary.get_icon("peace")
	ic.custom_minimum_size = Vector2(24, 24)
	ic.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
	ic.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
	hdr.add_child(ic)

	var hvb := VBoxContainer.new()
	hvb.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	hvb.add_theme_constant_override("separation", 2)
	hdr.add_child(hvb)

	_title_lbl = Label.new()
	_title_lbl.text = "ИТОГИ ВОЙНЫ И МИРНЫЙ ДОГОВОР"
	_title_lbl.add_theme_font_override("font", IconLibrary.get_mono_font(true))
	_title_lbl.add_theme_font_size_override("font_size", 16)
	_title_lbl.add_theme_color_override("font_color", Color(0.96, 0.98, 1.0))
	hvb.add_child(_title_lbl)

	_sub_lbl = Label.new()
	_sub_lbl.add_theme_font_size_override("font_size", 12)
	_sub_lbl.add_theme_color_override("font_color", Color(0.62, 0.78, 0.96))
	hvb.add_child(_sub_lbl)

	var close_b := Button.new()
	close_b.icon = IconLibrary.get_icon("close")
	close_b.tooltip_text = "Отложить подписание"
	close_b.pressed.connect(func():
		visible = false
		AudioSynth.play_click()
	)
	hdr.add_child(close_b)

	# Belligerents Banner
	var banner := PanelContainer.new()
	banner.add_theme_stylebox_override("panel", _sb(Color(0.072, 0.098, 0.148, 0.95), Color(0.18, 0.26, 0.40, 1.0), 10, 12.0, 9.0))
	root.add_child(banner)

	var bvb := VBoxContainer.new()
	bvb.add_theme_constant_override("separation", 6)
	banner.add_child(bvb)

	var brow := HBoxContainer.new()
	brow.add_theme_constant_override("separation", 12)
	brow.alignment = BoxContainer.ALIGNMENT_CENTER
	bvb.add_child(brow)

	_w_flag = TextureRect.new()
	_w_flag.custom_minimum_size = Vector2(54, 34)
	_w_flag.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
	_w_flag.texture_filter = CanvasItem.TEXTURE_FILTER_NEAREST
	brow.add_child(_w_flag)

	_w_name = Label.new()
	_w_name.add_theme_font_override("font", IconLibrary.get_mono_font(true))
	_w_name.add_theme_font_size_override("font_size", 14)
	_w_name.add_theme_color_override("font_color", Color(0.42, 0.92, 0.62))
	brow.add_child(_w_name)

	var vs_lbl := Label.new()
	vs_lbl.text = "—"
	vs_lbl.add_theme_font_size_override("font_size", 14)
	vs_lbl.add_theme_color_override("font_color", Color(0.58, 0.66, 0.78))
	brow.add_child(vs_lbl)

	_l_name = Label.new()
	_l_name.add_theme_font_override("font", IconLibrary.get_mono_font(true))
	_l_name.add_theme_font_size_override("font_size", 14)
	_l_name.add_theme_color_override("font_color", Color(0.96, 0.56, 0.52))
	brow.add_child(_l_name)

	_l_flag = TextureRect.new()
	_l_flag.custom_minimum_size = Vector2(54, 34)
	_l_flag.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
	_l_flag.texture_filter = CanvasItem.TEXTURE_FILTER_NEAREST
	brow.add_child(_l_flag)

	_stats_lbl = Label.new()
	_stats_lbl.horizontal_alignment = HORIZONTAL_ALIGNMENT_CENTER
	_stats_lbl.add_theme_font_override("font", IconLibrary.get_mono_font(false))
	_stats_lbl.add_theme_font_size_override("font_size", 11)
	_stats_lbl.add_theme_color_override("font_color", Color(0.80, 0.86, 0.94))
	bvb.add_child(_stats_lbl)

	_cities_lbl = Label.new()
	_cities_lbl.horizontal_alignment = HORIZONTAL_ALIGNMENT_CENTER
	_cities_lbl.autowrap_mode = TextServer.AUTOWRAP_WORD
	_cities_lbl.add_theme_font_size_override("font_size", 11)
	_cities_lbl.add_theme_color_override("font_color", Color(0.96, 0.80, 0.42))
	bvb.add_child(_cities_lbl)

	# 5 Peace Treaty Options
	var scroll := ScrollContainer.new()
	scroll.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	scroll.size_flags_vertical = Control.SIZE_EXPAND_FILL
	scroll.horizontal_scroll_mode = ScrollContainer.SCROLL_MODE_DISABLED
	root.add_child(scroll)

	var opt_box := VBoxContainer.new()
	opt_box.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	opt_box.add_theme_constant_override("separation", 7)
	scroll.add_child(opt_box)

	var defs := [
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
		btn.custom_minimum_size = Vector2(0, 58)
		btn.icon = IconLibrary.get_icon(str(d[3]))
		btn.text = "%s\n%s" % [str(d[1]), str(d[2])]
		btn.add_theme_font_size_override("font_size", 12)
		btn.pressed.connect(func():
			_selected_treaty = key
			_update_option_styles()
			AudioSynth.play_click()
		)
		opt_box.add_child(btn)
		_option_btns[key] = btn
		_option_descs[key] = str(d[1])

	# Status + Footer Buttons
	_status_lbl = Label.new()
	_status_lbl.autowrap_mode = TextServer.AUTOWRAP_WORD
	_status_lbl.add_theme_font_size_override("font_size", 11)
	_status_lbl.add_theme_color_override("font_color", Color(0.76, 0.86, 0.96))
	root.add_child(_status_lbl)

	var ftr := HBoxContainer.new()
	ftr.add_theme_constant_override("separation", 10)
	root.add_child(ftr)

	var cancel_b := Button.new()
	cancel_b.text = "Отмена"
	cancel_b.icon = IconLibrary.get_icon("back")
	cancel_b.custom_minimum_size = Vector2(130, 42)
	cancel_b.pressed.connect(func():
		visible = false
		AudioSynth.play_click()
	)
	ftr.add_child(cancel_b)

	_btn_confirm = Button.new()
	_btn_confirm.text = "Подтвердить мир"
	_btn_confirm.icon = IconLibrary.get_icon("peace")
	_btn_confirm.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_btn_confirm.custom_minimum_size = Vector2(0, 42)
	_btn_confirm.add_theme_font_size_override("font_size", 14)
	_style_btn(_btn_confirm, Color(0.08, 0.36, 0.22, 0.98), Color(0.11, 0.46, 0.29, 1.0), Color(0.28, 0.84, 0.54, 1.0))
	_btn_confirm.pressed.connect(_on_confirm_pressed)
	ftr.add_child(_btn_confirm)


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
	_selected_treaty = "keep_occupied" if can_impose else "white_peace"

	_w_name.text = str(_preview.get("winner_name", ""))
	_l_name.text = str(_preview.get("loser_name", ""))
	_w_flag.texture = FlagGenerator.get_flag_texture(
		str(_preview.get("winner_flag_layout", "h_tri")), str(_preview.get("winner_flag_c1", "#FFFFFF")),
		str(_preview.get("winner_flag_c2", "#0039A6")), str(_preview.get("winner_flag_c3", "#D52B1E")),
		str(_preview.get("winner_flag_emblem", "none")), 54, 34, str(_preview.get("winner_iso", ""))
	)
	_l_flag.texture = FlagGenerator.get_flag_texture(
		str(_preview.get("loser_flag_layout", "h_tri")), str(_preview.get("loser_flag_c1", "#FFFFFF")),
		str(_preview.get("loser_flag_c2", "#0039A6")), str(_preview.get("loser_flag_c3", "#D52B1E")),
		str(_preview.get("loser_flag_emblem", "none")), 54, 34, str(_preview.get("loser_iso", ""))
	)

	if forced:
		_sub_lbl.text = "%s капитулировала — продиктуйте условия мира" % str(_preview.get("loser_name", ""))
	else:
		_sub_lbl.text = "Мирные переговоры: %s (капитуляция врага: %d%%)" % [str(_preview.get("war_name", "")), int(_preview.get("loser_cap_pct", 0))]

	_stats_lbl.text = "Длительность: %d дн.  |  Потери сторон: %s / %s  |  Занято территории: %.1f%%  |  Капитуляция врага: %d%%" % [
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

	# Dynamic description for reparations option
	var rep_m := int(_preview.get("reparations_money", 150))
	var rep_u := int(_preview.get("reparations_units", 0))
	var rep_t: Array = _preview.get("reparations_techs", [])
	var gov_ru := str(_preview.get("winner_gov_ru", "Авторитаризм"))
	var reg_btn: Button = _option_btns["regime_reparations"]
	reg_btn.text = "Смена власти и репарации\nУстановить «%s», +%d казны, +%d див. техники, +%d техн.; вернуть границы." % [gov_ru, rep_m, rep_u, rep_t.size()]

	# Disable imposition options if war advantage < 70% and not capitulated
	for k: String in _option_btns.keys():
		var b: Button = _option_btns[k]
		if k == "white_peace":
			b.disabled = false
		else:
			b.disabled = not can_impose
			b.tooltip_text = "" if can_impose else "Требуется капитуляция врага или перевес от 70%"

	var can_sign := bool(_preview.get("can_sign_peace", false))
	_btn_confirm.disabled = not can_sign
	if forced:
		_status_lbl.text = "Враг полностью разгромлен и примет любые выбранные вами условия."
		_status_lbl.add_theme_color_override("font_color", Color(0.42, 0.92, 0.62))
	elif can_impose:
		_status_lbl.text = "Перевес >= 70%: вы можете продиктовать любой итог войны."
		_status_lbl.add_theme_color_override("font_color", Color(0.42, 0.92, 0.62))
	elif can_sign:
		_status_lbl.text = "Противник готов к Белому миру. Для аннексии или смены режима добейтесь перевеса >= 70%."
		_status_lbl.add_theme_color_override("font_color", Color(0.96, 0.80, 0.36))
	else:
		_status_lbl.text = "Противник ещё не сломлен (требуется перевес >= 70% или согласие сторон)."
		_status_lbl.add_theme_color_override("font_color", Color(0.96, 0.52, 0.48))

	_update_option_styles()
	visible = true


func _update_option_styles() -> void:
	for k: String in _option_btns.keys():
		var b: Button = _option_btns[k]
		if k == _selected_treaty and not b.disabled:
			_style_btn(b, Color(0.08, 0.24, 0.18, 0.98), Color(0.11, 0.30, 0.23, 1.0), Color(0.30, 0.86, 0.56, 1.0))
		else:
			_style_btn(b, Color(0.075, 0.102, 0.152, 0.94), Color(0.105, 0.145, 0.215, 1.0), Color(0.19, 0.27, 0.39, 1.0))


func _on_confirm_pressed() -> void:
	if GameBridge.sim == null or _loser_id <= 0:
		return
	GameBridge.submit_command({
		"action": "sign_peace_treaty",
		"country_id": _winner_id,
		"target_id": _loser_id,
		"treaty_type": _selected_treaty,
	})
	AudioSynth.play_alliance()
	visible = false
	treaty_signed.emit(_loser_id, _selected_treaty)
