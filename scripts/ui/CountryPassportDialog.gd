class_name CountryPassportDialog
extends PanelContainer
## Interactive Dark Glassmorphism Country Passport ("Паспорт страны") with zero emojis,
## 24x24 SVG icons, accurate Flag + Coat-of-Arms preview, and live tabular citizen counter.

signal passport_closed()
signal pick_capital_on_map_requested(country_id: int)

var _country_id: int = 1
var _editable: bool = false
var _cap_region_ids: Array[int] = []
var _cur_cap_region_id: int = -1
var _flag_dirty_by_user: bool = false
var _last_formables_sig: String = ""

var _title_lbl: Label
var _flag_rect: TextureRect
var _emblem_rect: TextureRect
var _stats_rtl: RichTextLabel
var _regions_list: VBoxContainer
var _formables_box: VBoxContainer
var _formables_sec_hdr: Label
var _edit_box: VBoxContainer
var _feedback_lbl: Label

var _name_edit: LineEdit
var _cap_opt: OptionButton
var _cap_move_btn: Button
var _cap_pick_btn: Button
var _leader_edit: LineEdit
var _cur_name_edit: LineEdit
var _cur_code_edit: LineEdit
var _bonus_edit: LineEdit
var _gov_opt: OptionButton
var _layout_opt: OptionButton
var _emblem_opt: OptionButton
var _c1_btn: ColorPickerButton
var _c2_btn: ColorPickerButton
var _c3_btn: ColorPickerButton
var _map_col_btn: ColorPickerButton

const GOV_KEYS := ["democracy", "authoritarian", "communism", "monarchy", "technocracy", "theocracy"]
const GOV_NAMES := ["Демократия", "Авторитаризм", "Коммунизм", "Монархия", "Технократия", "Теократия"]
const LAYOUT_KEYS := ["h_tri", "v_tri", "bicolor", "v_bicolor", "nordic", "canton", "usa", "vatican", "china", "union_jack", "saltire", "sun", "quarter"]
const LAYOUT_NAMES := ["Гориз. триколор", "Верт. триколор", "Гориз. биколор", "Верт. биколор", "Скандинавский крест", "Кантон и полосы", "Звёзды и полосы", "Ватикан", "Звёздное полотно", "Британский союз", "Андреевский крест", "Солнечный диск", "Четверти"]
const EMBLEM_KEYS := ["none", "eagle", "keys", "star", "shield", "sword", "gear", "atom", "crescent", "crown"]
const EMBLEM_NAMES := ["Без герба", "Двуглавый орёл", "Ключи Св. Петра", "Звезда", "Щит", "Меч", "Шестерня", "Атом", "Полумесяц", "Корона"]


func _ready() -> void:
	visible = false
	custom_minimum_size = Vector2(640, 480)
	set_anchors_and_offsets_preset(Control.PRESET_CENTER)
	add_theme_stylebox_override("panel", DesignTokens.make_backdrop_frame(16, 14))
	DesignTokens.attach_glass_blur(self, 0.86, 1.9, DesignTokens.BORDER_GRID, true)
	DesignTokens.attach_corner_ticks(self, DesignTokens.ACCENT_AMBER, 10.0, 1.5)
	_build_ui()
	get_viewport().size_changed.connect(_fit_to_viewport)
	_fit_to_viewport()


func _fit_to_viewport() -> void:
	var vp := get_viewport_rect().size
	if vp.x < 100.0 or vp.y < 100.0:
		vp = Vector2(1600, 900)
	var w := minf(840.0, vp.x - 36.0)
	var h := minf(630.0, vp.y - 48.0)
	offset_left = -w * 0.5
	offset_right = w * 0.5
	offset_top = -h * 0.5
	offset_bottom = h * 0.5


