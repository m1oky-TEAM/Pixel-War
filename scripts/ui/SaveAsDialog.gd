class_name SaveAsDialog
extends ColorRect
## Compact "Digital HQ" modal for creating new named save slots or overwriting existing ones.
## Supports Cyrillic/Latin names, live validation against forbidden Windows chars & path traversal,
## overwrite confirmation, clickable existing slot list, and MP client [КОПИЯ] notice.

signal save_completed(result: Dictionary)
signal dialog_closed()

var _card: PanelContainer
var _title_lbl: Label
var _client_notice: PanelContainer
var _name_edit: LineEdit
var _err_lbl: Label
var _overwrite_bar: PanelContainer
var _overwrite_lbl: Label
var _slots_box: VBoxContainer
var _save_btn: Button
var _pending_overwrite_name: String = ""


func _init() -> void:
	name = "SaveAsDialog"
	visible = false
	z_index = 40
	set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	color = Color(0.0, 0.0, 0.0, 0.0)


func _ready() -> void:
	DesignTokens.attach_glass_blur(self, 0.72, 2.0, Color(0, 0, 0, 0), false)

	var center := CenterContainer.new()
	center.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	add_child(center)

	_card = PanelContainer.new()
	_card.custom_minimum_size = Vector2(540, 420)
	_card.add_theme_stylebox_override("panel", DesignTokens.make_flat(
		DesignTokens.BG_ELEVATED, DesignTokens.ACCENT_AMBER, 1, 1, 20, 16, 10))
	DesignTokens.attach_corner_ticks(_card, DesignTokens.ACCENT_AMBER, 10.0, 1.5)
	center.add_child(_card)

	var vb := VBoxContainer.new()
	vb.add_theme_constant_override("separation", 10)
	_card.add_child(vb)

	# Header
	var hdr := HBoxContainer.new()
	hdr.add_theme_constant_override("separation", 8)
	vb.add_child(hdr)

	var ic := TextureRect.new()
	ic.texture = IconLibrary.get_icon("save")
	ic.custom_minimum_size = Vector2(18, 18)
	ic.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
	ic.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
	ic.modulate = DesignTokens.ACCENT_AMBER
	hdr.add_child(ic)

	_title_lbl = Label.new()
	_title_lbl.text = "СОХРАНИТЬ КАК — НОВЫЙ СЛОТ"
	_title_lbl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	DesignTokens.apply_display(_title_lbl, 15, true, DesignTokens.ACCENT_AMBER)
	hdr.add_child(_title_lbl)

	var close_b := Button.new()
	close_b.icon = IconLibrary.get_icon("close")
	close_b.custom_minimum_size = Vector2(28, 28)
	close_b.tooltip_text = "Закрыть [Esc]"
	DesignTokens.style_button(close_b, "recessed", 4, 4)
	close_b.pressed.connect(close_dialog)
	hdr.add_child(close_b)

	# MP client notice banner (explicit local copy warning)
	_client_notice = PanelContainer.new()
	_client_notice.visible = false
	_client_notice.add_theme_stylebox_override("panel", DesignTokens.make_flat_edges(
		DesignTokens.BG_BLUE_DIM, DesignTokens.ACCENT_BLUE, 3, 1, 1, 1, 1, 10, 6))
	vb.add_child(_client_notice)
	var cn_lbl := Label.new()
	cn_lbl.text = "Вы подключены как клиент: сохранение будет записано как локальная копия с пометкой [КОПИЯ]. Основную партию сохраняет хост."
	cn_lbl.autowrap_mode = TextServer.AUTOWRAP_WORD
	DesignTokens.apply_ui(cn_lbl, 11, "regular", DesignTokens.TEXT_PRIMARY)
	_client_notice.add_child(cn_lbl)

	# Input row
	var in_lbl := Label.new()
	in_lbl.text = "Название слота (кириллица, латиница, цифры, пробелы):"
	DesignTokens.apply_ui(in_lbl, 12, "medium", DesignTokens.TEXT_SECONDARY)
	vb.add_child(in_lbl)

	var in_row := HBoxContainer.new()
	in_row.add_theme_constant_override("separation", 6)
	vb.add_child(in_row)

	_name_edit = LineEdit.new()
	_name_edit.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_name_edit.custom_minimum_size = Vector2(0, 36)
	_name_edit.max_length = 64
	_name_edit.clear_button_enabled = true
	_name_edit.placeholder_text = "Например: Империя — 15.04.2028"
	DesignTokens.apply_ui(_name_edit, 13, "regular", DesignTokens.TEXT_PRIMARY)
	_name_edit.text_changed.connect(_on_name_changed)
	_name_edit.text_submitted.connect(func(_t: String): _on_save_pressed())
	in_row.add_child(_name_edit)

	var gen_btn := Button.new()
	gen_btn.text = "Авто"
	gen_btn.icon = IconLibrary.get_icon("refresh")
	gen_btn.tooltip_text = "Подставить <Страна> — <Дата>"
	gen_btn.custom_minimum_size = Vector2(0, 36)
	DesignTokens.style_button(gen_btn, "recessed", 8, 4)
	gen_btn.pressed.connect(func():
		_name_edit.text = GameBridge.build_default_save_slot_name()
		_on_name_changed(_name_edit.text)
		AudioSynth.play_click()
	)
	in_row.add_child(gen_btn)

	# Inline validation error
	_err_lbl = Label.new()
	_err_lbl.visible = false
	_err_lbl.autowrap_mode = TextServer.AUTOWRAP_WORD
	DesignTokens.apply_ui(_err_lbl, 11, "medium", DesignTokens.ACCENT_RED)
	vb.add_child(_err_lbl)

	# Overwrite warning bar
	_overwrite_bar = PanelContainer.new()
	_overwrite_bar.visible = false
	_overwrite_bar.add_theme_stylebox_override("panel", DesignTokens.make_flat_edges(
		DesignTokens.BG_AMBER_DIM, DesignTokens.ACCENT_AMBER, 3, 1, 1, 1, 1, 10, 8))
	vb.add_child(_overwrite_bar)
	var ow_vb := VBoxContainer.new()
	ow_vb.add_theme_constant_override("separation", 6)
	_overwrite_bar.add_child(ow_vb)
	_overwrite_lbl = Label.new()
	_overwrite_lbl.autowrap_mode = TextServer.AUTOWRAP_WORD
	DesignTokens.apply_ui(_overwrite_lbl, 12, "medium", DesignTokens.TEXT_PRIMARY)
	ow_vb.add_child(_overwrite_lbl)
	var ow_btns := HBoxContainer.new()
	ow_btns.add_theme_constant_override("separation", 8)
	ow_btns.alignment = BoxContainer.ALIGNMENT_END
	ow_vb.add_child(ow_btns)
	var ow_cancel := Button.new()
	ow_cancel.text = "Отмена"
	DesignTokens.style_button(ow_cancel, "normal", 10, 4)
	ow_cancel.pressed.connect(func():
		_pending_overwrite_name = ""
		_overwrite_bar.visible = false
		AudioSynth.play_click()
	)
	ow_btns.add_child(ow_cancel)
	var ow_confirm := Button.new()
	ow_confirm.text = "Перезаписать"
	ow_confirm.icon = IconLibrary.get_icon("save")
	DesignTokens.style_button(ow_confirm, "amber", 12, 4)
	ow_confirm.pressed.connect(func():
		var target := _pending_overwrite_name
		_pending_overwrite_name = ""
		_overwrite_bar.visible = false
		if target != "":
			_execute_save(target)
	)
	ow_btns.add_child(ow_confirm)

	# Existing slots list (click any slot to select & overwrite it)
	var list_hdr := Label.new()
	list_hdr.text = "СУЩЕСТВУЮЩИЕ СЛОТЫ (нажмите для перезаписи):"
	DesignTokens.apply_display(list_hdr, 10, true, DesignTokens.TEXT_SECONDARY)
	vb.add_child(list_hdr)

	var scroll := ScrollContainer.new()
	scroll.size_flags_vertical = Control.SIZE_EXPAND_FILL
	scroll.horizontal_scroll_mode = ScrollContainer.SCROLL_MODE_DISABLED
	vb.add_child(scroll)

	_slots_box = VBoxContainer.new()
	_slots_box.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_slots_box.add_theme_constant_override("separation", 4)
	scroll.add_child(_slots_box)

	# Footer buttons
	var ftr := HBoxContainer.new()
	ftr.add_theme_constant_override("separation", 10)
	vb.add_child(ftr)

	var cancel_b := Button.new()
	cancel_b.text = "Отмена"
	cancel_b.custom_minimum_size = Vector2(120, 38)
	DesignTokens.style_button(cancel_b, "normal", 10, 6)
	cancel_b.pressed.connect(close_dialog)
	ftr.add_child(cancel_b)

	_save_btn = Button.new()
	_save_btn.text = "СОХРАНИТЬ ПАРТИЮ"
	_save_btn.icon = IconLibrary.get_icon("save")
	_save_btn.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_save_btn.custom_minimum_size = Vector2(0, 38)
	DesignTokens.style_chamfer_cta(_save_btn, "amber", 8.0, 12, 6)
	_save_btn.pressed.connect(_on_save_pressed)
	ftr.add_child(_save_btn)


