class_name CountryActionDialog
extends PanelContainer
## Clean Diplomacy & War Declaration Window triggered on left-clicking any foreign country on the map
## (or from the Diplomacy country directory). Supports two-click war declaration with War Goal selection,
## peace treaties, alliances, country unification, colonization, and nuclear strikes.

signal action_completed()
signal peace_conference_requested(target_cid: int)
signal territory_deal_requested(target_cid: int)
signal transfer_aid_requested(target_cid: int)
signal pick_war_goal_region_requested(target_cid: int)

var map_ctrl: WorldMapController = null
var passport_dlg: CountryPassportDialog = null

var _target_cid: int = 0
var _confirm_war_mode: bool = false
var _selected_war_goal: String = "conquest"
var _selected_war_goal_type: int = 0
var _wg_selected_regions: Array[int] = []
var _wg_beneficiary_id: int = 0
var _wg_region_panel: PanelContainer
var _wg_region_hdr: Label
var _wg_regions_box: VBoxContainer
var _wg_pick_map_btn: Button
var _wg_val_lbl: Label
var _wg_confirm_btn: Button
var _wg_region_chks: Dictionary = {}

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
var _btn_transfer_aid: Button
var _top_offset_y: float = 78.0

var _fear_card: PanelContainer
var _ra_card: PanelContainer
var _war_confirm_box: VBoxContainer
var _war_warn_lbl: Label
var _goal_btns: Dictionary = {}

# Fear Scale & Ultimatum Builder UI
var _fear_val_lbl: Label
var _fear_bar: ProgressBar
var _fear_factors_lbl: Label
var _btn_ultimatum: Button
var _ultimatum_mode: bool = false
var _ultimatum_box: VBoxContainer
var _ult_money_pct: int = 0
var _ult_money_btns: Dictionary = {}
var _ult_money_lbl: Label
var _ult_comm_opt: OptionButton
var _ult_comm_pct: int = 0
var _ult_comm_btns: Dictionary = {}
var _ult_regions_box: VBoxContainer
var _ult_selected_regions: Array[int] = []
var _ult_chk_access: CheckBox
var _ult_chk_vassal: CheckBox
var _ult_eval_lbl: Label
var _ult_verdict_lbl: Label
var _ult_send_btn: Button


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


func set_top_offset(y: float) -> void:
	_top_offset_y = maxf(48.0, y)
	_fit_to_viewport()


