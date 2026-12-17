class_name DesignTokens
extends RefCounted
## Centralized design system for Pixel-War "Тактический командный стол / Цифровой штаб".
## Single source of truth for palette, cached 0-2 px StyleBoxFlat styles, GPU blur/grain/chamfer
## overlays, L-shaped tactical corner ticks, typography helpers, and mechanical relay transitions.

# === DARK TACTICAL HQ PALETTE ===
const BG_BASE := Color("#151614")        # Warm matte graphite (primary panels)
const BG_ELEVATED := Color("#1C1E1B")    # Elevated cards / active windows
const BG_RECESSED := Color("#0F100E")    # Recessed numeric cells / inputs
const BG_HOVER := Color("#242722")       # Button / row hover
const BG_ACTIVE := Color("#2B2E27")      # Pressed / active state
const BG_AMBER_DIM := Color("#2B2314")   # Active amber tinted button fill
const BG_RED_DIM := Color("#2C1815")     # Alert / danger button fill
const BG_GREEN_DIM := Color("#1B281C")   # Surplus / accept button fill
const BG_BLUE_DIM := Color("#162329")    # Steel blue / UN / diplomacy fill

const BORDER_GRID := Color("#30342D")    # 1 px frames & internal grid
const BORDER_HOVER := Color("#4E5248")   # Hover / focus / corner brackets

const TEXT_PRIMARY := Color("#E6E2D8")   # Titanium-ivory primary text
const TEXT_BRIGHT := Color("#F5F1E8")    # Hover bright ink
const TEXT_SECONDARY := Color("#8A897E") # Muted khaki secondary labels
const TEXT_DISABLED := Color("#5A5B53")  # Inactive / disabled

const ACCENT_AMBER := Color("#D99B26")   # Selection, active tabs, lasso, orders
const ACCENT_RED := Color("#C84232")     # War, alert, deficit, low org
const ACCENT_GREEN := Color("#5E8C61")   # Surplus, allies, ready
const ACCENT_BLUE := Color("#4B7A8C")    # Rare cold accent (UN, diplomacy, tech, navy)

# === STAFF DOSSIER (ARCHIVE PAPER) PALETTE ===
const PAPER_BG := Color("#E4DEC8")       # Archive paper sheet
const PAPER_INSET := Color("#DAD2B7")    # Nested dossier cards / blocks
const PAPER_HOVER := Color("#CFC6A8")    # Dossier button hover
const PAPER_INK := Color("#1F1E1A")      # Primary typographical ink
const PAPER_INK_MUTED := Color("#575348")# Secondary ink
const PAPER_RULE := Color("#A89F88")     # Dividers & table lines
const PAPER_SEAL_RED := Color("#8E342A") # Sealing wax stamp / sign CTA
const PAPER_SEAL_DARK := Color("#2A2B27")# Official dark ink stamp

# === CACHED RESOURCES (ZERO PER-FRAME ALLOCATIONS) ===
static var _style_cache: Dictionary = {}
static var _shader_matte: Shader = null
static var _shader_blur_h: Shader = null
static var _shader_blur_v: Shader = null
static var _shader_chamfer: Shader = null
static var _shader_tilt_sheen: Shader = null


static func _get_shader_matte() -> Shader:
	if _shader_matte == null:
		_shader_matte = load("res://shaders/ui_matte_grain.gdshader") as Shader
	return _shader_matte


static func _get_shader_blur_h() -> Shader:
	if _shader_blur_h == null:
		_shader_blur_h = load("res://shaders/ui_blur_pass_h.gdshader") as Shader
	return _shader_blur_h


static func _get_shader_blur_v() -> Shader:
	if _shader_blur_v == null:
		_shader_blur_v = load("res://shaders/ui_blur_pass_v.gdshader") as Shader
	return _shader_blur_v


static func _get_shader_chamfer() -> Shader:
	if _shader_chamfer == null:
		_shader_chamfer = load("res://shaders/ui_chamfer_panel.gdshader") as Shader
	return _shader_chamfer


static func get_shader_tilt_sheen() -> Shader:
	if _shader_tilt_sheen == null:
		_shader_tilt_sheen = load("res://shaders/ui_tilt_sheen.gdshader") as Shader
	return _shader_tilt_sheen