func open_dialog(initial_name: String = "") -> void:
	_pending_overwrite_name = ""
	_overwrite_bar.visible = false
	var is_client := GameBridge.is_multiplayer and not GameBridge.is_host
	_client_notice.visible = is_client
	_title_lbl.text = "СОХРАНИТЬ ЛОКАЛЬНУЮ КОПИЮ [КОПИЯ]" if is_client else "СОХРАНИТЬ КАК — НОВЫЙ СЛОТ"
	_save_btn.text = "СОХРАНИТЬ [КОПИЯ]" if is_client else "СОХРАНИТЬ ПАРТИЮ"

	var vp := get_viewport_rect().size
	var cw := clampf(vp.x * 0.50, 440.0, 600.0)
	var ch := clampf(vp.y * 0.68, 360.0, 520.0)
	_card.custom_minimum_size = Vector2(cw, ch)

	_name_edit.text = initial_name.strip_edges() if initial_name.strip_edges() != "" else GameBridge.build_default_save_slot_name()
	_refresh_slots_list()
	_on_name_changed(_name_edit.text)
	visible = true
	_name_edit.grab_focus()
	_name_edit.select_all()


func close_dialog() -> void:
	_pending_overwrite_name = ""
	_overwrite_bar.visible = false
	visible = false
	dialog_closed.emit()


