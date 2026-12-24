class_name CountryActionDialog
extends PanelContainer
## Clean Diplomacy & War Declaration Window triggered on left-clicking any foreign country on the map
## (or from the Diplomacy country directory). Supports two-click war declaration with War Goal selection,
## peace treaties, alliances, country unification, colonization, and nuclear strikes.

signal action_completed()
signal peace_conference_requested(target_cid: int)
signal territory_deal_requested(target_cid: int)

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
var _ally_aid_panel: PanelContainer
var _ally_aid_status_lbl: Label
var _btn_join_ally_war: Button
var _btn_send_exped: Button
var _btn_recall_exped: Button
var _btn_sub_cash_sm: Button
var _btn_sub_cash_lg: Button
var _btn_sub_equip: Button
var _forecast_lbl: Label
var _rel_dossier_box: VBoxContainer
var _rel_trend_lbl: Label
var _rel_mods_lbl: Label
var _rel_ledger_lbl: Label
var _rel_dossier_modal: DossierPanel = null
var _btn_dossier_open: Button
var _btn_visit: Button
var _btn_humanitarian: Button
var _btn_res_gift: Button
var _btn_guarantee: Button
var _btn_forgive_debt: Button
var _btn_aid_request: Button
var _btn_war: Button
var _btn_peace: Button
var _btn_territory_deal: Button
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
	custom_minimum_size = Vector2(416, 460)
	set_anchors_and_offsets_preset(Control.PRESET_TOP_RIGHT)
	add_theme_stylebox_override("panel", DesignTokens.make_backdrop_frame(14, 12))
	DesignTokens.attach_glass_blur(self, 0.85, 1.85, DesignTokens.BORDER_GRID, true)
	DesignTokens.attach_corner_ticks(self, DesignTokens.BORDER_HOVER, 10.0, 1.5)
	_build_ui()
	GameBridge.diplo_action_feedback.connect(_on_diplo_action_feedback)
	GameBridge.geo_action_feedback.connect(_on_geo_action_feedback)
	get_viewport().size_changed.connect(_fit_to_viewport)
	_fit_to_viewport()


func _fit_to_viewport() -> void:
	var vp := get_viewport_rect().size
	if vp.x < 100.0 or vp.y < 100.0:
		vp = Vector2(1600, 900)
	var w := minf(446.0, vp.x - 66.0)
	var top_y := 48.0
	var bot_y := minf(top_y + 660.0, vp.y - 48.0)
	offset_right = -10.0
	offset_left = -10.0 - w
	offset_top = top_y
	offset_bottom = bot_y


func _make_style(bg: Color, border: Color, radius: int = 1, px: float = 12.0, py: float = 8.0) -> StyleBoxFlat:
	return DesignTokens.make_flat(bg, border, clampi(radius, 0, 2), 1, int(round(px)), int(round(py)))


func _style_btn(btn: Button, bg: Color, hover_bg: Color, border: Color) -> void:
	btn.add_theme_stylebox_override("normal", _make_style(bg, border, 1, 12.0, 8.0))
	btn.add_theme_stylebox_override("hover", _make_style(hover_bg, border.lightened(0.18), 1, 12.0, 8.0))
	btn.add_theme_stylebox_override("pressed", _make_style(bg.darkened(0.15), DesignTokens.ACCENT_AMBER, 1, 12.0, 8.0))


func _make_info_cell(parent: Control, title_txt: String, icon_name: String) -> Label:
	var pc := PanelContainer.new()
	pc.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	pc.add_theme_stylebox_override("panel", DesignTokens.make_recessed_cell(8, 6))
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
	ic.modulate = DesignTokens.TEXT_SECONDARY
	top.add_child(ic)
	var tl := Label.new()
	tl.text = title_txt
	DesignTokens.apply_ui(tl, 10, "medium", DesignTokens.TEXT_SECONDARY)
	top.add_child(tl)
	var vl := DesignTokens.make_ellipsis_label("", 12, DesignTokens.TEXT_PRIMARY, true, "semibold")
	vb.add_child(vl)
	return vl