## Cached StyleBoxFlat with corner radius strictly clamped to 0..2 px.
static func make_flat(bg: Color, border: Color = BORDER_GRID, radius: int = 1,
		border_w: int = 1, pad_h: int = 10, pad_v: int = 6,
		shadow_sz: int = 0) -> StyleBoxFlat:
	var r := clampi(radius, 0, 2)
	var key := "%s|%s|%d|%d|%d|%d|%d" % [bg.to_html(true), border.to_html(true), r, border_w, pad_h, pad_v, shadow_sz]
	if _style_cache.has(key):
		return _style_cache[key]
	var sb := StyleBoxFlat.new()
	sb.bg_color = bg
	sb.border_color = border
	sb.set_border_width_all(border_w)
	sb.set_corner_radius_all(r)
	sb.content_margin_left = float(pad_h)
	sb.content_margin_right = float(pad_h)
	sb.content_margin_top = float(pad_v)
	sb.content_margin_bottom = float(pad_v)
	if shadow_sz > 0:
		sb.shadow_color = Color(0.0, 0.0, 0.0, 0.42)
		sb.shadow_size = shadow_sz
		sb.shadow_offset = Vector2(0, 3)
	_style_cache[key] = sb
	return sb


static func make_flat_edges(bg: Color, border: Color, bw_l: int, bw_t: int, bw_r: int, bw_b: int,
		radius: int = 1, pad_h: int = 10, pad_v: int = 6) -> StyleBoxFlat:
	var r := clampi(radius, 0, 2)
	var key := "e|%s|%s|%d|%d|%d|%d|%d|%d|%d" % [bg.to_html(true), border.to_html(true), bw_l, bw_t, bw_r, bw_b, r, pad_h, pad_v]
	if _style_cache.has(key):
		return _style_cache[key]
	var sb := StyleBoxFlat.new()
	sb.bg_color = bg
	sb.border_color = border
	sb.border_width_left = bw_l
	sb.border_width_top = bw_t
	sb.border_width_right = bw_r
	sb.border_width_bottom = bw_b
	sb.set_corner_radius_all(r)
	sb.content_margin_left = float(pad_h)
	sb.content_margin_right = float(pad_h)
	sb.content_margin_top = float(pad_v)
	sb.content_margin_bottom = float(pad_v)
	_style_cache[key] = sb
	return sb


## Transparent container padding box for panels backed by GlassBlurBackdrop or MatteGrainBackdrop.
static func make_backdrop_frame(pad_h: int = 12, pad_v: int = 10, border_col: Color = Color(0, 0, 0, 0), border_w: int = 0) -> StyleBoxFlat:
	return make_flat(Color(0, 0, 0, 0), border_col, 0, border_w, pad_h, pad_v, 0)


static func make_recessed_cell(pad_h: int = 7, pad_v: int = 3, border_col: Color = BORDER_GRID) -> StyleBoxFlat:
	return make_flat(BG_RECESSED, border_col, 1, 1, pad_h, pad_v, 0)


static func make_card(elevated: bool = true, border_col: Color = BORDER_GRID, pad_h: int = 12, pad_v: int = 10) -> StyleBoxFlat:
	return make_flat(BG_ELEVATED if elevated else BG_BASE, border_col, 1, 1, pad_h, pad_v, 0)


static func make_dossier_box(inset: bool = false, pad_h: int = 12, pad_v: int = 8) -> StyleBoxFlat:
	return make_flat(PAPER_INSET if inset else PAPER_BG, PAPER_RULE, 0, 1, pad_h, pad_v, 0)


static func make_progress_bg() -> StyleBoxFlat:
	return make_flat(BG_RECESSED, BORDER_GRID, 0, 1, 0, 0, 0)


static func make_progress_fill(fill_col: Color = ACCENT_AMBER) -> StyleBoxFlat:
	return make_flat(fill_col, fill_col, 0, 0, 0, 0, 0)


