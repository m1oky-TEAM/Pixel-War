class_name CountryActionDialog
extends PanelContainer
## Clean Diplomacy & War Declaration Window triggered on left-clicking any foreign country on the map
## (or from the Diplomacy country directory). Supports two-click war declaration with War Goal selection,
## peace treaties, alliances, country unification, colonization, and nuclear strikes.

signal action_completed()
signal peace_conference_requested(target_cid: int)
signal territory_deal_requested(target_cid: int)
signal trade_market_requested(target_cid: int)

var map_ctrl: WorldMapController = null
var passport_dlg: CountryPassportDialog = null

var _target_cid: int = 0
var _confirm_war_mode: bool = false
var _selected_war_goal: String = "conquest"

var _flag_rect: TextureRect
var _emblem_rect: TextureRect
var _name_lbl: Label
var _relation_badge: Label
var _relation_panel: PanelContainer
var _rel_score_lbl: Label
var _leader_val: Label
var _gov_val: Label
var _pop_val: Label
var _army_val: Label
var _allies_lbl: Label
var _wars_lbl: Label

var _reply_panel: PanelContainer
var _reply_header_lbl: Label
var _reply_body_lbl: Label

var _actions_box: VBoxContainer
var _btn_improve: Button
var _btn_war: Button
var _btn_peace: Button
var _btn_territory_deal: Button
var _btn_trade: Button
var _btn_alliance: Button
var _btn_mil_access: Button
var _btn_unify: Button
var _btn_colony: Button
var _btn_nuke: Button
var _btn_passport: Button

var _war_confirm_box: VBoxContainer
var _war_warn_lbl: Label
var _goal_btns: Dictionary = {}


func _ready() -> void:
	visible = false
	custom_minimum_size = Vector2(440, 520)
	set_anchors_and_offsets_preset(Control.PRESET_TOP_RIGHT)
	offset_left = -456
	offset_right = -16
	offset_top = 64
	offset_bottom = 684
	add_theme_stylebox_override("panel", _make_style(Color(0.052, 0.072, 0.110, 0.96), Color(0.22, 0.31, 0.46, 1.0), 14, 16.0, 14.0))
	_build_ui()


func _make_style(bg: Color, border: Color, radius: int = 10, px: float = 12.0, py: float = 8.0) -> StyleBoxFlat:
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


func _style_btn(btn: Button, bg: Color, hover_bg: Color, border: Color) -> void:
	btn.add_theme_stylebox_override("normal", _make_style(bg, border, 10, 12.0, 9.0))
	btn.add_theme_stylebox_override("hover", _make_style(hover_bg, border.lightened(0.22), 10, 12.0, 9.0))
	btn.add_theme_stylebox_override("pressed", _make_style(bg.darkened(0.18), border, 10, 12.0, 9.0))


func _make_info_cell(parent: Control, title_txt: String, icon_name: String) -> Label:
	var pc := PanelContainer.new()
	pc.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	pc.add_theme_stylebox_override("panel", _make_style(Color(0.072, 0.098, 0.145, 0.94), Color(0.17, 0.24, 0.35, 1.0), 8, 9.0, 6.0))
	parent.add_child(pc)
	var vb := VBoxContainer.new()
	vb.add_theme_constant_override("separation", 2)
	pc.add_child(vb)
	var top := HBoxContainer.new()
	top.add_theme_constant_override("separation", 5)
	vb.add_child(top)
	var ic := TextureRect.new()
	ic.texture = IconLibrary.get_icon(icon_name)
	ic.custom_minimum_size = Vector2(13, 13)
	ic.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
	ic.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
	top.add_child(ic)
	var tl := Label.new()
	tl.text = title_txt
	tl.add_theme_font_size_override("font_size", 10)
	tl.add_theme_color_override("font_color", Color(0.56, 0.66, 0.80))
	top.add_child(tl)
	var vl := Label.new()
	vl.add_theme_font_override("font", IconLibrary.get_mono_font(true))
	vl.add_theme_font_size_override("font_size", 12)
	vl.add_theme_color_override("font_color", Color(0.96, 0.98, 1.0))
	vl.text_overrun_behavior = TextServer.OVERRUN_TRIM_ELLIPSIS
	vb.add_child(vl)
	return vl


