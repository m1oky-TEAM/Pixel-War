class_name TransferAidDialog
extends PanelContainer
## Unified Exact Aid / Resource / Arms / Money Transfer Dialog («Передать / Помочь другу [G]»).
## Supports 3 transfer types (Resources & Fuel, Weapons & Equipment, Treasury Money),
## 3 deal modes (Gift, Real LoanContract, Atomic Barter), exact Slider + SpinBox + % presets,
## one-shot or daily delivery, live C++ preview, and incoming confirmation cards with volume override.

signal transfer_completed(ok: bool, message: String)

const KEY_COMM_PRIORITY := [120, 121, 123, 124, 92, 127, 79, 125, 122, 119, 22, 74, 29, 13, 3, 27, 14, 126]
const EQUIP_CATALOG := [
	["", "Вооружения ВПК (ящики со склада)"],
	["mbt", "Танковая дивизия (ОБТ)"],
	["ifv", "Механизированная дивизия (БМП)"],
	["artillery", "Самоходная артиллерия (САУ)"],
	["mlrs", "Дивизион РСЗО"],
	["fighter", "Истребительная эскадрилья"],
	["infantry", "Пехотная дивизия (снаряжение)"],
]

var _recip_opt: OptionButton
var _recip_ids: Array[int] = []
var _type_tab: int = 0 # 0=Resource, 1=Arms/Equip, 2=Money
var _mode_idx: int = 0 # 0=Gift, 1=Loan, 2=Barter
var _linked_aid_req_id: int = 0
var _syncing_controls: bool = false
var _last_sig: String = ""
var _refresh_accum: float = 0.0
var _dirty_refresh: bool = false

var _type_btns: Array[Button] = []
var _mode_btns: Array[Button] = []

# Incoming pending offers container
var _incoming_card: PanelContainer
var _incoming_box: VBoxContainer

# Type-specific selectors
var _res_row: HBoxContainer
var _comm_opt: OptionButton
var _comm_ids: Array[int] = []
var _comm_stocks: Dictionary = {} # comm_id -> raw_qty (x100)

var _arms_row: HBoxContainer
var _equip_opt: OptionButton

# Amount controls
var _amount_lbl: Label
var _amount_slider: HSlider
var _amount_spin: SpinBox
var _preset_row: HBoxContainer
var _daily_row: HBoxContainer
var _chk_daily: CheckBox
var _dur_opt: OptionButton

# Loan controls
var _loan_box: PanelContainer
var _loan_term_days: int = 90
var _loan_term_btns: Dictionary = {}
var _loan_rate_spin: SpinBox
var _loan_grace_spin: SpinBox

# Barter controls
var _barter_box: PanelContainer
var _barter_comm_opt: OptionButton
var _barter_comm_ids: Array[int] = []
var _barter_qty_spin: SpinBox
var _barter_money_spin: SpinBox

# Right preview column
var _prev_have_lbl: Label
var _prev_after_lbl: Label
var _prev_gain_lbl: Label
var _prev_val_lbl: Label
var _prev_route_lbl: Label
var _prev_rel_lbl: Label
var _prev_err_lbl: Label
var _feedback_lbl: Label
var _send_btn: Button

var _pt_by_id: Dictionary = {}
var _cached_my_treasury_cents: int = 0
var _cached_my_arms_raw: int = 0


func _ready() -> void:
	visible = false
	z_index = 26
	mouse_filter = Control.MOUSE_FILTER_STOP
	add_theme_stylebox_override("panel", DesignTokens.make_backdrop_frame(14, 12))
	DesignTokens.attach_glass_blur(self, 0.92, 2.0, DesignTokens.BORDER_HOVER, true)
	DesignTokens.attach_corner_ticks(self, DesignTokens.ACCENT_AMBER, 12.0, 1.5)
	_build_ui()
	get_viewport().size_changed.connect(_fit_to_viewport)
	_fit_to_viewport()
	GameBridge.state_updated.connect(_on_sim_updated)
	GameBridge.transfer_action_feedback.connect(_on_transfer_feedback)


func _process(delta: float) -> void:
	if not visible or not _dirty_refresh:
		return
	_refresh_accum += delta
	if _refresh_accum >= 0.40:
		_refresh_accum = 0.0
		_dirty_refresh = false
		_refresh_live_state(false)


func _on_sim_updated() -> void:
	if visible:
		_dirty_refresh = true


func _on_transfer_feedback(ok: bool, msg: String, _offer_id: int, _pending: bool) -> void:
	if _feedback_lbl != null and msg != "":
		_feedback_lbl.text = msg
		_feedback_lbl.add_theme_color_override("font_color", DesignTokens.ACCENT_GREEN if ok else DesignTokens.ACCENT_RED)
		_feedback_lbl.visible = true
	if visible:
		_refresh_live_state(true)
	transfer_completed.emit(ok, msg)


func _fit_to_viewport() -> void:
	var vp := get_viewport_rect().size
	if vp.x < 100.0 or vp.y < 100.0:
		vp = Vector2(1600, 900)
	var w := clampf(vp.x - 96.0, 740.0, 980.0)
	var h := clampf(vp.y - 96.0, 500.0, 680.0)
	var x0 := floorf((vp.x - w) * 0.5)
	var y0 := floorf(maxf(44.0, (vp.y - h) * 0.5))
	set_anchors_preset(Control.PRESET_TOP_LEFT)
	offset_left = x0
	offset_top = y0
	offset_right = x0 + w
	offset_bottom = y0 + h


func open_dialog() -> void:
	open_prefilled(0, 0, 120, 0, 0, 0, 0)