func _build_ui() -> void:
	var root := VBoxContainer.new()
	root.add_theme_constant_override("separation", 10)
	add_child(root)

	var hdr_plate := PanelContainer.new()
	hdr_plate.add_theme_stylebox_override("panel", DesignTokens.make_backdrop_frame(10, 6))
	DesignTokens.attach_chamfer_header(hdr_plate, DesignTokens.BG_RECESSED, DesignTokens.BORDER_HOVER, 10.0)
	root.add_child(hdr_plate)

	var header := HBoxContainer.new()
	header.add_theme_constant_override("separation", 8)
	hdr_plate.add_child(header)

	var pic := TextureRect.new()
	pic.texture = IconLibrary.get_icon("passport")
	pic.custom_minimum_size = Vector2(20, 20)
	pic.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
	pic.modulate = DesignTokens.ACCENT_AMBER
	header.add_child(pic)

	_title_lbl = DesignTokens.make_ellipsis_label("ПАСПОРТ ГОСУДАРСТВА", 16, DesignTokens.ACCENT_AMBER)
	DesignTokens.apply_display(_title_lbl, 16, true, DesignTokens.ACCENT_AMBER)
	_title_lbl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	header.add_child(_title_lbl)

	var close_btn := Button.new()
	close_btn.text = "Закрыть"
	close_btn.icon = IconLibrary.get_icon("close")
	DesignTokens.style_button(close_btn, "recessed", 8, 4)
	close_btn.pressed.connect(func():
		visible = false
		passport_closed.emit()
	)
	header.add_child(close_btn)

	var hsplit := HBoxContainer.new()
	hsplit.size_flags_vertical = Control.SIZE_EXPAND_FILL
	hsplit.add_theme_constant_override("separation", 14)
	root.add_child(hsplit)

	# Left: Official Passport Card & Regions Directory
	var left := VBoxContainer.new()
	left.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	left.add_theme_constant_override("separation", 8)
	hsplit.add_child(left)

	var flag_row := HBoxContainer.new()
	flag_row.add_theme_constant_override("separation", 12)
	left.add_child(flag_row)

	var visuals_vb := VBoxContainer.new()
	visuals_vb.add_theme_constant_override("separation", 8)
	visuals_vb.alignment = BoxContainer.ALIGNMENT_CENTER
	flag_row.add_child(visuals_vb)

	_flag_rect = TextureRect.new()
	_flag_rect.custom_minimum_size = Vector2(126, 84)
	_flag_rect.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
	_flag_rect.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
	_flag_rect.texture_filter = CanvasItem.TEXTURE_FILTER_NEAREST
	visuals_vb.add_child(_flag_rect)

	_emblem_rect = TextureRect.new()
	_emblem_rect.custom_minimum_size = Vector2(56, 56)
	_emblem_rect.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
	_emblem_rect.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
	_emblem_rect.texture_filter = CanvasItem.TEXTURE_FILTER_NEAREST
	visuals_vb.add_child(_emblem_rect)

	_stats_rtl = RichTextLabel.new()
	_stats_rtl.bbcode_enabled = true
	_stats_rtl.fit_content = false
	_stats_rtl.custom_minimum_size = Vector2(240, 200)
	_stats_rtl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	flag_row.add_child(_stats_rtl)

	# Formable Nations ("Решения — Сформировать державу")
	_formables_sec_hdr = Label.new()
	_formables_sec_hdr.text = "РЕШЕНИЯ: СФОРМИРОВАТЬ ДЕРЖАВУ"
	DesignTokens.apply_display(_formables_sec_hdr, 11, true, DesignTokens.ACCENT_AMBER)
	left.add_child(_formables_sec_hdr)

	var fm_frame := PanelContainer.new()
	fm_frame.custom_minimum_size = Vector2(0, 96)
	fm_frame.size_flags_vertical = Control.SIZE_EXPAND_FILL
	fm_frame.size_flags_stretch_ratio = 0.72
	fm_frame.add_theme_stylebox_override("panel", DesignTokens.make_recessed_cell(8, 5))
	left.add_child(fm_frame)

	var fm_scroll := ScrollContainer.new()
	fm_scroll.size_flags_vertical = Control.SIZE_EXPAND_FILL
	fm_scroll.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	fm_scroll.horizontal_scroll_mode = ScrollContainer.SCROLL_MODE_DISABLED
	fm_frame.add_child(fm_scroll)
	_formables_box = VBoxContainer.new()
	_formables_box.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_formables_box.add_theme_constant_override("separation", 4)
	fm_scroll.add_child(_formables_box)

	var reg_hdr := Label.new()
	reg_hdr.text = "РЕСПУБЛИКИ, ОБЛАСТИ И ГОРОДА"
	DesignTokens.apply_display(reg_hdr, 11, true, DesignTokens.TEXT_SECONDARY)
	left.add_child(reg_hdr)

	var reg_frame := PanelContainer.new()
	reg_frame.size_flags_vertical = Control.SIZE_EXPAND_FILL
	reg_frame.size_flags_stretch_ratio = 1.0
	reg_frame.add_theme_stylebox_override("panel", DesignTokens.make_recessed_cell(8, 6))
	left.add_child(reg_frame)

	var scroll := ScrollContainer.new()
	scroll.size_flags_vertical = Control.SIZE_EXPAND_FILL
	scroll.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	reg_frame.add_child(scroll)
	_regions_list = VBoxContainer.new()
	_regions_list.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_regions_list.add_theme_constant_override("separation", 3)
	scroll.add_child(_regions_list)

	# Right: Live Passport, Capital Relocation & Flag Editor
	var edit_scroll := ScrollContainer.new()
	edit_scroll.custom_minimum_size = Vector2(305, 0)
	edit_scroll.size_flags_vertical = Control.SIZE_EXPAND_FILL
	edit_scroll.horizontal_scroll_mode = ScrollContainer.SCROLL_MODE_DISABLED
	hsplit.add_child(edit_scroll)

	_edit_box = VBoxContainer.new()
	_edit_box.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_edit_box.add_theme_constant_override("separation", 6)
	edit_scroll.add_child(_edit_box)

	var eh := Label.new()
	eh.text = "РЕДАКТОР ПАСПОРТА И ФЛАГА"
	DesignTokens.apply_display(eh, 11, true, DesignTokens.ACCENT_GREEN)
	_edit_box.add_child(eh)

	_name_edit = _add_field(_edit_box, "Государство:")
	_leader_edit = _add_field(_edit_box, "Лидер:")
	_cur_name_edit = _add_field(_edit_box, "Валюта:")
	_cur_code_edit = _add_field(_edit_box, "Код валюты:")
	_bonus_edit = _add_field(_edit_box, "Нац. бонус:")

	_gov_opt = _add_opt(_edit_box, "Правление:", GOV_NAMES)
	_layout_opt = _add_opt(_edit_box, "Макет флага:", LAYOUT_NAMES)
	_emblem_opt = _add_opt(_edit_box, "Герб:", EMBLEM_NAMES)

	var col_row := HBoxContainer.new()
	col_row.add_theme_constant_override("separation", 6)
	_edit_box.add_child(col_row)
	_c1_btn = ColorPickerButton.new(); _c1_btn.custom_minimum_size = Vector2(56, 28); _c1_btn.tooltip_text = "Цвет 1"
	_c2_btn = ColorPickerButton.new(); _c2_btn.custom_minimum_size = Vector2(56, 28); _c2_btn.tooltip_text = "Цвет 2"
	_c3_btn = ColorPickerButton.new(); _c3_btn.custom_minimum_size = Vector2(56, 28); _c3_btn.tooltip_text = "Цвет 3"
	_map_col_btn = ColorPickerButton.new(); _map_col_btn.custom_minimum_size = Vector2(72, 28); _map_col_btn.tooltip_text = "Цвет на карте"
	for b in [_c1_btn, _c2_btn, _c3_btn, _map_col_btn]:
		b.color_changed.connect(func(_c):
			_flag_dirty_by_user = true
			_update_preview_flag()
		)
		col_row.add_child(b)

	_layout_opt.item_selected.connect(func(_i):
		_flag_dirty_by_user = true
		_update_preview_flag()
	)
	_emblem_opt.item_selected.connect(func(_i):
		_flag_dirty_by_user = true
		_update_preview_flag()
	)

	var save_btn := Button.new()
	save_btn.text = "ПРИМЕНИТЬ ИЗМЕНЕНИЯ"
	save_btn.icon = IconLibrary.get_icon("check")
	save_btn.custom_minimum_size = Vector2(0, 32)
	DesignTokens.style_chamfer_cta(save_btn, "amber", 8.0, 12, 5)
	save_btn.pressed.connect(_apply_passport_edits)
	_edit_box.add_child(save_btn)

	_edit_box.add_child(HSeparator.new())
	var chdr := Label.new()
	chdr.text = "ПЕРЕНОС СТОЛИЦЫ (РЕАЛЬНЫЙ ГОРОД)"
	DesignTokens.apply_display(chdr, 10, true, DesignTokens.ACCENT_AMBER)
	_edit_box.add_child(chdr)

	_cap_opt = OptionButton.new()
	_cap_opt.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_cap_opt.clip_text = true
	_edit_box.add_child(_cap_opt)

	var cap_act_row := HBoxContainer.new()
	cap_act_row.add_theme_constant_override("separation", 6)
	_edit_box.add_child(cap_act_row)

	_cap_pick_btn = Button.new()
	_cap_pick_btn.text = "Выбрать на карте"
	_cap_pick_btn.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_cap_pick_btn.custom_minimum_size = Vector2(0, 28)
	DesignTokens.style_button(_cap_pick_btn, "recessed", 8, 3)
	_cap_pick_btn.pressed.connect(func():
		visible = false
		pick_capital_on_map_requested.emit(_country_id)
		AudioSynth.play_click()
	)
	cap_act_row.add_child(_cap_pick_btn)

	_cap_move_btn = Button.new()
	_cap_move_btn.text = "Перенести (40 ПВ)"
	_cap_move_btn.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_cap_move_btn.custom_minimum_size = Vector2(0, 28)
	DesignTokens.style_button(_cap_move_btn, "amber", 8, 3)
	_cap_move_btn.pressed.connect(_on_move_capital_pressed)
	cap_act_row.add_child(_cap_move_btn)

	_feedback_lbl = Label.new()
	_feedback_lbl.visible = false
	_feedback_lbl.autowrap_mode = TextServer.AUTOWRAP_WORD
	DesignTokens.apply_ui(_feedback_lbl, 10, "medium", DesignTokens.ACCENT_GREEN)
	_edit_box.add_child(_feedback_lbl)


