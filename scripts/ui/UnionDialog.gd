class_name UnionDialog
extends PanelContainer
## Compact Digital HQ "Союзы" Window:
## - Create & customize custom Unions / Alliances (name, short tag, waving flag & coat of arms,
##   adopted official language from world languages or custom, shared currency with trade effect).
## - Invite, join, leave, kick, transfer leadership, dissolve; strict leader-only edit enforcement.

signal dialog_closed()

const FLAG_WAVE_SHADER := preload("res://shaders/flag_wave.gdshader")

const WORLD_LANGUAGES: Array = [
	"Русский", "Английский", "Китайский", "Испанский", "Французский",
	"Немецкий", "Арабский", "Португальский", "Японский", "Корейский",
	"Хинди", "Турецкий", "Итальянский", "Польский", "Персидский",
	"Украинский", "Казахский", "Индонезийский", "Вьетнамский",
	"Греческий", "Шведский", "Свой язык...",
]

const CURRENCY_PRESETS: Array = [
	{"label": "Без общей валюты (нац. валюты)", "name": "", "code": ""},
	{"label": "Евро (EUR)", "name": "Евро", "code": "EUR"},
	{"label": "Золотой стандарт (Зол.)", "name": "Золотой стандарт", "code": "Зол."},
	{"label": "Союзный кредит (СКР)", "name": "Союзный кредит", "code": "СКР"},
	{"label": "Доллар союза (USD)", "name": "Доллар союза", "code": "USD"},
	{"label": "Рубль союза (RUB)", "name": "Рубль союза", "code": "RUB"},
	{"label": "Юань союза (CNY)", "name": "Юань союза", "code": "CNY"},
	{"label": "Своя валюта...", "name": "__custom__", "code": "__custom__"},
]

var _selected_union_id: int = 0
var _creating_new: bool = false
var _dirty_editor: bool = false
var _last_list_sig: String = ""
var _invite_country_ids: Array[int] = []

var _unions_list_box: VBoxContainer
var _new_union_btn: Button
var _feedback_lbl: Label

# Right detail / editor widgets
var _flag_preview: TextureRect
var _hdr_title_lbl: Label
var _hdr_role_lbl: Label
var _hdr_bonus_lbl: Label

var _name_edit: LineEdit
var _tag_edit: LineEdit
var _lang_opt: OptionButton
var _lang_custom_edit: LineEdit
var _cur_opt: OptionButton
var _cur_custom_row: HBoxContainer
var _cur_name_edit: LineEdit
var _cur_code_edit: LineEdit

var _layout_opt: OptionButton
var _c1_btn: ColorPickerButton
var _c2_btn: ColorPickerButton
var _c3_btn: ColorPickerButton
var _accent_col_btn: ColorPickerButton
var _emblem_opt: OptionButton
var _emblem_col_btn: ColorPickerButton
var _emblem_outline_chk: CheckBox
var _emblem_scale_slider: HSlider
var _emblem_scale_lbl: Label
var _emblem_pos_opt: OptionButton
var _swatch_btns: Array[Button] = []

var _save_create_btn: Button
var _leader_hint_lbl: Label

var _mgmt_section: VBoxContainer
var _invite_row: HBoxContainer
var _invite_opt: OptionButton
var _invite_btn: Button
var _members_box: VBoxContainer
var _join_btn: Button
var _leave_btn: Button
var _dissolve_btn: Button


func _ready() -> void:
	visible = false
	z_index = 24
	mouse_filter = Control.MOUSE_FILTER_STOP
	set_anchors_and_offsets_preset(Control.PRESET_CENTER)
	add_theme_stylebox_override("panel", DesignTokens.make_backdrop_frame(16, 14))
	DesignTokens.attach_glass_blur(self, 0.89, 2.0, DesignTokens.BORDER_HOVER, true)
	DesignTokens.attach_corner_ticks(self, DesignTokens.ACCENT_AMBER, 11.0, 1.5)
	_build_ui()
	get_viewport().size_changed.connect(_fit_to_viewport)
	_fit_to_viewport()
	GameBridge.un_action_feedback.connect(_on_un_feedback)
	GameBridge.diplo_action_feedback.connect(_on_diplo_feedback)
	GameBridge.state_updated.connect(_on_state_updated)


func _fit_to_viewport() -> void:
	var vp := get_viewport_rect().size
	if vp.x < 100.0 or vp.y < 100.0:
		vp = Vector2(1600, 900)
	var w := minf(980.0, vp.x - 40.0)
	var h := minf(680.0, vp.y - 46.0)
	offset_left = -w * 0.5
	offset_right = w * 0.5
	offset_top = -h * 0.5
	offset_bottom = h * 0.5


func open_dialog(focus_union_id: int = 0) -> void:
	if GameBridge.sim == null or not GameBridge.sim.call("is_initialized"):
		return
	_dirty_editor = false
	_last_list_sig = ""
	if _feedback_lbl != null:
		_feedback_lbl.visible = false
	var me: Dictionary = GameBridge.sim.call("get_country_info", GameBridge.player_country_id)
	var my_aid := int(me.get("alliance_id", 0))
	if focus_union_id > 0:
		_selected_union_id = focus_union_id
		_creating_new = false
	elif my_aid > 0:
		_selected_union_id = my_aid
		_creating_new = false
	else:
		var als: Array = GameBridge.sim.call("get_alliances_list")
		if not als.is_empty():
			_selected_union_id = int(als[0].get("id", 0))
			_creating_new = false
		else:
			_selected_union_id = 0
			_creating_new = true
	_fit_to_viewport()
	visible = true
	move_to_front()
	refresh_all(true)


func close_dialog() -> void:
	visible = false
	dialog_closed.emit()


func _on_un_feedback(ok: bool, msg: String) -> void:
	if not visible:
		return
	_show_feedback(msg, ok)
	_dirty_editor = false
	_last_list_sig = ""
	refresh_all(true)


func _on_diplo_feedback(ok: bool, msg: String, dtype: String, _tid: int) -> void:
	if not visible:
		return
	if dtype in ["invite_alliance", "join_alliance", "leave_alliance"]:
		_show_feedback(msg, ok)
		_last_list_sig = ""
		refresh_all(false)


func _on_state_updated() -> void:
	if visible:
		refresh_all(false)


func _show_feedback(msg: String, ok: bool) -> void:
	if _feedback_lbl == null:
		return
	_feedback_lbl.text = msg
	_feedback_lbl.add_theme_color_override("font_color", DesignTokens.ACCENT_GREEN if ok else DesignTokens.ACCENT_RED)
	_feedback_lbl.visible = (msg != "")