func open_prefilled(target_cid: int = 0, tab_idx: int = 0, comm_id: int = 120,
		qty_raw: int = 0, money_cents: int = 0, mode_idx: int = 0, aid_req_id: int = 0) -> void:
	if GameBridge.sim == null or not GameBridge.sim.call("is_initialized"):
		return
	_ensure_catalog()
	_linked_aid_req_id = aid_req_id
	_feedback_lbl.visible = false
	_fit_to_viewport()
	visible = true
	_refresh_live_state(true)

	# Select requested recipient
	if target_cid > 0:
		for i in range(_recip_ids.size()):
			if _recip_ids[i] == target_cid:
				_recip_opt.selected = i
				break

	_set_type_tab(clampi(tab_idx, 0, 2))
	_set_mode_idx(clampi(mode_idx, 0, 2))

	if _type_tab == 0 and comm_id > 0:
		for i in range(_comm_ids.size()):
			if _comm_ids[i] == comm_id:
				_comm_opt.selected = i
				break
		_update_slider_bounds()
		if qty_raw > 0:
			var want_u := clampf(float(qty_raw) / 100.0, _amount_spin.min_value, _amount_spin.max_value)
			_set_amount_value(want_u)
	elif _type_tab == 1:
		_equip_opt.selected = 0
		_update_slider_bounds()
		if qty_raw > 0:
			var want_a := clampf(float(qty_raw) / 100.0, _amount_spin.min_value, _amount_spin.max_value)
			_set_amount_value(want_a)
	elif _type_tab == 2:
		_update_slider_bounds()
		if money_cents > 0:
			var want_m := clampf(float(money_cents) / 100.0, _amount_spin.min_value, _amount_spin.max_value)
			_set_amount_value(want_m)

	_update_preview()
	DesignTokens.animate_shutter_open(self, Vector2(0, 10), 0.14)


func close_dialog() -> void:
	visible = false


