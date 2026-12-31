extends Node
## Central autoload bridge connecting Godot UI/Map scenes to the native C++20 GDExtension core,
## ENet multiplayer transport, Radmin VPN + UPnP discovery, player profiles, and Co-op country sharing.

signal state_updated()
signal map_dirty(dirty_rect: Rect2i)
signal graphics_settings_changed()
signal notification_received(category: String, message: String)
signal event_received(ev: Dictionary)
signal nuke_launched(from_pos: Vector2, to_pos: Vector2, attacker_id: int, target_id: int)
signal lobby_discovered(servers: Array)
signal network_status_changed(status: String)

# Lobby & Handshake signals
signal lobby_peer_connected(peer_id: int)
signal lobby_peer_disconnected(peer_id: int)
signal lobby_state_received(state: Dictionary)
signal lobby_client_update_received(peer_id: int, update: Dictionary)
signal lobby_match_started(cfg: Dictionary)
signal handshake_accepted(assigned_peer_id: int, room_name: String, in_match: bool)
signal handshake_rejected(reason: String)

# Co-op Same-Country & Speed Sync signals
signal mp_roster_changed()
signal country_context_changed(new_cid: int)
signal coop_request_received(req: Dictionary)
signal coop_response_received(resp: Dictionary)
signal coop_access_revoked(country_id: int, reason: String)
signal mp_speed_changed(new_speed: int, changed_by: String)

# Peace Treaty & Territory Deal signals
signal peace_conference_ready(conf: Dictionary)
signal incoming_territory_deal(deal: Dictionary, from_peer_id: int)
signal territory_deal_resolved(ok: bool, message: String)
signal geo_action_feedback(ok: bool, message: String)
signal un_action_feedback(ok: bool, message: String)
signal transfer_action_feedback(ok: bool, message: String, offer_id: int, pending_confirm: bool)
signal train_unit_feedback(ok: bool, message: String, spawn_x: float, spawn_y: float, is_queued: bool)
signal diplo_action_feedback(ok: bool, message: String, diplo_type: String, target_id: int)

# Deterministic MP Handshake, Ready Barrier, Resync & Telemetry signals
signal mp_state_changed(new_state: int, status_ru: String)
signal mp_sync_progress(progress_pct: float, label_ru: String)
signal mp_match_ready_to_enter(manifest: Dictionary)
signal mp_sync_failed(reason: String)
signal mp_desync_detected(subsystem: String, host_hash: int, local_hash: int)
signal mp_cmd_acked(cmd_seq: int, rtt_ms: int)
signal mp_lobby_save_changed(save_meta: Dictionary)
signal session_reloaded_from_save(save_name: String)

enum NetState {
	OFFLINE,
	LOBBY,
	HANDSHAKE,
	LOADING_SNAPSHOT,
	READY_BARRIER,
	IN_GAME,
	RECONNECTING,
}

const GAME_VERSION := "1.0"
const PROFILE_CFG_PATH := "user://player_profile.cfg"
const MAP_REGIONS_PNG := "res://data/world_map/regions.png"
const MAP_TERRAIN_PNG := "res://data/world_map/terrain.png"
const READY_BARRIER_TIMEOUT_MS := 60000
const SYNC_BEACON_TICK_INTERVAL := 60
const CLIENT_SYNC_STALL_TIMEOUT_MS := 18000
const RESYNC_COALESCE_WINDOW_MS := 200

var sim: Node = null
var net: Node = null
var radmin: Node = null
var native_loaded: bool = false

# Player Profile (persistent)
var player_nickname: String = "Командир"
var player_token: String = ""
var cam_pan_sensitivity: float = 1.0
var cam_zoom_speed: float = 1.0
var map_relief_quality: int = 2 # 0=Off, 1=Normal (normal+AO), 2=High (+raymarch shadows)
var sea_animation_quality: int = 2 # 0=Off, 1=Normal (waves+foam), 2=High (waves+glints+wildlife+wakes)
var map_flag_fill_global: bool = false # Global map overlay: show country flags on all countries
var weather_visual_quality: int = 2 # 0=Off, 1=Normal (clouds+seasons), 2=High (+rain/snow/wind) — client visual only!
var day_night_visual_enabled: bool = true # Client-only visual terminator (auto anti-strobe on 4x-5x)
var _cached_display_version: String = ""
var autosave_interval_months: int = 1 # 0=off, 1=monthly, 3=quarterly
var sp_autosave_slot: int = 0
var mp_autosave_slot: int = 0
var _last_autosave_ym: int = -1
var _pending_autosave_slot: String = ""
var _pending_autosave_type: String = ""
var _autosave_prewarmed: bool = false
var dynamic_world_mode: bool = true
var sandbox_config: Dictionary = default_sandbox_config()
var mp_from_save: bool = false
var mp_save_name: String = ""
var mp_is_custom_map: bool = false
var mp_lobby_save_meta: Dictionary = {}
var loaded_save_path: String = ""
var saves_dir_override: String = "" # Isolated folder for automated tests (NEVER touches real user://saves!)
var _mp_lobby_save_rev: int = 0
var _mp_last_broadcast_save_rev: int = -1

# Match & Multiplayer Session State
var net_state: int = NetState.OFFLINE
var player_country_id: int = 1
var is_multiplayer: bool = false
var is_host: bool = true
var mp_in_match: bool = false
var my_peer_id: int = 0
var mp_handshake_done: bool = false
var active_room_name: String = "Партия Pixel-War"
var room_password: String = "" # Host active password OR client pending password
var pending_connect_password: String = ""
var mp_random_seed: int = 0
var mp_match_id: int = 0
var mp_manifest: Dictionary = {}
var mp_slots_by_token: Dictionary = {} # token (String) -> {slot_id, peer_id, token, country_id, country_name, role, display_name, is_connected, last_cmd_seq}
var mp_peer_to_token: Dictionary = {}  # peer_id (int) -> token (String)
var mp_next_slot_id: int = 1
var mp_waiting_ready_peers: Dictionary = {} # peer_id (int) -> true (initial READY_BARRIER)
var mp_peer_snapshot_hashes: Dictionary = {} # peer_id (int) -> {"tick": int, "hash": int}
var mp_peer_pending_reliable_tail: Dictionary = {} # peer_id (int) -> Array[PackedByteArray]
var mp_barrier_start_ms: int = 0
var mp_barrier_target_speed: int = 1
var mp_world_ready_pending: bool = false
var mp_local_map_checksum: int = 0
var mp_debug_protocol_override: int = -1 # For automated protocol mismatch testing only

# Client command sequencing & telemetry
var _client_cmd_seq: int = 0
var _pending_cmd_times: Dictionary = {} # cmd_seq (int) -> sent_msec (int)
var mp_last_cmd_rtt_ms: int = 0
var mp_sync_status: String = "Синхронно"
var mp_last_desync_subsystem: String = ""
var mp_last_host_tick: int = 0
var mp_sync_beacon_matches: int = 0
var mp_resync_count: int = 0
var _resync_cooldown_until_ms: int = 0
var _auto_resync_window_start_ms: int = 0
var _auto_resync_in_window: int = 0
var mp_quiet_desync_mode: bool = false
var _pending_manifest_for_snapshot: Dictionary = {}
var _pending_snapshot_bytes: PackedByteArray = PackedByteArray()
var _pending_snapshot_tick: int = 0
var _pending_snapshot_gen: int = 0
var _pending_snapshot_transfer_ms: int = 0
var _last_sync_progress_emit: float = -1.0
var mp_sync_reason: String = ""
var mp_full_resync_count: int = 0 # Mid-match full resyncs received after initial join
var mp_total_snapshots_applied: int = 0
var mp_blocking_overlay_count: int = 0 # Mid-match blocking sync overlays shown after initial join
var mp_last_snapshot_diag: Dictionary = {}
var _client_joined_once: bool = false
var _client_sync_gen: int = 0
var _host_sync_generation: int = 0
var _host_peer_sync_gen: Dictionary = {} # peer_id (int) -> uint32 sync_gen
var _host_coalesce_deadline_ms: int = 0
var _host_coalesce_broadcast: bool = false
var _host_coalesce_peers: Dictionary = {} # peer_id (int) -> reason (String)
var _host_coalesce_reason: String = ""
var _host_resync_requests_received: int = 0
var _host_snapshots_dispatched: int = 0
var _host_midmatch_resync_dispatched: int = 0

var mp_players: Dictionary = {} # peer_id (int) -> {id, name, country_id, country_name, role, ready, ping_ms, token, slot_id}
var mp_country_owners: Dictionary = {} # country_id (int) -> leader_peer_id (int)
var coop_cursors: Dictionary = {} # peer_id (int) -> {nickname, country_id, x, y, box_active, bx0, by0, bx1, by1, tool_mode, updated_ms}

var game_mode: String = "modern_world" # "modern_world" or "custom_map"
var difficulty: int = 1 # 0=Easy, 1=Normal, 2=Hard, 3=VeryHard, 4=Nightmare
var game_speed: int = 1 # 0=Paused, 1..5
var sim_tick_accumulator: float = 0.0
var sim_tick_rate: float = 12.0
var _hud_timer: float = 0.0
var _ping_sync_timer: float = 0.0
var _net_send_timer: float = 0.0
var _net_rel_timer: float = 0.0
var _net_cells_timer: float = 0.0
var _net_fiscal_timer: float = 0.0
var _net_beacon_last_tick: int = 0
var _net_beacon_wall_timer: float = 0.0
var _net_peer_ch2_timers: Dictionary = {} # peer_id -> float accumulator
var _net_peer_ch2_urgent: Dictionary = {} # peer_id -> true (immediate next-frame priority slice after move cmd)
var _net_meta_timer: float = 0.0
var _host_peer_ch1_outbox: Dictionary = {} # peer_id (int) -> Array of {type, data} (strictly isolated per-peer FIFO so syncing Peer B NEVER starves Peer A or leaks stale SyncBeacons!)
var _host_peer_hash_mismatch_retries: Dictionary = {} # peer_id (int) -> int
var _host_peer_tail_resync_retries: Dictionary = {} # peer_id (int) -> int
var _client_sync_entered_game_ms: int = 0
var _client_sync_last_prog_ms: int = 0
var _client_sync_last_prog_val: float = -1.0
var _client_sync_stall_retries: int = 0
var _client_desync_streak: int = 0
var _delta_push_pending: bool = false


func _ready() -> void:
	_load_profile()
	_init_native_modules()
	mp_random_seed = generate_fresh_world_seed()


static func default_sandbox_config() -> Dictionary:
	return {
		"enabled": false,
		"mp_permission": 0, # 0 = HOST_ONLY, 1 = ALL_PLAYERS
		"forbid_tools_in_combat": false,
		"infinite_treasury": false,
		"start_economy_mult": 1.0,
		"infinite_resources": false,
		"disable_famine": false,
		"disable_inflation_defaults": false,
		"instant_build": false,
		"instant_train": false,
		"unlimited_supply_cap": false,
		"infinite_manpower": false,
		"free_army_upkeep": false,
		"research_speed_mult": 1.0,
		"unlock_all_techs": false,
		"infinite_nukes": false,
		"bypass_nuke_reqs": false,
		"disable_abm_intercept": false,
		"fallout_mode": 0, # 0 = Normal, 1 = Fast 5x, 2 = Off
		"passive_ai": false,
		"disable_infamy_sanctions": false,
		"disable_diplo_cooldowns": false,
		"allow_country_switch": false,
	}


static func sandbox_preset(preset_name: String) -> Dictionary:
	var cfg := default_sandbox_config()
	match preset_name:
		"balance_test":
			cfg["enabled"] = true
			cfg["start_economy_mult"] = 5.0
			cfg["disable_famine"] = true
			cfg["instant_build"] = true
			cfg["instant_train"] = true
			cfg["unlimited_supply_cap"] = true
			cfg["research_speed_mult"] = 10.0
			cfg["disable_diplo_cooldowns"] = true
			cfg["allow_country_switch"] = true
		"total_chaos":
			cfg["enabled"] = true
			cfg["mp_permission"] = 1
			cfg["infinite_treasury"] = true
			cfg["start_economy_mult"] = 25.0
			cfg["infinite_resources"] = true
			cfg["disable_famine"] = true
			cfg["disable_inflation_defaults"] = true
			cfg["instant_build"] = true
			cfg["instant_train"] = true
			cfg["unlimited_supply_cap"] = true
			cfg["infinite_manpower"] = true
			cfg["free_army_upkeep"] = true
			cfg["research_speed_mult"] = 20.0
			cfg["unlock_all_techs"] = true
			cfg["infinite_nukes"] = true
			cfg["bypass_nuke_reqs"] = true
			cfg["disable_abm_intercept"] = true
			cfg["fallout_mode"] = 1
			cfg["disable_infamy_sanctions"] = true
			cfg["disable_diplo_cooldowns"] = true
			cfg["allow_country_switch"] = true
		"builder":
			cfg["enabled"] = true
			cfg["infinite_treasury"] = true
			cfg["start_economy_mult"] = 10.0
			cfg["infinite_resources"] = true
			cfg["disable_famine"] = true
			cfg["disable_inflation_defaults"] = true
			cfg["instant_build"] = true
			cfg["free_army_upkeep"] = true
			cfg["research_speed_mult"] = 5.0
			cfg["passive_ai"] = true
			cfg["disable_infamy_sanctions"] = true
		"reset":
			cfg["enabled"] = true
	return cfg


func is_sandbox_enabled() -> bool:
	if sim != null and sim.call("is_initialized") and sim.has_method("get_sandbox_settings"):
		var s: Dictionary = sim.call("get_sandbox_settings")
		return bool(s.get("enabled", false))
	return bool(sandbox_config.get("enabled", false))


func get_live_sandbox_settings() -> Dictionary:
	if sim != null and sim.call("is_initialized") and sim.has_method("get_sandbox_settings"):
		return sim.call("get_sandbox_settings")
	return sandbox_config.duplicate(true)


func can_local_player_use_sandbox() -> bool:
	var s := get_live_sandbox_settings()
	if not bool(s.get("enabled", false)):
		return false
	if not is_multiplayer or is_host:
		return true
	return int(s.get("mp_permission", 0)) == 1


func _load_profile() -> void:
	var default_nick := OS.get_environment("USERNAME").strip_edges()
	if default_nick == "":
		default_nick = OS.get_environment("USER").strip_edges()
	if default_nick == "":
		default_nick = "Командир"
	player_nickname = default_nick.substr(0, 20)

	var cfg := ConfigFile.new()
	if cfg.load(PROFILE_CFG_PATH) == OK:
		var saved_nick := str(cfg.get_value("profile", "nickname", player_nickname)).strip_edges()
		if saved_nick != "":
			player_nickname = saved_nick.substr(0, 20)
		player_token = str(cfg.get_value("profile", "player_token", "")).strip_edges()
		cam_pan_sensitivity = clampf(float(cfg.get_value("controls", "cam_pan", 1.0)), 0.5, 2.0)
		cam_zoom_speed = clampf(float(cfg.get_value("controls", "cam_zoom", 1.0)), 0.6, 1.8)
		map_relief_quality = clampi(int(cfg.get_value("graphics", "relief_quality", 2)), 0, 2)
		sea_animation_quality = clampi(int(cfg.get_value("graphics", "sea_quality", 2)), 0, 2)
		map_flag_fill_global = bool(cfg.get_value("graphics", "map_flag_fill_global", false))
		weather_visual_quality = clampi(int(cfg.get_value("graphics", "weather_quality", 2)), 0, 2)
		day_night_visual_enabled = bool(cfg.get_value("graphics", "day_night_visual", true))
		autosave_interval_months = int(cfg.get_value("saves", "autosave_interval_months", 1))
		if autosave_interval_months not in [0, 1, 3]:
			autosave_interval_months = 1
		dynamic_world_mode = bool(cfg.get_value("world", "dynamic_world_mode", true))
		var saved_vol := float(cfg.get_value("audio", "volume_pct", 65.0))
		var saved_sfx_muted := bool(cfg.get_value("audio", "sfx_muted", false))
		if AudioSynth != null:
			if AudioSynth.has_method("set_volume_percent"):
				AudioSynth.set_volume_percent(saved_vol)
			if AudioSynth.has_method("set_muted"):
				AudioSynth.set_muted(saved_sfx_muted)
		var saved_music_vol := float(cfg.get_value("music", "volume_pct", 55.0))
		var saved_music_on := bool(cfg.get_value("music", "enabled", true))
		if MusicController != null:
			if MusicController.has_method("set_volume_percent"):
				MusicController.set_volume_percent(saved_music_vol, false)
			if MusicController.has_method("set_music_enabled"):
				MusicController.set_music_enabled(saved_music_on, false)
		var saved_discord_on := bool(cfg.get_value("discord", "enabled", true))
		if DiscordPresence != null and DiscordPresence.has_method("set_presence_enabled"):
			DiscordPresence.set_presence_enabled(saved_discord_on, false)
	if player_token == "":
		var rng := RandomNumberGenerator.new()
		rng.randomize()
		player_token = "pw_%08x%08x" % [rng.randi(), rng.randi()]
		save_profile()


func save_profile() -> void:
	var cfg := ConfigFile.new()
	cfg.set_value("profile", "nickname", player_nickname)
	cfg.set_value("profile", "player_token", player_token)
	cfg.set_value("controls", "cam_pan", cam_pan_sensitivity)
	cfg.set_value("controls", "cam_zoom", cam_zoom_speed)
	cfg.set_value("graphics", "relief_quality", map_relief_quality)
	cfg.set_value("graphics", "sea_quality", sea_animation_quality)
	cfg.set_value("graphics", "map_flag_fill_global", map_flag_fill_global)
	cfg.set_value("graphics", "weather_quality", weather_visual_quality)
	cfg.set_value("graphics", "day_night_visual", day_night_visual_enabled)
	cfg.set_value("saves", "autosave_interval_months", autosave_interval_months)
	cfg.set_value("world", "dynamic_world_mode", dynamic_world_mode)
	if AudioSynth != null:
		if AudioSynth.has_method("get_volume_percent"):
			cfg.set_value("audio", "volume_pct", AudioSynth.get_volume_percent())
		if AudioSynth.has_method("is_muted"):
			cfg.set_value("audio", "sfx_muted", AudioSynth.is_muted())
	if MusicController != null:
		if MusicController.has_method("get_volume_percent"):
			cfg.set_value("music", "volume_pct", MusicController.get_volume_percent())
		if MusicController.has_method("is_music_enabled"):
			cfg.set_value("music", "enabled", MusicController.is_music_enabled())
	if DiscordPresence != null and DiscordPresence.has_method("is_presence_enabled"):
		cfg.set_value("discord", "enabled", DiscordPresence.is_presence_enabled())
	cfg.save(PROFILE_CFG_PATH)


func save_player_profile() -> void:
	save_profile()


func set_map_relief_quality(q: int) -> void:
	var clamped := clampi(q, 0, 2)
	if map_relief_quality == clamped:
		return
	map_relief_quality = clamped
	save_profile()
	graphics_settings_changed.emit()


func set_sea_animation_quality(q: int) -> void:
	var clamped := clampi(q, 0, 2)
	if sea_animation_quality == clamped:
		return
	sea_animation_quality = clamped
	if sim != null and sim.has_method("render_set_sea_quality"):
		sim.call("render_set_sea_quality", clamped)
	save_profile()
	graphics_settings_changed.emit()


func set_map_flag_fill_global(enabled: bool) -> void:
	if map_flag_fill_global == enabled:
		return
	map_flag_fill_global = enabled
	save_profile()
	graphics_settings_changed.emit()


func set_weather_visual_quality(q: int) -> void:
	var clamped := clampi(q, 0, 2)
	if weather_visual_quality == clamped:
		return
	weather_visual_quality = clamped
	save_profile()
	graphics_settings_changed.emit()


func set_day_night_visual_enabled(enabled: bool) -> void:
	if day_night_visual_enabled == enabled:
		return
	day_night_visual_enabled = enabled
	save_profile()
	graphics_settings_changed.emit()


func get_display_version() -> String:
	if _cached_display_version != "":
		return _cached_display_version
	for cfg_path in [
		"res://release_config.json",
		OS.get_executable_path().get_base_dir().path_join("release_manifest.json"),
	]:
		if FileAccess.file_exists(cfg_path):
			var f := FileAccess.open(cfg_path, FileAccess.READ)
			if f != null:
				var parsed = JSON.parse_string(f.get_as_text())
				f.close()
				if parsed is Dictionary:
					var v := str(parsed.get("version", "")).strip_edges()
					if v != "":
						_cached_display_version = v
						return _cached_display_version
	var ps_ver := str(ProjectSettings.get_setting("application/config/version", "")).strip_edges()
	if ps_ver != "":
		_cached_display_version = ps_ver
		return _cached_display_version
	_cached_display_version = GAME_VERSION
	return _cached_display_version


func get_local_protocol_version() -> int:
	if mp_debug_protocol_override >= 0:
		return mp_debug_protocol_override
	if sim != null and sim.has_method("get_protocol_version"):
		return int(sim.call("get_protocol_version"))
	return 17


func get_local_core_build_hash() -> String:
	if sim != null and sim.has_method("get_core_build_hash"):
		return str(sim.call("get_core_build_hash"))
	return "PW11-UNKNOWN"


func get_local_map_checksum() -> int:
	if sim != null and sim.call("is_initialized") and sim.has_method("get_map_checksum"):
		var cur: int = int(sim.call("get_map_checksum"))
		if cur != 0:
			mp_local_map_checksum = cur
			return cur
	if mp_local_map_checksum == 0 and sim != null and sim.has_method("compute_baked_map_checksum"):
		mp_local_map_checksum = int(sim.call("compute_baked_map_checksum", MAP_REGIONS_PNG, MAP_TERRAIN_PNG))
	return mp_local_map_checksum


func _set_net_state(st: int, label_ru: String = "") -> void:
	if net_state == st and label_ru == "":
		return
	net_state = st
	mp_state_changed.emit(st, label_ru)


func set_player_nickname(nick: String) -> void:
	var cleaned := nick.strip_edges().replace("|", " ").substr(0, 20)
	if cleaned == "":
		cleaned = "Командир"
	player_nickname = cleaned
	save_profile()
	if is_multiplayer and mp_players.has(my_peer_id):
		mp_players[my_peer_id]["name"] = player_nickname
		if is_host:
			if radmin != null and radmin.has_method("set_host_meta"):
				radmin.call("set_host_meta", player_nickname, room_password != "")
			host_broadcast_roster()
		mp_roster_changed.emit()


func _init_native_modules() -> void:
	if ClassDB.class_exists("PixelWarSim"):
		sim = ClassDB.instantiate("PixelWarSim")
		sim.name = "PixelWarSim"
		add_child(sim)
		native_loaded = true
	if ClassDB.class_exists("RadminNetworkManager"):
		radmin = ClassDB.instantiate("RadminNetworkManager")
		radmin.name = "RadminNetworkManager"
		add_child(radmin)
	if ClassDB.class_exists("PixelWarNet"):
		net = ClassDB.instantiate("PixelWarNet")
		net.name = "PixelWarNet"
		add_child(net)


func reset_multiplayer_session() -> void:
	is_multiplayer = false
	is_host = true
	mp_in_match = false
	my_peer_id = 0
	mp_handshake_done = false
	room_password = ""
	pending_connect_password = ""
	mp_match_id = 0
	mp_manifest.clear()
	mp_slots_by_token.clear()
	mp_peer_to_token.clear()
	mp_next_slot_id = 1
	mp_waiting_ready_peers.clear()
	mp_peer_snapshot_hashes.clear()
	mp_peer_pending_reliable_tail.clear()
	_host_peer_ch1_outbox.clear()
	_host_peer_hash_mismatch_retries.clear()
	_host_peer_tail_resync_retries.clear()
	mp_world_ready_pending = false
	_pending_manifest_for_snapshot.clear()
	_pending_snapshot_bytes = PackedByteArray()
	_pending_snapshot_tick = 0
	_pending_snapshot_gen = 0
	_pending_snapshot_transfer_ms = 0
	mp_sync_reason = ""
	mp_full_resync_count = 0
	mp_total_snapshots_applied = 0
	mp_blocking_overlay_count = 0
	mp_last_snapshot_diag.clear()
	_client_joined_once = false
	_client_sync_gen = 0
	_host_sync_generation = 0
	_host_peer_sync_gen.clear()
	_host_coalesce_deadline_ms = 0
	_host_coalesce_broadcast = false
	_host_coalesce_peers.clear()
	_host_coalesce_reason = ""
	_host_resync_requests_received = 0
	_host_snapshots_dispatched = 0
	_host_midmatch_resync_dispatched = 0
	_client_cmd_seq = 0
	_pending_cmd_times.clear()
	mp_last_cmd_rtt_ms = 0
	mp_sync_status = "Синхронно"
	mp_last_desync_subsystem = ""
	mp_last_host_tick = 0
	mp_sync_beacon_matches = 0
	mp_resync_count = 0
	_net_send_timer = 0.0
	_net_rel_timer = 0.0
	_net_cells_timer = 0.0
	_net_fiscal_timer = 0.0
	_net_beacon_last_tick = 0
	_net_beacon_wall_timer = 0.0
	_net_peer_ch2_timers.clear()
	_net_peer_ch2_urgent.clear()
	_net_meta_timer = 0.0
	_host_peer_ch1_outbox.clear()
	_host_peer_hash_mismatch_retries.clear()
	_host_peer_tail_resync_retries.clear()
	_client_sync_entered_game_ms = 0
	_client_sync_last_prog_ms = 0
	_client_sync_last_prog_val = -1.0
	_client_sync_stall_retries = 0
	_client_desync_streak = 0
	_resync_cooldown_until_ms = 0
	_auto_resync_window_start_ms = 0
	_auto_resync_in_window = 0
	mp_quiet_desync_mode = false
	_delta_push_pending = false
	_last_sync_progress_emit = -1.0
	mp_players.clear()
	mp_country_owners.clear()
	coop_cursors.clear()
	mp_from_save = false
	mp_save_name = ""
	mp_is_custom_map = false
	mp_lobby_save_meta.clear()
	loaded_save_path = ""
	_mp_lobby_save_rev = 0
	_mp_last_broadcast_save_rev = -1
	_last_autosave_ym = -1
	_last_autosave_ym = -1
	_set_net_state(NetState.OFFLINE, "Отключено")
	if net != null:
		net.call("disconnect_all")
	if radmin != null:
		radmin.call("stop_beacon_host")
		if radmin.has_method("upnp_remove_port_mapping"):
			radmin.call("upnp_remove_port_mapping", 26777)