func _add_field(parent: Control, lbl_txt: String) -> LineEdit:
	var row := HBoxContainer.new()
	parent.add_child(row)
	var l := Label.new()
	l.text = lbl_txt
	l.custom_minimum_size = Vector2(94, 0)
	row.add_child(l)
	var e := LineEdit.new()
	e.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	row.add_child(e)
	return e


func _add_opt(parent: Control, lbl_txt: String, items: Array) -> OptionButton:
	var row := HBoxContainer.new()
	parent.add_child(row)
	var l := Label.new()
	l.text = lbl_txt
	l.custom_minimum_size = Vector2(94, 0)
	row.add_child(l)
	var o := OptionButton.new()
	o.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	for it in items:
		o.add_item(str(it))
	row.add_child(o)
	return o


static func format_int_spaced(val: int) -> String:
	return IconLibrary.format_int(val)


func open_for_country(cid: int, allow_edit: bool = false) -> void:
	if GameBridge.sim == null:
		return
	_country_id = cid
	_editable = allow_edit or (cid == GameBridge.player_country_id)
	_flag_dirty_by_user = false
	_last_formables_sig = ""
	if _feedback_lbl != null:
		_feedback_lbl.visible = false
	visible = true
	refresh_content(true)


func on_map_capital_picked(region_id: int) -> void:
	visible = true
	refresh_content(true)
	var idx := _cap_region_ids.find(region_id)
	if idx >= 0 and _cap_opt != null:
		_cap_opt.select(idx)
		_show_feedback("Выбран город на карте — нажмите «Перенести» для подтверждения.", true)