func _ensure_catalog() -> void:
	if not _pt_by_id.is_empty() or GameBridge.sim == null:
		return
	var cat: Array = GameBridge.sim.call("get_periodic_table_catalog")
	for e in cat:
		if e is Dictionary:
			_pt_by_id[int(e.get("id", 0))] = e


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
	ic.texture = IconLibrary.get_icon("transfer_aid")
	ic.custom_minimum_size = Vector2(20, 20)
	ic.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
	ic.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
	ic.modulate = DesignTokens.ACCENT_AMBER
	hdr.add_child(ic)

	var title := Label.new()
	title.text = "ПЕРЕДАТЬ РЕСУРСЫ, ОРУЖИЕ ИЛИ ПОМОЩЬ ДРУГУ"
	title.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	title.clip_text = true
	DesignTokens.apply_display(title, 14, true, DesignTokens.TEXT_BRIGHT)
	hdr.add_child(title)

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

	# Scrollable body so 1280x720 / 150% DPI NEVER clips
	var scroll := ScrollContainer.new()
	scroll.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	scroll.size_flags_vertical = Control.SIZE_EXPAND_FILL
	scroll.horizontal_scroll_mode = ScrollContainer.SCROLL_MODE_DISABLED
	root.add_child(scroll)

	var body := VBoxContainer.new()
	body.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	body.add_theme_constant_override("separation", 8)
	scroll.add_child(body)

	# Incoming Pending Offers (visible only when friend sent us an offer!)
	_incoming_card = PanelContainer.new()
	_incoming_card.visible = false
	_incoming_card.add_theme_stylebox_override("panel", DesignTokens.make_flat_edges(DesignTokens.BG_AMBER_DIM, DesignTokens.ACCENT_AMBER, 3, 1, 1, 1, 1, 10, 8))
	body.add_child(_incoming_card)
	var inc_vb := VBoxContainer.new()
	inc_vb.add_theme_constant_override("separation", 6)
	_incoming_card.add_child(inc_vb)
	var inc_hdr := Label.new()
	inc_hdr.text = "ВХОДЯЩИЕ ПРЕДЛОЖЕНИЯ ПЕРЕДАЧИ (ТРЕБУЕТСЯ ПОДТВЕРЖДЕНИЕ)"
	DesignTokens.apply_display(inc_hdr, 11, true, DesignTokens.ACCENT_AMBER)
	inc_vb.add_child(inc_hdr)
	_incoming_box = VBoxContainer.new()
	_incoming_box.add_theme_constant_override("separation", 5)
	inc_vb.add_child(_incoming_box)

	# Feedback line
	_feedback_lbl = Label.new()
	_feedback_lbl.visible = false
	_feedback_lbl.autowrap_mode = TextServer.AUTOWRAP_WORD
	DesignTokens.apply_ui(_feedback_lbl, 11, "semibold", DesignTokens.ACCENT_GREEN)
	body.add_child(_feedback_lbl)

	# 2-Column Main Split: Left = Controls, Right = Live Preview
	var split := HBoxContainer.new()
	split.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	split.add_theme_constant_override("separation", 10)
	body.add_child(split)

	var left := VBoxContainer.new()
	left.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	left.size_flags_stretch_ratio = 1.45
	left.add_theme_constant_override("separation", 8)
	split.add_child(left)

	# 1. Recipient selector
	var rec_card := PanelContainer.new()
	rec_card.add_theme_stylebox_override("panel", DesignTokens.make_card(true, DesignTokens.BORDER_GRID, 10, 8))
	left.add_child(rec_card)
	var rec_vb := VBoxContainer.new()
	rec_vb.add_theme_constant_override("separation", 5)
	rec_card.add_child(rec_vb)
	var rec_l := Label.new()
	rec_l.text = "ПОЛУЧАТЕЛЬ (ИГРОКИ И СОЮЗНИКИ СВЕРХУ)"
	DesignTokens.apply_display(rec_l, 10, true, DesignTokens.ACCENT_AMBER)
	rec_vb.add_child(rec_l)
	_recip_opt = OptionButton.new()
	_recip_opt.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_recip_opt.clip_text = true
	_recip_opt.custom_minimum_size = Vector2(0, 30)
	DesignTokens.style_button(_recip_opt, "recessed", 8, 4)
	DesignTokens.apply_ui(_recip_opt, 11, "medium", DesignTokens.TEXT_PRIMARY)
	_recip_opt.item_selected.connect(func(_i):
		_update_preview()
		AudioSynth.play_click()
	)
	rec_vb.add_child(_recip_opt)

	# 2. Type tabs (3)
	var t_row := HBoxContainer.new()
	t_row.add_theme_constant_override("separation", 5)
	left.add_child(t_row)
	var t_defs := [
		["Ресурсы и топливо", "oil"],
		["Оружие и техника", "arms_crate"],
		["Деньги (казна)", "coins"],
	]
	for i in range(t_defs.size()):
		var b := Button.new()
		b.text = str(t_defs[i][0])
		b.icon = IconLibrary.get_icon(str(t_defs[i][1]))
		b.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		b.clip_text = true
		b.custom_minimum_size = Vector2(0, 32)
		DesignTokens.apply_ui(b, 11, "semibold", DesignTokens.TEXT_PRIMARY)
		var idx := i
		b.pressed.connect(func():
			_set_type_tab(idx)
			AudioSynth.play_click()
		)
		t_row.add_child(b)
		_type_btns.append(b)

	# 3. Item + Volume card
	var item_card := PanelContainer.new()
	item_card.add_theme_stylebox_override("panel", DesignTokens.make_card(true, DesignTokens.BORDER_GRID, 10, 8))
	left.add_child(item_card)
	var ivb := VBoxContainer.new()
	ivb.add_theme_constant_override("separation", 7)
	item_card.add_child(ivb)

	# Resource selector row
	_res_row = HBoxContainer.new()
	_res_row.add_theme_constant_override("separation", 8)
	ivb.add_child(_res_row)
	var rl := Label.new()
	rl.text = "Ресурс на складе:"
	DesignTokens.apply_ui(rl, 11, "medium", DesignTokens.TEXT_SECONDARY)
	_res_row.add_child(rl)
	_comm_opt = OptionButton.new()
	_comm_opt.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_comm_opt.clip_text = true
	_comm_opt.custom_minimum_size = Vector2(0, 28)
	DesignTokens.style_button(_comm_opt, "recessed", 8, 4)
	_comm_opt.item_selected.connect(func(_i):
		_update_slider_bounds()
		_update_preview()
	)
	_res_row.add_child(_comm_opt)

	# Arms / Equipment selector row
	_arms_row = HBoxContainer.new()
	_arms_row.visible = false
	_arms_row.add_theme_constant_override("separation", 8)
	ivb.add_child(_arms_row)
	var al := Label.new()
	al.text = "Вид поставки:"
	DesignTokens.apply_ui(al, 11, "medium", DesignTokens.TEXT_SECONDARY)
	_arms_row.add_child(al)
	_equip_opt = OptionButton.new()
	_equip_opt.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_equip_opt.clip_text = true
	_equip_opt.custom_minimum_size = Vector2(0, 28)
	for eq in EQUIP_CATALOG:
		_equip_opt.add_item(str(eq[1]))
	DesignTokens.style_button(_equip_opt, "recessed", 8, 4)
	_equip_opt.item_selected.connect(func(_i):
		_update_slider_bounds()
		_update_preview()
	)
	_arms_row.add_child(_equip_opt)

	# Exact Amount Slider + SpinBox + % Presets
	_amount_lbl = Label.new()
	_amount_lbl.text = "Точный объём передачи:"
	DesignTokens.apply_ui(_amount_lbl, 11, "semibold", DesignTokens.TEXT_PRIMARY)
	ivb.add_child(_amount_lbl)

	var vol_row := HBoxContainer.new()
	vol_row.add_theme_constant_override("separation", 8)
	ivb.add_child(vol_row)

	_amount_slider = HSlider.new()
	_amount_slider.min_value = 0.0
	_amount_slider.max_value = 100.0
	_amount_slider.step = 1.0
	_amount_slider.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_amount_slider.value_changed.connect(func(v: float):
		if _syncing_controls:
			return
		_syncing_controls = true
		_amount_spin.value = v
		_syncing_controls = false
		_update_preview()
	)
	vol_row.add_child(_amount_slider)

	_amount_spin = SpinBox.new()
	_amount_spin.min_value = 0.0
	_amount_spin.max_value = 100.0
	_amount_spin.step = 1.0
	_amount_spin.custom_minimum_size = Vector2(110, 28)
	_amount_spin.value_changed.connect(func(v: float):
		if _syncing_controls:
			return
		_syncing_controls = true
		_amount_slider.value = v
		_syncing_controls = false
		_update_preview()
	)
	vol_row.add_child(_amount_spin)

	_preset_row = HBoxContainer.new()
	_preset_row.add_theme_constant_override("separation", 6)
	ivb.add_child(_preset_row)
	for pdef in [[0.10, "10%"], [0.25, "25%"], [0.50, "50%"], [1.0, "Макс"]]:
		var pb := Button.new()
		pb.text = str(pdef[1])
		pb.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		pb.custom_minimum_size = Vector2(0, 26)
		DesignTokens.style_button(pb, "normal", 6, 3)
		DesignTokens.apply_mono(pb, 10, true, DesignTokens.TEXT_PRIMARY)
		var frac: float = float(pdef[0])
		pb.pressed.connect(func():
			var mx := _amount_spin.max_value
			var v := maxf(_amount_spin.step, floorf(mx * frac))
			_set_amount_value(clampf(v, _amount_spin.min_value, mx))
			_update_preview()
			AudioSynth.play_click()
		)
		_preset_row.add_child(pb)

	# One-shot vs Daily toggle
	_daily_row = HBoxContainer.new()
	_daily_row.add_theme_constant_override("separation", 8)
	ivb.add_child(_daily_row)
	_chk_daily = CheckBox.new()
	_chk_daily.text = "Ежедневная поставка (контракт)"
	DesignTokens.apply_ui(_chk_daily, 11, "medium", DesignTokens.TEXT_PRIMARY)
	_chk_daily.toggled.connect(func(on: bool):
		_dur_opt.disabled = not on
		_update_preview()
	)
	_daily_row.add_child(_chk_daily)

	_dur_opt = OptionButton.new()
	for dl in ["30 дн.", "60 дн.", "90 дн.", "180 дн."]:
		_dur_opt.add_item(dl)
	_dur_opt.selected = 0
	_dur_opt.disabled = true
	DesignTokens.style_button(_dur_opt, "recessed", 6, 3)
	_dur_opt.item_selected.connect(func(_i): _update_preview())
	_daily_row.add_child(_dur_opt)

	# 4. Deal Mode Selector (Gift / Loan / Barter)
	var mode_card := PanelContainer.new()
	mode_card.add_theme_stylebox_override("panel", DesignTokens.make_card(true, DesignTokens.BORDER_GRID, 10, 8))
	left.add_child(mode_card)
	var mvb := VBoxContainer.new()
	mvb.add_theme_constant_override("separation", 7)
	mode_card.add_child(mvb)
	var ml := Label.new()
	ml.text = "РЕЖИМ СДЕЛКИ"
	DesignTokens.apply_display(ml, 10, true, DesignTokens.ACCENT_AMBER)
	mvb.add_child(ml)

	var mrow := HBoxContainer.new()
	mrow.add_theme_constant_override("separation", 5)
	mvb.add_child(mrow)
	for i in range(3):
		var mlabels := ["Подарок", "В долг (кредит)", "Обмен / Бартер"]
		var mb := Button.new()
		mb.text = mlabels[i]
		mb.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		mb.custom_minimum_size = Vector2(0, 28)
		DesignTokens.apply_ui(mb, 11, "semibold", DesignTokens.TEXT_PRIMARY)
		var midx := i
		mb.pressed.connect(func():
			_set_mode_idx(midx)
			AudioSynth.play_click()
		)
		mrow.add_child(mb)
		_mode_btns.append(mb)

	# Loan parameters sub-panel
	_loan_box = PanelContainer.new()
	_loan_box.visible = false
	_loan_box.add_theme_stylebox_override("panel", DesignTokens.make_recessed_cell(8, 6))
	mvb.add_child(_loan_box)
	var lvb := VBoxContainer.new()
	lvb.add_theme_constant_override("separation", 5)
	_loan_box.add_child(lvb)

	var lt_row := HBoxContainer.new()
	lt_row.add_theme_constant_override("separation", 5)
	lvb.add_child(lt_row)
	var lt_l := Label.new()
	lt_l.text = "Срок кредита:"
	DesignTokens.apply_ui(lt_l, 10, "medium", DesignTokens.TEXT_SECONDARY)
	lt_row.add_child(lt_l)
	for td in [30, 90, 180, 365]:
		var tb := Button.new()
		tb.text = "%d дн." % td
		tb.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		tb.custom_minimum_size = Vector2(0, 24)
		var td_cap: int = td
		tb.pressed.connect(func():
			_loan_term_days = td_cap
			_style_loan_term_btns()
			_update_preview()
			AudioSynth.play_click()
		)
		lt_row.add_child(tb)
		_loan_term_btns[td] = tb
	_style_loan_term_btns()

	var lr_row := HFlowContainer.new()
	lr_row.add_theme_constant_override("h_separation", 10)
	lr_row.add_theme_constant_override("v_separation", 4)
	lvb.add_child(lr_row)

	var r_hb := HBoxContainer.new()
	r_hb.add_theme_constant_override("separation", 5)
	lr_row.add_child(r_hb)
	var r_lbl := Label.new()
	r_lbl.text = "Ставка (% годовых):"
	DesignTokens.apply_ui(r_lbl, 10, "medium", DesignTokens.TEXT_SECONDARY)
	r_hb.add_child(r_lbl)
	_loan_rate_spin = SpinBox.new()
	_loan_rate_spin.min_value = 0
	_loan_rate_spin.max_value = 15
	_loan_rate_spin.value = 0
	_loan_rate_spin.custom_minimum_size = Vector2(78, 24)
	_loan_rate_spin.value_changed.connect(func(_v): _update_preview())
	r_hb.add_child(_loan_rate_spin)

	var g_hb := HBoxContainer.new()
	g_hb.add_theme_constant_override("separation", 5)
	lr_row.add_child(g_hb)
	var g_lbl := Label.new()
	g_lbl.text = "Льготный период (дн.):"
	DesignTokens.apply_ui(g_lbl, 10, "medium", DesignTokens.TEXT_SECONDARY)
	g_hb.add_child(g_lbl)
	_loan_grace_spin = SpinBox.new()
	_loan_grace_spin.min_value = 0
	_loan_grace_spin.max_value = 60
	_loan_grace_spin.value = 15
	_loan_grace_spin.custom_minimum_size = Vector2(78, 24)
	_loan_grace_spin.value_changed.connect(func(_v): _update_preview())
	g_hb.add_child(_loan_grace_spin)

	# Barter parameters sub-panel
	_barter_box = PanelContainer.new()
	_barter_box.visible = false
	_barter_box.add_theme_stylebox_override("panel", DesignTokens.make_recessed_cell(8, 6))
	mvb.add_child(_barter_box)
	var bvb := VBoxContainer.new()
	bvb.add_theme_constant_override("separation", 5)
	_barter_box.add_child(bvb)

	var br1 := HBoxContainer.new()
	br1.add_theme_constant_override("separation", 6)
	bvb.add_child(br1)
	var br1_l := Label.new()
	br1_l.text = "Встречный ресурс:"
	DesignTokens.apply_ui(br1_l, 10, "medium", DesignTokens.TEXT_SECONDARY)
	br1.add_child(br1_l)
	_barter_comm_opt = OptionButton.new()
	_barter_comm_opt.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_barter_comm_opt.clip_text = true
	DesignTokens.style_button(_barter_comm_opt, "recessed", 6, 3)
	_barter_comm_opt.item_selected.connect(func(_i): _update_preview())
	br1.add_child(_barter_comm_opt)

	var br2 := HFlowContainer.new()
	br2.add_theme_constant_override("h_separation", 10)
	br2.add_theme_constant_override("v_separation", 4)
	bvb.add_child(br2)

	var bq_hb := HBoxContainer.new()
	bq_hb.add_theme_constant_override("separation", 5)
	br2.add_child(bq_hb)
	var bq_l := Label.new()
	bq_l.text = "Объём встречного ресурса:"
	DesignTokens.apply_ui(bq_l, 10, "medium", DesignTokens.TEXT_SECONDARY)
	bq_hb.add_child(bq_l)
	_barter_qty_spin = SpinBox.new()
	_barter_qty_spin.min_value = 0
	_barter_qty_spin.max_value = 50000
	_barter_qty_spin.value = 10
	_barter_qty_spin.custom_minimum_size = Vector2(92, 24)
	_barter_qty_spin.value_changed.connect(func(_v): _update_preview())
	bq_hb.add_child(_barter_qty_spin)

	var bm_hb := HBoxContainer.new()
	bm_hb.add_theme_constant_override("separation", 5)
	br2.add_child(bm_hb)
	var bm_l := Label.new()
	bm_l.text = "Встречная доплата (у.е.):"
	DesignTokens.apply_ui(bm_l, 10, "medium", DesignTokens.TEXT_SECONDARY)
	bm_hb.add_child(bm_l)
	_barter_money_spin = SpinBox.new()
	_barter_money_spin.min_value = 0
	_barter_money_spin.max_value = 500000
	_barter_money_spin.value = 0
	_barter_money_spin.custom_minimum_size = Vector2(96, 24)
	_barter_money_spin.value_changed.connect(func(_v): _update_preview())
	bm_hb.add_child(_barter_money_spin)

	# RIGHT COLUMN: LIVE PREVIEW & SUBMIT CTA
	var right_card := PanelContainer.new()
	right_card.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	right_card.size_flags_stretch_ratio = 1.0
	right_card.add_theme_stylebox_override("panel", DesignTokens.make_flat_edges(DesignTokens.BG_RECESSED, DesignTokens.ACCENT_AMBER, 2, 1, 1, 1, 1, 12, 10))
	split.add_child(right_card)

	var rvb := VBoxContainer.new()
	rvb.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	rvb.add_theme_constant_override("separation", 7)
	right_card.add_child(rvb)

	var r_hdr := Label.new()
	r_hdr.text = "СВОДКА И ПРЕДПРОСМОТР СДЕЛКИ"
	DesignTokens.apply_display(r_hdr, 11, true, DesignTokens.ACCENT_AMBER)
	rvb.add_child(r_hdr)
	rvb.add_child(HSeparator.new())

	_prev_have_lbl = _make_preview_line(rvb, "У вас сейчас: —", DesignTokens.TEXT_PRIMARY)
	_prev_after_lbl = _make_preview_line(rvb, "Останется после отправки: —", DesignTokens.TEXT_PRIMARY)
	_prev_gain_lbl = _make_preview_line(rvb, "Получит партнёр: —", DesignTokens.ACCENT_GREEN)
	_prev_val_lbl = _make_preview_line(rvb, "Оценка стоимости: —", DesignTokens.TEXT_SECONDARY)
	rvb.add_child(HSeparator.new())
	_prev_route_lbl = _make_preview_line(rvb, "Маршрут и срок: —", DesignTokens.ACCENT_BLUE)
	_prev_rel_lbl = _make_preview_line(rvb, "Влияние на отношения: —", DesignTokens.ACCENT_GREEN)

	_prev_err_lbl = Label.new()
	_prev_err_lbl.visible = false
	_prev_err_lbl.autowrap_mode = TextServer.AUTOWRAP_WORD
	DesignTokens.apply_ui(_prev_err_lbl, 11, "semibold", DesignTokens.ACCENT_RED)
	rvb.add_child(_prev_err_lbl)

	var sp := Control.new()
	sp.size_flags_vertical = Control.SIZE_EXPAND_FILL
	rvb.add_child(sp)

	_send_btn = Button.new()
	_send_btn.text = "ОТПРАВИТЬ ПЕРЕДАЧУ"
	_send_btn.icon = IconLibrary.get_icon("transfer_aid")
	_send_btn.custom_minimum_size = Vector2(0, 38)
	DesignTokens.style_chamfer_cta(_send_btn, "amber", 8.0, 12, 6)
	DesignTokens.apply_ui(_send_btn, 12, "semibold", DesignTokens.TEXT_BRIGHT)
	_send_btn.pressed.connect(_on_send_pressed)
	rvb.add_child(_send_btn)

	_set_type_tab(0)
	_set_mode_idx(0)