func _build_ui() -> void:
	var root := VBoxContainer.new()
	root.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	root.size_flags_vertical = Control.SIZE_EXPAND_FILL
	root.add_theme_constant_override("separation", 9)
	add_child(root)

	# Header
	var hdr_plate := PanelContainer.new()
	hdr_plate.add_theme_stylebox_override("panel", DesignTokens.make_backdrop_frame(10, 6))
	DesignTokens.attach_chamfer_header(hdr_plate, DesignTokens.BG_RECESSED, DesignTokens.BORDER_HOVER, 10.0)
	root.add_child(hdr_plate)

	var hdr := HBoxContainer.new()
	hdr.add_theme_constant_override("separation", 8)
	hdr_plate.add_child(hdr)

	var ic := TextureRect.new()
	ic.texture = IconLibrary.get_icon("union")
	ic.custom_minimum_size = Vector2(20, 20)
	ic.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
	ic.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
	ic.modulate = DesignTokens.ACCENT_AMBER
	hdr.add_child(ic)

	var title := Label.new()
	title.text = "СОЮЗЫ И МЕЖГОСУДАРСТВЕННЫЕ БЛОКИ"
	title.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	DesignTokens.apply_display(title, 15, true, DesignTokens.ACCENT_AMBER)
	hdr.add_child(title)

	var close_b := Button.new()
	close_b.text = "Закрыть"
	close_b.icon = IconLibrary.get_icon("close")
	DesignTokens.style_button(close_b, "recessed", 8, 4)
	close_b.pressed.connect(func():
		close_dialog()
		AudioSynth.play_click()
	)
	hdr.add_child(close_b)

	_feedback_lbl = Label.new()
	_feedback_lbl.visible = false
	_feedback_lbl.autowrap_mode = TextServer.AUTOWRAP_WORD
	DesignTokens.apply_ui(_feedback_lbl, 11, "semibold", DesignTokens.ACCENT_GREEN)
	root.add_child(_feedback_lbl)

	# Body split: Left (Unions directory) | Right (Selected / Create Union)
	var body := HBoxContainer.new()
	body.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	body.size_flags_vertical = Control.SIZE_EXPAND_FILL
	body.add_theme_constant_override("separation", 12)
	root.add_child(body)

	# LEFT COLUMN
	var left_col := VBoxContainer.new()
	left_col.custom_minimum_size = Vector2(280, 0)
	left_col.size_flags_vertical = Control.SIZE_EXPAND_FILL
	left_col.add_theme_constant_override("separation", 7)
	body.add_child(left_col)

	_new_union_btn = Button.new()
	_new_union_btn.text = "Создать свой союз"
	_new_union_btn.icon = IconLibrary.get_icon("plus")
	_new_union_btn.custom_minimum_size = Vector2(0, 34)
	DesignTokens.style_chamfer_cta(_new_union_btn, "amber", 8.0, 10, 5)
	_new_union_btn.pressed.connect(func():
		_enter_create_mode()
		AudioSynth.play_click()
	)
	left_col.add_child(_new_union_btn)

	var lhdr := Label.new()
	lhdr.text = "ДЕЙСТВУЮЩИЕ СОЮЗЫ МИРА"
	DesignTokens.apply_display(lhdr, 10, true, DesignTokens.TEXT_SECONDARY)
	left_col.add_child(lhdr)

	var lframe := PanelContainer.new()
	lframe.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	lframe.size_flags_vertical = Control.SIZE_EXPAND_FILL
	lframe.add_theme_stylebox_override("panel", DesignTokens.make_recessed_cell(6, 6))
	left_col.add_child(lframe)

	var lscroll := ScrollContainer.new()
	lscroll.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	lscroll.size_flags_vertical = Control.SIZE_EXPAND_FILL
	lscroll.horizontal_scroll_mode = ScrollContainer.SCROLL_MODE_DISABLED
	lframe.add_child(lscroll)

	_unions_list_box = VBoxContainer.new()
	_unions_list_box.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_unions_list_box.add_theme_constant_override("separation", 5)
	lscroll.add_child(_unions_list_box)

	# RIGHT COLUMN
	var rscroll := ScrollContainer.new()
	rscroll.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	rscroll.size_flags_vertical = Control.SIZE_EXPAND_FILL
	rscroll.horizontal_scroll_mode = ScrollContainer.SCROLL_MODE_DISABLED
	body.add_child(rscroll)

	var right_vb := VBoxContainer.new()
	right_vb.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	right_vb.add_theme_constant_override("separation", 8)
	rscroll.add_child(right_vb)

	# Top preview banner with GPU waving union flag
	var prev_card := PanelContainer.new()
	prev_card.add_theme_stylebox_override("panel", DesignTokens.make_recessed_cell(10, 8))
	right_vb.add_child(prev_card)

	var prev_hb := HBoxContainer.new()
	prev_hb.add_theme_constant_override("separation", 12)
	prev_hb.alignment = BoxContainer.ALIGNMENT_CENTER
	prev_card.add_child(prev_hb)

	_flag_preview = TextureRect.new()
	_flag_preview.custom_minimum_size = Vector2(156, 104)
	_flag_preview.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
	_flag_preview.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
	_flag_preview.texture_filter = CanvasItem.TEXTURE_FILTER_LINEAR
	var wf_mat := ShaderMaterial.new()
	wf_mat.shader = FLAG_WAVE_SHADER
	wf_mat.set_shader_parameter("wave_speed", 2.8)
	wf_mat.set_shader_parameter("wave_amp", 0.052)
	wf_mat.set_shader_parameter("shade_strength", 0.28)
	wf_mat.set_shader_parameter("show_hoist_pole", 1.0)
	_flag_preview.material = wf_mat
	prev_hb.add_child(_flag_preview)

	var prev_info := VBoxContainer.new()
	prev_info.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	prev_info.add_theme_constant_override("separation", 4)
	prev_hb.add_child(prev_info)

	_hdr_title_lbl = DesignTokens.make_ellipsis_label("СОЮЗ", 15, DesignTokens.TEXT_BRIGHT, false, "semibold")
	DesignTokens.apply_display(_hdr_title_lbl, 15, true, DesignTokens.TEXT_BRIGHT)
	prev_info.add_child(_hdr_title_lbl)

	_hdr_role_lbl = Label.new()
	_hdr_role_lbl.autowrap_mode = TextServer.AUTOWRAP_WORD
	DesignTokens.apply_ui(_hdr_role_lbl, 11, "medium", DesignTokens.ACCENT_AMBER)
	prev_info.add_child(_hdr_role_lbl)

	_hdr_bonus_lbl = Label.new()
	_hdr_bonus_lbl.autowrap_mode = TextServer.AUTOWRAP_WORD
	DesignTokens.apply_ui(_hdr_bonus_lbl, 10, "regular", DesignTokens.TEXT_SECONDARY)
	prev_info.add_child(_hdr_bonus_lbl)

	# Identity, Language & Shared Currency Card
	var id_card := PanelContainer.new()
	id_card.add_theme_stylebox_override("panel", DesignTokens.make_flat(DesignTokens.BG_ELEVATED, DesignTokens.BORDER_GRID, 1, 1, 10, 8))
	right_vb.add_child(id_card)

	var id_vb := VBoxContainer.new()
	id_vb.add_theme_constant_override("separation", 6)
	id_card.add_child(id_vb)

	var sh1 := Label.new()
	sh1.text = "НАЗВАНИЕ, ПРИНЯТЫЙ ЯЗЫК И ОБЩАЯ ВАЛЮТА"
	DesignTokens.apply_display(sh1, 10, true, DesignTokens.ACCENT_AMBER)
	id_vb.add_child(sh1)

	var nt_row := HBoxContainer.new()
	nt_row.add_theme_constant_override("separation", 6)
	id_vb.add_child(nt_row)
	var nl := Label.new(); nl.text = "Название:"; nl.custom_minimum_size = Vector2(96, 0)
	DesignTokens.apply_ui(nl, 11, "regular", DesignTokens.TEXT_PRIMARY)
	nt_row.add_child(nl)
	_name_edit = LineEdit.new()
	_name_edit.placeholder_text = "Например: Евразийский Союз"
	_name_edit.max_length = 40
	_name_edit.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_name_edit.text_changed.connect(func(_t): _dirty_editor = true; _update_live_preview())
	nt_row.add_child(_name_edit)

	var tl := Label.new(); tl.text = "Тег:"; DesignTokens.apply_ui(tl, 11, "regular", DesignTokens.TEXT_PRIMARY)
	nt_row.add_child(tl)
	_tag_edit = LineEdit.new()
	_tag_edit.placeholder_text = "ЕАЭС"
	_tag_edit.max_length = 8
	_tag_edit.custom_minimum_size = Vector2(88, 0)
	_tag_edit.text_changed.connect(func(_t): _dirty_editor = true; _update_live_preview())
	nt_row.add_child(_tag_edit)

	# Language row
	var lang_row := HBoxContainer.new()
	lang_row.add_theme_constant_override("separation", 6)
	id_vb.add_child(lang_row)
	var ll := Label.new(); ll.text = "Язык союза:"; ll.custom_minimum_size = Vector2(96, 0)
	DesignTokens.apply_ui(ll, 11, "regular", DesignTokens.TEXT_PRIMARY)
	lang_row.add_child(ll)
	_lang_opt = OptionButton.new()
	_lang_opt.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	for ln in WORLD_LANGUAGES:
		_lang_opt.add_item(str(ln))
	_lang_opt.item_selected.connect(func(_idx: int):
		_dirty_editor = true
		_sync_custom_input_visibility()
		_update_live_preview()
	)
	lang_row.add_child(_lang_opt)
	_lang_custom_edit = LineEdit.new()
	_lang_custom_edit.placeholder_text = "Введите свой язык..."
	_lang_custom_edit.max_length = 28
	_lang_custom_edit.custom_minimum_size = Vector2(180, 0)
	_lang_custom_edit.visible = false
	_lang_custom_edit.text_changed.connect(func(_t): _dirty_editor = true; _update_live_preview())
	lang_row.add_child(_lang_custom_edit)

	# Shared currency row
	var cur_row := HBoxContainer.new()
	cur_row.add_theme_constant_override("separation", 6)
	id_vb.add_child(cur_row)
	var cl := Label.new(); cl.text = "Общая валюта:"; cl.custom_minimum_size = Vector2(96, 0)
	DesignTokens.apply_ui(cl, 11, "regular", DesignTokens.TEXT_PRIMARY)
	cur_row.add_child(cl)
	_cur_opt = OptionButton.new()
	_cur_opt.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	for cp in CURRENCY_PRESETS:
		_cur_opt.add_item(str(cp["label"]))
	_cur_opt.item_selected.connect(func(_idx: int):
		_dirty_editor = true
		_sync_custom_input_visibility()
		_update_live_preview()
	)
	cur_row.add_child(_cur_opt)

	_cur_custom_row = HBoxContainer.new()
	_cur_custom_row.add_theme_constant_override("separation", 6)
	_cur_custom_row.visible = false
	id_vb.add_child(_cur_custom_row)
	var ccl := Label.new(); ccl.text = "Своя валюта:"; ccl.custom_minimum_size = Vector2(96, 0)
	DesignTokens.apply_ui(ccl, 11, "regular", DesignTokens.TEXT_SECONDARY)
	_cur_custom_row.add_child(ccl)
	_cur_name_edit = LineEdit.new()
	_cur_name_edit.placeholder_text = "Название (напр. Золотой Талер)"
	_cur_name_edit.max_length = 28
	_cur_name_edit.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_cur_name_edit.text_changed.connect(func(_t): _dirty_editor = true; _update_live_preview())
	_cur_custom_row.add_child(_cur_name_edit)
	_cur_code_edit = LineEdit.new()
	_cur_code_edit.placeholder_text = "Код (EUR / Зол.)"
	_cur_code_edit.max_length = 8
	_cur_code_edit.custom_minimum_size = Vector2(112, 0)
	_cur_code_edit.text_changed.connect(func(_t): _dirty_editor = true; _update_live_preview())
	_cur_custom_row.add_child(_cur_code_edit)

	# Flag & Emblem Constructor Card
	var fl_card := PanelContainer.new()
	fl_card.add_theme_stylebox_override("panel", DesignTokens.make_flat(DesignTokens.BG_ELEVATED, DesignTokens.BORDER_GRID, 1, 1, 10, 8))
	right_vb.add_child(fl_card)

	var fl_vb := VBoxContainer.new()
	fl_vb.add_theme_constant_override("separation", 6)
	fl_card.add_child(fl_vb)

	var sh2 := Label.new()
	sh2.text = "КОНСТРУКТОР ФЛАГА И ГЕРБА СОЮЗА"
	DesignTokens.apply_display(sh2, 10, true, DesignTokens.ACCENT_GREEN)
	fl_vb.add_child(sh2)

	var pat_row := HBoxContainer.new()
	pat_row.add_theme_constant_override("separation", 6)
	fl_vb.add_child(pat_row)
	var pl := Label.new(); pl.text = "Шаблон флага:"; pl.custom_minimum_size = Vector2(96, 0)
	DesignTokens.apply_ui(pl, 11, "regular", DesignTokens.TEXT_PRIMARY)
	pat_row.add_child(pl)
	_layout_opt = OptionButton.new()
	_layout_opt.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	for ld in FlagGenerator.FLAG_LAYOUTS:
		_layout_opt.add_item(str(ld["name"]))
	_layout_opt.item_selected.connect(func(_i): _dirty_editor = true; _update_live_preview())
	pat_row.add_child(_layout_opt)

	var fcol_row := HBoxContainer.new()
	fcol_row.add_theme_constant_override("separation", 6)
	fl_vb.add_child(fcol_row)
	var fcl := Label.new(); fcl.text = "Цвета флага:"; fcl.custom_minimum_size = Vector2(96, 0)
	DesignTokens.apply_ui(fcl, 11, "regular", DesignTokens.TEXT_PRIMARY)
	fcol_row.add_child(fcl)
	_c1_btn = ColorPickerButton.new(); _c1_btn.custom_minimum_size = Vector2(56, 26); _c1_btn.color = Color("#1E3A8A"); _c1_btn.tooltip_text = "Цвет полотна 1"
	_c2_btn = ColorPickerButton.new(); _c2_btn.custom_minimum_size = Vector2(56, 26); _c2_btn.color = Color("#FACC15"); _c2_btn.tooltip_text = "Цвет полотна 2"
	_c3_btn = ColorPickerButton.new(); _c3_btn.custom_minimum_size = Vector2(56, 26); _c3_btn.color = Color("#0F172A"); _c3_btn.tooltip_text = "Цвет полотна 3"
	_accent_col_btn = ColorPickerButton.new(); _accent_col_btn.custom_minimum_size = Vector2(72, 26); _accent_col_btn.color = Color("#3B82F6"); _accent_col_btn.tooltip_text = "Цвет союза в списках"
	for b in [_c1_btn, _c2_btn, _c3_btn, _accent_col_btn]:
		b.color_changed.connect(func(_c): _dirty_editor = true; _update_live_preview())
		fcol_row.add_child(b)

	var emb_row := HBoxContainer.new()
	emb_row.add_theme_constant_override("separation", 6)
	fl_vb.add_child(emb_row)
	var el := Label.new(); el.text = "Герб союза:"; el.custom_minimum_size = Vector2(96, 0)
	DesignTokens.apply_ui(el, 11, "regular", DesignTokens.TEXT_PRIMARY)
	emb_row.add_child(el)
	_emblem_opt = OptionButton.new()
	_emblem_opt.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	for ed in FlagGenerator.EMBLEM_CATALOG:
		_emblem_opt.add_item(str(ed["name"]))
	_emblem_opt.item_selected.connect(func(_i): _dirty_editor = true; _update_live_preview())
	emb_row.add_child(_emblem_opt)

	var ecol_row := HBoxContainer.new()
	ecol_row.add_theme_constant_override("separation", 5)
	fl_vb.add_child(ecol_row)
	var ecl := Label.new(); ecl.text = "Цвет герба:"; ecl.custom_minimum_size = Vector2(96, 0)
	DesignTokens.apply_ui(ecl, 11, "regular", DesignTokens.TEXT_PRIMARY)
	ecol_row.add_child(ecl)
	_emblem_col_btn = ColorPickerButton.new()
	_emblem_col_btn.custom_minimum_size = Vector2(54, 24)
	_emblem_col_btn.color = Color("#FACC15")
	_emblem_col_btn.color_changed.connect(func(_c): _dirty_editor = true; _update_live_preview())
	ecol_row.add_child(_emblem_col_btn)
	_emblem_outline_chk = CheckBox.new()
	_emblem_outline_chk.text = "Контур"
	_emblem_outline_chk.button_pressed = true
	DesignTokens.apply_ui(_emblem_outline_chk, 10, "medium", DesignTokens.TEXT_PRIMARY)
	_emblem_outline_chk.toggled.connect(func(_on): _dirty_editor = true; _update_live_preview())
	ecol_row.add_child(_emblem_outline_chk)

	for sw in FlagGenerator.EMBLEM_PALETTE:
		var sc := Color.from_string(str(sw[0]), Color.GOLD)
		var sb := Button.new()
		sb.custom_minimum_size = Vector2(22, 20)
		sb.tooltip_text = str(sw[1])
		sb.add_theme_stylebox_override("normal", DesignTokens.make_flat(sc, DesignTokens.BORDER_HOVER, 1, 1, 1, 1))
		sb.add_theme_stylebox_override("hover", DesignTokens.make_flat(sc.lightened(0.12), DesignTokens.ACCENT_AMBER, 1, 1, 1, 1))
		sb.pressed.connect(func():
			if not _emblem_col_btn.disabled:
				_emblem_col_btn.color = sc
				_dirty_editor = true
				_update_live_preview()
				AudioSynth.play_click()
		)
		ecol_row.add_child(sb)
		_swatch_btns.append(sb)

	var ep_row := HBoxContainer.new()
	ep_row.add_theme_constant_override("separation", 6)
	fl_vb.add_child(ep_row)
	var scl := Label.new(); scl.text = "Масштаб / поз.:"; scl.custom_minimum_size = Vector2(96, 0)
	DesignTokens.apply_ui(scl, 11, "regular", DesignTokens.TEXT_PRIMARY)
	ep_row.add_child(scl)
	_emblem_scale_slider = HSlider.new()
	_emblem_scale_slider.min_value = 0.50
	_emblem_scale_slider.max_value = 1.65
	_emblem_scale_slider.step = 0.05
	_emblem_scale_slider.value = 1.0
	_emblem_scale_slider.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_emblem_scale_slider.value_changed.connect(func(v: float):
		_emblem_scale_lbl.text = "%d%%" % int(round(v * 100.0))
		_dirty_editor = true
		_update_live_preview()
	)
	ep_row.add_child(_emblem_scale_slider)
	_emblem_scale_lbl = Label.new(); _emblem_scale_lbl.text = "100%"; _emblem_scale_lbl.custom_minimum_size = Vector2(38, 0)
	DesignTokens.apply_mono(_emblem_scale_lbl, 10, true, DesignTokens.ACCENT_AMBER)
	ep_row.add_child(_emblem_scale_lbl)
	_emblem_pos_opt = OptionButton.new()
	_emblem_pos_opt.custom_minimum_size = Vector2(118, 24)
	for pd in FlagGenerator.EMBLEM_POSITIONS:
		_emblem_pos_opt.add_item(str(pd["name"]))
	_emblem_pos_opt.item_selected.connect(func(_i): _dirty_editor = true; _update_live_preview())
	ep_row.add_child(_emblem_pos_opt)

	var save_row := HBoxContainer.new()
	save_row.add_theme_constant_override("separation", 8)
	fl_vb.add_child(save_row)

	_save_create_btn = Button.new()
	_save_create_btn.text = "СОЗДАТЬ СОЮЗ"
	_save_create_btn.icon = IconLibrary.get_icon("check")
	_save_create_btn.custom_minimum_size = Vector2(210, 32)
	DesignTokens.style_chamfer_cta(_save_create_btn, "amber", 8.0, 12, 5)
	_save_create_btn.pressed.connect(_on_save_or_create_pressed)
	save_row.add_child(_save_create_btn)

	_leader_hint_lbl = Label.new()
	_leader_hint_lbl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_leader_hint_lbl.autowrap_mode = TextServer.AUTOWRAP_WORD
	DesignTokens.apply_ui(_leader_hint_lbl, 10, "regular", DesignTokens.TEXT_SECONDARY)
	save_row.add_child(_leader_hint_lbl)

	# Members & Union Diplomacy Management Section
	_mgmt_section = VBoxContainer.new()
	_mgmt_section.add_theme_constant_override("separation", 6)
	right_vb.add_child(_mgmt_section)

	var mcard := PanelContainer.new()
	mcard.add_theme_stylebox_override("panel", DesignTokens.make_flat(DesignTokens.BG_ELEVATED, DesignTokens.BORDER_GRID, 1, 1, 10, 8))
	_mgmt_section.add_child(mcard)

	var mvb := VBoxContainer.new()
	mvb.add_theme_constant_override("separation", 6)
	mcard.add_child(mvb)

	var sh3 := Label.new()
	sh3.text = "УЧАСТНИКИ И УПРАВЛЕНИЕ СОЮЗОМ"
	DesignTokens.apply_display(sh3, 10, true, DesignTokens.ACCENT_BLUE)
	mvb.add_child(sh3)

	_invite_row = HBoxContainer.new()
	_invite_row.add_theme_constant_override("separation", 6)
	mvb.add_child(_invite_row)
	_invite_opt = OptionButton.new()
	_invite_opt.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_invite_opt.clip_text = true
	_invite_row.add_child(_invite_opt)
	_invite_btn = Button.new()
	_invite_btn.text = "Пригласить в союз"
	_invite_btn.icon = IconLibrary.get_icon("plus")
	DesignTokens.style_button(_invite_btn, "steel", 10, 4)
	_invite_btn.pressed.connect(_on_invite_pressed)
	_invite_row.add_child(_invite_btn)

	_members_box = VBoxContainer.new()
	_members_box.add_theme_constant_override("separation", 4)
	mvb.add_child(_members_box)

	var act_row := HBoxContainer.new()
	act_row.add_theme_constant_override("separation", 8)
	mvb.add_child(act_row)

	_join_btn = Button.new()
	_join_btn.text = "Запросить вступление"
	_join_btn.icon = IconLibrary.get_icon("diplomacy")
	DesignTokens.style_button(_join_btn, "amber", 10, 4)
	_join_btn.pressed.connect(_on_join_pressed)
	act_row.add_child(_join_btn)

	_leave_btn = Button.new()
	_leave_btn.text = "Выйти из союза"
	DesignTokens.style_button(_leave_btn, "normal", 10, 4)
	_leave_btn.pressed.connect(_on_leave_pressed)
	act_row.add_child(_leave_btn)

	_dissolve_btn = Button.new()
	_dissolve_btn.text = "Распустить союз"
	DesignTokens.style_button(_dissolve_btn, "danger", 10, 4)
	_dissolve_btn.pressed.connect(_on_dissolve_pressed)
	act_row.add_child(_dissolve_btn)