func _fit_to_viewport() -> void:
	var vp := get_viewport_rect().size
	if vp.x < 100.0 or vp.y < 100.0:
		vp = Vector2(1600, 900)
	var w := minf(446.0, vp.x - 66.0)
	var top_y := _top_offset_y
	var bot_y := minf(top_y + 640.0, vp.y - 48.0)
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

	# ==================== FEAR SCALE CARD (0..100%) ====================
	var fear_card := PanelContainer.new()
	fear_card.add_theme_stylebox_override("panel", DesignTokens.make_recessed_cell(10, 7))
	_fear_card = fear_card
	root.add_child(fear_card)
	var fvb := VBoxContainer.new()
	fvb.add_theme_constant_override("separation", 4)
	fear_card.add_child(fvb)

	var fhdr := HBoxContainer.new()
	fhdr.add_theme_constant_override("separation", 6)
	fvb.add_child(fhdr)

	var ft := Label.new()
	ft.text = "СТРАХ ПЕРЕД ВАМИ"
	ft.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	DesignTokens.apply_display(ft, 11, true, DesignTokens.ACCENT_AMBER)
	fhdr.add_child(ft)

	_fear_val_lbl = Label.new()
	_fear_val_lbl.text = "0% — Бесстрашна"
	DesignTokens.apply_mono(_fear_val_lbl, 11, true, DesignTokens.TEXT_PRIMARY)
	fhdr.add_child(_fear_val_lbl)

	_fear_bar = ProgressBar.new()
	_fear_bar.min_value = 0.0
	_fear_bar.max_value = 100.0
	_fear_bar.value = 0.0
	_fear_bar.show_percentage = false
	_fear_bar.custom_minimum_size = Vector2(0, 10)
	_fear_bar.add_theme_stylebox_override("background", DesignTokens.make_flat(DesignTokens.BG_BASE, DesignTokens.BORDER_GRID, 1, 1, 0, 0))
	fvb.add_child(_fear_bar)

	_fear_factors_lbl = Label.new()
	_fear_factors_lbl.autowrap_mode = TextServer.AUTOWRAP_WORD
	_fear_factors_lbl.custom_minimum_size = Vector2(10, 0)
	_fear_factors_lbl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	DesignTokens.apply_mono(_fear_factors_lbl, 9, false, DesignTokens.TEXT_SECONDARY)
	fvb.add_child(_fear_factors_lbl)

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
	_ra_card = ra_card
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

	_btn_ultimatum = Button.new()
	_btn_ultimatum.text = "УГРОЖАТЬ (УЛЬТИМАТУМ)"
	_btn_ultimatum.icon = IconLibrary.get_icon("sanctions")
	_btn_ultimatum.custom_minimum_size = Vector2(0, 36)
	DesignTokens.style_chamfer_cta(_btn_ultimatum, "amber", 8.0, 12, 5)
	_btn_ultimatum.add_theme_font_size_override("font_size", 12)
	_btn_ultimatum.tooltip_text = "Потребовать деньги, ресурсы, территории или вассалитет под угрозой немедленной войны"
	_btn_ultimatum.pressed.connect(func():
		_set_ultimatum_mode(true)
		AudioSynth.play_click()
	)
	_actions_box.add_child(_btn_ultimatum)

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

	_btn_transfer_aid = Button.new()
	_btn_transfer_aid.text = "Передать ресурсы / Помочь [G]"
	_btn_transfer_aid.icon = IconLibrary.get_icon("transfer_aid")
	_btn_transfer_aid.custom_minimum_size = Vector2(0, 34)
	DesignTokens.style_button(_btn_transfer_aid, "amber", 10, 5)
	DesignTokens.apply_ui(_btn_transfer_aid, 11, "semibold", DesignTokens.TEXT_PRIMARY)
	_btn_transfer_aid.tooltip_text = "Открыть окно точной передачи нефти, ресурсов, оружия или денег (подарок, кредит, бартер)"
	_btn_transfer_aid.pressed.connect(func():
		AudioSynth.play_click()
		transfer_aid_requested.emit(_target_cid)
	)
	_actions_box.add_child(_btn_transfer_aid)

	_btn_territory_deal = Button.new()
	_btn_territory_deal.text = "Передать / Запросить земли (Лассо)"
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

	for wb in [_btn_war, _btn_ultimatum, _btn_peace, _btn_transfer_aid, _btn_territory_deal, _btn_alliance, _btn_mil_access, _btn_unify, _btn_colony, _btn_nuke, _btn_passport]:
		wb.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		wb.clip_text = true
		wb.text_overrun_behavior = TextServer.OVERRUN_TRIM_ELLIPSIS

	# ==================== WAR DECLARATION CONFIRMATION & WAR GOALS ====================
	_war_confirm_box = VBoxContainer.new()
	_war_confirm_box.visible = false
	_war_confirm_box.add_theme_constant_override("separation", 6)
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
		[0, "Завоевание региона", "Передача выбранных областей. Тикающий счёт войны при их удержании.", "wargoal_conquer"],
		[1, "Полная аннексия", "Полное присоединение всей страны (требуется высокий счёт войны).", "wargoal_annex"],
		[2, "Вассализация (марионетка)", "Перевод побеждённого в вассалы с налогом, союзом и правом прохода.", "wargoal_puppet"],
		[3, "Репарации и унижение", "Взыскание казны + ежемесячные выплаты и краткое перемирие.", "wargoal_reparations"],
		[4, "Возврат / освобождение территорий", "Возврат национальных регионов (core) себе или союзнику.", "wargoal_liberate"],
	]
	for gdef in goals:
		var gtype: int = int(gdef[0])
		var gb := Button.new()
		gb.alignment = HORIZONTAL_ALIGNMENT_LEFT
		gb.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
		gb.icon = IconLibrary.get_icon(str(gdef[3]))
		gb.text = "%s\n%s" % [str(gdef[1]), str(gdef[2])]
		gb.add_theme_font_size_override("font_size", 11)
		gb.custom_minimum_size = Vector2(0, 42)
		gb.pressed.connect(func():
			_selected_war_goal_type = gtype
			_wg_selected_regions.clear()
			_update_goal_btn_styles()
			_populate_war_goal_regions()
			_update_war_goal_validation()
			AudioSynth.play_click()
		)
		_war_confirm_box.add_child(gb)
		_goal_btns[gtype] = gb

	_wg_region_panel = PanelContainer.new()
	_wg_region_panel.add_theme_stylebox_override("panel", DesignTokens.make_recessed_cell(8, 6))
	_war_confirm_box.add_child(_wg_region_panel)

	var wgr_vb := VBoxContainer.new()
	wgr_vb.add_theme_constant_override("separation", 4)
	_wg_region_panel.add_child(wgr_vb)

	var wgr_top := HBoxContainer.new()
	wgr_top.add_theme_constant_override("separation", 6)
	wgr_vb.add_child(wgr_top)

	_wg_region_hdr = Label.new()
	_wg_region_hdr.text = "Целевые регионы (до 8):"
	_wg_region_hdr.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	DesignTokens.apply_ui(_wg_region_hdr, 11, "semibold", DesignTokens.TEXT_PRIMARY)
	wgr_top.add_child(_wg_region_hdr)

	_wg_pick_map_btn = Button.new()
	_wg_pick_map_btn.text = "Выбрать на карте"
	_wg_pick_map_btn.icon = IconLibrary.get_icon("wargoal_conquer")
	_wg_pick_map_btn.custom_minimum_size = Vector2(0, 24)
	DesignTokens.style_button(_wg_pick_map_btn, "amber", 8, 2)
	DesignTokens.apply_ui(_wg_pick_map_btn, 10, "semibold", DesignTokens.TEXT_BRIGHT)
	_wg_pick_map_btn.pressed.connect(func():
		if _target_cid > 0:
			pick_war_goal_region_requested.emit(_target_cid)
			AudioSynth.play_click()
	)
	wgr_top.add_child(_wg_pick_map_btn)

	var wgr_scroll := ScrollContainer.new()
	wgr_scroll.custom_minimum_size = Vector2(0, 92)
	wgr_scroll.horizontal_scroll_mode = ScrollContainer.SCROLL_MODE_DISABLED
	wgr_vb.add_child(wgr_scroll)

	_wg_regions_box = VBoxContainer.new()
	_wg_regions_box.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_wg_regions_box.add_theme_constant_override("separation", 2)
	wgr_scroll.add_child(_wg_regions_box)

	_wg_val_lbl = Label.new()
	_wg_val_lbl.autowrap_mode = TextServer.AUTOWRAP_WORD
	DesignTokens.apply_mono(_wg_val_lbl, 10, true, DesignTokens.ACCENT_AMBER)
	_war_confirm_box.add_child(_wg_val_lbl)

	_update_goal_btn_styles()

	var crow := HBoxContainer.new()
	crow.add_theme_constant_override("separation", 8)
	_war_confirm_box.add_child(crow)

	var cancel_b := Button.new()
	cancel_b.text = "Отмена"
	cancel_b.icon = IconLibrary.get_icon("back")
	cancel_b.custom_minimum_size = Vector2(106, 38)
	DesignTokens.style_button(cancel_b, "normal", 10, 6)
	cancel_b.pressed.connect(func():
		if map_ctrl != null and map_ctrl.tool_mode == "pick_war_goal_region":
			map_ctrl.set_tool_mode("select")
		_set_war_confirm_mode(false)
		AudioSynth.play_click()
	)
	crow.add_child(cancel_b)

	_wg_confirm_btn = Button.new()
	_wg_confirm_btn.text = "ПОДТВЕРДИТЬ ВОЙНУ"
	_wg_confirm_btn.icon = IconLibrary.get_icon("military")
	_wg_confirm_btn.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_wg_confirm_btn.custom_minimum_size = Vector2(0, 38)
	DesignTokens.style_chamfer_cta(_wg_confirm_btn, "danger", 9.0, 12, 6)
	_wg_confirm_btn.pressed.connect(_on_confirm_war_goal_pressed)
	crow.add_child(_wg_confirm_btn)

	# ==================== ULTIMATUM (THREAT OF WAR) BUILDER ====================
	_ultimatum_box = VBoxContainer.new()
	_ultimatum_box.visible = false
	_ultimatum_box.add_theme_constant_override("separation", 8)
	root.add_child(_ultimatum_box)

	var uh := Label.new()
	uh.text = "УЛЬТИМАТУМ — УГРОЗА ВОЙНОЙ"
	DesignTokens.apply_display(uh, 13, true, DesignTokens.ACCENT_AMBER)
	_ultimatum_box.add_child(uh)

	# 1. Money tribute selector
	var m_card := PanelContainer.new()
	m_card.add_theme_stylebox_override("panel", DesignTokens.make_recessed_cell(8, 6))
	_ultimatum_box.add_child(m_card)
	var m_vb := VBoxContainer.new()
	m_vb.add_theme_constant_override("separation", 4)
	m_card.add_child(m_vb)
	_ult_money_lbl = Label.new()
	_ult_money_lbl.text = "Дань из казны цели: 0"
	DesignTokens.apply_ui(_ult_money_lbl, 11, "semibold", DesignTokens.TEXT_PRIMARY)
	m_vb.add_child(_ult_money_lbl)
	var m_row := HBoxContainer.new()
	m_row.add_theme_constant_override("separation", 4)
	m_vb.add_child(m_row)
	for pct in [0, 15, 35, 60]:
		var mb := Button.new()
		mb.text = "Нет" if pct == 0 else ("%d%%" % pct)
		mb.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		mb.custom_minimum_size = Vector2(0, 26)
		var p_val: int = pct
		mb.pressed.connect(func():
			_ult_money_pct = p_val
			_update_ultimatum_preview()
			AudioSynth.play_click()
		)
		m_row.add_child(mb)
		_ult_money_btns[pct] = mb

	# 2. Strategic resource tribute selector
	var r_card := PanelContainer.new()
	r_card.add_theme_stylebox_override("panel", DesignTokens.make_recessed_cell(8, 6))
	_ultimatum_box.add_child(r_card)
	var r_vb := VBoxContainer.new()
	r_vb.add_theme_constant_override("separation", 4)
	r_card.add_child(r_vb)
	var r_t := Label.new()
	r_t.text = "Потребовать стратегические ресурсы"
	DesignTokens.apply_ui(r_t, 11, "semibold", DesignTokens.TEXT_PRIMARY)
	r_vb.add_child(r_t)
	var r_row := HBoxContainer.new()
	r_row.add_theme_constant_override("separation", 4)
	r_vb.add_child(r_row)
	_ult_comm_opt = OptionButton.new()
	_ult_comm_opt.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_ult_comm_opt.custom_minimum_size = Vector2(0, 26)
	_ult_comm_opt.add_item("Не требовать", 0)
	_ult_comm_opt.add_item("Топливо (нефть/газ)", 120)
	_ult_comm_opt.add_item("Сталь", 121)
	_ult_comm_opt.add_item("Золото (Au)", 79)
	_ult_comm_opt.add_item("Редкоземельные (РЗМ)", 126)
	_ult_comm_opt.add_item("Вооружения (ВПК)", 127)
	_ult_comm_opt.item_selected.connect(func(_idx: int):
		if _ult_comm_opt.get_selected_id() == 0:
			_ult_comm_pct = 0
		elif _ult_comm_pct == 0:
			_ult_comm_pct = 25
		_update_ultimatum_preview()
	)
	r_row.add_child(_ult_comm_opt)
	for cpct in [25, 50]:
		var cb := Button.new()
		cb.text = "%d%%" % cpct
		cb.custom_minimum_size = Vector2(46, 26)
		var cp_val: int = cpct
		cb.pressed.connect(func():
			if _ult_comm_opt.get_selected_id() == 0:
				_ult_comm_opt.select(1)
			_ult_comm_pct = cp_val
			_update_ultimatum_preview()
			AudioSynth.play_click()
		)
		r_row.add_child(cb)
		_ult_comm_btns[cpct] = cb

	# 3. Territory (regions) checkboxes
	var t_card := PanelContainer.new()
	t_card.add_theme_stylebox_override("panel", DesignTokens.make_recessed_cell(8, 6))
	_ultimatum_box.add_child(t_card)
	var t_vb := VBoxContainer.new()
	t_vb.add_theme_constant_override("separation", 4)
	t_card.add_child(t_vb)
	var t_lbl := Label.new()
	t_lbl.text = "Потребовать передачу территорий (регионы):"
	DesignTokens.apply_ui(t_lbl, 11, "semibold", DesignTokens.TEXT_PRIMARY)
	t_vb.add_child(t_lbl)
	var t_scroll := ScrollContainer.new()
	t_scroll.custom_minimum_size = Vector2(0, 108)
	t_scroll.horizontal_scroll_mode = ScrollContainer.SCROLL_MODE_DISABLED
	t_vb.add_child(t_scroll)
	_ult_regions_box = VBoxContainer.new()
	_ult_regions_box.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_ult_regions_box.add_theme_constant_override("separation", 2)
	t_scroll.add_child(_ult_regions_box)

	# 4. Political concessions
	var p_row := HBoxContainer.new()
	p_row.add_theme_constant_override("separation", 10)
	_ultimatum_box.add_child(p_row)
	_ult_chk_access = CheckBox.new()
	_ult_chk_access.text = "Право прохода войск"
	DesignTokens.apply_ui(_ult_chk_access, 11, "medium", DesignTokens.TEXT_PRIMARY)
	_ult_chk_access.toggled.connect(func(_v: bool): _update_ultimatum_preview())
	p_row.add_child(_ult_chk_access)

	_ult_chk_vassal = CheckBox.new()
	_ult_chk_vassal.text = "Стать вассалом"
	DesignTokens.apply_ui(_ult_chk_vassal, 11, "medium", DesignTokens.ACCENT_AMBER)
	_ult_chk_vassal.toggled.connect(func(_v: bool): _update_ultimatum_preview())
	p_row.add_child(_ult_chk_vassal)

	# 5. Live Fear vs Demand Weight forecast
	var ev_card := PanelContainer.new()
	ev_card.add_theme_stylebox_override("panel", DesignTokens.make_flat_edges(DesignTokens.BG_RECESSED, DesignTokens.ACCENT_AMBER, 3, 1, 1, 1, 1, 8, 6))
	_ultimatum_box.add_child(ev_card)
	var ev_vb := VBoxContainer.new()
	ev_vb.add_theme_constant_override("separation", 3)
	ev_card.add_child(ev_vb)
	_ult_eval_lbl = Label.new()
	_ult_eval_lbl.text = "Страх: 0% | Вес требований: 0 | Шанс уступки: 0%"
	DesignTokens.apply_mono(_ult_eval_lbl, 10, true, DesignTokens.TEXT_PRIMARY)
	ev_vb.add_child(_ult_eval_lbl)
	_ult_verdict_lbl = Label.new()
	_ult_verdict_lbl.autowrap_mode = TextServer.AUTOWRAP_WORD
	_ult_verdict_lbl.custom_minimum_size = Vector2(10, 0)
	_ult_verdict_lbl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	DesignTokens.apply_ui(_ult_verdict_lbl, 10, "regular", DesignTokens.TEXT_SECONDARY)
	ev_vb.add_child(_ult_verdict_lbl)

	# 6. Confirm / Cancel buttons
	var urow := HBoxContainer.new()
	urow.add_theme_constant_override("separation", 8)
	_ultimatum_box.add_child(urow)
	var ucancel := Button.new()
	ucancel.text = "Отмена"
	ucancel.icon = IconLibrary.get_icon("back")
	ucancel.custom_minimum_size = Vector2(100, 38)
	DesignTokens.style_button(ucancel, "normal", 10, 5)
	ucancel.pressed.connect(func():
		_set_ultimatum_mode(false)
		AudioSynth.play_click()
	)
	urow.add_child(ucancel)

	_ult_send_btn = Button.new()
	_ult_send_btn.text = "ПРЕДЪЯВИТЬ УЛЬТИМАТУМ"
	_ult_send_btn.icon = IconLibrary.get_icon("military")
	_ult_send_btn.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_ult_send_btn.custom_minimum_size = Vector2(0, 38)
	DesignTokens.style_chamfer_cta(_ult_send_btn, "danger", 8.0, 12, 5)
	_ult_send_btn.pressed.connect(_on_send_ultimatum_pressed)
	urow.add_child(_ult_send_btn)


