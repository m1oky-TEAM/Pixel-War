class_name SettingsKeybindsDialog
extends PanelContainer
## Settings & Customizable Keybinds Window (Digital HQ style, 0-2 px radii, zero emojis).
## Supports live key capture with Ctrl/Shift/Alt modifiers, conflict detection (Replace / Cancel),
## search/category filtering, per-row reset, full default reset, and camera/display settings.

signal closed()

var _tab_controls_btn: Button
var _tab_general_btn: Button
var _controls_pane: VBoxContainer
var _general_pane: VBoxContainer

var _search_edit: LineEdit
var _cat_filter: String = "Все"
var _cat_btns: Dictionary = {}
var _rows_box: VBoxContainer
var _row_widgets: Dictionary = {} # action_id -> {row, btn, reset_btn, cat, search}

var _conflict_bar: PanelContainer
var _conflict_lbl: Label
var _pending_action_id: String = ""
var _pending_key: int = 0
var _pending_ctrl: bool = false
var _pending_shift: bool = false
var _pending_alt: bool = false
var _capturing_action_id: String = ""

var _sfx_slider: HSlider
var _sfx_val_lbl: Label
var _sfx_check: CheckBox
var _music_slider: HSlider
var _music_val_lbl: Label
var _music_mute_btn: Button
var _music_check: CheckBox
var _discord_check: CheckBox
var _discord_status_lbl: Label

var _pan_slider: HSlider
var _pan_val_lbl: Label
var _zoom_slider: HSlider
var _zoom_val_lbl: Label
var _relief_opt: OptionButton
var _sea_opt: OptionButton
var _flag_fill_opt: OptionButton
var _weather_opt: OptionButton
var _day_night_check: CheckBox
var _fs_check: CheckBox


func _ready() -> void:
	visible = false
	clip_contents = true
	set_anchors_and_offsets_preset(Control.PRESET_CENTER)
	add_theme_stylebox_override("panel", DesignTokens.make_flat(DesignTokens.BG_BASE, DesignTokens.BORDER_HOVER, 1, 1, 16, 14, 6))
	DesignTokens.attach_corner_ticks(self, DesignTokens.ACCENT_AMBER, 10.0, 1.5)
	_build_ui()
	KeybindManager.keybinds_changed.connect(_refresh_binding_labels)
	if MusicController != null and MusicController.has_signal("settings_changed"):
		MusicController.settings_changed.connect(func(_v: float, _on: bool): _sync_general_controls())
	if DiscordPresence != null and DiscordPresence.has_signal("settings_changed"):
		DiscordPresence.settings_changed.connect(func(_on: bool): _sync_general_controls())
	get_viewport().size_changed.connect(_fit_to_viewport)
	_fit_to_viewport()


func _fit_to_viewport() -> void:
	var vp := get_viewport_rect().size
	if vp.x < 100.0 or vp.y < 100.0:
		vp = Vector2(1600, 900)
	var w := minf(840.0, vp.x - 48.0)
	var h := minf(640.0, vp.y - 48.0)
	offset_left = -w * 0.5
	offset_right = w * 0.5
	offset_top = -h * 0.5
	offset_bottom = h * 0.5


func open_dialog(start_tab: String = "controls") -> void:
	_cancel_capture()
	_hide_conflict()
	_sync_general_controls()
	_refresh_binding_labels()
	_set_tab(start_tab)
	_fit_to_viewport()
	visible = true
	move_to_front()


func close_dialog() -> void:
	_cancel_capture()
	_hide_conflict()
	visible = false
	closed.emit()


