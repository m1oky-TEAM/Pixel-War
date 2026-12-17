class_name MilitaryBaseDialog
extends PanelContainer
## Military Base Management & Garrison Storage Dialog:
## - Displays capacity (e.g. "Гарнизон: 12 / 25 див."), fortification & AA level, supply stock, build timer
## - Lists all stored infantry, armor, artillery, helis, and UAVs inside the base
## - 1-click Deploy Selected / Deploy All to map OR Deploy & March directly to a clicked target on the map
## - Upgrade base level (increases capacity +10 divs, fortifications, and air defense).

signal deploy_target_mode_requested(base_id: int, unit_ids: Array)

var _base_id: int = -1
var _title_lbl: Label
var _stats_lbl: Label
var _bonus_lbl: Label
var _list_box: VBoxContainer
var _selected_garrison_ids: Dictionary = {} # uid -> true
var _deploy_sel_btn: Button
var _deploy_all_btn: Button
var _deploy_front_btn: Button
var _upgrade_btn: Button


func _ready() -> void:
	visible = false
	custom_minimum_size = Vector2(440, 440)
	set_anchors_and_offsets_preset(Control.PRESET_TOP_RIGHT)
	mouse_filter = Control.MOUSE_FILTER_STOP
	add_theme_stylebox_override("panel", DesignTokens.make_backdrop_frame(14, 12))
	DesignTokens.attach_glass_blur(self, 0.85, 1.85, DesignTokens.ACCENT_BLUE, true)
	DesignTokens.attach_corner_ticks(self, DesignTokens.ACCENT_BLUE, 10.0, 1.5)
	_build_ui()
	get_viewport().size_changed.connect(_fit_to_viewport)
	_fit_to_viewport()
	GameBridge.state_updated.connect(func():
		if visible:
			refresh()
	)


func _fit_to_viewport() -> void:
	var vp := get_viewport_rect().size
	if vp.x < 100.0 or vp.y < 100.0:
		vp = Vector2(1600, 900)
	var w := minf(460.0, vp.x - 66.0)
	offset_right = -10.0
	offset_left = -10.0 - w
	offset_top = 48.0
	offset_bottom = minf(548.0, vp.y - 48.0)


func _make_style(bg: Color, border: Color, radius: int = 1, px: float = 10.0, py: float = 7.0) -> StyleBoxFlat:
	return DesignTokens.make_flat(bg, border, clampi(radius, 0, 2), 1, int(round(px)), int(round(py)))


func _style_btn(b: Button, bg: Color, hov: Color, brd: Color) -> void:
	b.add_theme_stylebox_override("normal", _make_style(bg, brd, 1, 8.0, 4.0))
	b.add_theme_stylebox_override("hover", _make_style(hov, brd.lightened(0.18), 1, 8.0, 4.0))
	b.add_theme_stylebox_override("pressed", _make_style(bg.darkened(0.15), DesignTokens.ACCENT_AMBER, 1, 8.0, 4.0))