## Consistent tactical button styling (zero 6-8 px corners, monochrome icon tinting).
static func style_button(btn: BaseButton, variant: String = "normal", pad_h: int = 10, pad_v: int = 6) -> void:
	if btn == null:
		return
	var norm_bg := BG_ELEVATED
	var norm_bd := BORDER_GRID
	var hov_bg := BG_HOVER
	var hov_bd := BORDER_HOVER
	var prs_bg := BG_AMBER_DIM
	var prs_bd := ACCENT_AMBER
	var txt_col := TEXT_PRIMARY
	var txt_hov := TEXT_BRIGHT
	var txt_prs := ACCENT_AMBER
	var ico_norm := TEXT_SECONDARY
	var ico_hov := TEXT_PRIMARY
	var ico_prs := ACCENT_AMBER

	match variant:
		"amber":
			norm_bg = BG_AMBER_DIM
			norm_bd = ACCENT_AMBER
			hov_bg = Color("#382D18")
			hov_bd = Color("#EBB13D")
			prs_bg = Color("#46381D")
			prs_bd = Color("#F5C35A")
			txt_col = TEXT_BRIGHT
			txt_prs = TEXT_BRIGHT
			ico_norm = ACCENT_AMBER
			ico_hov = Color("#F5C35A")
		"danger":
			norm_bg = BG_RED_DIM
			norm_bd = ACCENT_RED
			hov_bg = Color("#3D201B")
			hov_bd = Color("#DE5644")
			prs_bg = Color("#4D2620")
			prs_bd = Color("#EB6E5D")
			txt_col = Color("#F2D7D2")
			txt_prs = TEXT_BRIGHT
			ico_norm = ACCENT_RED
			ico_hov = Color("#EB6E5D")
			ico_prs = TEXT_BRIGHT
		"sage":
			norm_bg = BG_GREEN_DIM
			norm_bd = ACCENT_GREEN
			hov_bg = Color("#243625")
			hov_bd = Color("#74A877")
			prs_bg = Color("#2D422E")
			prs_bd = Color("#8AC08D")
			txt_col = Color("#DCE8DC")
			txt_prs = TEXT_BRIGHT
			ico_norm = ACCENT_GREEN
			ico_hov = Color("#8AC08D")
			ico_prs = TEXT_BRIGHT
		"steel":
			norm_bg = BG_BLUE_DIM
			norm_bd = ACCENT_BLUE
			hov_bg = Color("#1F313A")
			hov_bd = Color("#6199AE")
			prs_bg = Color("#273E49")
			prs_bd = Color("#76B0C6")
			txt_col = Color("#D7E6EC")
			txt_prs = TEXT_BRIGHT
			ico_norm = ACCENT_BLUE
			ico_hov = Color("#76B0C6")
			ico_prs = TEXT_BRIGHT
		"recessed":
			norm_bg = BG_RECESSED
			norm_bd = BORDER_GRID
			hov_bg = BG_ELEVATED
			hov_bd = BORDER_HOVER
		"ghost":
			norm_bg = Color(0, 0, 0, 0)
			norm_bd = Color(0, 0, 0, 0)
			hov_bg = Color(0.15, 0.16, 0.14, 0.85)
			hov_bd = BORDER_GRID
			prs_bg = BG_AMBER_DIM
			prs_bd = ACCENT_AMBER
		"dossier":
			norm_bg = PAPER_INSET
			norm_bd = PAPER_RULE
			hov_bg = PAPER_HOVER
			hov_bd = PAPER_INK_MUTED
			prs_bg = Color("#C2B898")
			prs_bd = PAPER_INK
			txt_col = PAPER_INK
			txt_hov = PAPER_INK
			txt_prs = PAPER_INK
			ico_norm = PAPER_INK_MUTED
			ico_hov = PAPER_INK
			ico_prs = PAPER_INK
		"dossier_stamp":
			norm_bg = PAPER_SEAL_RED
			norm_bd = Color("#6A231B")
			hov_bg = Color("#A33D32")
			hov_bd = PAPER_SEAL_RED
			prs_bg = Color("#742820")
			prs_bd = PAPER_INK
			txt_col = PAPER_BG
			txt_hov = Color("#F5F0E1")
			txt_prs = PAPER_BG
			ico_norm = PAPER_BG
			ico_hov = Color("#F5F0E1")
			ico_prs = PAPER_BG

	var bw := 0 if variant == "ghost" else 1
	var r := 0 if variant.begins_with("dossier") else 1
	btn.add_theme_stylebox_override("normal", make_flat(norm_bg, norm_bd, r, bw, pad_h, pad_v))
	btn.add_theme_stylebox_override("hover", make_flat(hov_bg, hov_bd, r, 1, pad_h, pad_v))
	btn.add_theme_stylebox_override("focus", make_flat(hov_bg, hov_bd, r, 1, pad_h, pad_v))
	btn.add_theme_stylebox_override("pressed", make_flat(prs_bg, prs_bd, r, 1, pad_h, pad_v))
	btn.add_theme_stylebox_override("hover_pressed", make_flat(prs_bg, prs_bd, r, 1, pad_h, pad_v))
	btn.add_theme_stylebox_override("disabled", make_flat(
		Color(0.84, 0.81, 0.72, 0.65) if variant.begins_with("dossier") else Color(0.067, 0.071, 0.063, 0.72),
		PAPER_RULE if variant.begins_with("dossier") else Color(0.141, 0.153, 0.133, 0.75), r, 1, pad_h, pad_v))

	btn.add_theme_color_override("font_color", txt_col)
	btn.add_theme_color_override("font_hover_color", txt_hov)
	btn.add_theme_color_override("font_focus_color", txt_col)
	btn.add_theme_color_override("font_pressed_color", txt_prs)
	btn.add_theme_color_override("font_hover_pressed_color", txt_prs)
	btn.add_theme_color_override("font_disabled_color", PAPER_INK_MUTED if variant.begins_with("dossier") else TEXT_DISABLED)

	btn.add_theme_color_override("icon_normal_color", ico_norm)
	btn.add_theme_color_override("icon_hover_color", ico_hov)
	btn.add_theme_color_override("icon_focus_color", ico_hov)
	btn.add_theme_color_override("icon_pressed_color", ico_prs)
	btn.add_theme_color_override("icon_hover_pressed_color", ico_prs)
	btn.add_theme_color_override("icon_disabled_color", TEXT_DISABLED)