func _make_preview_line(parent: Control, txt: String, col: Color) -> Label:
	var l := Label.new()
	l.text = txt
	l.autowrap_mode = TextServer.AUTOWRAP_WORD
	DesignTokens.apply_mono(l, 11, false, col)
	parent.add_child(l)
	return l


func _style_loan_term_btns() -> void:
	for td in _loan_term_btns.keys():
		var b: Button = _loan_term_btns[td]
		DesignTokens.style_button(b, "amber" if int(td) == _loan_term_days else "normal", 6, 2)
		DesignTokens.apply_mono(b, 10, true, DesignTokens.TEXT_PRIMARY)


func _set_type_tab(idx: int) -> void:
	_type_tab = clampi(idx, 0, 2)
	for i in range(_type_btns.size()):
		DesignTokens.style_button(_type_btns[i], "amber" if i == _type_tab else "recessed", 8, 4)
	_res_row.visible = (_type_tab == 0)
	_arms_row.visible = (_type_tab == 1)
	_daily_row.visible = (_type_tab == 0 and _mode_idx != 1)
	if not _daily_row.visible:
		_chk_daily.button_pressed = false
	_update_slider_bounds()
	_update_preview()


func _set_mode_idx(idx: int) -> void:
	_mode_idx = clampi(idx, 0, 2)
	for i in range(_mode_btns.size()):
		DesignTokens.style_button(_mode_btns[i], "amber" if i == _mode_idx else "recessed", 8, 4)
	_loan_box.visible = (_mode_idx == 1)
	_barter_box.visible = (_mode_idx == 2)
	_daily_row.visible = (_type_tab == 0 and _mode_idx != 1)
	if not _daily_row.visible:
		_chk_daily.button_pressed = false
	_update_preview()