func _build_ui() -> void:
	var root := VBoxContainer.new()
	root.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	root.size_flags_vertical = Control.SIZE_EXPAND_FILL
	root.add_theme_constant_override("separation", 10)
	add_child(root)

	# Header
	var hdr := HBoxContainer.new()
	hdr.add_theme_constant_override("separation", 8)
	root.add_child(hdr)

	var ic := TextureRect.new()
	ic.texture = IconLibrary.get_icon("keyboard")
	ic.custom_minimum_size = Vector2(18, 18)
	ic.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
	ic.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
	ic.modulate = DesignTokens.ACCENT_AMBER
	hdr.add_child(ic)

	var title := Label.new()
	title.text = "НАСТРОЙКИ И УПРАВЛЕНИЕ (КЛАВИШИ)"
	title.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	DesignTokens.apply_display(title, 15, true, DesignTokens.TEXT_PRIMARY)
	hdr.add_child(title)

	var close_b := Button.new()
	close_b.icon = IconLibrary.get_icon("close")
	close_b.tooltip_text = "Закрыть (Esc)"
	DesignTokens.style_button(close_b, "normal", 6, 4)
	close_b.pressed.connect(close_dialog)
	hdr.add_child(close_b)

	# Section switch bar
	var tabs := HBoxContainer.new()
	tabs.add_theme_constant_override("separation", 6)
	root.add_child(tabs)

	_tab_controls_btn = Button.new()
	_tab_controls_btn.text = "Управление (Клавиши)"
	_tab_controls_btn.icon = IconLibrary.get_icon("keyboard")
	_tab_controls_btn.custom_minimum_size = Vector2(0, 32)
	_tab_controls_btn.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_tab_controls_btn.pressed.connect(func(): _set_tab("controls"); AudioSynth.play_click())
	tabs.add_child(_tab_controls_btn)

	_tab_general_btn = Button.new()
	_tab_general_btn.text = "Звук, камера и экран"
	_tab_general_btn.icon = IconLibrary.get_icon("settings")
	_tab_general_btn.custom_minimum_size = Vector2(0, 32)
	_tab_general_btn.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_tab_general_btn.pressed.connect(func(): _set_tab("general"); AudioSynth.play_click())
	tabs.add_child(_tab_general_btn)

	# ==================== CONTROLS PANE ====================
	_controls_pane = VBoxContainer.new()
	_controls_pane.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_controls_pane.size_flags_vertical = Control.SIZE_EXPAND_FILL
	_controls_pane.add_theme_constant_override("separation", 8)
	root.add_child(_controls_pane)

	var tool_row := HBoxContainer.new()
	tool_row.add_theme_constant_override("separation", 6)
	_controls_pane.add_child(tool_row)

	_search_edit = LineEdit.new()
	_search_edit.placeholder_text = "Поиск действия или клавиши..."
	_search_edit.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_search_edit.clear_button_enabled = true
	_search_edit.text_changed.connect(func(_t): _apply_filter())
	tool_row.add_child(_search_edit)

	var reset_all_b := Button.new()
	reset_all_b.text = "Сбросить все к умолчанию"
	reset_all_b.icon = IconLibrary.get_icon("refresh")
	DesignTokens.style_button(reset_all_b, "danger", 10, 5)
	DesignTokens.apply_ui(reset_all_b, 11, "medium", DesignTokens.TEXT_PRIMARY)
	reset_all_b.pressed.connect(func():
		_cancel_capture()
		_hide_conflict()
		KeybindManager.reset_all_defaults()
		AudioSynth.play_confirm()
	)
	tool_row.add_child(reset_all_b)

	# Category filter row
	var cat_row := HFlowContainer.new()
	cat_row.add_theme_constant_override("h_separation", 4)
	cat_row.add_theme_constant_override("v_separation", 4)
	_controls_pane.add_child(cat_row)

	for cname in ["Все", "Камера", "Время", "Окна и вкладки", "Армия и удары", "Слои карты", "Система"]:
		var cb := Button.new()
		cb.text = cname
		cb.custom_minimum_size = Vector2(0, 24)
		DesignTokens.apply_ui(cb, 10, "medium", DesignTokens.TEXT_PRIMARY)
		var cap_c: String = cname
		cb.pressed.connect(func():
			_cat_filter = cap_c
			_update_cat_btn_styles()
			_apply_filter()
			AudioSynth.play_click()
		)
		cat_row.add_child(cb)
		_cat_btns[cname] = cb
	_update_cat_btn_styles()

	# Conflict resolution banner (hidden unless a conflict occurs)
	_conflict_bar = PanelContainer.new()
	_conflict_bar.visible = false
	_conflict_bar.add_theme_stylebox_override("panel", DesignTokens.make_flat_edges(DesignTokens.BG_AMBER_DIM, DesignTokens.ACCENT_AMBER, 3, 1, 1, 1, 1, 10, 6))
	_controls_pane.add_child(_conflict_bar)

	var chb := HBoxContainer.new()
	chb.add_theme_constant_override("separation", 8)
	_conflict_bar.add_child(chb)

	_conflict_lbl = Label.new()
	_conflict_lbl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_conflict_lbl.autowrap_mode = TextServer.AUTOWRAP_WORD
	_conflict_lbl.custom_minimum_size = Vector2(10, 0)
	DesignTokens.apply_ui(_conflict_lbl, 11, "medium", DesignTokens.TEXT_BRIGHT)
	chb.add_child(_conflict_lbl)

	var rep_b := Button.new()
	rep_b.text = "Заменить"
	DesignTokens.style_button(rep_b, "amber", 10, 4)
	rep_b.pressed.connect(_confirm_conflict_replace)
	chb.add_child(rep_b)

	var can_b := Button.new()
	can_b.text = "Отмена"
	DesignTokens.style_button(can_b, "normal", 10, 4)
	can_b.pressed.connect(_hide_conflict)
	chb.add_child(can_b)

	var hint := Label.new()
	hint.text = "Кликните по клавише для переназначения (поддерживаются Ctrl / Shift / Alt; Esc — отмена, Backspace — очистить)."
	hint.autowrap_mode = TextServer.AUTOWRAP_WORD
	hint.custom_minimum_size = Vector2(10, 0)
	DesignTokens.apply_ui(hint, 10, "regular", DesignTokens.TEXT_SECONDARY)
	_controls_pane.add_child(hint)

	# Scrollable list of actions
	var scroll := ScrollContainer.new()
	scroll.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	scroll.size_flags_vertical = Control.SIZE_EXPAND_FILL
	scroll.horizontal_scroll_mode = ScrollContainer.SCROLL_MODE_DISABLED
	_controls_pane.add_child(scroll)

	_rows_box = VBoxContainer.new()
	_rows_box.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_rows_box.add_theme_constant_override("separation", 4)
	scroll.add_child(_rows_box)

	var last_cat := ""
	for entry in KeybindManager.get_schema():
		var aid := str(entry["id"])
		var cat := str(entry["cat"])
		var lbl_txt := str(entry["label"])
		if cat != last_cat:
			last_cat = cat
			var gh := Label.new()
			gh.text = cat.to_upper()
			gh.set_meta("cat_hdr", cat)
			DesignTokens.apply_display(gh, 11, true, DesignTokens.ACCENT_AMBER)
			_rows_box.add_child(gh)

		var card := PanelContainer.new()
		card.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		card.add_theme_stylebox_override("panel", DesignTokens.make_flat(DesignTokens.BG_ELEVATED, DesignTokens.BORDER_GRID, 1, 1, 10, 5))
		_rows_box.add_child(card)

		var rh := HBoxContainer.new()
		rh.add_theme_constant_override("separation", 8)
		card.add_child(rh)

		var albl := Label.new()
		albl.text = lbl_txt
		albl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		albl.clip_text = true
		albl.text_overrun_behavior = TextServer.OVERRUN_TRIM_ELLIPSIS
		DesignTokens.apply_ui(albl, 12, "medium", DesignTokens.TEXT_PRIMARY)
		rh.add_child(albl)

		var kbtn := Button.new()
		kbtn.custom_minimum_size = Vector2(148, 28)
		kbtn.clip_text = true
		DesignTokens.style_button(kbtn, "recessed", 8, 3)
		DesignTokens.apply_mono(kbtn, 11, true, DesignTokens.TEXT_BRIGHT)
		var cap_aid: String = aid
		kbtn.pressed.connect(func(): _begin_capture(cap_aid))
		rh.add_child(kbtn)

		var rbtn := Button.new()
		rbtn.text = "Сбросить"
		rbtn.custom_minimum_size = Vector2(82, 28)
		DesignTokens.style_button(rbtn, "normal", 6, 3)
		DesignTokens.apply_ui(rbtn, 10, "medium", DesignTokens.TEXT_SECONDARY)
		rbtn.pressed.connect(func():
			_cancel_capture()
			_hide_conflict()
			KeybindManager.reset_binding(cap_aid)
			AudioSynth.play_click()
		)
		rh.add_child(rbtn)

		_row_widgets[aid] = {
			"row": card,
			"btn": kbtn,
			"reset_btn": rbtn,
			"cat": cat,
			"search": (lbl_txt + " " + cat + " " + aid).to_lower(),
		}

	# ==================== GENERAL (AUDIO, DISCORD, CAMERA & DISPLAY) PANE ====================
	_general_pane = VBoxContainer.new()
	_general_pane.visible = false
	_general_pane.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_general_pane.size_flags_vertical = Control.SIZE_EXPAND_FILL
	_general_pane.add_theme_constant_override("separation", 10)
	root.add_child(_general_pane)

	var gscroll := ScrollContainer.new()
	gscroll.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	gscroll.size_flags_vertical = Control.SIZE_EXPAND_FILL
	gscroll.horizontal_scroll_mode = ScrollContainer.SCROLL_MODE_DISABLED
	_general_pane.add_child(gscroll)

	var gstack := VBoxContainer.new()
	gstack.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	gstack.add_theme_constant_override("separation", 10)
	gscroll.add_child(gstack)

	# --- Audio & Discord Card ---
	var acard := PanelContainer.new()
	acard.add_theme_stylebox_override("panel", DesignTokens.make_flat(DesignTokens.BG_ELEVATED, DesignTokens.BORDER_GRID, 1, 1, 14, 12))
	gstack.add_child(acard)

	var avb := VBoxContainer.new()
	avb.add_theme_constant_override("separation", 9)
	acard.add_child(avb)

	var ah1 := Label.new()
	ah1.text = "ЗВУК, МУЗЫКА И DISCORD"
	DesignTokens.apply_display(ah1, 12, true, DesignTokens.ACCENT_AMBER)
	avb.add_child(ah1)

	var sfx_r := HBoxContainer.new()
	sfx_r.add_theme_constant_override("separation", 8)
	avb.add_child(sfx_r)
	var sfx_l := Label.new()
	sfx_l.text = "Громкость звуков (SFX):"
	sfx_l.custom_minimum_size = Vector2(220, 0)
	DesignTokens.apply_ui(sfx_l, 12, "regular", DesignTokens.TEXT_PRIMARY)
	sfx_r.add_child(sfx_l)
	_sfx_slider = HSlider.new()
	_sfx_slider.min_value = 0.0
	_sfx_slider.max_value = 100.0
	_sfx_slider.step = 1.0
	_sfx_slider.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_sfx_slider.value_changed.connect(func(v: float):
		AudioSynth.set_volume_percent(v)
		_sfx_val_lbl.text = "%d%%" % int(round(v))
		GameBridge.save_player_profile()
	)
	sfx_r.add_child(_sfx_slider)
	_sfx_val_lbl = Label.new()
	_sfx_val_lbl.custom_minimum_size = Vector2(46, 0)
	_sfx_val_lbl.horizontal_alignment = HORIZONTAL_ALIGNMENT_RIGHT
	DesignTokens.apply_mono(_sfx_val_lbl, 12, true, DesignTokens.ACCENT_AMBER)
	sfx_r.add_child(_sfx_val_lbl)
	var sfx_pad := Control.new()
	sfx_pad.custom_minimum_size = Vector2(28, 28)
	sfx_r.add_child(sfx_pad)

	var mus_r := HBoxContainer.new()
	mus_r.add_theme_constant_override("separation", 8)
	avb.add_child(mus_r)
	var mus_l := Label.new()
	mus_l.text = "Громкость музыки:"
	mus_l.custom_minimum_size = Vector2(220, 0)
	DesignTokens.apply_ui(mus_l, 12, "regular", DesignTokens.TEXT_PRIMARY)
	mus_r.add_child(mus_l)
	_music_slider = HSlider.new()
	_music_slider.min_value = 0.0
	_music_slider.max_value = 100.0
	_music_slider.step = 1.0
	_music_slider.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_music_slider.value_changed.connect(func(v: float):
		if MusicController != null:
			MusicController.set_volume_percent(v, true)
		_music_val_lbl.text = "%d%%" % int(round(v))
	)
	mus_r.add_child(_music_slider)
	_music_val_lbl = Label.new()
	_music_val_lbl.custom_minimum_size = Vector2(46, 0)
	_music_val_lbl.horizontal_alignment = HORIZONTAL_ALIGNMENT_RIGHT
	DesignTokens.apply_mono(_music_val_lbl, 12, true, DesignTokens.ACCENT_AMBER)
	mus_r.add_child(_music_val_lbl)
	_music_mute_btn = Button.new()
	_music_mute_btn.custom_minimum_size = Vector2(28, 28)
	_music_mute_btn.icon_alignment = HORIZONTAL_ALIGNMENT_CENTER
	_music_mute_btn.tooltip_text = "Быстрое выключение / включение музыки"
	DesignTokens.style_button(_music_mute_btn, "recessed", 4, 2)
	_music_mute_btn.pressed.connect(func():
		if MusicController != null:
			MusicController.toggle_music_enabled(true)
		AudioSynth.play_click()
	)
	mus_r.add_child(_music_mute_btn)

	var toggles_r := HBoxContainer.new()
	toggles_r.add_theme_constant_override("separation", 20)
	avb.add_child(toggles_r)

	_sfx_check = CheckBox.new()
	_sfx_check.text = "Звуковые эффекты: Вкл / Выкл"
	DesignTokens.apply_ui(_sfx_check, 12, "medium", DesignTokens.TEXT_PRIMARY)
	_sfx_check.toggled.connect(func(on: bool):
		AudioSynth.set_muted(not on)
		GameBridge.save_player_profile()
	)
	toggles_r.add_child(_sfx_check)

	_music_check = CheckBox.new()
	_music_check.text = "Музыка: Вкл / Выкл"
	DesignTokens.apply_ui(_music_check, 12, "medium", DesignTokens.TEXT_PRIMARY)
	_music_check.toggled.connect(func(on: bool):
		if MusicController != null:
			MusicController.set_music_enabled(on, true)
	)
	toggles_r.add_child(_music_check)

	var disc_r := HBoxContainer.new()
	disc_r.add_theme_constant_override("separation", 12)
	avb.add_child(disc_r)
	_discord_check = CheckBox.new()
	_discord_check.text = "Показывать статус в Discord"
	DesignTokens.apply_ui(_discord_check, 12, "medium", DesignTokens.TEXT_PRIMARY)
	_discord_check.toggled.connect(func(on: bool):
		if DiscordPresence != null:
			DiscordPresence.set_presence_enabled(on, true)
	)
	disc_r.add_child(_discord_check)
	_discord_status_lbl = Label.new()
	_discord_status_lbl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_discord_status_lbl.horizontal_alignment = HORIZONTAL_ALIGNMENT_RIGHT
	_discord_status_lbl.clip_text = true
	_discord_status_lbl.text_overrun_behavior = TextServer.OVERRUN_TRIM_ELLIPSIS
	DesignTokens.apply_mono(_discord_status_lbl, 10, false, DesignTokens.TEXT_SECONDARY)
	disc_r.add_child(_discord_status_lbl)

	# --- Camera & Display Card ---
	var gcard := PanelContainer.new()
	gcard.add_theme_stylebox_override("panel", DesignTokens.make_flat(DesignTokens.BG_ELEVATED, DesignTokens.BORDER_GRID, 1, 1, 14, 12))
	gstack.add_child(gcard)

	var gvb := VBoxContainer.new()
	gvb.add_theme_constant_override("separation", 10)
	gcard.add_child(gvb)

	var gh1 := Label.new()
	gh1.text = "КАМЕРА И ОТОБРАЖЕНИЕ"
	DesignTokens.apply_display(gh1, 12, true, DesignTokens.ACCENT_AMBER)
	gvb.add_child(gh1)

	var pr := HBoxContainer.new()
	pr.add_theme_constant_override("separation", 8)
	gvb.add_child(pr)
	var pl := Label.new()
	pl.text = "Скорость перемещения камеры:"
	pl.custom_minimum_size = Vector2(230, 0)
	DesignTokens.apply_ui(pl, 12, "regular", DesignTokens.TEXT_PRIMARY)
	pr.add_child(pl)
	_pan_slider = HSlider.new()
	_pan_slider.min_value = 0.4
	_pan_slider.max_value = 2.5
	_pan_slider.step = 0.1
	_pan_slider.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_pan_slider.value_changed.connect(func(v: float):
		GameBridge.cam_pan_sensitivity = v
		_pan_val_lbl.text = "%.1fx" % v
		GameBridge.save_player_profile()
	)
	pr.add_child(_pan_slider)
	_pan_val_lbl = Label.new()
	_pan_val_lbl.custom_minimum_size = Vector2(48, 0)
	DesignTokens.apply_mono(_pan_val_lbl, 12, true, DesignTokens.ACCENT_AMBER)
	pr.add_child(_pan_val_lbl)

	var zr := HBoxContainer.new()
	zr.add_theme_constant_override("separation", 8)
	gvb.add_child(zr)
	var zl := Label.new()
	zl.text = "Скорость приближения (зум):"
	zl.custom_minimum_size = Vector2(230, 0)
	DesignTokens.apply_ui(zl, 12, "regular", DesignTokens.TEXT_PRIMARY)
	zr.add_child(zl)
	_zoom_slider = HSlider.new()
	_zoom_slider.min_value = 0.5
	_zoom_slider.max_value = 2.2
	_zoom_slider.step = 0.1
	_zoom_slider.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_zoom_slider.value_changed.connect(func(v: float):
		GameBridge.cam_zoom_speed = v
		_zoom_val_lbl.text = "%.1fx" % v
		GameBridge.save_player_profile()
	)
	zr.add_child(_zoom_slider)
	_zoom_val_lbl = Label.new()
	_zoom_val_lbl.custom_minimum_size = Vector2(48, 0)
	DesignTokens.apply_mono(_zoom_val_lbl, 12, true, DesignTokens.ACCENT_AMBER)
	zr.add_child(_zoom_val_lbl)

	var rr := HBoxContainer.new()
	rr.add_theme_constant_override("separation", 8)
	gvb.add_child(rr)
	var rl := Label.new()
	rl.text = "Рельеф карты (3D):"
	rl.custom_minimum_size = Vector2(230, 0)
	DesignTokens.apply_ui(rl, 12, "regular", DesignTokens.TEXT_PRIMARY)
	rr.add_child(rl)
	_relief_opt = OptionButton.new()
	_relief_opt.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_relief_opt.add_item("Выкл (плоская карта)", 0)
	_relief_opt.add_item("Обычный (нормали + AO)", 1)
	_relief_opt.add_item("Высокий (нормали + AO + тени)", 2)
	_relief_opt.item_selected.connect(func(idx: int):
		GameBridge.set_map_relief_quality(idx)
		AudioSynth.play_click()
	)
	rr.add_child(_relief_opt)

	var sr := HBoxContainer.new()
	sr.add_theme_constant_override("separation", 8)
	gvb.add_child(sr)
	var sl := Label.new()
	sl.text = "Анимация моря:"
	sl.custom_minimum_size = Vector2(230, 0)
	DesignTokens.apply_ui(sl, 12, "regular", DesignTokens.TEXT_PRIMARY)
	sr.add_child(sl)
	_sea_opt = OptionButton.new()
	_sea_opt.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_sea_opt.add_item("Выкл (статичная вода)", 0)
	_sea_opt.add_item("Обычный (волны и пена у берега)", 1)
	_sea_opt.add_item("Высокий (волны, блики, живность, следы кораблей)", 2)
	_sea_opt.item_selected.connect(func(idx: int):
		GameBridge.set_sea_animation_quality(idx)
		AudioSynth.play_click()
	)
	sr.add_child(_sea_opt)

	var fr := HBoxContainer.new()
	fr.add_theme_constant_override("separation", 8)
	gvb.add_child(fr)
	var fl := Label.new()
	fl.text = "Фон территорий на карте:"
	fl.custom_minimum_size = Vector2(230, 0)
	DesignTokens.apply_ui(fl, 12, "regular", DesignTokens.TEXT_PRIMARY)
	fr.add_child(fl)
	_flag_fill_opt = OptionButton.new()
	_flag_fill_opt.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_flag_fill_opt.add_item("Цвет страны (и флаг по галочке в паспорте)", 0)
	_flag_fill_opt.add_item("Флаги всех стран на карте мира", 1)
	_flag_fill_opt.item_selected.connect(func(idx: int):
		GameBridge.set_map_flag_fill_global(idx == 1)
		AudioSynth.play_click()
	)
	fr.add_child(_flag_fill_opt)

	var wr := HBoxContainer.new()
	wr.add_theme_constant_override("separation", 8)
	gvb.add_child(wr)
	var wl := Label.new()
	wl.text = "Погода и облака:"
	wl.custom_minimum_size = Vector2(230, 0)
	DesignTokens.apply_ui(wl, 12, "regular", DesignTokens.TEXT_PRIMARY)
	wr.add_child(wl)
	_weather_opt = OptionButton.new()
	_weather_opt.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_weather_opt.add_item("Выкл (чистая карта)", 0)
	_weather_opt.add_item("Обычный (облака и сезоны)", 1)
	_weather_opt.add_item("Высокий (облака, сезоны, дождь/снег с ветром)", 2)
	_weather_opt.tooltip_text = "Только визуальный слой — боевые и погодные модификаторы симуляции всегда едины в SP и MP."
	_weather_opt.item_selected.connect(func(idx: int):
		GameBridge.set_weather_visual_quality(idx)
		AudioSynth.play_click()
	)
	wr.add_child(_weather_opt)

	_day_night_check = CheckBox.new()
	_day_night_check.text = "Смена дня и ночи (визуал, авто-антистроб на 4x–5x)"
	_day_night_check.tooltip_text = "Визуальный терминатор и огни городов. Не влияет на боевые модификаторы и state_hash."
	DesignTokens.apply_ui(_day_night_check, 12, "medium", DesignTokens.TEXT_PRIMARY)
	_day_night_check.toggled.connect(func(on: bool):
		GameBridge.set_day_night_visual_enabled(on)
		AudioSynth.play_click()
	)
	gvb.add_child(_day_night_check)

	_fs_check = CheckBox.new()
	_fs_check.text = "Полноэкранный режим (переключение: %s)" % KeybindManager.get_badge_text("sys_fullscreen")
	DesignTokens.apply_ui(_fs_check, 12, "medium", DesignTokens.TEXT_PRIMARY)
	_fs_check.toggled.connect(func(on: bool):
		DisplayServer.window_set_mode(DisplayServer.WINDOW_MODE_FULLSCREEN if on else DisplayServer.WINDOW_MODE_WINDOWED)
	)
	gvb.add_child(_fs_check)

	_refresh_binding_labels()