func _show_feedback(msg: String, ok: bool) -> void:
	if _feedback_lbl == null:
		return
	_feedback_lbl.text = msg
	_feedback_lbl.add_theme_color_override("font_color", DesignTokens.ACCENT_GREEN if ok else DesignTokens.ACCENT_RED)
	_feedback_lbl.visible = (msg != "")


func refresh_content(sync_inputs: bool = false) -> void:
	if not visible or GameBridge.sim == null:
		return
	var info: Dictionary = GameBridge.sim.call("get_country_info", _country_id)
	if info.is_empty():
		return

	var iso := str(info.get("iso", ""))
	var has_cflag := bool(info.get("has_custom_flag", false))
	_title_lbl.text = "ПАСПОРТ ГОСУДАРСТВА — %s [%s]" % [str(info.get("name", "")), iso]
	if sync_inputs or not _flag_dirty_by_user:
		_flag_rect.texture = FlagGenerator.get_flag_texture(
			str(info.get("flag_layout", "h_tri")),
			str(info.get("flag_c1", "#FFFFFF")),
			str(info.get("flag_c2", "#0039A6")),
			str(info.get("flag_c3", "#D52B1E")),
			str(info.get("flag_emblem", "none")),
			96, 64, iso, has_cflag
		)
		var emb_raw := str(info.get("flag_emblem", "none"))
		var emb := "eagle" if (not has_cflag and iso == "RUS" and (emb_raw == "" or emb_raw == "none")) else (emb_raw if emb_raw != "" and emb_raw != "none" else "shield")
		_emblem_rect.texture = FlagGenerator.get_emblem_texture(emb, 56)

	var gov_ru := IconLibrary.gov_to_ru(str(info.get("government", "democracy")))
	var pop_str := IconLibrary.format_int(int(info.get("population", 0)))
	var house_str := IconLibrary.format_int(int(info.get("housing_capacity", 0)))
	var mp_str := IconLibrary.format_int(int(info.get("manpower", 0)))
	var army_p_str := IconLibrary.format_int(int(info.get("army_personnel", 0)))
	var ucnt := int(info.get("unit_count", 0))
	var al_name := str(info.get("alliance_name", ""))
	if al_name == "":
		al_name = "Вне блоков"

	_stats_rtl.text = (
		"[b]Столица:[/b] %s\n" +
		"[b]Форма правления:[/b] %s\n" +
		"[b]Лидер:[/b] %s\n" +
		"[b]Граждане (точно):[/b] [color=#5E8C61]%s чел.[/color]\n" +
		"[b]Жилой фонд (дома):[/b] %s мест (%d кв.)\n" +
		"[b]Действующая армия:[/b] [color=#D99B26]%s чел. (%d див.)[/color]\n" +
		"[b]Резерв (мобилиз.):[/b] %s чел.\n" +
		"[b]Валюта:[/b] %s (%s)\n" +
		"[b]ВВП:[/b] $%.1f млрд  |  [b]Казна:[/b] %.0f\n" +
		"[b]Стабильность:[/b] %.0f%%  |  [b]Счастье:[/b] %.0f%%\n" +
		"[b]Военный блок:[/b] %s\n" +
		"[b]Нац. бонус:[/b] [color=#D99B26]%s[/color]"
	) % [
		str(info.get("capital", "")),
		gov_ru,
		str(info.get("leader", "")),
		pop_str,
		house_str,
		int(info.get("total_housing_districts", 0)),
		army_p_str,
		ucnt,
		mp_str,
		str(info.get("currency_name", "")),
		str(info.get("currency_code", "")),
		float(info.get("gdp", 0.0)),
		float(info.get("treasury", 0.0)),
		float(info.get("stability", 0.0)),
		float(info.get("happiness", 0.0)),
		al_name,
		str(info.get("bonus", ""))
	]

	_refresh_formables_section()

	if sync_inputs:
		for ch in _regions_list.get_children():
			_regions_list.remove_child(ch)
			ch.queue_free()
		var regs: Array = GameBridge.sim.call("get_country_regions", _country_id)
		regs.sort_custom(func(a, b): return int(a.get("population", 0)) > int(b.get("population", 0)))

		_cap_region_ids.clear()
		_cur_cap_region_id = -1
		if _cap_opt != null:
			_cap_opt.clear()
		var cap_sel_idx := 0
		var shown := 0
		for r in regs:
			var rid := int(r.get("id", 0))
			var is_cap := bool(r.get("is_capital", false))
			var c_nm := str(r.get("city", ""))
			var r_nm := str(r.get("name", ""))
			var r_pop := int(r.get("population", 0))
			if _cap_opt != null and rid > 0:
				if is_cap:
					_cur_cap_region_id = rid
					cap_sel_idx = _cap_region_ids.size()
				_cap_region_ids.append(rid)
				var cap_tag := "[Столица] " if is_cap else ""
				_cap_opt.add_item("%s%s (%s — %s)" % [cap_tag, c_nm if c_nm != "" else r_nm, r_nm, IconLibrary.format_pop_short(r_pop)])

			if shown < 95:
				var lbl := Label.new()
				var prefix := "[Столица] " if is_cap else ""
				lbl.text = "%s%s (г. %s) — %s чел., домов: %d, бункеры: %d" % [
					prefix, r_nm, c_nm, IconLibrary.format_int(r_pop),
					int(r.get("housing_districts", 0)), int(r.get("bunkers", 0)),
				]
				lbl.add_theme_font_size_override("font_size", 11)
				_regions_list.add_child(lbl)
				shown += 1

		if _cap_opt != null and not _cap_region_ids.is_empty():
			_cap_opt.select(cap_sel_idx)

		var edit_scroll_parent := _edit_box.get_parent()
		if edit_scroll_parent is Control:
			(edit_scroll_parent as Control).visible = _editable
		_edit_box.visible = _editable
		if _editable:
			var gov_idx := GOV_KEYS.find(str(info.get("government", "democracy")))
			_name_edit.text = str(info.get("name", ""))
			_leader_edit.text = str(info.get("leader", ""))
			_cur_name_edit.text = str(info.get("currency_name", ""))
			_cur_code_edit.text = str(info.get("currency_code", ""))
			_bonus_edit.text = str(info.get("bonus", ""))
			_gov_opt.selected = maxi(0, gov_idx)
			_layout_opt.selected = maxi(0, LAYOUT_KEYS.find(str(info.get("flag_layout", "h_tri"))))
			_emblem_opt.selected = maxi(0, EMBLEM_KEYS.find(str(info.get("flag_emblem", "none"))))
			_c1_btn.color = Color.from_string(str(info.get("flag_c1", "#FFFFFF")), Color.WHITE)
			_c2_btn.color = Color.from_string(str(info.get("flag_c2", "#0039A6")), Color(0, 0.22, 0.65))
			_c3_btn.color = Color.from_string(str(info.get("flag_c3", "#D52B1E")), Color(0.84, 0.17, 0.12))
			_map_col_btn.color = Color.from_string(str(info.get("color", "#2E8B57")), Color(0.18, 0.55, 0.34))

			var cap_cd := int(info.get("capital_move_cooldown_days", 0))
			var sbx_free := GameBridge.is_sandbox_enabled()
			if _cap_move_btn != null:
				if sbx_free:
					_cap_move_btn.text = "Перенести (Бесплатно)"
					_cap_move_btn.disabled = false
				elif cap_cd > 0:
					_cap_move_btn.text = "Кулдаун (%d дн.)" % cap_cd
					_cap_move_btn.disabled = true
				else:
					_cap_move_btn.text = "Перенести (40 ПВ)"
					_cap_move_btn.disabled = false