func _enter_create_mode() -> void:
	_creating_new = true
	_selected_union_id = 0
	_dirty_editor = false
	_name_edit.text = "Новый Союз"
	_tag_edit.text = "СОЮЗ"
	_lang_opt.selected = 0
	_lang_custom_edit.text = ""
	_cur_opt.selected = 1
	_cur_name_edit.text = ""
	_cur_code_edit.text = ""
	_layout_opt.selected = FlagGenerator.get_layout_index("nordic")
	_c1_btn.color = Color("#1B365D")
	_c2_btn.color = Color("#E5A93C")
	_c3_btn.color = Color("#F1F5F9")
	_accent_col_btn.color = Color("#3B82F6")
	_emblem_opt.selected = FlagGenerator.get_emblem_index("wreath")
	_emblem_col_btn.color = Color("#FACC15")
	_emblem_outline_chk.button_pressed = true
	_emblem_scale_slider.set_value_no_signal(1.0)
	_emblem_scale_lbl.text = "100%"
	_emblem_pos_opt.selected = 0
	_sync_custom_input_visibility()
	_set_editor_editable(true)
	_mgmt_section.visible = false
	_save_create_btn.text = "СОЗДАТЬ СОЮЗ"
	_leader_hint_lbl.text = "Вы станете лидером созданного союза и сможете приглашать союзников."
	_update_live_preview()


