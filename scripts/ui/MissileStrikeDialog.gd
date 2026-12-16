class_name MissileStrikeDialog
extends PanelContainer
## Tactical & Strategic Conventional Missile Strike Control Panel:
## - ОТРК «Искандер-М» (500 km, precision quasi-ballistic, anti-bunker/AA/base)
## - БРСД «Орешник» (5500 km, hypersonic Mach-10 MIRV 6 warheads, non-nuclear / outside NPT)
## - ТОС-1А «Солнцепёк» (45 km, frontline thermobaric salvo ignoring bunkers/urban cover)
## Lets player produce missiles on military factories, pick a Military Base / HQ / Mobile Launcher,
## and enter on-map targeting mode with live range circle!

signal targeting_requested(missile_type: String, base_id: int, from_pos: Vector2, range_cells: float, missile_name: String)

var _launcher_opt: OptionButton
var _launchers: Array = []
var _cards_box: VBoxContainer
var _queue_box: VBoxContainer
var _preferred_base_id: int = 0


func _ready() -> void:
	visible = false
	custom_minimum_size = Vector2(510, 560)
	set_anchors_and_offsets_preset(Control.PRESET_TOP_RIGHT)
	offset_left = -526
	offset_right = -14
	offset_top = 64
	offset_bottom = 640
	mouse_filter = Control.MOUSE_FILTER_STOP
	add_theme_stylebox_override("panel", _sb(Color(0.052, 0.068, 0.106, 0.97), Color(0.92, 0.46, 0.20, 0.96), 14, 14.0, 12.0))
	_build_ui()
	GameBridge.state_updated.connect(func():
		if visible:
			refresh()
	)


func _sb(bg: Color, border: Color, rad: int = 8, px: float = 10.0, py: float = 6.0) -> StyleBoxFlat:
	var sb := StyleBoxFlat.new()
	sb.bg_color = bg
	sb.border_color = border
	sb.set_border_width_all(1)
	sb.set_corner_radius_all(rad)
	sb.content_margin_left = px
	sb.content_margin_right = px
	sb.content_margin_top = py
	sb.content_margin_bottom = py
	return sb


func _style_btn(b: Button, bg: Color, hov: Color, brd: Color) -> void:
	b.add_theme_stylebox_override("normal", _sb(bg, brd, 7, 9.0, 5.0))
	b.add_theme_stylebox_override("hover", _sb(hov, brd.lightened(0.2), 7, 9.0, 5.0))
	b.add_theme_stylebox_override("pressed", _sb(bg.darkened(0.15), brd, 7, 9.0, 5.0))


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
	ic.texture = IconLibrary.get_icon("missile")
	ic.custom_minimum_size = Vector2(20, 20)
	ic.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
	ic.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
	hdr.add_child(ic)

	var title := Label.new()
	title.text = "РАКЕТНЫЕ КОМПЛЕКСЫ И УДАРЫ"
	title.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	title.add_theme_font_override("font", IconLibrary.get_mono_font(true))
	title.add_theme_font_size_override("font_size", 14)
	title.add_theme_color_override("font_color", Color(0.98, 0.64, 0.30))
	hdr.add_child(title)

	var close_b := Button.new()
	close_b.icon = IconLibrary.get_icon("close")
	close_b.custom_minimum_size = Vector2(28, 28)
	close_b.pressed.connect(func():
		visible = false
		AudioSynth.play_click()
	)
	hdr.add_child(close_b)

	# Launcher selector
	var lrow := HBoxContainer.new()
	lrow.add_theme_constant_override("separation", 8)
	root.add_child(lrow)

	var ll := Label.new()
	ll.text = "Пусковая позиция:"
	ll.add_theme_font_size_override("font_size", 11)
	ll.add_theme_color_override("font_color", Color(0.74, 0.84, 0.96))
	lrow.add_child(ll)

	_launcher_opt = OptionButton.new()
	_launcher_opt.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_launcher_opt.custom_minimum_size = Vector2(0, 30)
	lrow.add_child(_launcher_opt)

	var sc := ScrollContainer.new()
	sc.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	sc.size_flags_vertical = Control.SIZE_EXPAND_FILL
	sc.horizontal_scroll_mode = ScrollContainer.SCROLL_MODE_DISABLED
	root.add_child(sc)

	var body := VBoxContainer.new()
	body.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	body.add_theme_constant_override("separation", 8)
	sc.add_child(body)

	_cards_box = VBoxContainer.new()
	_cards_box.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_cards_box.add_theme_constant_override("separation", 8)
	body.add_child(_cards_box)

	var qhdr := Label.new()
	qhdr.text = "ОЧЕРЕДЬ ПРОИЗВОДСТВА РАКЕТ"
	qhdr.add_theme_font_override("font", IconLibrary.get_mono_font(true))
	qhdr.add_theme_font_size_override("font_size", 11)
	qhdr.add_theme_color_override("font_color", Color(0.56, 0.80, 0.98))
	body.add_child(qhdr)

	_queue_box = VBoxContainer.new()
	_queue_box.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_queue_box.add_theme_constant_override("separation", 4)
	body.add_child(_queue_box)


