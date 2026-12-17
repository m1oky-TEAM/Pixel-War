class_name CountryPassportDialog
extends PanelContainer
## Interactive Dark Glassmorphism Country Passport ("Паспорт страны") with zero emojis,
## 24x24 SVG icons, accurate Flag + Coat-of-Arms preview, and live tabular citizen counter.

signal passport_closed()

var _country_id: int = 1
var _editable: bool = false

var _title_lbl: Label
var _flag_rect: TextureRect
var _emblem_rect: TextureRect
var _stats_rtl: RichTextLabel
var _regions_list: VBoxContainer
var _edit_box: VBoxContainer

var _name_edit: LineEdit
var _cap_edit: LineEdit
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
	var w := minf(740.0, vp.x - 40.0)
	var h := minf(560.0, vp.y - 56.0)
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
	_flag_rect.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
	_flag_rect.texture_filter = CanvasItem.TEXTURE_FILTER_NEAREST
	visuals_vb.add_child(_flag_rect)

	_emblem_rect = TextureRect.new()
	_emblem_rect.custom_minimum_size = Vector2(56, 56)
	_emblem_rect.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
	_emblem_rect.texture_filter = CanvasItem.TEXTURE_FILTER_NEAREST
	visuals_vb.add_child(_emblem_rect)

	_stats_rtl = RichTextLabel.new()
	_stats_rtl.bbcode_enabled = true
	_stats_rtl.fit_content = false
	_stats_rtl.custom_minimum_size = Vector2(230, 195)
	_stats_rtl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	flag_row.add_child(_stats_rtl)

	var reg_hdr := Label.new()
	reg_hdr.text = "РЕСПУБЛИКИ, ОБЛАСТИ И ГОРОДА"
	DesignTokens.apply_display(reg_hdr, 11, true, DesignTokens.TEXT_SECONDARY)
	left.add_child(reg_hdr)

	var reg_frame := PanelContainer.new()
	reg_frame.size_flags_vertical = Control.SIZE_EXPAND_FILL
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

	# Right: Live Passport & Flag Editor
	_edit_box = VBoxContainer.new()
	_edit_box.custom_minimum_size = Vector2(275, 0)
	_edit_box.add_theme_constant_override("separation", 6)
	hsplit.add_child(_edit_box)

	var eh := Label.new()
	eh.text = "РЕДАКТОР ПАСПОРТА И ФЛАГА"
	DesignTokens.apply_display(eh, 11, true, DesignTokens.ACCENT_GREEN)
	_edit_box.add_child(eh)

	_name_edit = _add_field(_edit_box, "Государство:")
	_cap_edit = _add_field(_edit_box, "Столица:")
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
	_c1_btn = ColorPickerButton.new(); _c1_btn.custom_minimum_size = Vector2(54, 28); _c1_btn.tooltip_text = "Цвет 1"
	_c2_btn = ColorPickerButton.new(); _c2_btn.custom_minimum_size = Vector2(54, 28); _c2_btn.tooltip_text = "Цвет 2"
	_c3_btn = ColorPickerButton.new(); _c3_btn.custom_minimum_size = Vector2(54, 28); _c3_btn.tooltip_text = "Цвет 3"
	_map_col_btn = ColorPickerButton.new(); _map_col_btn.custom_minimum_size = Vector2(68, 28); _map_col_btn.tooltip_text = "Цвет на карте"
	for b in [_c1_btn, _c2_btn, _c3_btn, _map_col_btn]:
		b.color_changed.connect(func(_c): _update_preview_flag())
		col_row.add_child(b)

	_layout_opt.item_selected.connect(func(_i): _update_preview_flag())
	_emblem_opt.item_selected.connect(func(_i): _update_preview_flag())

	var save_btn := Button.new()
	save_btn.text = "ПРИМЕНИТЬ ИЗМЕНЕНИЯ"
	save_btn.icon = IconLibrary.get_icon("check")
	save_btn.custom_minimum_size = Vector2(0, 34)
	DesignTokens.style_chamfer_cta(save_btn, "amber", 8.0, 12, 5)
	save_btn.pressed.connect(_apply_passport_edits)
	_edit_box.add_child(save_btn)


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
	visible = true
	refresh_content(true)


