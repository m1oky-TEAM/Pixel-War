class_name DossierPanel
extends Control
## Reusable "Штабное досье" archive-paper document component (#E4DEC8 / #1F1E1A)
## with GPU-blurred modal scrim, 2.5D cursor-tilt card body, geometric vector seal parallax,
## typographical rules, and signature footer.
## Designed for Peace Treaties, UN/NATO/CSTO Charters, and future Constitution / Laws screens.

signal close_requested

var backdrop_scrim: ColorRect = null
var tilt_card: TiltCard25D = null
var sheet_panel: PanelContainer = null
var doc_code_label: Label = null
var doc_date_label: Label = null
var title_label: Label = null
var subtitle_label: Label = null
var seal_rect: TextureRect = null
var seal_badge_label: Label = null
var seal_holder: Control = null
var content_scroll: ScrollContainer = null
var content_vbox: VBoxContainer = null
var footer_hbox: HBoxContainer = null
var close_btn: Button = null

var _preferred_size := Vector2(740, 580)
var _seal_color := DesignTokens.PAPER_SEAL_RED


func _ready() -> void:
	set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	mouse_filter = Control.MOUSE_FILTER_STOP
	z_index = 25
	visible = false
	_build_shell()
	get_viewport().size_changed.connect(_fit_to_viewport)
	_fit_to_viewport()