func _build_ui() -> void:
	clip_contents = true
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

	var fl_frame := PanelContainer.new()
	fl_frame.add_theme_stylebox_override("panel", DesignTokens.make_flat(DesignTokens.BG_RECESSED, DesignTokens.BORDER_HOVER, 0, 1, 1, 1))
	hdr.add_child(fl_frame)

	_flag_rect = TextureRect.new()
	_flag_rect.custom_minimum_size = Vector2(84, 54)
	_flag_rect.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
	_flag_rect.texture_filter = CanvasItem.TEXTURE_FILTER_NEAREST
	fl_frame.add_child(_flag_rect)

	var hmid := VBoxContainer.new()
	hmid.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	hmid.alignment = BoxContainer.ALIGNMENT_CENTER
	hmid.add_theme_constant_override("separation", 4)
	hdr.add_child(hmid)

	_name_lbl = DesignTokens.make_ellipsis_label("", 16, DesignTokens.TEXT_PRIMARY)
	DesignTokens.apply_display(_name_lbl, 16, true, DesignTokens.TEXT_PRIMARY)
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
	dip_card.add_theme_stylebox_override("panel", DesignTokens.make_recessed_cell(10, 7))
	root.add_child(dip_card)
	var dvb := VBoxContainer.new()
	dvb.add_theme_constant_override("separation", 4)
	dip_card.add_child(dvb)

	_allies_lbl = Label.new()
	_allies_lbl.autowrap_mode = TextServer.AUTOWRAP_WORD
	_allies_lbl.custom_minimum_size = Vector2(10, 0)
	_allies_lbl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	DesignTokens.apply_ui(_allies_lbl, 11, "regular", DesignTokens.ACCENT_BLUE)
	dvb.add_child(_allies_lbl)

	_wars_lbl = Label.new()
	_wars_lbl.autowrap_mode = TextServer.AUTOWRAP_WORD
	_wars_lbl.custom_minimum_size = Vector2(10, 0)
	_wars_lbl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	DesignTokens.apply_ui(_wars_lbl, 11, "regular", DesignTokens.ACCENT_RED)
	dvb.add_child(_wars_lbl)

	root.add_child(HSeparator.new())

	# ==================== DIPLOMATIC REPLY NOTIFICATION (SHOWN ONLY AFTER CLICK) ====================
	_reply_panel = PanelContainer.new()
	_reply_panel.visible = false
	_reply_panel.add_theme_stylebox_override("panel", DesignTokens.make_recessed_cell(10, 8))
	root.add_child(_reply_panel)
	var rep_vb := VBoxContainer.new()
	rep_vb.add_theme_constant_override("separation", 3)
	_reply_panel.add_child(rep_vb)
	_reply_header_lbl = Label.new()
	_reply_header_lbl.autowrap_mode = TextServer.AUTOWRAP_WORD
	_reply_header_lbl.custom_minimum_size = Vector2(10, 0)
	_reply_header_lbl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	DesignTokens.apply_display(_reply_header_lbl, 11, true, DesignTokens.ACCENT_AMBER)
	rep_vb.add_child(_reply_header_lbl)
	_reply_body_lbl = Label.new()
	_reply_body_lbl.autowrap_mode = TextServer.AUTOWRAP_WORD
	_reply_body_lbl.custom_minimum_size = Vector2(10, 0)
	_reply_body_lbl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	DesignTokens.apply_ui(_reply_body_lbl, 11, "regular", DesignTokens.TEXT_PRIMARY)
	rep_vb.add_child(_reply_body_lbl)

	# ==================== RELATION ANALYZER COMPACT PANEL & FORECAST ====================
	var ra_card := PanelContainer.new()
	ra_card.add_theme_stylebox_override("panel", DesignTokens.make_recessed_cell(10, 7))
	root.add_child(ra_card)
	_rel_dossier_box = VBoxContainer.new()
	_rel_dossier_box.add_theme_constant_override("separation", 4)
	ra_card.add_child(_rel_dossier_box)

	var ra_hdr := HBoxContainer.new()
	ra_hdr.add_theme_constant_override("separation", 6)
	_rel_dossier_box.add_child(ra_hdr)

	var ra_t := Label.new()
	ra_t.text = "АНАЛИЗАТОР ОТНОШЕНИЙ"
	ra_t.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	DesignTokens.apply_display(ra_t, 11, true, DesignTokens.ACCENT_AMBER)
	ra_hdr.add_child(ra_t)

	_btn_dossier_open = Button.new()
	_btn_dossier_open.text = "Досье"
	_btn_dossier_open.icon = IconLibrary.get_icon("relation_log")
	_btn_dossier_open.custom_minimum_size = Vector2(76, 22)
	DesignTokens.style_button(_btn_dossier_open, "normal", 6, 2)
	_btn_dossier_open.pressed.connect(_open_relation_dossier_modal)
	ra_hdr.add_child(_btn_dossier_open)

	_rel_trend_lbl = Label.new()
	_rel_trend_lbl.autowrap_mode = TextServer.AUTOWRAP_WORD
	_rel_trend_lbl.custom_minimum_size = Vector2(10, 0)
	_rel_trend_lbl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	DesignTokens.apply_mono(_rel_trend_lbl, 10, true, DesignTokens.TEXT_PRIMARY)
	_rel_dossier_box.add_child(_rel_trend_lbl)

	_rel_mods_lbl = Label.new()
	_rel_mods_lbl.autowrap_mode = TextServer.AUTOWRAP_WORD
	_rel_mods_lbl.custom_minimum_size = Vector2(10, 0)
	_rel_mods_lbl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	DesignTokens.apply_ui(_rel_mods_lbl, 10, "regular", DesignTokens.TEXT_SECONDARY)
	_rel_dossier_box.add_child(_rel_mods_lbl)

	_rel_ledger_lbl = Label.new()
	_rel_ledger_lbl.autowrap_mode = TextServer.AUTOWRAP_WORD
	_rel_ledger_lbl.custom_minimum_size = Vector2(10, 0)
	_rel_ledger_lbl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	DesignTokens.apply_ui(_rel_ledger_lbl, 10, "regular", DesignTokens.TEXT_SECONDARY)
	_rel_dossier_box.add_child(_rel_ledger_lbl)

	_forecast_lbl = Label.new()
	_forecast_lbl.autowrap_mode = TextServer.AUTOWRAP_WORD
	_forecast_lbl.custom_minimum_size = Vector2(10, 0)
	_forecast_lbl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_forecast_lbl.text = "Наведите на действие для прогноза реакции цели, союзников и врагов."
	DesignTokens.apply_mono(_forecast_lbl, 10, false, DesignTokens.ACCENT_AMBER)
	_rel_dossier_box.add_child(_forecast_lbl)

	# ==================== MAIN DIPLOMACY BUTTONS ====================
	_actions_box = VBoxContainer.new()
	_actions_box.add_theme_constant_override("separation", 6)
	root.add_child(_actions_box)

	# ==================== ALLY BLOC ASSISTANCE CARD (CSTO / NATO / ANY ALLIANCE) ====================
	_ally_aid_panel = PanelContainer.new()
	_ally_aid_panel.visible = false
	_ally_aid_panel.add_theme_stylebox_override("panel", DesignTokens.make_flat_edges(DesignTokens.BG_RECESSED, DesignTokens.ACCENT_AMBER, 3, 1, 1, 1, 1, 10, 8))
	_actions_box.add_child(_ally_aid_panel)

	var aid_vb := VBoxContainer.new()
	aid_vb.add_theme_constant_override("separation", 6)
	_ally_aid_panel.add_child(aid_vb)

	var aid_hdr := HBoxContainer.new()
	aid_hdr.add_theme_constant_override("separation", 6)
	aid_vb.add_child(aid_hdr)

	var aid_ic := TextureRect.new()
	aid_ic.texture = IconLibrary.get_icon("shield")
	aid_ic.custom_minimum_size = Vector2(14, 14)
	aid_ic.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
	aid_ic.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
	aid_ic.modulate = DesignTokens.ACCENT_AMBER
	aid_hdr.add_child(aid_ic)

	var aid_t := Label.new()
	aid_t.text = "ПОМОЩЬ СОЮЗНИКУ ПО БЛОКУ"
	aid_t.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	DesignTokens.apply_display(aid_t, 11, true, DesignTokens.ACCENT_AMBER)
	aid_hdr.add_child(aid_t)

	_ally_aid_status_lbl = Label.new()
	_ally_aid_status_lbl.autowrap_mode = TextServer.AUTOWRAP_WORD
	DesignTokens.apply_mono(_ally_aid_status_lbl, 10, false, DesignTokens.TEXT_SECONDARY)
	aid_vb.add_child(_ally_aid_status_lbl)

	_btn_join_ally_war = Button.new()
	_btn_join_ally_war.text = "ПОДДЕРЖАТЬ В ВОЙНЕ"
	_btn_join_ally_war.icon = IconLibrary.get_icon("military")
	_btn_join_ally_war.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_btn_join_ally_war.clip_text = true
	_btn_join_ally_war.text_overrun_behavior = TextServer.OVERRUN_TRIM_ELLIPSIS
	_btn_join_ally_war.custom_minimum_size = Vector2(0, 34)
	DesignTokens.style_chamfer_cta(_btn_join_ally_war, "amber", 8.0, 10, 5)
	DesignTokens.apply_ui(_btn_join_ally_war, 11, "semibold", DesignTokens.TEXT_BRIGHT)
	_btn_join_ally_war.tooltip_text = "Вступить в текущую войну на стороне союзника без штрафа за агрессию"
	_btn_join_ally_war.pressed.connect(_on_join_ally_war_pressed)
	aid_vb.add_child(_btn_join_ally_war)

	var exp_row := HBoxContainer.new()
	exp_row.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	exp_row.add_theme_constant_override("separation", 6)
	aid_vb.add_child(exp_row)

	_btn_send_exped = Button.new()
	_btn_send_exped.text = "Войска (3 див.)"
	_btn_send_exped.icon = IconLibrary.get_icon("arrow")
	_btn_send_exped.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_btn_send_exped.clip_text = true
	_btn_send_exped.text_overrun_behavior = TextServer.OVERRUN_TRIM_ELLIPSIS
	_btn_send_exped.custom_minimum_size = Vector2(0, 30)
	DesignTokens.style_button(_btn_send_exped, "sage", 8, 4)
	DesignTokens.apply_ui(_btn_send_exped, 10, "medium", DesignTokens.TEXT_PRIMARY)
	_btn_send_exped.tooltip_text = "Отправить экспедиционный корпус в помощь союзнику без официального объявления войны (Войны: 0)"
	_btn_send_exped.pressed.connect(_on_send_expeditionary_pressed)
	exp_row.add_child(_btn_send_exped)

	_btn_recall_exped = Button.new()
	_btn_recall_exped.text = "Отозвать (0)"
	_btn_recall_exped.icon = IconLibrary.get_icon("back")
	_btn_recall_exped.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_btn_recall_exped.size_flags_stretch_ratio = 0.72
	_btn_recall_exped.clip_text = true
	_btn_recall_exped.text_overrun_behavior = TextServer.OVERRUN_TRIM_ELLIPSIS
	_btn_recall_exped.custom_minimum_size = Vector2(0, 30)
	DesignTokens.style_button(_btn_recall_exped, "normal", 6, 4)
	DesignTokens.apply_ui(_btn_recall_exped, 10, "medium", DesignTokens.TEXT_SECONDARY)
	_btn_recall_exped.tooltip_text = "Вернуть ваш экспедиционный корпус домой"
	_btn_recall_exped.pressed.connect(_on_recall_expeditionary_pressed)
	exp_row.add_child(_btn_recall_exped)

	var sub_aid_row := HBoxContainer.new()
	sub_aid_row.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	sub_aid_row.add_theme_constant_override("separation", 5)
	aid_vb.add_child(sub_aid_row)

	_btn_sub_cash_sm = Button.new()
	_btn_sub_cash_sm.text = "+250 казны"
	_btn_sub_cash_sm.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_btn_sub_cash_sm.clip_text = true
	_btn_sub_cash_sm.text_overrun_behavior = TextServer.OVERRUN_TRIM_ELLIPSIS
	_btn_sub_cash_sm.custom_minimum_size = Vector2(0, 28)
	DesignTokens.style_button(_btn_sub_cash_sm, "normal", 6, 3)
	DesignTokens.apply_mono(_btn_sub_cash_sm, 10, false, DesignTokens.TEXT_PRIMARY)
	_btn_sub_cash_sm.tooltip_text = "Прямая финансовая субсидия из вашей казны в казну союзника"
	_btn_sub_cash_sm.pressed.connect(func(): _on_send_ally_subsidy(25000, 0, 0, ""))
	sub_aid_row.add_child(_btn_sub_cash_sm)

	_btn_sub_cash_lg = Button.new()
	_btn_sub_cash_lg.text = "+1 000 казны"
	_btn_sub_cash_lg.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_btn_sub_cash_lg.clip_text = true
	_btn_sub_cash_lg.text_overrun_behavior = TextServer.OVERRUN_TRIM_ELLIPSIS
	_btn_sub_cash_lg.custom_minimum_size = Vector2(0, 28)
	DesignTokens.style_button(_btn_sub_cash_lg, "normal", 6, 3)
	DesignTokens.apply_mono(_btn_sub_cash_lg, 10, false, DesignTokens.TEXT_PRIMARY)
	_btn_sub_cash_lg.tooltip_text = "Крупный финансовый транш из вашей казны в казну союзника"
	_btn_sub_cash_lg.pressed.connect(func(): _on_send_ally_subsidy(100000, 0, 0, ""))
	sub_aid_row.add_child(_btn_sub_cash_lg)

	_btn_sub_equip = Button.new()
	_btn_sub_equip.text = "БМП (поставка)"
	_btn_sub_equip.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_btn_sub_equip.clip_text = true
	_btn_sub_equip.text_overrun_behavior = TextServer.OVERRUN_TRIM_ELLIPSIS
	_btn_sub_equip.custom_minimum_size = Vector2(0, 28)
	DesignTokens.style_button(_btn_sub_equip, "steel", 6, 3)
	DesignTokens.apply_ui(_btn_sub_equip, 10, "medium", DesignTokens.TEXT_PRIMARY)
	_btn_sub_equip.tooltip_text = "Оплатить из вашей казны и поставить дивизию БМП в сборочный цех союзника"
	_btn_sub_equip.pressed.connect(func(): _on_send_ally_subsidy(0, 0, 0, "ifv"))
	sub_aid_row.add_child(_btn_sub_equip)

	var sub_grid := GridContainer.new()
	sub_grid.columns = 2
	sub_grid.add_theme_constant_override("h_separation", 6)
	sub_grid.add_theme_constant_override("v_separation", 5)
	_actions_box.add_child(sub_grid)

	_btn_visit = _make_substantive_btn(sub_grid, "Госвизит", "diplomacy", 23, 100, "visit", {})
	_btn_humanitarian = _make_substantive_btn(sub_grid, "Гумпомощь", "aid_request", 21, 100, "humanitarian_aid", {"money_cents": 8000, "food_qty": 2500})
	_btn_res_gift = _make_substantive_btn(sub_grid, "Поставка топлива", "pipeline", 22, 100, "resource_gift", {"commodity_id": 120, "qty": 2500})
	_btn_guarantee = _make_substantive_btn(sub_grid, "Гарантия защиты", "shield", 24, 100, "security_guarantee", {})

	var sub_row2 := HBoxContainer.new()
	sub_row2.add_theme_constant_override("separation", 6)
	_actions_box.add_child(sub_row2)

	_btn_forgive_debt = Button.new()
	_btn_forgive_debt.text = "Списать долг"
	_btn_forgive_debt.icon = IconLibrary.get_icon("loan")
	_btn_forgive_debt.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_btn_forgive_debt.custom_minimum_size = Vector2(0, 30)
	DesignTokens.style_button(_btn_forgive_debt, "normal", 8, 4)
	_btn_forgive_debt.mouse_entered.connect(func(): _show_action_forecast(18, 100))
	_btn_forgive_debt.pressed.connect(func(): _exec_substantive("debt_forgive", {}))
	sub_row2.add_child(_btn_forgive_debt)

	_btn_aid_request = Button.new()
	_btn_aid_request.text = "Запросить помощь"
	_btn_aid_request.icon = IconLibrary.get_icon("aid_request")
	_btn_aid_request.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_btn_aid_request.custom_minimum_size = Vector2(0, 30)
	DesignTokens.style_button(_btn_aid_request, "amber", 8, 4)
	_btn_aid_request.tooltip_text = "Запросить экспедиционные войска, ресурсы и финансовую помощь (работает к ИИ и к игроку)"
	_btn_aid_request.pressed.connect(_on_request_aid_pressed)
	sub_row2.add_child(_btn_aid_request)

	_btn_war = Button.new()
	_btn_war.text = "ОБЪЯВИТЬ ВОЙНУ"
	_btn_war.icon = IconLibrary.get_icon("military")
	_btn_war.custom_minimum_size = Vector2(0, 38)
	DesignTokens.style_chamfer_cta(_btn_war, "danger", 9.0, 14, 6)
	_btn_war.add_theme_font_size_override("font_size", 13)
	_btn_war.mouse_entered.connect(func(): _show_action_forecast(0, 100))
	_btn_war.pressed.connect(func():
		_set_war_confirm_mode(true)
		AudioSynth.play_click()
	)
	_actions_box.add_child(_btn_war)

	_btn_peace = Button.new()
	_btn_peace.text = "ПОДПИСАТЬ МИР / ЗАВЕРШИТЬ ВОЙНУ"
	_btn_peace.icon = IconLibrary.get_icon("peace")
	_btn_peace.custom_minimum_size = Vector2(0, 38)
	DesignTokens.style_chamfer_cta(_btn_peace, "sage", 9.0, 14, 6)
	_btn_peace.add_theme_font_size_override("font_size", 13)
	_btn_peace.pressed.connect(func():
		AudioSynth.play_click()
		peace_conference_requested.emit(_target_cid)
	)
	_actions_box.add_child(_btn_peace)

	_btn_territory_deal = Button.new()
	_btn_territory_deal.text = "Обмен землями (Территориальная сделка)"
	_btn_territory_deal.icon = IconLibrary.get_icon("deal")
	_btn_territory_deal.custom_minimum_size = Vector2(0, 35)
	DesignTokens.style_button(_btn_territory_deal, "steel", 10, 5)
	_btn_territory_deal.pressed.connect(func():
		AudioSynth.play_click()
		visible = false
		territory_deal_requested.emit(_target_cid)
	)
	_actions_box.add_child(_btn_territory_deal)

	_btn_alliance = Button.new()
	_btn_alliance.text = "Пригласить в союз"
	_btn_alliance.icon = IconLibrary.get_icon("diplomacy")
	_btn_alliance.custom_minimum_size = Vector2(0, 34)
	DesignTokens.style_button(_btn_alliance, "normal", 10, 5)
	_btn_alliance.pressed.connect(_on_alliance_pressed)
	_actions_box.add_child(_btn_alliance)

	_btn_mil_access = Button.new()
	_btn_mil_access.text = "Запросить право прохода войск"
	_btn_mil_access.icon = IconLibrary.get_icon("arrow")
	_btn_mil_access.custom_minimum_size = Vector2(0, 34)
	DesignTokens.style_button(_btn_mil_access, "normal", 10, 5)
	_btn_mil_access.pressed.connect(_on_mil_access_pressed)
	_actions_box.add_child(_btn_mil_access)

	_btn_unify = Button.new()
	_btn_unify.text = "Предложить объединение в единую страну"
	_btn_unify.icon = IconLibrary.get_icon("unify")
	_btn_unify.custom_minimum_size = Vector2(0, 34)
	DesignTokens.style_button(_btn_unify, "normal", 10, 5)
	_btn_unify.pressed.connect(func(): _send_diplomatic_proposal("unify_country", ""))
	_actions_box.add_child(_btn_unify)

	_btn_colony = Button.new()
	_btn_colony.text = "Сделать колонией"
	_btn_colony.icon = IconLibrary.get_icon("crown")
	_btn_colony.custom_minimum_size = Vector2(0, 34)
	DesignTokens.style_button(_btn_colony, "normal", 10, 5)
	_btn_colony.pressed.connect(func(): _send_diplomatic_proposal("make_colony", ""))
	_actions_box.add_child(_btn_colony)

	_btn_nuke = Button.new()
	_btn_nuke.text = "Нанести ядерный удар"
	_btn_nuke.icon = IconLibrary.get_icon("nuke")
	_btn_nuke.custom_minimum_size = Vector2(0, 35)
	DesignTokens.style_button(_btn_nuke, "amber", 10, 5)
	_btn_nuke.pressed.connect(_on_nuke_pressed)
	_actions_box.add_child(_btn_nuke)

	_btn_passport = Button.new()
	_btn_passport.text = "Открыть Паспорт государства"
	_btn_passport.icon = IconLibrary.get_icon("passport")
	_btn_passport.custom_minimum_size = Vector2(0, 34)
	DesignTokens.style_button(_btn_passport, "recessed", 10, 5)
	_btn_passport.pressed.connect(func():
		if passport_dlg != null:
			passport_dlg.open_for_country(_target_cid, false)
	)
	_actions_box.add_child(_btn_passport)

	for wb in [_btn_war, _btn_peace, _btn_territory_deal, _btn_alliance, _btn_mil_access, _btn_unify, _btn_colony, _btn_nuke, _btn_passport]:
		wb.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		wb.clip_text = true
		wb.text_overrun_behavior = TextServer.OVERRUN_TRIM_ELLIPSIS

	# ==================== WAR DECLARATION CONFIRMATION & WAR GOALS ====================
	_war_confirm_box = VBoxContainer.new()
	_war_confirm_box.visible = false
	_war_confirm_box.add_theme_constant_override("separation", 8)
	root.add_child(_war_confirm_box)

	var wh := Label.new()
	wh.text = "ОБЪЯВЛЕНИЕ ВОЙНЫ — ВЫБЕРИТЕ ЦЕЛЬ"
	DesignTokens.apply_display(wh, 13, true, DesignTokens.ACCENT_RED)
	_war_confirm_box.add_child(wh)

	_war_warn_lbl = Label.new()
	_war_warn_lbl.autowrap_mode = TextServer.AUTOWRAP_WORD
	DesignTokens.apply_ui(_war_warn_lbl, 11, "medium", DesignTokens.ACCENT_AMBER)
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
	cancel_b.custom_minimum_size = Vector2(106, 40)
	DesignTokens.style_button(cancel_b, "normal", 10, 6)
	cancel_b.pressed.connect(func():
		_set_war_confirm_mode(false)
		AudioSynth.play_click()
	)
	crow.add_child(cancel_b)

	var confirm_b := Button.new()
	confirm_b.text = "ПОДТВЕРДИТЬ ВОЙНУ"
	confirm_b.icon = IconLibrary.get_icon("military")
	confirm_b.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	confirm_b.custom_minimum_size = Vector2(0, 40)
	DesignTokens.style_chamfer_cta(confirm_b, "danger", 9.0, 12, 6)
	confirm_b.pressed.connect(func():
		_exec_diplo("declare_war", _selected_war_goal)
		_set_war_confirm_mode(false)
	)
	crow.add_child(confirm_b)