func open_dialog(preferred_base_id: int = 0) -> void:
	_preferred_base_id = preferred_base_id
	visible = true
	refresh()


func refresh() -> void:
	if GameBridge.sim == null or not GameBridge.sim.call("is_initialized"):
		return
	var info: Dictionary = GameBridge.sim.call("get_missile_arsenal_info", GameBridge.player_country_id)
	if info.is_empty():
		return

	# Sync launcher dropdown preserving user choice
	var prev_bid := _preferred_base_id
	if _launcher_opt.selected >= 0 and _launcher_opt.selected < _launchers.size() and prev_bid == 0:
		prev_bid = int(_launchers[_launcher_opt.selected].get("base_id", 0))
	_launchers = info.get("launchers", [])
	_launcher_opt.clear()
	var pick := 0
	for i in range(_launchers.size()):
		var l: Dictionary = _launchers[i]
		_launcher_opt.add_item(str(l.get("name", "Штаб")))
		if int(l.get("base_id", 0)) == prev_bid:
			pick = i
	if not _launchers.is_empty():
		_launcher_opt.selected = pick
	_preferred_base_id = 0

	# Rebuild missile cards
	for ch in _cards_box.get_children():
		_cards_box.remove_child(ch)
		ch.queue_free()

	var catalog: Array = info.get("catalog", [])
	var accent_map := {
		"iskander": Color(0.98, 0.62, 0.24),
		"oreshnik": Color(0.56, 0.86, 1.0),
		"solntsepek": Color(0.98, 0.38, 0.26),
	}
	for md in catalog:
		var mid := str(md.get("id", "iskander"))
		var mname := str(md.get("name", mid))
		var stock := int(md.get("stock", 0))
		var rkm := int(md.get("range_km", 500))
		var rcells := float(md.get("range_cells", 100.0))
		var can_prod := bool(md.get("can_produce", false))
		var acc_col: Color = accent_map.get(mid, Color(0.96, 0.64, 0.28))

		var card := PanelContainer.new()
		card.add_theme_stylebox_override("panel", _sb(Color(0.068, 0.094, 0.144, 0.96), Color(acc_col.r, acc_col.g, acc_col.b, 0.65), 10, 11.0, 8.0))
		var vb := VBoxContainer.new()
		vb.add_theme_constant_override("separation", 5)
		card.add_child(vb)

		var top := HBoxContainer.new()
		top.add_theme_constant_override("separation", 8)
		vb.add_child(top)
		var nl := Label.new()
		nl.text = mname
		nl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		nl.add_theme_font_override("font", IconLibrary.get_mono_font(true))
		nl.add_theme_font_size_override("font_size", 13)
		nl.add_theme_color_override("font_color", acc_col)
		top.add_child(nl)

		var sl := Label.new()
		sl.text = "В наличии: %d | Дальность: %s км" % [stock, IconLibrary.format_int(rkm)]
		sl.add_theme_font_override("font", IconLibrary.get_mono_font(true))
		sl.add_theme_font_size_override("font_size", 11)
		sl.add_theme_color_override("font_color", Color(0.42, 0.94, 0.62) if stock > 0 else Color(0.68, 0.72, 0.78))
		top.add_child(sl)

		var desc := Label.new()
		desc.text = str(md.get("role", ""))
		desc.autowrap_mode = TextServer.AUTOWRAP_WORD
		desc.add_theme_font_size_override("font_size", 10)
		desc.add_theme_color_override("font_color", Color(0.78, 0.86, 0.95))
		vb.add_child(desc)

		var cost_l := Label.new()
		cost_l.text = "Производство (%d дн., воен. заводы >= %d): %d казны | %d стали | %d нефти | %d редк. мет." % [
			int(md.get("build_days", 4)), int(md.get("req_mil_factories", 1)),
			int(md.get("cost_treasury", 300)), int(md.get("cost_steel", 30)),
			int(md.get("cost_oil", 15)), int(md.get("cost_rare", 15))
		]
		cost_l.autowrap_mode = TextServer.AUTOWRAP_WORD
		cost_l.add_theme_font_override("font", IconLibrary.get_mono_font(false))
		cost_l.add_theme_font_size_override("font_size", 10)
		cost_l.add_theme_color_override("font_color", Color(0.62, 0.74, 0.86))
		vb.add_child(cost_l)

		var brow := HBoxContainer.new()
		brow.add_theme_constant_override("separation", 6)
		vb.add_child(brow)

		var aim_btn := Button.new()
		aim_btn.text = "Выбрать цель на карте"
		aim_btn.icon = IconLibrary.get_icon("radar")
		aim_btn.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		aim_btn.disabled = (stock <= 0 or _launchers.is_empty())
		_style_btn(aim_btn, Color(0.46, 0.16, 0.10, 0.96), Color(0.60, 0.22, 0.14, 1.0), acc_col)
		var cap_mid := mid
		var cap_rc := rcells
		var cap_name := mname
		aim_btn.pressed.connect(func():
			if _launcher_opt.selected >= 0 and _launcher_opt.selected < _launchers.size():
				var l: Dictionary = _launchers[_launcher_opt.selected]
				var pos := Vector2(float(l.get("x", 0.0)), float(l.get("y", 0.0)))
				targeting_requested.emit(cap_mid, int(l.get("base_id", 0)), pos, cap_rc, cap_name)
				visible = false
				AudioSynth.play_click()
		)
		brow.add_child(aim_btn)

		var prod_btn := Button.new()
		prod_btn.text = "Произвести (+1)"
		prod_btn.icon = IconLibrary.get_icon("plus")
		prod_btn.disabled = not can_prod
		_style_btn(prod_btn, Color(0.10, 0.24, 0.36, 0.96), Color(0.14, 0.34, 0.48, 1.0), Color(0.32, 0.68, 0.94, 1.0))
		prod_btn.pressed.connect(func():
			GameBridge.submit_command({"action": "produce_missile", "missile_type": cap_mid, "count": 1})
			AudioSynth.play_confirm()
			refresh()
		)
		brow.add_child(prod_btn)

		_cards_box.add_child(card)

	# Production queue
	for ch in _queue_box.get_children():
		_queue_box.remove_child(ch)
		ch.queue_free()
	var pq: Array = info.get("production_queue", [])
	if pq.is_empty():
		var el := Label.new()
		el.text = "Ракетные заводы свободны."
		el.add_theme_font_size_override("font_size", 11)
		el.add_theme_color_override("font_color", Color(0.56, 0.66, 0.78))
		_queue_box.add_child(el)
	else:
		for mo in pq:
			var ql := Label.new()
			ql.text = "%dx %s — осталось %d из %d дн." % [
				int(mo.get("count", 1)), str(mo.get("name", "")),
				int(mo.get("days_left", 1)), int(mo.get("total_days", 4))
			]
			ql.add_theme_font_override("font", IconLibrary.get_mono_font(false))
			ql.add_theme_font_size_override("font_size", 11)
			ql.add_theme_color_override("font_color", Color(0.96, 0.84, 0.40))
			_queue_box.add_child(ql)