func _process(delta: float) -> void:
	var dt: float = minf(delta, 0.05) # Hard clamp against OS hitches / 5x spiral of death!
	if net != null and net.has_method("poll_network"):
		net.call("poll_network")
		_process_network_messages()
	if radmin != null and radmin.has_method("poll_discovery"):
		radmin.call("poll_discovery")

	# Host coalesced emergency resync dispatcher (200ms debounce collapses rapid bursts into 1 snapshot!)
	if is_multiplayer and is_host and _host_coalesce_deadline_ms > 0:
		if Time.get_ticks_msec() >= _host_coalesce_deadline_ms:
			_host_execute_coalesced_resync()

	# Emit live snapshot download/upload progress for loading overlay & client stall watchdog
	if is_multiplayer and net != null:
		if not is_host and (net_state == NetState.LOADING_SNAPSHOT or net_state == NetState.RECONNECTING or net_state == NetState.READY_BARRIER):
			var now_w := Time.get_ticks_msec()
			var sinfo: Dictionary = net.call("get_client_snapshot_info") if net.has_method("get_client_snapshot_info") else {}
			var prog: float = 100.0 if net_state == NetState.READY_BARRIER else float(sinfo.get("progress_pct", float(net.call("get_client_snapshot_progress")) * 100.0))
			if _client_sync_last_prog_ms == 0:
				_client_sync_last_prog_ms = now_w
				_client_sync_last_prog_val = prog
			elif absf(prog - _client_sync_last_prog_val) >= 0.5:
				_client_sync_last_prog_ms = now_w
				_client_sync_last_prog_val = prog
				_client_sync_stall_retries = 0
			if net_state != NetState.READY_BARRIER and absf(prog - _last_sync_progress_emit) >= 1.5:
				_last_sync_progress_emit = prog
				var kbps: float = float(sinfo.get("kbps", 0.0))
				var rx_kb: float = float(int(sinfo.get("received_bytes", 0))) / 1024.0
				var tot_kb: float = float(int(sinfo.get("total_bytes", 0))) / 1024.0
				var reason_lbl := mp_sync_reason if mp_sync_reason != "" else "Загрузка мира с хоста"
				var detail_txt := "%s: %d%%" % [reason_lbl, int(round(prog))]
				if tot_kb > 1.0:
					detail_txt = "%s: %d%% (%.0f / %.0f КБ, %.0f КБ/с)" % [reason_lbl, int(round(prog)), rx_kb, tot_kb, kbps]
				mp_sync_progress.emit(prog, detail_txt)
			# Watchdog: if stalled with zero progress for 18s while connected, auto-retry up to 2 times then abort cleanly (NEVER freeze forever!)
			if now_w - _client_sync_last_prog_ms > CLIENT_SYNC_STALL_TIMEOUT_MS:
				if not bool(net.call("is_client_connected")):
					_client_abort_sync("Потеряно соединение с хостом во время синхронизации.")
				elif _client_sync_stall_retries < 2:
					_client_sync_stall_retries += 1
					_client_sync_last_prog_ms = now_w
					_resync_cooldown_until_ms = 0
					mp_sync_progress.emit(prog, "Повторный запрос синхронизации (%d/2)..." % _client_sync_stall_retries)
					var rreq := {"match_id": mp_match_id, "reason": "Задержка потока синхронизации", "urgent": true}
					net.call("send_lobby_packet_to_server", 4, JSON.stringify(rreq).to_utf8_buffer())
				else:
					_client_abort_sync("Превышено время ожидания синхронизации с хостом. Попробуйте переподключиться.")
		elif is_host and net_state == NetState.READY_BARRIER and not mp_waiting_ready_peers.is_empty():
			var min_p := 100.0
			for wpid_k in mp_waiting_ready_peers.keys():
				var pp: float = float(net.call("get_peer_snapshot_progress", int(wpid_k))) * 100.0
				min_p = minf(min_p, pp)
			if absf(min_p - _last_sync_progress_emit) >= 2.0:
				_last_sync_progress_emit = min_p
				mp_sync_progress.emit(min_p, "Ожидание синхронизации игроков: %d%%" % int(round(min_p)))
			# Timeout unresponsive clients at READY_BARRIER so host never hangs forever
			if Time.get_ticks_msec() - mp_barrier_start_ms > READY_BARRIER_TIMEOUT_MS:
				for wpid_k in mp_waiting_ready_peers.keys():
					var wpid := int(wpid_k)
					notification_received.emit("network", "Игрок #%d не успел загрузиться за 60 с — партия запускается без него." % wpid)
					net.call("cancel_peer_snapshot_transfer", wpid)
					net.call("disconnect_peer", wpid, 4)
				mp_waiting_ready_peers.clear()
				_host_release_ready_barrier()

	# Periodic ping refresh in lobby/match on host
	if is_multiplayer and is_host and net != null and net.call("is_server_running"):
		_ping_sync_timer += dt
		if _ping_sync_timer >= 2.0:
			_ping_sync_timer = 0.0
			var changed := false
			for pid_k in mp_players.keys():
				var pid := int(pid_k)
				if pid > 0 and net.has_method("get_peer_ping_ms"):
					var pms: int = net.call("get_peer_ping_ms", pid)
					if int(mp_players[pid].get("ping_ms", 0)) != pms:
						mp_players[pid]["ping_ms"] = pms
						changed = true
			if changed and not mp_in_match:
				host_broadcast_roster()

	if sim == null or not sim.is_initialized():
		return

	# Pre-warm reusable async autosave RAM pages on background thread once per match (ZERO main-thread page faults!)
	if not _autosave_prewarmed and autosave_interval_months > 0 and (not is_multiplayer or is_host):
		_autosave_prewarmed = true
		if sim.has_method("prewarm_async_save_buffer"):
			sim.call("prewarm_async_save_buffer")

	# Non-blocking completion poll for background C++20 autosave worker (ZERO main-thread disk I/O!)
	if sim.has_method("poll_async_save_result"):
		var ares: Dictionary = sim.call("poll_async_save_result")
		if bool(ares.get("has_result", false)):
			var slot_n := str(ares.get("slot_name", ""))
			var gdate := str(ares.get("game_date", ""))
			if bool(ares.get("ok", false)):
				notification_received.emit("save", "Автосохранение выполнено: %s (%s)" % [slot_n, gdate])
			else:
				var err_d := str(ares.get("error", ""))
				notification_received.emit("info_toast", "Ошибка автосохранения «%s»%s" % [slot_n, (": " + err_d) if err_d != "" else "."])

	# Simulation tick: ONLY singleplayer OR host in IN_GAME (NEVER on MP client, NEVER while host waits at READY_BARRIER!)
	var step_elapsed_us: int = 0
	var can_step := (not is_multiplayer) or (is_host and net_state == NetState.IN_GAME and mp_waiting_ready_peers.is_empty())
	if game_speed > 0 and can_step:
		var speeds: Array[float] = [0.0, 1.0, 1.8, 3.0, 5.0, 8.0]
		var speed_mult: float = speeds[clampi(game_speed, 0, 5)]
		sim_tick_accumulator = minf(sim_tick_accumulator + dt * sim_tick_rate * speed_mult, 6.0)
		var target_steps: int = mini(int(sim_tick_accumulator), 4)
		if target_steps > 0:
			var t0_us: int = Time.get_ticks_usec()
			var ran: int = 0
			for _i in range(target_steps):
				sim.step_tick()
				ran += 1
				# Per-frame simulation CPU budget (6.5 ms) guarantees smooth FPS on 5x with ZERO spiral of death
				if ran < target_steps and (Time.get_ticks_usec() - t0_us) >= 6500:
					break
			step_elapsed_us = Time.get_ticks_usec() - t0_us
			sim_tick_accumulator = maxf(0.0, sim_tick_accumulator - float(ran))
			if ran > 0:
				_check_autosave_rollover()

	# Stagger queued async autosave off heavy month_roll / simulation frames so calendar_eco and serialization never stack!
	if _pending_autosave_slot != "" and step_elapsed_us < 3500:
		var as_slot := _pending_autosave_slot
		var as_type := _pending_autosave_type
		_pending_autosave_slot = ""
		_pending_autosave_type = ""
		if sim.has_method("save_world_to_file_async"):
			var ares := save_game_atomic_async(as_slot, as_type)
			if not bool(ares.get("ok", false)):
				notification_received.emit("info_toast", str(ares.get("message", "Ошибка автосохранения.")))
		else:
			var res := save_game_atomic(as_slot, as_type)
			if bool(res.get("ok", false)):
				notification_received.emit("save", "Автосохранение выполнено: %s (%s)" % [as_slot, str(res.get("game_date", ""))])
			else:
				notification_received.emit("info_toast", str(res.get("message", "Ошибка автосохранения.")))

	# Smooth, paced, Viewport-AoI-aware host network pump (15-25 Hz visible units, <=3 pkts/frame, ZERO burst dumps!)
	if is_multiplayer and is_host and net_state == NetState.IN_GAME and net != null and net.call("is_server_running") and int(net.call("get_peer_count")) > 0:
		# 0. Ingest updated client camera Viewport AoI rectangles from C++ transport
		if net.has_method("pop_updated_peer_viewports") and sim.has_method("set_peer_viewport"):
			var vps: Array = net.call("pop_updated_peer_viewports")
			for vp in vps:
				if vp is Dictionary:
					sim.call("set_peer_viewport",
						int(vp.get("peer_id", 0)),
						float(vp.get("min_x", 0.0)), float(vp.get("min_y", 0.0)),
						float(vp.get("max_x", 0.0)), float(vp.get("max_y", 0.0)),
						float(vp.get("zoom", 1.0)))

		_net_rel_timer += dt
		_net_cells_timer += dt
		_net_fiscal_timer += dt
		_net_beacon_wall_timer += dt
		_net_meta_timer += dt

		var cur_tick: int = int(sim.call("get_sim_tick"))
		# Real-time decoupled beacon/economy sweep: >= 60 ticks AND >= 3.0s wall time (never accelerates with 5x!)
		var max_outbox_sz := 0
		for opid_k in _host_peer_ch1_outbox.keys():
			max_outbox_sz = maxi(max_outbox_sz, (_host_peer_ch1_outbox[opid_k] as Array).size())
		var send_beacon_now: bool = max_outbox_sz < 96 and (cur_tick - _net_beacon_last_tick) >= SYNC_BEACON_TICK_INTERVAL and _net_beacon_wall_timer >= 3.0
		var defer_heavy_sync: bool = (step_elapsed_us >= 3500) and (not _delta_push_pending)
		if defer_heavy_sync and _net_beacon_wall_timer < 3.4:
			send_beacon_now = false
		var rel_due: bool = (_net_rel_timer >= (0.12 if defer_heavy_sync else 0.065)) or _delta_push_pending or send_beacon_now
		var cells_due: bool = (_net_cells_timer >= 0.16) or send_beacon_now
		var fiscal_due: bool = ((_net_fiscal_timer >= 0.50) and (not defer_heavy_sync or _net_fiscal_timer >= 0.75)) or send_beacon_now

		var flushed_any := false
		if rel_due:
			if _net_rel_timer >= 0.065:
				_net_rel_timer = 0.0
			if cells_due:
				_net_cells_timer = 0.0
			if fiscal_due:
				_net_fiscal_timer = 0.0
			if send_beacon_now:
				_net_beacon_wall_timer = 0.0
			_host_pump_reliable_sync(send_beacon_now, cells_due, fiscal_due)
			_delta_push_pending = false
			flushed_any = true
		elif max_outbox_sz > 0:
			_host_drain_ch1_outbox(false)
			flushed_any = true

		# Per-peer Viewport-AoI paced Ch 2 unit kinematics (25-30 Hz direct, 20 Hz moderate, 16-18 Hz VPN, <= 2 slices/step!)
		var ready_peers: PackedInt32Array = net.call("get_delta_ready_peers")
		var include_meta_this_frame: bool = (_net_meta_timer >= 0.11)
		var any_meta_sent := false
		for i in range(ready_peers.size()):
			var pid: int = int(ready_peers[i])
			var pst: Dictionary = net.call("get_peer_network_stats", pid)
			var p_rtt: int = int(pst.get("rtt_ms", 0))
			var p_loss: float = float(pst.get("packet_loss_pct", 0.0))
			var peer_interval: float = 0.056 if (p_rtt >= 150 or p_loss >= 3.0) else (0.045 if (p_rtt >= 80 or p_loss >= 1.2) else 0.033)
			var acc: float = float(_net_peer_ch2_timers.get(pid, peer_interval)) + dt
			var urgent: bool = bool(_net_peer_ch2_urgent.get(pid, false))
			if acc >= peer_interval or urgent:
				if net.call("can_send_delta_to_peer", pid):
					var slices: Array = sim.call("build_unreliable_unit_slices_for_peer", pid, 940, 2, include_meta_this_frame)
					if not slices.is_empty():
						net.call("send_unreliable_delta_slices_to_peer", pid, slices)
						flushed_any = true
						if include_meta_this_frame:
							any_meta_sent = true
					_net_peer_ch2_timers[pid] = clampf(acc - peer_interval, 0.0, peer_interval * 0.5) if not urgent else 0.0
					if urgent:
						_net_peer_ch2_urgent.erase(pid)
				else:
					_net_peer_ch2_timers[pid] = minf(acc, peer_interval * 1.5)
			else:
				_net_peer_ch2_timers[pid] = acc

		if any_meta_sent:
			_net_meta_timer = 0.0
			if sim.has_method("clear_net_ephemeral_events"):
				sim.call("clear_net_ephemeral_events")

		if flushed_any:
			net.call("flush_network")

	_hud_timer += dt
	var hud_interval: float = 0.20 if game_speed >= 4 else 0.16
	if _hud_timer >= hud_interval and (step_elapsed_us < 7000 or _hud_timer >= hud_interval + 0.08):
		_hud_timer = 0.0
		_prune_stale_coop_cursors()
		state_updated.emit()


func _host_enqueue_peer_ch1(peer_id: int, pkt_type: int, data: PackedByteArray) -> void:
	if not _host_peer_ch1_outbox.has(peer_id):
		_host_peer_ch1_outbox[peer_id] = []
	var q: Array = _host_peer_ch1_outbox[peer_id]
	q.append({"type": pkt_type, "data": data})


func _host_drain_ch1_outbox(force_all: bool, only_peer_id: int = -1) -> void:
	if net == null or _host_peer_ch1_outbox.is_empty():
		return
	var peer_ids: Array = [only_peer_id] if only_peer_id > 0 else _host_peer_ch1_outbox.keys()
	for pid_v in peer_ids:
		var pid := int(pid_v)
		if not _host_peer_ch1_outbox.has(pid):
			continue
		if not bool(net.call("is_peer_delta_ready", pid)) or bool(net.call("is_peer_syncing", pid)):
			continue
		var q: Array = _host_peer_ch1_outbox[pid]
		if q.is_empty():
			continue
		# Pace strictly by THIS peer's own reliableDataInTransit (never blocked by another syncing player!)
		var sent := 0
		var max_per_frame := 9999 if force_all else (16 if q.size() > 24 else (8 if q.size() > 8 else 4))
		while not q.is_empty() and sent < max_per_frame:
			if not force_all:
				var pst: Dictionary = net.call("get_peer_network_stats", pid)
				if int(pst.get("reliable_in_transit", 0)) >= 65536:
					break
			var item: Dictionary = q.pop_front()
			net.call("send_reliable_state_to_peer", pid, int(item["type"]), item["data"])
			sent += 1


func _host_pump_reliable_sync(send_beacon_now: bool, allow_cells_drain: bool, allow_human_fiscal: bool, force_geo: bool = false) -> void:
	if sim == null or net == null:
		return
	# Snapshot ready peers ONCE so every peer receives a strictly consistent, isolated FIFO stream!
	var ready_peers: PackedInt32Array = net.call("get_delta_ready_peers")

	# 1. Channel 1 (RELIABLE, per-peer paced FIFO): structural diffs only (coalesced RLE cells, regions, spawns/deaths, diplomacy/geo)
	var rel_pkts: Array = sim.call("pop_reliable_sync_packets_ex", send_beacon_now or force_geo, allow_cells_drain, allow_human_fiscal)
	for rp in rel_pkts:
		var pb: PackedByteArray = rp
		if pb.size() > 0:
			for i in range(ready_peers.size()):
				var rpid := int(ready_peers[i])
				_host_enqueue_peer_ch1(rpid, 2, pb)
			# Buffer reliable tail ONLY for peers actively downloading a snapshot (covers snapshot download -> CLIENT_READY gap!)
			for spid_k in mp_peer_pending_reliable_tail.keys():
				var spid := int(spid_k)
				if not bool(net.call("is_peer_delta_ready", spid)):
					var arr: Array = mp_peer_pending_reliable_tail[spid]
					if arr.size() < 4096:
						arr.append(pb)

	# 2. Channel 1 (RELIABLE, strictly ordered AFTER reliable diffs): periodic SyncBeacon ONLY to currently delta-ready peers!
	if send_beacon_now and ready_peers.size() > 0:
		var hashes: Dictionary = sim.call("compute_subsystem_hashes")
		_net_beacon_last_tick = int(hashes.get("sim_tick", 0))
		var bc_pkt := {
			"match_id": mp_match_id,
			"sim_tick": int(hashes.get("sim_tick", 0)),
			"state_hash": str(int(hashes.get("state_hash", 0))),
			"map_hash": str(int(hashes.get("map_hash", 0))),
			"units_hash": str(int(hashes.get("units_hash", 0))),
			"eco_hash": str(int(hashes.get("eco_hash", 0))),
			"diplo_hash": str(int(hashes.get("diplo_hash", 0))),
			"rng_hash": str(int(hashes.get("rng_hash", 0))),
		}
		var bc_raw := JSON.stringify(bc_pkt).to_utf8_buffer()
		for i in range(ready_peers.size()):
			var rpid := int(ready_peers[i])
			_host_enqueue_peer_ch1(rpid, 28, bc_raw)

	_host_drain_ch1_outbox(false)


func _host_pump_network_sync(send_unreliable_slices: bool, send_beacon_now: bool) -> void:
	if sim == null or net == null:
		return
	_host_pump_reliable_sync(send_beacon_now, true, true)
	if send_unreliable_slices:
		var ready_peers: PackedInt32Array = net.call("get_delta_ready_peers")
		for i in range(ready_peers.size()):
			var pid: int = int(ready_peers[i])
			if net.call("can_send_delta_to_peer", pid):
				var slices: Array = sim.call("build_unreliable_unit_slices_for_peer", pid, 940, 2, true)
				if not slices.is_empty():
					net.call("send_unreliable_delta_slices_to_peer", pid, slices)
		if sim.has_method("clear_net_ephemeral_events"):
			sim.call("clear_net_ephemeral_events")
	net.call("flush_network")


func send_client_viewport(cam_rect: Rect2, zoom: float, map_scale: float) -> void:
	if not is_multiplayer or is_host or net == null or net_state != NetState.IN_GAME:
		return
	if not net.has_method("send_viewport_aoi_to_server"):
		return
	var inv_ms := 1.0 / maxf(0.001, map_scale)
	var min_x := cam_rect.position.x * inv_ms
	var min_y := cam_rect.position.y * inv_ms
	var max_x := (cam_rect.position.x + cam_rect.size.x) * inv_ms
	var max_y := (cam_rect.position.y + cam_rect.size.y) * inv_ms
	net.call("send_viewport_aoi_to_server", min_x, min_y, max_x, max_y, zoom)


func _prune_stale_coop_cursors() -> void:
	if coop_cursors.is_empty():
		return
	var now_t := Time.get_ticks_msec()
	var dead: Array[int] = []
	for pid_k in coop_cursors.keys():
		var c: Dictionary = coop_cursors[pid_k]
		if now_t - int(c.get("updated_ms", 0)) > 3500:
			dead.append(int(pid_k))
	for pid in dead:
		coop_cursors.erase(pid)


# =========================================================================
# AUTHORITATIVE ENET PACKET ROUTER
# =========================================================================
func _process_network_messages() -> void:
	if net == null:
		return
	var packets: Array = net.call("pop_received_packets")
	for pkt in packets:
		if not (pkt is Dictionary):
			continue
		var ptype: int = int(pkt.get("type", 0))
		var payload: PackedByteArray = pkt.get("data", PackedByteArray())
		var peer_id: int = int(pkt.get("peer_id", 0))

		if ptype == 10: # ENET_EVENT_TYPE_CONNECT
			if not is_host:
				# Client just established ENet link -> immediately transmit Handshake!
				_send_client_handshake()
			lobby_peer_connected.emit(peer_id)
			continue
		elif ptype == 11: # ENET_EVENT_TYPE_DISCONNECT
			if is_host:
				_host_handle_peer_disconnected(peer_id)
			else:
				mp_handshake_done = false
				if net_state == NetState.LOADING_SNAPSHOT or net_state == NetState.READY_BARRIER or net_state == NetState.RECONNECTING:
					_client_abort_sync("Соединение с хостом разорвано во время синхронизации.")
			lobby_peer_disconnected.emit(peer_id)
			continue
		elif ptype == 12 and is_host: # HANDSHAKE_REQ from client
			var parsed_hs = JSON.parse_string(payload.get_string_from_utf8())
			if parsed_hs is Dictionary:
				_host_handle_handshake(peer_id, parsed_hs)
			continue
		elif ptype == 13 and not is_host: # HANDSHAKE_ACK from host
			var parsed_ack = JSON.parse_string(payload.get_string_from_utf8())
			if parsed_ack is Dictionary:
				_client_handle_handshake_ack(parsed_ack)
			continue
		elif ptype == 5 and is_host: # LOBBY_CLIENT_UPDATE
			var parsed_u = JSON.parse_string(payload.get_string_from_utf8())
			if parsed_u is Dictionary:
				_host_handle_client_update(peer_id, parsed_u)
				lobby_client_update_received.emit(peer_id, parsed_u)
			continue
		elif ptype == 6 and not is_host: # LOBBY_STATE_SYNC
			var parsed_s = JSON.parse_string(payload.get_string_from_utf8())
			if parsed_s is Dictionary:
				_client_apply_roster_state(parsed_s)
				lobby_state_received.emit(parsed_s)
			continue
		elif ptype == 7 and not is_host: # Legacy MATCH_START notification (manifest 23 drives actual sync!)
			var parsed_st = JSON.parse_string(payload.get_string_from_utf8())
			if parsed_st is Dictionary:
				_client_apply_match_start(parsed_st)
				lobby_match_started.emit(parsed_st)
			continue
		elif ptype == 23 and not is_host: # PKT_MATCH_MANIFEST (authoritative start / reconnect / resync)
			var parsed_mf = JSON.parse_string(payload.get_string_from_utf8())
			if parsed_mf is Dictionary:
				_client_handle_match_manifest(parsed_mf)
			continue
		elif ptype == 26 and is_host: # PKT_CLIENT_READY (barrier / reconnect ACK)
			var parsed_rd = JSON.parse_string(payload.get_string_from_utf8())
			if parsed_rd is Dictionary:
				_host_handle_client_ready(peer_id, parsed_rd)
			continue
		elif ptype == 27 and not is_host: # PKT_MATCH_GO (host releases barrier / resumes live play)
			var parsed_go = JSON.parse_string(payload.get_string_from_utf8())
			if parsed_go is Dictionary:
				_client_handle_match_go(parsed_go)
			continue
		elif ptype == 28 and not is_host: # PKT_SYNC_BEACON (periodic 5-subsystem hash check)
			var parsed_bc = JSON.parse_string(payload.get_string_from_utf8())
			if parsed_bc is Dictionary:
				_client_handle_sync_beacon(parsed_bc)
			continue
		elif ptype == 29 and not is_host: # PKT_CMD_ACK (authoritative command confirmation + RTT)
			var parsed_ca = JSON.parse_string(payload.get_string_from_utf8())
			if parsed_ca is Dictionary:
				_client_handle_cmd_ack(parsed_ca)
			continue
		elif ptype == 22 and not is_host: # PW_PKT_SNAPSHOT_CORRUPT (CRC32 mismatch on Ch 1)
			var c_gen: int = int(pkt.get("sync_gen", 0))
			if c_gen > 0 and c_gen < _client_sync_gen:
				continue # Stale superseded transfer — ignore silently!
			mp_sync_status = "Повтор загрузки..."
			notification_received.emit("network", "Повреждён пакет синхронизации — повторный запрос снимка...")
			request_manual_resync("Ошибка CRC32 снимка")
			continue
		elif ptype == 14: # COOP_REQUEST
			var parsed_cr = JSON.parse_string(payload.get_string_from_utf8())
			if parsed_cr is Dictionary:
				_handle_coop_request_pkt(peer_id, parsed_cr)
			continue
		elif ptype == 15: # COOP_RESPONSE
			var parsed_resp = JSON.parse_string(payload.get_string_from_utf8())
			if parsed_resp is Dictionary:
				_handle_coop_response_pkt(peer_id, parsed_resp)
			continue
		elif ptype == 16: # COOP_REVOKE
			var parsed_rev = JSON.parse_string(payload.get_string_from_utf8())
			if parsed_rev is Dictionary:
				_handle_coop_revoke_pkt(peer_id, parsed_rev)
			continue
		elif ptype == 17: # SPEED_SYNC
			var parsed_sp = JSON.parse_string(payload.get_string_from_utf8())
			if parsed_sp is Dictionary:
				_handle_speed_sync_pkt(peer_id, parsed_sp)
			continue
		elif ptype == 18: # COOP_CURSOR (unreliable)
			var parsed_cur = JSON.parse_string(payload.get_string_from_utf8())
			if parsed_cur is Dictionary:
				_handle_coop_cursor_pkt(peer_id, parsed_cur)
			continue
		elif ptype == 8: # TERRITORY_DEAL_PROPOSAL
			var parsed_dp = JSON.parse_string(payload.get_string_from_utf8())
			if parsed_dp is Dictionary:
				var target_cid := int(parsed_dp.get("target_id", 0))
				if target_cid == player_country_id:
					incoming_territory_deal.emit(parsed_dp, peer_id)
				elif is_host:
					if sim != null and sim.call("is_initialized"):
						var t_info: Dictionary = sim.call("get_country_info", target_cid)
						if bool(t_info.get("is_ai", true)):
							var res: Dictionary = sim.call("cmd_execute_territory_deal", parsed_dp, false)
							if bool(res.get("ok", false)):
								_host_flush_immediate_action_deltas()
							territory_deal_resolved.emit(bool(res.get("ok", false)), str(res.get("message", "")))
							state_updated.emit()
						elif net != null and net.has_method("broadcast_lobby_packet"):
							net.call("broadcast_lobby_packet", 8, payload)
			continue
		elif ptype == 9: # TERRITORY_DEAL_RESPONSE
			var parsed_dr = JSON.parse_string(payload.get_string_from_utf8())
			if parsed_dr is Dictionary:
				var ok_acc := bool(parsed_dr.get("accepted", false))
				var deal_d: Dictionary = parsed_dr.get("deal", {})
				if is_host and ok_acc and sim != null:
					# Strict server-side authorization: ONLY the peer owning target_id may accept a territory deal!
					var target_cid_chk := int(deal_d.get("target_id", 0))
					var peer_owns_target := false
					if peer_id == 0:
						peer_owns_target = (target_cid_chk == player_country_id)
					elif mp_players.has(peer_id):
						var pinfo: Dictionary = mp_players[peer_id]
						peer_owns_target = (int(pinfo.get("country_id", 0)) == target_cid_chk and str(pinfo.get("role", "")) != "spectator")
					if not peer_owns_target:
						push_warning("[Pixel-War MP SEC] Rejected unauthorized TERRITORY_DEAL_RESPONSE from peer=%d for target_cid=%d" % [peer_id, target_cid_chk])
						continue
					var res2: Dictionary = sim.call("cmd_execute_territory_deal", deal_d, true)
					if bool(res2.get("ok", false)):
						_host_flush_immediate_action_deltas()
					if net != null and net.has_method("broadcast_lobby_packet"):
						var res_pkt := {"done": true, "ok": bool(res2.get("ok", false)), "message": str(res2.get("message", ""))}
						net.call("broadcast_lobby_packet", 9, JSON.stringify(res_pkt).to_utf8_buffer())
					territory_deal_resolved.emit(bool(res2.get("ok", false)), str(res2.get("message", "")))
					state_updated.emit()
				elif is_host and not ok_acc and not bool(parsed_dr.get("done", false)):
					# Relay rejection back to ALL peers (especially proposing Client!) so nobody hangs waiting!
					var rej_msg := "Игрок отклонил предложение о передаче территорий."
					if net != null and net.has_method("broadcast_lobby_packet"):
						net.call("broadcast_lobby_packet", 9, JSON.stringify({"done": true, "ok": false, "message": rej_msg}).to_utf8_buffer())
					notification_received.emit("diplomacy", rej_msg)
					territory_deal_resolved.emit(false, rej_msg)
				elif bool(parsed_dr.get("done", false)):
					var d_ok := bool(parsed_dr.get("ok", false))
					var d_msg := str(parsed_dr.get("message", ""))
					if d_msg != "":
						notification_received.emit("diplomacy" if d_ok else "info_toast", d_msg)
					territory_deal_resolved.emit(d_ok, d_msg)
				elif not ok_acc:
					notification_received.emit("diplomacy", "Игрок отклонил предложение об обмене территориями.")
					territory_deal_resolved.emit(false, "Предложение отклонено партнёром.")
			continue

		if sim == null:
			continue
		if is_host and ptype == 1: # CLIENT_COMMAND
			var cmd_str := payload.get_string_from_utf8()
			var parsed = JSON.parse_string(cmd_str)
			if parsed is Dictionary:
				execute_authoritative_command(parsed, peer_id)
		elif not is_host and ptype == 2: # RELIABLE_SYNC_SUBPKT (Ch 0)
			if net_state == NetState.IN_GAME or net_state == NetState.READY_BARRIER:
				if net_state == NetState.READY_BARRIER:
					_client_sync_last_prog_ms = Time.get_ticks_msec()
				if sim.call("apply_reliable_sync_packet", payload):
					mp_last_host_tick = maxi(mp_last_host_tick, int(sim.call("get_sim_tick")))
		elif not is_host and ptype == 24: # UNRELIABLE_UNIT_SLICE (Ch 2, seq-filtered in C++)
			if net_state == NetState.IN_GAME:
				if sim.call("apply_unreliable_unit_slice", payload):
					mp_last_host_tick = maxi(mp_last_host_tick, int(sim.call("get_sim_tick")))
		elif not is_host and ptype == 3: # FULL_SNAPSHOT reassembled & CRC32-verified from Ch 1
			var snap_tick: int = int(pkt.get("meta_u64", 0))
			var snap_gen: int = int(pkt.get("sync_gen", 0))
			var transfer_ms: int = int(pkt.get("transfer_ms", 0))
			_client_handle_snapshot_ready(payload, snap_tick, snap_gen, transfer_ms)
		elif is_host and ptype == 4: # REQUEST_RESYNC from client
			_host_handle_resync_request(peer_id, payload)