## Preserves true full-color textures (e.g. country flags) on Buttons after style_button().
static func preserve_flag_icon_colors(btn: Button) -> void:
	if btn == null:
		return
	btn.add_theme_color_override("icon_normal_color", Color.WHITE)
	btn.add_theme_color_override("icon_hover_color", Color.WHITE)
	btn.add_theme_color_override("icon_focus_color", Color.WHITE)
	btn.add_theme_color_override("icon_pressed_color", Color.WHITE)
	btn.add_theme_color_override("icon_hover_pressed_color", Color.WHITE)


## Selectively styles primary CTA buttons with a crisp 45-degree chamfered corner + Tektur display font.
static func style_chamfer_cta(btn: Button, variant: String = "amber", chamfer_px: float = 9.0,
		pad_h: int = 16, pad_v: int = 8) -> void:
	if btn == null:
		return
	var fill_n := BG_AMBER_DIM
	var fill_h := Color("#3B2E17")
	var fill_p := Color("#4B3A1D")
	var bd_n := ACCENT_AMBER
	var bd_h := Color("#F0B843")
	var txt := TEXT_BRIGHT
	var ico := ACCENT_AMBER
	match variant:
		"danger":
			fill_n = BG_RED_DIM
			fill_h = Color("#42201A")
			fill_p = Color("#542720")
			bd_n = ACCENT_RED
			bd_h = Color("#E35C4A")
			txt = Color("#F5DDD8")
			ico = ACCENT_RED
		"sage":
			fill_n = BG_GREEN_DIM
			fill_h = Color("#263B27")
			fill_p = Color("#314B32")
			bd_n = ACCENT_GREEN
			bd_h = Color("#7CB37F")
			txt = Color("#E4EFE4")
			ico = ACCENT_GREEN
		"dossier_stamp":
			fill_n = PAPER_SEAL_RED
			fill_h = Color("#A53D32")
			fill_p = Color("#742820")
			bd_n = Color("#5A1D16")
			bd_h = PAPER_INK
			txt = PAPER_BG
			ico = PAPER_BG

	var empty := make_backdrop_frame(pad_h, pad_v)
	btn.add_theme_stylebox_override("normal", empty)
	btn.add_theme_stylebox_override("hover", empty)
	btn.add_theme_stylebox_override("focus", empty)
	btn.add_theme_stylebox_override("pressed", empty)
	btn.add_theme_stylebox_override("hover_pressed", empty)
	btn.add_theme_stylebox_override("disabled", empty)
	btn.add_theme_font_override("font", IconLibrary.get_display_font(true))
	btn.add_theme_color_override("font_color", txt)
	btn.add_theme_color_override("font_hover_color", Color("#FFFFFF") if variant != "dossier_stamp" else Color("#FAF6EA"))
	btn.add_theme_color_override("font_focus_color", txt)
	btn.add_theme_color_override("font_pressed_color", txt)
	btn.add_theme_color_override("font_disabled_color", Color("#7C7667") if variant == "dossier_stamp" else Color("#7E8077"))
	btn.add_theme_color_override("icon_normal_color", ico)
	btn.add_theme_color_override("icon_hover_color", Color("#FFFFFF"))
	btn.add_theme_color_override("icon_pressed_color", ico)
	btn.add_theme_color_override("icon_disabled_color", Color("#7C7667") if variant == "dossier_stamp" else Color("#6C6E66"))

	var existing := btn.get_node_or_null("_ChamferBg")
	if existing != null:
		existing.queue_free()
	var bg := _ChamferNode.new()
	bg.name = "_ChamferBg"
	bg.setup(btn, fill_n, fill_h, fill_p, bd_n, bd_h, chamfer_px, 0.0, 0.0, 0.0, 3.0, variant == "dossier_stamp")
	btn.add_child(bg)