func _build_ui() -> void:
	var scroll := ScrollContainer.new()
	scroll.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	scroll.size_flags_vertical = Control.SIZE_EXPAND_FILL
	scroll.horizontal_scroll_mode = ScrollContainer.SCROLL_MODE_DISABLED
	add_child(scroll)

	var root := VBoxContainer.new()
	root.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	root.add_theme_constant_override("separation", 10)
	scroll.add_child(root)

	# Header: Flag + Name + Relation + Close
	var hdr := HBoxContainer.new()
	hdr.add_theme_constant_override("separation", 10)
	root.add_child(hdr)

	_flag_rect = TextureRect.new()
	_flag_rect.custom_minimum_size = Vector2(92, 60)
	_flag_rect.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
	_flag_rect.texture_filter = CanvasItem.TEXTURE_FILTER_NEAREST
	hdr.add_child(_flag_rect)

	var hmid := VBoxContainer.new()
	hmid.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	hmid.alignment = BoxContainer.ALIGNMENT_CENTER
	hmid.add_theme_constant_override("separation", 4)
	hdr.add_child(hmid)

	_name_lbl = Label.new()
	_name_lbl.add_theme_font_size_override("font_size", 18)
	_name_lbl.add_theme_color_override("font_color", Color(1.0, 1.0, 1.0))
	_name_lbl.text_overrun_behavior = TextServer.OVERRUN_TRIM_ELLIPSIS
	hmid.add_child(_name_lbl)

	var rel_row := HBoxContainer.new()
	rel_row.add_theme_constant_override("separation", 8)
	hmid.add_child(rel_row)

	_relation_panel = PanelContainer.new()
	_relation_panel.size_flags_horizontal = Control.SIZE_SHRINK_BEGIN
	rel_row.add_child(_relation_panel)
	_relation_badge = Label.new()
	_relation_badge.add_theme_font_size_override("font_size", 11)
	_relation_panel.add_child(_relation_badge)

	_rel_score_lbl = Label.new()
	_rel_score_lbl.add_theme_font_override("font", IconLibrary.get_mono_font(true))
	_rel_score_lbl.add_theme_font_size_override("font_size", 12)
	rel_row.add_child(_rel_score_lbl)

	_emblem_rect = TextureRect.new()
	_emblem_rect.custom_minimum_size = Vector2(44, 44)
	_emblem_rect.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
	_emblem_rect.texture_filter = CanvasItem.TEXTURE_FILTER_NEAREST
	hdr.add_child(_emblem_rect)

	var close_b := Button.new()
	close_b.icon = IconLibrary.get_icon("close")
	close_b.tooltip_text = "Закрыть окно"
	close_b.size_flags_vertical = Control.SIZE_SHRINK_BEGIN
	close_b.pressed.connect(func(): visible = false)
	hdr.add_child(close_b)

	# 2x2 Intel Grid
	var grid := GridContainer.new()
	grid.columns = 2
	grid.add_theme_constant_override("h_separation", 8)
	grid.add_theme_constant_override("v_separation", 8)
	root.add_child(grid)

	_leader_val = _make_info_cell(grid, "Правитель", "crown")
	_gov_val = _make_info_cell(grid, "Форма правления", "passport")
	_pop_val = _make_info_cell(grid, "Население", "users")
	_army_val = _make_info_cell(grid, "Оценка армии", "military")

	# Allies & Current Wars lines
	var dip_card := PanelContainer.new()
	dip_card.add_theme_stylebox_override("panel", _make_style(Color(0.068, 0.092, 0.135, 0.92), Color(0.16, 0.23, 0.34, 1.0), 8, 10.0, 8.0))
	root.add_child(dip_card)
	var dvb := VBoxContainer.new()
	dvb.add_theme_constant_override("separation", 4)
	dip_card.add_child(dvb)

	_allies_lbl = Label.new()
	_allies_lbl.autowrap_mode = TextServer.AUTOWRAP_WORD
	_allies_lbl.add_theme_font_size_override("font_size", 11)
	_allies_lbl.add_theme_color_override("font_color", Color(0.64, 0.80, 0.98))
	dvb.add_child(_allies_lbl)

	_wars_lbl = Label.new()
	_wars_lbl.autowrap_mode = TextServer.AUTOWRAP_WORD
	_wars_lbl.add_theme_font_size_override("font_size", 11)
	_wars_lbl.add_theme_color_override("font_color", Color(0.96, 0.56, 0.52))
	dvb.add_child(_wars_lbl)

	root.add_child(HSeparator.new())

	# ==================== DIPLOMATIC REPLY NOTIFICATION (SHOWN ONLY AFTER CLICK) ====================
	_reply_panel = PanelContainer.new()
	_reply_panel.visible = false
	_reply_panel.add_theme_stylebox_override("panel", _make_style(Color(0.072, 0.095, 0.140, 0.96), Color(0.24, 0.34, 0.50, 1.0), 10, 10.0, 8.0))
	root.add_child(_reply_panel)
	var rep_vb := VBoxContainer.new()
	rep_vb.add_theme_constant_override("separation", 3)
	_reply_panel.add_child(rep_vb)
	_reply_header_lbl = Label.new()
	_reply_header_lbl.add_theme_font_override("font", IconLibrary.get_mono_font(true))
	_reply_header_lbl.add_theme_font_size_override("font_size", 11)
	rep_vb.add_child(_reply_header_lbl)
	_reply_body_lbl = Label.new()
	_reply_body_lbl.autowrap_mode = TextServer.AUTOWRAP_WORD
	_reply_body_lbl.add_theme_font_size_override("font_size", 11)
	_reply_body_lbl.add_theme_color_override("font_color", Color(0.92, 0.95, 0.99))
	rep_vb.add_child(_reply_body_lbl)

	# ==================== MAIN DIPLOMACY BUTTONS ====================
	_actions_box = VBoxContainer.new()
	_actions_box.add_theme_constant_override("separation", 7)
	root.add_child(_actions_box)

	_btn_improve = Button.new()
	_btn_improve.text = "Улучшить отношения"
	_btn_improve.tooltip_text = "Улучшить отношения с государством (требуется 25 полит. власти)"
	_btn_improve.icon = IconLibrary.get_icon("diplomacy")
	_btn_improve.custom_minimum_size = Vector2(0, 36)
	_btn_improve.pressed.connect(func(): _exec_diplo("improve_relations", ""))
	_actions_box.add_child(_btn_improve)

	_btn_war = Button.new()
	_btn_war.text = "Объявить войну"
	_btn_war.icon = IconLibrary.get_icon("military")
	_btn_war.custom_minimum_size = Vector2(0, 40)
	_btn_war.add_theme_font_size_override("font_size", 14)
	_style_btn(_btn_war, Color(0.46, 0.10, 0.12, 0.96), Color(0.58, 0.14, 0.16, 1.0), Color(0.94, 0.30, 0.30, 1.0))
	_btn_war.pressed.connect(func():
		_set_war_confirm_mode(true)
		AudioSynth.play_click()
	)
	_actions_box.add_child(_btn_war)

	_btn_peace = Button.new()
	_btn_peace.text = "Подписать мир / Завершить войну"
	_btn_peace.icon = IconLibrary.get_icon("peace")
	_btn_peace.custom_minimum_size = Vector2(0, 40)
	_btn_peace.add_theme_font_size_override("font_size", 14)
	_style_btn(_btn_peace, Color(0.08, 0.36, 0.22, 0.96), Color(0.11, 0.46, 0.29, 1.0), Color(0.24, 0.80, 0.50, 1.0))
	_btn_peace.pressed.connect(func():
		AudioSynth.play_click()
		peace_conference_requested.emit(_target_cid)
	)
	_actions_box.add_child(_btn_peace)

	_btn_territory_deal = Button.new()
	_btn_territory_deal.text = "Обмен землями (Территориальная сделка)"
	_btn_territory_deal.icon = IconLibrary.get_icon("deal")
	_btn_territory_deal.custom_minimum_size = Vector2(0, 38)
	_style_btn(_btn_territory_deal, Color(0.10, 0.22, 0.32, 0.95), Color(0.14, 0.30, 0.44, 1.0), Color(0.32, 0.68, 0.88, 0.96))
	_btn_territory_deal.pressed.connect(func():
		AudioSynth.play_click()
		visible = false
		territory_deal_requested.emit(_target_cid)
	)
	_actions_box.add_child(_btn_territory_deal)

	_btn_trade = Button.new()
	_btn_trade.text = "Торговля (сырьё, техника, флот, наёмники)"
	_btn_trade.icon = IconLibrary.get_icon("trade")
	_btn_trade.custom_minimum_size = Vector2(0, 38)
	_style_btn(_btn_trade, Color(0.08, 0.26, 0.22, 0.96), Color(0.11, 0.36, 0.30, 1.0), Color(0.24, 0.80, 0.56, 0.96))
	_btn_trade.pressed.connect(func():
		AudioSynth.play_click()
		visible = false
		trade_market_requested.emit(_target_cid)
	)
	_actions_box.add_child(_btn_trade)

	_btn_alliance = Button.new()
	_btn_alliance.text = "Пригласить в союз"
	_btn_alliance.icon = IconLibrary.get_icon("diplomacy")
	_btn_alliance.custom_minimum_size = Vector2(0, 36)
	_btn_alliance.pressed.connect(_on_alliance_pressed)
	_actions_box.add_child(_btn_alliance)

	_btn_mil_access = Button.new()
	_btn_mil_access.text = "Запросить право прохода войск"
	_btn_mil_access.icon = IconLibrary.get_icon("arrow")
	_btn_mil_access.custom_minimum_size = Vector2(0, 36)
	_btn_mil_access.pressed.connect(_on_mil_access_pressed)
	_actions_box.add_child(_btn_mil_access)

	_btn_unify = Button.new()
	_btn_unify.text = "Предложить объединение в единую страну"
	_btn_unify.icon = IconLibrary.get_icon("unify")
	_btn_unify.custom_minimum_size = Vector2(0, 36)
	_btn_unify.pressed.connect(func(): _send_diplomatic_proposal("unify_country", ""))
	_actions_box.add_child(_btn_unify)

	_btn_colony = Button.new()
	_btn_colony.text = "Сделать колонией"
	_btn_colony.icon = IconLibrary.get_icon("crown")
	_btn_colony.custom_minimum_size = Vector2(0, 36)
	_btn_colony.pressed.connect(func(): _send_diplomatic_proposal("make_colony", ""))
	_actions_box.add_child(_btn_colony)

	_btn_nuke = Button.new()
	_btn_nuke.text = "Нанести ядерный удар"
	_btn_nuke.icon = IconLibrary.get_icon("nuke")
	_btn_nuke.custom_minimum_size = Vector2(0, 38)
	_style_btn(_btn_nuke, Color(0.32, 0.14, 0.06, 0.96), Color(0.44, 0.20, 0.08, 1.0), Color(0.96, 0.58, 0.16, 1.0))
	_btn_nuke.pressed.connect(_on_nuke_pressed)
	_actions_box.add_child(_btn_nuke)

	_btn_passport = Button.new()
	_btn_passport.text = "Открыть Паспорт государства"
	_btn_passport.icon = IconLibrary.get_icon("passport")
	_btn_passport.custom_minimum_size = Vector2(0, 36)
	_btn_passport.pressed.connect(func():
		if passport_dlg != null:
			passport_dlg.open_for_country(_target_cid, false)
	)
	_actions_box.add_child(_btn_passport)

	# ==================== WAR DECLARATION CONFIRMATION & WAR GOALS ====================
	_war_confirm_box = VBoxContainer.new()
	_war_confirm_box.visible = false
	_war_confirm_box.add_theme_constant_override("separation", 8)
	root.add_child(_war_confirm_box)

	var wh := Label.new()
	wh.text = "ОБЪЯВЛЕНИЕ ВОЙНЫ — ВЫБЕРИТЕ ЦЕЛЬ"
	wh.add_theme_font_override("font", IconLibrary.get_mono_font(true))
	wh.add_theme_font_size_override("font_size", 13)
	wh.add_theme_color_override("font_color", Color(0.98, 0.42, 0.38))
	_war_confirm_box.add_child(wh)

	_war_warn_lbl = Label.new()
	_war_warn_lbl.autowrap_mode = TextServer.AUTOWRAP_WORD
	_war_warn_lbl.add_theme_font_size_override("font_size", 11)
	_war_warn_lbl.add_theme_color_override("font_color", Color(0.96, 0.78, 0.36))
	_war_confirm_box.add_child(_war_warn_lbl)

	var goals := [
		["conquest", "Захват территорий", "Расширение границ и присоединение захваченных земель"],
		["regime_change", "Смена режима", "Установление дружественной формы правления после победы"],
		["colony", "Превращение в колонию", "Подчинение государства, сбор налогов и ресурсов"],
	]
	for gdef in goals:
		var gkey: String = str(gdef[0])
		var gb := Button.new()
		gb.alignment = HORIZONTAL_ALIGNMENT_LEFT
		gb.text = "%s\n%s" % [str(gdef[1]), str(gdef[2])]
		gb.add_theme_font_size_override("font_size", 12)
		gb.custom_minimum_size = Vector2(0, 48)
		gb.pressed.connect(func():
			_selected_war_goal = gkey
			_update_goal_btn_styles()
			AudioSynth.play_click()
		)
		_war_confirm_box.add_child(gb)
		_goal_btns[gkey] = gb
	_update_goal_btn_styles()

	var crow := HBoxContainer.new()
	crow.add_theme_constant_override("separation", 8)
	_war_confirm_box.add_child(crow)

	var cancel_b := Button.new()
	cancel_b.text = "Отмена"
	cancel_b.icon = IconLibrary.get_icon("back")
	cancel_b.custom_minimum_size = Vector2(110, 42)
	cancel_b.pressed.connect(func():
		_set_war_confirm_mode(false)
		AudioSynth.play_click()
	)
	crow.add_child(cancel_b)

	var confirm_b := Button.new()
	confirm_b.text = "Подтвердить войну"
	confirm_b.icon = IconLibrary.get_icon("military")
	confirm_b.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	confirm_b.custom_minimum_size = Vector2(0, 42)
	_style_btn(confirm_b, Color(0.52, 0.10, 0.12, 0.98), Color(0.66, 0.14, 0.16, 1.0), Color(0.98, 0.32, 0.30, 1.0))
	confirm_b.pressed.connect(func():
		_exec_diplo("declare_war", _selected_war_goal)
		_set_war_confirm_mode(false)
	)
	crow.add_child(confirm_b)


