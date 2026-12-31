extends Node
## Client-side Discord Rich Presence manager (runs ONLY while the game itself is running,
## NEVER in Pixel-War-Launcher). Uses native non-blocking C++20 DiscordRpcClient over
## local Discord IPC named pipe / Unix socket with zero frame hitches and zero log spam.

signal settings_changed(enabled: bool)

const RES_CONFIG_PATH := "res://data/discord_config.json"
const USER_CONFIG_PATH := "user://discord_config.json"
const DATE_THROTTLE_SEC: float = 12.0

var _rpc: Node = null
var _app_id: String = ""
var _large_image_key: String = "pixel_war_logo"
var _large_image_text: String = "Pixel-War"
var _enabled: bool = true

var _in_match: bool = false
var _menu_start_ts: int = 0
var _match_start_ts: int = 0

var _last_details: String = ""
var _last_state: String = ""
var _last_start_ts: int = 0
var _last_country_name: String = ""
var _last_mode_prefix: String = ""
var _last_date_str: String = ""
var _last_push_sec: float = -100.0
var _poll_accum: float = 0.0


func _ready() -> void:
	process_mode = Node.PROCESS_MODE_ALWAYS
	_menu_start_ts = int(Time.get_unix_time_from_system())
	_load_saved_setting()
	_load_config()
	_init_native_rpc()
	_connect_game_signals()
	set_context_menu()


func _exit_tree() -> void:
	shutdown_presence()


func _notification(what: int) -> void:
	if what == NOTIFICATION_WM_CLOSE_REQUEST or what == NOTIFICATION_PREDELETE:
		shutdown_presence()


func _load_saved_setting() -> void:
	var cfg := ConfigFile.new()
	if cfg.load(GameBridge.PROFILE_CFG_PATH) == OK:
		_enabled = bool(cfg.get_value("discord", "enabled", true))


func _load_config() -> void:
	_app_id = ""
	_large_image_key = "pixel_war_logo"
	_large_image_text = "Pixel-War"
	for path in [RES_CONFIG_PATH, USER_CONFIG_PATH]:
		if not FileAccess.file_exists(path):
			continue
		var txt := FileAccess.get_file_as_string(path)
		if txt.strip_edges() == "":
			continue
		var parsed = JSON.parse_string(txt)
		if parsed is Dictionary:
			var aid := str(parsed.get("discord_app_id", "")).strip_edges()
			if aid != "" or path == RES_CONFIG_PATH:
				_app_id = aid
			var ikey := str(parsed.get("large_image_key", "")).strip_edges()
			if ikey != "":
				_large_image_key = ikey
			var itxt := str(parsed.get("large_image_text", "")).strip_edges()
			if itxt != "":
				_large_image_text = itxt

	# Optional environment overrides (convenient for local dev & automated mock-pipe tests)
	var env_id := OS.get_environment("PIXEL_WAR_DISCORD_APP_ID").strip_edges()
	if env_id != "":
		_app_id = env_id


func _init_native_rpc() -> void:
	if not ClassDB.class_exists("DiscordRpcClient"):
		return
	_rpc = ClassDB.instantiate("DiscordRpcClient")
	if _rpc == null:
		return
	_rpc.name = "DiscordRpcClient"
	add_child(_rpc)
	var env_pipe := OS.get_environment("PIXEL_WAR_DISCORD_PIPE").strip_edges()
	if env_pipe != "":
		_rpc.call("set_pipe_override", env_pipe)
	_rpc.call("set_retry_interval_ms", 20000)
	_rpc.call("configure", _app_id)
	_rpc.call("set_enabled", _enabled)


func _connect_game_signals() -> void:
	if GameBridge == null:
		return
	if not GameBridge.state_updated.is_connected(_on_state_updated):
		GameBridge.state_updated.connect(_on_state_updated)
	if not GameBridge.country_context_changed.is_connected(_on_country_context_changed):
		GameBridge.country_context_changed.connect(_on_country_context_changed)
	if not GameBridge.mp_roster_changed.is_connected(_on_mp_roster_changed):
		GameBridge.mp_roster_changed.connect(_on_mp_roster_changed)
	if not GameBridge.event_received.is_connected(_on_event_received):
		GameBridge.event_received.connect(_on_event_received)
	if not GameBridge.session_reloaded_from_save.is_connected(_on_session_reloaded):
		GameBridge.session_reloaded_from_save.connect(_on_session_reloaded)


# =========================================================================
# PUBLIC SETTINGS & LIFECYCLE API
# =========================================================================
func set_presence_enabled(enabled: bool, persist: bool = false) -> void:
	if _enabled == enabled and not persist:
		return
	_enabled = enabled
	if _rpc != null:
		if not _enabled:
			_rpc.call("clear_activity")
		_rpc.call("set_enabled", _enabled)
		if _enabled:
			_push_current_activity(true)
	if persist and GameBridge != null and GameBridge.has_method("save_profile"):
		GameBridge.save_profile()
	settings_changed.emit(_enabled)


func is_presence_enabled() -> bool:
	return _enabled


func is_app_id_configured() -> bool:
	return _app_id != ""