## Attaches a 45-degree chamfered header plate to a large modal header control.
static func attach_chamfer_header(ctrl: Control, fill_col: Color = BG_RECESSED,
		border_col: Color = BORDER_HOVER, chamfer_tr: float = 10.0) -> void:
	if ctrl == null:
		return
	var existing := ctrl.get_node_or_null("_ChamferHeaderBg")
	if existing != null:
		existing.queue_free()
	var bg := _ChamferNode.new()
	bg.name = "_ChamferHeaderBg"
	bg.setup(ctrl, fill_col, fill_col, fill_col, border_col, border_col, 0.0, chamfer_tr, 0.0, 0.0, 3.0)
	ctrl.add_child(bg)


## Attaches matte warm graphite + subtle 2-3% film grain shader behind persistent HUD bars.
static func attach_matte_grain(ctrl: Control, edge_mask: Vector4 = Vector4(0, 0, 0, 1),
		alpha: float = 0.94, base_col: Color = BG_BASE) -> void:
	if ctrl == null:
		return
	var existing := ctrl.get_node_or_null("_MatteGrainBg")
	if existing != null:
		existing.queue_free()
	var bg := _MatteGrainNode.new()
	bg.name = "_MatteGrainBg"
	bg.setup(ctrl, Color(base_col.r, base_col.g, base_col.b, alpha), BORDER_GRID, edge_mask)
	ctrl.add_child(bg)


## Attaches real 2-pass separable GPU Gaussian blur + IGN dithering + 1 px top/left Fresnel bevel
## behind floating/modal windows. Automatically costs ZERO GPU work when parent.visible == false.
static func attach_glass_blur(ctrl: Control, tint_alpha: float = 0.80, blur_spread: float = 1.85,
		border_col: Color = BORDER_GRID, draw_border: bool = true) -> void:
	if ctrl == null:
		return
	var existing := ctrl.get_node_or_null("_GlassBlurBg")
	if existing != null:
		existing.queue_free()
	var bg := _GlassBlurNode.new()
	bg.name = "_GlassBlurBg"
	bg.setup(ctrl, Color(BG_BASE.r, BG_BASE.g, BG_BASE.b, tint_alpha), border_col, blur_spread, draw_border)
	ctrl.add_child(bg)


