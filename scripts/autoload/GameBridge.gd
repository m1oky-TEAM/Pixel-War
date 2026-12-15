extends Node
## Central autoload bridge connecting Godot UI/Map scenes to the native C++20 GDExtension core.

signal state_updated()
signal map_dirty(dirty_rect: Rect2i)
signal notification_received(category: String, message: String)
signal nuke_launched(from_pos: Vector2, to_pos: Vector2, attacker_id: int, target_id: int)
signal lobby_discovered(servers: Array)
signal network_status_changed(status: String)
signal lobby_peer_connected(peer_id: int)
signal lobby_peer_disconnected(peer_id: int)
signal lobby_state_received(state: Dictionary)
signal lobby_client_update_received(peer_id: int, update: Dictionary)
signal lobby_match_started(cfg: Dictionary)

var sim: Node = null
var net: Node = null
var radmin: Node = null
var native_loaded: bool = false

var player_country_id: int = 1
var is_multiplayer: bool = false
var is_host: bool = true
var game_mode: String = "modern_world" # "modern_world" or "custom_map"
var difficulty: int = 1 # 0=Easy, 1=Normal, 2=Hard, 3=VeryHard, 4=Nightmare
var game_speed: int = 1 # 0=Paused, 1..5
var sim_tick_accumulator: float = 0.0
var sim_tick_rate: float = 12.0 # Fixed 12 Hz C++20 simulation tick decoupled from 60 FPS rendering
var _hud_timer: float = 0.0
var cam_pan_sensitivity: float = 1.0
var cam_zoom_speed: float = 1.0
var active_room_name: String = "Партия Pixel-War"


func _ready() -> void:
	_init_native_modules()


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


func _physics_process(delta: float) -> void:
	if net != null and net.has_method("poll_network"):
		net.call("poll_network")
		_process_network_messages()
	if radmin != null and radmin.has_method("poll_discovery"):
		radmin.call("poll_discovery")
	if sim == null or not sim.call("is_initialized"):
		return
	if game_speed > 0 and (not is_multiplayer or is_host):
		var speeds: Array[float] = [0.0, 1.0, 1.8, 3.0, 5.0, 8.0]
		var speed_mult: float = speeds[clampi(game_speed, 0, 5)]
		sim_tick_accumulator += delta * sim_tick_rate * speed_mult
		var steps := mini(int(sim_tick_accumulator), 2)
		if steps > 0:
			sim_tick_accumulator = minf(sim_tick_accumulator - float(steps), 2.0)
			for _i in range(steps):
				sim.call("step_tick")
			if is_multiplayer and is_host and net != null and net.call("is_server_running"):
				var delta_bytes: PackedByteArray = sim.call("pop_network_delta")
				if delta_bytes.size() > 0:
					net.call("broadcast_state_delta", delta_bytes)
	_hud_timer += delta
	if _hud_timer >= 0.16: # Smooth ~6 Hz HUD & GPU dirty-chunk update
		_hud_timer = 0.0
		state_updated.emit()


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

		if ptype == 10:
			lobby_peer_connected.emit(peer_id)
			continue
		elif ptype == 11:
			lobby_peer_disconnected.emit(peer_id)
			continue
		elif ptype == 5 and is_host:
			var parsed_u = JSON.parse_string(payload.get_string_from_utf8())
			if parsed_u is Dictionary:
				lobby_client_update_received.emit(peer_id, parsed_u)
			continue
		elif ptype == 6 and not is_host:
			var parsed_s = JSON.parse_string(payload.get_string_from_utf8())
			if parsed_s is Dictionary:
				lobby_state_received.emit(parsed_s)
			continue
		elif ptype == 7 and not is_host:
			var parsed_st = JSON.parse_string(payload.get_string_from_utf8())
			if parsed_st is Dictionary:
				lobby_match_started.emit(parsed_st)
			continue

		if sim == null:
			continue
		if is_host and ptype == 1: # Client Command -> Server authoritative execution
			var cmd_str := payload.get_string_from_utf8()
			var parsed = JSON.parse_string(cmd_str)
			if parsed is Dictionary:
				execute_authoritative_command(parsed, peer_id)
		elif not is_host and ptype == 2: # State delta from server
			sim.call("apply_network_delta", payload)
		elif not is_host and ptype == 3: # Full compressed .pwsave snapshot from host
			sim.call("deserialize_world_bytes", payload)
			sim.call("set_human_country", player_country_id)
			notification_received.emit("network", "Синхронизация мира с хостом завершена")
			state_updated.emit()
		elif is_host and ptype == 4: # Client requests full world snapshot (e.g. joining loaded save)
			if sim.call("is_initialized"):
				var snap: PackedByteArray = sim.call("serialize_world_bytes")
				net.call("send_full_snapshot_to_peer", peer_id, snap)


