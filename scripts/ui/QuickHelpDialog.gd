class_name QuickHelpDialog
extends PanelContainer
## Compact 1-screen Beginner Field Manual (F7 / ? button) in 4 clear steps.
## Dynamically reads current keybind badges from KeybindManager (zero emojis, 0-2 px radii).

signal open_keybinds_requested()

var _cards_grid: GridContainer
var _step_bodies: Array[Label] = []


func _ready() -> void:
	visible = false
	clip_contents = true
	set_anchors_and_offsets_preset(Control.PRESET_CENTER)
	add_theme_stylebox_override("panel", DesignTokens.make_flat(DesignTokens.BG_BASE, DesignTokens.ACCENT_AMBER, 1, 1, 16, 14, 6))
	DesignTokens.attach_corner_ticks(self, DesignTokens.ACCENT_AMBER, 10.0, 1.5)
	_build_ui()
	KeybindManager.keybinds_changed.connect(_refresh_texts)
	get_viewport().size_changed.connect(_fit_to_viewport)
	_fit_to_viewport()


func _fit_to_viewport() -> void:
	var vp := get_viewport_rect().size
	if vp.x < 100.0 or vp.y < 100.0:
		vp = Vector2(1600, 900)
	var w := minf(840.0, vp.x - 48.0)
	var h := minf(560.0, vp.y - 48.0)
	offset_left = -w * 0.5
	offset_right = w * 0.5
	offset_top = -h * 0.5
	offset_bottom = h * 0.5
	if _cards_grid != null:
		_cards_grid.columns = 1 if w < 640.0 else 2


func open_dialog() -> void:
	_refresh_texts()
	_fit_to_viewport()
	visible = true
	move_to_front()


func close_dialog() -> void:
	visible = false


func _build_ui() -> void:
	var root := VBoxContainer.new()
	root.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	root.size_flags_vertical = Control.SIZE_EXPAND_FILL
	root.add_theme_constant_override("separation", 10)
	add_child(root)

	var hdr := HBoxContainer.new()
	hdr.add_theme_constant_override("separation", 8)
	root.add_child(hdr)

	var ic := TextureRect.new()
	ic.texture = IconLibrary.get_icon("help")
	ic.custom_minimum_size = Vector2(18, 18)
	ic.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
	ic.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
	ic.modulate = DesignTokens.ACCENT_AMBER
	hdr.add_child(ic)

	var title := Label.new()
	title.text = "ПАМЯТКА КОМАНДИРА — КАК ИГРАТЬ ЗА 4 ШАГА"
	title.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	DesignTokens.apply_display(title, 15, true, DesignTokens.TEXT_PRIMARY)
	hdr.add_child(title)

	var close_b := Button.new()
	close_b.icon = IconLibrary.get_icon("close")
	close_b.tooltip_text = "Закрыть (Esc)"
	DesignTokens.style_button(close_b, "normal", 6, 4)
	close_b.pressed.connect(close_dialog)
	hdr.add_child(close_b)

	var scroll := ScrollContainer.new()
	scroll.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	scroll.size_flags_vertical = Control.SIZE_EXPAND_FILL
	scroll.horizontal_scroll_mode = ScrollContainer.SCROLL_MODE_DISABLED
	root.add_child(scroll)

	_cards_grid = GridContainer.new()
	_cards_grid.columns = 2
	_cards_grid.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_cards_grid.add_theme_constant_override("h_separation", 10)
	_cards_grid.add_theme_constant_override("v_separation", 10)
	scroll.add_child(_cards_grid)

	var defs := [
		["1. РЕСУРСЫ И ТОПЛИВО", "oil", DesignTokens.ACCENT_AMBER],
		["2. СТРОЙКА И АРМИЯ", "military", DesignTokens.ACCENT_RED],
		["3. НАУКА И ЭКОНОМИКА", "tech_tree", DesignTokens.ACCENT_BLUE],
		["4. ПОМОЩЬ ДРУЗЬЯМ И КЛАВИШИ", "transfer_aid", DesignTokens.ACCENT_GREEN],
	]
	for d in defs:
		var card := PanelContainer.new()
		card.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		card.size_flags_vertical = Control.SIZE_EXPAND_FILL
		card.add_theme_stylebox_override("panel", DesignTokens.make_flat_edges(DesignTokens.BG_ELEVATED, d[2], 3, 1, 1, 1, 1, 12, 10))
		_cards_grid.add_child(card)

		var vb := VBoxContainer.new()
		vb.add_theme_constant_override("separation", 6)
		card.add_child(vb)

		var ch := HBoxContainer.new()
		ch.add_theme_constant_override("separation", 6)
		vb.add_child(ch)

		var cic := TextureRect.new()
		cic.texture = IconLibrary.get_icon(str(d[1]))
		cic.custom_minimum_size = Vector2(15, 15)
		cic.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
		cic.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
		cic.modulate = d[2]
		ch.add_child(cic)

		var ct := Label.new()
		ct.text = str(d[0])
		DesignTokens.apply_display(ct, 12, true, d[2])
		ch.add_child(ct)

		var body := Label.new()
		body.autowrap_mode = TextServer.AUTOWRAP_WORD
		body.custom_minimum_size = Vector2(10, 0)
		body.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		DesignTokens.apply_ui(body, 11, "regular", DesignTokens.TEXT_PRIMARY)
		vb.add_child(body)
		_step_bodies.append(body)

	var footer := HBoxContainer.new()
	footer.add_theme_constant_override("separation", 8)
	root.add_child(footer)

	var fnote := Label.new()
	fnote.text = "Наведите на любую кнопку или ресурс, чтобы увидеть точный расчёт прихода, расхода и эффекта."
	fnote.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	fnote.autowrap_mode = TextServer.AUTOWRAP_WORD
	fnote.custom_minimum_size = Vector2(10, 0)
	DesignTokens.apply_ui(fnote, 11, "regular", DesignTokens.TEXT_SECONDARY)
	footer.add_child(fnote)

	var kb_btn := Button.new()
	kb_btn.text = "Настроить клавиши"
	kb_btn.icon = IconLibrary.get_icon("keyboard")
	DesignTokens.style_button(kb_btn, "amber", 12, 5)
	kb_btn.pressed.connect(func():
		close_dialog()
		open_keybinds_requested.emit()
		AudioSynth.play_click()
	)
	footer.add_child(kb_btn)

	var ok_btn := Button.new()
	ok_btn.text = "Понятно"
	DesignTokens.style_button(ok_btn, "sage", 14, 5)
	ok_btn.pressed.connect(func(): close_dialog(); AudioSynth.play_click())
	footer.add_child(ok_btn)

	_refresh_texts()