# =========================================================================
# HANDSHAKE, MATCH MANIFEST, READY BARRIER, RECONNECT & RESYNC
# =========================================================================
func _send_client_handshake() -> void:
	if net == null:
		return
	_set_net_state(NetState.HANDSHAKE, "Рукопожатие с сервером...")
	var hs := {
		"nickname": player_nickname,
		"player_token": player_token,
		"version": GAME_VERSION,
		"protocol_version": get_local_protocol_version(),
		"core_build_hash": get_local_core_build_hash(),
		"map_checksum": str(get_local_map_checksum()),
		"password": pending_connect_password,
		"country_id": player_country_id,
		"country_name": "",
	}
	net.call("send_lobby_packet_to_server", 12, JSON.stringify(hs).to_utf8_buffer())


func _host_reject_peer(peer_id: int, reason: String, code: int) -> void:
	var rej := {"ok": false, "reason": reason}
	net.call("send_lobby_packet_to_peer", peer_id, 13, JSON.stringify(rej).to_utf8_buffer())
	net.call("disconnect_peer", peer_id, code)


func _host_handle_handshake(peer_id: int, hs: Dictionary) -> void:
	var client_ver := str(hs.get("version", ""))
	var client_proto := int(hs.get("protocol_version", -1))
	var client_build := str(hs.get("core_build_hash", ""))
	var client_map_cs := str(hs.get("map_checksum", "0"))
	var client_pw := str(hs.get("password", ""))
	var client_token := str(hs.get("player_token", "")).strip_edges().substr(0, 48)
	if client_token == "":
		client_token = "ephemeral_%d_%d" % [peer_id, Time.get_ticks_msec()]
	var client_nick := str(hs.get("nickname", "Игрок #%d" % peer_id)).strip_edges().replace("|", " ").substr(0, 20)
	if client_nick == "":
		client_nick = "Игрок #%d" % peer_id

	# 1. Strict version, protocol, C++20 DLL build hash & map checksum verification!
	var host_proto := get_local_protocol_version()
	var host_build := get_local_core_build_hash()
	var host_map_cs := str(get_local_map_checksum())
	if client_ver != "" and client_ver != GAME_VERSION:
		_host_reject_peer(peer_id, "Несовместимая версия игры (сервер: v%s, у вас: v%s)." % [GAME_VERSION, client_ver], 2)
		return
	if client_proto != host_proto:
		_host_reject_peer(peer_id, "Несовместимая версия сетевого протокола (сервер: v%d, у вас: v%d). Обновите игру." % [host_proto, client_proto], 2)
		return
	if client_build == "" or client_build != host_build:
		_host_reject_peer(peer_id, "Несовместимая сборка ядра libpixelwar_core (сервер: %s, у вас: %s). Синхронизируйте файлы игры." % [host_build, client_build], 2)
		return
	var allow_custom_cs := mp_from_save or mp_is_custom_map or (not mp_lobby_save_meta.is_empty())
	if not allow_custom_cs and host_map_cs != "0" and client_map_cs != "0" and client_map_cs != host_map_cs:
		_host_reject_peer(peer_id, "Несовместимая контрольная сумма карты мира. Файлы карты отличаются от сервера.", 2)
		return
	if room_password != "" and client_pw != room_password:
		_host_reject_peer(peer_id, "Неверный пароль комнаты.", 1)
		return

	# 2. Check if this player_token already has a reserved slot (mid-war reconnect or rapid rejoin!)
	var is_returning := mp_slots_by_token.has(client_token)
	var chosen_cid := 0
	var chosen_cname := str(hs.get("country_name", ""))
	var chosen_role := "spectator"
	var slot_id := 0
	var final_nick := client_nick

	if is_returning:
		var slot: Dictionary = mp_slots_by_token[client_token]
		var old_pid := int(slot.get("peer_id", -1))
		var was_waiting_barrier := false
		if old_pid > 0 and old_pid != peer_id:
			was_waiting_barrier = mp_waiting_ready_peers.has(old_pid)
			# Immediately purge half-dead old ENet peer before binding new peer_id!
			if net != null and net.has_method("force_disconnect_peer_now"):
				net.call("force_disconnect_peer_now", old_pid)
			mp_players.erase(old_pid)
			mp_peer_to_token.erase(old_pid)
			mp_waiting_ready_peers.erase(old_pid)
			mp_peer_pending_reliable_tail.erase(old_pid)
			mp_peer_snapshot_hashes.erase(old_pid)
			_host_peer_ch1_outbox.erase(old_pid)
			_host_peer_hash_mismatch_retries.erase(old_pid)
			_host_peer_tail_resync_retries.erase(old_pid)
			coop_cursors.erase(old_pid)
		if was_waiting_barrier and net_state == NetState.READY_BARRIER:
			mp_waiting_ready_peers[peer_id] = true
		chosen_cid = int(slot.get("country_id", 0))
		chosen_cname = str(slot.get("country_name", chosen_cname))
		chosen_role = str(slot.get("role", "leader"))
		slot_id = int(slot.get("slot_id", mp_next_slot_id))
		final_nick = str(slot.get("display_name", client_nick))
		slot["peer_id"] = peer_id
		slot["is_connected"] = true
		slot["last_cmd_seq"] = 0 # Fresh command sequence for new session
		if chosen_cid > 0 and chosen_role == "leader":
			mp_country_owners[chosen_cid] = peer_id
	else:
		# New player joining
		var suffix := 2
		while _is_nick_taken(final_nick, peer_id):
			final_nick = "%s (%d)" % [client_nick, suffix]
			suffix += 1
		var req_cid := int(hs.get("country_id", 0))
		# If host loaded a .pwsave into the lobby, try auto-assigning returning player's saved country!
		if not mp_lobby_save_meta.is_empty():
			var alive_cids: Dictionary = {}
			for cb in mp_lobby_save_meta.get("countries_brief", []):
				if cb is Dictionary:
					alive_cids[int(cb.get("id", 0))] = str(cb.get("name", ""))
			var matched_cid := 0
			for sp in mp_lobby_save_meta.get("players", []):
				if sp is Dictionary:
					var sp_tok := str(sp.get("token", ""))
					var sp_nick := str(sp.get("nick", ""))
					var sp_cid := int(sp.get("country_id", 0))
					if sp_cid > 0 and alive_cids.has(sp_cid) and not mp_country_owners.has(sp_cid):
						if (sp_tok != "" and sp_tok == client_token) or (sp_nick != "" and sp_nick.to_lower() == client_nick.to_lower()):
							matched_cid = sp_cid
							break
			if matched_cid > 0:
				chosen_cid = matched_cid
				chosen_cname = str(alive_cids.get(matched_cid, chosen_cname))
				chosen_role = "leader"
				mp_country_owners[chosen_cid] = peer_id
			elif req_cid > 0 and alive_cids.has(req_cid) and not mp_country_owners.has(req_cid):
				chosen_cid = req_cid
				chosen_cname = str(alive_cids.get(req_cid, chosen_cname))
				chosen_role = "leader"
				mp_country_owners[chosen_cid] = peer_id
			else:
				for cb in mp_lobby_save_meta.get("countries_brief", []):
					if cb is Dictionary:
						var ccid := int(cb.get("id", 0))
						if ccid > 0 and not mp_country_owners.has(ccid):
							chosen_cid = ccid
							chosen_cname = str(cb.get("name", ""))
							chosen_role = "leader"
							mp_country_owners[chosen_cid] = peer_id
							break
		elif req_cid > 0 and not mp_country_owners.has(req_cid):
			chosen_cid = req_cid
			chosen_role = "leader"
			mp_country_owners[chosen_cid] = peer_id
		else:
			for cand in [2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12]:
				if not mp_country_owners.has(cand):
					chosen_cid = cand
					chosen_role = "leader"
					mp_country_owners[chosen_cid] = peer_id
					break
		slot_id = mp_next_slot_id
		mp_next_slot_id += 1
		mp_slots_by_token[client_token] = {
			"slot_id": slot_id,
			"peer_id": peer_id,
			"token": client_token,
			"country_id": chosen_cid,
			"country_name": chosen_cname,
			"role": chosen_role,
			"display_name": final_nick,
			"is_connected": true,
			"last_cmd_seq": 0,
		}

	mp_peer_to_token[peer_id] = client_token
	mp_players[peer_id] = {
		"id": peer_id,
		"slot_id": slot_id,
		"token": client_token,
		"name": final_nick,
		"country_id": chosen_cid,
		"country_name": chosen_cname,
		"role": chosen_role,
		"ready": false,
		"ping_ms": int(net.call("get_peer_ping_ms", peer_id)) if net.has_method("get_peer_ping_ms") else 1,
	}

	var ack := {
		"ok": true,
		"your_peer_id": peer_id,
		"slot_id": slot_id,
		"room_name": active_room_name,
		"in_match": mp_in_match,
		"match_id": mp_match_id,
		"assigned_country_id": chosen_cid,
		"assigned_role": chosen_role,
		"nickname": final_nick,
		"reconnected": is_returning and mp_in_match,
		"protocol_version": host_proto,
		"core_build_hash": host_build,
		"map_checksum": host_map_cs,
	}
	net.call("send_lobby_packet_to_peer", peer_id, 13, JSON.stringify(ack).to_utf8_buffer())

	_update_host_beacon_count()
	_host_send_roster_to_peer(peer_id, true)
	host_broadcast_roster()
	if is_returning and mp_in_match:
		notification_received.emit("network", "Игрок %s переподключился за свою страну (%s)" % [final_nick, chosen_cname])
	else:
		notification_received.emit("network", "Игрок %s подключился к комнате (%d/8)" % [final_nick, mp_players.size()])

	# Mid-match reconnect or late join: stream fresh MatchManifest + paced Ch 1 snapshot (Ch 2 paused for this peer!)
	if mp_in_match and sim != null and sim.call("is_initialized"):
		sync_co_op_members_to_sim()
		_host_start_peer_snapshot_sync(peer_id, true, "Переподключение к партии" if is_returning else "Вход в партию")


func _host_flush_immediate_action_deltas() -> void:
	if not is_multiplayer or not is_host or sim == null or net == null:
		return
	if not net.call("is_server_running") or net_state != NetState.IN_GAME:
		return
	_host_pump_reliable_sync(false, true, true, true)
	net.call("flush_network")


func _host_serialize_mp_snapshot() -> Dictionary:
	var t0_us := Time.get_ticks_usec()
	var snap_bytes: PackedByteArray
	var raw_b: int = 0
	var comp_b: int = 0
	var omitted_geo: bool = false
	if sim.has_method("serialize_net_snapshot_bytes"):
		snap_bytes = sim.call("serialize_net_snapshot_bytes", not mp_is_custom_map)
		if sim.has_method("get_last_snapshot_metrics"):
			var met: Dictionary = sim.call("get_last_snapshot_metrics")
			raw_b = int(met.get("raw_bytes", 0))
			comp_b = int(met.get("compressed_bytes", snap_bytes.size()))
			omitted_geo = bool(met.get("omitted_static_geo", false))
	else:
		snap_bytes = sim.call("serialize_world_bytes")
		comp_b = snap_bytes.size()
	var ser_ms := float(Time.get_ticks_usec() - t0_us) / 1000.0
	return {
		"bytes": snap_bytes,
		"raw_bytes": raw_b,
		"compressed_bytes": comp_b,
		"ser_ms": ser_ms,
		"omitted_static_geo": omitted_geo,
	}


func _host_build_match_manifest(is_reconnect: bool, snap_tick: int, transfer_id: int, sync_gen: int = 0,
		sync_reason: String = "", raw_bytes: int = 0, comp_bytes: int = 0) -> Dictionary:
	var slots_arr: Array = []
	for tk in mp_slots_by_token.keys():
		var sl: Dictionary = mp_slots_by_token[tk]
		slots_arr.append({
			"slot_id": int(sl.get("slot_id", 0)),
			"peer_id": int(sl.get("peer_id", -1)),
			"token": str(sl.get("token", "")),
			"country_id": int(sl.get("country_id", 0)),
			"country_name": str(sl.get("country_name", "")),
			"role": str(sl.get("role", "leader")),
			"display_name": str(sl.get("display_name", "Игрок")),
			"is_connected": bool(sl.get("is_connected", false)),
		})
	slots_arr.sort_custom(func(a: Dictionary, b: Dictionary) -> bool:
		return int(a.get("slot_id", 0)) < int(b.get("slot_id", 0))
	)
	var live_seed := int(sim.call("get_random_seed")) if (sim != null and sim.has_method("get_random_seed")) else mp_random_seed
	var final_reason := sync_reason
	if final_reason == "":
		final_reason = "Загрузка сохранения" if mp_from_save else ("Переподключение к партии" if is_reconnect else "Вход в партию")
	return {
		"protocol_version": get_local_protocol_version(),
		"core_build_hash": get_local_core_build_hash(),
		"map_checksum": str(get_local_map_checksum()),
		"match_id": mp_match_id,
		"world_seed": live_seed,
		"dynamic_world_mode": dynamic_world_mode,
		"sandbox_config": get_live_sandbox_settings(),
		"from_save": mp_from_save,
		"save_name": mp_save_name,
		"is_custom_map": mp_is_custom_map,
		"difficulty": difficulty,
		"sim_tick": snap_tick,
		"game_speed": game_speed,
		"room_name": active_room_name,
		"is_reconnect": is_reconnect,
		"snapshot_transfer_id": transfer_id,
		"sync_gen": sync_gen,
		"sync_reason": final_reason,
		"raw_bytes": raw_bytes,
		"compressed_bytes": comp_bytes,
		"player_slots": slots_arr,
		"players": _serialize_players_list(),
		"country_owners": _serialize_country_owners(),
	}


func host_begin_match_sync(seed_val: int, target_speed: int = 1) -> void:
	if not is_host or sim == null or not sim.call("is_initialized"):
		return
	mp_in_match = true
	mp_random_seed = seed_val
	mp_match_id = (int(Time.get_unix_time_from_system()) ^ (randi() << 1)) & 0x7FFFFFFF
	if mp_match_id <= 0:
		mp_match_id = 1001
	mp_barrier_target_speed = clampi(target_speed, 1, 5)
	mp_waiting_ready_peers.clear()
	mp_peer_snapshot_hashes.clear()
	mp_peer_pending_reliable_tail.clear()
	_host_peer_ch1_outbox.clear()
	_host_peer_hash_mismatch_retries.clear()
	_host_peer_tail_resync_retries.clear()
	_host_coalesce_deadline_ms = 0
	_host_coalesce_broadcast = false
	_host_coalesce_peers.clear()
	_net_beacon_last_tick = int(sim.call("get_sim_tick"))
	_net_send_timer = 0.0
	sim.call("reset_network_delta_trackers")
	sync_co_op_members_to_sim()

	var snap_tick: int = int(sim.call("get_sim_tick"))
	var snap_hash: int = int(sim.call("compute_state_hash"))
	var snap_res: Dictionary = _host_serialize_mp_snapshot()
	var snap_bytes: PackedByteArray = snap_res["bytes"]
	var raw_b: int = int(snap_res["raw_bytes"])
	var comp_b: int = int(snap_res["compressed_bytes"])
	var ser_ms: float = float(snap_res["ser_ms"])
	var reason_str := "Загрузка сохранения" if mp_from_save else "Вход в партию"

	var remote_peers: Array[int] = []
	for pid_k in mp_players.keys():
		var pid := int(pid_k)
		if pid > 0:
			remote_peers.append(pid)

	if remote_peers.is_empty():
		mp_manifest = _host_build_match_manifest(false, snap_tick, 0, _host_sync_generation, reason_str, raw_b, comp_b)
		game_speed = mp_barrier_target_speed
		_set_net_state(NetState.IN_GAME, "В игре (Хост)")
		return

	_host_sync_generation += 1
	var gen := _host_sync_generation
	_host_snapshots_dispatched += 1
	mp_sync_reason = reason_str
	mp_last_snapshot_diag = {
		"caller_reason": reason_str,
		"sync_gen": gen,
		"raw_bytes": raw_b,
		"compressed_bytes": comp_b,
		"ser_ms": ser_ms,
		"transfer_ms": 0,
		"apply_ms": 0.0,
		"omitted_static_geo": bool(snap_res["omitted_static_geo"]),
	}
	print("[Pixel-War SYNC] host_begin reason=%s gen=%d peers=%d raw=%d comp=%d ser_ms=%.1f" % [
		reason_str, gen, remote_peers.size(), raw_b, comp_b, ser_ms
	])

	# Pause host simulation at READY_BARRIER until all lobby clients verify snapshot & state_hash!
	game_speed = 0
	mp_barrier_start_ms = Time.get_ticks_msec()
	_set_net_state(NetState.READY_BARRIER, "Ожидание синхронизации игроков (%s)..." % reason_str)

	for pid in remote_peers:
		mp_waiting_ready_peers[pid] = true
		_host_peer_sync_gen[pid] = gen
		mp_peer_snapshot_hashes[pid] = {"tick": snap_tick, "hash": snap_hash, "gen": gen}
		if net != null:
			net.call("set_peer_delta_ready", pid, false)
			var tid: int = int(net.call("start_snapshot_transfer_to_peer_ex", pid, mp_match_id, snap_tick, gen, snap_bytes)) if net.has_method("start_snapshot_transfer_to_peer_ex") else int(net.call("start_snapshot_transfer_to_peer", pid, mp_match_id, snap_tick, snap_bytes))
			var mf := _host_build_match_manifest(false, snap_tick, tid, gen, reason_str, raw_b, comp_b)
			mp_manifest = mf
			net.call("send_lobby_packet_to_peer", pid, 23, JSON.stringify(mf).to_utf8_buffer())
	if net != null:
		net.call("flush_network")


func _host_start_peer_snapshot_sync(peer_id: int, is_reconnect: bool, reason: String = "") -> void:
	if not is_host or sim == null or net == null or not sim.call("is_initialized"):
		return
	var reason_str := reason if reason != "" else ("Переподключение к партии" if is_reconnect else "Вход в партию")
	# Clear any stale pre-snapshot Ch 1 outbox queued specifically for THIS peer so ZERO pre-snapshot diffs/beacons can leak!
	_host_peer_ch1_outbox.erase(peer_id)

	# Flush pending diffs ONLY to OTHER already-ready peers FIRST so tail capture for peer_id starts cleanly at cur_tick!
	var cur_tick: int = int(sim.call("get_sim_tick"))
	if net_state == NetState.IN_GAME:
		var other_ready: PackedInt32Array = net.call("get_delta_ready_peers")
		var pre_pkts: Array = sim.call("pop_reliable_sync_packets", true)
		for rp in pre_pkts:
			var pb: PackedByteArray = rp
			if pb.size() > 0:
				for oi in range(other_ready.size()):
					var opid := int(other_ready[oi])
					if opid != peer_id:
						_host_enqueue_peer_ch1(opid, 2, pb)
				for spid_k in mp_peer_pending_reliable_tail.keys():
					var spid := int(spid_k)
					if spid != peer_id and not bool(net.call("is_peer_delta_ready", spid)):
						var arr: Array = mp_peer_pending_reliable_tail[spid]
						if arr.size() < 4096:
							arr.append(pb)
		_host_drain_ch1_outbox(false)

	var snap_hash: int = int(sim.call("compute_state_hash"))
	var snap_res: Dictionary = _host_serialize_mp_snapshot()
	var snap_bytes: PackedByteArray = snap_res["bytes"]
	if snap_bytes.is_empty():
		return
	var raw_b: int = int(snap_res["raw_bytes"])
	var comp_b: int = int(snap_res["compressed_bytes"])
	var ser_ms: float = float(snap_res["ser_ms"])
	_host_sync_generation += 1
	var gen := _host_sync_generation
	_host_snapshots_dispatched += 1
	_host_midmatch_resync_dispatched += 1
	_host_peer_sync_gen[peer_id] = gen
	mp_last_snapshot_diag = {
		"caller_reason": reason_str,
		"sync_gen": gen,
		"raw_bytes": raw_b,
		"compressed_bytes": comp_b,
		"ser_ms": ser_ms,
		"transfer_ms": 0,
		"apply_ms": 0.0,
		"omitted_static_geo": bool(snap_res["omitted_static_geo"]),
	}
	print("[Pixel-War SYNC] host_peer_tx peer=%d reason=%s gen=%d raw=%d comp=%d ser_ms=%.1f" % [
		peer_id, reason_str, gen, raw_b, comp_b, ser_ms
	])

	net.call("set_peer_delta_ready", peer_id, false)
	if sim.has_method("clear_peer_sync_state"):
		sim.call("clear_peer_sync_state", peer_id)
	_net_peer_ch2_timers.erase(peer_id)
	_net_peer_ch2_urgent.erase(peer_id)
	mp_peer_snapshot_hashes[peer_id] = {"tick": cur_tick, "hash": snap_hash, "gen": gen}
	mp_peer_pending_reliable_tail[peer_id] = []
	var tid: int = int(net.call("start_snapshot_transfer_to_peer_ex", peer_id, mp_match_id, cur_tick, gen, snap_bytes)) if net.has_method("start_snapshot_transfer_to_peer_ex") else int(net.call("start_snapshot_transfer_to_peer", peer_id, mp_match_id, cur_tick, snap_bytes))
	var mf := _host_build_match_manifest(is_reconnect, cur_tick, tid, gen, reason_str, raw_b, comp_b)
	net.call("send_lobby_packet_to_peer", peer_id, 23, JSON.stringify(mf).to_utf8_buffer())
	net.call("flush_network")


func host_schedule_coalesced_resync(peer_id: int = 0, reason: String = "Аварийная синхронизация", immediate: bool = false) -> void:
	if not is_host or sim == null or net == null or not net.call("is_server_running") or not sim.call("is_initialized"):
		return
	_host_resync_requests_received += 1
	var clean_reason := reason if reason != "" else "Аварийная синхронизация"
	if peer_id <= 0:
		_host_coalesce_broadcast = true
	else:
		_host_coalesce_peers[peer_id] = clean_reason
	_host_coalesce_reason = clean_reason
	if immediate:
		_host_coalesce_deadline_ms = 0
		_host_execute_coalesced_resync()
	elif _host_coalesce_deadline_ms == 0:
		_host_coalesce_deadline_ms = Time.get_ticks_msec() + RESYNC_COALESCE_WINDOW_MS