func _update_goal_btn_styles() -> void:
	for k in _goal_btns.keys():
		var b: Button = _goal_btns[k]
		if str(k) == _selected_war_goal:
			_style_btn(b, Color(0.32, 0.12, 0.14, 0.96), Color(0.40, 0.15, 0.18, 1.0), Color(0.96, 0.36, 0.32, 1.0))
		else:
			_style_btn(b, Color(0.08, 0.11, 0.16, 0.92), Color(0.11, 0.15, 0.22, 1.0), Color(0.20, 0.28, 0.40, 1.0))


func _set_war_confirm_mode(on: bool) -> void:
	_confirm_war_mode = on
	_actions_box.visible = not on
	_war_confirm_box.visible = on


func open_for_country(cid: int, direct_war_confirm: bool = false) -> void:
	if GameBridge.sim == null or cid <= 0 or cid == GameBridge.player_country_id:
		visible = false
		return
	_target_cid = cid
	_selected_war_goal = "conquest"
	if _reply_panel != null:
		_reply_panel.visible = false
	_update_goal_btn_styles()
	visible = true
	refresh_content()
	if direct_war_confirm and not bool(GameBridge.sim.call("get_country_info", cid).get("at_war_with_player", false)):
		_set_war_confirm_mode(true)
	else:
		_set_war_confirm_mode(false)