func _sync_custom_input_visibility() -> void:
	var is_custom_lang := (_lang_opt.selected == WORLD_LANGUAGES.size() - 1)
	_lang_custom_edit.visible = is_custom_lang
	var is_custom_cur := (_cur_opt.selected == CURRENCY_PRESETS.size() - 1)
	_cur_custom_row.visible = is_custom_cur


func _set_editor_editable(can_edit: bool) -> void:
	_name_edit.editable = can_edit
	_tag_edit.editable = can_edit
	_lang_opt.disabled = not can_edit
	_lang_custom_edit.editable = can_edit
	_cur_opt.disabled = not can_edit
	_cur_name_edit.editable = can_edit
	_cur_code_edit.editable = can_edit
	_layout_opt.disabled = not can_edit
	_c1_btn.disabled = not can_edit
	_c2_btn.disabled = not can_edit
	_c3_btn.disabled = not can_edit
	_accent_col_btn.disabled = not can_edit
	_emblem_opt.disabled = not can_edit
	_emblem_col_btn.disabled = not can_edit
	_emblem_outline_chk.disabled = not can_edit
	_emblem_scale_slider.editable = can_edit
	_emblem_pos_opt.disabled = not can_edit
	for sb in _swatch_btns:
		sb.disabled = not can_edit
	_save_create_btn.disabled = not can_edit


