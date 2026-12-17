class_name CustomMapEditorUI
extends PanelContainer
## Modern Dark Glassmorphism "Своя карта / Своя страна" Constructor (zero emojis, 24x24 SVG icons).

signal launch_custom_game(player_country_id: int)
signal back_to_menu()

var map_ctrl: WorldMapController
var passport_dlg: CountryPassportDialog

var _seed_spin: SpinBox
var _nations_spin: SpinBox
var _country_opt: OptionButton
var _region_opt: OptionButton
var _brush_slider: HSlider
var _terrain_opt: OptionButton

var _new_country_name: LineEdit
var _new_capital_name: LineEdit
var _new_color_btn: ColorPickerButton

var _reg_name_edit: LineEdit
var _city_name_edit: LineEdit
var _status_lbl: Label

var _country_ids: Array[int] = []
var _region_ids: Array[int] = []


func _ready() -> void:
	visible = false
	custom_minimum_size = Vector2(368, 0)
	set_anchors_and_offsets_preset(Control.PRESET_LEFT_WIDE)
	offset_left = 10
	offset_top = 10
	offset_right = 378
	offset_bottom = -10
	add_theme_stylebox_override("panel", DesignTokens.make_backdrop_frame(14, 12))
	DesignTokens.attach_glass_blur(self, 0.86, 1.85, DesignTokens.BORDER_GRID, true)
	DesignTokens.attach_corner_ticks(self, DesignTokens.ACCENT_AMBER, 10.0, 1.5)
	_build_ui()


