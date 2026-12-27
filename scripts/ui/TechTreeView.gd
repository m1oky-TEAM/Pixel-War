class_name TechTreeView
extends PanelContainer
## Interactive 8-branch Tech Tree («Наука и технологии [R]», War Thunder / HoI4 style).
## Features all 8 TECH_BRANCHES as horizontal lanes with Tier I..V columns, drawn dependency arrows
## (including cross-branch prereqs such as elec_1 -> nuc_physics), drag-pan + scroll canvas,
## live 4-slot Research Queue bar, and right detail inspector with clickable prerequisites & unlocks.

const BRANCH_META := [
	["industry", "Промышленность", "factory"],
	["electronics", "Электроника и связь", "chip"],
	["infantry", "Пехотное вооружение", "infantry"],
	["armor", "Бронетехника и танки", "tank"],
	["aviation", "Вертолёты и авиация", "aircraft"],
	["navy", "Военно-морской флот", "navy"],
	["fortifications", "Бункеры и ПВО / ПРО", "shield"],
	["nuclear", "Ядерное оружие", "nuke"],
]

const COL_X_START := 196.0
const COL_STEP_X := 224.0
const ROW_Y_START := 44.0
const ROW_STEP_Y := 92.0
const CARD_W := 192.0
const CARD_H := 74.0

var _branch_filter: String = "all"
var _branch_filter_btns: Dictionary = {}
var _selected_tech_id: String = "ind_1"
var _techs_by_id: Dictionary = {}
var _techs_list: Array = []
var _last_sig: String = ""
var _refresh_accum: float = 0.0
var _dirty_refresh: bool = false

# Header / Queue widgets
var _speed_lbl: Label
var _active_lbl: Label
var _queue_row: HFlowContainer

# Scrollable / Pannable Graph Canvas
var _scroll: ScrollContainer
var _canvas: Control
var _node_cards: Dictionary = {} # tech_id -> PanelContainer
var _node_rects: Dictionary = {} # tech_id -> Rect2
var _dragging_pan: bool = false
var _pan_last_pos: Vector2 = Vector2.ZERO

# Right Inspector widgets
var _insp_title: Label
var _insp_branch: Label
var _insp_status: Label
var _insp_cost: Label
var _insp_desc: Label
var _insp_prereqs_box: VBoxContainer
var _insp_unlocks_box: VBoxContainer
var _insp_btn_start: Button
var _insp_btn_queue: Button
var _insp_btn_cancel: Button


class _TreeGraphCanvas extends Control:
	var owner_view: TechTreeView = null

	func _draw() -> void:
		if owner_view != null:
			owner_view._draw_graph_background_and_arrows(self)


func _ready() -> void:
	visible = false
	z_index = 24
	mouse_filter = Control.MOUSE_FILTER_STOP
	add_theme_stylebox_override("panel", DesignTokens.make_backdrop_frame(14, 12))
	DesignTokens.attach_glass_blur(self, 0.92, 2.0, DesignTokens.BORDER_HOVER, true)
	DesignTokens.attach_corner_ticks(self, DesignTokens.ACCENT_AMBER, 12.0, 1.5)
	_build_ui()
	get_viewport().size_changed.connect(_fit_to_viewport)
	_fit_to_viewport()
	GameBridge.state_updated.connect(_on_sim_updated)


func _process(delta: float) -> void:
	if not visible or not _dirty_refresh:
		return
	_refresh_accum += delta
	if _refresh_accum >= 0.35:
		_refresh_accum = 0.0
		_dirty_refresh = false
		refresh(false)


func _on_sim_updated() -> void:
	if visible:
		_dirty_refresh = true


func _fit_to_viewport() -> void:
	var vp := get_viewport_rect().size
	if vp.x < 100.0 or vp.y < 100.0:
		vp = Vector2(1600, 900)
	var w := clampf(vp.x - 92.0, 820.0, 1340.0)
	var h := clampf(vp.y - 96.0, 520.0, 810.0)
	var x0 := floorf((vp.x - w) * 0.5)
	var y0 := floorf(maxf(44.0, (vp.y - h) * 0.5))
	set_anchors_preset(Control.PRESET_TOP_LEFT)
	offset_left = x0
	offset_top = y0
	offset_right = x0 + w
	offset_bottom = y0 + h


func open_dialog() -> void:
	if GameBridge.sim == null or not GameBridge.sim.call("is_initialized"):
		return
	_fit_to_viewport()
	visible = true
	refresh(true)
	DesignTokens.animate_shutter_open(self, Vector2(0, 10), 0.14)


func close_dialog() -> void:
	visible = false


