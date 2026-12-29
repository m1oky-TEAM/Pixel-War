class_name TiltCard25D
extends Control
## Anti-jitter 2.5D cursor-tilting card container with 3-layer depth parallax
## (contact shadow / visual card body / foreground emblems or seals).
##
## Architectural anti-jitter guarantees:
## 1. THIS outer Control is a 100% STATIC hitbox (never translates, rotates, or scales).
## 2. Hover state is computed strictly against the static local Rect2(ZERO, size),
##    immune to child mouse_filter=STOP stealing and edge-hover oscillation.
## 3. Delta is clamped (dt = min(delta, 0.05)).
## 4. Explicit rest deadzone snaps values < 0.01 to exact 0.0 (zero subpixel jitter).
## 5. Pivot dynamically tracks size * 0.5 for exact HiDPI / responsive resizing.

signal card_clicked

@export var max_tilt_deg: float = 4.2
@export var shadow_parallax_px: float = 9.0
@export var body_shift_px: float = 3.0
@export var hover_scale_boost: float = 0.008
@export var damping_speed: float = 11.5
@export var sheen_tint: Color = Color(1.0, 0.97, 0.90, 0.11)
@export var shadow_alpha: float = 0.44
@export var clickable: bool = false

var visual_body: Control = null
var _shadow_panel: Panel = null
var _sheen_rect: ColorRect = null
var _sheen_mat: ShaderMaterial = null
var _parallax_items: Array[Dictionary] = []

var is_card_hovered: bool = false
var hover_change_count: int = 0
var _cur_tilt: Vector2 = Vector2.ZERO   # normalized -1..1
var _cur_lift: float = 0.0              # 0..1
var _body_base_pos: Vector2 = Vector2.ZERO
var _has_pointer_event: bool = false
var _pointer_canvas_pos: Vector2 = Vector2.ZERO


func _init() -> void:
	mouse_filter = Control.MOUSE_FILTER_PASS


func _ready() -> void:
	_ensure_layers()
	resized.connect(_sync_layout)
	_sync_layout()


func _ensure_layers() -> void:
	if visual_body != null:
		return
	# Layer 0: Contact drop shadow (shifts opposite to tilt for 2.5D depth)
	_shadow_panel = Panel.new()
	_shadow_panel.name = "ContactShadow"
	_shadow_panel.mouse_filter = Control.MOUSE_FILTER_IGNORE
	var sh := StyleBoxFlat.new()
	sh.bg_color = Color(0.02, 0.02, 0.02, shadow_alpha)
	sh.set_corner_radius_all(1)
	sh.shadow_color = Color(0.0, 0.0, 0.0, shadow_alpha * 0.85)
	sh.shadow_size = 14
	sh.shadow_offset = Vector2(0, 6)
	_shadow_panel.add_theme_stylebox_override("panel", sh)
	add_child(_shadow_panel)

	# Layer 1: Visually transformed card body (holds actual UI content)
	visual_body = Control.new()
	visual_body.name = "VisualBody"
	visual_body.mouse_filter = Control.MOUSE_FILTER_PASS
	add_child(visual_body)

	# Layer 1b: Physical directional lamp sheen shader overlay
	_sheen_rect = ColorRect.new()
	_sheen_rect.name = "PhysicalSheen"
	_sheen_rect.mouse_filter = Control.MOUSE_FILTER_IGNORE
	_sheen_rect.z_index = 4
	_sheen_mat = ShaderMaterial.new()
	_sheen_mat.shader = DesignTokens.get_shader_tilt_sheen()
	_sheen_mat.set_shader_parameter("sheen_color", sheen_tint)
	_sheen_rect.material = _sheen_mat
	visual_body.add_child(_sheen_rect)


## Adds content control inside the visually tilted layer (filling the card).
func set_card_content(content: Control) -> void:
	_ensure_layers()
	content.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	visual_body.add_child(content)
	# Keep sheen overlay above content
	visual_body.move_child(_sheen_rect, visual_body.get_child_count() - 1)
	_sync_layout()


## Registers a foreground element (e.g., archival wax seal or country badge)
## that floats above visual_body with independent parallax offset.
func register_parallax_layer(node: Control, depth_px: float = 6.0) -> void:
	if node == null:
		return
	_parallax_items.append({
		"node": node,
		"base_pos": node.position,
		"depth": depth_px,
		"initialized": true
	})


func update_parallax_base_positions() -> void:
	for item in _parallax_items:
		var n: Control = item.get("node") as Control
		if n != null and is_instance_valid(n):
			var depth: float = float(item.get("depth", 0.0))
			# Subtract current active parallax displacement so resizing mid-hover never accumulates drift!
			item["base_pos"] = n.position - _cur_tilt * depth


func set_parallax_base_position(node: Control, base_pos: Vector2) -> void:
	if node == null or not is_instance_valid(node):
		return
	for item in _parallax_items:
		if item.get("node") == node:
			var depth: float = float(item.get("depth", 0.0))
			item["base_pos"] = base_pos
			node.position = base_pos + _cur_tilt * depth
			return
	node.position = base_pos


func reset_hover_telemetry() -> void:
	hover_change_count = 0


func _notification(what: int) -> void:
	if what == NOTIFICATION_MOUSE_EXIT or what == NOTIFICATION_WM_MOUSE_EXIT or what == NOTIFICATION_APPLICATION_FOCUS_OUT:
		_has_pointer_event = false
		_pointer_canvas_pos = Vector2(-99999.0, -99999.0)
		if is_card_hovered:
			is_card_hovered = false
			hover_change_count += 1