func _build_ui() -> void:
	var root := VBoxContainer.new()
	root.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	root.size_flags_vertical = Control.SIZE_EXPAND_FILL
	root.add_theme_constant_override("separation", 8)
	add_child(root)

	var hdr := HBoxContainer.new()
	hdr.add_theme_constant_override("separation", 8)
	root.add_child(hdr)

	var ic := TextureRect.new()
	ic.texture = IconLibrary.get_icon("base")
	ic.custom_minimum_size = Vector2(20, 20)
	ic.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
	ic.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
	hdr.add_child(ic)

	_title_lbl = DesignTokens.make_ellipsis_label("ВОЕННАЯ БАЗА", 14, DesignTokens.ACCENT_BLUE)
	DesignTokens.apply_display(_title_lbl, 14, true, DesignTokens.ACCENT_BLUE)
	_title_lbl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	hdr.add_child(_title_lbl)

	var close_b := Button.new()
	close_b.icon = IconLibrary.get_icon("close")
	close_b.custom_minimum_size = Vector2(26, 26)
	DesignTokens.style_button(close_b, "ghost", 2, 2)
	close_b.pressed.connect(func():
		visible = false
		AudioSynth.play_click()
	)
	hdr.add_child(close_b)

	var info_card := PanelContainer.new()
	info_card.add_theme_stylebox_override("panel", DesignTokens.make_recessed_cell(10, 7))
	root.add_child(info_card)
	var ivb := VBoxContainer.new()
	ivb.add_theme_constant_override("separation", 4)
	info_card.add_child(ivb)

	_stats_lbl = Label.new()
	DesignTokens.apply_mono(_stats_lbl, 11, true, DesignTokens.TEXT_PRIMARY)
	ivb.add_child(_stats_lbl)

	_bonus_lbl = Label.new()
	_bonus_lbl.text = "Бонусы базы: нет истощения | ремонт 3x | содержание -45% | оборона +52%"
	_bonus_lbl.autowrap_mode = TextServer.AUTOWRAP_WORD
	DesignTokens.apply_ui(_bonus_lbl, 10, "medium", DesignTokens.ACCENT_GREEN)
	ivb.add_child(_bonus_lbl)

	var lcap := Label.new()
	lcap.text = "ГАРНИЗОН БАЗЫ (ПКМ ПО БАЗЕ — РАЗМЕСТИТЬ ВОЙСКА)"
	DesignTokens.apply_display(lcap, 10, true, DesignTokens.TEXT_SECONDARY)
	root.add_child(lcap)

	var sc := ScrollContainer.new()
	sc.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	sc.size_flags_vertical = Control.SIZE_EXPAND_FILL
	sc.horizontal_scroll_mode = ScrollContainer.SCROLL_MODE_DISABLED
	root.add_child(sc)

	_list_box = VBoxContainer.new()
	_list_box.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_list_box.add_theme_constant_override("separation", 4)
	sc.add_child(_list_box)

	# Action buttons
	var r1 := HBoxContainer.new()
	r1.add_theme_constant_override("separation", 6)
	root.add_child(r1)

	_deploy_sel_btn = Button.new()
	_deploy_sel_btn.text = "Развернуть выбранные"
	_deploy_sel_btn.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	DesignTokens.style_button(_deploy_sel_btn, "steel", 8, 5)
	_deploy_sel_btn.pressed.connect(_on_deploy_selected)
	r1.add_child(_deploy_sel_btn)

	_deploy_all_btn = Button.new()
	_deploy_all_btn.text = "Развернуть весь гарнизон"
	_deploy_all_btn.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	DesignTokens.style_button(_deploy_all_btn, "sage", 8, 5)
	_deploy_all_btn.pressed.connect(_on_deploy_all)
	r1.add_child(_deploy_all_btn)

	var r2 := HBoxContainer.new()
	r2.add_theme_constant_override("separation", 6)
	root.add_child(r2)

	_deploy_front_btn = Button.new()
	_deploy_front_btn.text = "Отправить в точку"
	_deploy_front_btn.icon = IconLibrary.get_icon("arrow")
	_deploy_front_btn.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	DesignTokens.style_button(_deploy_front_btn, "amber", 8, 5)
	_deploy_front_btn.pressed.connect(_on_deploy_to_point)
	r2.add_child(_deploy_front_btn)

	_upgrade_btn = Button.new()
	_upgrade_btn.text = "Улучшить базу"
	_upgrade_btn.icon = IconLibrary.get_icon("plus")
	_upgrade_btn.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	DesignTokens.style_button(_upgrade_btn, "normal", 8, 5)
	_upgrade_btn.pressed.connect(_on_upgrade_pressed)
	r2.add_child(_upgrade_btn)


func open_for_base(base_id: int) -> void:
	_base_id = base_id
	_selected_garrison_ids.clear()
	visible = true
	refresh()


func _chosen_ids_array() -> Array[int]:
	var arr: Array[int] = []
	for k in _selected_garrison_ids.keys():
		if bool(_selected_garrison_ids[k]):
			arr.append(int(k))
	return arr


func _on_deploy_selected() -> void:
	if _base_id <= 0:
		return
	var ids := _chosen_ids_array()
	if ids.is_empty():
		return
	GameBridge.submit_command({"action": "deploy_from_base", "base_id": _base_id, "unit_ids": ids, "tx": -1.0, "ty": -1.0})
	_selected_garrison_ids.clear()
	AudioSynth.play_confirm()
	refresh()


func _on_deploy_all() -> void:
	if _base_id <= 0:
		return
	GameBridge.submit_command({"action": "deploy_from_base", "base_id": _base_id, "unit_ids": [], "tx": -1.0, "ty": -1.0})
	_selected_garrison_ids.clear()
	AudioSynth.play_confirm()
	refresh()


func _on_deploy_to_point() -> void:
	if _base_id <= 0:
		return
	var ids := _chosen_ids_array()
	deploy_target_mode_requested.emit(_base_id, ids)
	visible = false
	AudioSynth.play_click()


func _on_upgrade_pressed() -> void:
	if _base_id <= 0:
		return
	GameBridge.submit_command({"action": "upgrade_base", "base_id": _base_id})
	AudioSynth.play_confirm()
	refresh()