func _host_execute_coalesced_resync() -> void:
	_host_coalesce_deadline_ms = 0
	var do_broadcast := _host_coalesce_broadcast
	var peer_reasons: Dictionary = _host_coalesce_peers.duplicate()
	var shared_reason := _host_coalesce_reason if _host_coalesce_reason != "" else "Аварийная синхронизация"
	_host_coalesce_broadcast = false
	_host_coalesce_peers.clear()
	_host_coalesce_reason = ""
	if not is_host or sim == null or net == null or not net.call("is_server_running") or not sim.call("is_initialized"):
		return

	var target_peers: Array[int] = []
	var all_remote: Array[int] = []
	for pid_k in mp_players.keys():
		var pid := int(pid_k)
		if pid > 0:
			all_remote.append(pid)
			if do_broadcast or peer_reasons.has(pid):
				target_peers.append(pid)
	if target_peers.is_empty():
		return

	var cur_tick: int = int(sim.call("get_sim_tick"))
	if net_state == NetState.IN_GAME:
		var pre_pkts: Array = sim.call("pop_reliable_sync_packets", true)
		if target_peers.size() < all_remote.size():
			# Deliver pending diffs to non-target ready peers so they never miss a tick!
			var ready_peers: PackedInt32Array = net.call("get_delta_ready_peers")
			for rp in pre_pkts:
				var pb: PackedByteArray = rp
				if pb.size() <= 0:
					continue
				for oi in range(ready_peers.size()):
					var opid := int(ready_peers[oi])
					if not target_peers.has(opid):
						_host_enqueue_peer_ch1(opid, 2, pb)
				for spid_k in mp_peer_pending_reliable_tail.keys():
					var spid := int(spid_k)
					if not target_peers.has(spid) and not bool(net.call("is_peer_delta_ready", spid)):
						var arr: Array = mp_peer_pending_reliable_tail[spid]
						if arr.size() < 4096:
							arr.append(pb)
			_host_drain_ch1_outbox(false)

	var snap_hash: int = int(sim.call("compute_state_hash"))
	var snap_res: Dictionary = _host_serialize_mp_snapshot()
	var snap_bytes: PackedByteArray = snap_res["bytes"]
	if snap_bytes.is_empty():
		return
	var raw_b: int = int(snap_res["raw_bytes"])
	var comp_b: int = int(snap_res["compressed_bytes"])
	var ser_ms: float = float(snap_res["ser_ms"])
	_host_sync_generation += 1
	var gen := _host_sync_generation
	_host_snapshots_dispatched += 1
	_host_midmatch_resync_dispatched += 1
	mp_last_snapshot_diag = {
		"caller_reason": shared_reason,
		"sync_gen": gen,
		"raw_bytes": raw_b,
		"compressed_bytes": comp_b,
		"ser_ms": ser_ms,
		"transfer_ms": 0,
		"apply_ms": 0.0,
		"omitted_static_geo": bool(snap_res["omitted_static_geo"]),
	}
	print("[Pixel-War SYNC] host_coalesced_tx reason=%s gen=%d peers=%d raw=%d comp=%d ser_ms=%.1f" % [
		shared_reason, gen, target_peers.size(), raw_b, comp_b, ser_ms
	])

	for pid in target_peers:
		var p_reason := str(peer_reasons.get(pid, shared_reason))
		_host_peer_ch1_outbox.erase(pid)
		_host_peer_hash_mismatch_retries[pid] = 0
		_host_peer_tail_resync_retries[pid] = 0
		_host_peer_sync_gen[pid] = gen
		net.call("set_peer_delta_ready", pid, false)
		if sim.has_method("clear_peer_sync_state"):
			sim.call("clear_peer_sync_state", pid)
		_net_peer_ch2_timers.erase(pid)
		_net_peer_ch2_urgent.erase(pid)
		mp_peer_snapshot_hashes[pid] = {"tick": cur_tick, "hash": snap_hash, "gen": gen}
		mp_peer_pending_reliable_tail[pid] = []
		var tid: int = int(net.call("start_snapshot_transfer_to_peer_ex", pid, mp_match_id, cur_tick, gen, snap_bytes)) if net.has_method("start_snapshot_transfer_to_peer_ex") else int(net.call("start_snapshot_transfer_to_peer", pid, mp_match_id, cur_tick, snap_bytes))
		var mf := _host_build_match_manifest(true, cur_tick, tid, gen, p_reason, raw_b, comp_b)
		net.call("send_lobby_packet_to_peer", pid, 23, JSON.stringify(mf).to_utf8_buffer())
	net.call("flush_network")


func host_broadcast_paced_resync(reason: String = "Принудительная синхронизация") -> void:
	host_schedule_coalesced_resync(0, reason, false)


func _host_handle_resync_request(peer_id: int, payload: PackedByteArray) -> void:
	if not is_host or sim == null or not sim.call("is_initialized"):
		return
	var reason := "Запрос клиента"
	var urgent := false
	if payload.size() > 0:
		var p = JSON.parse_string(payload.get_string_from_utf8())
		if p is Dictionary:
			reason = str(p.get("reason", reason))
			urgent = bool(p.get("urgent", false))
	notification_received.emit("network", "Повторная синхронизация игрока #%d (%s)..." % [peer_id, reason])
	# Route through coalescing debounce so bursts within 200ms collapse into ONE snapshot and supersede old transfers cleanly!
	host_schedule_coalesced_resync(peer_id, reason, urgent)


func _host_handle_client_ready(peer_id: int, rd: Dictionary) -> void:
	if not is_host or net == null:
		return
	var cli_mid := int(rd.get("match_id", 0))
	var cli_tick := int(rd.get("loaded_tick", -1))
	var cli_hash := str(rd.get("state_hash", "0"))
	var cli_gen := int(rd.get("sync_gen", 0))
	var is_reconn := bool(rd.get("is_reconnect", false))
	if cli_mid != mp_match_id:
		return

	var exp_gen := int(_host_peer_sync_gen.get(peer_id, 0))
	if exp_gen > 0 and cli_gen > 0 and cli_gen < exp_gen:
		return # Stale CLIENT_READY from cancelled/superseded generation — silently drop!

	var exp: Dictionary = mp_peer_snapshot_hashes.get(peer_id, {})
	if not exp.is_empty():
		var exp_hash := str(int(exp.get("hash", 0)))
		if cli_hash != exp_hash:
			var retries := int(_host_peer_hash_mismatch_retries.get(peer_id, 0))
			if retries < 1:
				_host_peer_hash_mismatch_retries[peer_id] = retries + 1
				push_warning("[Pixel-War MP] Peer #%d snapshot hash mismatch (host=%s cli=%s at tick %d) -> single retry" % [peer_id, exp_hash, cli_hash, cli_tick])
				_host_start_peer_snapshot_sync(peer_id, is_reconn, "Восстановление рассинхрона: снимок")
				return
			push_warning("[Pixel-War MP] Peer #%d snapshot hash still differed after retry (host=%s cli=%s) -> admitting peer to prevent infinite loop" % [peer_id, exp_hash, cli_hash])
	_host_peer_hash_mismatch_retries.erase(peer_id)
	mp_peer_snapshot_hashes.erase(peer_id)

	if mp_waiting_ready_peers.has(peer_id):
		mp_waiting_ready_peers.erase(peer_id)
		if mp_waiting_ready_peers.is_empty():
			_host_release_ready_barrier()
		return

	# Mid-match reconnect / resync ACK: pace reliable tail on peer's isolated Ch 1 outbox (ZERO single-frame VPN burst!)
	_host_peer_ch1_outbox[peer_id] = []
	if mp_peer_pending_reliable_tail.has(peer_id):
		var tail: Array = mp_peer_pending_reliable_tail[peer_id]
		mp_peer_pending_reliable_tail.erase(peer_id)
		if tail.size() >= 4096:
			var tretries := int(_host_peer_tail_resync_retries.get(peer_id, 0))
			if tretries < 1:
				_host_peer_tail_resync_retries[peer_id] = tretries + 1
				_host_start_peer_snapshot_sync(peer_id, true, "Восстановление очереди синхронизации")
				return
		for pb in tail:
			_host_enqueue_peer_ch1(peer_id, 2, pb)
	_host_peer_tail_resync_retries.erase(peer_id)

	var go_pkt := {
		"match_id": mp_match_id,
		"sim_tick": int(sim.call("get_sim_tick")) if sim != null else 0,
		"game_speed": game_speed,
		"is_reconnect": true,
		"sync_gen": exp_gen,
	}
	# Enqueue PKT_MATCH_GO strictly AFTER the tail inside peer's isolated Ch 1 FIFO so client enters IN_GAME right after tail applies!
	_host_enqueue_peer_ch1(peer_id, 27, JSON.stringify(go_pkt).to_utf8_buffer())
	net.call("set_peer_delta_ready", peer_id, true)
	_host_drain_ch1_outbox(false, peer_id)
	net.call("flush_network")


func _host_release_ready_barrier() -> void:
	if not is_host or net == null:
		return
	game_speed = mp_barrier_target_speed
	_set_net_state(NetState.IN_GAME, "В игре (Хост)")
	var go_pkt := {
		"match_id": mp_match_id,
		"sim_tick": int(sim.call("get_sim_tick")) if sim != null else 0,
		"game_speed": game_speed,
		"is_reconnect": false,
		"sync_gen": _host_sync_generation,
	}
	var go_raw := JSON.stringify(go_pkt).to_utf8_buffer()
	for pid_k in mp_players.keys():
		var pid := int(pid_k)
		if pid > 0:
			net.call("set_peer_delta_ready", pid, true)
			net.call("send_reliable_state_to_peer", pid, 27, go_raw)
	net.call("flush_network")
	mp_speed_changed.emit(game_speed, player_nickname)
	mp_sync_progress.emit(100.0, "Все игроки синхронизированы")
	notification_received.emit("network", "Все игроки синхронизированы — партия запущена!")


func _client_handle_match_manifest(mf: Dictionary) -> void:
	# 1. Strict client-side verification (NEVER silently launch a local fallback world!)
	var srv_proto := int(mf.get("protocol_version", -1))
	var srv_build := str(mf.get("core_build_hash", ""))
	var srv_map_cs := str(mf.get("map_checksum", "0"))
	var loc_proto := get_local_protocol_version()
	var loc_build := get_local_core_build_hash()
	if srv_proto != loc_proto:
		_client_abort_sync("Несовместимая версия протокола (сервер: v%d, клиент: v%d)." % [srv_proto, loc_proto])
		return
	if srv_build == "" or srv_build != loc_build:
		_client_abort_sync("Несовместимая сборка ядра libpixelwar_core (сервер: %s, клиент: %s)." % [srv_build, loc_build])
		return
	var loc_map_cs := str(get_local_map_checksum())
	var srv_from_save := bool(mf.get("from_save", false)) or bool(mf.get("is_custom_map", false))
	if not srv_from_save and srv_map_cs != "0" and loc_map_cs != "0" and srv_map_cs != loc_map_cs:
		_client_abort_sync("Контрольная сумма карты не совпадает с сервером.")
		return

	# 2. Monotonic sync_generation filter: silently ignore superseded manifests and immediately discard stale C++ RX chunks!
	var mf_gen := int(mf.get("sync_gen", 0))
	if mf_gen > 0 and mf_gen < _client_sync_gen:
		return
	if mf_gen > _client_sync_gen:
		_client_sync_gen = mf_gen
		if net != null and net.has_method("set_client_min_sync_gen"):
			net.call("set_client_min_sync_gen", mf_gen)
		if _pending_snapshot_gen > 0 and _pending_snapshot_gen < mf_gen:
			_pending_snapshot_bytes = PackedByteArray()
			_pending_snapshot_tick = 0
			_pending_snapshot_gen = 0
			_pending_snapshot_transfer_ms = 0

	mp_manifest = mf
	mp_match_id = int(mf.get("match_id", 0))
	mp_random_seed = int(mf.get("world_seed", mp_random_seed))
	mp_from_save = bool(mf.get("from_save", false))
	mp_save_name = str(mf.get("save_name", ""))
	mp_is_custom_map = bool(mf.get("is_custom_map", false))
	dynamic_world_mode = bool(mf.get("dynamic_world_mode", dynamic_world_mode))
	if mf.has("sandbox_config") and mf["sandbox_config"] is Dictionary:
		sandbox_config = (mf["sandbox_config"] as Dictionary).duplicate(true)
	else:
		sandbox_config = default_sandbox_config()
	difficulty = int(mf.get("difficulty", 1))
	game_speed = int(mf.get("game_speed", 1))
	mp_in_match = true
	var is_reconn := bool(mf.get("is_reconnect", false))
	var reason_str := str(mf.get("sync_reason", ""))
	if reason_str == "":
		reason_str = "Загрузка сохранения" if mp_from_save else ("Переподключение к партии" if is_reconn else "Вход в партию")
	mp_sync_reason = reason_str
	if _client_joined_once:
		mp_full_resync_count += 1

	# Strictly lock country_id from authoritative MatchManifest player_slots!
	if mf.has("players"):
		_client_apply_roster_state(mf)
	var manifest_hcids := PackedInt32Array()
	for sl in mf.get("player_slots", []):
		if sl is Dictionary:
			var sl_tok := str(sl.get("token", ""))
			var sl_pid := int(sl.get("peer_id", -1))
			var sl_cid := int(sl.get("country_id", 0))
			if sl_cid > 0 and str(sl.get("role", "")) != "spectator" and not manifest_hcids.has(sl_cid):
				manifest_hcids.append(sl_cid)
			if (sl_tok != "" and sl_tok == player_token) or (sl_pid == my_peer_id and my_peer_id > 0):
				if sl_cid > 0:
					player_country_id = sl_cid
	if sim != null and not manifest_hcids.is_empty() and sim.has_method("set_human_countries"):
		sim.call("set_human_countries", manifest_hcids)

	_pending_manifest_for_snapshot = mf
	_last_sync_progress_emit = -1.0
	_client_sync_last_prog_ms = Time.get_ticks_msec()
	_client_sync_last_prog_val = 0.0
	_client_desync_streak = 0
	mp_sync_status = "Синхронизация..."
	_set_net_state(NetState.RECONNECTING if is_reconn else NetState.LOADING_SNAPSHOT, reason_str)
	mp_sync_progress.emit(0.0, "%s: ожидание снимка..." % reason_str)

	# Notify lobby/UI that match start is underway (NEVER runs local load_baked_world!)
	lobby_match_started.emit(mf)

	# Handle out-of-order arrival if snapshot for this generation completed before manifest arrived
	if _pending_snapshot_bytes.size() > 0:
		if _pending_snapshot_gen == 0 or _pending_snapshot_gen >= _client_sync_gen:
			var sb := _pending_snapshot_bytes
			var st := _pending_snapshot_tick
			var sg := _pending_snapshot_gen
			var tms := _pending_snapshot_transfer_ms
			_pending_snapshot_bytes = PackedByteArray()
			_pending_snapshot_tick = 0
			_pending_snapshot_gen = 0
			_pending_snapshot_transfer_ms = 0
			_client_apply_verified_snapshot(sb, st, sg, tms)


func _client_handle_snapshot_ready(snapshot_bytes: PackedByteArray, snap_tick: int, snap_gen: int = 0, transfer_ms: int = 0) -> void:
	if snapshot_bytes.is_empty():
		return
	if snap_gen > 0 and snap_gen < _client_sync_gen:
		return # Stale superseded transfer — drop silently!
	if snap_gen > _client_sync_gen:
		_client_sync_gen = snap_gen
		if net != null and net.has_method("set_client_min_sync_gen"):
			net.call("set_client_min_sync_gen", snap_gen)
	if _pending_manifest_for_snapshot.is_empty() and mp_manifest.is_empty():
		# Buffer until MatchManifest arrives on Ch 0 (eliminates cross-channel arrival race!)
		_pending_snapshot_bytes = snapshot_bytes
		_pending_snapshot_tick = snap_tick
		_pending_snapshot_gen = snap_gen
		_pending_snapshot_transfer_ms = transfer_ms
		return
	_client_apply_verified_snapshot(snapshot_bytes, snap_tick, snap_gen, transfer_ms)


func _client_apply_verified_snapshot(snapshot_bytes: PackedByteArray, snap_tick: int, snap_gen: int = 0, transfer_ms: int = 0) -> void:
	if sim == null:
		return
	var mf: Dictionary = _pending_manifest_for_snapshot if not _pending_manifest_for_snapshot.is_empty() else mp_manifest
	var t0_apply_us := Time.get_ticks_usec()
	var ok_load := false
	if sim.has_method("deserialize_net_snapshot_bytes"):
		ok_load = bool(sim.call("deserialize_net_snapshot_bytes", snapshot_bytes, MAP_REGIONS_PNG, MAP_TERRAIN_PNG))
	else:
		ok_load = bool(sim.call("deserialize_world_bytes", snapshot_bytes))
	var apply_ms := float(Time.get_ticks_usec() - t0_apply_us) / 1000.0
	if not ok_load:
		_client_abort_sync("Не удалось распаковать снимок мира от сервера.")
		return

	var raw_b: int = int(mf.get("raw_bytes", 0))
	var comp_b: int = snapshot_bytes.size()
	var omitted_geo: bool = false
	if sim.has_method("get_last_snapshot_metrics"):
		var met: Dictionary = sim.call("get_last_snapshot_metrics")
		if int(met.get("raw_bytes", 0)) > 0:
			raw_b = int(met.get("raw_bytes", 0))
		if int(met.get("compressed_bytes", 0)) > 0:
			comp_b = int(met.get("compressed_bytes", comp_b))
		omitted_geo = bool(met.get("omitted_static_geo", false))
	var eff_gen := snap_gen if snap_gen > 0 else _client_sync_gen
	var reason_str := mp_sync_reason if mp_sync_reason != "" else str(mf.get("sync_reason", "Синхронизация"))
	mp_total_snapshots_applied += 1
	mp_last_snapshot_diag = {
		"caller_reason": reason_str,
		"sync_gen": eff_gen,
		"raw_bytes": raw_b,
		"compressed_bytes": comp_b,
		"transfer_ms": transfer_ms,
		"apply_ms": apply_ms,
		"omitted_static_geo": omitted_geo,
	}
	print("[Pixel-War SYNC] client_apply reason=%s gen=%d raw=%d comp=%d transfer_ms=%d apply_ms=%.1f" % [
		reason_str, eff_gen, raw_b, comp_b, transfer_ms, apply_ms
	])

	# Verify exact map checksum after deserialization
	var srv_map_cs := str(mf.get("map_checksum", "0"))
	var actual_map_cs := str(int(sim.call("get_map_checksum")))
	if srv_map_cs != "0" and actual_map_cs != srv_map_cs:
		_client_abort_sync("Несовпадение контрольной суммы карты после загрузки снимка.")
		return

	# Preserve EXACT RNG state & active_random_seed deserialized from snapshot (NEVER reset rng to tick 0!)
	if sim.has_method("get_random_seed"):
		mp_random_seed = int(sim.call("get_random_seed"))
	if sim.has_method("get_sandbox_settings"):
		sandbox_config = sim.call("get_sandbox_settings")
	sim.call("set_human_country", player_country_id)
	sync_co_op_members_to_sim()

	var loaded_tick := int(sim.call("get_sim_tick"))
	var state_hash := int(sim.call("compute_state_hash"))
	mp_last_host_tick = maxi(loaded_tick, snap_tick)
	mp_sync_status = "Синхронно"
	mp_last_desync_subsystem = ""
	var is_reconn := bool(mf.get("is_reconnect", false))
	_pending_manifest_for_snapshot.clear()

	_set_net_state(NetState.READY_BARRIER, "Подтверждение готовности...")
	mp_sync_progress.emit(100.0, "Мир загружен, ожидание старта хоста...")

	var ready_pkt := {
		"match_id": mp_match_id,
		"loaded_tick": loaded_tick,
		"state_hash": str(state_hash),
		"is_reconnect": is_reconn,
		"sync_gen": eff_gen,
	}
	if net != null:
		net.call("send_lobby_packet_to_server", 26, JSON.stringify(ready_pkt).to_utf8_buffer())


func _client_handle_match_go(go_pkt: Dictionary) -> void:
	if int(go_pkt.get("match_id", 0)) != mp_match_id:
		return
	var go_gen := int(go_pkt.get("sync_gen", 0))
	if go_gen > 0 and go_gen < _client_sync_gen:
		return # Stale MATCH_GO from older superseded generation!
	game_speed = clampi(int(go_pkt.get("game_speed", 1)), 0, 5)
	if sim != null and sim.has_method("set_client_game_speed"):
		sim.call("set_client_game_speed", game_speed)
	mp_last_host_tick = maxi(mp_last_host_tick, int(go_pkt.get("sim_tick", 0)))
	mp_sync_status = "Синхронно"
	_client_sync_entered_game_ms = Time.get_ticks_msec()
	_client_sync_last_prog_ms = 0
	_client_sync_stall_retries = 0
	_client_desync_streak = 0
	_client_joined_once = true
	mp_world_ready_pending = true
	_set_net_state(NetState.IN_GAME, "В игре (Синхронно)")
	country_context_changed.emit(player_country_id)
	mp_speed_changed.emit(game_speed, "Сервер")
	mp_match_ready_to_enter.emit(mp_manifest)
	notification_received.emit("network", "Синхронизация мира с хостом завершена (тик %d)" % mp_last_host_tick)
	state_updated.emit()


func _client_handle_sync_beacon(bc: Dictionary) -> void:
	if sim == null or not sim.call("is_initialized") or net_state != NetState.IN_GAME:
		return
	if int(bc.get("match_id", 0)) != mp_match_id:
		return
	var host_tick := int(bc.get("sim_tick", 0))
	var loc: Dictionary = sim.call("compute_subsystem_hashes")
	var loc_tick := int(loc.get("sim_tick", 0))
	# Ignore stale beacons from ticks older than our loaded/applied snapshot or during initial 4s post-sync settle window!
	if host_tick < loc_tick:
		return
	if _client_sync_entered_game_ms > 0 and (Time.get_ticks_msec() - _client_sync_entered_game_ms) < 4000:
		mp_last_host_tick = maxi(mp_last_host_tick, host_tick)
		return
	mp_last_host_tick = maxi(mp_last_host_tick, host_tick)
	var host_hash_s := str(bc.get("state_hash", "0"))
	var loc_hash_s := str(int(loc.get("state_hash", 0)))

	if host_hash_s == loc_hash_s:
		mp_sync_status = "Синхронно"
		mp_last_desync_subsystem = ""
		_client_desync_streak = 0
		mp_quiet_desync_mode = false
		mp_sync_beacon_matches += 1
		return

	# Identify exact first diverging subsystem!
	var bad_sub := "общее состояние"
	if str(bc.get("map_hash", "0")) != str(int(loc.get("map_hash", 0))):
		bad_sub = "карта"
	elif str(bc.get("units_hash", "0")) != str(int(loc.get("units_hash", 0))):
		bad_sub = "юниты"
	elif str(bc.get("eco_hash", "0")) != str(int(loc.get("eco_hash", 0))):
		bad_sub = "экономика"
	elif str(bc.get("diplo_hash", "0")) != str(int(loc.get("diplo_hash", 0))):
		bad_sub = "дипломатия"
	elif str(bc.get("rng_hash", "0")) != str(int(loc.get("rng_hash", 0))):
		bad_sub = "RNG/часы"

	_client_desync_streak += 1
	mp_sync_status = "Проверка синхр. (%s)" % bad_sub
	mp_last_desync_subsystem = bad_sub
	# Require 2 consecutive diverging SyncBeacons before triggering full snapshot resync (eliminates transient 1-tick resync loops!)
	if _client_desync_streak < 2:
		return
	_client_desync_streak = 0
	var now_cb := Time.get_ticks_msec()
	if _auto_resync_window_start_ms == 0 or (now_cb - _auto_resync_window_start_ms) > 300000:
		_auto_resync_window_start_ms = now_cb
		_auto_resync_in_window = 0
	if _auto_resync_in_window >= 2:
		# Circuit breaker: NEVER freeze gameplay in an infinite blocking sync loop! Switch to quiet diagnostics + manual button in NetDiagPanel.
		mp_quiet_desync_mode = true
		mp_sync_status = "Фоновый контроль (%s)" % bad_sub
		push_warning("[Pixel-War MP CIRCUIT BREAKER] Quiet diag mode active: tick(host=%d, cli=%d) subsystem=%s" % [host_tick, loc_tick, bad_sub])
		mp_desync_detected.emit(bad_sub, int(host_hash_s), int(loc_hash_s))
		return
	_auto_resync_in_window += 1
	mp_sync_status = "Рассинхрон (%s)" % bad_sub
	push_warning("[Pixel-War MP DESYNC] tick(host=%d, cli=%d) subsystem=%s host_hash=%s local_hash=%s" % [
		host_tick, loc_tick, bad_sub, host_hash_s, loc_hash_s
	])
	mp_desync_detected.emit(bad_sub, int(host_hash_s), int(loc_hash_s))
	request_manual_resync("Восстановление рассинхрона: %s" % bad_sub, true)


func _client_handle_cmd_ack(ca: Dictionary) -> void:
	if int(ca.get("match_id", 0)) != mp_match_id:
		return
	var seq := int(ca.get("cmd_seq", 0))
	if _pending_cmd_times.has(seq):
		var rtt: int = maxi(0, Time.get_ticks_msec() - int(_pending_cmd_times[seq]))
		_pending_cmd_times.erase(seq)
		mp_last_cmd_rtt_ms = rtt
		mp_cmd_acked.emit(seq, rtt)
	mp_last_host_tick = maxi(mp_last_host_tick, int(ca.get("sim_tick", 0)))
	if ca.has("fb") and ca["fb"] is Dictionary:
		_dispatch_cmd_feedback(ca["fb"])


func _dispatch_cmd_feedback(fb: Dictionary) -> void:
	var kind := str(fb.get("kind", ""))
	var ok := bool(fb.get("ok", false))
	var msg := str(fb.get("msg", ""))
	match kind:
		"train":
			train_unit_feedback.emit(ok, msg, float(fb.get("x", 0.0)), float(fb.get("y", 0.0)), bool(fb.get("queued", false)))
			if not ok and msg != "":
				notification_received.emit("info_toast", msg)
		"diplo":
			diplo_action_feedback.emit(ok, msg, str(fb.get("dtype", "")), int(fb.get("tid", 0)))
			if msg != "":
				notification_received.emit("diplomacy" if ok else "info_toast", msg)
		"geo":
			geo_action_feedback.emit(ok, msg)
			if msg != "":
				notification_received.emit("diplomacy" if ok else "info_toast", msg)
		"un":
			un_action_feedback.emit(ok, msg)
			if msg != "":
				notification_received.emit("diplomacy" if ok else "info_toast", msg)
		"transfer":
			transfer_action_feedback.emit(ok, msg, int(fb.get("offer_id", 0)), bool(fb.get("pending", false)))
			if msg != "":
				notification_received.emit("diplomacy" if ok else "info_toast", msg)
		"territory_deal":
			territory_deal_resolved.emit(ok, msg)
			if msg != "":
				notification_received.emit("diplomacy" if ok else "info_toast", msg)


func request_manual_resync(reason: String = "Ручная синхронизация", is_auto: bool = false) -> void:
	if not is_multiplayer or is_host or net == null or not net.call("is_client_connected"):
		return
	var now_ms := Time.get_ticks_msec()
	if not is_auto:
		# Manual sync button resets circuit breaker & bypasses cooldown!
		_auto_resync_in_window = 0
		_auto_resync_window_start_ms = now_ms
		mp_quiet_desync_mode = false
		_resync_cooldown_until_ms = 0
	elif now_ms < _resync_cooldown_until_ms:
		return
	# Exponential backoff cooldown (10s -> 25s -> 60s) prevents automatic resync storms!
	var backoff_ms := 10000 if mp_resync_count == 0 else (25000 if mp_resync_count == 1 else 60000)
	_resync_cooldown_until_ms = now_ms + backoff_ms
	mp_resync_count += 1
	_client_sync_last_prog_ms = now_ms
	_client_sync_last_prog_val = 0.0
	_client_sync_stall_retries = 0
	mp_sync_reason = reason
	mp_sync_status = "Синхронизация..."
	_set_net_state(NetState.RECONNECTING, reason)
	var req := {"match_id": mp_match_id, "reason": reason, "urgent": false}
	net.call("send_lobby_packet_to_server", 4, JSON.stringify(req).to_utf8_buffer())
	notification_received.emit("network", "Запрошена повторная синхронизация с хостом (%s)..." % reason)


func _client_abort_sync(reason: String) -> void:
	push_warning("[Pixel-War MP ABORT] " + reason)
	reset_multiplayer_session()
	handshake_rejected.emit(reason)
	mp_sync_failed.emit(reason)


func _is_nick_taken(nick: String, ignore_peer: int) -> bool:
	for k in mp_players.keys():
		if int(k) == ignore_peer:
			continue
		if str(mp_players[k].get("name", "")).to_lower() == nick.to_lower():
			return true
	return false