func _refresh_formables_section() -> void:
	if _formables_box == null or GameBridge.sim == null or not GameBridge.sim.has_method("get_available_formables"):
		return
	var fms: Array = GameBridge.sim.call("get_available_formables", _country_id)
	var parts: PackedStringArray = PackedStringArray([str(_country_id), "1" if _editable else "0"])
	for fm in fms:
		var can_f := bool(fm.get("can_form", fm.get("can_proclaim", false)))
		parts.append("%s:%d:%d:%d" % [
			str(fm.get("id", "")),
			int(fm.get("owned_regions", fm.get("owned_required", 0))),
			int(fm.get("required_regions", fm.get("total_required", 0))),
			1 if can_f else 0,
		])
	var sig := "|".join(parts)
	if sig == _last_formables_sig:
		return
	_last_formables_sig = sig

	for ch in _formables_box.get_children():
		_formables_box.remove_child(ch)
		ch.queue_free()

	if fms.is_empty():
		var nl := Label.new()
		nl.text = "Для данной страны нет доступных решений формирования державы."
		nl.autowrap_mode = TextServer.AUTOWRAP_WORD
		DesignTokens.apply_ui(nl, 10, "regular", DesignTokens.TEXT_SECONDARY)
		_formables_box.add_child(nl)
		return

	for fm in fms:
		var fid := str(fm.get("id", ""))
		var can_p := bool(fm.get("can_form", fm.get("can_proclaim", false)))
		var already := bool(fm.get("already_formed", false))
		var card := PanelContainer.new()
		card.add_theme_stylebox_override("panel", DesignTokens.make_flat(
			DesignTokens.BG_AMBER_DIM if can_p else DesignTokens.BG_BASE,
			DesignTokens.ACCENT_AMBER if can_p else DesignTokens.BORDER_GRID, 1, 1, 7, 4
		))
		_formables_box.add_child(card)

		var row := HBoxContainer.new()
		row.add_theme_constant_override("separation", 7)
		card.add_child(row)

		var fl := TextureRect.new()
		fl.custom_minimum_size = Vector2(30, 20)
		fl.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
		fl.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
		fl.texture_filter = CanvasItem.TEXTURE_FILTER_NEAREST
		fl.texture = FlagGenerator.get_flag_texture(
			str(fm.get("flag_layout", "h_tri")), str(fm.get("flag_c1", "#FFFFFF")),
			str(fm.get("flag_c2", "#0039A6")), str(fm.get("flag_c3", "#D52B1E")),
			str(fm.get("flag_emblem", "none")), 96, 64, "", true
		)
		row.add_child(fl)

		var vb := VBoxContainer.new()
		vb.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		vb.add_theme_constant_override("separation", 1)
		row.add_child(vb)

		var nl := Label.new()
		nl.text = str(fm.get("name", fid))
		nl.clip_text = true
		DesignTokens.apply_ui(nl, 11, "semibold", DesignTokens.ACCENT_AMBER if can_p else DesignTokens.TEXT_PRIMARY)
		vb.add_child(nl)

		var prog_l := Label.new()
		var miss: Array = fm.get("missing_capitals", [])
		var miss_txt := (" | Не хватает: " + ", ".join(miss.slice(0, 3))) if not miss.is_empty() else " | Все столицы под контролем"
		var owned_r := int(fm.get("owned_regions", fm.get("owned_required", 0)))
		var req_r := int(fm.get("required_regions", fm.get("total_required", 0)))
		var min_p := float(fm.get("min_pct", 80.0))
		prog_l.text = "Контроль: %d / %d рег. (%.0f%% / %.0f%%)%s" % [
			owned_r, req_r,
			float(fm.get("progress_pct", 0.0)), min_p, "" if already else miss_txt
		]
		prog_l.autowrap_mode = TextServer.AUTOWRAP_WORD
		DesignTokens.apply_mono(prog_l, 9, false, DesignTokens.ACCENT_GREEN if can_p or already else DesignTokens.TEXT_SECONDARY)
		vb.add_child(prog_l)

		if _editable:
			var pbtn := Button.new()
			pbtn.text = "Сформировано" if already else "Провозгласить"
			pbtn.disabled = (not can_p) or already
			pbtn.custom_minimum_size = Vector2(108, 26)
			DesignTokens.style_button(pbtn, "amber" if can_p else "recessed", 8, 3)
			var cap_fid := fid
			pbtn.pressed.connect(func():
				GameBridge.submit_command({
					"action": "proclaim_formable",
					"country_id": _country_id,
					"formable_id": cap_fid,
				})
				_flag_dirty_by_user = false
				_last_formables_sig = ""
				AudioSynth.play_alliance()
				refresh_content(true)
			)
			row.add_child(pbtn)