func _build_ui() -> void:
	var scroll := ScrollContainer.new()
	scroll.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	scroll.size_flags_vertical = Control.SIZE_EXPAND_FILL
	add_child(scroll)

	var vb := VBoxContainer.new()
	vb.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	vb.add_theme_constant_override("separation", 8)
	scroll.add_child(vb)

	var hdr := HBoxContainer.new()
	hdr.add_theme_constant_override("separation", 8)
	vb.add_child(hdr)
	var eic := TextureRect.new()
	eic.texture = IconLibrary.get_icon("edit")
	eic.custom_minimum_size = Vector2(20, 20)
	eic.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
	hdr.add_child(eic)
	var title := Label.new()
	title.text = "КОНСТРУКТОР: СВОЯ КАРТА И СТРАНА"
	DesignTokens.apply_display(title, 13, true, DesignTokens.ACCENT_AMBER)
	hdr.add_child(title)

	var gen_lbl := Label.new()
	gen_lbl.text = "1. ОСНОВА КАРТЫ"
	DesignTokens.apply_display(gen_lbl, 11, true, DesignTokens.TEXT_SECONDARY)
	vb.add_child(gen_lbl)

	var gen_row := HBoxContainer.new()
	gen_row.add_theme_constant_override("separation", 8)
	vb.add_child(gen_row)
	_seed_spin = SpinBox.new(); _seed_spin.min_value = 1; _seed_spin.max_value = 999999; _seed_spin.value = 2026; _seed_spin.prefix = "Сид: "; _seed_spin.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_nations_spin = SpinBox.new(); _nations_spin.min_value = 4; _nations_spin.max_value = 24; _nations_spin.value = 12; _nations_spin.prefix = "Стран: "; _nations_spin.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	gen_row.add_child(_seed_spin)
	gen_row.add_child(_nations_spin)

	var gen_btns := HBoxContainer.new()
	gen_btns.add_theme_constant_override("separation", 8)
	vb.add_child(gen_btns)
	var btn_proc := Button.new()
	btn_proc.text = "Сгенерировать"
	btn_proc.icon = IconLibrary.get_icon("refresh")
	btn_proc.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	btn_proc.pressed.connect(_on_generate_procedural)
	gen_btns.add_child(btn_proc)

	var btn_real := Button.new()
	btn_real.text = "База: Мир 2026"
	btn_real.icon = IconLibrary.get_icon("globe")
	btn_real.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	btn_real.pressed.connect(_on_load_modern_base)
	gen_btns.add_child(btn_real)

	vb.add_child(HSeparator.new())

	var c_lbl := Label.new()
	c_lbl.text = "2. Своя страна, флаг и паспорт"
	c_lbl.add_theme_color_override("font_color", Color(0.45, 0.78, 1.0))
	vb.add_child(c_lbl)

	_new_country_name = LineEdit.new()
	_new_country_name.placeholder_text = "Название своей страны"
	_new_country_name.text = "Новая Республика"
	vb.add_child(_new_country_name)

	var cap_row := HBoxContainer.new()
	cap_row.add_theme_constant_override("separation", 8)
	vb.add_child(cap_row)
	_new_capital_name = LineEdit.new()
	_new_capital_name.placeholder_text = "Столица"
	_new_capital_name.text = "Столичный Град"
	_new_capital_name.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	cap_row.add_child(_new_capital_name)
	_new_color_btn = ColorPickerButton.new()
	_new_color_btn.color = Color.from_string("#10B981", Color(0.06, 0.72, 0.50))
	_new_color_btn.custom_minimum_size = Vector2(56, 28)
	cap_row.add_child(_new_color_btn)

	var btn_create_c := Button.new()
	btn_create_c.text = "Создать страну и открыть Паспорт"
	btn_create_c.icon = IconLibrary.get_icon("plus")
	btn_create_c.pressed.connect(_on_create_custom_country)
	vb.add_child(btn_create_c)

	var sel_row := HBoxContainer.new()
	sel_row.add_theme_constant_override("separation", 6)
	vb.add_child(sel_row)
	_country_opt = OptionButton.new()
	_country_opt.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_country_opt.item_selected.connect(_on_country_chosen)
	sel_row.add_child(_country_opt)

	var btn_pass := Button.new()
	btn_pass.text = "Паспорт"
	btn_pass.icon = IconLibrary.get_icon("passport")
	btn_pass.pressed.connect(func():
		if passport_dlg != null and _country_opt.selected >= 0 and _country_opt.selected < _country_ids.size():
			passport_dlg.open_for_country(_country_ids[_country_opt.selected], true)
	)
	sel_row.add_child(btn_pass)

	vb.add_child(HSeparator.new())

	var t_lbl := Label.new()
	t_lbl.text = "3. Рисование границ, областей и городов"
	t_lbl.add_theme_color_override("font_color", Color(0.45, 0.78, 1.0))
	vb.add_child(t_lbl)

	var tools_row := HBoxContainer.new()
	tools_row.add_theme_constant_override("separation", 6)
	vb.add_child(tools_row)
	var b_brush := Button.new(); b_brush.text = "Кисть"; b_brush.icon = IconLibrary.get_icon("brush"); b_brush.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	b_brush.pressed.connect(func(): _set_editor_tool("editor_brush"))
	var b_lasso := Button.new(); b_lasso.text = "Лассо"; b_lasso.icon = IconLibrary.get_icon("lasso"); b_lasso.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	b_lasso.pressed.connect(func(): _set_editor_tool("editor_lasso"))
	var b_city := Button.new(); b_city.text = "Город"; b_city.icon = IconLibrary.get_icon("city"); b_city.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	b_city.pressed.connect(func(): _set_editor_tool("editor_city"))
	tools_row.add_child(b_brush)
	tools_row.add_child(b_lasso)
	tools_row.add_child(b_city)

	var rad_row := HBoxContainer.new()
	vb.add_child(rad_row)
	var rl := Label.new(); rl.text = "Радиус кисти:"; rad_row.add_child(rl)
	_brush_slider = HSlider.new(); _brush_slider.min_value = 2; _brush_slider.max_value = 28; _brush_slider.value = 9
	_brush_slider.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_brush_slider.value_changed.connect(func(v):
		if map_ctrl: map_ctrl.editor_brush_radius = float(v)
	)
	rad_row.add_child(_brush_slider)

	_terrain_opt = OptionButton.new()
	for it in ["Рельеф: Не менять (только границы)", "Океан (стереть сушу)", "Равнина", "Лес", "Горы", "Пустыня", "Тундра", "Джунгли"]:
		_terrain_opt.add_item(it)
	_terrain_opt.item_selected.connect(func(idx):
		if map_ctrl: map_ctrl.editor_terrain_override = idx - 1
	)
	vb.add_child(_terrain_opt)

	var r_lbl := Label.new()
	r_lbl.text = "Активная республика / область:"
	vb.add_child(r_lbl)
	_region_opt = OptionButton.new()
	_region_opt.item_selected.connect(_on_region_chosen)
	vb.add_child(_region_opt)

	_reg_name_edit = LineEdit.new(); _reg_name_edit.placeholder_text = "Название республики / области"
	_city_name_edit = LineEdit.new(); _city_name_edit.placeholder_text = "Название города"
	vb.add_child(_reg_name_edit)
	vb.add_child(_city_name_edit)

	var ren_row := HBoxContainer.new()
	ren_row.add_theme_constant_override("separation", 6)
	vb.add_child(ren_row)
	var b_ren := Button.new(); b_ren.text = "Переименовать"; b_ren.icon = IconLibrary.get_icon("check"); b_ren.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	b_ren.pressed.connect(func(): _apply_region_rename(false))
	var b_cap := Button.new(); b_cap.text = "Столица"; b_cap.icon = IconLibrary.get_icon("star")
	b_cap.pressed.connect(func(): _apply_region_rename(true))
	ren_row.add_child(b_ren)
	ren_row.add_child(b_cap)

	_status_lbl = Label.new()
	_status_lbl.autowrap_mode = TextServer.AUTOWRAP_WORD
	_status_lbl.add_theme_font_size_override("font_size", 11)
	_status_lbl.add_theme_color_override("font_color", Color(0.72, 0.82, 0.94))
	_status_lbl.text = "Выберите инструмент (Кисть, Лассо или Город) и редактируйте карту."
	vb.add_child(_status_lbl)

	vb.add_child(HSeparator.new())

	var start_btn := Button.new()
	start_btn.text = "НАЧАТЬ ПАРТИЮ"
	start_btn.icon = IconLibrary.get_icon("play")
	start_btn.custom_minimum_size = Vector2(0, 42)
	DesignTokens.style_chamfer_cta(start_btn, "amber", 9.0, 14, 6)
	start_btn.pressed.connect(func():
		var cid := _get_selected_country_id()
		if map_ctrl:
			map_ctrl.editor_active = false
			map_ctrl.set_tool_mode("select")
		visible = false
		launch_custom_game.emit(cid)
	)
	vb.add_child(start_btn)

	var back_btn := Button.new()
	back_btn.text = "Назад в главное меню"
	back_btn.icon = IconLibrary.get_icon("back")
	back_btn.pressed.connect(func():
		if map_ctrl:
			map_ctrl.editor_active = false
			map_ctrl.set_tool_mode("select")
		visible = false
		back_to_menu.emit()
	)
	vb.add_child(back_btn)