func refresh_content() -> void:
	if not visible or GameBridge.sim == null or _target_cid <= 0:
		return
	var tc: Dictionary = GameBridge.sim.call("get_country_info", _target_cid)
	var me: Dictionary = GameBridge.sim.call("get_country_info", GameBridge.player_country_id)
	if tc.is_empty() or not bool(tc.get("alive", true)):
		visible = false
		return

	var iso := str(tc.get("iso", ""))
	_flag_rect.texture = FlagGenerator.get_flag_texture(
		str(tc.get("flag_layout", "h_tri")), str(tc.get("flag_c1", "#FFFFFF")),
		str(tc.get("flag_c2", "#0039A6")), str(tc.get("flag_c3", "#D52B1E")),
		str(tc.get("flag_emblem", "none")), 92, 60, iso
	)
	var emb := "eagle" if iso == "RUS" else str(tc.get("flag_emblem", "shield"))
	_emblem_rect.texture = FlagGenerator.get_emblem_texture(emb, 44)
	_name_lbl.text = "%s (%s)" % [str(tc.get("name", "")), str(tc.get("capital", ""))]
	var mp_pl_lbl := GameBridge.get_country_players_label(_target_cid) if GameBridge.is_multiplayer else ""
	if mp_pl_lbl != "":
		_leader_val.text = mp_pl_lbl
	else:
		_leader_val.text = str(tc.get("leader", "Правитель"))

	var at_war := bool(tc.get("at_war_with_player", false))
	var is_ally := bool(tc.get("ally_with_player", false))
	var is_my_colony := (int(tc.get("overlord_id", 0)) == GameBridge.player_country_id)

	if at_war:
		_relation_badge.text = "Состояние войны"
		_relation_badge.add_theme_color_override("font_color", Color(1.0, 0.85, 0.85))
		_relation_panel.add_theme_stylebox_override("panel", _make_style(Color(0.48, 0.10, 0.12, 0.95), Color(0.95, 0.30, 0.30, 1.0), 6, 8.0, 2.0))
	elif is_my_colony:
		_relation_badge.text = "Ваша колония"
		_relation_badge.add_theme_color_override("font_color", Color(1.0, 0.92, 0.72))
		_relation_panel.add_theme_stylebox_override("panel", _make_style(Color(0.38, 0.24, 0.06, 0.95), Color(0.95, 0.68, 0.20, 1.0), 6, 8.0, 2.0))
	elif is_ally:
		_relation_badge.text = "Союзное государство"
		_relation_badge.add_theme_color_override("font_color", Color(0.84, 0.94, 1.0))
		_relation_panel.add_theme_stylebox_override("panel", _make_style(Color(0.10, 0.26, 0.46, 0.95), Color(0.34, 0.68, 0.98, 1.0), 6, 8.0, 2.0))
	else:
		_relation_badge.text = "Нейтралитет"
		_relation_badge.add_theme_color_override("font_color", Color(0.76, 0.84, 0.94))
		_relation_panel.add_theme_stylebox_override("panel", _make_style(Color(0.12, 0.16, 0.24, 0.95), Color(0.28, 0.36, 0.48, 1.0), 6, 8.0, 2.0))

	var rel_val := int(round(float(tc.get("relations_with_player", 0.0))))
	_rel_score_lbl.text = "Отношения: %+d" % rel_val
	_rel_score_lbl.add_theme_color_override("font_color",
		Color(0.36, 0.92, 0.56) if rel_val >= 35 else (Color(0.96, 0.40, 0.36) if rel_val <= -20 else Color(0.80, 0.86, 0.94)))

	if mp_pl_lbl == "":
		_leader_val.text = str(tc.get("leader", "Правитель"))
	_gov_val.text = IconLibrary.gov_to_ru(str(tc.get("government", "democracy")))
	_pop_val.text = IconLibrary.format_int(int(tc.get("population", 0)))
	var ucnt := int(tc.get("unit_count", 0))
	var apers := int(tc.get("army_personnel", 0))
	_army_val.text = "%d див. (~%s)" % [ucnt, IconLibrary.format_pop_short(apers)]

	var al_name := str(tc.get("alliance_name", ""))
	var allies_arr: Array = tc.get("allies", [])
	if al_name != "":
		var anames: Array[String] = []
		for i in range(mini(allies_arr.size(), 6)):
			anames.append(str(allies_arr[i].get("name", "")))
		var suffix := (" и ещё %d" % (allies_arr.size() - 6)) if allies_arr.size() > 6 else ""
		_allies_lbl.text = "Блок %s: %s%s" % [al_name, ", ".join(anames) if not anames.is_empty() else "нет других участников", suffix]
	else:
		_allies_lbl.text = "Союзники: вне военных блоков"

	var wdetails: Array = tc.get("war_details", [])
	if wdetails.is_empty():
		_wars_lbl.text = "Текущие войны: мирное время"
		_wars_lbl.add_theme_color_override("font_color", Color(0.56, 0.72, 0.64))
	else:
		var wnames: Array[String] = []
		for w in wdetails:
			wnames.append(str(w.get("name", "")))
		_wars_lbl.text = "Текущие войны: " + ", ".join(wnames)
		_wars_lbl.add_theme_color_override("font_color", Color(0.98, 0.48, 0.44))

	if al_name != "" and not allies_arr.is_empty():
		_war_warn_lbl.text = "Внимание: страна состоит в блоке «%s». Союзники могут вступить в войну!" % al_name
	else:
		_war_warn_lbl.text = "Выберите стратегическую цель кампании против государства %s." % str(tc.get("name", ""))

	# Calm, clean button states without raw AI numeric scores
	var pp_ok := float(me.get("political_power", 0.0)) >= 25.0
	_btn_improve.disabled = at_war or not pp_ok or rel_val >= 100
	if at_war:
		_btn_improve.tooltip_text = "Недоступно во время войны"
	elif rel_val >= 100:
		_btn_improve.tooltip_text = "Достигнут максимальный уровень отношений"
	elif not pp_ok:
		_btn_improve.tooltip_text = "Требуется 25 ед. политической власти"
	else:
		_btn_improve.tooltip_text = "Повысить отношения с государством (25 полит. власти)"

	_btn_war.visible = not at_war
	_btn_war.disabled = is_ally or is_my_colony
	_btn_war.tooltip_text = "Нельзя объявить войну союзнику" if is_ally else ("Государство уже является вашей колонией" if is_my_colony else "Выбрать цель и объявить войну")
	_btn_peace.visible = at_war
	_btn_peace.tooltip_text = "Открыть окно Мирного договора (аннексия, колония, репарации или белый мир)"
	_btn_territory_deal.visible = not at_war
	_btn_territory_deal.disabled = at_war
	_btn_territory_deal.tooltip_text = "Купить, продать или обменять области, города, зоны лассо, технику и технологии"
	if _btn_trade != null:
		_btn_trade.visible = not at_war
		_btn_trade.disabled = at_war
		_btn_trade.tooltip_text = "Открыть контракты на нефть, газ, уголь, сталь, редкие металлы и закупку техники/флота у этого государства"

	var my_al := int(me.get("alliance_id", 0))
	var t_al := int(tc.get("alliance_id", 0))
	if is_ally:
		_btn_alliance.text = "Уже в одном союзе"
		_btn_alliance.disabled = true
		_btn_alliance.tooltip_text = "Государства уже состоят в одном военном блоке"
	elif my_al <= 0 and t_al > 0:
		_btn_alliance.text = "Вступить в союз (%s)" % al_name
		_btn_alliance.disabled = at_war
		_btn_alliance.tooltip_text = "Недоступно во время войны" if at_war else "Подать заявку на вступление в военный блок"
	else:
		_btn_alliance.text = "Пригласить в союз"
		_btn_alliance.disabled = at_war
		_btn_alliance.tooltip_text = "Недоступно во время войны" if at_war else "Направить приглашение в ваш военный союз"

	var has_access := bool(tc.get("has_mil_access_with_player", false))
	if is_ally or is_my_colony:
		_btn_mil_access.text = "Право прохода (союзник)"
		_btn_mil_access.disabled = true
		_btn_mil_access.tooltip_text = "Границы открыты автоматически для союзников и колоний"
	elif has_access:
		_btn_mil_access.text = "Отозвать право прохода войск"
		_btn_mil_access.disabled = at_war
		_btn_mil_access.tooltip_text = "Закрыть взаимный проход войск через границы"
	else:
		_btn_mil_access.text = "Запросить право прохода войск"
		_btn_mil_access.disabled = at_war
		_btn_mil_access.tooltip_text = "Недоступно во время войны" if at_war else "Запросить официальное разрешение на проход войск по территории страны"

	_btn_unify.disabled = at_war
	_btn_unify.text = "Предложить объединение в единую страну"
	_btn_unify.tooltip_text = "Недоступно во время войны" if at_war else "Предложить дипломатическое объединение в единое государство"

	_btn_colony.disabled = is_my_colony
	_btn_colony.text = "Потребовать капитуляцию в колонию" if at_war else "Сделать колонией"
	_btn_colony.tooltip_text = "Государство уже является вашей колонией" if is_my_colony else ("Потребовать перехода под протекторат после победы" if at_war else "Предложить или потребовать статус зависимой колонии")

	var nt := int(me.get("nukes_tactical", 0))
	var ns := int(me.get("nukes_strategic", 0))
	var has_nuke := (ns > 0 and bool(me.get("can_nuke_strategic", false))) or (nt > 0 and bool(me.get("can_nuke_tactical", false)))
	_btn_nuke.disabled = not has_nuke
	_btn_nuke.text = "Нанести ядерный удар (боеголовок: %d)" % (nt + ns) if has_nuke else "Нанести ядерный удар"
	_btn_nuke.tooltip_text = "Нанести удар по столице %s" % str(tc.get("capital", "")) if has_nuke else "Требуется изучение ядерного оружия и наличие боеголовок"