func _client_handle_handshake_ack(ack: Dictionary) -> void:
	if bool(ack.get("ok", false)):
		var srv_proto := int(ack.get("protocol_version", get_local_protocol_version()))
		var srv_build := str(ack.get("core_build_hash", get_local_core_build_hash()))
		if srv_proto != get_local_protocol_version():
			_client_abort_sync("Несовместимая версия протокола сервера (v%d)." % srv_proto)
			return
		if srv_build != get_local_core_build_hash():
			_client_abort_sync("Несовместимая сборка ядра сервера (%s)." % srv_build)
			return
		my_peer_id = int(ack.get("your_peer_id", 1))
		mp_handshake_done = true
		active_room_name = str(ack.get("room_name", active_room_name))
		var assigned_cid := int(ack.get("assigned_country_id", 0))
		if assigned_cid > 0:
			player_country_id = assigned_cid
		var in_m := bool(ack.get("in_match", false))
		_set_net_state(NetState.RECONNECTING if in_m else NetState.LOBBY,
			"Переподключение к партии..." if in_m else "В лобби комнаты")
		handshake_accepted.emit(my_peer_id, active_room_name, in_m)
	else:
		mp_handshake_done = false
		var reason := str(ack.get("reason", "Подключение отклонено сервером"))
		if net != null:
			net.call("disconnect_all")
		_set_net_state(NetState.OFFLINE, "Отклонено")
		handshake_rejected.emit(reason)
		mp_sync_failed.emit(reason)


func _host_handle_peer_disconnected(peer_id: int) -> void:
	mp_waiting_ready_peers.erase(peer_id)
	mp_peer_snapshot_hashes.erase(peer_id)
	mp_peer_pending_reliable_tail.erase(peer_id)
	_host_peer_ch1_outbox.erase(peer_id)
	_host_peer_hash_mismatch_retries.erase(peer_id)
	_host_peer_tail_resync_retries.erase(peer_id)
	_host_peer_sync_gen.erase(peer_id)
	_host_coalesce_peers.erase(peer_id)
	coop_cursors.erase(peer_id)
	_net_peer_ch2_timers.erase(peer_id)
	_net_peer_ch2_urgent.erase(peer_id)
	if sim != null and sim.has_method("clear_peer_sync_state"):
		sim.call("clear_peer_sync_state", peer_id)
	if net != null:
		net.call("cancel_peer_snapshot_transfer", peer_id)
		net.call("set_peer_delta_ready", peer_id, false)

	if not mp_players.has(peer_id):
		if mp_waiting_ready_peers.is_empty() and net_state == NetState.READY_BARRIER:
			_host_release_ready_barrier()
		return
	var p: Dictionary = mp_players[peer_id]
	var pname := str(p.get("name", "Игрок"))
	var old_cid := int(p.get("country_id", 0))
	var ptok := str(mp_peer_to_token.get(peer_id, ""))
	mp_players.erase(peer_id)
	mp_peer_to_token.erase(peer_id)

	if mp_in_match and ptok != "" and mp_slots_by_token.has(ptok):
		# Mid-match disconnect: KEEP country slot RESERVED by player_token so friend returns straight to their exact country!
		mp_slots_by_token[ptok]["is_connected"] = false
		mp_slots_by_token[ptok]["peer_id"] = -1
		if old_cid > 0 and int(mp_country_owners.get(old_cid, -1)) == peer_id:
			mp_country_owners[old_cid] = -1 # Reserved for disconnected leader
		notification_received.emit("network", "Игрок %s отключился (слот страны сохранён для переподключения)" % pname)
	else:
		# Lobby disconnect: free slot cleanly
		if ptok != "":
			mp_slots_by_token.erase(ptok)
		if old_cid > 0 and int(mp_country_owners.get(old_cid, -1)) == peer_id:
			var promoted := -1
			for k in mp_players.keys():
				var op: Dictionary = mp_players[k]
				if int(op.get("country_id", 0)) == old_cid:
					promoted = int(k)
					op["role"] = "leader"
					break
			if promoted >= 0:
				mp_country_owners[old_cid] = promoted
			else:
				mp_country_owners.erase(old_cid)
		notification_received.emit("network", "Игрок %s покинул комнату" % pname)

	if mp_waiting_ready_peers.is_empty() and net_state == NetState.READY_BARRIER:
		_host_release_ready_barrier()

	if mp_in_match and sim != null and sim.call("is_initialized") and sim.has_method("set_human_countries"):
		sim.call("set_human_countries", get_all_human_country_ids())
	_update_host_beacon_count()
	host_broadcast_roster()


func _host_handle_client_update(peer_id: int, update: Dictionary) -> void:
	if not mp_players.has(peer_id):
		return
	var p: Dictionary = mp_players[peer_id]
	var req_cid := int(update.get("country_id", p.get("country_id", 0)))
	var req_cname := str(update.get("country_name", p.get("country_name", "")))
	var req_ready := bool(update.get("ready", p.get("ready", false)))
	var req_nick := str(update.get("player_name", p.get("name", ""))).strip_edges().replace("|", " ").substr(0, 20)
	if req_nick != "" and not _is_nick_taken(req_nick, peer_id):
		p["name"] = req_nick
	p["ready"] = req_ready

	var cur_cid := int(p.get("country_id", 0))
	if req_cid > 0 and req_cid != cur_cid:
		if not mp_country_owners.has(req_cid):
			_release_player_country_slot(peer_id)
			p["country_id"] = req_cid
			p["country_name"] = req_cname
			p["role"] = "leader"
			mp_country_owners[req_cid] = peer_id
	elif req_cid == cur_cid and req_cname != "":
		p["country_name"] = req_cname

	# Mirror updated lobby choice into persistent token slot
	var ptok := str(mp_peer_to_token.get(peer_id, ""))
	if ptok != "" and mp_slots_by_token.has(ptok):
		mp_slots_by_token[ptok]["country_id"] = int(p.get("country_id", 0))
		mp_slots_by_token[ptok]["country_name"] = str(p.get("country_name", ""))
		mp_slots_by_token[ptok]["role"] = str(p.get("role", "leader"))
		mp_slots_by_token[ptok]["display_name"] = str(p.get("name", "Игрок"))

	host_broadcast_roster()


func _release_player_country_slot(peer_id: int) -> void:
	if not mp_players.has(peer_id):
		return
	var old_cid := int(mp_players[peer_id].get("country_id", 0))
	if old_cid > 0 and int(mp_country_owners.get(old_cid, -1)) == peer_id:
		var promoted := -1
		for k in mp_players.keys():
			if int(k) == peer_id:
				continue
			if int(mp_players[k].get("country_id", 0)) == old_cid:
				promoted = int(k)
				mp_players[k]["role"] = "leader"
				break
		if promoted >= 0:
			mp_country_owners[old_cid] = promoted
		else:
			mp_country_owners.erase(old_cid)


func host_init_lobby_state(room_name: String, password: String, country_id: int, country_name: String, diff_idx: int) -> void:
	active_room_name = room_name
	room_password = password
	difficulty = diff_idx
	is_multiplayer = true
	is_host = true
	mp_in_match = false
	my_peer_id = 0
	mp_handshake_done = true
	player_country_id = country_id
	mp_players.clear()
	mp_country_owners.clear()
	mp_slots_by_token.clear()
	mp_peer_to_token.clear()
	mp_next_slot_id = 1
	mp_waiting_ready_peers.clear()
	mp_peer_snapshot_hashes.clear()
	mp_peer_pending_reliable_tail.clear()
	_host_peer_ch1_outbox.clear()
	_host_peer_hash_mismatch_retries.clear()
	_host_peer_tail_resync_retries.clear()
	coop_cursors.clear()

	mp_slots_by_token[player_token] = {
		"slot_id": 0,
		"peer_id": 0,
		"token": player_token,
		"country_id": country_id,
		"country_name": country_name,
		"role": "leader",
		"display_name": player_nickname,
		"is_connected": true,
		"last_cmd_seq": 0,
	}
	mp_peer_to_token[0] = player_token
	mp_players[0] = {
		"id": 0,
		"slot_id": 0,
		"token": player_token,
		"name": player_nickname,
		"country_id": country_id,
		"country_name": country_name,
		"role": "leader",
		"ready": true,
		"ping_ms": 0,
	}
	mp_country_owners[country_id] = 0
	_set_net_state(NetState.LOBBY, "Лобби (Хост)")


func host_select_country(country_id: int, country_name: String) -> bool:
	if not is_host:
		return false
	if mp_country_owners.has(country_id) and int(mp_country_owners[country_id]) != 0:
		# Country owned by a client -> host must use co-op request too!
		return false
	_release_player_country_slot(0)
	player_country_id = country_id
	mp_players[0]["country_id"] = country_id
	mp_players[0]["country_name"] = country_name
	mp_players[0]["role"] = "leader"
	if mp_slots_by_token.has(player_token):
		mp_slots_by_token[player_token]["country_id"] = country_id
		mp_slots_by_token[player_token]["country_name"] = country_name
		mp_slots_by_token[player_token]["role"] = "leader"
	mp_country_owners[country_id] = 0
	_update_host_beacon_count()
	host_broadcast_roster()
	return true


func _update_host_beacon_count() -> void:
	if not is_host or radmin == null:
		return
	var host_cname := str(mp_players.get(0, {}).get("country_name", "Россия"))
	if radmin.has_method("set_host_meta"):
		radmin.call("set_host_meta", player_nickname, room_password != "")
	radmin.call("update_beacon_info", maxi(1, mp_players.size()), host_cname)


func _serialize_players_list() -> Array:
	var list: Array = []
	var keys := mp_players.keys()
	keys.sort()
	for k in keys:
		var p: Dictionary = mp_players[k]
		list.append({
			"id": int(k),
			"name": str(p.get("name", "Игрок")),
			"country_id": int(p.get("country_id", 0)),
			"country_name": str(p.get("country_name", "")),
			"role": str(p.get("role", "leader")),
			"ready": bool(p.get("ready", false)),
			"ping_ms": int(p.get("ping_ms", 0)),
		})
	return list


func _serialize_country_owners() -> Dictionary:
	var out: Dictionary = {}
	for cid_k in mp_country_owners.keys():
		out[str(cid_k)] = int(mp_country_owners[cid_k])
	return out


func _host_build_roster_state(include_full_save_countries: bool) -> Dictionary:
	var sm_out: Dictionary = {}
	if not mp_lobby_save_meta.is_empty():
		if include_full_save_countries:
			sm_out = mp_lobby_save_meta
		else:
			for k in mp_lobby_save_meta.keys():
				if str(k) != "countries_brief":
					sm_out[k] = mp_lobby_save_meta[k]
	return {
		"room_name": active_room_name,
		"difficulty": difficulty,
		"has_password": room_password != "",
		"in_match": mp_in_match,
		"world_seed": mp_random_seed,
		"dynamic_world_mode": dynamic_world_mode,
		"sandbox_config": sandbox_config.duplicate(true),
		"lobby_save_rev": _mp_lobby_save_rev,
		"lobby_save_full": include_full_save_countries,
		"lobby_save_meta": sm_out,
		"players": _serialize_players_list(),
		"country_owners": _serialize_country_owners(),
	}


func _host_send_roster_to_peer(peer_id: int, include_full_save_countries: bool = true) -> void:
	if not is_host or peer_id <= 0 or net == null or not net.has_method("send_lobby_packet_to_peer"):
		return
	var state := _host_build_roster_state(include_full_save_countries)
	net.call("send_lobby_packet_to_peer", peer_id, 6, JSON.stringify(state).to_utf8_buffer())


func host_broadcast_roster(force_full_save_meta: bool = false) -> void:
	if not is_host:
		return
	sync_co_op_members_to_sim()
	var send_full := force_full_save_meta or (_mp_lobby_save_rev != _mp_last_broadcast_save_rev)
	_mp_last_broadcast_save_rev = _mp_lobby_save_rev
	var state := _host_build_roster_state(send_full)
	if net != null and net.has_method("broadcast_lobby_packet"):
		net.call("broadcast_lobby_packet", 6, JSON.stringify(state).to_utf8_buffer())
	mp_roster_changed.emit()


func host_reassign_player_country(target_peer_id: int, new_cid: int, new_cname: String = "") -> Dictionary:
	if not is_host or not is_multiplayer:
		return {"ok": false, "message": "Переназначать страны может только хост."}
	if not mp_players.has(target_peer_id):
		return {"ok": false, "message": "Игрок не найден в комнате."}
	if new_cid <= 0:
		return {"ok": false, "message": "Выберите корректную страну."}
	if mp_country_owners.has(new_cid) and int(mp_country_owners[new_cid]) != target_peer_id:
		return {"ok": false, "message": "Эта страна уже занята другим игроком."}
	var resolved_name := new_cname
	if resolved_name == "" and not mp_lobby_save_meta.is_empty():
		for cb in mp_lobby_save_meta.get("countries_brief", []):
			if cb is Dictionary and int(cb.get("id", 0)) == new_cid:
				resolved_name = str(cb.get("name", ""))
				break
	_release_player_country_slot(target_peer_id)
	mp_players[target_peer_id]["country_id"] = new_cid
	mp_players[target_peer_id]["country_name"] = resolved_name
	mp_players[target_peer_id]["role"] = "leader"
	mp_country_owners[new_cid] = target_peer_id
	if target_peer_id == 0:
		player_country_id = new_cid
	var ptok := str(mp_peer_to_token.get(target_peer_id, ""))
	if ptok != "" and mp_slots_by_token.has(ptok):
		mp_slots_by_token[ptok]["country_id"] = new_cid
		mp_slots_by_token[ptok]["country_name"] = resolved_name
		mp_slots_by_token[ptok]["role"] = "leader"
	_update_host_beacon_count()
	host_broadcast_roster()
	return {"ok": true, "message": "Игроку %s назначена страна %s." % [str(mp_players[target_peer_id].get("name", "Игрок")), resolved_name]}


func _client_apply_roster_state(state: Dictionary) -> void:
	active_room_name = str(state.get("room_name", active_room_name))
	difficulty = int(state.get("difficulty", difficulty))
	if state.has("world_seed"):
		mp_random_seed = int(state.get("world_seed", mp_random_seed))
	if state.has("dynamic_world_mode"):
		dynamic_world_mode = bool(state.get("dynamic_world_mode", dynamic_world_mode))
	if state.has("sandbox_config") and state["sandbox_config"] is Dictionary:
		sandbox_config = (state["sandbox_config"] as Dictionary).duplicate(true)

	# 1. Update players, country owners, and player_country_id FIRST before emitting ANY save/lobby signals!
	# (Eliminates the race where lobby UI echoed the client's old country back to the host!)
	var old_cid := player_country_id
	mp_players.clear()
	for p in state.get("players", []):
		if p is Dictionary:
			var pid := int(p.get("id", 0))
			mp_players[pid] = p
			if pid == my_peer_id and int(p.get("country_id", 0)) > 0:
				player_country_id = int(p.get("country_id", player_country_id))
	mp_country_owners.clear()
	var owners_raw: Dictionary = state.get("country_owners", {})
	for k_str in owners_raw.keys():
		mp_country_owners[int(k_str)] = int(owners_raw[k_str])
	sync_co_op_members_to_sim()

	# 2. Merge lobby save metadata (preserving cached countries_brief on compact updates with matching rev)
	var save_changed := false
	if state.has("lobby_save_meta"):
		var new_sm: Dictionary = state.get("lobby_save_meta", {}) if state.get("lobby_save_meta") is Dictionary else {}
		var new_rev := int(state.get("lobby_save_rev", 0))
		var is_full := bool(state.get("lobby_save_full", true))
		if not new_sm.is_empty() and not is_full and not new_sm.has("countries_brief") and new_rev == _mp_lobby_save_rev and mp_lobby_save_meta.has("countries_brief"):
			new_sm["countries_brief"] = mp_lobby_save_meta["countries_brief"]
		var old_key := "%d|%s|%s|%d" % [_mp_lobby_save_rev, str(mp_lobby_save_meta.get("slot_name", "")), str(mp_lobby_save_meta.get("game_date", "")), int(mp_lobby_save_meta.get("alive_countries_count", 0))]
		var new_key := "%d|%s|%s|%d" % [new_rev, str(new_sm.get("slot_name", "")), str(new_sm.get("game_date", "")), int(new_sm.get("alive_countries_count", 0))]
		_mp_lobby_save_rev = new_rev
		mp_lobby_save_meta = new_sm
		mp_from_save = not new_sm.is_empty()
		mp_save_name = str(new_sm.get("slot_name", ""))
		mp_is_custom_map = bool(new_sm.get("is_custom_map", false))
		save_changed = (old_key != new_key)

	if player_country_id != old_cid:
		if sim != null and sim.call("is_initialized"):
			sim.call("set_human_country", player_country_id)
		country_context_changed.emit(player_country_id)
	if save_changed:
		mp_lobby_save_changed.emit(mp_lobby_save_meta)
	mp_roster_changed.emit()


func sync_co_op_members_to_sim() -> void:
	if sim == null or not sim.call("is_initialized"):
		return
	if sim.has_method("set_human_countries"):
		sim.call("set_human_countries", get_all_human_country_ids())
	if not sim.has_method("set_country_co_op_members"):
		return
	var members_by_cid: Dictionary = {} # cid -> Array[int]
	for k in mp_players.keys():
		var pid := int(k)
		var p: Dictionary = mp_players[k]
		var cid := int(p.get("country_id", 0))
		if cid > 0 and str(p.get("role", "")) != "spectator":
			if not members_by_cid.has(cid):
				members_by_cid[cid] = []
			(members_by_cid[cid] as Array).append(pid)
	for cid_k in members_by_cid.keys():
		var cid := int(cid_k)
		var owner_pid := int(mp_country_owners.get(cid, 0))
		var packed := PackedInt32Array()
		for pid in members_by_cid[cid_k]:
			packed.append(int(pid))
		sim.call("set_country_co_op_members", cid, owner_pid, packed)


func _client_apply_match_start(cfg: Dictionary) -> void:
	mp_in_match = true
	mp_random_seed = int(cfg.get("random_seed", 20260401))
	difficulty = int(cfg.get("difficulty", 1))
	if cfg.has("players"):
		_client_apply_roster_state(cfg)


func get_all_human_country_ids() -> PackedInt32Array:
	var out := PackedInt32Array()
	var seen: Dictionary = {}
	for k in mp_players.keys():
		var cid := int(mp_players[k].get("country_id", 0))
		if cid > 0 and str(mp_players[k].get("role", "")) != "spectator" and not seen.has(cid):
			seen[cid] = true
			out.append(cid)
	if mp_in_match:
		for tok in mp_slots_by_token.keys():
			var sl: Dictionary = mp_slots_by_token[tok]
			var scid := int(sl.get("country_id", 0))
			if scid > 0 and str(sl.get("role", "")) != "spectator" and not seen.has(scid):
				seen[scid] = true
				out.append(scid)
	if not seen.has(player_country_id) and player_country_id > 0:
		out.append(player_country_id)
	return out


func is_country_occupied_by_other(cid: int) -> bool:
	if not mp_country_owners.has(cid):
		return false
	var owner_pid := int(mp_country_owners[cid])
	if owner_pid == my_peer_id:
		return false
	# Also check if we are already an approved co-ruler of this country
	if mp_players.has(my_peer_id) and int(mp_players[my_peer_id].get("country_id", 0)) == cid:
		return false
	return true


func is_country_leader(cid: int) -> bool:
	if not is_multiplayer:
		return true
	return int(mp_country_owners.get(cid, -1)) == my_peer_id


func get_country_players(cid: int) -> Array:
	var out: Array = []
	for k in mp_players.keys():
		var p: Dictionary = mp_players[k]
		if int(p.get("country_id", 0)) == cid and str(p.get("role", "")) != "spectator":
			out.append(p)
	out.sort_custom(func(a: Dictionary, b: Dictionary) -> bool:
		var la := 0 if str(a.get("role", "")) == "leader" else 1
		var lb := 0 if str(b.get("role", "")) == "leader" else 1
		if la != lb:
			return la < lb
		return int(a.get("id", 0)) < int(b.get("id", 0))
	)
	return out


func get_country_players_label(cid: int) -> String:
	var plist := get_country_players(cid)
	if plist.is_empty():
		return ""
	var parts: Array[String] = []
	for p in plist:
		var role_ru := "Лидер" if str(p.get("role", "")) == "leader" else "Соправитель"
		parts.append("%s: %s" % [role_ru, str(p.get("name", "Игрок"))])
	return " | ".join(parts)


# =========================================================================
# CO-OP REQUEST / APPROVAL / REVOKE API
# =========================================================================
func send_coop_request(country_id: int, country_name: String) -> void:
	var req := {
		"requester_peer_id": my_peer_id,
		"requester_nick": player_nickname,
		"country_id": country_id,
		"country_name": country_name,
	}
	if is_host:
		_handle_coop_request_pkt(0, req)
	elif net != null:
		net.call("send_lobby_packet_to_server", 14, JSON.stringify(req).to_utf8_buffer())


func _handle_coop_request_pkt(from_peer_id: int, req: Dictionary) -> void:
	if is_host:
		var req_pid := from_peer_id if from_peer_id > 0 else int(req.get("requester_peer_id", 0))
		var cid := int(req.get("country_id", 0))
		if not mp_country_owners.has(cid):
			return
		var owner_pid := int(mp_country_owners[cid])
		if owner_pid == req_pid:
			return
		var full_req := {
			"requester_peer_id": req_pid,
			"requester_nick": str(mp_players.get(req_pid, {}).get("name", str(req.get("requester_nick", "Игрок")))),
			"country_id": cid,
			"country_name": str(req.get("country_name", str(mp_players.get(owner_pid, {}).get("country_name", "Страна")))),
		}
		if owner_pid == 0:
			coop_request_received.emit(full_req)
		elif net != null:
			net.call("send_lobby_packet_to_peer", owner_pid, 14, JSON.stringify(full_req).to_utf8_buffer())
	else:
		# Client is the country owner receiving a forwarded request from host
		coop_request_received.emit(req)


func respond_coop_request(requester_peer_id: int, country_id: int, accepted: bool, country_name: String = "") -> void:
	var resp := {
		"requester_peer_id": requester_peer_id,
		"country_id": country_id,
		"country_name": country_name,
		"accepted": accepted,
	}
	if is_host:
		_handle_coop_response_pkt(0, resp)
	elif net != null:
		net.call("send_lobby_packet_to_server", 15, JSON.stringify(resp).to_utf8_buffer())


func _handle_coop_response_pkt(from_peer_id: int, resp: Dictionary) -> void:
	if is_host:
		var cid := int(resp.get("country_id", 0))
		var req_pid := int(resp.get("requester_peer_id", -1))
		var accepted := bool(resp.get("accepted", false))
		var owner_pid := int(mp_country_owners.get(cid, -1))
		if owner_pid != from_peer_id or not mp_players.has(req_pid):
			return
		var cname := str(resp.get("country_name", str(mp_players.get(owner_pid, {}).get("country_name", ""))))
		if accepted:
			_release_player_country_slot(req_pid)
			mp_players[req_pid]["country_id"] = cid
			mp_players[req_pid]["country_name"] = cname
			mp_players[req_pid]["role"] = "co_ruler"
			if req_pid == 0:
				player_country_id = cid
			sync_co_op_members_to_sim()
		var co_op_list: Array = []
		for mk in mp_players.keys():
			if int(mp_players[mk].get("country_id", 0)) == cid and str(mp_players[mk].get("role", "")) != "spectator":
				co_op_list.append(int(mk))
		var notify := {
			"requester_peer_id": req_pid,
			"country_id": cid,
			"controlled_country_id": cid,
			"co_op_peers": co_op_list,
			"country_name": cname,
			"accepted": accepted,
		}
		if req_pid == 0:
			coop_response_received.emit(notify)
			if accepted:
				country_context_changed.emit(cid)
		elif net != null:
			net.call("send_lobby_packet_to_peer", req_pid, 15, JSON.stringify(notify).to_utf8_buffer())
		host_broadcast_roster()
		if accepted:
			if mp_in_match:
				_host_flush_immediate_action_deltas()
			var rnick := str(mp_players[req_pid].get("name", "Игрок"))
			notification_received.emit("network", "%s присоединился как соправитель (%s)" % [rnick, cname])
	else:
		if bool(resp.get("accepted", false)) and int(resp.get("requester_peer_id", -1)) == my_peer_id:
			var new_cid := int(resp.get("controlled_country_id", resp.get("country_id", 0)))
			if new_cid > 0:
				player_country_id = new_cid
				if mp_players.has(my_peer_id):
					mp_players[my_peer_id]["country_id"] = new_cid
					mp_players[my_peer_id]["role"] = "co_ruler"
				if sim != null and sim.call("is_initialized"):
					sim.call("set_human_country", player_country_id)
					sync_co_op_members_to_sim()
				country_context_changed.emit(player_country_id)
		coop_response_received.emit(resp)


func revoke_coop_member(target_peer_id: int) -> void:
	var pkt := {"target_peer_id": target_peer_id, "country_id": player_country_id}
	if is_host:
		_handle_coop_revoke_pkt(0, pkt)
	elif net != null:
		net.call("send_lobby_packet_to_server", 16, JSON.stringify(pkt).to_utf8_buffer())


func _handle_coop_revoke_pkt(from_peer_id: int, pkt: Dictionary) -> void:
	if is_host:
		var cid := int(pkt.get("country_id", 0))
		var tpid := int(pkt.get("target_peer_id", -1))
		if int(mp_country_owners.get(cid, -1)) != from_peer_id or tpid == from_peer_id:
			return
		if not mp_players.has(tpid):
			return
		if int(mp_players[tpid].get("country_id", 0)) != cid:
			return
		mp_players[tpid]["role"] = "spectator"
		mp_players[tpid]["country_id"] = 0
		mp_players[tpid]["country_name"] = "Доступ отозван"
		coop_cursors.erase(tpid)
		var out_pkt := {"country_id": cid, "reason": "Владелец страны отозвал ваш доступ к совместному управлению."}
		if tpid == 0:
			coop_access_revoked.emit(cid, str(out_pkt["reason"]))
		elif net != null:
			net.call("send_lobby_packet_to_peer", tpid, 16, JSON.stringify(out_pkt).to_utf8_buffer())
		host_broadcast_roster()
	else:
		coop_access_revoked.emit(int(pkt.get("country_id", 0)), str(pkt.get("reason", "Доступ к управлению страной отозван.")))


# =========================================================================
# PAUSE / SPEED SYNC & CO-OP LIVE CURSORS
# =========================================================================
func set_mp_game_speed(new_speed: int) -> void:
	var spd := clampi(new_speed, 0, 5)
	if not is_multiplayer:
		game_speed = spd
		mp_speed_changed.emit(spd, player_nickname)
		return
	var pkt := {"game_speed": spd, "by_nick": player_nickname}
	if is_host:
		game_speed = spd
		if spd == 0 and net_state == NetState.IN_GAME and sim != null and net != null and net.call("is_server_running"):
			_host_pump_reliable_sync(true, true, true, true)
			_host_drain_ch1_outbox(true)
			net.call("flush_network")
		if net != null and net.has_method("broadcast_lobby_packet"):
			net.call("broadcast_lobby_packet", 17, JSON.stringify(pkt).to_utf8_buffer())
		mp_speed_changed.emit(spd, player_nickname)
	elif net != null:
		net.call("send_lobby_packet_to_server", 17, JSON.stringify(pkt).to_utf8_buffer())