func refresh_content(sync_inputs: bool = false) -> void:
	if not visible or GameBridge.sim == null:
		return
	var info: Dictionary = GameBridge.sim.call("get_country_info", _country_id)
	if info.is_empty():
		return

	var iso := str(info.get("iso", ""))
	_title_lbl.text = "ПАСПОРТ ГОСУДАРСТВА — %s [%s]" % [str(info.get("name", "")), iso]
	_flag_rect.texture = FlagGenerator.get_flag_texture(
		str(info.get("flag_layout", "h_tri")),
		str(info.get("flag_c1", "#FFFFFF")),
		str(info.get("flag_c2", "#0039A6")),
		str(info.get("flag_c3", "#D52B1E")),
		str(info.get("flag_emblem", "none")),
		126, 84, iso
	)
	var emb := "eagle" if iso == "RUS" else str(info.get("flag_emblem", "shield"))
	_emblem_rect.texture = FlagGenerator.get_emblem_texture(emb, 56)

	var gov_ru := IconLibrary.gov_to_ru(str(info.get("government", "democracy")))
	var pop_str := IconLibrary.format_int(int(info.get("population", 0)))
	var house_str := IconLibrary.format_int(int(info.get("housing_capacity", 0)))
	var mp_str := IconLibrary.format_int(int(info.get("manpower", 0)))
	var al_name := str(info.get("alliance_name", ""))
	if al_name == "":
		al_name = "Вне блоков"

	_stats_rtl.text = (
		"[b]Столица:[/b] %s\n" +
		"[b]Форма правления:[/b] %s\n" +
		"[b]Лидер:[/b] %s\n" +
		"[b]Граждане (точно):[/b] [color=#5E8C61]%s чел.[/color]\n" +
		"[b]Жилой фонд (дома):[/b] %s мест (%d кв.)\n" +
		"[b]Призывной резерв:[/b] %s\n" +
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

	if sync_inputs:
		for ch in _regions_list.get_children():
			_regions_list.remove_child(ch)
			ch.queue_free()
		var regs: Array = GameBridge.sim.call("get_country_regions", _country_id)
		var shown := 0
		for r in regs:
			var lbl := Label.new()
			var prefix := "[Столица] " if bool(r.get("is_capital", false)) else ""
			lbl.text = "%s%s (г. %s) — %s чел., домов: %d, бункеры: %d" % [
				prefix,
				str(r.get("name", "")),
				str(r.get("city", "")),
				IconLibrary.format_int(int(r.get("population", 0))),
				int(r.get("housing_districts", 0)),
				int(r.get("bunkers", 0)),
			]
			lbl.add_theme_font_size_override("font_size", 11)
			_regions_list.add_child(lbl)
			shown += 1
			if shown >= 95:
				break

		_edit_box.visible = _editable
		if _editable:
			var gov_idx := GOV_KEYS.find(str(info.get("government", "democracy")))
			_name_edit.text = str(info.get("name", ""))
			_cap_edit.text = str(info.get("capital", ""))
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


func _update_preview_flag() -> void:
	var emb: String = str(EMBLEM_KEYS[clampi(_emblem_opt.selected, 0, EMBLEM_KEYS.size() - 1)])
	var lay: String = str(LAYOUT_KEYS[clampi(_layout_opt.selected, 0, LAYOUT_KEYS.size() - 1)])
	_flag_rect.texture = FlagGenerator.get_flag_texture(
		lay,
		"#" + _c1_btn.color.to_html(false),
		"#" + _c2_btn.color.to_html(false),
		"#" + _c3_btn.color.to_html(false),
		emb, 126, 84
	)
	_emblem_rect.texture = FlagGenerator.get_emblem_texture(emb, 56)


func _apply_passport_edits() -> void:
	var passport := {
		"name": _name_edit.text.strip_edges(),
		"capital": _cap_edit.text.strip_edges(),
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
	}
	GameBridge.submit_command({
		"action": "update_passport",
		"country_id": _country_id,
		"passport": passport,
	})
	AudioSynth.play_confirm()
	refresh_content(true)