func send_lobby_client_update(country_id: int, country_name: String, ready: bool, player_name: String) -> void:
	if net == null or not net.has_method("send_lobby_packet_to_server"):
		return
	var d := {
		"country_id": country_id,
		"country_name": country_name,
		"ready": ready,
		"player_name": player_name,
	}
	net.call("send_lobby_packet_to_server", 5, JSON.stringify(d).to_utf8_buffer())


func broadcast_lobby_state(state: Dictionary) -> void:
	if net == null or not net.has_method("broadcast_lobby_packet"):
		return
	net.call("broadcast_lobby_packet", 6, JSON.stringify(state).to_utf8_buffer())


func broadcast_lobby_start(cfg: Dictionary) -> void:
	if net == null or not net.has_method("broadcast_lobby_packet"):
		return
	net.call("broadcast_lobby_packet", 7, JSON.stringify(cfg).to_utf8_buffer())


func submit_command(cmd: Dictionary) -> void:
	cmd["country_id"] = cmd.get("country_id", player_country_id)
	if is_multiplayer and not is_host and net != null:
		var raw := JSON.stringify(cmd).to_utf8_buffer()
		net.call("send_command_to_server", raw)
	else:
		execute_authoritative_command(cmd, 0)


func execute_authoritative_command(cmd: Dictionary, _peer_id: int) -> void:
	if sim == null:
		return
	var action: String = str(cmd.get("action", ""))
	var cid: int = int(cmd.get("country_id", player_country_id))
	match action:
		"build":
			sim.call("cmd_build_in_region", cid, int(cmd.get("region_id", 0)), str(cmd.get("building", "")), int(cmd.get("count", 1)))
		"research":
			sim.call("cmd_start_research", cid, str(cmd.get("tech_id", "")))
		"train_unit":
			sim.call("cmd_train_unit", cid, str(cmd.get("unit_type", "infantry")), int(cmd.get("region_id", 0)), str(cmd.get("variant_name", "")))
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
			var uids := PackedInt32Array()
			for uid in uids_raw:
				uids.append(int(uid))
			sim.call("cmd_submit_lasso_for_units", cid, poly2, bool(cmd.get("arrow_mode", false)), uids)
		"move_unit":
			sim.call("cmd_move_unit", cid, int(cmd.get("unit_id", -1)), float(cmd.get("x", 0.0)), float(cmd.get("y", 0.0)))
		"move_units_group":
			var guids_raw: Array = cmd.get("unit_ids", [])
			var guids := PackedInt32Array()
			for uid in guids_raw:
				guids.append(int(uid))
			sim.call("cmd_move_units_group", cid, guids, float(cmd.get("x", 0.0)), float(cmd.get("y", 0.0)))
		"nuke_strike":
			var tx := float(cmd.get("x", 0.0))
			var ty := float(cmd.get("y", 0.0))
			var ok: bool = sim.call("cmd_launch_nuke", cid, tx, ty, bool(cmd.get("strategic", true)))
			if ok:
				var c_info: Dictionary = sim.call("get_country_info", cid)
				nuke_launched.emit(Vector2(float(c_info.get("cap_x", tx)), float(c_info.get("cap_y", ty))), Vector2(tx, ty), cid, int(cmd.get("target_country", 0)))
		"diplomacy":
			sim.call("cmd_diplomacy_action", cid, int(cmd.get("target_id", 0)), str(cmd.get("diplo_type", "")), str(cmd.get("extra", "")))
		"law_change":
			sim.call("cmd_set_government_and_laws", cid, str(cmd.get("gov", "")), int(cmd.get("conscription", -1)), int(cmd.get("tax", -1)))
		"create_alliance":
			sim.call("cmd_create_alliance", cid, str(cmd.get("name", "Новый Блок")), str(cmd.get("emblem", "shield")), str(cmd.get("color", "#3B82F6")))
		"create_unit_variant":
			sim.call("cmd_create_unit_variant", cid, str(cmd.get("base_type", "mbt")), str(cmd.get("name", "Model-X")), float(cmd.get("atk_bonus", 1.15)), float(cmd.get("def_bonus", 1.10)), float(cmd.get("spd_bonus", 1.05)))
		"update_passport":
			sim.call("cmd_update_country_passport", cid, cmd.get("passport", {}))
		"suppress_colony":
			sim.call("cmd_suppress_colony", cid, int(cmd.get("colony_id", 0)))
		"mobilize":
			sim.call("cmd_mobilize_citizens", cid, int(cmd.get("count", 0)))
		"demobilize":
			sim.call("cmd_demobilize_citizens", cid, int(cmd.get("count", 0)))
	state_updated.emit()