func _update_goal_btn_styles() -> void:
	for k in _goal_btns.keys():
		var b: Button = _goal_btns[k]
		DesignTokens.style_button(b, "danger" if int(k) == _selected_war_goal_type else "recessed", 10, 6)


func _populate_war_goal_regions() -> void:
	var needs_regions := (_selected_war_goal_type == 0 or _selected_war_goal_type == 4)
	if _wg_region_panel != null:
		_wg_region_panel.visible = needs_regions
	if _wg_regions_box == null:
		return
	for ch in _wg_regions_box.get_children():
		_wg_regions_box.remove_child(ch)
		ch.queue_free()
	_wg_region_chks.clear()
	if not needs_regions or GameBridge.sim == null or _target_cid <= 0:
		return
	if _wg_region_hdr != null:
		_wg_region_hdr.text = "Целевые регионы противника (до 8):" if _selected_war_goal_type == 0 else "Регионы для освобождения (чужие core):"
	var cands: Array = GameBridge.sim.call("get_war_goal_candidate_regions", GameBridge.player_country_id, _target_cid, _selected_war_goal_type) if GameBridge.sim.has_method("get_war_goal_candidate_regions") else []
	if cands.is_empty():
		var el := Label.new()
		el.text = "Нет подходящих регионов (для этой цели у противника нет чужих национальных земель)." if _selected_war_goal_type == 4 else "У цели нет доступных регионов."
		el.autowrap_mode = TextServer.AUTOWRAP_WORD
		DesignTokens.apply_ui(el, 10, "regular", DesignTokens.TEXT_SECONDARY)
		_wg_regions_box.add_child(el)
		return
	if _wg_selected_regions.is_empty():
		_wg_selected_regions.append(int(cands[0].get("id", 0)))
	for reg in cands:
		var rid := int(reg.get("id", 0))
		var rname := str(reg.get("name", ""))
		if rname.is_empty():
			rname = str(reg.get("city", "Регион #%d" % rid))
		var pop_m := float(reg.get("population", 0)) / 1000000.0
		var cap_tag := " [Столица]" if bool(reg.get("is_capital", false)) else ""
		var core_nm := str(reg.get("core_owner_name", ""))
		var core_tag := (" -> %s" % core_nm) if (_selected_war_goal_type == 4 and core_nm != "") else ""
		var chk := CheckBox.new()
		chk.text = "%s%s%s (%.1f млн)" % [rname, cap_tag, core_tag, pop_m]
		chk.button_pressed = _wg_selected_regions.has(rid)
		DesignTokens.apply_ui(chk, 10, "regular", DesignTokens.ACCENT_AMBER if cap_tag != "" else DesignTokens.TEXT_PRIMARY)
		var cap_rid := rid
		chk.toggled.connect(func(pressed: bool):
			if pressed:
				if not _wg_selected_regions.has(cap_rid):
					if _wg_selected_regions.size() >= 8:
						chk.set_pressed_no_signal(false)
						return
					_wg_selected_regions.append(cap_rid)
			else:
				_wg_selected_regions.erase(cap_rid)
			_update_war_goal_validation()
		)
		_wg_regions_box.add_child(chk)
		_wg_region_chks[rid] = chk


