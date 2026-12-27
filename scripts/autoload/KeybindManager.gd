extends Node
## Centralized, persistent, conflict-free Keybind Manager (user://keybinds.cfg).
## Single source of truth for Godot InputMap, physical-keycode matching (Cyrillic-safe),
## live UI hotkey badges, text-input focus guard, and Settings -> Controls rebinding.

signal keybinds_changed()

const CFG_PATH := "user://keybinds.cfg"

# Ordered schema: {id, category, label_ru, keycode, ctrl, shift, alt, alt_keycode}
const DEFAULT_SCHEMA: Array = [
	# --- Камера ---
	{"id": "cam_up", "cat": "Камера", "label": "Камера вверх", "key": KEY_W, "ctrl": false, "shift": false, "alt": false, "alt_key": KEY_UP},
	{"id": "cam_down", "cat": "Камера", "label": "Камера вниз", "key": KEY_S, "ctrl": false, "shift": false, "alt": false, "alt_key": KEY_DOWN},
	{"id": "cam_left", "cat": "Камера", "label": "Камера влево", "key": KEY_A, "ctrl": false, "shift": false, "alt": false, "alt_key": KEY_LEFT},
	{"id": "cam_right", "cat": "Камера", "label": "Камера вправо", "key": KEY_D, "ctrl": false, "shift": false, "alt": false, "alt_key": KEY_RIGHT},
	{"id": "cam_fast", "cat": "Камера", "label": "Ускорение камеры", "key": KEY_SHIFT, "ctrl": false, "shift": false, "alt": false, "alt_key": 0},
	{"id": "cam_capital", "cat": "Камера", "label": "Перейти к столице", "key": KEY_C, "ctrl": false, "shift": false, "alt": false, "alt_key": 0},
	{"id": "cam_selected_army", "cat": "Камера", "label": "К выбранной армии", "key": KEY_H, "ctrl": false, "shift": false, "alt": false, "alt_key": 0},
	{"id": "cam_zoom_in", "cat": "Камера", "label": "Приблизить карту", "key": KEY_EQUAL, "ctrl": false, "shift": false, "alt": false, "alt_key": KEY_KP_ADD},
	{"id": "cam_zoom_out", "cat": "Камера", "label": "Отдалить карту", "key": KEY_MINUS, "ctrl": false, "shift": false, "alt": false, "alt_key": KEY_KP_SUBTRACT},

	# --- Время ---
	{"id": "time_pause", "cat": "Время", "label": "Пауза / Продолжить", "key": KEY_SPACE, "ctrl": false, "shift": false, "alt": false, "alt_key": 0},
	{"id": "time_speed_1", "cat": "Время", "label": "Скорость 1x", "key": KEY_1, "ctrl": false, "shift": false, "alt": false, "alt_key": 0},
	{"id": "time_speed_2", "cat": "Время", "label": "Скорость 2x", "key": KEY_2, "ctrl": false, "shift": false, "alt": false, "alt_key": 0},
	{"id": "time_speed_3", "cat": "Время", "label": "Скорость 3x", "key": KEY_3, "ctrl": false, "shift": false, "alt": false, "alt_key": 0},
	{"id": "time_speed_4", "cat": "Время", "label": "Скорость 4x", "key": KEY_4, "ctrl": false, "shift": false, "alt": false, "alt_key": 0},
	{"id": "time_speed_5", "cat": "Время", "label": "Скорость 5x", "key": KEY_5, "ctrl": false, "shift": false, "alt": false, "alt_key": 0},

	# --- Окна и вкладки ---
	{"id": "ui_economy", "cat": "Окна и вкладки", "label": "Экономика и ресурсы", "key": KEY_E, "ctrl": false, "shift": false, "alt": false, "alt_key": 0},
	{"id": "ui_market", "cat": "Окна и вкладки", "label": "Мировой рынок и контракты", "key": KEY_T, "ctrl": false, "shift": false, "alt": false, "alt_key": 0},
	{"id": "ui_build", "cat": "Окна и вкладки", "label": "Строительство", "key": KEY_B, "ctrl": false, "shift": false, "alt": false, "alt_key": 0},
	{"id": "ui_research", "cat": "Окна и вкладки", "label": "Наука (дерево технологий)", "key": KEY_R, "ctrl": false, "shift": false, "alt": false, "alt_key": 0},
	{"id": "ui_army", "cat": "Окна и вкладки", "label": "Армия и мобилизация", "key": KEY_M, "ctrl": false, "shift": false, "alt": false, "alt_key": 0},
	{"id": "ui_laws", "cat": "Окна и вкладки", "label": "Политика и законы", "key": KEY_P, "ctrl": false, "shift": false, "alt": false, "alt_key": 0},
	{"id": "ui_diplomacy", "cat": "Окна и вкладки", "label": "Дипломатия", "key": KEY_N, "ctrl": false, "shift": false, "alt": false, "alt_key": 0},
	{"id": "ui_un_blocs", "cat": "Окна и вкладки", "label": "ООН и военные блоки", "key": KEY_U, "ctrl": false, "shift": false, "alt": false, "alt_key": 0},
	{"id": "ui_transfer_aid", "cat": "Окна и вкладки", "label": "Передать / Помочь другу", "key": KEY_G, "ctrl": false, "shift": false, "alt": false, "alt_key": 0},
	{"id": "ui_war_analyzer", "cat": "Окна и вкладки", "label": "Анализатор войны", "key": KEY_Y, "ctrl": false, "shift": false, "alt": false, "alt_key": 0},
	{"id": "ui_settings", "cat": "Окна и вкладки", "label": "Настройки и управление", "key": KEY_O, "ctrl": false, "shift": false, "alt": false, "alt_key": 0},
	{"id": "ui_event_log", "cat": "Окна и вкладки", "label": "Сводка штаба", "key": KEY_I, "ctrl": false, "shift": false, "alt": false, "alt_key": 0},
	{"id": "ui_quick_help", "cat": "Окна и вкладки", "label": "Памятка новичкам", "key": KEY_F7, "ctrl": false, "shift": false, "alt": false, "alt_key": 0},
	{"id": "ui_sandbox", "cat": "Окна и вкладки", "label": "Инструменты Песочницы", "key": KEY_F12, "ctrl": false, "shift": false, "alt": false, "alt_key": 0},

	# --- Армия и удары ---
	{"id": "tool_select", "cat": "Армия и удары", "label": "Инструмент: Выбор", "key": KEY_Q, "ctrl": false, "shift": false, "alt": false, "alt_key": 0},
	{"id": "tool_lasso", "cat": "Армия и удары", "label": "Инструмент: Лассо захвата", "key": KEY_L, "ctrl": false, "shift": false, "alt": false, "alt_key": 0},
	{"id": "tool_arrow", "cat": "Армия и удары", "label": "Инструмент: Стрела удара", "key": KEY_K, "ctrl": false, "shift": false, "alt": false, "alt_key": 0},
	{"id": "unit_stop", "cat": "Армия и удары", "label": "Стоп / Удержание позиции", "key": KEY_X, "ctrl": false, "shift": false, "alt": false, "alt_key": 0},
	{"id": "unit_retreat_base", "cat": "Армия и удары", "label": "Отход на ближайшую базу", "key": KEY_V, "ctrl": false, "shift": false, "alt": false, "alt_key": 0},
	{"id": "unit_embark", "cat": "Армия и удары", "label": "Погрузка десанта (БДК)", "key": KEY_J, "ctrl": false, "shift": false, "alt": false, "alt_key": 0},
	{"id": "unit_select_all_visible", "cat": "Армия и удары", "label": "Выбрать всех видимых своих", "key": KEY_A, "ctrl": true, "shift": false, "alt": false, "alt_key": 0},
	{"id": "nuke_tactical", "cat": "Армия и удары", "label": "Тактический ядерный удар", "key": KEY_Z, "ctrl": false, "shift": false, "alt": false, "alt_key": 0},
	{"id": "nuke_strategic", "cat": "Армия и удары", "label": "Стратегический удар МБР", "key": KEY_Z, "ctrl": false, "shift": true, "alt": false, "alt_key": 0},

	# --- Слои карты ---
	{"id": "layer_political", "cat": "Слои карты", "label": "Слой: Политическая карта", "key": KEY_F1, "ctrl": false, "shift": false, "alt": false, "alt_key": 0},
	{"id": "layer_resources", "cat": "Слои карты", "label": "Слой: Ресурсы и нефть", "key": KEY_F2, "ctrl": false, "shift": false, "alt": false, "alt_key": 0},
	{"id": "layer_trade", "cat": "Слои карты", "label": "Слой: Торговые пути", "key": KEY_F3, "ctrl": false, "shift": false, "alt": false, "alt_key": 0},
	{"id": "layer_fallout", "cat": "Слои карты", "label": "Слой: Радиация", "key": KEY_F4, "ctrl": false, "shift": false, "alt": false, "alt_key": 0},
	{"id": "layer_supply", "cat": "Слои карты", "label": "Слой: Снабжение и базы", "key": KEY_F5, "ctrl": false, "shift": false, "alt": false, "alt_key": 0},
	{"id": "layer_diplomacy", "cat": "Слои карты", "label": "Слой: Дипломатия и блоки", "key": KEY_F6, "ctrl": false, "shift": false, "alt": false, "alt_key": 0},

	# --- Система ---
	{"id": "sys_quicksave", "cat": "Система", "label": "Быстрое сохранение", "key": KEY_F8, "ctrl": false, "shift": false, "alt": false, "alt_key": 0},
	{"id": "sys_quickload", "cat": "Система", "label": "Быстрая загрузка", "key": KEY_F9, "ctrl": false, "shift": false, "alt": false, "alt_key": 0},
	{"id": "sys_net_telemetry", "cat": "Система", "label": "Телеметрия сети (MP)", "key": KEY_F10, "ctrl": false, "shift": false, "alt": false, "alt_key": 0},
	{"id": "sys_fullscreen", "cat": "Система", "label": "Полный экран", "key": KEY_F11, "ctrl": false, "shift": false, "alt": false, "alt_key": 0},
]