func _get_alliance_proposal_key() -> String:
	if GameBridge.sim == null:
		return "invite_alliance"
	var me: Dictionary = GameBridge.sim.call("get_country_info", GameBridge.player_country_id)
	var tc: Dictionary = GameBridge.sim.call("get_country_info", _target_cid)
	if int(me.get("alliance_id", 0)) <= 0 and int(tc.get("alliance_id", 0)) > 0:
		return "join_alliance"
	return "invite_alliance"


func _show_diplomatic_reply(country_name: String, accepted: bool, summary_raw: String) -> void:
	if _reply_panel == null:
		return
	_reply_panel.visible = true
	var clean_reason := summary_raw.strip_edges()
	if clean_reason.begins_with("Отказ:"):
		clean_reason = clean_reason.substr(6).strip_edges()
	elif clean_reason.begins_with("Согласие:"):
		clean_reason = clean_reason.substr(9).strip_edges()

	if accepted:
		_reply_panel.add_theme_stylebox_override("panel", _make_style(Color(0.06, 0.15, 0.10, 0.95), Color(0.24, 0.72, 0.46, 0.95), 9, 10.0, 8.0))
		_reply_header_lbl.text = "Дипломатический ответ: %s" % country_name
		_reply_header_lbl.add_theme_color_override("font_color", Color(0.42, 0.92, 0.60))
		_reply_body_lbl.text = "Предложение принято. Соглашение вступило в силу."
	else:
		_reply_panel.add_theme_stylebox_override("panel", _make_style(Color(0.11, 0.09, 0.11, 0.95), Color(0.56, 0.40, 0.30, 0.92), 9, 10.0, 8.0))
		_reply_header_lbl.text = "Дипломатический ответ: %s" % country_name
		_reply_header_lbl.add_theme_color_override("font_color", Color(0.95, 0.76, 0.44))
		if clean_reason == "":
			_reply_body_lbl.text = "Правительство государства %s отклонило ваше предложение." % country_name
		else:
			_reply_body_lbl.text = "Предложение отклонено: %s." % clean_reason