func _update_war_goal_validation() -> void:
	if GameBridge.sim == null or _target_cid <= 0:
		return
	var packed := PackedInt32Array()
	for rid in _wg_selected_regions:
		packed.append(int(rid))
	var val: Dictionary = GameBridge.sim.call("validate_war_goal", GameBridge.player_country_id, _target_cid, _selected_war_goal_type, packed, _wg_beneficiary_id) if GameBridge.sim.has_method("validate_war_goal") else {"valid": true, "required_warscore": 50}
	var is_ok := bool(val.get("valid", false))
	var req_ws := int(val.get("required_warscore", 50))
	_wg_beneficiary_id = int(val.get("beneficiary_id", GameBridge.player_country_id))
	if _wg_val_lbl != null:
		if is_ok:
			var sel_note := (" | Выбрано рег.: %d" % _wg_selected_regions.size()) if (_selected_war_goal_type == 0 or _selected_war_goal_type == 4) else ""
			_wg_val_lbl.text = "Цель валидна | Требуемый счёт войны: %d%%%s" % [req_ws, sel_note]
			_wg_val_lbl.add_theme_color_override("font_color", DesignTokens.ACCENT_GREEN)
		else:
			_wg_val_lbl.text = str(val.get("message", "Невалидная цель войны"))
			_wg_val_lbl.add_theme_color_override("font_color", DesignTokens.ACCENT_RED)
	if _wg_confirm_btn != null:
		_wg_confirm_btn.disabled = not is_ok