func _collect_form_cfg() -> Dictionary:
	var lang_str := ""
	if _lang_opt.selected == WORLD_LANGUAGES.size() - 1:
		lang_str = _lang_custom_edit.text.strip_edges()
	else:
		lang_str = str(WORLD_LANGUAGES[clampi(_lang_opt.selected, 0, WORLD_LANGUAGES.size() - 1)])

	var cname := ""
	var ccode := ""
	var cp: Dictionary = CURRENCY_PRESETS[clampi(_cur_opt.selected, 0, CURRENCY_PRESETS.size() - 1)]
	if str(cp["code"]) == "__custom__":
		cname = _cur_name_edit.text.strip_edges()
		ccode = _cur_code_edit.text.strip_edges()
	else:
		cname = str(cp["name"])
		ccode = str(cp["code"])

	var pos: Dictionary = FlagGenerator.EMBLEM_POSITIONS[clampi(_emblem_pos_opt.selected, 0, FlagGenerator.EMBLEM_POSITIONS.size() - 1)]
	return {
		"name": _name_edit.text.strip_edges(),
		"tag": _tag_edit.text.strip_edges(),
		"color": "#" + _accent_col_btn.color.to_html(false).to_upper(),
		"flag_layout": str(FlagGenerator.FLAG_LAYOUTS[clampi(_layout_opt.selected, 0, FlagGenerator.FLAG_LAYOUTS.size() - 1)]["id"]),
		"flag_c1": "#" + _c1_btn.color.to_html(false).to_upper(),
		"flag_c2": "#" + _c2_btn.color.to_html(false).to_upper(),
		"flag_c3": "#" + _c3_btn.color.to_html(false).to_upper(),
		"flag_emblem": str(FlagGenerator.EMBLEM_CATALOG[clampi(_emblem_opt.selected, 0, FlagGenerator.EMBLEM_CATALOG.size() - 1)]["id"]),
		"flag_emblem_color": "#" + _emblem_col_btn.color.to_html(false).to_upper(),
		"flag_emblem_outline": _emblem_outline_chk.button_pressed,
		"flag_emblem_scale": _emblem_scale_slider.value,
		"flag_emblem_pos_x": float(pos["x"]),
		"flag_emblem_pos_y": float(pos["y"]),
		"official_language": lang_str,
		"currency_name": cname,
		"currency_code": ccode,
	}