func _handle_speed_sync_pkt(from_peer_id: int, pkt: Dictionary) -> void:
	var spd := clampi(int(pkt.get("game_speed", 1)), 0, 5)
	var by_n := str(pkt.get("by_nick", "Игрок"))
	if is_host:
		if from_peer_id > 0 and mp_players.has(from_peer_id):
			by_n = str(mp_players[from_peer_id].get("name", by_n))
		game_speed = spd
		var out := {"game_speed": spd, "by_nick": by_n}
		if net != null and net.has_method("broadcast_lobby_packet"):
			net.call("broadcast_lobby_packet", 17, JSON.stringify(out).to_utf8_buffer())
		mp_speed_changed.emit(spd, by_n)
	else:
		game_speed = spd
		if sim != null and sim.has_method("set_client_game_speed"):
			sim.call("set_client_game_speed", game_speed)
		mp_speed_changed.emit(spd, by_n)


func send_coop_cursor(wx: float, wy: float, box_active: bool, bx0: float, by0: float, bx1: float, by1: float, tmode: String) -> void:
	if not is_multiplayer or not mp_in_match or net == null:
		return
	# Only transmit if there is at least one co-op teammate sharing our country!
	if get_country_players(player_country_id).size() <= 1:
		return
	var d := {
		"peer_id": my_peer_id,
		"nickname": player_nickname,
		"country_id": player_country_id,
		"x": snappedf(wx, 0.5),
		"y": snappedf(wy, 0.5),
		"box_active": box_active,
		"bx0": snappedf(bx0, 0.5),
		"by0": snappedf(by0, 0.5),
		"bx1": snappedf(bx1, 0.5),
		"by1": snappedf(by1, 0.5),
		"tool_mode": tmode,
	}
	var raw := JSON.stringify(d).to_utf8_buffer()
	if is_host:
		for pid_k in mp_players.keys():
			var pid := int(pid_k)
			if pid > 0 and int(mp_players[pid].get("country_id", 0)) == player_country_id:
				net.call("send_unreliable_to_peer", pid, 18, raw)
	else:
		net.call("send_unreliable_to_server", 18, raw)


func _handle_coop_cursor_pkt(from_peer_id: int, cur: Dictionary) -> void:
	var sender_pid := from_peer_id if (is_host and from_peer_id > 0) else int(cur.get("peer_id", -1))
	if sender_pid == my_peer_id or sender_pid < 0:
		return
	var cid := int(cur.get("country_id", 0))
	if is_host:
		# Relay cursor ONLY to other teammates controlling the exact same country!
		if mp_players.has(sender_pid):
			cid = int(mp_players[sender_pid].get("country_id", 0))
			cur["peer_id"] = sender_pid
			cur["country_id"] = cid
			cur["nickname"] = str(mp_players[sender_pid].get("name", cur.get("nickname", "Союзник")))
		if cid > 0 and net != null:
			var raw := JSON.stringify(cur).to_utf8_buffer()
			for pid_k in mp_players.keys():
				var pid := int(pid_k)
				if pid > 0 and pid != sender_pid and int(mp_players[pid].get("country_id", 0)) == cid:
					net.call("send_unreliable_to_peer", pid, 18, raw)
	if cid == player_country_id:
		cur["updated_ms"] = Time.get_ticks_msec()
		coop_cursors[sender_pid] = cur


# =========================================================================
# LOBBY COMPATIBILITY WRAPPERS & COMMAND DISPATCH
# =========================================================================
func send_lobby_client_update(country_id: int, country_name: String, ready: bool, nick_override: String = "") -> void:
	if net == null or not net.has_method("send_lobby_packet_to_server"):
		return
	var d := {
		"country_id": country_id,
		"country_name": country_name,
		"ready": ready,
		"player_name": nick_override if nick_override != "" else player_nickname,
	}
	net.call("send_lobby_packet_to_server", 5, JSON.stringify(d).to_utf8_buffer())


func broadcast_lobby_state(state: Dictionary) -> void:
	if net == null or not net.has_method("broadcast_lobby_packet"):
		return
	net.call("broadcast_lobby_packet", 6, JSON.stringify(state).to_utf8_buffer())


func broadcast_lobby_start(cfg: Dictionary) -> void:
	mp_in_match = true
	mp_random_seed = int(cfg.get("random_seed", randi()))
	var full_cfg := cfg.duplicate(true)
	full_cfg["random_seed"] = mp_random_seed
	full_cfg["players"] = _serialize_players_list()
	full_cfg["country_owners"] = _serialize_country_owners()
	if net != null and net.has_method("broadcast_lobby_packet"):
		net.call("broadcast_lobby_packet", 7, JSON.stringify(full_cfg).to_utf8_buffer())


func propose_territory_deal(deal: Dictionary) -> Dictionary:
	if sim == null:
		return {"ok": false, "message": "Симуляция не инициализирована."}
	var target_cid := int(deal.get("target_id", 0))
	var t_info: Dictionary = sim.call("get_country_info", target_cid)
	var target_is_ai := bool(t_info.get("is_ai", true))
	if is_multiplayer and not target_is_ai and net != null:
		var raw := JSON.stringify(deal).to_utf8_buffer()
		if is_host and net.has_method("broadcast_lobby_packet"):
			net.call("broadcast_lobby_packet", 8, raw)
		elif not is_host and net.has_method("send_lobby_packet_to_server"):
			net.call("send_lobby_packet_to_server", 8, raw)
		return {"ok": true, "pending_mp": true, "message": "Предложение отправлено игроку. Ожидание ответа..."}
	if is_multiplayer and not is_host and net != null:
		submit_command({"action": "execute_territory_deal", "deal": deal, "force_accept": false})
		return {"ok": true, "pending_mp": true, "message": "Предложение отправлено хосту..."}
	var res: Dictionary = sim.call("cmd_execute_territory_deal", deal, false)
	if bool(res.get("ok", false)):
		_host_flush_immediate_action_deltas()
	territory_deal_resolved.emit(bool(res.get("ok", false)), str(res.get("message", "")))
	state_updated.emit()
	return res


func respond_territory_deal(deal: Dictionary, accepted: bool) -> void:
	if is_multiplayer and net != null:
		var pkt := {"accepted": accepted, "deal": deal}
		var raw := JSON.stringify(pkt).to_utf8_buffer()
		if is_host:
			if accepted and sim != null:
				var res: Dictionary = sim.call("cmd_execute_territory_deal", deal, true)
				if bool(res.get("ok", false)):
					_host_flush_immediate_action_deltas()
				if net.has_method("broadcast_lobby_packet"):
					net.call("broadcast_lobby_packet", 9, JSON.stringify({"done": true, "ok": bool(res.get("ok", false)), "message": str(res.get("message", ""))}).to_utf8_buffer())
				territory_deal_resolved.emit(bool(res.get("ok", false)), str(res.get("message", "")))
				state_updated.emit()
			elif net.has_method("broadcast_lobby_packet"):
				var rej_h := {"done": true, "ok": false, "message": "Игрок отклонил предложение о передаче территорий."}
				net.call("broadcast_lobby_packet", 9, JSON.stringify(rej_h).to_utf8_buffer())
				territory_deal_resolved.emit(false, str(rej_h["message"]))
		elif net.has_method("send_lobby_packet_to_server"):
			net.call("send_lobby_packet_to_server", 9, raw)
	elif accepted and sim != null:
		var res2: Dictionary = sim.call("cmd_execute_territory_deal", deal, true)
		territory_deal_resolved.emit(bool(res2.get("ok", false)), str(res2.get("message", "")))
		state_updated.emit()


func submit_command(cmd: Dictionary) -> void:
	if is_multiplayer and mp_players.has(my_peer_id) and str(mp_players[my_peer_id].get("role", "")) == "spectator":
		notification_received.emit("info_toast", "У вас нет прав управления этой страной.")
		return
	cmd["country_id"] = cmd.get("country_id", player_country_id)
	if is_multiplayer and not is_host and net != null:
		if net_state != NetState.IN_GAME:
			notification_received.emit("info_toast", "Ожидание синхронизации с хостом...")
			return
		_client_cmd_seq += 1
		cmd["match_id"] = mp_match_id
		cmd["cmd_seq"] = _client_cmd_seq
		_pending_cmd_times[_client_cmd_seq] = Time.get_ticks_msec()
		var raw := JSON.stringify(cmd).to_utf8_buffer()
		net.call("send_command_to_server", raw)
	else:
		execute_authoritative_command(cmd, 0)