func on_map_war_goal_region_picked(rid: int) -> void:
	if rid <= 0 or _target_cid <= 0:
		return
	visible = true
	if not _confirm_war_mode:
		_set_war_confirm_mode(true)
	if _selected_war_goal_type != 0 and _selected_war_goal_type != 4:
		_selected_war_goal_type = 0
		_update_goal_btn_styles()
		_populate_war_goal_regions()
	if _wg_selected_regions.has(rid):
		_wg_selected_regions.erase(rid)
	elif _wg_selected_regions.size() < 8:
		_wg_selected_regions.append(rid)
	if _wg_region_chks.has(rid):
		var chk: CheckBox = _wg_region_chks[rid]
		chk.set_pressed_no_signal(_wg_selected_regions.has(rid))
	_update_war_goal_validation()
	AudioSynth.play_click()


func _on_confirm_war_goal_pressed() -> void:
	if GameBridge.sim == null or _target_cid <= 0:
		return
	if map_ctrl != null and map_ctrl.tool_mode == "pick_war_goal_region":
		map_ctrl.set_tool_mode("select")
	var rids_copy: Array[int] = []
	for rid in _wg_selected_regions:
		rids_copy.append(int(rid))
	GameBridge.submit_command({
		"action": "declare_war_goal",
		"target_id": _target_cid,
		"goal_type": _selected_war_goal_type,
		"target_region_ids": rids_copy,
		"beneficiary_id": _wg_beneficiary_id,
	})
	AudioSynth.play_war_horn()
	_set_war_confirm_mode(false)
	refresh_content()
	action_completed.emit()