func refresh() -> void:
	if _base_id <= 0 or GameBridge.sim == null or not GameBridge.sim.call("is_initialized"):
		return
	var info: Dictionary = GameBridge.sim.call("get_military_base_info", _base_id)
	if info.is_empty():
		visible = false
		return

	var is_mine := (int(info.get("owner_id", 0)) == GameBridge.player_country_id)
	var b_left := int(info.get("build_days_left", 0))
	var lvl := int(info.get("level", 1))
	var gar_cnt := int(info.get("garrison_count", 0))
	var cap := int(info.get("capacity", 15))

	var built_by := str(info.get("built_by", ""))
	var by_tag := (" | Построил: %s" % built_by) if built_by != "" else ""
	_title_lbl.text = "%s (Ур. %d)" % [str(info.get("name", "Военная база")), lvl]
	if b_left > 0:
		_stats_lbl.text = "Строительство: осталось %d из %d дн. | Вместимость: %d див.%s" % [
			b_left, int(info.get("total_build_days", 5)), cap, by_tag
		]
	else:
		_stats_lbl.text = "Гарнизон: %d / %d див. | Укреп.: %d | ПВО: %d | Снабж.: %d%%%s" % [
			gar_cnt, cap, int(info.get("fort_level", 1)), int(info.get("aa_level", 1)), int(info.get("supply_stock", 100)), by_tag
		]
	_bonus_lbl.text = "Бонусы хранения: нет истощения | ремонт 3x | содержание -45%% | защита базы +%d%%" % [40 + lvl * 12]

	for ch in _list_box.get_children():
		_list_box.remove_child(ch)
		ch.queue_free()

	var gar: Array = info.get("garrison_units", [])
	if gar.is_empty():
		var el := Label.new()
		el.text = "В гарнизоне пока нет войск. Выделите дивизии на карте и нажмите ПКМ по базе или кнопку «На базу»."
		el.autowrap_mode = TextServer.AUTOWRAP_WORD
		el.add_theme_font_size_override("font_size", 11)
		el.add_theme_color_override("font_color", Color(0.58, 0.70, 0.84))
		_list_box.add_child(el)
	else:
		for u in gar:
			var uid := int(u.get("id", 0))
			var utype := str(u.get("type", "infantry"))
			var hp_pct := int(round(clampf(float(u.get("hp", 100.0)) / maxf(1.0, float(u.get("max_hp", 100.0))), 0.0, 1.0) * 100.0))
			var org_pct := int(round(clampf(float(u.get("org", 100.0)) / maxf(1.0, float(u.get("max_org", 100.0))), 0.0, 1.0) * 100.0))
			var is_sel := bool(_selected_garrison_ids.get(uid, false))

			var btn := Button.new()
			btn.custom_minimum_size = Vector2(0, 34)
			btn.alignment = HORIZONTAL_ALIGNMENT_LEFT
			DesignTokens.style_button(btn, "amber" if is_sel else "recessed", 6, 3)
			var cap_uid := uid
			btn.pressed.connect(func():
				_selected_garrison_ids[cap_uid] = not bool(_selected_garrison_ids.get(cap_uid, false))
				refresh()
				AudioSynth.play_click()
			)

			var rh := HBoxContainer.new()
			rh.mouse_filter = Control.MOUSE_FILTER_IGNORE
			rh.add_theme_constant_override("separation", 6)
			rh.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
			rh.offset_left = 6
			rh.offset_right = -6
			btn.add_child(rh)

			var uic := TextureRect.new()
			uic.texture = IconLibrary.get_sprite("unit_" + utype)
			uic.custom_minimum_size = Vector2(26, 26)
			uic.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
			uic.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
			uic.texture_filter = CanvasItem.TEXTURE_FILTER_NEAREST
			uic.mouse_filter = Control.MOUSE_FILTER_IGNORE
			rh.add_child(uic)

			var ul := Label.new()
			ul.text = str(u.get("model", utype))
			ul.size_flags_horizontal = Control.SIZE_EXPAND_FILL
			ul.clip_text = true
			ul.text_overrun_behavior = TextServer.OVERRUN_TRIM_ELLIPSIS
			ul.add_theme_font_size_override("font_size", 11)
			ul.add_theme_color_override("font_color", Color(0.95, 0.98, 1.0))
			ul.mouse_filter = Control.MOUSE_FILTER_IGNORE
			rh.add_child(ul)

			var st := Label.new()
			st.text = "HP %d%% | Орг %d%%" % [hp_pct, org_pct]
			st.add_theme_font_override("font", IconLibrary.get_mono_font(false))
			st.add_theme_font_size_override("font_size", 10)
			st.add_theme_color_override("font_color", Color(0.38, 0.92, 0.58) if hp_pct >= 65 else Color(0.98, 0.76, 0.30))
			st.mouse_filter = Control.MOUSE_FILTER_IGNORE
			rh.add_child(st)

			_list_box.add_child(btn)

	var can_ctrl := (is_mine and b_left <= 0)
	_deploy_sel_btn.disabled = (not can_ctrl or _chosen_ids_array().is_empty())
	_deploy_all_btn.disabled = (not can_ctrl or gar.is_empty())
	_deploy_front_btn.disabled = (not can_ctrl or gar.is_empty())
	if lvl >= 5:
		_upgrade_btn.text = "Макс. уровень (5)"
		_upgrade_btn.disabled = true
	else:
		_upgrade_btn.text = "Ур.%d (%dк, %dст)" % [lvl + 1, int(info.get("upgrade_cost_treasury", 280)), int(info.get("upgrade_cost_steel", 30))]
		_upgrade_btn.disabled = not can_ctrl