func execute_authoritative_command(cmd: Dictionary, peer_id: int) -> void:
	if sim == null:
		return
	var action: String = str(cmd.get("action", ""))
	var cid: int = int(cmd.get("country_id", player_country_id))
	var cmd_seq: int = int(cmd.get("cmd_seq", 0))

	# Server-side multiplayer validation: match_id, replay/duplicate cmd_seq & country authority!
	var by_nick := player_nickname if peer_id == 0 else ""
	if is_multiplayer and is_host:
		if peer_id > 0:
			if not mp_players.has(peer_id):
				return
			var cmd_mid := int(cmd.get("match_id", mp_match_id))
			if mp_match_id > 0 and cmd_mid != mp_match_id:
				return # Stale command from previous match!
			var ptok := str(mp_peer_to_token.get(peer_id, ""))
			if ptok != "" and mp_slots_by_token.has(ptok) and cmd_seq > 0:
				var last_seq := int(mp_slots_by_token[ptok].get("last_cmd_seq", 0))
				if cmd_seq <= last_seq:
					return # Duplicate or stale pre-reconnect command!
				mp_slots_by_token[ptok]["last_cmd_seq"] = cmd_seq
			var sender_p: Dictionary = mp_players[peer_id]
			var sender_role := str(sender_p.get("role", ""))
			var sender_cid := int(sender_p.get("country_id", 0))
			by_nick = str(sender_p.get("name", "Союзник"))
			if sender_role == "spectator" or sender_cid <= 0:
				return
			cid = sender_cid
		if sim.has_method("is_peer_authorized_for_country"):
			if not bool(sim.call("is_peer_authorized_for_country", cid, peer_id)):
				sync_co_op_members_to_sim()
				if not bool(sim.call("is_peer_authorized_for_country", cid, peer_id)):
					return

	var cmd_fb: Dictionary = {}
	match action:
		"build":
			if sim.has_method("cmd_build_in_region_by"):
				sim.call("cmd_build_in_region_by", cid, int(cmd.get("region_id", 0)), str(cmd.get("building", "")), int(cmd.get("count", 1)), by_nick)
			else:
				sim.call("cmd_build_in_region", cid, int(cmd.get("region_id", 0)), str(cmd.get("building", "")), int(cmd.get("count", 1)))
		"research":
			if sim.has_method("cmd_start_research_by"):
				sim.call("cmd_start_research_by", cid, str(cmd.get("tech_id", "")), by_nick)
			else:
				sim.call("cmd_start_research", cid, str(cmd.get("tech_id", "")))
		"queue_research":
			if sim.has_method("cmd_queue_research"):
				var q_ok: bool = bool(sim.call("cmd_queue_research", cid, str(cmd.get("tech_id", "")), by_nick))
				cmd_fb = {"kind": "geo", "ok": q_ok, "msg": "" if q_ok else "Не удалось добавить технологию в очередь (лимит 4 или не выполнены требования)."}
		"dequeue_research":
			if sim.has_method("cmd_dequeue_research"):
				sim.call("cmd_dequeue_research", cid, str(cmd.get("tech_id", "")))
		"cancel_research":
			if sim.has_method("cmd_cancel_research"):
				sim.call("cmd_cancel_research", cid)
		"clear_lasso":
			sim.call("cmd_clear_lasso_orders", cid)
		"train_unit_batch":
			if sim.has_method("cmd_train_unit_batch"):
				var tb_res: Dictionary = sim.call("cmd_train_unit_batch", cid, str(cmd.get("unit_type", "infantry")), int(cmd.get("region_id", 0)), str(cmd.get("variant_name", "")), int(cmd.get("count", 1)))
				cmd_fb = {
					"kind": "train",
					"ok": bool(tb_res.get("ok", false)),
					"msg": str(tb_res.get("message", "")),
					"x": float(tb_res.get("spawn_x", 0.0)),
					"y": float(tb_res.get("spawn_y", 0.0)),
					"queued": bool(tb_res.get("is_queued", false)),
				}
		"train_unit":
			if sim.has_method("cmd_train_unit_ex"):
				var tr_res: Dictionary = sim.call("cmd_train_unit_ex", cid, str(cmd.get("unit_type", "infantry")), int(cmd.get("region_id", 0)), str(cmd.get("variant_name", "")))
				cmd_fb = {
					"kind": "train",
					"ok": bool(tr_res.get("ok", false)),
					"msg": str(tr_res.get("message", "")),
					"x": float(tr_res.get("spawn_x", 0.0)),
					"y": float(tr_res.get("spawn_y", 0.0)),
					"queued": bool(tr_res.get("is_queued", false)),
				}
			else:
				var tr_id: int = int(sim.call("cmd_train_unit", cid, str(cmd.get("unit_type", "infantry")), int(cmd.get("region_id", 0)), str(cmd.get("variant_name", ""))))
				cmd_fb = {"kind": "train", "ok": tr_id != -1, "msg": "" if tr_id != -1 else "Не удалось сформировать подразделение.", "x": 0.0, "y": 0.0, "queued": tr_id < -1}
		"lasso_order":
			var pts_raw: Array = cmd.get("points", [])
			var poly := PackedVector2Array()
			for p in pts_raw:
				if p is Array and p.size() >= 2:
					poly.append(Vector2(float(p[0]), float(p[1])))
				elif p is Vector2:
					poly.append(p)
			sim.call("cmd_submit_lasso_order", cid, poly, bool(cmd.get("arrow_mode", false)))
		"lasso_for_units":
			var pts_raw2: Array = cmd.get("points", [])
			var poly2 := PackedVector2Array()
			for p in pts_raw2:
				if p is Array and p.size() >= 2:
					poly2.append(Vector2(float(p[0]), float(p[1])))
				elif p is Vector2:
					poly2.append(p)
			var uids_raw: Array = cmd.get("unit_ids", [])
			var uids := PackedInt64Array()
			for uid in uids_raw:
				uids.append(int(uid))
			var atk_m: int = int(cmd.get("attack_mode", -1))
			if sim.has_method("cmd_submit_lasso_for_units_ex"):
				sim.call("cmd_submit_lasso_for_units_ex", cid, poly2, bool(cmd.get("arrow_mode", false)), uids, atk_m)
			else:
				sim.call("cmd_submit_lasso_for_units", cid, poly2, bool(cmd.get("arrow_mode", false)), uids)
		"set_attack_mode":
			if sim.has_method("cmd_set_attack_mode"):
				sim.call("cmd_set_attack_mode", cid, int(cmd.get("mode", 1)))
		"move_unit":
			sim.call("cmd_move_unit", cid, int(cmd.get("unit_id", -1)), float(cmd.get("x", 0.0)), float(cmd.get("y", 0.0)))
		"move_units_group":
			var guids_raw: Array = cmd.get("unit_ids", [])
			var guids := PackedInt64Array()
			for uid in guids_raw:
				guids.append(int(uid))
			sim.call("cmd_move_units_group", cid, guids, float(cmd.get("x", 0.0)), float(cmd.get("y", 0.0)))
		"stop_units":
			var suids_raw: Array = cmd.get("unit_ids", [])
			var suids := PackedInt64Array()
			for uid in suids_raw:
				suids.append(int(uid))
			sim.call("cmd_stop_units", cid, suids)
		"build_base":
			if sim.has_method("cmd_build_military_base_by"):
				sim.call("cmd_build_military_base_by", cid, float(cmd.get("x", 0.0)), float(cmd.get("y", 0.0)), by_nick)
			else:
				sim.call("cmd_build_military_base", cid, float(cmd.get("x", 0.0)), float(cmd.get("y", 0.0)))
		"upgrade_base":
			sim.call("cmd_upgrade_military_base", cid, int(cmd.get("base_id", 0)))
		"garrison_to_base":
			var buids_raw: Array = cmd.get("unit_ids", [])
			var buids := PackedInt64Array()
			for uid in buids_raw:
				buids.append(int(uid))
			sim.call("cmd_garrison_units_to_base", cid, buids, int(cmd.get("base_id", 0)))
		"deploy_from_base":
			var duids_raw: Array = cmd.get("unit_ids", [])
			var duids := PackedInt64Array()
			for uid in duids_raw:
				duids.append(int(uid))
			sim.call("cmd_deploy_units_from_base", cid, int(cmd.get("base_id", 0)), duids,
				float(cmd.get("tx", -1.0)), float(cmd.get("ty", -1.0)))
		"un_propose":
			var un_r: Dictionary = sim.call("cmd_un_propose_resolution", cid, str(cmd.get("res_type", "")),
				int(cmd.get("target_cid", 0)), int(cmd.get("secondary_cid", 0)))
			cmd_fb = {"kind": "un", "ok": bool(un_r.get("passed", false)), "msg": str(un_r.get("message", ""))}
		"charter_action":
			var ch_r: Dictionary = sim.call("cmd_alliance_charter_action", cid, str(cmd.get("charter_action", "")))
			cmd_fb = {"kind": "un", "ok": bool(ch_r.get("ok", false)), "msg": str(ch_r.get("message", ""))}
		"send_transfer_offer":
			if sim.has_method("cmd_send_transfer_offer"):
				var trf_r: Dictionary = sim.call("cmd_send_transfer_offer", cid, cmd.get("offer", {}))
				cmd_fb = {
					"kind": "transfer",
					"ok": bool(trf_r.get("ok", false)),
					"msg": str(trf_r.get("message", "")),
					"offer_id": int(trf_r.get("offer_id", 0)),
					"pending": bool(trf_r.get("pending_confirm", false)),
				}
		"respond_transfer_offer":
			if sim.has_method("cmd_respond_transfer_offer"):
				var trf_rr: Dictionary = sim.call("cmd_respond_transfer_offer", cid,
					int(cmd.get("offer_id", 0)), bool(cmd.get("accept", false)),
					int(cmd.get("override_qty", -1)), int(cmd.get("override_money_cents", -1)))
				cmd_fb = {
					"kind": "transfer",
					"ok": bool(trf_rr.get("ok", false)),
					"msg": str(trf_rr.get("message", "")),
					"offer_id": int(cmd.get("offer_id", 0)),
					"pending": false,
				}
		"nuke_strike":
			var tx := float(cmd.get("x", 0.0))
			var ty := float(cmd.get("y", 0.0))
			var is_strat := bool(cmd.get("strategic", true))
			var launched := bool(sim.call("cmd_launch_nuke", cid, tx, ty, is_strat))
			if launched:
				cmd_fb = {
					"kind": "diplo",
					"ok": true,
					"msg": "Запуск стратегической МБР подтверждён — ракета на траектории!" if is_strat else "Запуск тактического ядерного заряда подтверждён!",
					"dtype": "nuke_strike",
					"tid": 0,
				}
			else:
				var nprev: Dictionary = sim.call("get_nuke_launch_preview", cid, tx, ty, is_strat)
				var nreason := str(nprev.get("reason", "Ядерный пуск невозможен: проверьте технологии, шахты и боеголовки."))
				cmd_fb = {"kind": "diplo", "ok": false, "msg": nreason, "dtype": "nuke_strike", "tid": 0}
		"air_mission":
			var auids_raw: Array = cmd.get("unit_ids", [])
			var auids := PackedInt64Array()
			for uid in auids_raw:
				auids.append(int(uid))
			sim.call("cmd_set_air_mission", cid, auids, int(cmd.get("mission", 1)), float(cmd.get("x", -1.0)), float(cmd.get("y", -1.0)))
		"embark_units":
			var euids_raw: Array = cmd.get("unit_ids", [])
			var euids := PackedInt64Array()
			for uid in euids_raw:
				euids.append(int(uid))
			sim.call("cmd_embark_units", cid, euids, int(cmd.get("ship_id", 0)))
		"disembark_ship":
			sim.call("cmd_disembark_ship", cid, int(cmd.get("ship_id", 0)), float(cmd.get("x", 0.0)), float(cmd.get("y", 0.0)))
		"naval_escort":
			var nuids_raw: Array = cmd.get("unit_ids", [])
			var nuids := PackedInt64Array()
			for uid in nuids_raw:
				nuids.append(int(uid))
			sim.call("cmd_naval_escort", cid, nuids, int(cmd.get("target_ship_id", 0)))
		"naval_blockade":
			var bluids_raw: Array = cmd.get("unit_ids", [])
			var bluids := PackedInt64Array()
			for uid in bluids_raw:
				bluids.append(int(uid))
			sim.call("cmd_naval_blockade", cid, bluids, float(cmd.get("x", 0.0)), float(cmd.get("y", 0.0)))
		"create_trade_route":
			sim.call("cmd_create_trade_route", cid, int(cmd.get("ship_id", 0)), int(cmd.get("port_a", 0)), int(cmd.get("port_b", 0)))
		"cancel_trade_route":
			sim.call("cmd_cancel_trade_route", cid, int(cmd.get("route_id", 0)))
		"declare_war_goal":
			var dw_tid := int(cmd.get("target_id", 0))
			var dw_type := int(cmd.get("goal_type", 0))
			var dw_ben := int(cmd.get("beneficiary_id", 0))
			var dw_rids_raw: Array = cmd.get("target_region_ids", [])
			var dw_rids := PackedInt32Array()
			for r_v in dw_rids_raw:
				dw_rids.append(int(r_v))
			if sim.has_method("cmd_declare_war_with_goal"):
				var dwr: Dictionary = sim.call("cmd_declare_war_with_goal", cid, dw_tid, dw_type, dw_rids, dw_ben)
				cmd_fb = {
					"kind": "diplo",
					"ok": bool(dwr.get("ok", false)),
					"msg": str(dwr.get("message", "")),
					"dtype": "declare_war",
					"tid": dw_tid,
				}
		"diplomacy":
			var d_tid := int(cmd.get("target_id", 0))
			var d_type := str(cmd.get("diplo_type", ""))
			var d_ext := str(cmd.get("extra", ""))
			if sim.has_method("cmd_diplomacy_action_ex"):
				var dr: Dictionary = sim.call("cmd_diplomacy_action_ex", cid, d_tid, d_type, d_ext)
				if d_type == "declare_war" or not bool(dr.get("ok", false)) or bool(dr.get("pending_consent", false)):
					cmd_fb = {
						"kind": "diplo",
						"ok": bool(dr.get("ok", false)) or bool(dr.get("pending_consent", false)),
						"msg": str(dr.get("message", "")),
						"dtype": d_type,
						"tid": d_tid,
					}
			else:
				sim.call("cmd_diplomacy_action", cid, d_tid, d_type, d_ext)
		"join_ally_war":
			var j_ally := int(cmd.get("ally_id", 0))
			var j_enemy := int(cmd.get("enemy_id", 0))
			if sim.has_method("cmd_join_ally_war"):
				var jr: Dictionary = sim.call("cmd_join_ally_war", cid, j_ally, j_enemy)
				cmd_fb = {"kind": "diplo", "ok": bool(jr.get("ok", false)), "msg": str(jr.get("message", "")), "dtype": "join_ally_war", "tid": j_ally}
		"kick_alliance_member":
			if sim.has_method("cmd_kick_alliance_member"):
				var kr: Dictionary = sim.call("cmd_kick_alliance_member", cid, int(cmd.get("alliance_id", 0)), int(cmd.get("target_cid", 0)))
				cmd_fb = {"kind": "un", "ok": bool(kr.get("ok", false)), "msg": str(kr.get("message", ""))}
		"leave_alliance":
			if sim.has_method("cmd_leave_alliance"):
				var lr: Dictionary = sim.call("cmd_leave_alliance", cid, int(cmd.get("alliance_id", 0)))
				cmd_fb = {"kind": "un", "ok": bool(lr.get("ok", false)), "msg": str(lr.get("message", ""))}
		"respond_diplo_proposal":
			if sim.has_method("cmd_respond_diplo_proposal"):
				var prp: Dictionary = sim.call("cmd_respond_diplo_proposal", cid, int(cmd.get("proposal_id", 0)), bool(cmd.get("accept", false)))
				cmd_fb = {"kind": "diplo", "ok": bool(prp.get("ok", false)), "msg": str(prp.get("message", "")), "dtype": "diplo_proposal", "tid": 0}
		"send_expeditionary":
			var ex_ally := int(cmd.get("ally_id", 0))
			var ex_uids_raw: Array = cmd.get("unit_ids", [])
			var ex_uids := PackedInt64Array()
			for uid in ex_uids_raw:
				ex_uids.append(int(uid))
			var ex_cnt := int(cmd.get("count", 3))
			if sim.has_method("cmd_send_expeditionary_corps"):
				var exr: Dictionary = sim.call("cmd_send_expeditionary_corps", cid, ex_ally, ex_uids, ex_cnt)
				cmd_fb = {"kind": "geo", "ok": bool(exr.get("ok", false)), "msg": str(exr.get("message", ""))}
		"send_ally_subsidy":
			var sb_ally := int(cmd.get("ally_id", 0))
			if sim.has_method("cmd_send_ally_subsidy"):
				var sbr: Dictionary = sim.call("cmd_send_ally_subsidy", cid, sb_ally,
					int(cmd.get("money_cents", 0)), int(cmd.get("steel_qty", 0)),
					int(cmd.get("fuel_qty", 0)), str(cmd.get("equip_unit_type", "")))
				cmd_fb = {"kind": "geo", "ok": bool(sbr.get("ok", false)), "msg": str(sbr.get("message", ""))}
		"law_change":
			sim.call("cmd_set_government_and_laws", cid, str(cmd.get("gov", "")), int(cmd.get("conscription", -1)), int(cmd.get("tax", -1)))
		"create_alliance":
			sim.call("cmd_create_alliance", cid, str(cmd.get("name", "Новый Блок")), str(cmd.get("emblem", "shield")), str(cmd.get("color", "#3B82F6")))
		"create_union":
			if sim.has_method("cmd_create_union"):
				var cu_res: Dictionary = sim.call("cmd_create_union", cid, cmd.get("cfg", {}))
				cmd_fb = {"kind": "un", "ok": bool(cu_res.get("ok", false)), "msg": str(cu_res.get("message", ""))}
		"update_union":
			if sim.has_method("cmd_update_union"):
				var uu_res: Dictionary = sim.call("cmd_update_union", cid, int(cmd.get("alliance_id", 0)), cmd.get("cfg", {}))
				cmd_fb = {"kind": "un", "ok": bool(uu_res.get("ok", false)), "msg": str(uu_res.get("message", ""))}
		"transfer_union_leader":
			if sim.has_method("cmd_transfer_union_leadership"):
				var tl_res: Dictionary = sim.call("cmd_transfer_union_leadership", cid, int(cmd.get("alliance_id", 0)), int(cmd.get("new_leader_id", 0)))
				cmd_fb = {"kind": "un", "ok": bool(tl_res.get("ok", false)), "msg": str(tl_res.get("message", ""))}
		"dissolve_union":
			if sim.has_method("cmd_dissolve_union"):
				var du_res: Dictionary = sim.call("cmd_dissolve_union", cid, int(cmd.get("alliance_id", 0)))
				cmd_fb = {"kind": "un", "ok": bool(du_res.get("ok", false)), "msg": str(du_res.get("message", ""))}
		"create_unit_variant":
			sim.call("cmd_create_unit_variant", cid, str(cmd.get("base_type", "mbt")), str(cmd.get("name", "Model-X")), float(cmd.get("atk_bonus", 1.15)), float(cmd.get("def_bonus", 1.10)), float(cmd.get("spd_bonus", 1.05)))
		"update_passport":
			sim.call("cmd_update_country_passport", cid, cmd.get("passport", {}))
		"move_capital":
			if sim.has_method("cmd_move_capital"):
				var mc_r: Dictionary = sim.call("cmd_move_capital", cid, int(cmd.get("region_id", 0)))
				cmd_fb = {"kind": "geo", "ok": bool(mc_r.get("ok", false)), "msg": str(mc_r.get("message", ""))}
		"proclaim_formable":
			if sim.has_method("cmd_proclaim_formable"):
				var pf_r: Dictionary = sim.call("cmd_proclaim_formable", cid, str(cmd.get("formable_id", "")))
				cmd_fb = {"kind": "geo", "ok": bool(pf_r.get("ok", false)), "msg": str(pf_r.get("message", ""))}
		"suppress_colony":
			sim.call("cmd_suppress_colony", cid, int(cmd.get("colony_id", 0)))
		"mobilize":
			sim.call("cmd_mobilize_citizens", cid, int(cmd.get("count", 0)))
		"demobilize":
			sim.call("cmd_demobilize_citizens", cid, int(cmd.get("count", 0)))
		"sign_peace_treaty":
			var pres: Dictionary = sim.call("cmd_sign_peace_treaty", cid, int(cmd.get("target_id", 0)), str(cmd.get("treaty_type", "keep_occupied")))
			if str(pres.get("message", "")) != "":
				notification_received.emit("peace" if bool(pres.get("ok", false)) else "info_toast", str(pres.get("message", "")))
		"sign_peace_treaty_ex":
			var pres_ex: Dictionary = sim.call("cmd_sign_peace_treaty_ex", cid, int(cmd.get("target_id", 0)), str(cmd.get("treaty_type", "keep_occupied")), cmd.get("clauses", {}))
			if str(pres_ex.get("message", "")) != "":
				notification_received.emit("peace" if bool(pres_ex.get("ok", false)) else "info_toast", str(pres_ex.get("message", "")))
				cmd_fb = {"kind": "geo", "ok": bool(pres_ex.get("ok", false)), "msg": str(pres_ex.get("message", ""))}
		"set_fiscal_policy":
			sim.call("cmd_set_fiscal_policy", cid, int(cmd.get("tax_pct", 22)), int(cmd.get("mil_pct", 18)),
				int(cmd.get("social_pct", 14)), int(cmd.get("infra_pct", 12)), int(cmd.get("subsidy_pct", 8)), bool(cmd.get("auto_import", true)))
			cmd_fb = {"kind": "geo", "ok": true, "msg": "Параметры бюджета и автозакупки обновлены."}
		"issue_emission":
			var em_r: Dictionary = sim.call("cmd_issue_currency_emission", cid, int(cmd.get("amount_cents", 0)))
			cmd_fb = {"kind": "geo", "ok": bool(em_r.get("ok", false)), "msg": str(em_r.get("message", ""))}
		"set_trade_policy":
			sim.call("cmd_set_trade_policy", cid, int(cmd.get("base_tariff_bps", -1)), int(cmd.get("transit_fee_bps", -1)),
				int(cmd.get("partner_id", 0)), int(cmd.get("partner_tariff_bps", -1)), int(cmd.get("export_ban_cid", 0)),
				bool(cmd.get("ban_val", false)), int(cmd.get("close_transit_cid", 0)), bool(cmd.get("close_val", false)))
			cmd_fb = {"kind": "geo", "ok": true, "msg": "Торговая политика обновлена."}
		"upgrade_pipeline":
			var up_r: Dictionary = sim.call("cmd_upgrade_pipeline", cid)
			cmd_fb = {"kind": "geo", "ok": bool(up_r.get("ok", false)), "msg": str(up_r.get("message", ""))}
		"customs_union":
			var cu_r: Dictionary = sim.call("cmd_create_or_join_customs_union", cid, str(cmd.get("name", "Таможенный союз")),
				int(cmd.get("join_union_id", 0)), int(cmd.get("ext_tariff_bps", 1200)))
			cmd_fb = {"kind": "geo", "ok": bool(cu_r.get("ok", false)), "msg": str(cu_r.get("message", ""))}
		"spot_trade":
			var sp_r: Dictionary = sim.call("cmd_spot_trade", cid, int(cmd.get("commodity_id", 0)), int(cmd.get("qty_units", 0)), bool(cmd.get("is_buy", true)))
			cmd_fb = {"kind": "geo", "ok": bool(sp_r.get("ok", false)), "msg": str(sp_r.get("message", ""))}
		"propose_trade_offer":
			var oid: int = int(sim.call("cmd_propose_trade_offer", cid, cmd.get("offer", {})))
			cmd_fb = {"kind": "geo", "ok": oid > 0, "msg": "Торговое предложение отправлено." if oid > 0 else "Не удалось создать торговое предложение."}
		"counter_trade_offer":
			var cok: bool = bool(sim.call("cmd_counter_trade_offer", cid, int(cmd.get("offer_id", 0)), cmd.get("counter", {})))
			cmd_fb = {"kind": "geo", "ok": cok, "msg": "Контрпредложение отправлено." if cok else "Не удалось изменить условия сделки."}
		"respond_trade_offer":
			var ro_r: Dictionary = sim.call("cmd_respond_trade_offer", cid, int(cmd.get("offer_id", 0)), bool(cmd.get("accept", false)))
			cmd_fb = {"kind": "geo", "ok": bool(ro_r.get("ok", false)), "msg": str(ro_r.get("message", ""))}
		"cancel_trade_contract":
			var cc_ok: bool = bool(sim.call("cmd_cancel_trade_contract", cid, int(cmd.get("contract_id", 0))))
			cmd_fb = {"kind": "geo", "ok": cc_ok, "msg": "Торговый контракт расторгнут." if cc_ok else "Контракт не найден."}
		"take_domestic_loan":
			var dl_r: Dictionary = sim.call("cmd_take_domestic_loan", cid, int(cmd.get("amount_cents", 0)), int(cmd.get("term_days", 180)), bool(cmd.get("monetize_cb", false)))
			cmd_fb = {"kind": "geo", "ok": bool(dl_r.get("ok", false)), "msg": str(dl_r.get("message", ""))}
		"repay_loan":
			var rl_r: Dictionary = sim.call("cmd_repay_loan_early", cid, int(cmd.get("loan_id", 0)), int(cmd.get("pay_cents", 0)))
			cmd_fb = {"kind": "geo", "ok": bool(rl_r.get("ok", false)), "msg": str(rl_r.get("message", ""))}
		"propose_external_loan":
			var lid: int = int(sim.call("cmd_propose_external_loan", cid, cmd.get("loan", {})))
			cmd_fb = {"kind": "geo", "ok": lid > 0, "msg": "Запрос внешнего кредита отправлен." if lid > 0 else "Не удалось сформировать заявку на кредит."}
		"counter_external_loan":
			var cl_ok: bool = bool(sim.call("cmd_counter_external_loan", cid, int(cmd.get("loan_id", 0)), cmd.get("counter", {})))
			cmd_fb = {"kind": "geo", "ok": cl_ok, "msg": "Контрпредложение по кредиту отправлено." if cl_ok else "Не удалось изменить условия кредита."}
		"respond_external_loan":
			var rel_r: Dictionary = sim.call("cmd_respond_external_loan", cid, int(cmd.get("loan_id", 0)), bool(cmd.get("accept", false)))
			cmd_fb = {"kind": "geo", "ok": bool(rel_r.get("ok", false)), "msg": str(rel_r.get("message", ""))}
		"restructure_loan":
			var rst_r: Dictionary = sim.call("cmd_restructure_loan", cid, int(cmd.get("loan_id", 0)), int(cmd.get("extra_days", 180)), int(cmd.get("new_rate_bps", 600)), int(cmd.get("haircut_pct", 0)))
			cmd_fb = {"kind": "geo", "ok": bool(rst_r.get("ok", false)), "msg": str(rst_r.get("message", ""))}
		"default_loan":
			var def_r: Dictionary = sim.call("cmd_default_loan", cid, int(cmd.get("loan_id", 0)))
			cmd_fb = {"kind": "geo", "ok": bool(def_r.get("ok", false)), "msg": str(def_r.get("message", ""))}
		"deposit_foreign_reserve":
			var dep_r: Dictionary = sim.call("cmd_deposit_foreign_reserve", cid, int(cmd.get("custodian_id", 0)), bool(cmd.get("is_gold", false)), int(cmd.get("amount", 0)))
			cmd_fb = {"kind": "geo", "ok": bool(dep_r.get("ok", false)), "msg": str(dep_r.get("message", ""))}
		"withdraw_foreign_reserve":
			var wd_r: Dictionary = sim.call("cmd_withdraw_foreign_reserve", cid, int(cmd.get("deposit_id", 0)), int(cmd.get("amount", 0)))
			cmd_fb = {"kind": "geo", "ok": bool(wd_r.get("ok", false)), "msg": str(wd_r.get("message", ""))}
		"switch_clearing":
			var sw_ok: bool = bool(sim.call("cmd_switch_clearing_network", cid, int(cmd.get("network_id", 1))))
			cmd_fb = {"kind": "geo", "ok": sw_ok, "msg": "Расчётная система переключена." if sw_ok else "Переключение недоступно."}
		"create_fund":
			var fid: int = int(sim.call("cmd_create_fund", cid, str(cmd.get("name", "Фонд")), int(cmd.get("kind", 0)),
				int(cmd.get("strategy", 0)), int(cmd.get("custodian_hub_id", 0)), int(cmd.get("auto_bps", 500)), int(cmd.get("voting_mode", 0))))
			cmd_fb = {"kind": "geo", "ok": fid > 0, "msg": "Фонд учреждён." if fid > 0 else "Не удалось создать фонд."}
		"fund_transfer":
			var ft_r: Dictionary = sim.call("cmd_fund_transfer", cid, int(cmd.get("fund_id", 0)), bool(cmd.get("is_deposit", true)), bool(cmd.get("is_gold", false)), int(cmd.get("amount", 0)))
			cmd_fb = {"kind": "geo", "ok": bool(ft_r.get("ok", false)), "msg": str(ft_r.get("message", ""))}
		"fund_propose_tranche":
			var pid: int = int(sim.call("cmd_fund_propose_tranche", cid, int(cmd.get("fund_id", 0)), int(cmd.get("recipient_id", 0)), int(cmd.get("tranche_kind", 0)), int(cmd.get("amount_cents", 0))))
			cmd_fb = {"kind": "geo", "ok": pid > 0, "msg": "Транш поставлен на голосование." if pid > 0 else "Не удалось вынести транш на голосование."}
		"fund_vote_tranche":
			var fv_r: Dictionary = sim.call("cmd_fund_vote_tranche", cid, int(cmd.get("fund_id", 0)), int(cmd.get("prop_id", 0)), bool(cmd.get("vote_yes", true)))
			cmd_fb = {"kind": "geo", "ok": bool(fv_r.get("ok", false)), "msg": str(fv_r.get("message", ""))}
		"impose_sanctions":
			var sn_r: Dictionary = sim.call("cmd_impose_sanctions", cid, int(cmd.get("target_id", 0)), int(cmd.get("flags", 0)), bool(cmd.get("is_counter", false)), bool(cmd.get("require_gold", false)))
			cmd_fb = {"kind": "geo", "ok": bool(sn_r.get("ok", false)), "msg": str(sn_r.get("message", ""))}
		"lift_sanctions":
			var ls_ok: bool = bool(sim.call("cmd_lift_sanctions", cid, int(cmd.get("target_id", 0))))
			cmd_fb = {"kind": "geo", "ok": ls_ok, "msg": "Санкции сняты." if ls_ok else "Активных санкций не найдено."}
		"manage_frozen_asset":
			var mf_r: Dictionary = sim.call("cmd_manage_frozen_asset", cid, int(cmd.get("frozen_id", 0)), int(cmd.get("op_action", 0)), int(cmd.get("beneficiary_cid", 0)), int(cmd.get("target_fund_id", 0)))
			cmd_fb = {"kind": "geo", "ok": bool(mf_r.get("ok", false)), "msg": str(mf_r.get("message", ""))}
		"substantive_diplomacy":
			var sd_r: Dictionary = sim.call("cmd_substantive_diplomacy", cid, int(cmd.get("target_id", 0)), str(cmd.get("action_kind", "")), cmd.get("params", {}))
			cmd_fb = {"kind": "geo", "ok": bool(sd_r.get("ok", false)), "msg": str(sd_r.get("message", ""))}
		"create_aid_request":
			var arid: int = int(sim.call("cmd_create_aid_request", cid, int(cmd.get("recipient_id", 0)), int(cmd.get("wanted_flags", 0)),
				int(cmd.get("comm_id", 0)), int(cmd.get("comm_qty", 0)), int(cmd.get("money_cents", 0)), int(cmd.get("divisions", 0))))
			cmd_fb = {"kind": "geo", "ok": arid > 0, "msg": "Запрос о помощи отправлен." if arid > 0 else "Запрос отклонён (кулдаун или неверные параметры)."}
		"respond_aid_request":
			var ra_r: Dictionary = sim.call("cmd_respond_aid_request", cid, int(cmd.get("req_id", 0)), cmd.get("response", {}))
			cmd_fb = {"kind": "geo", "ok": bool(ra_r.get("ok", false)), "msg": str(ra_r.get("message", ""))}
		"issue_ultimatum":
			var ul_r: Dictionary = sim.call("cmd_issue_ultimatum", cid, int(cmd.get("target_id", 0)), cmd.get("demand", {}))
			cmd_fb = {
				"kind": "geo",
				"ok": bool(ul_r.get("ok", false)),
				"msg": str(ul_r.get("message", "")),
			}
		"respond_ultimatum":
			var ru_r: Dictionary = sim.call("cmd_respond_ultimatum", cid, int(cmd.get("ultimatum_id", 0)), bool(cmd.get("accept", false)))
			cmd_fb = {
				"kind": "geo",
				"ok": bool(ru_r.get("ok", false)),
				"msg": str(ru_r.get("message", "")),
			}
		"recall_expeditionary":
			var rcnt: int = int(sim.call("cmd_recall_expeditionary", cid, int(cmd.get("host_id", 0))))
			cmd_fb = {
				"kind": "geo",
				"ok": rcnt > 0,
				"msg": ("Отозвано экспедиционных дивизий: %d" % rcnt) if rcnt > 0 else "Экспедиционных соединений не найдено.",
			}
		"execute_territory_deal":
			# NEVER allow clients to pass force_accept=true through generic command channel!
			var deal_payload: Dictionary = cmd.get("deal", {})
			deal_payload["proposer_id"] = cid
			var dres: Dictionary = sim.call("cmd_execute_territory_deal", deal_payload, false)
			var d_ok := bool(dres.get("ok", false))
			var d_msg := str(dres.get("message", ""))
			cmd_fb = {
				"kind": "territory_deal",
				"ok": d_ok,
				"msg": d_msg,
			}
		"sandbox_set_config":
			var actor_is_host := (peer_id == 0)
			if sim.has_method("cmd_sandbox_set_config"):
				var sr: Dictionary = sim.call("cmd_sandbox_set_config", actor_is_host, cmd.get("config", {}))
				if bool(sr.get("ok", false)):
					sandbox_config = sim.call("get_sandbox_settings")
				cmd_fb = {"kind": "geo", "ok": bool(sr.get("ok", false)), "msg": "Настройки Песочницы обновлены." if bool(sr.get("ok", false)) else str(sr.get("error", "Ошибка настройки Песочницы."))}
		"sandbox_spawn_unit":
			var actor_is_host := (peer_id == 0)
			if sim.has_method("cmd_sandbox_spawn_unit"):
				var sr: Dictionary = sim.call("cmd_sandbox_spawn_unit", cid, int(cmd.get("target_cid", cid)), str(cmd.get("unit_type", "infantry")), float(cmd.get("x", 0.0)), float(cmd.get("y", 0.0)), int(cmd.get("count", 1)), actor_is_host)
				cmd_fb = {"kind": "geo", "ok": bool(sr.get("ok", false)), "msg": str(sr.get("message", "")) if bool(sr.get("ok", false)) else str(sr.get("error", "Спавн не выполнен."))}
		"sandbox_grant_resources":
			var actor_is_host := (peer_id == 0)
			if sim.has_method("cmd_sandbox_grant_resources"):
				var sr: Dictionary = sim.call("cmd_sandbox_grant_resources", cid, int(cmd.get("target_cid", cid)), str(cmd.get("op", "")), int(cmd.get("amount", 1000)), actor_is_host)
				cmd_fb = {"kind": "geo", "ok": bool(sr.get("ok", false)), "msg": str(sr.get("message", "")) if bool(sr.get("ok", false)) else str(sr.get("error", "Операция Песочницы отклонена."))}
		"sandbox_diplomacy":
			var actor_is_host := (peer_id == 0)
			if sim.has_method("cmd_sandbox_diplomacy"):
				var sr: Dictionary = sim.call("cmd_sandbox_diplomacy", cid, int(cmd.get("cid_a", cid)), int(cmd.get("cid_b", 0)), str(cmd.get("op", "")), int(cmd.get("extra_id", 0)), actor_is_host)
				cmd_fb = {"kind": "geo", "ok": bool(sr.get("ok", false)), "msg": str(sr.get("message", "")) if bool(sr.get("ok", false)) else str(sr.get("error", "Дипломатическая команда Песочницы отклонена."))}
		"sandbox_paint_region":
			var actor_is_host := (peer_id == 0)
			if sim.has_method("cmd_sandbox_paint_region"):
				var sr: Dictionary = sim.call("cmd_sandbox_paint_region", cid, int(cmd.get("target_cid", cid)), float(cmd.get("x", 0.0)), float(cmd.get("y", 0.0)), float(cmd.get("radius_px", 24.0)), bool(cmd.get("whole_region", true)), actor_is_host)
				cmd_fb = {"kind": "geo", "ok": bool(sr.get("ok", false)), "msg": str(sr.get("message", "")) if bool(sr.get("ok", false)) else str(sr.get("error", "Перекраска отклонена."))}
		"sandbox_test_nuke":
			var actor_is_host := (peer_id == 0)
			if sim.has_method("cmd_sandbox_test_nuke"):
				var sr: Dictionary = sim.call("cmd_sandbox_test_nuke", cid, int(cmd.get("attacker_cid", cid)), float(cmd.get("x", 0.0)), float(cmd.get("y", 0.0)), bool(cmd.get("strategic", true)), actor_is_host)
				cmd_fb = {"kind": "geo", "ok": bool(sr.get("ok", false)), "msg": str(sr.get("message", "")) if bool(sr.get("ok", false)) else str(sr.get("error", "Тестовый пуск отклонён."))}
		"sandbox_switch_country":
			var actor_is_host := (peer_id == 0)
			var sbx: Dictionary = get_live_sandbox_settings()
			var allowed := bool(sbx.get("enabled", false)) and bool(sbx.get("allow_country_switch", false)) and (actor_is_host or int(sbx.get("mp_permission", 0)) == 1)
			var new_cid := int(cmd.get("target_cid", 0))
			if not allowed:
				cmd_fb = {"kind": "geo", "ok": false, "msg": "Смена страны запрещена настройками Песочницы."}
			elif new_cid <= 0:
				cmd_fb = {"kind": "geo", "ok": false, "msg": "Некорректная целевая страна."}
			else:
				var cinfo_sw: Dictionary = sim.call("get_country_info", new_cid)
				if cinfo_sw.is_empty() or not bool(cinfo_sw.get("alive", false)):
					cmd_fb = {"kind": "geo", "ok": false, "msg": "Целевая страна не существует или уничтожена."}
				elif not is_multiplayer:
					player_country_id = new_cid
					sim.call("set_human_country", new_cid)
					country_context_changed.emit(new_cid)
					cmd_fb = {"kind": "geo", "ok": true, "msg": "Переключение на страну: %s" % str(cinfo_sw.get("name", ""))}
				else:
					var cname_sw := str(cinfo_sw.get("name", ""))
					if mp_players.has(peer_id):
						_release_player_country_slot(peer_id)
						mp_players[peer_id]["country_id"] = new_cid
						mp_players[peer_id]["country_name"] = cname_sw
						mp_players[peer_id]["role"] = "co_ruler" if mp_country_owners.has(new_cid) else "leader"
						if not mp_country_owners.has(new_cid):
							mp_country_owners[new_cid] = peer_id
						var ptok_sw := str(mp_peer_to_token.get(peer_id, ""))
						if ptok_sw != "" and mp_slots_by_token.has(ptok_sw):
							mp_slots_by_token[ptok_sw]["country_id"] = new_cid
							mp_slots_by_token[ptok_sw]["country_name"] = cname_sw
							mp_slots_by_token[ptok_sw]["role"] = mp_players[peer_id]["role"]
						if peer_id == 0:
							player_country_id = new_cid
							sim.call("set_human_country", new_cid)
							country_context_changed.emit(new_cid)
						host_broadcast_roster()
						cmd_fb = {"kind": "geo", "ok": true, "msg": "Переключение на страну: %s" % cname_sw}

	if peer_id == 0 and not cmd_fb.is_empty():
		_dispatch_cmd_feedback(cmd_fb)

	var is_move_only := (action == "move_unit" or action == "move_units_group" or action == "stop_units")
	if not is_move_only:
		_delta_push_pending = true
	if is_multiplayer and is_host and net != null and net.call("is_server_running"):
		if net_state == NetState.IN_GAME:
			if is_move_only:
				# Priority Ch 2 wake on next frame for immediate authoritative movement confirmation!
				var rpeers: PackedInt32Array = net.call("get_delta_ready_peers")
				for ri in range(rpeers.size()):
					_net_peer_ch2_urgent[int(rpeers[ri])] = true
			else:
				var fb_kind := str(cmd_fb.get("kind", ""))
				var is_structural_cmd := (
					fb_kind == "geo" or fb_kind == "transfer" or fb_kind == "un" or fb_kind == "diplo" or fb_kind == "territory_deal"
					or action == "diplomacy" or action == "declare_war_goal" or action == "sign_peace_treaty" or action == "sign_peace_treaty_ex"
					or action == "execute_territory_deal" or action == "update_passport" or action == "move_capital"
					or action == "proclaim_formable" or action == "law_change" or action == "create_alliance"
					or action == "create_union" or action == "update_union" or action == "transfer_union_leader" or action == "dissolve_union"
					or action == "set_attack_mode" or action == "lasso_for_units"
					or action == "kick_alliance_member" or action == "leave_alliance" or action == "suppress_colony"
					or action == "join_ally_war" or action == "respond_diplo_proposal"
					or action.begins_with("sandbox_")
				)
				_host_pump_reliable_sync(false, is_structural_cmd, true, is_structural_cmd)
				net.call("flush_network")
		if peer_id > 0 and cmd_seq > 0:
			var ack_c := {"match_id": mp_match_id, "cmd_seq": cmd_seq, "sim_tick": int(sim.call("get_sim_tick"))}
			if not cmd_fb.is_empty():
				ack_c["fb"] = cmd_fb
			net.call("send_lobby_packet_to_peer", peer_id, 29, JSON.stringify(ack_c).to_utf8_buffer())
		if not is_move_only:
			_delta_push_pending = false
	state_updated.emit()


# =========================================================================
# ATOMIC SAVES, FAST METADATA SIDECAR, AUTOSAVES & MP SAVE LOADING
# =========================================================================
func generate_fresh_world_seed() -> int:
	if sim != null and sim.has_method("generate_entropy_seed"):
		var s := int(sim.call("generate_entropy_seed"))
		if s > 0:
			return s
	var rng := RandomNumberGenerator.new()
	rng.randomize()
	var mixed := int((rng.randi() ^ int(Time.get_ticks_usec()) ^ int(Time.get_unix_time_from_system() * 2654435761)) & 0x7FFFFFFF)
	return mixed if mixed > 0 else 133791


func get_saves_dir() -> String:
	return saves_dir_override if saves_dir_override != "" else "user://saves"


func validate_save_name(raw_name: String) -> Dictionary:
	if sim != null and sim.has_method("validate_save_slot_name"):
		return sim.call("validate_save_slot_name", raw_name)
	var s := raw_name.strip_edges()
	if s == "":
		return {"ok": false, "sanitized": "", "error_ru": "Введите название сохранения."}
	if s.contains("..") or s.contains("/") or s.contains("\\"):
		return {"ok": false, "sanitized": "", "error_ru": "Запрещены символы перехода по каталогам (.., /, \\)."}
	for bad in [":", "*", "?", "\"", "<", ">", "|"]:
		if s.contains(bad):
			return {"ok": false, "sanitized": "", "error_ru": "Запрещённые символы Windows в имени: \\ / : * ? \" < > |"}
	if s.begins_with(".") or s.ends_with("."):
		return {"ok": false, "sanitized": "", "error_ru": "Название не может начинаться или заканчиваться точкой."}
	if s.length() > 64:
		return {"ok": false, "sanitized": "", "error_ru": "Название слишком длинное (максимум 64 символа)."}
	var stem := s.split(".")[0].strip_edges().to_upper()
	if stem in ["CON", "PRN", "AUX", "NUL", "COM1", "COM2", "COM3", "COM4", "COM5", "COM6", "COM7", "COM8", "COM9", "LPT1", "LPT2", "LPT3", "LPT4", "LPT5", "LPT6", "LPT7", "LPT8", "LPT9"]:
		return {"ok": false, "sanitized": "", "error_ru": "Имя зарезервировано операционной системой Windows."}
	return {"ok": true, "sanitized": s, "error_ru": ""}


func save_slot_exists(slot_name: String) -> bool:
	var s := slot_name.strip_edges()
	if s == "":
		return false
	return FileAccess.file_exists("%s/%s.pwsave" % [get_saves_dir(), s])


func sanitize_save_name(raw_name: String) -> String:
	if sim != null and sim.has_method("sanitize_save_slot_name"):
		return str(sim.call("sanitize_save_slot_name", raw_name))
	var s := raw_name.strip_edges()
	for bad in ["..", "/", "\\", ":", "*", "?", "\"", "<", ">", "|"]:
		s = s.replace(bad, "_")
	s = s.strip_edges()
	if s == "":
		s = "save_game"
	return s.substr(0, 64)


func build_default_save_slot_name() -> String:
	var cname := "Партия"
	var date_str := "01.01.2026"
	if sim != null and sim.call("is_initialized"):
		var ci: Dictionary = sim.call("get_country_info", player_country_id)
		var cn := str(ci.get("name", "")).strip_edges()
		if cn != "":
			cname = cn
		var ws: Dictionary = sim.call("get_world_summary")
		var ds := str(ws.get("date", "")).strip_edges()
		if ds != "":
			date_str = ds
		else:
			date_str = "%02d.%02d.%04d" % [int(ws.get("day", 1)), int(ws.get("month", 1)), int(ws.get("year", 2026))]
	return sanitize_save_name("%s — %s" % [cname, date_str])