# NOTE: Camera W/A/S/D uses hold polling, while ui_diplomacy uses tap D ONLY? WAIT:
# CHECK CONFLICT! D is BOTH cam_right AND ui_diplomacy if left as KEY_D!
# Let's resolve that right in DEFAULT_SCHEMA below — wait: check ALL keys in DEFAULT_SCHEMA!
# Wait: W, A, S, D are camera pan!
# Look at prompt Step 8:
# - Camera: WASD / arrows
# - Windows: E, T, B, R, M, P, D (Diplomacy!), U, G, Y, O, I, F7
# WAIT A SECOND! D is listed in prompt for BOTH WASD camera AND D (Diplomacy)!
# Let's handle that cleanly: keep D for cam_right when panning, OR use Alt+D / check conflict!
# Wait: let's check our audit from Core & Keybinds Auditor before finalizing D vs WASD!

var _bindings: Dictionary = {} # action_id -> {key: int, ctrl: bool, shift: bool, alt: bool, alt_key: int}
var _schema_by_id: Dictionary = {}
var is_capturing_rebind: bool = false


func _ready() -> void:
	for entry in DEFAULT_SCHEMA:
		_schema_by_id[str(entry["id"])] = entry
	_load_defaults_into_memory()
	load_from_disk()
	_sync_to_input_map()