func _build_ui() -> void:
	var root := VBoxContainer.new()
	root.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	root.size_flags_vertical = Control.SIZE_EXPAND_FILL
	root.add_theme_constant_override("separation", 8)
	add_child(root)

	# Header
	var hdr_wrap := PanelContainer.new()
	hdr_wrap.add_theme_stylebox_override("panel", DesignTokens.make_backdrop_frame(12, 6))
	DesignTokens.attach_chamfer_header(hdr_wrap, DesignTokens.BG_RECESSED, DesignTokens.BORDER_HOVER, 9.0)
	root.add_child(hdr_wrap)

	var hdr := HBoxContainer.new()
	hdr.add_theme_constant_override("separation", 10)
	hdr_wrap.add_child(hdr)

	var ic := TextureRect.new()
	ic.texture = IconLibrary.get_icon("tech_tree")
	ic.custom_minimum_size = Vector2(20, 20)
	ic.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
	ic.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
	ic.modulate = DesignTokens.ACCENT_AMBER
	hdr.add_child(ic)

	var title := Label.new()
	title.text = "НАУЧНО-ТЕХНОЛОГИЧЕСКОЕ ДЕРЕВО (8 ВЕТОК)"
	title.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	title.clip_text = true
	DesignTokens.apply_display(title, 14, true, DesignTokens.TEXT_BRIGHT)
	hdr.add_child(title)

	_speed_lbl = Label.new()
	_speed_lbl.text = "Темп: 0.0 / дн."
	DesignTokens.apply_mono(_speed_lbl, 11, true, DesignTokens.ACCENT_BLUE)
	hdr.add_child(_speed_lbl)

	var close_b := Button.new()
	close_b.icon = IconLibrary.get_icon("close")
	close_b.tooltip_text = "Закрыть (Esc)"
	close_b.custom_minimum_size = Vector2(28, 26)
	DesignTokens.style_button(close_b, "ghost", 4, 2)
	close_b.pressed.connect(func():
		close_dialog()
		AudioSynth.play_click()
	)
	hdr.add_child(close_b)

	# Active Research + 4-Slot Queue Strip
	var q_card := PanelContainer.new()
	q_card.add_theme_stylebox_override("panel", DesignTokens.make_recessed_cell(10, 6))
	root.add_child(q_card)
	var qvb := VBoxContainer.new()
	qvb.add_theme_constant_override("separation", 5)
	q_card.add_child(qvb)

	_active_lbl = Label.new()
	_active_lbl.autowrap_mode = TextServer.AUTOWRAP_WORD
	DesignTokens.apply_mono(_active_lbl, 11, true, DesignTokens.ACCENT_AMBER)
	qvb.add_child(_active_lbl)

	_queue_row = HFlowContainer.new()
	_queue_row.add_theme_constant_override("h_separation", 6)
	_queue_row.add_theme_constant_override("v_separation", 4)
	qvb.add_child(_queue_row)

	# Branch Quick Filter Bar
	var f_row := HFlowContainer.new()
	f_row.add_theme_constant_override("h_separation", 5)
	f_row.add_theme_constant_override("v_separation", 4)
	root.add_child(f_row)

	var all_btn := _make_branch_btn("all", "Все 8 веток", "tech_tree")
	f_row.add_child(all_btn)
	for bm in BRANCH_META:
		var bb := _make_branch_btn(str(bm[0]), str(bm[1]), str(bm[2]))
		f_row.add_child(bb)

	# Main Split: Left = Pannable Interactive Tree, Right = Selected Tech Inspector
	var split := HBoxContainer.new()
	split.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	split.size_flags_vertical = Control.SIZE_EXPAND_FILL
	split.add_theme_constant_override("separation", 10)
	root.add_child(split)

	var tree_frame := PanelContainer.new()
	tree_frame.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	tree_frame.size_flags_vertical = Control.SIZE_EXPAND_FILL
	tree_frame.size_flags_stretch_ratio = 2.35
	tree_frame.add_theme_stylebox_override("panel", DesignTokens.make_recessed_cell(4, 4))
	split.add_child(tree_frame)

	_scroll = ScrollContainer.new()
	_scroll.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_scroll.size_flags_vertical = Control.SIZE_EXPAND_FILL
	_scroll.gui_input.connect(_on_scroll_gui_input)
	tree_frame.add_child(_scroll)

	var gcan := _TreeGraphCanvas.new()
	gcan.owner_view = self
	gcan.mouse_filter = Control.MOUSE_FILTER_PASS
	_canvas = gcan
	_scroll.add_child(_canvas)

	# Right Inspector Panel
	var insp_frame := PanelContainer.new()
	insp_frame.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	insp_frame.size_flags_vertical = Control.SIZE_EXPAND_FILL
	insp_frame.size_flags_stretch_ratio = 1.0
	insp_frame.custom_minimum_size = Vector2(260, 0)
	insp_frame.add_theme_stylebox_override("panel", DesignTokens.make_flat_edges(DesignTokens.BG_ELEVATED, DesignTokens.ACCENT_AMBER, 2, 1, 1, 1, 1, 10, 8))
	split.add_child(insp_frame)

	var insp_scroll := ScrollContainer.new()
	insp_scroll.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	insp_scroll.size_flags_vertical = Control.SIZE_EXPAND_FILL
	insp_scroll.horizontal_scroll_mode = ScrollContainer.SCROLL_MODE_DISABLED
	insp_frame.add_child(insp_scroll)

	var ivb := VBoxContainer.new()
	ivb.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	ivb.add_theme_constant_override("separation", 7)
	insp_scroll.add_child(ivb)

	var ih := Label.new()
	ih.text = "КАРТОЧКА ТЕХНОЛОГИИ"
	DesignTokens.apply_display(ih, 10, true, DesignTokens.ACCENT_AMBER)
	ivb.add_child(ih)

	_insp_title = Label.new()
	_insp_title.autowrap_mode = TextServer.AUTOWRAP_WORD
	DesignTokens.apply_display(_insp_title, 14, true, DesignTokens.TEXT_BRIGHT)
	ivb.add_child(_insp_title)

	_insp_branch = Label.new()
	DesignTokens.apply_ui(_insp_branch, 11, "medium", DesignTokens.ACCENT_BLUE)
	ivb.add_child(_insp_branch)

	_insp_status = Label.new()
	DesignTokens.apply_mono(_insp_status, 11, true, DesignTokens.TEXT_PRIMARY)
	ivb.add_child(_insp_status)

	_insp_cost = Label.new()
	DesignTokens.apply_mono(_insp_cost, 11, false, DesignTokens.TEXT_SECONDARY)
	ivb.add_child(_insp_cost)

	ivb.add_child(HSeparator.new())

	_insp_desc = Label.new()
	_insp_desc.autowrap_mode = TextServer.AUTOWRAP_WORD
	DesignTokens.apply_ui(_insp_desc, 11, "regular", DesignTokens.TEXT_PRIMARY)
	ivb.add_child(_insp_desc)

	var pr_h := Label.new()
	pr_h.text = "ТРЕБОВАНИЯ (НАЖМИТЕ ДЛЯ ПЕРЕХОДА):"
	DesignTokens.apply_display(pr_h, 10, true, DesignTokens.TEXT_SECONDARY)
	ivb.add_child(pr_h)

	_insp_prereqs_box = VBoxContainer.new()
	_insp_prereqs_box.add_theme_constant_override("separation", 4)
	ivb.add_child(_insp_prereqs_box)

	var ul_h := Label.new()
	ul_h.text = "ОТКРЫВАЕТ ЮНИТЫ, ЗДАНИЯ И БОНУСЫ:"
	DesignTokens.apply_display(ul_h, 10, true, DesignTokens.TEXT_SECONDARY)
	ivb.add_child(ul_h)

	_insp_unlocks_box = VBoxContainer.new()
	_insp_unlocks_box.add_theme_constant_override("separation", 3)
	ivb.add_child(_insp_unlocks_box)

	ivb.add_child(HSeparator.new())

	_insp_btn_start = Button.new()
	_insp_btn_start.text = "Изучить сейчас"
	_insp_btn_start.icon = IconLibrary.get_icon("tech_tree")
	_insp_btn_start.custom_minimum_size = Vector2(0, 34)
	DesignTokens.style_chamfer_cta(_insp_btn_start, "amber", 8.0, 10, 5)
	_insp_btn_start.pressed.connect(func():
		if _selected_tech_id != "":
			GameBridge.submit_command({"action": "research", "tech_id": _selected_tech_id})
			AudioSynth.play_confirm()
			refresh(true)
	)
	ivb.add_child(_insp_btn_start)

	_insp_btn_queue = Button.new()
	_insp_btn_queue.text = "Добавить в очередь"
	_insp_btn_queue.icon = IconLibrary.get_icon("plus")
	_insp_btn_queue.custom_minimum_size = Vector2(0, 30)
	DesignTokens.style_button(_insp_btn_queue, "steel", 10, 4)
	_insp_btn_queue.pressed.connect(_on_queue_btn_pressed)
	ivb.add_child(_insp_btn_queue)

	_insp_btn_cancel = Button.new()
	_insp_btn_cancel.text = "Отменить текущее исследование"
	_insp_btn_cancel.icon = IconLibrary.get_icon("close")
	_insp_btn_cancel.custom_minimum_size = Vector2(0, 28)
	DesignTokens.style_button(_insp_btn_cancel, "danger", 10, 4)
	_insp_btn_cancel.pressed.connect(func():
		GameBridge.submit_command({"action": "cancel_research"})
		AudioSynth.play_click()
		refresh(true)
	)
	ivb.add_child(_insp_btn_cancel)