func build_save_players_array() -> Array:
	var out: Array = []
	var seen_tokens: Dictionary = {}
	if is_multiplayer and not mp_players.is_empty():
		var keys := mp_players.keys()
		keys.sort()
		for k in keys:
			var p: Dictionary = mp_players[k]
			var tok := str(p.get("token", ""))
			if tok != "":
				seen_tokens[tok] = true
			out.append({
				"nick": str(p.get("name", "Игрок")),
				"token": tok,
				"country_id": int(p.get("country_id", 0)),
				"country_name": str(p.get("country_name", "")),
				"role": str(p.get("role", "leader")),
			})
		for tok_k in mp_slots_by_token.keys():
			var tok_s := str(tok_k)
			if seen_tokens.has(tok_s):
				continue
			var sl: Dictionary = mp_slots_by_token[tok_k]
			out.append({
				"nick": str(sl.get("display_name", "Игрок")),
				"token": tok_s,
				"country_id": int(sl.get("country_id", 0)),
				"country_name": str(sl.get("country_name", "")),
				"role": str(sl.get("role", "leader")),
			})
		return out
	var cname := ""
	if sim != null and sim.call("is_initialized"):
		var ci: Dictionary = sim.call("get_country_info", player_country_id)
		cname = str(ci.get("name", ""))
	out.append({
		"nick": player_nickname,
		"token": player_token,
		"country_id": player_country_id,
		"country_name": cname,
		"role": "leader",
	})
	return out


func save_game_atomic(raw_slot_name: String, save_type: String = "manual") -> Dictionary:
	if sim == null or not sim.call("is_initialized"):
		return {"ok": false, "path": "", "slot_name": "", "game_date": "", "is_client_copy": false, "message": "Мир не инициализирован для сохранения."}
	var saves_dir := get_saves_dir()
	DirAccess.make_dir_recursive_absolute(saves_dir)

	var safe_slot := ""
	var stripped := raw_slot_name.strip_edges()
	if stripped == "":
		safe_slot = build_default_save_slot_name()
	elif save_type == "auto" or save_type == "mp_auto" or save_type == "quick":
		safe_slot = sanitize_save_name(stripped)
	else:
		var val := validate_save_name(stripped)
		if not bool(val.get("ok", false)):
			return {"ok": false, "path": "", "slot_name": "", "game_date": "", "is_client_copy": false, "message": str(val.get("error_ru", "Недопустимое название сохранения."))}
		safe_slot = str(val.get("sanitized", stripped))

	var is_client_copy := is_multiplayer and not is_host
	if is_client_copy:
		if not safe_slot.ends_with("[КОПИЯ]"):
			var base_lim := safe_slot.substr(0, 55).strip_edges()
			safe_slot = "%s [КОПИЯ]" % base_lim

	var path := "%s/%s.pwsave" % [saves_dir, safe_slot]
	var custom_flag := mp_is_custom_map or (sim.has_method("is_custom_map") and bool(sim.call("is_custom_map")))
	var stype := save_type
	if is_client_copy:
		stype = "client_copy"
	elif stype == "manual":
		if is_multiplayer:
			stype = "mp"
		elif custom_flag:
			stype = "custom_map"

	var players_arr := build_save_players_array()
	if sim.has_method("set_save_meta_players_json"):
		sim.call("set_save_meta_players_json", JSON.stringify(players_arr))

	var ws: Dictionary = sim.call("get_world_summary")
	var game_date := str(ws.get("date", ""))
	var meta_dict := {
		"slot_name": safe_slot,
		"save_type": stype,
		"main_country_id": player_country_id,
		"player_nick": player_nickname,
		"player_token": player_token,
		"players": players_arr,
		"is_custom_map": custom_flag,
	}
	var ok := false
	if sim.has_method("save_world_to_file_ex"):
		ok = bool(sim.call("save_world_to_file_ex", path, meta_dict))
	else:
		ok = bool(sim.call("save_world_to_file", path))
	if not ok:
		var detail := str(sim.call("get_last_save_error")) if sim.has_method("get_last_save_error") else ""
		var msg := "Ошибка записи сохранения «%s»%s" % [safe_slot, (": " + detail) if detail != "" else "."]
		return {"ok": false, "path": path, "slot_name": safe_slot, "game_date": game_date, "is_client_copy": is_client_copy, "message": msg}
	var ok_msg := "Сохранена локальная копия [КОПИЯ] (основную партию сохраняет хост): %s (%s)" % [safe_slot, game_date] if is_client_copy else "Партия сохранена: %s (%s)" % [safe_slot, game_date]
	return {"ok": true, "path": path, "slot_name": safe_slot, "game_date": game_date, "is_client_copy": is_client_copy, "message": ok_msg}


func save_game_atomic_async(raw_slot_name: String, save_type: String = "auto") -> Dictionary:
	if sim == null or not sim.call("is_initialized"):
		return {"ok": false, "queued": false, "message": "Мир не инициализирован для сохранения."}
	if not sim.has_method("save_world_to_file_async"):
		return save_game_atomic(raw_slot_name, save_type)
	if sim.has_method("is_async_save_busy") and bool(sim.call("is_async_save_busy")):
		return {"ok": true, "queued": false, "busy": true, "message": ""}

	var saves_dir := get_saves_dir()
	DirAccess.make_dir_recursive_absolute(saves_dir)
	var safe_slot := sanitize_save_name(raw_slot_name.strip_edges())
	if safe_slot == "":
		safe_slot = build_default_save_slot_name()

	var path := "%s/%s.pwsave" % [saves_dir, safe_slot]
	var custom_flag := mp_is_custom_map or (sim.has_method("is_custom_map") and bool(sim.call("is_custom_map")))
	var players_arr := build_save_players_array()
	if sim.has_method("set_save_meta_players_json"):
		sim.call("set_save_meta_players_json", JSON.stringify(players_arr))

	var meta_dict := {
		"slot_name": safe_slot,
		"save_type": save_type,
		"main_country_id": player_country_id,
		"player_nick": player_nickname,
		"player_token": player_token,
		"players": players_arr,
		"is_custom_map": custom_flag,
	}
	var queued := bool(sim.call("save_world_to_file_async", path, meta_dict))
	if not queued:
		var detail := str(sim.call("get_last_save_error")) if sim.has_method("get_last_save_error") else ""
		var msg := "Ошибка запуска автосохранения «%s»%s" % [safe_slot, (": " + detail) if detail != "" else "."]
		return {"ok": false, "queued": false, "message": msg}
	return {"ok": true, "queued": true, "path": path, "slot_name": safe_slot}


func _check_autosave_rollover() -> void:
	if autosave_interval_months <= 0 or sim == null or not sim.call("is_initialized"):
		return
	if is_multiplayer and not is_host:
		return
	var ws: Dictionary = sim.call("get_world_summary")
	var y := int(ws.get("year", 2026))
	var m := int(ws.get("month", 1))
	var ym := y * 12 + m
	if _last_autosave_ym < 0:
		_last_autosave_ym = ym
		return
	if ym - _last_autosave_ym < autosave_interval_months:
		return
	_last_autosave_ym = ym
	var slot_name := ""
	var stype := "auto"
	if is_multiplayer:
		mp_autosave_slot = (mp_autosave_slot % 5) + 1
		slot_name = "mp_autosave_%d" % mp_autosave_slot
		stype = "mp_auto"
	else:
		sp_autosave_slot = (sp_autosave_slot % 5) + 1
		slot_name = "autosave_%d" % sp_autosave_slot
		stype = "auto"
	if sim.has_method("save_world_to_file_async"):
		# Queue for next lightweight frame so month_roll calendar_eco and autosave serialization never stack on one frame!
		_pending_autosave_slot = slot_name
		_pending_autosave_type = stype
	else:
		var res := save_game_atomic(slot_name, stype)
		if bool(res.get("ok", false)):
			notification_received.emit("save", "Автосохранение выполнено: %s (%s)" % [slot_name, str(res.get("game_date", ""))])
		else:
			notification_received.emit("info_toast", str(res.get("message", "Ошибка автосохранения.")))


func list_all_saves(verify_crc: bool = false) -> Array:
	var saves_dir := get_saves_dir()
	DirAccess.make_dir_recursive_absolute(saves_dir)
	var items: Array = []
	var seen: Dictionary = {}
	var roots: Array[String] = []
	if saves_dir_override != "":
		roots.append(saves_dir)
	else:
		roots.append(saves_dir)
		roots.append("res://saves")
	for base: String in roots:
		var d := DirAccess.open(base)
		if d == null:
			continue
		d.list_dir_begin()
		var fn := d.get_next()
		while fn != "":
			if not d.current_is_dir() and fn.ends_with(".pwsave"):
				var full := base + "/" + fn
				if not seen.has(full):
					seen[full] = true
					var info: Dictionary = {}
					if sim != null and sim.has_method("inspect_save_file"):
						info = sim.call("inspect_save_file", full, verify_crc)
					else:
						info = {
							"path": full,
							"slot_name": fn.get_basename(),
							"valid": true,
							"status": "ready",
							"status_ru": "Готово",
							"save_type": "manual",
							"saved_at_unix": FileAccess.get_modified_time(full),
							"file_size_bytes": 0,
						}
					if int(info.get("saved_at_unix", 0)) <= 0:
						info["saved_at_unix"] = FileAccess.get_modified_time(full)
					info["is_builtin"] = (base == "res://saves")
					items.append(info)
			fn = d.get_next()
		d.list_dir_end()
	items.sort_custom(func(a: Dictionary, b: Dictionary) -> bool:
		var ta := int(a.get("saved_at_unix", 0))
		var tb := int(b.get("saved_at_unix", 0))
		if ta != tb:
			return ta > tb
		return str(a.get("slot_name", "")).naturalnocasecmp_to(str(b.get("slot_name", ""))) < 0
	)
	return items


func _atomic_rename_path(src_path: String, dst_path: String) -> bool:
	if sim != null and sim.has_method("atomic_rename_file"):
		return bool(sim.call("atomic_rename_file", src_path, dst_path))
	if FileAccess.file_exists(dst_path):
		DirAccess.remove_absolute(dst_path)
	return DirAccess.rename_absolute(src_path, dst_path) == OK


func _rewrite_meta_slot_name(meta_path: String, new_slot: String, update_timestamp: bool = false) -> void:
	if not FileAccess.file_exists(meta_path):
		return
	var f := FileAccess.open(meta_path, FileAccess.READ)
	if f == null:
		return
	var parsed = JSON.parse_string(f.get_as_text())
	f.close()
	if not (parsed is Dictionary):
		return
	parsed["slot_name"] = new_slot
	if update_timestamp:
		var now_u := int(Time.get_unix_time_from_system())
		parsed["saved_at_unix"] = now_u
		var dt := Time.get_datetime_dict_from_system()
		parsed["saved_at_str"] = "%02d.%02d.%04d %02d:%02d" % [
			int(dt.get("day", 1)), int(dt.get("month", 1)), int(dt.get("year", 2026)),
			int(dt.get("hour", 0)), int(dt.get("minute", 0))
		]
	var tmp := meta_path + ".tmp"
	var wf := FileAccess.open(tmp, FileAccess.WRITE)
	if wf != null:
		wf.store_string(JSON.stringify(parsed))
		wf.flush()
		wf.close()
		if not _atomic_rename_path(tmp, meta_path):
			DirAccess.remove_absolute(tmp)


func rename_save_slot(old_path: String, new_raw_name: String) -> Dictionary:
	if not FileAccess.file_exists(old_path):
		return {"ok": false, "new_path": old_path, "slot_name": "", "message": "Файл сохранения не найден."}
	if old_path.begins_with("res://"):
		return {"ok": false, "new_path": old_path, "slot_name": "", "message": "Встроенное сохранение нельзя переименовать."}
	var val := validate_save_name(new_raw_name)
	if not bool(val.get("ok", false)):
		return {"ok": false, "new_path": old_path, "slot_name": "", "message": str(val.get("error_ru", "Недопустимое название сохранения."))}
	var safe := str(val.get("sanitized", ""))
	var dir_path := old_path.get_base_dir()
	var new_path := "%s/%s.pwsave" % [dir_path, safe]
	if new_path == old_path:
		return {"ok": true, "new_path": new_path, "slot_name": safe, "message": "Название не изменено."}
	if FileAccess.file_exists(new_path):
		return {"ok": false, "new_path": old_path, "slot_name": safe, "message": "Сохранение с именем «%s» уже существует." % safe}
	if not _atomic_rename_path(old_path, new_path):
		return {"ok": false, "new_path": old_path, "slot_name": safe, "message": "Не удалось переименовать файл сохранения."}
	if FileAccess.file_exists(old_path + ".meta"):
		_atomic_rename_path(old_path + ".meta", new_path + ".meta")
		_rewrite_meta_slot_name(new_path + ".meta", safe, false)
	if FileAccess.file_exists(old_path + ".bak"):
		_atomic_rename_path(old_path + ".bak", new_path + ".bak")
	if loaded_save_path == old_path:
		loaded_save_path = new_path
		mp_save_name = safe
	return {"ok": true, "new_path": new_path, "slot_name": safe, "message": "Сохранение переименовано в «%s»." % safe}


func duplicate_save_slot(src_path: String) -> Dictionary:
	if not FileAccess.file_exists(src_path):
		return {"ok": false, "new_path": "", "slot_name": "", "message": "Исходный файл сохранения не найден."}
	var saves_dir := get_saves_dir()
	DirAccess.make_dir_recursive_absolute(saves_dir)
	var base_name := src_path.get_file().get_basename()
	var cand_slot := sanitize_save_name(base_name + "_копия")
	var idx := 2
	while FileAccess.file_exists("%s/%s.pwsave" % [saves_dir, cand_slot]):
		cand_slot = sanitize_save_name("%s_копия_%d" % [base_name, idx])
		idx += 1
	var dst_path := "%s/%s.pwsave" % [saves_dir, cand_slot]
	var err := DirAccess.copy_absolute(src_path, dst_path)
	if err != OK:
		return {"ok": false, "new_path": "", "slot_name": cand_slot, "message": "Не удалось дублировать файл сохранения."}
	if FileAccess.file_exists(src_path + ".meta"):
		DirAccess.copy_absolute(src_path + ".meta", dst_path + ".meta")
		_rewrite_meta_slot_name(dst_path + ".meta", cand_slot, true)
	return {"ok": true, "new_path": dst_path, "slot_name": cand_slot, "message": "Создана копия: %s" % cand_slot}


func delete_save_slot(path: String) -> Dictionary:
	if path.begins_with("res://"):
		return {"ok": false, "message": "Встроенное сохранение нельзя удалить."}
	var removed := false
	for p in [path, path + ".meta", path + ".bak", path + ".tmp"]:
		if FileAccess.file_exists(p):
			if DirAccess.remove_absolute(p) == OK:
				removed = true
	if not removed:
		return {"ok": false, "message": "Не удалось удалить файл сохранения."}
	if loaded_save_path == path:
		loaded_save_path = ""
	return {"ok": true, "message": "Сохранение удалено."}


func open_saves_folder() -> void:
	var saves_dir := get_saves_dir()
	DirAccess.make_dir_recursive_absolute(saves_dir)
	OS.shell_open(ProjectSettings.globalize_path(saves_dir))


func _extract_legacy_save_countries_brief(save_path: String) -> Dictionary:
	var res := {"countries_brief": [], "alive_countries_count": 0, "wars_count": 0, "world_seed": 0, "is_custom_map": false, "players": []}
	if not ClassDB.class_exists("PixelWarSim"):
		return res
	var tmp_sim: Node = ClassDB.instantiate("PixelWarSim")
	if tmp_sim == null:
		return res
	if bool(tmp_sim.call("load_world_from_file", save_path)):
		var clist: Array = tmp_sim.call("get_all_countries_summary")
		var brief: Array = []
		for c in clist:
			if c is Dictionary:
				brief.append(c)
		res["countries_brief"] = brief
		res["alive_countries_count"] = brief.size()
		var ws: Dictionary = tmp_sim.call("get_world_summary")
		res["wars_count"] = int(ws.get("wars_count", ws.get("active_wars", 0)))
		if tmp_sim.has_method("get_random_seed"):
			res["world_seed"] = int(tmp_sim.call("get_random_seed"))
		if tmp_sim.has_method("is_custom_map"):
			res["is_custom_map"] = bool(tmp_sim.call("is_custom_map"))
		if tmp_sim.has_method("get_save_meta_players_json"):
			var pj_str := str(tmp_sim.call("get_save_meta_players_json"))
			if pj_str != "":
				var pj = JSON.parse_string(pj_str)
				if pj is Array:
					res["players"] = pj
	tmp_sim.free()
	return res


func host_set_lobby_save(save_path: String) -> Dictionary:
	if not is_host:
		return {"ok": false, "meta": {}, "message": "Только хост может выбирать сохранение для лобби."}
	if save_path == "":
		mp_lobby_save_meta = {}
		mp_from_save = false
		mp_save_name = ""
		mp_is_custom_map = false
		loaded_save_path = ""
		_mp_lobby_save_rev += 1
		if radmin != null and is_multiplayer and net != null and net.call("is_server_running"):
			var host_cname := str(mp_players.get(0, {}).get("country_name", "Россия"))
			radmin.call("start_beacon_host", active_room_name, 26777, "Современный мир", maxi(1, mp_players.size()), 8, false, host_cname)
		mp_lobby_save_changed.emit({})
		host_broadcast_roster(true)
		return {"ok": true, "meta": {}, "message": "Режим новой партии восстановлен."}

	if sim == null or not sim.has_method("inspect_save_file"):
		return {"ok": false, "meta": {}, "message": "Модуль проверки сохранений недоступен."}
	var insp: Dictionary = sim.call("inspect_save_file", save_path, true)
	if not bool(insp.get("valid", false)):
		return {"ok": false, "meta": {}, "message": str(insp.get("error_ru", "Файл сохранения повреждён или несовместим."))}

	# Legacy save without sidecar countries_brief: extract live roster & players safely via isolated temporary sim!
	var cbrief: Array = insp.get("countries_brief", [])
	if cbrief.is_empty():
		var leg := _extract_legacy_save_countries_brief(save_path)
		insp["countries_brief"] = leg["countries_brief"]
		if int(insp.get("alive_countries_count", 0)) <= 0:
			insp["alive_countries_count"] = int(leg["alive_countries_count"])
		if int(insp.get("wars_count", 0)) <= 0:
			insp["wars_count"] = int(leg["wars_count"])
		if int(insp.get("world_seed", 0)) <= 0:
			insp["world_seed"] = int(leg["world_seed"])
		if (insp.get("players", []) as Array).is_empty() and not (leg.get("players", []) as Array).is_empty():
			insp["players"] = leg["players"]
		insp["is_custom_map"] = bool(insp.get("is_custom_map", false)) or bool(leg["is_custom_map"])
		cbrief = insp["countries_brief"]

	mp_lobby_save_meta = insp.duplicate(true)
	mp_from_save = true
	loaded_save_path = save_path
	_mp_lobby_save_rev += 1
	mp_save_name = str(insp.get("slot_name", save_path.get_file().get_basename()))
	mp_is_custom_map = bool(insp.get("is_custom_map", false))
	if insp.has("difficulty"):
		difficulty = clampi(int(insp.get("difficulty", difficulty)), 0, 4)
	var sv_seed := int(insp.get("world_seed", 0))
	if sv_seed > 0:
		mp_random_seed = sv_seed

	# Auto-assign host & connected lobby peers to their saved countries (or first alive country if theirs was annexed!)
	if not cbrief.is_empty():
		var alive_map: Dictionary = {}
		for cb in cbrief:
			if cb is Dictionary:
				alive_map[int(cb.get("id", 0))] = str(cb.get("name", ""))
		var saved_players: Array = insp.get("players", [])
		mp_country_owners.clear()
		var pkeys := mp_players.keys()
		pkeys.sort()
		for pid_v in pkeys:
			var pid := int(pid_v)
			var p: Dictionary = mp_players[pid]
			var ptok := str(p.get("token", ""))
			var pnick := str(p.get("name", ""))
			var cur_cid := int(p.get("country_id", 0))
			var chosen_cid := 0
			for sp in saved_players:
				if sp is Dictionary:
					var sp_cid := int(sp.get("country_id", 0))
					var sp_tok := str(sp.get("token", ""))
					var sp_nick := str(sp.get("nick", ""))
					if sp_cid > 0 and alive_map.has(sp_cid) and not mp_country_owners.has(sp_cid):
						if (sp_tok != "" and sp_tok == ptok) or (sp_nick != "" and sp_nick.to_lower() == pnick.to_lower()):
							chosen_cid = sp_cid
							break
			if chosen_cid == 0 and cur_cid > 0 and alive_map.has(cur_cid) and not mp_country_owners.has(cur_cid):
				chosen_cid = cur_cid
			if chosen_cid == 0:
				for cb in cbrief:
					if cb is Dictionary:
						var ccid := int(cb.get("id", 0))
						if ccid > 0 and not mp_country_owners.has(ccid):
							chosen_cid = ccid
							break
			if chosen_cid > 0:
				p["country_id"] = chosen_cid
				p["country_name"] = str(alive_map.get(chosen_cid, ""))
				p["role"] = "leader"
				mp_country_owners[chosen_cid] = pid
				if pid == 0:
					player_country_id = chosen_cid
				if ptok != "" and mp_slots_by_token.has(ptok):
					mp_slots_by_token[ptok]["country_id"] = chosen_cid
					mp_slots_by_token[ptok]["country_name"] = p["country_name"]
					mp_slots_by_token[ptok]["role"] = "leader"

	if radmin != null:
		var host_cname := str(mp_players.get(0, {}).get("country_name", "Россия"))
		var map_lbl := "Своя карта" if mp_is_custom_map else "Современный мир"
		radmin.call("start_beacon_host", active_room_name, 26777, map_lbl, maxi(1, mp_players.size()), 8, true, host_cname)

	mp_lobby_save_changed.emit(mp_lobby_save_meta)
	host_broadcast_roster(true)
	return {"ok": true, "meta": mp_lobby_save_meta, "message": "Сохранение «%s» выбрано для сетевой партии." % mp_save_name}


func host_load_save_mid_match(save_path: String) -> Dictionary:
	if sim == null or not is_host:
		return {"ok": false, "message": "В сетевой партии загрузку сохранения выполняет только хост."}
	if not FileAccess.file_exists(save_path):
		return {"ok": false, "message": "Файл сохранения не найден."}
	var insp: Dictionary = {}
	if sim.has_method("inspect_save_file"):
		insp = sim.call("inspect_save_file", save_path, true)
		if not bool(insp.get("valid", false)):
			return {"ok": false, "message": "Не удалось загрузить сохранение: %s" % str(insp.get("error_ru", "файл повреждён"))}

	var prev_speed := game_speed
	game_speed = 0
	var ok := bool(sim.call("load_world_from_file", save_path))
	if not ok:
		game_speed = prev_speed
		var detail := str(sim.call("get_last_save_error")) if sim.has_method("get_last_save_error") else ""
		return {"ok": false, "message": "Не удалось загрузить сохранение «%s»%s" % [save_path.get_file(), (": " + detail) if detail != "" else "."]}

	mp_from_save = true
	loaded_save_path = save_path
	mp_save_name = str(insp.get("slot_name", save_path.get_file().get_basename()))
	if not insp.is_empty():
		mp_lobby_save_meta = insp.duplicate(true)
		_mp_lobby_save_rev += 1
	var ws: Dictionary = sim.call("get_world_summary")
	if ws.has("difficulty"):
		difficulty = clampi(int(ws.get("difficulty", difficulty)), 0, 4)
	if sim.has_method("get_random_seed"):
		mp_random_seed = int(sim.call("get_random_seed"))
	if sim.has_method("is_custom_map"):
		mp_is_custom_map = bool(sim.call("is_custom_map"))
		game_mode = "custom_map" if mp_is_custom_map else "modern_world"
	if sim.has_method("is_dynamic_world_mode"):
		dynamic_world_mode = bool(sim.call("is_dynamic_world_mode"))
	if sim.has_method("get_sandbox_settings"):
		sandbox_config = sim.call("get_sandbox_settings")
	_last_autosave_ym = -1

	# Match players to their saved countries FIRST (token or nick), then fall back to current or first alive!
	var saved_players: Array = insp.get("players", [])
	if saved_players.is_empty() and sim.has_method("get_save_meta_players_json"):
		var pj = JSON.parse_string(str(sim.call("get_save_meta_players_json")))
		if pj is Array:
			saved_players = pj
	var alive_map: Dictionary = {}
	for cb in sim.call("get_all_countries_summary"):
		if cb is Dictionary:
			alive_map[int(cb.get("id", 0))] = str(cb.get("name", ""))
	if is_multiplayer and not alive_map.is_empty():
		mp_country_owners.clear()
		var pkeys := mp_players.keys()
		pkeys.sort()
		for pid_v in pkeys:
			var pid := int(pid_v)
			var p: Dictionary = mp_players[pid]
			var ptok := str(p.get("token", ""))
			var pnick := str(p.get("name", ""))
			var cur_cid := int(p.get("country_id", 0))
			var chosen := 0
			for sp in saved_players:
				if sp is Dictionary:
					var scid := int(sp.get("country_id", 0))
					if scid > 0 and alive_map.has(scid) and not mp_country_owners.has(scid):
						if (str(sp.get("token", "")) != "" and str(sp.get("token", "")) == ptok) or (str(sp.get("nick", "")) != "" and str(sp.get("nick", "")).to_lower() == pnick.to_lower()):
							chosen = scid
							break
			if chosen == 0 and cur_cid > 0 and alive_map.has(cur_cid) and not mp_country_owners.has(cur_cid):
				chosen = cur_cid
			if chosen == 0:
				for acid in alive_map.keys():
					if not mp_country_owners.has(int(acid)):
						chosen = int(acid)
						break
			if chosen > 0:
				p["country_id"] = chosen
				p["country_name"] = str(alive_map.get(chosen, ""))
				mp_country_owners[chosen] = pid
				if pid == 0:
					player_country_id = chosen
				if ptok != "" and mp_slots_by_token.has(ptok):
					mp_slots_by_token[ptok]["country_id"] = chosen
					mp_slots_by_token[ptok]["country_name"] = p["country_name"]
	elif not alive_map.is_empty():
		var main_cid := int(insp.get("main_country_id", 0))
		if main_cid > 0 and alive_map.has(main_cid):
			player_country_id = main_cid
		elif not alive_map.has(player_country_id):
			player_country_id = int(alive_map.keys()[0])

	sim.call("set_human_country", player_country_id)
	sync_co_op_members_to_sim()

	if is_multiplayer and net != null and net.call("is_server_running"):
		host_begin_match_sync(mp_random_seed, maxi(1, prev_speed))
	else:
		game_speed = maxi(1, prev_speed)

	session_reloaded_from_save.emit(mp_save_name)
	state_updated.emit()
	return {"ok": true, "message": "Сохранение «%s» загружено." % mp_save_name}