func _update_goal_btn_styles() -> void:
	for k in _goal_btns.keys():
		var b: Button = _goal_btns[k]
		DesignTokens.style_button(b, "danger" if str(k) == _selected_war_goal else "recessed", 10, 7)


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
		_relation_badge.add_theme_color_override("font_color", Color("#F2D7D2"))
		_relation_panel.add_theme_stylebox_override("panel", DesignTokens.make_flat(DesignTokens.BG_RED_DIM, DesignTokens.ACCENT_RED, 1, 1, 8, 2))
	elif is_my_colony:
		_relation_badge.text = "Ваша колония"
		_relation_badge.add_theme_color_override("font_color", DesignTokens.ACCENT_AMBER)
		_relation_panel.add_theme_stylebox_override("panel", DesignTokens.make_flat(DesignTokens.BG_AMBER_DIM, DesignTokens.ACCENT_AMBER, 1, 1, 8, 2))
	elif is_ally:
		_relation_badge.text = "Союзное государство"
		_relation_badge.add_theme_color_override("font_color", Color("#DCE8DC"))
		_relation_panel.add_theme_stylebox_override("panel", DesignTokens.make_flat(DesignTokens.BG_GREEN_DIM, DesignTokens.ACCENT_GREEN, 1, 1, 8, 2))
	else:
		_relation_badge.text = "Нейтралитет"
		_relation_badge.add_theme_color_override("font_color", DesignTokens.TEXT_SECONDARY)
		_relation_panel.add_theme_stylebox_override("panel", DesignTokens.make_recessed_cell(8, 2))

	var rel_val := int(round(float(tc.get("relations_with_player", 0.0))))
	_rel_score_lbl.text = "Отношения: %+d" % rel_val
	_rel_score_lbl.add_theme_color_override("font_color",
		DesignTokens.ACCENT_GREEN if rel_val >= 35 else (DesignTokens.ACCENT_RED if rel_val <= -20 else DesignTokens.TEXT_SECONDARY))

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

	# Refresh Relation Analyzer compact panel (score, trend, active modifiers, recent actions)
	_refresh_relation_analyzer_panel()

	# Refresh Ally Bloc Assistance panel (CSTO / NATO / any alliance)
	if _ally_aid_panel != null:
		_ally_aid_panel.visible = is_ally and not at_war
		if _ally_aid_panel.visible:
			var exp_cnt := int(tc.get("expeditionary_sent_count", 0))
			var can_join := bool(tc.get("can_join_ally_war", false))
			var j_enemies: Array = tc.get("ally_joinable_enemies", [])
			var my_wars_arr: Array = me.get("wars", [])
			_ally_aid_status_lbl.text = "Ваш корпус у союзника: %d див.  |  Ваши войны: %d" % [exp_cnt, my_wars_arr.size()]
			_btn_join_ally_war.visible = can_join
			if can_join:
				var en_names: Array[String] = []
				for je in j_enemies:
					en_names.append(str(je.get("name", "")) if je is Dictionary else str(je))
				_btn_join_ally_war.text = "ПОДДЕРЖАТЬ В ВОЙНЕ (%s)" % ", ".join(en_names) if not en_names.is_empty() else "ПОДДЕРЖАТЬ В ВОЙНЕ"
			var sel_cnt := map_ctrl.selected_unit_ids.size() if map_ctrl != null else 0
			_btn_send_exped.text = ("Отправить выбр. (%d)" % mini(sel_cnt, 12)) if sel_cnt > 0 else "Войска (3 див.)"
			_btn_recall_exped.text = "Отозвать (%d)" % exp_cnt
			_btn_recall_exped.disabled = (exp_cnt <= 0)

	# Substantive diplomacy button availability (ZERO magic points out of thin air!)
	_btn_visit.disabled = at_war
	_btn_humanitarian.disabled = at_war
	_btn_res_gift.disabled = at_war
	_btn_guarantee.disabled = at_war
	_btn_forgive_debt.disabled = at_war
	_btn_aid_request.disabled = at_war

	_btn_war.visible = not at_war
	_btn_war.disabled = is_ally or is_my_colony
	_btn_war.tooltip_text = "Нельзя объявить войну союзнику" if is_ally else ("Государство уже является вашей колонией" if is_my_colony else "Выбрать цель и объявить войну")
	_btn_peace.visible = at_war
	_btn_peace.tooltip_text = "Открыть окно Мирного договора (аннексия, колония, репарации или белый мир)"
	_btn_territory_deal.visible = not at_war
	_btn_territory_deal.disabled = at_war
	_btn_territory_deal.tooltip_text = "Купить, продать или обменять области, города, зоны лассо, технику и технологии"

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
		_reply_panel.add_theme_stylebox_override("panel", DesignTokens.make_flat_edges(DesignTokens.BG_GREEN_DIM, DesignTokens.ACCENT_GREEN, 3, 1, 1, 1, 1, 10, 8))
		_reply_header_lbl.text = "Дипломатический ответ: %s" % country_name
		_reply_header_lbl.add_theme_color_override("font_color", DesignTokens.ACCENT_GREEN)
		_reply_body_lbl.text = clean_reason if clean_reason != "" else "Предложение принято. Соглашение вступило в силу."
	else:
		_reply_panel.add_theme_stylebox_override("panel", DesignTokens.make_flat_edges(DesignTokens.BG_RECESSED, DesignTokens.ACCENT_AMBER, 3, 1, 1, 1, 1, 10, 8))
		_reply_header_lbl.text = "Дипломатический ответ: %s" % country_name
		_reply_header_lbl.add_theme_color_override("font_color", DesignTokens.ACCENT_AMBER)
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
	if dtype != "declare_war":
		AudioSynth.play_confirm()
	refresh_content()
	action_completed.emit()