func _refresh_slots_list() -> void:
	for ch in _slots_box.get_children():
		_slots_box.remove_child(ch)
		ch.queue_free()

	var saves: Array = GameBridge.list_all_saves(false)
	var count := 0
	for sv in saves:
		if not (sv is Dictionary) or bool(sv.get("is_builtin", false)):
			continue
		var sname := str(sv.get("slot_name", ""))
		var stype := str(sv.get("save_type", "manual"))
		var gdate := str(sv.get("game_date", "--"))
		var cname := str(sv.get("main_country_name", ""))
		var badge := "[СЕТЕВАЯ]" if stype in ["mp", "mp_auto"] else ("[АВТО]" if stype == "auto" else ("[БЫСТРОЕ]" if stype == "quick" else ("[КОПИЯ]" if stype == "client_copy" else "[РУЧНОЕ]")))

		var b := Button.new()
		b.alignment = HORIZONTAL_ALIGNMENT_LEFT
		b.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		b.custom_minimum_size = Vector2(0, 34)
		b.clip_text = true
		b.text_overrun_behavior = TextServer.OVERRUN_TRIM_ELLIPSIS
		b.text = "%s  %s  |  %s  |  %s" % [sname, badge, cname, gdate]
		DesignTokens.style_button(b, "recessed", 10, 4)
		DesignTokens.apply_ui(b, 11, "regular", DesignTokens.TEXT_PRIMARY)
		var cap_name := sname
		b.pressed.connect(func():
			_name_edit.text = cap_name
			_on_name_changed(cap_name)
			AudioSynth.play_click()
		)
		_slots_box.add_child(b)
		count += 1

	if count == 0:
		var nl := Label.new()
		nl.text = "Сохранённых слотов пока нет — введите имя выше."
		DesignTokens.apply_ui(nl, 11, "regular", DesignTokens.TEXT_SECONDARY)
		_slots_box.add_child(nl)


func _on_name_changed(new_text: String) -> void:
	_pending_overwrite_name = ""
	_overwrite_bar.visible = false
	var val := GameBridge.validate_save_name(new_text)
	if not bool(val.get("ok", false)):
		_err_lbl.text = str(val.get("error_ru", "Недопустимое название сохранения."))
		_err_lbl.visible = true
		_save_btn.disabled = true
	else:
		_err_lbl.visible = false
		_save_btn.disabled = false


func _on_save_pressed() -> void:
	var val := GameBridge.validate_save_name(_name_edit.text)
	if not bool(val.get("ok", false)):
		_err_lbl.text = str(val.get("error_ru", "Недопустимое название сохранения."))
		_err_lbl.visible = true
		AudioSynth.play_diplo_reject()
		return
	var clean_name := str(val.get("sanitized", ""))
	var is_client := GameBridge.is_multiplayer and not GameBridge.is_host
	var check_name := clean_name
	if is_client and not check_name.ends_with("[КОПИЯ]"):
		check_name = "%s [КОПИЯ]" % check_name.substr(0, 55).strip_edges()
	if GameBridge.save_slot_exists(check_name):
		_pending_overwrite_name = clean_name
		_overwrite_lbl.text = "Слот «%s» уже существует. Перезаписать его текущим состоянием партии?" % check_name
		_overwrite_bar.visible = true
		AudioSynth.play_click()
		return
	_execute_save(clean_name)


func _execute_save(clean_name: String) -> void:
	var res := GameBridge.save_game_atomic(clean_name, "manual")
	if bool(res.get("ok", false)):
		AudioSynth.play_confirm()
		visible = false
		save_completed.emit(res)
		dialog_closed.emit()
	else:
		_err_lbl.text = str(res.get("message", "Ошибка записи файла сохранения."))
		_err_lbl.visible = true
		AudioSynth.play_diplo_reject()
		save_completed.emit(res)