func _on_move_capital_pressed() -> void:
	if _cap_opt == null or _cap_region_ids.is_empty():
		return
	var idx := clampi(_cap_opt.selected, 0, _cap_region_ids.size() - 1)
	var rid := _cap_region_ids[idx]
	if rid <= 0 or rid == _cur_cap_region_id:
		_show_feedback("Выберите другой город вашей страны для переноса столицы.", false)
		AudioSynth.play_diplo_reject()
		return
	GameBridge.submit_command({
		"action": "move_capital",
		"country_id": _country_id,
		"region_id": rid,
	})
	_show_feedback("Запрос на перенос столицы отправлен.", true)
	AudioSynth.play_confirm()
	refresh_content(true)


func _update_preview_flag() -> void:
	var emb: String = str(EMBLEM_KEYS[clampi(_emblem_opt.selected, 0, EMBLEM_KEYS.size() - 1)])
	var lay: String = str(LAYOUT_KEYS[clampi(_layout_opt.selected, 0, LAYOUT_KEYS.size() - 1)])
	_flag_rect.texture = FlagGenerator.get_flag_texture(
		lay,
		"#" + _c1_btn.color.to_html(false),
		"#" + _c2_btn.color.to_html(false),
		"#" + _c3_btn.color.to_html(false),
		emb, 96, 64, "", true
	)
	_emblem_rect.texture = FlagGenerator.get_emblem_texture(emb if emb != "none" else "shield", 56)