func _on_diplo_action_feedback(ok: bool, message: String, dtype: String, tid: int) -> void:
	if not visible:
		return
	if tid > 0 and tid != _target_cid and dtype != "join_ally_war":
		return
	if message != "":
		_show_diplomatic_reply(_name_lbl.text, ok, message)
	if ok and (dtype == "declare_war" or dtype == "join_ally_war"):
		AudioSynth.play_war_horn()
	elif not ok:
		AudioSynth.play_diplo_reject()
	refresh_content()
	action_completed.emit()


func _on_geo_action_feedback(ok: bool, message: String) -> void:
	if not visible or message == "":
		return
	_show_diplomatic_reply(_name_lbl.text, ok, message)
	if ok:
		AudioSynth.play_confirm()
	else:
		AudioSynth.play_diplo_reject()
	refresh_content()


func _on_join_ally_war_pressed() -> void:
	if _target_cid <= 0:
		return
	GameBridge.submit_command({
		"action": "join_ally_war",
		"ally_id": _target_cid,
		"enemy_id": 0,
	})
	refresh_content()
	action_completed.emit()


func _on_send_expeditionary_pressed() -> void:
	if _target_cid <= 0:
		return
	var uids: Array = []
	if map_ctrl != null and not map_ctrl.selected_unit_ids.is_empty():
		for i in range(mini(map_ctrl.selected_unit_ids.size(), 12)):
			uids.append(int(map_ctrl.selected_unit_ids[i]))
	GameBridge.submit_command({
		"action": "send_expeditionary",
		"ally_id": _target_cid,
		"unit_ids": uids,
		"count": 3 if uids.is_empty() else uids.size(),
	})
	AudioSynth.play_confirm()
	refresh_content()