func _input(event: InputEvent) -> void:
	if event is InputEventMouseMotion:
		_has_pointer_event = true
		_pointer_canvas_pos = (event as InputEventMouseMotion).position


func _gui_input(event: InputEvent) -> void:
	if clickable and event is InputEventMouseButton:
		var mb := event as InputEventMouseButton
		if mb.button_index == MOUSE_BUTTON_LEFT and mb.pressed:
			card_clicked.emit()


func _sync_layout() -> void:
	if visual_body == null or _shadow_panel == null:
		return
	var sz := size
	if sz.x < 2.0 or sz.y < 2.0:
		return
	_shadow_panel.size = sz
	_shadow_panel.position = Vector2(0.0, 4.0)
	visual_body.size = sz
	visual_body.pivot_offset = sz * 0.5
	_body_base_pos = Vector2.ZERO
	if _sheen_rect != null:
		_sheen_rect.position = Vector2.ZERO
		_sheen_rect.size = sz
	update_parallax_base_positions()


func _process(delta: float) -> void:
	if visual_body == null or not is_visible_in_tree():
		if _cur_tilt != Vector2.ZERO or _cur_lift != 0.0:
			_snap_rest()
		return

	var sz := size
	if sz.x < 4.0 or sz.y < 4.0:
		return

	# Zero matrix work when pointer never entered (or left window) and card is cleanly at rest
	if not _has_pointer_event and not is_card_hovered and _cur_tilt == Vector2.ZERO and _cur_lift == 0.0:
		return

	# Check mouse strictly against THIS static immovable hitbox Rect2!
	var local_mouse: Vector2 = (get_global_transform_with_canvas().affine_inverse() * _pointer_canvas_pos) if _has_pointer_event else Vector2(-99999.0, -99999.0)
	var now_hovered := Rect2(Vector2.ZERO, sz).has_point(local_mouse)
	if now_hovered != is_card_hovered:
		is_card_hovered = now_hovered
		hover_change_count += 1

	var target_tilt := Vector2.ZERO
	var target_lift := 0.0
	if is_card_hovered:
		var rel := (local_mouse - sz * 0.5) / (sz * 0.5)
		target_tilt = Vector2(clampf(rel.x, -1.0, 1.0), clampf(rel.y, -1.0, 1.0))
		target_lift = 1.0

	# Early exit when completely settled at rest
	if not is_card_hovered and _cur_tilt == Vector2.ZERO and _cur_lift == 0.0:
		return

	var dt := minf(delta, 0.05)
	var k := 1.0 - exp(-damping_speed * dt)
	_cur_tilt = _cur_tilt.lerp(target_tilt, k)
	_cur_lift = lerpf(_cur_lift, target_lift, k)

	# Explicit rest deadzone: snap to exact 0.0 so zero subpixel drift remains
	if not is_card_hovered:
		if absf(_cur_tilt.x) < 0.01:
			_cur_tilt.x = 0.0
		if absf(_cur_tilt.y) < 0.01:
			_cur_tilt.y = 0.0
		if absf(_cur_lift) < 0.01:
			_cur_lift = 0.0
		if _cur_tilt == Vector2.ZERO and _cur_lift == 0.0:
			_snap_rest()
			return

	# Apply 2.5D plane projection to visual_body ONLY (static hitbox untouched!)
	visual_body.pivot_offset = sz * 0.5
	var max_rad := deg_to_rad(max_tilt_deg)
	# Subtle diagonal torque rotation + perspective axis foreshortening
	var rot_angle := (_cur_tilt.x * -_cur_tilt.y) * max_rad * 0.42 + _cur_tilt.x * max_rad * 0.14
	var sx := (1.0 + _cur_lift * hover_scale_boost) * (1.0 - absf(_cur_tilt.x) * 0.014)
	var sy := (1.0 + _cur_lift * hover_scale_boost) * (1.0 - absf(_cur_tilt.y) * 0.014)
	visual_body.rotation = rot_angle
	visual_body.scale = Vector2(sx, sy)
	visual_body.position = _body_base_pos + Vector2(_cur_tilt.x * body_shift_px, _cur_tilt.y * body_shift_px - _cur_lift * 2.0)

	# Layer 0: Contact shadow shifts opposite to elevated corner
	_shadow_panel.position = Vector2(
		-_cur_tilt.x * shadow_parallax_px,
		4.0 + _cur_lift * 5.0 - _cur_tilt.y * shadow_parallax_px
	)

	# Layer 1b: Physical matte sheen tracks tilt normal
	if _sheen_mat != null:
		_sheen_mat.set_shader_parameter("tilt_xy", _cur_tilt)
		_sheen_mat.set_shader_parameter("hover_amt", _cur_lift)

	# Layer 2: Foreground parallax items (seals, stamps, emblems)
	for item in _parallax_items:
		var n: Control = item.get("node") as Control
		if n != null and is_instance_valid(n):
			var base_p: Vector2 = item["base_pos"]
			var depth: float = float(item["depth"])
			n.position = base_p + _cur_tilt * depth


func _snap_rest() -> void:
	_cur_tilt = Vector2.ZERO
	_cur_lift = 0.0
	if visual_body != null:
		visual_body.rotation = 0.0
		visual_body.scale = Vector2.ONE
		visual_body.position = _body_base_pos
	if _shadow_panel != null:
		_shadow_panel.position = Vector2(0.0, 4.0)
	if _sheen_mat != null:
		_sheen_mat.set_shader_parameter("tilt_xy", Vector2.ZERO)
		_sheen_mat.set_shader_parameter("hover_amt", 0.0)
	for item in _parallax_items:
		var n: Control = item.get("node") as Control
		if n != null and is_instance_valid(n):
			n.position = item["base_pos"]