func _make_branch_btn(bkey: String, label_txt: String, icon_name: String) -> Button:
	var b := Button.new()
	b.text = label_txt
	b.icon = IconLibrary.get_icon(icon_name)
	b.custom_minimum_size = Vector2(0, 26)
	DesignTokens.style_button(b, "amber" if bkey == _branch_filter else "recessed", 7, 3)
	DesignTokens.apply_ui(b, 10, "semibold", DesignTokens.TEXT_PRIMARY)
	b.pressed.connect(func():
		_branch_filter = bkey
		for k in _branch_filter_btns.keys():
			DesignTokens.style_button(_branch_filter_btns[k], "amber" if k == _branch_filter else "recessed", 7, 3)
		refresh(true)
		AudioSynth.play_click()
	)
	_branch_filter_btns[bkey] = b
	return b


func _on_scroll_gui_input(event: InputEvent) -> void:
	if event is InputEventMouseButton:
		var mb := event as InputEventMouseButton
		if mb.button_index == MOUSE_BUTTON_MIDDLE or mb.button_index == MOUSE_BUTTON_RIGHT:
			_dragging_pan = mb.pressed
			_pan_last_pos = mb.position
	elif event is InputEventMouseMotion and _dragging_pan:
		var mm := event as InputEventMouseMotion
		var d := mm.position - _pan_last_pos
		_pan_last_pos = mm.position
		_scroll.scroll_horizontal = maxi(0, _scroll.scroll_horizontal - int(round(d.x)))
		_scroll.scroll_vertical = maxi(0, _scroll.scroll_vertical - int(round(d.y)))