func _on_recall_expeditionary_pressed() -> void:
	if _target_cid <= 0:
		return
	GameBridge.submit_command({
		"action": "recall_expeditionary",
		"host_id": _target_cid,
	})
	AudioSynth.play_click()
	refresh_content()


func _on_send_ally_subsidy(money_cents: int, steel_qty: int, fuel_qty: int, equip_unit_type: String) -> void:
	if _target_cid <= 0:
		return
	GameBridge.submit_command({
		"action": "send_ally_subsidy",
		"ally_id": _target_cid,
		"money_cents": money_cents,
		"steel_qty": steel_qty,
		"fuel_qty": fuel_qty,
		"equip_unit_type": equip_unit_type,
	})
	refresh_content()


func _make_substantive_btn(parent: Control, label_txt: String, icon_name: String, atype_int: int, mag: int, kind: String, params: Dictionary) -> Button:
	var b := Button.new()
	b.text = label_txt
	b.icon = IconLibrary.get_icon(icon_name)
	b.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	b.custom_minimum_size = Vector2(0, 30)
	DesignTokens.style_button(b, "normal", 7, 4)
	DesignTokens.apply_ui(b, 11, "medium", DesignTokens.TEXT_PRIMARY)
	b.mouse_entered.connect(func(): _show_action_forecast(atype_int, mag))
	b.pressed.connect(func(): _exec_substantive(kind, params))
	parent.add_child(b)
	return b