func open_editor(ctrl: WorldMapController, pdlg: CountryPassportDialog) -> void:
	map_ctrl = ctrl
	passport_dlg = pdlg
	if not map_ctrl.editor_city_clicked.is_connected(_on_map_city_placed):
		map_ctrl.editor_city_clicked.connect(_on_map_city_placed)
	visible = true
	map_ctrl.editor_active = true
	if not GameBridge.sim.call("is_initialized"):
		_on_generate_procedural()
	else:
		_refresh_lists()
		_set_editor_tool("editor_lasso")


func _on_generate_procedural() -> void:
	var ok: bool = GameBridge.sim.call("generate_procedural_world",
		int(_seed_spin.value), 1024, 512, int(_nations_spin.value),
		"res://data/technologies.json", "res://data/units.json", GameBridge.difficulty)
	if ok and map_ctrl:
		map_ctrl.bind_world_from_sim("", false)
		_refresh_lists()
		_set_editor_tool("editor_lasso")
		_status_lbl.text = "Сгенерирован новый континентальный мир. Создайте свою страну или переименуйте регионы."


func _on_load_modern_base() -> void:
	var ok: bool = GameBridge.sim.call("load_baked_world",
		"res://data/world_map/ownership_init.png",
		"res://data/world_map/regions.png",
		"res://data/world_map/terrain.png",
		"res://data/world_map/world_metadata.json",
		"res://data/technologies.json", "res://data/units.json", GameBridge.difficulty)
	if ok and map_ctrl:
		map_ctrl.bind_world_from_sim("res://data/world_map/terrain.png", true)
		_refresh_lists()
		_set_editor_tool("editor_lasso")
		_status_lbl.text = "Загружена карта мира 2026: обведите Лассо земли для своей страны."


func _on_create_custom_country() -> void:
	var cname := _new_country_name.text.strip_edges()
	if cname == "": cname = "Своя Страна"
	var cap := _new_capital_name.text.strip_edges()
	if cap == "": cap = "Новая Столица"
	var col_hex := "#" + _new_color_btn.color.to_html(false)
	var cid: int = GameBridge.sim.call("create_custom_country", {
		"name": cname,
		"capital": cap,
		"iso": "MYC",
		"color": col_hex,
		"flag_c1": "#FFFFFF",
		"flag_c2": col_hex,
		"flag_c3": "#1E293B",
		"flag_emblem": "none",
	})
	var rid: int = GameBridge.sim.call("create_custom_region", cid, cname + " (Столичная обл.)", cap, 512.0, 220.0, true)
	_refresh_lists(cid, rid)
	_set_editor_tool("editor_lasso")
	_status_lbl.text = "Страна «%s» создана. Обведите Лассо или кистью её границы." % cname
	if passport_dlg:
		passport_dlg.open_for_country(cid, true)