## Attaches thin 1-2 px L-shaped tactical corner ticks onto an active working window or card.
static func attach_corner_ticks(ctrl: Control, tick_color: Color = BORDER_HOVER,
		arm_len: float = 9.0, thickness: float = 1.5) -> void:
	if ctrl == null:
		return
	var existing := ctrl.get_node_or_null("_CornerTicks")
	if existing != null:
		existing.queue_free()
	var ov := _CornerTicksNode.new()
	ov.name = "_CornerTicks"
	ov.setup(ctrl, tick_color, arm_len, thickness)
	ctrl.add_child(ov)


## Typography application helpers.
static func apply_display(ctrl: Control, font_size: int = 15, bold: bool = true, color: Color = TEXT_PRIMARY) -> void:
	if ctrl == null:
		return
	ctrl.add_theme_font_override("font", IconLibrary.get_display_font(bold))
	ctrl.add_theme_font_size_override("font_size", font_size)
	if color != Color(-1, -1, -1, -1):
		ctrl.add_theme_color_override("font_color", color)


static func apply_ui(ctrl: Control, font_size: int = 12, weight: String = "regular", color: Color = TEXT_PRIMARY) -> void:
	if ctrl == null:
		return
	ctrl.add_theme_font_override("font", IconLibrary.get_ui_font(weight))
	ctrl.add_theme_font_size_override("font_size", font_size)
	if color != Color(-1, -1, -1, -1):
		ctrl.add_theme_color_override("font_color", color)


static func apply_mono(ctrl: Control, font_size: int = 12, bold: bool = false, color: Color = TEXT_PRIMARY) -> void:
	if ctrl == null:
		return
	ctrl.add_theme_font_override("font", IconLibrary.get_mono_font(bold))
	ctrl.add_theme_font_size_override("font_size", font_size)
	if color != Color(-1, -1, -1, -1):
		ctrl.add_theme_color_override("font_color", color)


## Ensures ultra-long country names / nicknames truncate cleanly with ellipsis instead of stretching layout.
static func make_ellipsis_label(text: String = "", font_size: int = 12, color: Color = TEXT_PRIMARY,
		mono: bool = false, weight: String = "regular") -> Label:
	var lb := Label.new()
	lb.text = text
	lb.clip_text = true
	lb.text_overrun_behavior = TextServer.OVERRUN_TRIM_ELLIPSIS
	if mono:
		apply_mono(lb, font_size, weight == "bold" or weight == "semibold", color)
	else:
		apply_ui(lb, font_size, weight, color)
	return lb


## Crisp mechanical relay/shutter open animation (~130 ms, non-linear sharp settle, no sluggish fade).
static func animate_shutter_open(ctrl: Control, slide_offset: Vector2 = Vector2(0, 8), duration: float = 0.135) -> void:
	if ctrl == null or not ctrl.is_inside_tree():
		return
	var target_pos := ctrl.position
	ctrl.modulate = Color(1.0, 1.0, 1.0, 0.0)
	ctrl.position = target_pos + slide_offset
	var tw := ctrl.create_tween()
	tw.set_parallel(true)
	tw.set_trans(Tween.TRANS_EXPO)
	tw.set_ease(Tween.EASE_OUT)
	tw.tween_property(ctrl, "position", target_pos, duration)
	tw.tween_property(ctrl, "modulate:a", 1.0, duration * 0.72)


# ==============================================================================
# INTERNAL LIGHTWEIGHT NODE2D OVERLAYS (Zero PanelContainer layout interference!)
# ==============================================================================

class _MatteGrainNode extends Node2D:
	var _host: Control = null
	var _rect: ColorRect = null
	var _mat: ShaderMaterial = null

	func setup(host: Control, base_col: Color, border_col: Color, edge_mask: Vector4) -> void:
		_host = host
		show_behind_parent = true
		_rect = ColorRect.new()
		_rect.mouse_filter = Control.MOUSE_FILTER_IGNORE
		_rect.color = Color.WHITE
		_mat = ShaderMaterial.new()
		_mat.shader = DesignTokens._get_shader_matte()
		_mat.set_shader_parameter("base_color", base_col)
		_mat.set_shader_parameter("border_color", border_col)
		_mat.set_shader_parameter("edge_mask", edge_mask)
		_rect.material = _mat
		add_child(_rect)
		if not _host.resized.is_connected(_sync):
			_host.resized.connect(_sync)
		_sync()

	func _ready() -> void:
		_sync()

	func _sync() -> void:
		if _host == null or _rect == null or _mat == null:
			return
		var sz := _host.size
		_rect.position = Vector2.ZERO
		_rect.size = sz
		_mat.set_shader_parameter("panel_size", sz)