func _show_action_forecast(atype_int: int, mag: int) -> void:
	if GameBridge.sim == null or _target_cid <= 0 or _forecast_lbl == null:
		return
	var prev: Dictionary = GameBridge.sim.call("preview_diplomatic_action", GameBridge.player_country_id, _target_cid, atype_int, mag)
	var txt := str(prev.get("summary", ""))
	if txt != "":
		_forecast_lbl.text = "Прогноз реакции: " + txt


func _exec_substantive(kind: String, params: Dictionary) -> void:
	if _target_cid <= 0:
		return
	GameBridge.submit_command({
		"action": "substantive_diplomacy",
		"target_id": _target_cid,
		"action_kind": kind,
		"params": params,
	})
	AudioSynth.play_confirm()
	refresh_content()
	action_completed.emit()


func _on_request_aid_pressed() -> void:
	if _target_cid <= 0:
		return
	GameBridge.submit_command({
		"action": "create_aid_request",
		"recipient_id": _target_cid,
		"wanted_flags": 0x0F, # Troops + Arms + Resources + Money
		"comm_id": 120, # FUEL
		"comm_qty": 3500,
		"money_cents": 25000,
		"divisions": 2,
	})
	AudioSynth.play_click()
	_show_diplomatic_reply(_name_lbl.text, true, "Запрос о военной и экономической помощи направлен.")
	refresh_content()