func _set_war_confirm_mode(on: bool) -> void:
	_confirm_war_mode = on
	if on:
		_ultimatum_mode = false
		if _ultimatum_box != null:
			_ultimatum_box.visible = false
		_update_goal_btn_styles()
		_populate_war_goal_regions()
		_update_war_goal_validation()
	_actions_box.visible = (not on) and (not _ultimatum_mode)
	_war_confirm_box.visible = on
	if _fear_card != null:
		_fear_card.visible = (not on) and (not _ultimatum_mode)
	if _ra_card != null:
		_ra_card.visible = (not on) and (not _ultimatum_mode)


func _set_ultimatum_mode(on: bool) -> void:
	_ultimatum_mode = on
	if on:
		_confirm_war_mode = false
		if _war_confirm_box != null:
			_war_confirm_box.visible = false
		_populate_ultimatum_builder()
	_actions_box.visible = (not on) and (not _confirm_war_mode)
	if _ultimatum_box != null:
		_ultimatum_box.visible = on
	if _fear_card != null:
		_fear_card.visible = (not on) and (not _confirm_war_mode)
	if _ra_card != null:
		_ra_card.visible = (not on) and (not _confirm_war_mode)


func _populate_ultimatum_builder() -> void:
	_ult_money_pct = 15
	_ult_comm_pct = 0
	if _ult_comm_opt != null:
		_ult_comm_opt.select(0)
	_ult_selected_regions.clear()
	if _ult_chk_access != null:
		_ult_chk_access.button_pressed = false
	if _ult_chk_vassal != null:
		_ult_chk_vassal.button_pressed = false
	if _ult_regions_box != null:
		for ch in _ult_regions_box.get_children():
			ch.queue_free()
		if GameBridge.sim != null and _target_cid > 0:
			var regs: Array = GameBridge.sim.call("get_country_regions", _target_cid)
			regs.sort_custom(func(a: Dictionary, b: Dictionary) -> bool:
				var ca := 1 if bool(a.get("is_capital", false)) else 0
				var cb := 1 if bool(b.get("is_capital", false)) else 0
				if ca != cb:
					return ca < cb
				return int(a.get("population", 0)) < int(b.get("population", 0))
			)
			for reg in regs:
				var rid := int(reg.get("id", 0))
				var rname := str(reg.get("city_name", "Регион #%d" % rid))
				var pop_m := float(reg.get("population", 0)) / 1000000.0
				var cap_tag := " [Столица]" if bool(reg.get("is_capital", false)) else ""
				var chk := CheckBox.new()
				chk.text = "%s%s (%.1f млн)" % [rname, cap_tag, pop_m]
				DesignTokens.apply_ui(chk, 10, "regular", DesignTokens.ACCENT_AMBER if cap_tag != "" else DesignTokens.TEXT_PRIMARY)
				chk.toggled.connect(func(pressed: bool):
					if pressed:
						if not _ult_selected_regions.has(rid):
							_ult_selected_regions.append(rid)
					else:
						_ult_selected_regions.erase(rid)
					_update_ultimatum_preview()
				)
				_ult_regions_box.add_child(chk)
	_update_ultimatum_preview()