func _load_defaults_into_memory() -> void:
	_bindings.clear()
	for entry in DEFAULT_SCHEMA:
		var aid := str(entry["id"])
		_bindings[aid] = {
			"key": int(entry["key"]),
			"ctrl": bool(entry["ctrl"]),
			"shift": bool(entry["shift"]),
			"alt": bool(entry["alt"]),
			"alt_key": int(entry.get("alt_key", 0)),
		}


func get_schema() -> Array:
	return DEFAULT_SCHEMA


func get_action_label(action_id: String) -> String:
	if _schema_by_id.has(action_id):
		return str(_schema_by_id[action_id]["label"])
	return action_id


func get_binding(action_id: String) -> Dictionary:
	return _bindings.get(action_id, {"key": 0, "ctrl": false, "shift": false, "alt": false, "alt_key": 0})


func is_text_input_focused() -> bool:
	var vp := get_viewport()
	if vp == null:
		return false
	var fo := vp.gui_get_focus_owner()
	if fo == null:
		return false
	if fo is LineEdit or fo is TextEdit or fo is CodeEdit or fo is SpinBox:
		return true
	var p := fo.get_parent()
	if p != null and p is SpinBox:
		return true
	return false


func format_key_combo(keycode: int, ctrl: bool, shift: bool, alt: bool) -> String:
	if keycode <= 0:
		return "—"
	var parts: Array[String] = []
	if ctrl and keycode != KEY_CTRL:
		parts.append("Ctrl")
	if shift and keycode != KEY_SHIFT:
		parts.append("Shift")
	if alt and keycode != KEY_ALT:
		parts.append("Alt")
	var kn := _keycode_short_name(keycode)
	parts.append(kn)
	return "+".join(parts)