func _set_amount_value(v: float) -> void:
	_syncing_controls = true
	_amount_slider.value = v
	_amount_spin.value = v
	_syncing_controls = false


func _update_slider_bounds() -> void:
	_syncing_controls = true
	if _type_tab == 0:
		var cid_k := _selected_comm_id()
		var max_u := floorf(float(int(_comm_stocks.get(cid_k, 0))) / 100.0)
		_amount_lbl.text = "Количество ресурса (доступно: %.0f ед.):" % max_u
		_amount_slider.min_value = 0.0
		_amount_slider.max_value = maxf(1.0, max_u)
		_amount_slider.step = 1.0
		_amount_spin.min_value = 0.0
		_amount_spin.max_value = maxf(1.0, max_u)
		_amount_spin.step = 1.0
		var def_v := clampf(floorf(max_u * 0.25), 1.0, max_u) if max_u >= 1.0 else 0.0
		_amount_slider.value = def_v
		_amount_spin.value = def_v
	elif _type_tab == 1:
		var eq_idx := clampi(_equip_opt.selected, 0, EQUIP_CATALOG.size() - 1)
		var eq_code := str(EQUIP_CATALOG[eq_idx][0])
		if eq_code == "":
			var max_a := floorf(float(_cached_my_arms_raw) / 100.0)
			_amount_lbl.text = "Ящики вооружений ВПК (на складе: %.0f ед.):" % max_a
			_amount_slider.min_value = 0.0
			_amount_slider.max_value = maxf(1.0, max_a)
			_amount_slider.step = 1.0
			_amount_spin.min_value = 0.0
			_amount_spin.max_value = maxf(1.0, max_a)
			_amount_spin.step = 1.0
			var def_a := clampf(floorf(max_a * 0.25), 1.0, max_a) if max_a >= 1.0 else 0.0
			_amount_slider.value = def_a
			_amount_spin.value = def_a
		else:
			_amount_lbl.text = "Количество дивизий/партий техники (1 - 10):"
			_amount_slider.min_value = 1.0
			_amount_slider.max_value = 10.0
			_amount_slider.step = 1.0
			_amount_spin.min_value = 1.0
			_amount_spin.max_value = 10.0
			_amount_spin.step = 1.0
			_amount_slider.value = 1.0
			_amount_spin.value = 1.0
	else:
		var max_m := floorf(float(_cached_my_treasury_cents) / 100.0)
		_amount_lbl.text = "Сумма из казны (доступно: %.0f у.е.):" % max_m
		_amount_slider.min_value = 0.0
		_amount_slider.max_value = maxf(1.0, max_m)
		_amount_slider.step = 10.0
		_amount_spin.min_value = 0.0
		_amount_spin.max_value = maxf(1.0, max_m)
		_amount_spin.step = 10.0
		var def_m := clampf(floorf(max_m * 0.10), 10.0, max_m) if max_m >= 10.0 else max_m
		_amount_slider.value = def_m
		_amount_spin.value = def_m
	_syncing_controls = false