func _build_ultimatum_demand_dict() -> Dictionary:
	var money_cents := 0
	var comm_id := _ult_comm_opt.get_selected_id() if _ult_comm_opt != null else 0
	var comm_qty := 0
	if GameBridge.sim != null and _target_cid > 0 and GameBridge.sim.has_method("get_country_economy_snapshot"):
		var eco: Dictionary = GameBridge.sim.call("get_country_economy_snapshot", _target_cid)
		var treas_cents := int(eco.get("treasury_cents", 0))
		if _ult_money_pct > 0 and treas_cents > 0:
			money_cents = int((treas_cents * _ult_money_pct) / 100)
		if comm_id > 0 and _ult_comm_pct > 0:
			for st in eco.get("core_stocks", []):
				if int(st.get("id", 0)) == comm_id:
					var stk_raw := int(st.get("stock_raw", int(float(st.get("stock", 0.0)) * 100.0)))
					comm_qty = int((stk_raw * _ult_comm_pct) / 100)
					break
	var regs_copy: Array = []
	for rid in _ult_selected_regions:
		regs_copy.append(rid)
	return {
		"money_cents": money_cents,
		"commodity_id": comm_id,
		"commodity_qty": comm_qty,
		"region_ids": regs_copy,
		"mil_access": _ult_chk_access.button_pressed if _ult_chk_access != null else false,
		"vassalize": _ult_chk_vassal.button_pressed if _ult_chk_vassal != null else false,
	}


func _update_ultimatum_preview() -> void:
	if GameBridge.sim == null or _target_cid <= 0:
		return
	for k in _ult_money_btns.keys():
		var b: Button = _ult_money_btns[k]
		DesignTokens.style_button(b, "amber" if int(k) == _ult_money_pct else "recessed", 6, 3)
	for k in _ult_comm_btns.keys():
		var b: Button = _ult_comm_btns[k]
		DesignTokens.style_button(b, "amber" if (int(k) == _ult_comm_pct and _ult_comm_opt.get_selected_id() > 0) else "recessed", 6, 3)
	var dem := _build_ultimatum_demand_dict()
	var money_val := float(dem.get("money_cents", 0)) / 100.0
	if _ult_money_lbl != null:
		_ult_money_lbl.text = "Дань из казны цели: %.0f (%d%%)" % [money_val, _ult_money_pct]
	if GameBridge.sim.has_method("evaluate_ultimatum"):
		var ev: Dictionary = GameBridge.sim.call("evaluate_ultimatum", GameBridge.player_country_id, _target_cid, dem)
		var valid := bool(ev.get("valid", false))
		var fear := int(ev.get("fear", 0))
		var w := int(ev.get("demand_weight", 0))
		var ch := int(ev.get("acceptance_chance", 0))
		var will_acc := bool(ev.get("will_accept", false))
		if _ult_eval_lbl != null:
			_ult_eval_lbl.text = "Страх: %d%% | Вес требований: %d | Шанс уступки: %d%%" % [fear, w, ch]
			_ult_eval_lbl.add_theme_color_override("font_color", DesignTokens.ACCENT_GREEN if will_acc else DesignTokens.ACCENT_RED)
		if _ult_verdict_lbl != null:
			_ult_verdict_lbl.text = str(ev.get("verdict_ru", ""))
		if _ult_send_btn != null:
			_ult_send_btn.disabled = not valid


func _on_send_ultimatum_pressed() -> void:
	if GameBridge.sim == null or _target_cid <= 0:
		return
	var dem := _build_ultimatum_demand_dict()
	GameBridge.submit_command({
		"action": "issue_ultimatum",
		"target_id": _target_cid,
		"demand": dem,
	})
	AudioSynth.play_confirm()
	_set_ultimatum_mode(false)
	refresh_content()
	action_completed.emit()