func _visible_branches() -> Array:
	if _branch_filter == "all":
		return BRANCH_META
	var out: Array = []
	for bm in BRANCH_META:
		if str(bm[0]) == _branch_filter:
			out.append(bm)
	return out


func _prog_pct(t: Dictionary) -> float:
	var cost := maxf(1.0, float(t.get("cost", 1.0)))
	return clampf(float(t.get("progress", 0.0)) / cost * 100.0, 0.0, 100.0)


func refresh(force: bool = false) -> void:
	if GameBridge.sim == null or not GameBridge.sim.call("is_initialized"):
		return
	var cid := GameBridge.player_country_id
	var list: Array = GameBridge.sim.call("get_tech_tree_for_country", cid)
	if list.is_empty():
		return

	var sig := "%d|%s|%s" % [cid, _branch_filter, _selected_tech_id]
	for t in list:
		sig += "|%s:%d:%d:%d:%d" % [
			str(t.get("id", "")),
			1 if bool(t.get("completed", false)) else 0,
			1 if bool(t.get("active", false)) else 0,
			int(round(_prog_pct(t))),
			int(t.get("queued_index", -1)),
		]
	if not force and sig == _last_sig:
		return
	_last_sig = sig

	_techs_list = list
	_techs_by_id.clear()
	var active_tech: Dictionary = {}
	var speed_day := 0.0
	var queue_items: Array = []
	for t in list:
		var tid := str(t.get("id", ""))
		_techs_by_id[tid] = t
		speed_day = maxf(speed_day, float(t.get("research_speed_per_day", 0.0)))
		if bool(t.get("active", false)):
			active_tech = t
		var qi := int(t.get("queued_index", -1))
		if qi >= 0:
			queue_items.append({"idx": qi, "t": t})
	queue_items.sort_custom(func(a, b): return int(a["idx"]) < int(b["idx"]))

	if not _techs_by_id.has(_selected_tech_id):
		_selected_tech_id = str(active_tech.get("id", "")) if not active_tech.is_empty() else str(list[0].get("id", "ind_1"))

	_speed_lbl.text = "Темп науки: %.2f очк./дн." % speed_day
	if not active_tech.is_empty():
		var by_s := str(active_tech.get("active_research_by", ""))
		var by_tag := (" (%s)" % by_s) if by_s != "" else ""
		_active_lbl.text = "Изучается сейчас: %s — %.0f%% (осталось ~%d дн.)%s" % [
			str(active_tech.get("name", "")),
			_prog_pct(active_tech),
			int(active_tech.get("eta_days", 0)),
			by_tag,
		]
		_active_lbl.add_theme_color_override("font_color", DesignTokens.ACCENT_AMBER)
	else:
		_active_lbl.text = "Текущее исследование не выбрано — выберите доступную технологию в дереве ниже."
		_active_lbl.add_theme_color_override("font_color", DesignTokens.TEXT_SECONDARY)

	# Rebuild 4-slot queue strip
	for ch in _queue_row.get_children():
		_queue_row.remove_child(ch)
		ch.queue_free()
	var ql := Label.new()
	ql.text = "Очередь (%d/4):" % queue_items.size()
	DesignTokens.apply_ui(ql, 10, "semibold", DesignTokens.TEXT_SECONDARY)
	_queue_row.add_child(ql)
	if queue_items.is_empty():
		var qn := Label.new()
		qn.text = "пусто — добавляйте следующие технологии кнопкой «В очередь»"
		DesignTokens.apply_ui(qn, 10, "regular", DesignTokens.TEXT_SECONDARY)
		_queue_row.add_child(qn)
	else:
		for qi_d in queue_items:
			var tq: Dictionary = qi_d["t"]
			var qtid := str(tq.get("id", ""))
			var qbtn := Button.new()
			qbtn.text = "#%d %s (~%d дн.)  x" % [int(qi_d["idx"]) + 1, str(tq.get("name", "")), int(tq.get("eta_days", 0))]
			qbtn.tooltip_text = "Нажмите, чтобы убрать технологию из очереди"
			DesignTokens.style_button(qbtn, "steel", 7, 2)
			DesignTokens.apply_ui(qbtn, 10, "medium", DesignTokens.TEXT_PRIMARY)
			qbtn.pressed.connect(func():
				GameBridge.submit_command({"action": "dequeue_research", "tech_id": qtid})
				AudioSynth.play_click()
				refresh(true)
			)
			_queue_row.add_child(qbtn)

	_rebuild_tree_nodes()
	_refresh_inspector()