func _refresh_lists(select_cid: int = -1, select_rid: int = -1) -> void:
	_country_opt.clear()
	_country_ids.clear()
	var cs: Array = GameBridge.sim.call("get_all_countries_summary")
	var pick_idx := 0
	for i in range(cs.size()):
		var c: Dictionary = cs[i]
		var cid := int(c["id"])
		_country_ids.append(cid)
		_country_opt.add_item("%s (%s)" % [str(c["name"]), str(c["capital"])])
		if cid == select_cid:
			pick_idx = i
	if _country_ids.size() > 0:
		_country_opt.selected = pick_idx
		_on_country_chosen(pick_idx, select_rid)


func _get_selected_country_id() -> int:
	if _country_opt.selected >= 0 and _country_opt.selected < _country_ids.size():
		return _country_ids[_country_opt.selected]
	return 1


func _on_country_chosen(idx: int, select_rid: int = -1) -> void:
	if idx < 0 or idx >= _country_ids.size():
		return
	var cid := _country_ids[idx]
	if map_ctrl:
		map_ctrl.editor_country_id = cid
		map_ctrl.selected_country = cid
	_region_opt.clear()
	_region_ids.clear()
	var regs: Array = GameBridge.sim.call("get_country_regions", cid)
	var rpick := 0
	for i in range(regs.size()):
		var r: Dictionary = regs[i]
		var rid := int(r["id"])
		_region_ids.append(rid)
		_region_opt.add_item("%s (г. %s)" % [str(r["name"]), str(r["city"])])
		if rid == select_rid:
			rpick = i
	if _region_ids.size() > 0:
		_region_opt.selected = rpick
		_on_region_chosen(rpick)


func _on_region_chosen(idx: int) -> void:
	if idx < 0 or idx >= _region_ids.size():
		return
	var rid := _region_ids[idx]
	if map_ctrl:
		map_ctrl.editor_region_id = rid
		map_ctrl.selected_region = rid
	var rinfo: Dictionary = GameBridge.sim.call("get_region_info", rid)
	_reg_name_edit.text = str(rinfo.get("name", ""))
	_city_name_edit.text = str(rinfo.get("city", ""))


func _apply_region_rename(make_cap: bool) -> void:
	if _region_opt.selected < 0 or _region_opt.selected >= _region_ids.size():
		return
	var rid := _region_ids[_region_opt.selected]
	GameBridge.sim.call("editor_rename_region_and_city", rid,
		_reg_name_edit.text.strip_edges(), _city_name_edit.text.strip_edges(), make_cap, -1.0, -1.0)
	_on_country_chosen(_country_opt.selected, rid)
	AudioSynth.play_confirm()


func _on_map_city_placed(cell: Vector2) -> void:
	var cid := _get_selected_country_id()
	var rname := _reg_name_edit.text.strip_edges()
	var cname := _city_name_edit.text.strip_edges()
	if rname == "": rname = "Новая область"
	if cname == "": cname = "Новый город"
	var rid: int = GameBridge.sim.call("create_custom_region", cid, rname, cname, cell.x, cell.y, false)
	GameBridge.sim.call("editor_paint_territory", cid, rid, cell.x, cell.y, 8.0, -1)
	_on_country_chosen(_country_opt.selected, rid)
	if map_ctrl:
		map_ctrl._tex_upload_cooldown = 0.0
		map_ctrl._on_sim_state_updated()
	_status_lbl.text = "Добавлена область «%s» с городом %s." % [rname, cname]
	AudioSynth.play_build()


func _set_editor_tool(t: String) -> void:
	if map_ctrl:
		map_ctrl.set_tool_mode(t)
	match t:
		"editor_brush": _status_lbl.text = "Инструмент: Кисть — зажмите ЛКМ и рисуйте границы или рельеф."
		"editor_lasso": _status_lbl.text = "Инструмент: Лассо — обведите любую территорию для выбранной страны."
		"editor_city": _status_lbl.text = "Инструмент: Город — кликните по суше, чтобы основать новую область и город."