func _selected_recip_id() -> int:
	if _recip_opt == null or _recip_opt.selected < 0 or _recip_opt.selected >= _recip_ids.size():
		return 0
	return _recip_ids[_recip_opt.selected]


func _selected_comm_id() -> int:
	if _comm_opt == null or _comm_opt.selected < 0 or _comm_opt.selected >= _comm_ids.size():
		return 120
	return _comm_ids[_comm_opt.selected]


func _selected_barter_comm_id() -> int:
	if _barter_comm_opt == null or _barter_comm_opt.selected < 0 or _barter_comm_opt.selected >= _barter_comm_ids.size():
		return 0
	return _barter_comm_ids[_barter_comm_opt.selected]


func _refresh_live_state(force: bool) -> void:
	if GameBridge.sim == null or not GameBridge.sim.call("is_initialized"):
		return
	var my_cid := GameBridge.player_country_id
	var eco: Dictionary = GameBridge.sim.call("get_country_economy_snapshot", my_cid)
	var offers_snap: Dictionary = GameBridge.sim.call("get_transfer_offers_snapshot", my_cid) if GameBridge.sim.has_method("get_transfer_offers_snapshot") else {}
	var inc: Array = offers_snap.get("incoming", [])

	_cached_my_treasury_cents = int(eco.get("treasury_cents", 0))
	var stocks_arr: PackedInt64Array = eco.get("stocks", PackedInt64Array())
	_cached_my_arms_raw = int(stocks_arr[127]) if stocks_arr.size() > 127 else 0
	_comm_stocks.clear()
	for k in range(1, mini(128, stocks_arr.size())):
		if int(stocks_arr[k]) > 0:
			_comm_stocks[k] = int(stocks_arr[k])

	var sig := "%d|%d|%d|%d" % [my_cid, _cached_my_treasury_cents / 100, _comm_stocks.size(), inc.size()]
	for o in inc:
		sig += "|%d:%d" % [int(o.get("id", 0)), int(o.get("expires_in", 0))]
	if not force and sig == _last_sig:
		_update_preview()
		return
	_last_sig = sig

	# 1. Populate recipients (NEVER wipe while popup is open!)
	if not _recip_opt.get_popup().visible:
		var prev_r := _selected_recip_id()
		_recip_opt.clear()
		_recip_ids.clear()
		var all_c: Array = GameBridge.sim.call("get_all_countries_summary")
		var rows: Array = []
		for c in all_c:
			if not (c is Dictionary) or not bool(c.get("alive", true)):
				continue
			var cid := int(c.get("id", 0))
			if cid <= 0 or cid == my_cid or bool(c.get("at_war_with_player", false)):
				continue
			var is_hum := bool(c.get("is_human_controlled", false))
			var is_al := bool(c.get("ally_with_player", false))
			var prio := (0 if is_hum else 2) + (0 if is_al else 1)
			rows.append({"prio": prio, "c": c})
		rows.sort_custom(func(a, b):
			if int(a["prio"]) != int(b["prio"]):
				return int(a["prio"]) < int(b["prio"])
			return float(a["c"].get("gdp", 0.0)) > float(b["c"].get("gdp", 0.0))
		)
		for r in rows:
			var c: Dictionary = r["c"]
			var cid := int(c.get("id", 0))
			var tags: Array[String] = []
			if bool(c.get("is_human_controlled", false)):
				var pn := str(c.get("player_nick", ""))
				tags.append(("Игрок: " + pn) if pn != "" else "Игрок")
			if bool(c.get("ally_with_player", false)):
				tags.append("Союзник")
			if int(c.get("war_count", 0)) > 0:
				tags.append("В войне")
			var suffix := (" [" + ", ".join(tags) + "]") if not tags.is_empty() else ""
			_recip_opt.add_item("%s%s" % [str(c.get("name", "")), suffix])
			_recip_ids.append(cid)
			if cid == prev_r:
				_recip_opt.selected = _recip_ids.size() - 1

	# 2. Populate resources with stock > 0
	if not _comm_opt.get_popup().visible:
		var prev_k := _selected_comm_id()
		_comm_opt.clear()
		_comm_ids.clear()
		var seen: Dictionary = {}
		for k in KEY_COMM_PRIORITY:
			if int(_comm_stocks.get(k, 0)) > 0 and _pt_by_id.has(k):
				seen[k] = true
				_comm_ids.append(k)
				_comm_opt.add_item("%s (на складе: %.0f ед.)" % [str(_pt_by_id[k].get("name_ru", "")), float(_comm_stocks[k]) / 100.0])
				if k == prev_k:
					_comm_opt.selected = _comm_ids.size() - 1
		for k in range(1, 128):
			if seen.has(k) or int(_comm_stocks.get(k, 0)) <= 0 or not _pt_by_id.has(k):
				continue
			if int(_pt_by_id[k].get("tier", 3)) == 3:
				continue
			_comm_ids.append(k)
			_comm_opt.add_item("%s (на складе: %.0f ед.)" % [str(_pt_by_id[k].get("name_ru", "")), float(_comm_stocks[k]) / 100.0])
			if k == prev_k:
				_comm_opt.selected = _comm_ids.size() - 1
		if _comm_ids.is_empty():
			_comm_opt.add_item("Нет ресурсов на складе")

	# 3. Populate barter counter-resource list once
	if _barter_comm_ids.is_empty():
		_barter_comm_opt.clear()
		_barter_comm_opt.add_item("Без встречного ресурса (только доплата)")
		_barter_comm_ids.append(0)
		for k in KEY_COMM_PRIORITY:
			if _pt_by_id.has(k):
				_barter_comm_opt.add_item(str(_pt_by_id[k].get("name_ru", "")))
				_barter_comm_ids.append(k)
		if _barter_comm_ids.size() > 2:
			_barter_comm_opt.selected = 2 # Default Steel

	# 4. Rebuild incoming confirmation offers
	_rebuild_incoming_offers(inc)
	_update_preview()