func _refresh_texts() -> void:
	if _step_bodies.size() < 4:
		return
	var kb := KeybindManager
	_step_bodies[0].text = (
		"Полоса под верхней панелью всегда показывает запас и дневной баланс 7 ключевых ресурсов: Топливо, Сталь, Еда, Электроника, Уран, Оружие и Золото.\n\n" +
		"- Танки, САУ, авиация и флот расходуют Топливо каждый день (в марше и бою — больше). При нуле техника теряет скорость и боеспособность, авиация ограничена.\n" +
		"- Нажмите на любой ресурс в полосе, чтобы сразу купить его на рынке %s или проверить контракты." % kb.get_bracket_badge("ui_market")
	)
	_step_bodies[1].text = (
		"Откройте Строительство %s для развития добычи (вышки нефти, рудники стали, агрокомплексы), заводов ВПК и обороны.\n\n" % kb.get_bracket_badge("ui_build") +
		"- Вкладка Армия %s: выберите город или военную базу в строке «Спавн» и закажите дивизии (+1 / +5).\n" % kb.get_bracket_badge("ui_army") +
		"- Управление на карте: ЛКМ/рамка — выбор, ПКМ — марш/атака, %s — Лассо, %s — Стрела удара, %s — Стоп, %s — Десант БДК." % [
			kb.get_bracket_badge("tool_lasso"), kb.get_bracket_badge("tool_arrow"),
			kb.get_bracket_badge("unit_stop"), kb.get_bracket_badge("unit_embark")]
	)
	_step_bodies[2].text = (
		"Откройте Науку %s — интерактивное дерево из 8 веток (промышленность, электроника, пехота, бронетехника, авиация, флот, ПВО/бункеры, ядерка). Можно поставить до 4 технологий в очередь.\n\n" % kb.get_bracket_badge("ui_research") +
		"- Экономика %s показывает 10 главных ресурсов и бюджет (таблица 118 элементов доступна в подвкладке «Химия»).\n" % kb.get_bracket_badge("ui_economy") +
		"- Политика и законы %s: смена строя, призыва и налогов с точным прогнозом «ДО -> ПОСЛЕ»." % kb.get_bracket_badge("ui_laws")
	)
	_step_bodies[3].text = (
		"Нажмите %s («Помочь другу»), чтобы отправить союзнику точный объём нефти, ресурсов, оружия/техники или денег — как подарок, кредит (под %%) или бартер.\n\n" % kb.get_bracket_badge("ui_transfer_aid") +
		"- Свод ООН и военных блоков %s: поддержка союзников в войне в 1 клик, экспедиционный корпус и голосования.\n" % kb.get_bracket_badge("ui_un_blocs") +
		"- Камера: WASD/стрелки + %s ускорение, %s столица, %s пауза, %s..%s скорость. Все клавиши настраиваются в %s." % [
			kb.get_bracket_badge("cam_fast"), kb.get_bracket_badge("cam_capital"),
			kb.get_bracket_badge("time_pause"), kb.get_bracket_badge("time_speed_1"),
			kb.get_bracket_badge("time_speed_5"), kb.get_bracket_badge("ui_settings")]
	)