func _rebuild_tree_nodes() -> void:
	for ch in _canvas.get_children():
		_canvas.remove_child(ch)
		ch.queue_free()
	_node_cards.clear()
	_node_rects.clear()

	var branches := _visible_branches()
	var row_of_branch: Dictionary = {}
	for ri in range(branches.size()):
		row_of_branch[str(branches[ri][0])] = ri

	var max_tier := 4
	for t in _techs_list:
		if row_of_branch.has(str(t.get("branch", ""))):
			max_tier = maxi(max_tier, int(t.get("tier", 1)))

	var total_w := COL_X_START + float(max_tier) * COL_STEP_X + 48.0
	var total_h := ROW_Y_START + float(branches.size()) * ROW_STEP_Y + 24.0
	_canvas.custom_minimum_size = Vector2(total_w, total_h)

	# Branch lane titles on the left
	for ri in range(branches.size()):
		var bm: Array = branches[ri]
		var lane_y := ROW_Y_START + float(ri) * ROW_STEP_Y
		var lb_panel := PanelContainer.new()
		lb_panel.position = Vector2(8.0, lane_y + 10.0)
		lb_panel.size = Vector2(174.0, CARD_H - 20.0)
		lb_panel.add_theme_stylebox_override("panel", DesignTokens.make_flat_edges(DesignTokens.BG_BASE, DesignTokens.BORDER_HOVER, 2, 1, 1, 1, 1, 8, 4))
		var lhb := HBoxContainer.new()
		lhb.add_theme_constant_override("separation", 6)
		lb_panel.add_child(lhb)
		var lic := TextureRect.new()
		lic.texture = IconLibrary.get_icon(str(bm[2]))
		lic.custom_minimum_size = Vector2(16, 16)
		lic.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
		lic.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
		lic.modulate = DesignTokens.ACCENT_AMBER
		lhb.add_child(lic)
		var ltxt := Label.new()
		ltxt.text = str(bm[1])
		ltxt.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		ltxt.autowrap_mode = TextServer.AUTOWRAP_WORD
		DesignTokens.apply_display(ltxt, 10, true, DesignTokens.TEXT_PRIMARY)
		lhb.add_child(ltxt)
		_canvas.add_child(lb_panel)

	# Tech Node Cards placed by (branch_row, tier_column)
	for t in _techs_list:
		var br := str(t.get("branch", ""))
		if not row_of_branch.has(br):
			continue
		var tid := str(t.get("id", ""))
		var ri := int(row_of_branch[br])
		var tier := maxi(1, int(t.get("tier", 1)))
		var pos := Vector2(COL_X_START + float(tier - 1) * COL_STEP_X, ROW_Y_START + float(ri) * ROW_STEP_Y)
		var rect := Rect2(pos, Vector2(CARD_W, CARD_H))
		_node_rects[tid] = rect

		var researched := bool(t.get("completed", false))
		var active := bool(t.get("active", false))
		var avail := bool(t.get("unlockable", false))
		var qidx := int(t.get("queued_index", -1))
		var is_sel := (tid == _selected_tech_id)

		var bg := DesignTokens.BG_RECESSED
		var border := DesignTokens.BORDER_GRID
		var title_col := DesignTokens.TEXT_DISABLED
		var status_txt := "Закрыто"
		var status_col := DesignTokens.TEXT_DISABLED

		if researched:
			bg = DesignTokens.BG_GREEN_DIM
			border = DesignTokens.ACCENT_GREEN
			title_col = DesignTokens.TEXT_BRIGHT
			status_txt = "Изучено"
			status_col = DesignTokens.ACCENT_GREEN
		elif active:
			bg = DesignTokens.BG_AMBER_DIM
			border = DesignTokens.ACCENT_AMBER
			title_col = DesignTokens.TEXT_BRIGHT
			status_txt = "Изучается %.0f%% (~%d дн.)" % [_prog_pct(t), int(t.get("eta_days", 0))]
			status_col = DesignTokens.ACCENT_AMBER
		elif qidx >= 0:
			bg = DesignTokens.BG_BLUE_DIM
			border = DesignTokens.ACCENT_BLUE
			title_col = DesignTokens.TEXT_PRIMARY
			status_txt = "В очереди #%d (~%d дн.)" % [qidx + 1, int(t.get("eta_days", 0))]
			status_col = DesignTokens.ACCENT_BLUE
		elif avail:
			bg = DesignTokens.BG_ELEVATED
			border = DesignTokens.BORDER_HOVER
			title_col = DesignTokens.TEXT_PRIMARY
			status_txt = "Доступно (%d | ~%d дн.)" % [int(t.get("cost", 0)), int(t.get("eta_days", 0))]
			status_col = DesignTokens.TEXT_SECONDARY
		else:
			status_txt = "Закрыто (%d | ~%d дн.)" % [int(t.get("cost", 0)), int(t.get("eta_days", 0))]

		if is_sel:
			border = DesignTokens.ACCENT_AMBER

		var card := PanelContainer.new()
		card.position = pos
		card.size = Vector2(CARD_W, CARD_H)
		card.custom_minimum_size = Vector2(CARD_W, CARD_H)
		card.mouse_default_cursor_shape = Control.CURSOR_POINTING_HAND
		var bw := 2 if (is_sel or active) else 1
		card.add_theme_stylebox_override("panel", DesignTokens.make_flat(bg, border, 1, bw, 7, 5))
		card.gui_input.connect(func(ev: InputEvent):
			if ev is InputEventMouseButton:
				var mb := ev as InputEventMouseButton
				if mb.button_index == MOUSE_BUTTON_LEFT and mb.pressed:
					_selected_tech_id = tid
					if mb.double_click and avail and not researched and not active:
						GameBridge.submit_command({"action": "research", "tech_id": tid})
						AudioSynth.play_confirm()
					else:
						AudioSynth.play_click()
					refresh(true)
		)

		var cvb := VBoxContainer.new()
		cvb.mouse_filter = Control.MOUSE_FILTER_IGNORE
		cvb.add_theme_constant_override("separation", 3)
		card.add_child(cvb)

		var top_r := HBoxContainer.new()
		top_r.mouse_filter = Control.MOUSE_FILTER_IGNORE
		top_r.add_theme_constant_override("separation", 5)
		cvb.add_child(top_r)

		var nic := TextureRect.new()
		nic.mouse_filter = Control.MOUSE_FILTER_IGNORE
		nic.texture = IconLibrary.get_icon("check" if researched else ("lock" if (not avail and not active and qidx < 0) else _branch_icon(br)))
		nic.custom_minimum_size = Vector2(14, 14)
		nic.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
		nic.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
		nic.modulate = status_col if (researched or active or qidx >= 0) else title_col
		top_r.add_child(nic)

		var n_lbl := Label.new()
		n_lbl.mouse_filter = Control.MOUSE_FILTER_IGNORE
		n_lbl.text = str(t.get("name", ""))
		n_lbl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		n_lbl.clip_text = true
		n_lbl.text_overrun_behavior = TextServer.OVERRUN_TRIM_ELLIPSIS
		DesignTokens.apply_ui(n_lbl, 11, "semibold", title_col)
		top_r.add_child(n_lbl)

		var st_l := Label.new()
		st_l.mouse_filter = Control.MOUSE_FILTER_IGNORE
		st_l.text = status_txt
		st_l.clip_text = true
		DesignTokens.apply_mono(st_l, 9, active or researched, status_col)
		cvb.add_child(st_l)

		if active:
			var pb := ProgressBar.new()
			pb.mouse_filter = Control.MOUSE_FILTER_IGNORE
			pb.min_value = 0.0
			pb.max_value = 100.0
			pb.value = _prog_pct(t)
			pb.show_percentage = false
			pb.custom_minimum_size = Vector2(0, 6)
			pb.add_theme_stylebox_override("background", DesignTokens.make_flat(DesignTokens.BG_BASE, DesignTokens.BORDER_GRID, 0, 1, 0, 0))
			pb.add_theme_stylebox_override("fill", DesignTokens.make_flat(DesignTokens.ACCENT_AMBER, DesignTokens.ACCENT_AMBER, 0, 0, 0, 0))
			cvb.add_child(pb)

		_canvas.add_child(card)
		_node_cards[tid] = card

	_canvas.queue_redraw()