func _build_shell() -> void:
	# Real GPU blurred dimmed desk backdrop behind the paper dossier
	backdrop_scrim = ColorRect.new()
	backdrop_scrim.name = "DossierBackdrop"
	backdrop_scrim.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	backdrop_scrim.color = Color(0.0, 0.0, 0.0, 0.0)
	backdrop_scrim.mouse_filter = Control.MOUSE_FILTER_STOP
	DesignTokens.attach_glass_blur(backdrop_scrim, 0.68, 2.1, Color(0, 0, 0, 0), false)
	add_child(backdrop_scrim)

	# Centered static hitbox 2.5D tilt card
	tilt_card = TiltCard25D.new()
	tilt_card.name = "DossierTiltCard"
	tilt_card.max_tilt_deg = 3.8
	tilt_card.shadow_parallax_px = 11.0
	tilt_card.body_shift_px = 3.5
	tilt_card.hover_scale_boost = 0.005
	tilt_card.sheen_tint = Color(1.0, 0.98, 0.92, 0.14)
	tilt_card.shadow_alpha = 0.55
	add_child(tilt_card)

	# Archive paper sheet (#E4DEC8) with double-rule archival framing
	sheet_panel = PanelContainer.new()
	sheet_panel.name = "ArchiveSheet"
	sheet_panel.add_theme_stylebox_override("panel", DesignTokens.make_flat(
		DesignTokens.PAPER_BG, DesignTokens.PAPER_RULE, 0, 2, 0, 0, 0))
	tilt_card.set_card_content(sheet_panel)

	var inner_margin := MarginContainer.new()
	inner_margin.add_theme_constant_override("margin_left", 22)
	inner_margin.add_theme_constant_override("margin_right", 22)
	inner_margin.add_theme_constant_override("margin_top", 16)
	inner_margin.add_theme_constant_override("margin_bottom", 16)
	sheet_panel.add_child(inner_margin)

	var root_vb := VBoxContainer.new()
	root_vb.add_theme_constant_override("separation", 10)
	inner_margin.add_child(root_vb)

	# Top archival classification bar
	var meta_hb := HBoxContainer.new()
	meta_hb.add_theme_constant_override("separation", 10)
	root_vb.add_child(meta_hb)

	doc_code_label = Label.new()
	doc_code_label.text = "ШТАБНОЕ ДОСЬЕ // ОФИЦИАЛЬНЫЙ ДОКУМЕНТ"
	DesignTokens.apply_mono(doc_code_label, 10, true, DesignTokens.PAPER_SEAL_RED)
	meta_hb.add_child(doc_code_label)

	var sp := Control.new()
	sp.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	meta_hb.add_child(sp)

	doc_date_label = Label.new()
	doc_date_label.text = ""
	DesignTokens.apply_mono(doc_date_label, 10, false, DesignTokens.PAPER_INK_MUTED)
	meta_hb.add_child(doc_date_label)

	close_btn = Button.new()
	close_btn.icon = IconLibrary.get_icon("close")
	close_btn.tooltip_text = "Закрыть документ (Esc)"
	close_btn.custom_minimum_size = Vector2(28, 26)
	DesignTokens.style_button(close_btn, "dossier", 5, 3)
	close_btn.pressed.connect(func(): close_requested.emit())
	meta_hb.add_child(close_btn)

	# Double archival horizontal rule
	root_vb.add_child(_make_rule(2, DesignTokens.PAPER_INK))

	# Document Title & Subtitle header
	var hdr_vb := VBoxContainer.new()
	hdr_vb.add_theme_constant_override("separation", 3)
	root_vb.add_child(hdr_vb)

	title_label = DesignTokens.make_ellipsis_label("ОФИЦИАЛЬНЫЙ ДОКУМЕНТ", 19, DesignTokens.PAPER_INK)
	DesignTokens.apply_display(title_label, 19, true, DesignTokens.PAPER_INK)
	hdr_vb.add_child(title_label)

	subtitle_label = Label.new()
	subtitle_label.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	DesignTokens.apply_ui(subtitle_label, 12, "medium", DesignTokens.PAPER_INK_MUTED)
	hdr_vb.add_child(subtitle_label)

	root_vb.add_child(_make_rule(1, DesignTokens.PAPER_RULE))

	# Scrollable document body
	content_scroll = ScrollContainer.new()
	content_scroll.size_flags_vertical = Control.SIZE_EXPAND_FILL
	content_scroll.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	content_scroll.horizontal_scroll_mode = ScrollContainer.SCROLL_MODE_DISABLED
	root_vb.add_child(content_scroll)

	content_vbox = VBoxContainer.new()
	content_vbox.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	content_vbox.add_theme_constant_override("separation", 9)
	content_scroll.add_child(content_vbox)

	# Footer divider + Signature / Confirmation strip
	root_vb.add_child(_make_rule(1, DesignTokens.PAPER_RULE))

	footer_hbox = HBoxContainer.new()
	footer_hbox.add_theme_constant_override("separation", 10)
	root_vb.add_child(footer_hbox)

	# Floating geometric wax / ink seal layer (Layer 2 parallax!)
	seal_holder = Control.new()
	seal_holder.name = "OfficialSeal"
	seal_holder.mouse_filter = Control.MOUSE_FILTER_IGNORE
	seal_holder.custom_minimum_size = Vector2(76, 76)
	seal_holder.size = Vector2(76, 76)
	seal_holder.z_index = 3
	tilt_card.visual_body.add_child(seal_holder)

	seal_rect = TextureRect.new()
	seal_rect.mouse_filter = Control.MOUSE_FILTER_IGNORE
	seal_rect.texture = IconLibrary.get_icon("seal_stamp")
	seal_rect.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
	seal_rect.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
	seal_rect.size = Vector2(68, 68)
	seal_rect.position = Vector2(4, 0)
	seal_rect.pivot_offset = Vector2(34, 34)
	seal_rect.rotation = deg_to_rad(-11.0)
	seal_rect.modulate = Color(_seal_color.r, _seal_color.g, _seal_color.b, 0.24)
	seal_holder.add_child(seal_rect)

	seal_badge_label = Label.new()
	seal_badge_label.mouse_filter = Control.MOUSE_FILTER_IGNORE
	seal_badge_label.text = "УТВЕРЖДЕНО"
	seal_badge_label.horizontal_alignment = HORIZONTAL_ALIGNMENT_CENTER
	seal_badge_label.position = Vector2(-6, 56)
	seal_badge_label.size = Vector2(88, 16)
	seal_badge_label.rotation = deg_to_rad(-11.0)
	DesignTokens.apply_mono(seal_badge_label, 8, true, Color(_seal_color.r, _seal_color.g, _seal_color.b, 0.58))
	seal_holder.add_child(seal_badge_label)

	tilt_card.register_parallax_layer(seal_holder, 6.5)