class _GlassBlurNode extends Node2D:
	var _host: Control = null
	var _bbc_h: BackBufferCopy = null
	var _rect_h: ColorRect = null
	var _bbc_v: BackBufferCopy = null
	var _rect_v: ColorRect = null
	var _mat_h: ShaderMaterial = null
	var _mat_v: ShaderMaterial = null
	var _tint: Color = Color(0.082, 0.086, 0.078, 0.80)
	var _border: Color = Color("#30342D")
	var _spread: float = 1.85
	var _draw_border: bool = true

	func setup(host: Control, tint_col: Color, border_col: Color, blur_spread: float, draw_border: bool) -> void:
		_host = host
		_tint = tint_col
		_border = border_col
		_spread = blur_spread
		_draw_border = draw_border
		show_behind_parent = true

		_bbc_h = BackBufferCopy.new()
		_bbc_h.copy_mode = BackBufferCopy.COPY_MODE_VIEWPORT
		add_child(_bbc_h)

		_rect_h = ColorRect.new()
		_rect_h.mouse_filter = Control.MOUSE_FILTER_IGNORE
		_rect_h.color = Color.WHITE
		_mat_h = ShaderMaterial.new()
		_mat_h.shader = DesignTokens._get_shader_blur_h()
		_mat_h.set_shader_parameter("blur_spread", _spread)
		_rect_h.material = _mat_h
		add_child(_rect_h)

		_bbc_v = BackBufferCopy.new()
		_bbc_v.copy_mode = BackBufferCopy.COPY_MODE_VIEWPORT
		add_child(_bbc_v)

		_rect_v = ColorRect.new()
		_rect_v.mouse_filter = Control.MOUSE_FILTER_IGNORE
		_rect_v.color = Color.WHITE
		_mat_v = ShaderMaterial.new()
		_mat_v.shader = DesignTokens._get_shader_blur_v()
		_mat_v.set_shader_parameter("blur_spread", _spread)
		_mat_v.set_shader_parameter("glass_tint", _tint)
		_mat_v.set_shader_parameter("border_color", _border)
		_mat_v.set_shader_parameter("draw_border", 1.0 if _draw_border else 0.0)
		_rect_v.material = _mat_v
		add_child(_rect_v)

		if not _host.resized.is_connected(_sync):
			_host.resized.connect(_sync)
		if not _host.visibility_changed.is_connected(_sync):
			_host.visibility_changed.connect(_sync)
		_sync()

	func _ready() -> void:
		_sync()

	func _sync() -> void:
		if _host == null or _rect_h == null or _rect_v == null:
			return
		var sz := _host.size
		if sz.x < 1.0 or sz.y < 1.0:
			return
		_rect_h.position = Vector2.ZERO
		_rect_h.size = sz
		_rect_v.position = Vector2.ZERO
		_rect_v.size = sz
		_mat_v.set_shader_parameter("panel_size", sz)