func _set_tab(t: String) -> void:
	var is_ctrl := (t == "controls")
	_controls_pane.visible = is_ctrl
	_general_pane.visible = not is_ctrl
	DesignTokens.style_button(_tab_controls_btn, "amber" if is_ctrl else "recessed", 10, 5)
	DesignTokens.style_button(_tab_general_btn, "amber" if not is_ctrl else "recessed", 10, 5)


func _update_cat_btn_styles() -> void:
	for k in _cat_btns.keys():
		var b: Button = _cat_btns[k]
		DesignTokens.style_button(b, "amber" if str(k) == _cat_filter else "recessed", 8, 3)


func _sync_general_controls() -> void:
	if _sfx_slider != null:
		_sfx_slider.set_value_no_signal(AudioSynth.get_volume_percent())
		_sfx_val_lbl.text = "%d%%" % int(round(AudioSynth.get_volume_percent()))
	if _sfx_check != null:
		_sfx_check.set_pressed_no_signal(not AudioSynth.is_muted())
	if MusicController != null:
		var mvol: float = MusicController.get_volume_percent()
		var mon: bool = MusicController.is_music_enabled()
		if _music_slider != null:
			_music_slider.set_value_no_signal(mvol)
			_music_val_lbl.text = "%d%%" % int(round(mvol))
		if _music_check != null:
			_music_check.set_pressed_no_signal(mon)
		if _music_mute_btn != null:
			_music_mute_btn.icon = IconLibrary.get_icon("music_on" if mon else "music_off")
			var ic_col := DesignTokens.ACCENT_AMBER if mon else DesignTokens.TEXT_DISABLED
			_music_mute_btn.add_theme_color_override("icon_normal_color", ic_col)
			_music_mute_btn.add_theme_color_override("icon_hover_color", DesignTokens.TEXT_BRIGHT if mon else DesignTokens.TEXT_PRIMARY)
			_music_mute_btn.add_theme_color_override("icon_pressed_color", ic_col)
	if DiscordPresence != null:
		var don: bool = DiscordPresence.is_presence_enabled()
		if _discord_check != null:
			_discord_check.set_pressed_no_signal(don)
		if _discord_status_lbl != null:
			var dst: Dictionary = DiscordPresence.get_status()
			if not don:
				_discord_status_lbl.text = "Отключено"
				_discord_status_lbl.add_theme_color_override("font_color", DesignTokens.TEXT_DISABLED)
			elif not bool(dst.get("app_id_configured", false)):
				_discord_status_lbl.text = "Ожидание Application ID"
				_discord_status_lbl.add_theme_color_override("font_color", DesignTokens.TEXT_SECONDARY)
			elif bool(dst.get("connected", false)):
				_discord_status_lbl.text = "Discord подключён"
				_discord_status_lbl.add_theme_color_override("font_color", DesignTokens.ACCENT_GREEN)
			else:
				_discord_status_lbl.text = "Ожидание клиента Discord"
				_discord_status_lbl.add_theme_color_override("font_color", DesignTokens.TEXT_SECONDARY)
	if _pan_slider != null:
		_pan_slider.set_value_no_signal(GameBridge.cam_pan_sensitivity)
		_pan_val_lbl.text = "%.1fx" % GameBridge.cam_pan_sensitivity
	if _zoom_slider != null:
		_zoom_slider.set_value_no_signal(GameBridge.cam_zoom_speed)
		_zoom_val_lbl.text = "%.1fx" % GameBridge.cam_zoom_speed
	if _relief_opt != null:
		_relief_opt.selected = clampi(GameBridge.map_relief_quality, 0, 2)
	if _sea_opt != null:
		_sea_opt.selected = clampi(GameBridge.sea_animation_quality, 0, 2)
	if _flag_fill_opt != null:
		_flag_fill_opt.selected = 1 if GameBridge.map_flag_fill_global else 0
	if _weather_opt != null:
		_weather_opt.selected = clampi(GameBridge.weather_visual_quality, 0, 2)
	if _day_night_check != null:
		_day_night_check.set_pressed_no_signal(GameBridge.day_night_visual_enabled)
	if _fs_check != null:
		var wm := DisplayServer.window_get_mode()
		_fs_check.set_pressed_no_signal(wm == DisplayServer.WINDOW_MODE_FULLSCREEN or wm == DisplayServer.WINDOW_MODE_EXCLUSIVE_FULLSCREEN)