func _rebuild_incoming_offers(inc: Array) -> void:
	for ch in _incoming_box.get_children():
		_incoming_box.remove_child(ch)
		ch.queue_free()
	_incoming_card.visible = not inc.is_empty()
	for o in inc:
		var oid := int(o.get("id", 0))
		var kind_i := int(o.get("kind", 0))
		var mode_i := int(o.get("mode", 0))
		var row_card := PanelContainer.new()
		row_card.add_theme_stylebox_override("panel", DesignTokens.make_recessed_cell(8, 6))
		_incoming_box.add_child(row_card)

		var rvb := VBoxContainer.new()
		rvb.add_theme_constant_override("separation", 5)
		row_card.add_child(rvb)

		var desc_what := ""
		if kind_i == 0:
			desc_what = "%s: %.0f ед.%s" % [str(o.get("commodity_name", "Ресурс")), float(int(o.get("commodity_qty", 0))) / 100.0,
				(" / день (%d дн.)" % int(o.get("duration_days", 30))) if bool(o.get("is_daily", false)) else ""]
		elif kind_i == 1:
			if str(o.get("equip_unit_type", "")) == "":
				desc_what = "Вооружения (ВПК): %.0f ед." % (float(int(o.get("commodity_qty", 0))) / 100.0)
			else:
				desc_what = "%s x%d див." % [str(o.get("equip_unit_name", "Техника")), int(o.get("equip_count", 1))]
		else:
			desc_what = "Казна: %.0f у.е." % (float(int(o.get("money_cents", 0))) / 100.0)

		var mode_ru := "Подарок"
		if mode_i == 1:
			mode_ru = "Кредит (%.0f%%, %d дн.)" % [float(int(o.get("loan_rate_bps", 0))) / 100.0, int(o.get("loan_term_days", 90))]
		elif mode_i == 2:
			var bparts: Array[String] = []
			if int(o.get("barter_commodity_id", 0)) > 0 and int(o.get("barter_qty", 0)) > 0:
				bparts.append("%s %.0f ед." % [str(o.get("barter_commodity_name", "")), float(int(o.get("barter_qty", 0))) / 100.0])
			if int(o.get("barter_money_cents", 0)) > 0:
				bparts.append("%.0f у.е." % (float(int(o.get("barter_money_cents", 0))) / 100.0))
			mode_ru = "Бартер (взамен: %s)" % ", ".join(bparts)

		var lb := Label.new()
		lb.autowrap_mode = TextServer.AUTOWRAP_WORD
		lb.text = "От %s: %s  |  %s  |  Истекает через %d дн." % [
			str(o.get("sender_name", "")), desc_what, mode_ru, int(o.get("expires_in", 15))
		]
		DesignTokens.apply_mono(lb, 10, true, DesignTokens.TEXT_PRIMARY)
		rvb.add_child(lb)

		var act_row := HFlowContainer.new()
		act_row.add_theme_constant_override("h_separation", 6)
		act_row.add_theme_constant_override("v_separation", 4)
		rvb.add_child(act_row)

		var ov_spin: SpinBox = null
		var can_override := (kind_i == 0 or kind_i == 2 or (kind_i == 1 and str(o.get("equip_unit_type", "")) == ""))
		if can_override:
			var ol := Label.new()
			ol.text = "Объём:"
			DesignTokens.apply_ui(ol, 10, "medium", DesignTokens.TEXT_SECONDARY)
			act_row.add_child(ol)
			ov_spin = SpinBox.new()
			var max_val := float(int(o.get("money_cents", 0)) if kind_i == 2 else int(o.get("commodity_qty", 0))) / 100.0
			ov_spin.min_value = 1.0
			ov_spin.max_value = maxf(1.0, max_val)
			ov_spin.value = max_val
			ov_spin.custom_minimum_size = Vector2(92, 24)
			act_row.add_child(ov_spin)

		var b_acc := Button.new()
		b_acc.text = "Принять"
		b_acc.icon = IconLibrary.get_icon("check")
		DesignTokens.style_button(b_acc, "sage", 8, 3)
		b_acc.pressed.connect(func():
			var oq := -1
			var om := -1
			if ov_spin != null:
				if kind_i == 2:
					om = int(round(ov_spin.value * 100.0))
				else:
					oq = int(round(ov_spin.value * 100.0))
			GameBridge.submit_command({
				"action": "respond_transfer_offer",
				"offer_id": oid,
				"accept": true,
				"override_qty": oq,
				"override_money_cents": om,
			})
			AudioSynth.play_confirm()
		)
		act_row.add_child(b_acc)

		var b_rej := Button.new()
		b_rej.text = "Отклонить"
		b_rej.icon = IconLibrary.get_icon("close")
		DesignTokens.style_button(b_rej, "danger", 8, 3)
		b_rej.pressed.connect(func():
			GameBridge.submit_command({
				"action": "respond_transfer_offer",
				"offer_id": oid,
				"accept": false,
				"override_qty": -1,
				"override_money_cents": -1,
			})
			AudioSynth.play_click()
		)
		act_row.add_child(b_rej)