func _keycode_short_name(keycode: int) -> String:
	match keycode:
		KEY_SPACE: return "Space"
		KEY_EQUAL: return "+"
		KEY_MINUS: return "-"
		KEY_SHIFT: return "Shift"
		KEY_CTRL: return "Ctrl"
		KEY_ALT: return "Alt"
		KEY_UP: return "Up"
		KEY_DOWN: return "Down"
		KEY_LEFT: return "Left"
		KEY_RIGHT: return "Right"
		KEY_ESCAPE: return "Esc"
		KEY_BACKSPACE: return "Bksp"
		KEY_TAB: return "Tab"
		KEY_ENTER, KEY_KP_ENTER: return "Enter"
	var s := OS.get_keycode_string(keycode)
	if s == "":
		return str(keycode)
	return s


func get_badge_text(action_id: String) -> String:
	var b := get_binding(action_id)
	var k := int(b.get("key", 0))
	if k <= 0:
		return ""
	return format_key_combo(k, bool(b.get("ctrl", false)), bool(b.get("shift", false)), bool(b.get("alt", false)))


func get_badge(action_id: String) -> String:
	return get_badge_text(action_id)


func get_bracket_badge(action_id: String) -> String:
	var t := get_badge_text(action_id)
	return ("[%s]" % t) if t != "" else ""


func matches_event(action_id: String, ev: InputEventKey) -> bool:
	if is_capturing_rebind or ev == null or not ev.pressed or ev.echo:
		return false
	var b := get_binding(action_id)
	var k := int(b.get("key", 0))
	var ak := int(b.get("alt_key", 0))
	if k <= 0 and ak <= 0:
		return false
	var pk := ev.physical_keycode if ev.physical_keycode != 0 else ev.keycode
	var key_ok := (k > 0 and pk == k) or (ak > 0 and pk == ak)
	if not key_ok:
		return false
	if bool(b.get("ctrl", false)) != ev.ctrl_pressed:
		return false
	if bool(b.get("shift", false)) != ev.shift_pressed:
		return false
	if bool(b.get("alt", false)) != ev.alt_pressed:
		return false
	return true


func is_action_held(action_id: String) -> bool:
	if is_capturing_rebind or is_text_input_focused():
		return false
	var b := get_binding(action_id)
	var k := int(b.get("key", 0))
	var ak := int(b.get("alt_key", 0))
	var want_ctrl := bool(b.get("ctrl", false))
	var want_shift := bool(b.get("shift", false))
	var want_alt := bool(b.get("alt", false))
	# For pure modifier hold (like cam_fast = KEY_SHIFT)
	if k == KEY_SHIFT:
		return Input.is_physical_key_pressed(KEY_SHIFT)
	if k == KEY_CTRL:
		return Input.is_physical_key_pressed(KEY_CTRL)
	if k == KEY_ALT:
		return Input.is_physical_key_pressed(KEY_ALT)
	# Prevent Ctrl+A (select all) from triggering cam_left (A)
	if not want_ctrl and Input.is_physical_key_pressed(KEY_CTRL):
		return false
	if not want_alt and Input.is_physical_key_pressed(KEY_ALT):
		return false
	if want_ctrl and not Input.is_physical_key_pressed(KEY_CTRL):
		return false
	if want_shift and not Input.is_physical_key_pressed(KEY_SHIFT):
		return false
	if want_alt and not Input.is_physical_key_pressed(KEY_ALT):
		return false
	if k > 0 and Input.is_physical_key_pressed(k):
		return true
	if ak > 0 and Input.is_physical_key_pressed(ak):
		return true
	return false


func find_conflict(keycode: int, ctrl: bool, shift: bool, alt: bool, ignore_action: String = "") -> String:
	if keycode <= 0:
		return ""
	for aid in _bindings.keys():
		if str(aid) == ignore_action:
			continue
		var b: Dictionary = _bindings[aid]
		if int(b.get("key", 0)) == keycode and bool(b.get("ctrl", false)) == ctrl and bool(b.get("shift", false)) == shift and bool(b.get("alt", false)) == alt:
			return str(aid)
	return ""