func _refresh_binding_labels() -> void:
	for aid in _row_widgets.keys():
		var w: Dictionary = _row_widgets[aid]
		var btn: Button = w["btn"]
		if _capturing_action_id == str(aid):
			btn.text = "Нажмите клавишу..."
			DesignTokens.style_button(btn, "amber", 8, 3)
		else:
			var bt := KeybindManager.get_badge_text(str(aid))
			btn.text = bt if bt != "" else "Не назначено"
			DesignTokens.style_button(btn, "recessed", 8, 3)
			btn.add_theme_color_override("font_color", DesignTokens.TEXT_BRIGHT if bt != "" else DesignTokens.TEXT_DISABLED)
	if _fs_check != null:
		_fs_check.text = "Полноэкранный режим (переключение: %s)" % KeybindManager.get_badge_text("sys_fullscreen")


func _apply_filter() -> void:
	var q := _search_edit.text.strip_edges().to_lower() if _search_edit != null else ""
	var visible_cats: Dictionary = {}
	for aid in _row_widgets.keys():
		var w: Dictionary = _row_widgets[aid]
		var cat: String = str(w["cat"])
		var match_cat := (_cat_filter == "Все" or cat == _cat_filter)
		var bt := KeybindManager.get_badge_text(str(aid)).to_lower()
		var match_q := (q == "" or str(w["search"]).find(q) >= 0 or bt.find(q) >= 0)
		var show_row := match_cat and match_q
		(w["row"] as Control).visible = show_row
		if show_row:
			visible_cats[cat] = true
	for ch in _rows_box.get_children():
		if ch.has_meta("cat_hdr"):
			ch.visible = visible_cats.has(str(ch.get_meta("cat_hdr")))