func _update_live_preview() -> void:
	var cfg := _collect_form_cfg()
	_flag_preview.texture = FlagGenerator.get_flag_texture_from_dict(cfg, 192, 128, false)
	var nm := str(cfg["name"]) if str(cfg["name"]) != "" else "Новый Союз"
	var tg := str(cfg["tag"])
	_hdr_title_lbl.text = ("%s [%s]" % [nm, tg]) if tg != "" else nm
	var lang_s := str(cfg["official_language"]) if str(cfg["official_language"]) != "" else "Не указан"
	var ccode := str(cfg["currency_code"])
	var cname := str(cfg["currency_name"])
	if ccode != "":
		var cdisp := ("%s (%s)" % [cname, ccode]) if cname != "" else ccode
		_hdr_bonus_lbl.text = "Язык: %s  |  Единая валюта: %s\nЭффект единой валюты (от 2 участников): -50%% расчётных комиссий между членами, +3%% к торговой эффективности." % [lang_s, cdisp]
	else:
		_hdr_bonus_lbl.text = "Язык: %s  |  Общая валюта не введена (участники сохраняют национальные валюты)." % lang_s


func _populate_editor_from_union(a: Dictionary) -> void:
	_name_edit.text = str(a.get("name", ""))
	_tag_edit.text = str(a.get("tag", ""))
	var lang := str(a.get("official_language", "Русский"))
	var lidx := WORLD_LANGUAGES.find(lang)
	if lidx >= 0 and lidx < WORLD_LANGUAGES.size() - 1:
		_lang_opt.selected = lidx
		_lang_custom_edit.text = ""
	else:
		_lang_opt.selected = WORLD_LANGUAGES.size() - 1
		_lang_custom_edit.text = lang

	var cc := str(a.get("currency_code", ""))
	var cn := str(a.get("currency_name", ""))
	var matched_cur := -1
	if cc == "":
		matched_cur = 0
	else:
		for i in range(1, CURRENCY_PRESETS.size() - 1):
			if str(CURRENCY_PRESETS[i]["code"]).to_lower() == cc.to_lower():
				matched_cur = i
				break
	if matched_cur >= 0:
		_cur_opt.selected = matched_cur
		_cur_name_edit.text = ""
		_cur_code_edit.text = ""
	else:
		_cur_opt.selected = CURRENCY_PRESETS.size() - 1
		_cur_name_edit.text = cn
		_cur_code_edit.text = cc

	_layout_opt.selected = FlagGenerator.get_layout_index(str(a.get("flag_layout", "h_tri")))
	_c1_btn.color = Color.from_string(str(a.get("flag_c1", "#1E3A8A")), Color("#1E3A8A"))
	_c2_btn.color = Color.from_string(str(a.get("flag_c2", "#FACC15")), Color("#FACC15"))
	_c3_btn.color = Color.from_string(str(a.get("flag_c3", "#0F172A")), Color("#0F172A"))
	_accent_col_btn.color = Color.from_string(str(a.get("color", "#3B82F6")), Color("#3B82F6"))
	_emblem_opt.selected = FlagGenerator.get_emblem_index(str(a.get("flag_emblem", a.get("emblem", "shield"))))
	_emblem_col_btn.color = Color.from_string(str(a.get("flag_emblem_color", "#FACC15")), Color("#FACC15"))
	_emblem_outline_chk.button_pressed = bool(a.get("flag_emblem_outline", true))
	var esc := clampf(float(a.get("flag_emblem_scale", 1.0)), 0.50, 1.65)
	_emblem_scale_slider.set_value_no_signal(esc)
	_emblem_scale_lbl.text = "%d%%" % int(round(esc * 100.0))
	_emblem_pos_opt.selected = FlagGenerator.get_position_index(
		float(a.get("flag_emblem_pos_x", 0.5)),
		float(a.get("flag_emblem_pos_y", 0.5))
	)
	_sync_custom_input_visibility()