func configure_dossier(preferred_size: Vector2, doc_code: String, title_text: String,
		subtitle_text: String, seal_text: String = "УТВЕРЖДЕНО",
		wax_red: bool = true, date_text: String = "") -> void:
	_preferred_size = preferred_size
	_seal_color = DesignTokens.PAPER_SEAL_RED if wax_red else DesignTokens.PAPER_SEAL_DARK
	if doc_code_label != null:
		doc_code_label.text = doc_code
		doc_code_label.add_theme_color_override("font_color", _seal_color)
	if title_label != null:
		title_label.text = title_text
	if subtitle_label != null:
		subtitle_label.text = subtitle_text
		subtitle_label.visible = not subtitle_text.is_empty()
	if doc_date_label != null:
		doc_date_label.text = date_text
	if seal_rect != null:
		seal_rect.modulate = Color(_seal_color.r, _seal_color.g, _seal_color.b, 0.24)
	if seal_badge_label != null:
		seal_badge_label.text = seal_text
		seal_badge_label.add_theme_color_override("font_color", Color(_seal_color.r, _seal_color.g, _seal_color.b, 0.62))
	_fit_to_viewport()


func open_dossier() -> void:
	_fit_to_viewport()
	visible = true
	if tilt_card != null:
		DesignTokens.animate_shutter_open(tilt_card, Vector2(0, 12), 0.15)


func close_dossier() -> void:
	visible = false


func clear_content() -> void:
	if content_vbox == null:
		return
	for ch in content_vbox.get_children():
		ch.queue_free()


func clear_footer() -> void:
	if footer_hbox == null:
		return
	for ch in footer_hbox.get_children():
		ch.queue_free()


## Helper: builds an inset archival card (#DAD2B7) inside the dossier body.
func make_inset_panel(pad_h: int = 12, pad_v: int = 9) -> PanelContainer:
	var p := PanelContainer.new()
	p.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	p.add_theme_stylebox_override("panel", DesignTokens.make_dossier_box(true, pad_h, pad_v))
	return p


## Helper: section subheader with crisp archival underline.
func add_section_title(text: String) -> VBoxContainer:
	var vb := VBoxContainer.new()
	vb.add_theme_constant_override("separation", 3)
	var lb := Label.new()
	lb.text = text.to_upper()
	DesignTokens.apply_display(lb, 12, true, DesignTokens.PAPER_INK)
	vb.add_child(lb)
	vb.add_child(_make_rule(1, DesignTokens.PAPER_RULE))
	content_vbox.add_child(vb)
	return vb


## Helper: crisp archival horizontal rule.
func _make_rule(height_px: int, col: Color) -> ColorRect:
	var r := ColorRect.new()
	r.color = col
	r.custom_minimum_size = Vector2(0, height_px)
	r.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	r.mouse_filter = Control.MOUSE_FILTER_IGNORE
	return r


func _fit_to_viewport() -> void:
	if tilt_card == null:
		return
	var vp := get_viewport_rect().size
	if vp.x < 100.0 or vp.y < 100.0:
		vp = Vector2(1600, 900)
	var w := minf(_preferred_size.x, vp.x - 40.0)
	var h := minf(_preferred_size.y, vp.y - 44.0)
	tilt_card.size = Vector2(w, h)
	tilt_card.position = Vector2(roundf((vp.x - w) * 0.5), roundf((vp.y - h) * 0.5))
	if seal_holder != null:
		seal_holder.position = Vector2(w - 104.0, 52.0)
		tilt_card.update_parallax_base_positions()