class _ChamferNode extends Node2D:
	var _host: Control = null
	var _rect: ColorRect = null
	var _mat: ShaderMaterial = null
	var _fill_n: Color
	var _fill_h: Color
	var _fill_p: Color
	var _bd_n: Color
	var _bd_h: Color
	var _hovered: bool = false
	var _pressed: bool = false
	var _is_paper: bool = false

	func setup(host: Control, fn: Color, fh: Color, fp: Color, bn: Color, bh: Color,
			c_br: float, c_tr: float, c_tl: float, c_bl: float, accent_left: float, is_paper: bool = false) -> void:
		_host = host
		_fill_n = fn
		_fill_h = fh
		_fill_p = fp
		_bd_n = bn
		_bd_h = bh
		_is_paper = is_paper
		show_behind_parent = true

		_rect = ColorRect.new()
		_rect.mouse_filter = Control.MOUSE_FILTER_IGNORE
		_rect.color = Color.WHITE
		_mat = ShaderMaterial.new()
		_mat.shader = DesignTokens._get_shader_chamfer()
		_mat.set_shader_parameter("fill_color", _fill_n)
		_mat.set_shader_parameter("border_color", _bd_n)
		_mat.set_shader_parameter("chamfer_br", c_br)
		_mat.set_shader_parameter("chamfer_tr", c_tr)
		_mat.set_shader_parameter("chamfer_tl", c_tl)
		_mat.set_shader_parameter("chamfer_bl", c_bl)
		_mat.set_shader_parameter("accent_bar_left", accent_left)
		_rect.material = _mat
		add_child(_rect)

		if not _host.resized.is_connected(_sync):
			_host.resized.connect(_sync)
		if _host is BaseButton:
			var bb := _host as BaseButton
			bb.mouse_entered.connect(func(): _hovered = true; _update_state())
			bb.mouse_exited.connect(func(): _hovered = false; _pressed = false; _update_state())
			bb.button_down.connect(func(): _pressed = true; _update_state())
			bb.button_up.connect(func(): _pressed = false; _update_state())
			bb.draw.connect(_update_state)
		_sync()

	func _ready() -> void:
		_sync()

	func _update_state() -> void:
		if _mat == null or _host == null:
			return
		var disabled := (_host is BaseButton and (_host as BaseButton).disabled)
		if disabled:
			if _is_paper:
				_mat.set_shader_parameter("fill_color", Color("#CFC7B2"))
				_mat.set_shader_parameter("border_color", DesignTokens.PAPER_RULE)
			else:
				_mat.set_shader_parameter("fill_color", Color(0.095, 0.10, 0.092, 0.84))
				_mat.set_shader_parameter("border_color", DesignTokens.BORDER_GRID)
		elif _pressed:
			_mat.set_shader_parameter("fill_color", _fill_p)
			_mat.set_shader_parameter("border_color", _bd_h)
		elif _hovered:
			_mat.set_shader_parameter("fill_color", _fill_h)
			_mat.set_shader_parameter("border_color", _bd_h)
		else:
			_mat.set_shader_parameter("fill_color", _fill_n)
			_mat.set_shader_parameter("border_color", _bd_n)

	func _sync() -> void:
		if _host == null or _rect == null or _mat == null:
			return
		var sz := _host.size
		_rect.position = Vector2.ZERO
		_rect.size = sz
		_mat.set_shader_parameter("panel_size", sz)
		_update_state()


class _CornerTicksNode extends Node2D:
	var _host: Control = null
	var _color: Color = Color("#4E5248")
	var _arm: float = 9.0
	var _thick: float = 1.5

	func setup(host: Control, col: Color, arm: float, thick: float) -> void:
		_host = host
		_color = col
		_arm = arm
		_thick = thick
		z_index = 0
		if not _host.resized.is_connected(queue_redraw):
			_host.resized.connect(queue_redraw)
		queue_redraw()

	func _draw() -> void:
		if _host == null:
			return
		var s := _host.size
		if s.x < 12.0 or s.y < 12.0:
			return
		var a := minf(_arm, minf(s.x, s.y) * 0.25)
		var o := 0.5
		# Top-left L
		draw_line(Vector2(o, o), Vector2(o + a, o), _color, _thick)
		draw_line(Vector2(o, o), Vector2(o, o + a), _color, _thick)
		# Top-right L
		draw_line(Vector2(s.x - o, o), Vector2(s.x - o - a, o), _color, _thick)
		draw_line(Vector2(s.x - o, o), Vector2(s.x - o, o + a), _color, _thick)
		# Bottom-left L
		draw_line(Vector2(o, s.y - o), Vector2(o + a, s.y - o), _color, _thick)
		draw_line(Vector2(o, s.y - o), Vector2(o, s.y - o - a), _color, _thick)
		# Bottom-right L
		draw_line(Vector2(s.x - o, s.y - o), Vector2(s.x - o - a, s.y - o), _color, _thick)
		draw_line(Vector2(s.x - o, s.y - o), Vector2(s.x - o, s.y - o - a), _color, _thick)