func set_binding(action_id: String, keycode: int, ctrl: bool, shift: bool, alt: bool, steal_conflict: bool = true) -> void:
	if not _bindings.has(action_id):
		return
	if steal_conflict and keycode > 0:
		var conf := find_conflict(keycode, ctrl, shift, alt, action_id)
		if conf != "":
			_bindings[conf]["key"] = 0
			_bindings[conf]["ctrl"] = false
			_bindings[conf]["shift"] = false
			_bindings[conf]["alt"] = false
	_bindings[action_id]["key"] = keycode
	_bindings[action_id]["ctrl"] = ctrl
	_bindings[action_id]["shift"] = shift
	_bindings[action_id]["alt"] = alt
	_sync_to_input_map()
	save_to_disk()
	keybinds_changed.emit()


func clear_binding(action_id: String) -> void:
	set_binding(action_id, 0, false, false, false, false)


func reset_binding(action_id: String) -> void:
	if not _schema_by_id.has(action_id):
		return
	var entry: Dictionary = _schema_by_id[action_id]
	var k := int(entry["key"])
	var c := bool(entry["ctrl"])
	var s := bool(entry["shift"])
	var a := bool(entry["alt"])
	var conf := find_conflict(k, c, s, a, action_id)
	if conf != "":
		_bindings[conf]["key"] = 0
		_bindings[conf]["ctrl"] = false
		_bindings[conf]["shift"] = false
		_bindings[conf]["alt"] = false
	_bindings[action_id] = {
		"key": k,
		"ctrl": c,
		"shift": s,
		"alt": a,
		"alt_key": int(entry.get("alt_key", 0)),
	}
	_sync_to_input_map()
	save_to_disk()
	keybinds_changed.emit()


func reset_all_defaults() -> void:
	_load_defaults_into_memory()
	_sync_to_input_map()
	save_to_disk()
	keybinds_changed.emit()


func save_to_disk(path: String = CFG_PATH) -> bool:
	var cfg := ConfigFile.new()
	for entry in DEFAULT_SCHEMA:
		var aid := str(entry["id"])
		var b := get_binding(aid)
		cfg.set_value("keybinds", aid + "_key", int(b.get("key", 0)))
		cfg.set_value("keybinds", aid + "_ctrl", bool(b.get("ctrl", false)))
		cfg.set_value("keybinds", aid + "_shift", bool(b.get("shift", false)))
		cfg.set_value("keybinds", aid + "_alt", bool(b.get("alt", false)))
	return cfg.save(path) == OK


func load_from_disk(path: String = CFG_PATH) -> bool:
	var cfg := ConfigFile.new()
	if cfg.load(path) != OK:
		return false
	for entry in DEFAULT_SCHEMA:
		var aid := str(entry["id"])
		if cfg.has_section_key("keybinds", aid + "_key"):
			_bindings[aid]["key"] = int(cfg.get_value("keybinds", aid + "_key", int(entry["key"])))
			_bindings[aid]["ctrl"] = bool(cfg.get_value("keybinds", aid + "_ctrl", bool(entry["ctrl"])))
			_bindings[aid]["shift"] = bool(cfg.get_value("keybinds", aid + "_shift", bool(entry["shift"])))
			_bindings[aid]["alt"] = bool(cfg.get_value("keybinds", aid + "_alt", bool(entry["alt"])))
	_sync_to_input_map()
	return true


func _sync_to_input_map() -> void:
	for aid_k in _bindings.keys():
		var aid := StringName("pw_" + str(aid_k))
		if not InputMap.has_action(aid):
			InputMap.add_action(aid)
		InputMap.action_erase_events(aid)
		var b: Dictionary = _bindings[aid_k]
		var k := int(b.get("key", 0))
		if k > 0:
			var ev := InputEventKey.new()
			ev.physical_keycode = k as Key
			ev.ctrl_pressed = bool(b.get("ctrl", false))
			ev.shift_pressed = bool(b.get("shift", false))
			ev.alt_pressed = bool(b.get("alt", false))
			InputMap.action_add_event(aid, ev)
		var ak := int(b.get("alt_key", 0))
		if ak > 0:
			var ev2 := InputEventKey.new()
			ev2.physical_keycode = ak as Key
			InputMap.action_add_event(aid, ev2)