func _refresh_relation_analyzer_panel() -> void:
	if GameBridge.sim == null or _target_cid <= 0 or _rel_trend_lbl == null:
		return
	var dos: Dictionary = GameBridge.sim.call("get_relation_dossier", GameBridge.player_country_id, _target_cid)
	if dos.is_empty():
		return
	var trend := str(dos.get("trend", "стабильно"))
	var gtr := int(dos.get("target_global_trust", 700))
	var ftr := int(dos.get("target_financial_trust", 650))
	var guar := " | Гарантия" if bool(dos.get("has_guarantee", false)) else ""
	_rel_trend_lbl.text = "Тренд: %s  |  Доверие мира: %d  |  Банки: %d%s" % [trend, gtr, ftr, guar]

	var mods: Array = dos.get("modifiers", [])
	if mods.is_empty():
		_rel_mods_lbl.text = "Активных модификаторов поступков пока нет."
	else:
		var m_parts: Array[String] = []
		for i in range(mini(mods.size(), 4)):
			var m: Dictionary = mods[i]
			var v := float(m.get("value", 0.0))
			m_parts.append("%s (%+.1f, %d дн.)" % [str(m.get("label_ru", "")), v, int(m.get("days_left", 0))])
		_rel_mods_lbl.text = "Модификаторы: " + "; ".join(m_parts)

	var led: Array = dos.get("ledger", [])
	if led.is_empty():
		_rel_ledger_lbl.text = "Журнал действий: значимых событий ещё нет."
	else:
		var last: Dictionary = led[0]
		_rel_ledger_lbl.text = "Последнее: %s -> %s (%s, день %d)" % [
			str(last.get("actor_name", "")), str(last.get("target_name", "")),
			str(last.get("label_ru", "")), int(last.get("day", 0))
		]