func _build_offer_dict() -> Dictionary:
	var eq_idx := clampi(_equip_opt.selected, 0, EQUIP_CATALOG.size() - 1) if _equip_opt != null else 0
	var eq_code := str(EQUIP_CATALOG[eq_idx][0]) if _type_tab == 1 else ""
	var dur_vals := [30, 60, 90, 180]
	var dur_d: int = dur_vals[clampi(_dur_opt.selected, 0, 3)] if _dur_opt != null else 30
	var val := _amount_spin.value if _amount_spin != null else 0.0
	return {
		"recipient_id": _selected_recip_id(),
		"aid_req_id": _linked_aid_req_id,
		"kind": _type_tab,
		"mode": _mode_idx,
		"commodity_id": _selected_comm_id() if _type_tab == 0 else (127 if _type_tab == 1 else 0),
		"commodity_qty": int(round(val * 100.0)) if (_type_tab == 0 or (_type_tab == 1 and eq_code == "")) else 0,
		"equip_unit_type": eq_code,
		"equip_count": int(round(val)) if (_type_tab == 1 and eq_code != "") else 0,
		"money_cents": int(round(val * 100.0)) if _type_tab == 2 else 0,
		"is_daily": _chk_daily.button_pressed if (_type_tab == 0 and _mode_idx != 1) else false,
		"duration_days": dur_d,
		"loan_term_days": _loan_term_days,
		"loan_rate_bps": int(round(_loan_rate_spin.value * 100.0)) if _loan_rate_spin != null else 0,
		"loan_grace_days": int(_loan_grace_spin.value) if _loan_grace_spin != null else 15,
		"barter_commodity_id": _selected_barter_comm_id() if _mode_idx == 2 else 0,
		"barter_qty": int(round(_barter_qty_spin.value * 100.0)) if _mode_idx == 2 else 0,
		"barter_money_cents": int(round(_barter_money_spin.value * 100.0)) if _mode_idx == 2 else 0,
	}


func _update_preview() -> void:
	if GameBridge.sim == null or not GameBridge.sim.has_method("preview_transfer_offer"):
		return
	var offer := _build_offer_dict()
	var pv: Dictionary = GameBridge.sim.call("preview_transfer_offer", GameBridge.player_country_id, offer)
	var valid := bool(pv.get("valid", false))
	var ulbl := str(pv.get("unit_label", "ед."))
	if valid:
		var is_eq := (_type_tab == 1 and str(offer.get("equip_unit_type", "")) != "")
		var have_f := float(int(pv.get("sender_have", 0))) / 100.0
		var after_f := float(int(pv.get("sender_after", 0))) / 100.0
		var gain_raw := int(pv.get("recipient_gain", 0))
		var have_u := "у.е." if (_type_tab == 2 or is_eq) else "ед."
		_prev_have_lbl.text = "У вас сейчас: %.1f %s" % [have_f, have_u]
		_prev_after_lbl.text = "Останется после отправки: %.1f %s" % [after_f, have_u]
		_prev_gain_lbl.text = "Получит партнёр: %s" % (
			("%d див." % gain_raw) if is_eq else ("%.1f %s%s" % [float(gain_raw) / 100.0, ulbl, "/день" if bool(offer.get("is_daily", false)) else ""])
		)
		_prev_val_lbl.text = "Оценка стоимости: %.1f у.е." % (float(int(pv.get("estimated_value_cents", 0))) / 100.0)
		_prev_route_lbl.text = "Маршрут: %s (~%d дн.)" % [str(pv.get("route_ru", "")), int(pv.get("eta_days", 1))]
		_prev_rel_lbl.text = "Влияние на отношения: %+.1f" % float(pv.get("relation_delta", 0.0))
		_prev_err_lbl.visible = false
	else:
		_prev_err_lbl.text = str(pv.get("error_ru", "Проверьте параметры передачи."))
		_prev_err_lbl.visible = true
	_send_btn.disabled = not valid


func _on_send_pressed() -> void:
	if GameBridge.sim == null:
		return
	var offer := _build_offer_dict()
	GameBridge.submit_command({
		"action": "send_transfer_offer",
		"offer": offer,
	})
	_linked_aid_req_id = 0
	AudioSynth.play_confirm()