func refresh_all(force_sync_form: bool = false) -> void:
	if not visible or GameBridge.sim == null or not GameBridge.sim.call("is_initialized"):
		return
	var my_cid := GameBridge.player_country_id
	var me: Dictionary = GameBridge.sim.call("get_country_info", my_cid)
	var my_aid := int(me.get("alliance_id", 0))
	var als: Array = GameBridge.sim.call("get_alliances_list")

	var sig_parts: PackedStringArray = PackedStringArray([str(my_cid), str(my_aid), str(_selected_union_id), "1" if _creating_new else "0"])
	for a in als:
		sig_parts.append("%d:%s:%s:%s:%s:%s:%d:%d" % [
			int(a.get("id", 0)), str(a.get("name", "")), str(a.get("tag", "")),
			str(a.get("official_language", "")), str(a.get("currency_code", "")),
			str(a.get("flag_layout", "")) + "|" + str(a.get("flag_emblem", "")) + "|" + str(a.get("flag_emblem_color", "")),
			int(a.get("leader_id", 0)), (a.get("members", []) as Array).size()
		])
	var sig := ";".join(sig_parts)
	if not force_sync_form and sig == _last_list_sig:
		return
	_last_list_sig = sig

	_new_union_btn.disabled = (my_aid > 0)
	_new_union_btn.tooltip_text = "Сначала выйдите из текущего союза, чтобы основать новый." if my_aid > 0 else "Основать собственный союз со своим флагом, языком и валютой"

	# Rebuild left directory list
	for ch in _unions_list_box.get_children():
		_unions_list_box.remove_child(ch)
		ch.queue_free()

	var sel_union: Dictionary = {}
	if als.is_empty():
		var elbl := Label.new()
		elbl.text = "Союзы ещё не созданы. Нажмите «Создать свой союз»."
		elbl.autowrap_mode = TextServer.AUTOWRAP_WORD
		DesignTokens.apply_ui(elbl, 11, "regular", DesignTokens.TEXT_SECONDARY)
		_unions_list_box.add_child(elbl)
	else:
		for a in als:
			var aid := int(a.get("id", 0))
			if aid == _selected_union_id and not _creating_new:
				sel_union = a
			var is_sel := (aid == _selected_union_id and not _creating_new)
			var is_mine := (aid == my_aid)
			var card := Button.new()
			card.size_flags_horizontal = Control.SIZE_EXPAND_FILL
			card.custom_minimum_size = Vector2(0, 58)
			DesignTokens.style_button(card, "amber" if is_sel else ("steel" if is_mine else "recessed"), 6, 4)
			var cap_aid := aid
			card.pressed.connect(func():
				_creating_new = false
				_selected_union_id = cap_aid
				_dirty_editor = false
				_last_list_sig = ""
				refresh_all(true)
				AudioSynth.play_click()
			)
			_unions_list_box.add_child(card)

			var hb := HBoxContainer.new()
			hb.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
			hb.offset_left = 7; hb.offset_right = -7; hb.offset_top = 5; hb.offset_bottom = -5
			hb.add_theme_constant_override("separation", 7)
			hb.alignment = BoxContainer.ALIGNMENT_CENTER
			hb.mouse_filter = Control.MOUSE_FILTER_IGNORE
			card.add_child(hb)

			var fl := TextureRect.new()
			fl.custom_minimum_size = Vector2(42, 28)
			fl.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
			fl.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
			fl.texture_filter = CanvasItem.TEXTURE_FILTER_LINEAR
			fl.mouse_filter = Control.MOUSE_FILTER_IGNORE
			fl.texture = FlagGenerator.get_flag_texture_from_dict(a, 96, 64, true)
			hb.add_child(fl)

			var tvb := VBoxContainer.new()
			tvb.size_flags_horizontal = Control.SIZE_EXPAND_FILL
			tvb.add_theme_constant_override("separation", 2)
			tvb.mouse_filter = Control.MOUSE_FILTER_IGNORE
			hb.add_child(tvb)

			var tag_s := str(a.get("tag", ""))
			var t1 := DesignTokens.make_ellipsis_label(
				("%s [%s]" % [str(a.get("name", "")), tag_s]) if tag_s != "" else str(a.get("name", "")),
				11, DesignTokens.TEXT_BRIGHT, false, "semibold"
			)
			t1.mouse_filter = Control.MOUSE_FILTER_IGNORE
			tvb.add_child(t1)

			var mem_n := (a.get("members", []) as Array).size()
			var cc := str(a.get("currency_code", ""))
			var lang_s := str(a.get("official_language", ""))
			var sub_parts: Array[String] = ["%d стр." % mem_n]
			if lang_s != "":
				sub_parts.append(lang_s)
			if cc != "":
				sub_parts.append(cc)
			var t2 := DesignTokens.make_ellipsis_label(" | ".join(sub_parts), 9, DesignTokens.TEXT_SECONDARY, true)
			t2.mouse_filter = Control.MOUSE_FILTER_IGNORE
			tvb.add_child(t2)

	if _creating_new:
		_set_editor_editable(true)
		_mgmt_section.visible = false
		_save_create_btn.text = "СОЗДАТЬ СОЮЗ"
		_hdr_role_lbl.text = "Режим создания нового союза"
		_leader_hint_lbl.text = "Настройте флаг, герб, язык и общую валюту будущего союза."
		_update_live_preview()
		return

	if sel_union.is_empty():
		if not als.is_empty():
			_selected_union_id = int(als[0].get("id", 0))
			sel_union = als[0]
		else:
			_enter_create_mode()
			return

	var leader_id := int(sel_union.get("leader_id", 0))
	var is_leader := (leader_id == my_cid)
	var is_member := (my_aid == _selected_union_id)
	if force_sync_form or not _dirty_editor:
		_populate_editor_from_union(sel_union)
	_set_editor_editable(is_leader)
	_mgmt_section.visible = true
	_save_create_btn.text = "СОХРАНИТЬ ИЗМЕНЕНИЯ"
	if is_leader:
		_hdr_role_lbl.text = "Ваш статус: Лидер союза (полные права управления символикой и составом)"
		_leader_hint_lbl.text = "Все правки флага, языка и валюты сразу синхронизируются со всеми участниками."
	elif is_member:
		_hdr_role_lbl.text = "Ваш статус: Участник союза"
		_leader_hint_lbl.text = "Изменять флаг, язык и валюту союза может только его лидер."
	else:
		_hdr_role_lbl.text = "Внешний союз (вы не состоите в этом блоке)"
		_leader_hint_lbl.text = "Только лидер данного союза может менять его параметры."
	_update_live_preview()

	# Invite selector (leader only)
	_invite_row.visible = is_leader
	if is_leader:
		var member_set: Dictionary = {}
		for m in sel_union.get("members", []):
			member_set[int(m.get("id", 0))] = true
		var prev_inv := _invite_country_ids[_invite_opt.selected] if (_invite_opt.selected >= 0 and _invite_opt.selected < _invite_country_ids.size()) else 0
		_invite_opt.clear()
		_invite_country_ids.clear()
		var all_c: Array = GameBridge.sim.call("get_all_countries_summary")
		all_c.sort_custom(func(x: Dictionary, y: Dictionary) -> bool: return str(x.get("name", "")) < str(y.get("name", "")))
		var pick_i := 0
		for c in all_c:
			var cid := int(c.get("id", 0))
			if cid == my_cid or member_set.has(cid):
				continue
			if int(c.get("alliance_id", 0)) > 0:
				continue
			_invite_country_ids.append(cid)
			_invite_opt.add_item("%s [%s]" % [str(c.get("name", "")), str(c.get("iso", ""))])
			if cid == prev_inv:
				pick_i = _invite_country_ids.size() - 1
		if not _invite_country_ids.is_empty():
			_invite_opt.selected = pick_i
			_invite_btn.disabled = false
		else:
			_invite_opt.add_item("Нет свободных стран для приглашения")
			_invite_btn.disabled = true

	# Members list
	for ch in _members_box.get_children():
		_members_box.remove_child(ch)
		ch.queue_free()
	var members: Array = sel_union.get("members", [])
	for m in members:
		var mid := int(m.get("id", 0))
		var m_is_lead := (mid == leader_id)
		var mrow := PanelContainer.new()
		mrow.add_theme_stylebox_override("panel", DesignTokens.make_recessed_cell(8, 4))
		_members_box.add_child(mrow)
		var mhb := HBoxContainer.new()
		mhb.add_theme_constant_override("separation", 6)
		mhb.alignment = BoxContainer.ALIGNMENT_CENTER
		mrow.add_child(mhb)

		var minfo: Dictionary = GameBridge.sim.call("get_country_info", mid)
		var mfl := TextureRect.new()
		mfl.custom_minimum_size = Vector2(28, 18)
		mfl.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
		mfl.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
		if not minfo.is_empty():
			mfl.texture = FlagGenerator.get_flag_texture_from_dict(minfo, 96, 64, true)
		mhb.add_child(mfl)

		var mlbl := DesignTokens.make_ellipsis_label(
			str(m.get("name", "")) + (" [Лидер]" if m_is_lead else ""),
			11, DesignTokens.ACCENT_AMBER if m_is_lead else DesignTokens.TEXT_PRIMARY,
			false, "semibold" if m_is_lead else "regular"
		)
		mlbl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		mhb.add_child(mlbl)

		if is_leader and not m_is_lead:
			var cap_mid := mid
			var tr_btn := Button.new()
			tr_btn.text = "Передать лидерство"
			tr_btn.custom_minimum_size = Vector2(0, 24)
			DesignTokens.style_button(tr_btn, "steel", 7, 2)
			DesignTokens.apply_ui(tr_btn, 10, "medium", DesignTokens.TEXT_BRIGHT)
			tr_btn.pressed.connect(func():
				GameBridge.submit_command({
					"action": "transfer_union_leader",
					"alliance_id": _selected_union_id,
					"new_leader_id": cap_mid,
				})
				AudioSynth.play_confirm()
			)
			mhb.add_child(tr_btn)

			var k_btn := Button.new()
			k_btn.text = "Исключить"
			k_btn.custom_minimum_size = Vector2(0, 24)
			DesignTokens.style_button(k_btn, "danger", 7, 2)
			DesignTokens.apply_ui(k_btn, 10, "medium", DesignTokens.TEXT_BRIGHT)
			k_btn.pressed.connect(func():
				GameBridge.submit_command({
					"action": "kick_alliance_member",
					"alliance_id": _selected_union_id,
					"target_cid": cap_mid,
				})
				AudioSynth.play_click()
			)
			mhb.add_child(k_btn)

	_join_btn.visible = (my_aid == 0 and not is_member and leader_id > 0)
	_leave_btn.visible = is_member
	_dissolve_btn.visible = is_leader