func _begin_capture(action_id: String) -> void:
	_hide_conflict()
	_capturing_action_id = action_id
	KeybindManager.is_capturing_rebind = true
	_refresh_binding_labels()
	AudioSynth.play_click()


func _cancel_capture() -> void:
	_capturing_action_id = ""
	KeybindManager.is_capturing_rebind = false
	_refresh_binding_labels()


func _hide_conflict() -> void:
	_conflict_bar.visible = false
	_pending_action_id = ""
	_pending_key = 0


func _confirm_conflict_replace() -> void:
	if _pending_action_id != "" and _pending_key > 0:
		KeybindManager.set_binding(_pending_action_id, _pending_key, _pending_ctrl, _pending_shift, _pending_alt, true)
		AudioSynth.play_confirm()
	_hide_conflict()


func _input(event: InputEvent) -> void:
	if not visible or _capturing_action_id == "":
		return
	if event is InputEventKey and event.pressed and not event.echo:
		var kev := event as InputEventKey
		var pk := kev.physical_keycode if kev.physical_keycode != 0 else kev.keycode
		get_viewport().set_input_as_handled()
		if pk == KEY_ESCAPE:
			_cancel_capture()
			AudioSynth.play_click()
			return
		if pk == KEY_BACKSPACE:
			var aid_c := _capturing_action_id
			_cancel_capture()
			KeybindManager.clear_binding(aid_c)
			AudioSynth.play_click()
			return
		# Ignore lone Ctrl/Alt (allow Shift only if rebinding cam_fast)
		if pk == KEY_CTRL or pk == KEY_ALT or (pk == KEY_SHIFT and _capturing_action_id != "cam_fast"):
			return
		var aid := _capturing_action_id
		var use_ctrl := kev.ctrl_pressed and pk != KEY_CTRL
		var use_shift := kev.shift_pressed and pk != KEY_SHIFT
		var use_alt := kev.alt_pressed and pk != KEY_ALT
		_cancel_capture()
		var conf := KeybindManager.find_conflict(pk, use_ctrl, use_shift, use_alt, aid)
		if conf != "":
			_pending_action_id = aid
			_pending_key = pk
			_pending_ctrl = use_ctrl
			_pending_shift = use_shift
			_pending_alt = use_alt
			var combo := KeybindManager.format_key_combo(pk, use_ctrl, use_shift, use_alt)
			_conflict_lbl.text = "Занято: %s используется действием «%s». Заменить?" % [combo, KeybindManager.get_action_label(conf)]
			_conflict_bar.visible = true
			AudioSynth.play_diplo_reject()
		else:
			KeybindManager.set_binding(aid, pk, use_ctrl, use_shift, use_alt, false)
			AudioSynth.play_confirm()