func _apply_passport_edits() -> void:
	var passport := {
		"name": _name_edit.text.strip_edges(),
		"leader": _leader_edit.text.strip_edges(),
		"currency_name": _cur_name_edit.text.strip_edges(),
		"currency_code": _cur_code_edit.text.strip_edges(),
		"bonus": _bonus_edit.text.strip_edges(),
		"government": GOV_KEYS[clampi(_gov_opt.selected, 0, GOV_KEYS.size() - 1)],
		"color": "#" + _map_col_btn.color.to_html(false),
		"flag_layout": LAYOUT_KEYS[clampi(_layout_opt.selected, 0, LAYOUT_KEYS.size() - 1)],
		"flag_c1": "#" + _c1_btn.color.to_html(false),
		"flag_c2": "#" + _c2_btn.color.to_html(false),
		"flag_c3": "#" + _c3_btn.color.to_html(false),
		"flag_emblem": EMBLEM_KEYS[clampi(_emblem_opt.selected, 0, EMBLEM_KEYS.size() - 1)],
		"has_custom_flag": true,
	}
	GameBridge.submit_command({
		"action": "update_passport",
		"country_id": _country_id,
		"passport": passport,
	})
	_flag_dirty_by_user = false
	_show_feedback("Изменения паспорта и флага применены.", true)
	AudioSynth.play_confirm()
	refresh_content(true)