func configure_runtime_override(app_id: String, pipe_path: String = "", retry_ms: int = 20000) -> void:
	_app_id = app_id.strip_edges()
	if _rpc != null:
		_rpc.call("set_retry_interval_ms", retry_ms)
		_rpc.call("set_pipe_override", pipe_path.strip_edges())
		_rpc.call("configure", _app_id)
		_rpc.call("set_enabled", _enabled)
		if _enabled and _app_id != "":
			_push_current_activity(true)


func shutdown_presence() -> void:
	if _rpc != null and is_instance_valid(_rpc):
		_rpc.call("shutdown")


func set_context_menu() -> void:
	_in_match = false
	_match_start_ts = 0
	if _menu_start_ts <= 0:
		_menu_start_ts = int(Time.get_unix_time_from_system())
	_last_country_name = ""
	_last_mode_prefix = ""
	_last_date_str = ""
	_push_activity("В главном меню", "", _menu_start_ts, true)


func set_context_match(reset_timer: bool = true) -> void:
	var entering := (not _in_match) or reset_timer or (_match_start_ts <= 0)
	_in_match = true
	if entering:
		_match_start_ts = int(Time.get_unix_time_from_system())
	refresh_match_presence(true)


func refresh_match_presence(force: bool = false) -> void:
	if not _in_match:
		return
	var country_name := _read_player_country_name()
	var mode_prefix := _build_mode_prefix()
	var date_str := _read_game_date()

	var details := ("Играет за %s" % country_name) if country_name != "" else "В партии Pixel-War"
	var state_txt := ("%s • %s" % [mode_prefix, date_str]) if date_str != "" else mode_prefix

	var major_change := (country_name != _last_country_name) or (mode_prefix != _last_mode_prefix)
	var date_changed := (date_str != _last_date_str)
	var now_s := Time.get_ticks_msec() * 0.001

	if force or major_change or (date_changed and (now_s - _last_push_sec >= DATE_THROTTLE_SEC)):
		_last_country_name = country_name
		_last_mode_prefix = mode_prefix
		_last_date_str = date_str
		# Keep _match_start_ts strictly unchanged across date/country/reform updates!
		_push_activity(details, state_txt, _match_start_ts, force or major_change)


func _push_current_activity(force: bool) -> void:
	if _in_match:
		refresh_match_presence(force)
	else:
		_push_activity("В главном меню", "", _menu_start_ts, force)


func _push_activity(details: String, state_txt: String, start_ts: int, force: bool) -> void:
	if not force and details == _last_details and state_txt == _last_state and start_ts == _last_start_ts:
		return
	_last_details = details
	_last_state = state_txt
	_last_start_ts = start_ts
	_last_push_sec = Time.get_ticks_msec() * 0.001
	if _rpc != null and _enabled and _app_id != "":
		_rpc.call("set_activity", details, state_txt, start_ts, _large_image_key, _large_image_text)


func get_status() -> Dictionary:
	var st: Dictionary = _rpc.call("get_status") if (_rpc != null and is_instance_valid(_rpc)) else {}
	st["details"] = _last_details
	st["state"] = _last_state
	st["start_timestamp"] = _last_start_ts
	st["in_match"] = _in_match
	st["enabled"] = _enabled
	st["app_id_configured"] = (_app_id != "")
	return st


# =========================================================================
# READ-ONLY SIM / SESSION HELPERS
# =========================================================================
func _read_player_country_name() -> String:
	if GameBridge == null or GameBridge.sim == null:
		return ""
	if not GameBridge.sim.call("is_initialized"):
		return ""
	var ci: Dictionary = GameBridge.sim.call("get_country_info", GameBridge.player_country_id)
	return str(ci.get("name", "")).strip_edges()


func _read_game_date() -> String:
	if GameBridge == null or GameBridge.sim == null:
		return ""
	if not GameBridge.sim.call("is_initialized"):
		return ""
	var ws: Dictionary = GameBridge.sim.call("get_world_summary")
	return str(ws.get("date", "")).strip_edges()


func _build_mode_prefix() -> String:
	if GameBridge != null and GameBridge.is_multiplayer:
		var pcount := maxi(1, GameBridge.mp_players.size())
		return "Мультиплеер (%s)" % _ru_players_plural(pcount)
	return "Одиночная игра"


static func _ru_players_plural(n: int) -> String:
	var m100 := absi(n) % 100
	var m10 := absi(n) % 10
	if m100 >= 11 and m100 <= 19:
		return "%d игроков" % n
	if m10 == 1:
		return "%d игрок" % n
	if m10 >= 2 and m10 <= 4:
		return "%d игрока" % n
	return "%d игроков" % n


func _process(delta: float) -> void:
	if not _in_match or not _enabled:
		return
	_poll_accum += minf(delta, 0.25)
	if _poll_accum >= 1.5:
		_poll_accum = 0.0
		refresh_match_presence(false)


func _on_state_updated() -> void:
	if _in_match and _enabled:
		refresh_match_presence(false)


func _on_country_context_changed(_new_cid: int) -> void:
	if _in_match:
		refresh_match_presence(true)


func _on_mp_roster_changed() -> void:
	if _in_match:
		refresh_match_presence(true)


func _on_session_reloaded(_save_name: String) -> void:
	if _in_match:
		refresh_match_presence(true)


func _on_event_received(ev: Dictionary) -> void:
	if not _in_match:
		return
	var cat := str(ev.get("category", ""))
	if cat == "unification":
		refresh_match_presence(true)