func _draw_graph_background_and_arrows(c: Control) -> void:
	var branches := _visible_branches()
	var romans := ["УР. I", "УР. II", "УР. III", "УР. IV", "УР. V"]
	var font_d := IconLibrary.get_display_font(true)
	# Tier column headers & subtle vertical guide rules
	for ti in range(5):
		var cx := COL_X_START + float(ti) * COL_STEP_X
		if cx > c.custom_minimum_size.x - 40.0:
			break
		c.draw_line(Vector2(cx - 14.0, 28.0), Vector2(cx - 14.0, c.custom_minimum_size.y - 10.0), Color(DesignTokens.BORDER_GRID.r, DesignTokens.BORDER_GRID.g, DesignTokens.BORDER_GRID.b, 0.35), 1.0)
		c.draw_string(font_d, Vector2(cx + 4.0, 22.0), romans[ti], HORIZONTAL_ALIGNMENT_LEFT, -1, 11, DesignTokens.TEXT_SECONDARY)

	# Subtle horizontal lane separators
	for ri in range(branches.size()):
		var ly := ROW_Y_START + float(ri) * ROW_STEP_Y - 9.0
		c.draw_line(Vector2(8.0, ly), Vector2(c.custom_minimum_size.x - 16.0, ly), Color(DesignTokens.BORDER_GRID.r, DesignTokens.BORDER_GRID.g, DesignTokens.BORDER_GRID.b, 0.30), 1.0)

	# Draw dependency lines & arrowheads between prereqs and target cards
	for t in _techs_list:
		var tid := str(t.get("id", ""))
		if not _node_rects.has(tid):
			continue
		var dst_r: Rect2 = _node_rects[tid]
		var dst_pt := Vector2(dst_r.position.x, dst_r.position.y + dst_r.size.y * 0.5)
		var t_res := bool(t.get("completed", false))
		var t_act := bool(t.get("active", false))

		for pr_v in t.get("prereqs", []):
			var pid := str(pr_v)
			if not _node_rects.has(pid):
				continue
			var src_r: Rect2 = _node_rects[pid]
			var src_pt := Vector2(src_r.position.x + src_r.size.x, src_r.position.y + src_r.size.y * 0.5)
			var p_res := bool(_techs_by_id.get(pid, {}).get("completed", false))
			var col := DesignTokens.ACCENT_GREEN if (p_res and t_res) else (DesignTokens.ACCENT_AMBER if (t_act or tid == _selected_tech_id or pid == _selected_tech_id) else (DesignTokens.BORDER_HOVER if p_res else DesignTokens.BORDER_GRID))
			var w := 2.2 if (tid == _selected_tech_id or pid == _selected_tech_id or t_act) else 1.5

			if absf(src_pt.y - dst_pt.y) < 4.0:
				c.draw_line(src_pt, dst_pt - Vector2(6.0, 0.0), col, w, true)
			else:
				# Orthogonal elbow route for cross-branch prereq (e.g. elec_1 -> nuc_physics)
				var mid_x := src_pt.x + 14.0
				var mid_x2 := dst_pt.x - 16.0
				if mid_x2 < mid_x:
					mid_x = src_pt.x + 12.0
					var drop_y := dst_pt.y - 42.0 if dst_pt.y > src_pt.y else dst_pt.y + 42.0
					c.draw_polyline(PackedVector2Array([src_pt, Vector2(mid_x, src_pt.y), Vector2(mid_x, drop_y), Vector2(dst_pt.x - 14.0, drop_y), Vector2(dst_pt.x - 14.0, dst_pt.y), dst_pt - Vector2(6.0, 0.0)]), col, w, true)
				else:
					c.draw_polyline(PackedVector2Array([src_pt, Vector2(mid_x, src_pt.y), Vector2(mid_x, dst_pt.y), dst_pt - Vector2(6.0, 0.0)]), col, w, true)

			# Crisp triangular arrowhead pointing into dst_pt
			var tri := PackedVector2Array([
				dst_pt,
				dst_pt + Vector2(-7.0, -4.0),
				dst_pt + Vector2(-7.0, 4.0),
			])
			c.draw_colored_polygon(tri, col)