func _send_diplomatic_proposal(dtype: String, extra: String) -> void:
	if GameBridge.sim == null:
		return
	var tc: Dictionary = GameBridge.sim.call("get_country_info", _target_cid)
	var cname := str(tc.get("name", "Государство"))
	var ev: Dictionary = GameBridge.sim.call("evaluate_diplomacy_proposal", GameBridge.player_country_id, _target_cid, dtype)
	var accepted := bool(ev.get("accepted", false))
	var summary := str(ev.get("summary", ""))
	GameBridge.submit_command({
		"action": "diplomacy",
		"target_id": _target_cid,
		"diplo_type": dtype,
		"extra": extra,
	})
	_show_diplomatic_reply(cname, accepted, summary)
	if accepted:
		if dtype == "invite_alliance" or dtype == "join_alliance" or dtype == "unify_country" or dtype == "make_colony":
			AudioSynth.play_alliance()
		else:
			AudioSynth.play_confirm()
	else:
		AudioSynth.play_diplo_reject()
	refresh_content()
	action_completed.emit()


func _on_alliance_pressed() -> void:
	var key := _get_alliance_proposal_key()
	_send_diplomatic_proposal(key, "")


func _on_mil_access_pressed() -> void:
	if GameBridge.sim == null:
		return
	var tc: Dictionary = GameBridge.sim.call("get_country_info", _target_cid)
	var cname := str(tc.get("name", "Государство"))
	if bool(tc.get("has_mil_access_with_player", false)):
		GameBridge.submit_command({
			"action": "diplomacy",
			"target_id": _target_cid,
			"diplo_type": "revoke_mil_access",
			"extra": "",
		})
		_show_diplomatic_reply(cname, true, "Право прохода войск отозвано")
		AudioSynth.play_click()
		refresh_content()
		action_completed.emit()
	else:
		_send_diplomatic_proposal("mil_access", "")


func _on_nuke_pressed() -> void:
	if GameBridge.sim == null:
		return
	var me: Dictionary = GameBridge.sim.call("get_country_info", GameBridge.player_country_id)
	var tc: Dictionary = GameBridge.sim.call("get_country_info", _target_cid)
	var use_strat := int(me.get("nukes_strategic", 0)) > 0 and bool(me.get("can_nuke_strategic", false))
	GameBridge.submit_command({
		"action": "nuke_strike",
		"x": float(tc.get("cap_x", 0.0)),
		"y": float(tc.get("cap_y", 0.0)),
		"strategic": use_strat,
		"target_country": _target_cid,
	})
	AudioSynth.play_nuke_alarm()
	refresh_content()
	action_completed.emit()


func _exec_diplo(dtype: String, extra: String) -> void:
	GameBridge.submit_command({
		"action": "diplomacy",
		"target_id": _target_cid,
		"diplo_type": dtype,
		"extra": extra,
	})
	if dtype == "declare_war":
		AudioSynth.play_war_horn()
	else:
		AudioSynth.play_confirm()
	refresh_content()
	action_completed.emit()