func _on_save_or_create_pressed() -> void:
	var cfg := _collect_form_cfg()
	if str(cfg["name"]).strip_edges() == "":
		_show_feedback("Введите название союза.", false)
		AudioSynth.play_diplo_reject()
		return
	if _creating_new:
		GameBridge.submit_command({
			"action": "create_union",
			"cfg": cfg,
		})
		_creating_new = false
		_dirty_editor = false
		var me: Dictionary = GameBridge.sim.call("get_country_info", GameBridge.player_country_id)
		var new_aid := int(me.get("alliance_id", 0))
		if new_aid > 0:
			_selected_union_id = new_aid
		AudioSynth.play_alliance()
		_last_list_sig = ""
		refresh_all(true)
	else:
		GameBridge.submit_command({
			"action": "update_union",
			"alliance_id": _selected_union_id,
			"cfg": cfg,
		})
		_dirty_editor = false
		AudioSynth.play_confirm()
		_last_list_sig = ""
		refresh_all(true)


func _on_invite_pressed() -> void:
	if _invite_opt.selected < 0 or _invite_opt.selected >= _invite_country_ids.size():
		return
	var tid := _invite_country_ids[_invite_opt.selected]
	if tid <= 0:
		return
	GameBridge.submit_command({
		"action": "diplomacy",
		"target_id": tid,
		"diplo_type": "invite_alliance",
	})
	AudioSynth.play_confirm()
	_last_list_sig = ""
	refresh_all(false)


func _on_join_pressed() -> void:
	var als: Array = GameBridge.sim.call("get_alliances_list")
	var lid := 0
	for a in als:
		if int(a.get("id", 0)) == _selected_union_id:
			lid = int(a.get("leader_id", 0))
			break
	if lid <= 0:
		return
	GameBridge.submit_command({
		"action": "diplomacy",
		"target_id": lid,
		"diplo_type": "join_alliance",
	})
	AudioSynth.play_confirm()
	_last_list_sig = ""
	refresh_all(false)


func _on_leave_pressed() -> void:
	GameBridge.submit_command({
		"action": "leave_alliance",
		"alliance_id": _selected_union_id,
	})
	AudioSynth.play_click()
	_last_list_sig = ""
	refresh_all(true)


func _on_dissolve_pressed() -> void:
	GameBridge.submit_command({
		"action": "dissolve_union",
		"alliance_id": _selected_union_id,
	})
	_selected_union_id = 0
	AudioSynth.play_click()
	_last_list_sig = ""
	refresh_all(true)