func open_for_country(cid: int, direct_war_confirm: bool = false) -> void:
	if GameBridge.sim == null or cid <= 0 or cid == GameBridge.player_country_id:
		visible = false
		return
	_target_cid = cid
	_selected_war_goal = "conquest"
	_selected_war_goal_type = 0
	_wg_selected_regions.clear()
	_wg_beneficiary_id = GameBridge.player_country_id
	_ultimatum_mode = false
	if _ultimatum_box != null:
		_ultimatum_box.visible = false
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
	var has_cflag := bool(tc.get("has_custom_flag", false))
	_flag_rect.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
	_flag_rect.texture = FlagGenerator.get_flag_texture_from_dict(tc, 96, 64, true)
	var emb_raw := str(tc.get("flag_emblem", "none"))
	var emb := "eagle" if (not has_cflag and iso == "RUS" and (emb_raw == "" or emb_raw == "none")) else (emb_raw if emb_raw != "" and emb_raw != "none" else "shield")
	_emblem_rect.texture = FlagGenerator.get_emblem_texture(
		emb, 44,
		str(tc.get("flag_emblem_color", "#FACC15")),
		bool(tc.get("flag_emblem_outline", true))
	)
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
		_relation_badge.add_theme_color_override("font_color", DesignTokens.TEXT_BRIGHT)
		_relation_panel.add_theme_stylebox_override("panel", DesignTokens.make_flat(DesignTokens.BG_RED_DIM, DesignTokens.ACCENT_RED, 1, 1, 8, 2))
	elif is_my_colony:
		_relation_badge.text = "Ваша колония"
		_relation_badge.add_theme_color_override("font_color", DesignTokens.ACCENT_AMBER)
		_relation_panel.add_theme_stylebox_override("panel", DesignTokens.make_flat(DesignTokens.BG_AMBER_DIM, DesignTokens.ACCENT_AMBER, 1, 1, 8, 2))
	elif is_ally:
		_relation_badge.text = "Союзное государство"
		_relation_badge.add_theme_color_override("font_color", DesignTokens.TEXT_BRIGHT)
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
	var res_mp := int(tc.get("manpower", 0))
	_army_val.text = "%s (%d див.) | Резерв: %s" % [IconLibrary.format_pop_short(apers), ucnt, IconLibrary.format_pop_short(res_mp)]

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
		_wars_lbl.add_theme_color_override("font_color", DesignTokens.ACCENT_GREEN)
	else:
		var wnames: Array[String] = []
		for w in wdetails:
			wnames.append(str(w.get("name", "")))
		_wars_lbl.text = "Текущие войны: " + ", ".join(wnames)
		_wars_lbl.add_theme_color_override("font_color", DesignTokens.ACCENT_RED)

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
	if _btn_transfer_aid != null:
		_btn_transfer_aid.visible = not at_war
		_btn_transfer_aid.disabled = at_war
		_btn_transfer_aid.text = "Передать ресурсы / Помочь [%s]" % KeybindManager.get_badge("ui_transfer_aid")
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

	# Refresh Fear Scale Card (0..100%) & Ultimatum button state
	if _fear_bar != null and GameBridge.sim.has_method("get_country_fear_profile"):
		var fp: Dictionary = GameBridge.sim.call("get_country_fear_profile", GameBridge.player_country_id, _target_cid)
		var fscore := int(fp.get("fear", 0))
		var flbl := str(fp.get("label_ru", "Бесстрашна"))
		var fcd := int(fp.get("cooldown_days", 0))
		_fear_bar.value = float(fscore)
		var fcol := DesignTokens.ACCENT_RED if fscore >= 70 else (DesignTokens.ACCENT_AMBER if fscore >= 45 else (DesignTokens.ACCENT_BLUE if fscore >= 20 else DesignTokens.TEXT_SECONDARY))
		_fear_bar.add_theme_stylebox_override("fill", DesignTokens.make_flat(fcol, fcol, 1, 0, 0, 0))
		_fear_val_lbl.text = "%d%% — %s" % [fscore, flbl]
		_fear_val_lbl.add_theme_color_override("font_color", fcol)
		var fparts: Array[String] = []
		for fac in fp.get("factors", []):
			var dval := int(fac.get("delta", 0))
			fparts.append("%s %s%d" % [str(fac.get("label", "")), "+" if dval > 0 else "", dval])
		_fear_factors_lbl.text = " | ".join(fparts) if not fparts.is_empty() else "Нет значимых факторов страха."
		if _btn_ultimatum != null:
			var ult_ally := bool(tc.get("ally_with_player", false))
			_btn_ultimatum.visible = not at_war
			_btn_ultimatum.disabled = ult_ally or fcd > 0
			_btn_ultimatum.text = ("УГРОЖАТЬ (кулдаун %d дн.)" % fcd) if fcd > 0 else "УГРОЖАТЬ (УЛЬТИМАТУМ)"
			if _ultimatum_mode:
				_update_ultimatum_preview()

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
	var req_human := bool(ev.get("requires_human_consent", false))
	var summary := str(ev.get("summary", ""))
	GameBridge.submit_command({
		"action": "diplomacy",
		"target_id": _target_cid,
		"diplo_type": dtype,
		"extra": extra,
	})
	if req_human:
		_show_diplomatic_reply(cname, true, summary if summary != "" else "Предложение направлено игроку — ожидание его решения")
		AudioSynth.play_confirm()
	else:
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
	var tx := float(tc.get("cap_x", 0.0))
	var ty := float(tc.get("cap_y", 0.0))
	if GameBridge.sim.has_method("get_nuke_launch_preview"):
		var nprev: Dictionary = GameBridge.sim.call("get_nuke_launch_preview", GameBridge.player_country_id, tx, ty, use_strat)
		if not bool(nprev.get("valid", false)):
			var nreason := str(nprev.get("reason", "Ядерный удар недоступен."))
			_show_diplomatic_reply(str(tc.get("name", "Цель")), false, nreason)
			AudioSynth.play_diplo_reject()
			return
	GameBridge.submit_command({
		"action": "nuke_strike",
		"x": tx,
		"y": ty,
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
			DesignTokens.apply_mono(lb, 11, true, DesignTokens.ACCENT_GREEN.darkened(0.35) if v >= 0.0 else DesignTokens.PAPER_SEAL_RED)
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


func close_submodals() -> bool:
	if _rel_dossier_modal != null and _rel_dossier_modal.visible:
		_rel_dossier_modal.close_dossier()
		return true
	return false