func _branch_icon(br: String) -> String:
	for bm in BRANCH_META:
		if str(bm[0]) == br:
			return str(bm[2])
	return "tech_tree"


func _branch_name(br: String) -> String:
	for bm in BRANCH_META:
		if str(bm[0]) == br:
			return str(bm[1])
	return br


func _refresh_inspector() -> void:
	if not _techs_by_id.has(_selected_tech_id):
		return
	var t: Dictionary = _techs_by_id[_selected_tech_id]
	var researched := bool(t.get("completed", false))
	var active := bool(t.get("active", false))
	var avail := bool(t.get("unlockable", false))
	var qidx := int(t.get("queued_index", -1))
	var q_allowed := bool(t.get("queue_allowed", false))

	_insp_title.text = str(t.get("name", ""))
	_insp_branch.text = "%s  |  Уровень %d" % [_branch_name(str(t.get("branch", ""))), int(t.get("tier", 1))]

	if researched:
		_insp_status.text = "Статус: ИЗУЧЕНО"
		_insp_status.add_theme_color_override("font_color", DesignTokens.ACCENT_GREEN)
	elif active:
		_insp_status.text = "Статус: ИЗУЧАЕТСЯ (%.0f%%, ~%d дн.)" % [_prog_pct(t), int(t.get("eta_days", 0))]
		_insp_status.add_theme_color_override("font_color", DesignTokens.ACCENT_AMBER)
	elif qidx >= 0:
		_insp_status.text = "Статус: В ОЧЕРЕДИ (#%d)" % (qidx + 1)
		_insp_status.add_theme_color_override("font_color", DesignTokens.ACCENT_BLUE)
	elif avail:
		_insp_status.text = "Статус: ДОСТУПНО ДЛЯ ИЗУЧЕНИЯ"
		_insp_status.add_theme_color_override("font_color", DesignTokens.TEXT_BRIGHT)
	else:
		_insp_status.text = "Статус: ЗАКРЫТО (нужны пред-технологии)"
		_insp_status.add_theme_color_override("font_color", DesignTokens.ACCENT_RED)

	_insp_cost.text = "Стоимость: %d очк.  |  Срок: ~%d дн." % [int(t.get("cost", 0)), int(t.get("total_days_est", t.get("eta_days", 0)))]
	_insp_desc.text = str(t.get("desc", ""))

	# Clickable prerequisites
	for ch in _insp_prereqs_box.get_children():
		_insp_prereqs_box.remove_child(ch)
		ch.queue_free()
	var prereqs: Array = t.get("prereqs", [])
	if prereqs.is_empty():
		var nl := Label.new()
		nl.text = "Нет требований (доступно сразу)"
		DesignTokens.apply_ui(nl, 10, "regular", DesignTokens.ACCENT_GREEN)
		_insp_prereqs_box.add_child(nl)
	else:
		for pv in prereqs:
			var pid := str(pv)
			var pt: Dictionary = _techs_by_id.get(pid, {})
			var ok_p := bool(pt.get("completed", false))
			var pb := Button.new()
			pb.text = "%s [%s]" % [str(pt.get("name", pid)), "изучено" if ok_p else "требуется"]
			pb.alignment = HORIZONTAL_ALIGNMENT_LEFT
			pb.clip_text = true
			DesignTokens.style_button(pb, "sage" if ok_p else "recessed", 7, 3)
			DesignTokens.apply_ui(pb, 10, "medium", DesignTokens.TEXT_PRIMARY)
			pb.pressed.connect(func():
				_jump_to_tech(pid)
				AudioSynth.play_click()
			)
			_insp_prereqs_box.add_child(pb)

	# Exact unlocks list
	for ch in _insp_unlocks_box.get_children():
		_insp_unlocks_box.remove_child(ch)
		ch.queue_free()
	var unlocks: Array = t.get("unlocks_ru", [])
	if unlocks.is_empty():
		var ul := Label.new()
		ul.text = str(t.get("desc", ""))
		ul.autowrap_mode = TextServer.AUTOWRAP_WORD
		DesignTokens.apply_ui(ul, 10, "regular", DesignTokens.TEXT_PRIMARY)
		_insp_unlocks_box.add_child(ul)
	else:
		for u_item in unlocks:
			var ul := Label.new()
			ul.text = "- " + str(u_item)
			ul.autowrap_mode = TextServer.AUTOWRAP_WORD
			DesignTokens.apply_ui(ul, 10, "medium", DesignTokens.TEXT_PRIMARY)
			_insp_unlocks_box.add_child(ul)

	_insp_btn_start.visible = not researched and not active
	_insp_btn_start.disabled = not avail
	_insp_btn_queue.visible = not researched and not active
	if qidx >= 0:
		_insp_btn_queue.text = "Убрать из очереди (#%d)" % (qidx + 1)
		_insp_btn_queue.disabled = false
	else:
		_insp_btn_queue.text = "Добавить в очередь"
		_insp_btn_queue.disabled = not q_allowed
	_insp_btn_cancel.visible = active


func _on_queue_btn_pressed() -> void:
	if not _techs_by_id.has(_selected_tech_id):
		return
	var qidx := int(_techs_by_id[_selected_tech_id].get("queued_index", -1))
	if qidx >= 0:
		GameBridge.submit_command({"action": "dequeue_research", "tech_id": _selected_tech_id})
	else:
		GameBridge.submit_command({"action": "queue_research", "tech_id": _selected_tech_id})
	AudioSynth.play_click()
	refresh(true)


func _jump_to_tech(tid: String) -> void:
	if not _techs_by_id.has(tid):
		return
	var br := str(_techs_by_id[tid].get("branch", ""))
	if _branch_filter != "all" and _branch_filter != br:
		_branch_filter = "all"
		for k in _branch_filter_btns.keys():
			DesignTokens.style_button(_branch_filter_btns[k], "amber" if k == "all" else "recessed", 7, 3)
	_selected_tech_id = tid
	refresh(true)
	if _node_rects.has(tid):
		var r: Rect2 = _node_rects[tid]
		_scroll.scroll_horizontal = maxi(0, int(r.position.x) - 180)
		_scroll.scroll_vertical = maxi(0, int(r.position.y) - 120)