func _open_relation_dossier_modal() -> void:
	if GameBridge.sim == null or _target_cid <= 0:
		return
	if _rel_dossier_modal == null:
		_rel_dossier_modal = DossierPanel.new()
		_rel_dossier_modal.name = "RelationDossierPanel"
		get_parent().add_child(_rel_dossier_modal)
		_rel_dossier_modal.close_requested.connect(func(): _rel_dossier_modal.close_dossier())

	var dos: Dictionary = GameBridge.sim.call("get_relation_dossier", GameBridge.player_country_id, _target_cid)
	var tc: Dictionary = GameBridge.sim.call("get_country_info", _target_cid)
	var ws: Dictionary = GameBridge.sim.call("get_world_summary")
	_rel_dossier_modal.configure_dossier(
		Vector2(740, 620),
		"ДОСЬЕ МИД // АНАЛИЗ ОТНОШЕНИЙ И ЖУРНАЛ ПОСТУПКОВ",
		"ДОСЬЕ ОТНОШЕНИЙ: " + str(tc.get("name", "")).to_upper(),
		"Итоговый счёт: %+.1f  |  Тренд: %s  |  Доверие мира: %d/1000  |  Доверие к банкам: %d/1000" % [
			float(dos.get("score", 0.0)), str(dos.get("trend", "стабильно")),
			int(dos.get("target_global_trust", 700)), int(dos.get("target_financial_trust", 650))
		],
		"МИД",
		false,
		str(ws.get("date", ""))
	)
	_rel_dossier_modal.clear_content()
	_rel_dossier_modal.clear_footer()

	_rel_dossier_modal.add_section_title("Активные модификаторы отношений")
	var mods: Array = dos.get("modifiers", [])
	if mods.is_empty():
		var nl := Label.new()
		nl.text = "Активных модификаторов нет — отношения определяются структурой союзов и строем."
		DesignTokens.apply_ui(nl, 11, "regular", DesignTokens.PAPER_INK_MUTED)
		_rel_dossier_modal.content_vbox.add_child(nl)
	else:
		for m in mods:
			var card := _rel_dossier_modal.make_inset_panel(10, 6)
			_rel_dossier_modal.content_vbox.add_child(card)
			var v := float(m.get("value", 0.0))
			var lb := Label.new()
			lb.text = "%+.1f  |  %s  |  Затухание через %d дн." % [v, str(m.get("label_ru", "")), int(m.get("days_left", 0))]
			DesignTokens.apply_mono(lb, 11, true, Color("#24592C") if v >= 0.0 else DesignTokens.PAPER_SEAL_RED)
			card.add_child(lb)

	_rel_dossier_modal.add_section_title("Журнал реальных поступков (прямые и вторичные реакции)")
	var led: Array = dos.get("ledger", [])
	if led.is_empty():
		var nl2 := Label.new()
		nl2.text = "Журнал событий пуст."
		DesignTokens.apply_ui(nl2, 11, "regular", DesignTokens.PAPER_INK_MUTED)
		_rel_dossier_modal.content_vbox.add_child(nl2)
	else:
		for rec in led:
			var card2 := _rel_dossier_modal.make_inset_panel(10, 5)
			_rel_dossier_modal.content_vbox.add_child(card2)
			var lb2 := Label.new()
			lb2.autowrap_mode = TextServer.AUTOWRAP_WORD
			lb2.text = "День %d  |  %s -> %s  |  %s (масштаб %d)" % [
				int(rec.get("day", 0)), str(rec.get("actor_name", "")),
				str(rec.get("target_name", "")), str(rec.get("label_ru", "")), int(rec.get("magnitude", 100))
			]
			DesignTokens.apply_mono(lb2, 10, false, DesignTokens.PAPER_INK)
			card2.add_child(lb2)

	var cb := Button.new()
	cb.text = "Закрыть досье"
	DesignTokens.style_button(cb, "dossier", 10, 5)
	cb.pressed.connect(func(): _rel_dossier_modal.close_dossier())
	_rel_dossier_modal.footer_hbox.add_child(cb)
	_rel_dossier_modal.open_dossier()
