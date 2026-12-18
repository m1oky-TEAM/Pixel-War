extends Node
## Central autoload bridge connecting Godot UI/Map scenes to the native C++20 GDExtension core,
## ENet multiplayer transport, Radmin VPN + UPnP discovery, player profiles, and Co-op country sharing.

signal state_updated()
signal map_dirty(dirty_rect: Rect2i)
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

const GAME_VERSION := "1.0"
const PROFILE_CFG_PATH := "user://player_profile.cfg"

var sim: PixelWarSim = null
var net: Node = null
var radmin: Node = null
var native_loaded: bool = false

# Player Profile (persistent)
var player_nickname: String = "Командир"
var cam_pan_sensitivity: float = 1.0
var cam_zoom_speed: float = 1.0

# Match & Multiplayer Session State
var player_country_id: int = 1
var is_multiplayer: bool = false
var is_host: bool = true
var mp_in_match: bool = false
var my_peer_id: int = 0
var mp_handshake_done: bool = false
var active_room_name: String = "Партия Pixel-War"
var room_password: String = "" # Host active password OR client pending password
var pending_connect_password: String = ""
var mp_random_seed: int = 20260401
var mp_players: Dictionary = {} # peer_id (int) -> {id, name, country_id, country_name, role, ready, ping_ms}
var mp_country_owners: Dictionary = {} # country_id (int) -> leader_peer_id (int)
var coop_cursors: Dictionary = {} # peer_id (int) -> {nickname, country_id, x, y, box_active, bx0, by0, bx1, by1, tool_mode, updated_ms}

var game_mode: String = "modern_world" # "modern_world" or "custom_map"
var difficulty: int = 1 # 0=Easy, 1=Normal, 2=Hard, 3=VeryHard, 4=Nightmare
var game_speed: int = 1 # 0=Paused, 1..5
var sim_tick_accumulator: float = 0.0
var sim_tick_rate: float = 12.0
var _hud_timer: float = 0.0
var _ping_sync_timer: float = 0.0
var _delta_push_pending: bool = false


func _ready() -> void:
	_load_profile()
	_init_native_modules()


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
		cam_pan_sensitivity = clampf(float(cfg.get_value("controls", "cam_pan", 1.0)), 0.5, 2.0)
		cam_zoom_speed = clampf(float(cfg.get_value("controls", "cam_zoom", 1.0)), 0.6, 1.8)
		var saved_vol := float(cfg.get_value("audio", "volume_pct", 65.0))
		if AudioSynth != null and AudioSynth.has_method("set_volume_percent"):
			AudioSynth.set_volume_percent(saved_vol)


func save_profile() -> void:
	var cfg := ConfigFile.new()
	cfg.set_value("profile", "nickname", player_nickname)
	cfg.set_value("controls", "cam_pan", cam_pan_sensitivity)
	cfg.set_value("controls", "cam_zoom", cam_zoom_speed)
	if AudioSynth != null and AudioSynth.has_method("get_volume_percent"):
		cfg.set_value("audio", "volume_pct", AudioSynth.get_volume_percent())
	cfg.save(PROFILE_CFG_PATH)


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
		sim = ClassDB.instantiate("PixelWarSim") as PixelWarSim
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
	mp_players.clear()
	mp_country_owners.clear()
	coop_cursors.clear()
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

	if game_speed > 0 and (not is_multiplayer or is_host):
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
			sim_tick_accumulator = maxf(0.0, sim_tick_accumulator - float(ran))
			if is_multiplayer and is_host and net != null and net.call("is_server_running"):
				var delta_bytes: PackedByteArray = sim.pop_network_delta()
				if delta_bytes.size() > 0:
					net.call("broadcast_state_delta", delta_bytes)
				_delta_push_pending = false
	if _delta_push_pending and is_multiplayer and is_host and net != null and net.call("is_server_running"):
		# Always push authoritative deltas immediately right after any player command (even between sim steps or while paused!)
		var p_delta: PackedByteArray = sim.pop_network_delta()
		if p_delta.size() > 0:
			net.call("broadcast_state_delta", p_delta)
		_delta_push_pending = false

	_hud_timer += dt
	var hud_interval: float = 0.20 if game_speed >= 4 else 0.16
	if _hud_timer >= hud_interval:
		_hud_timer = 0.0
		_prune_stale_coop_cursors()
		state_updated.emit()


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
		elif ptype == 7 and not is_host: # MATCH_START
			var parsed_st = JSON.parse_string(payload.get_string_from_utf8())
			if parsed_st is Dictionary:
				_client_apply_match_start(parsed_st)
				lobby_match_started.emit(parsed_st)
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
							if bool(res.get("ok", false)) and net != null and net.call("is_server_running"):
								var snap_d: PackedByteArray = sim.call("serialize_world_bytes")
								if snap_d.size() > 0:
									net.call("broadcast_full_snapshot", snap_d)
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
					var res2: Dictionary = sim.call("cmd_execute_territory_deal", deal_d, true)
					if bool(res2.get("ok", false)) and net != null and net.call("is_server_running"):
						var snap_d2: PackedByteArray = sim.call("serialize_world_bytes")
						if snap_d2.size() > 0:
							net.call("broadcast_full_snapshot", snap_d2)
					if net != null and net.has_method("broadcast_lobby_packet"):
						var res_pkt := {"done": true, "ok": bool(res2.get("ok", false)), "message": str(res2.get("message", ""))}
						net.call("broadcast_lobby_packet", 9, JSON.stringify(res_pkt).to_utf8_buffer())
					territory_deal_resolved.emit(bool(res2.get("ok", false)), str(res2.get("message", "")))
					state_updated.emit()
				elif bool(parsed_dr.get("done", false)):
					territory_deal_resolved.emit(bool(parsed_dr.get("ok", false)), str(parsed_dr.get("message", "")))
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
		elif not is_host and ptype == 2: # STATE_DELTA from host
			sim.call("apply_network_delta", payload)
			state_updated.emit()
		elif not is_host and ptype == 3: # FULL_SNAPSHOT from host
			sim.call("deserialize_world_bytes", payload)
			sim.call("set_human_country", player_country_id)
			sync_co_op_members_to_sim()
			notification_received.emit("network", "Синхронизация мира с хостом завершена")
			country_context_changed.emit(player_country_id)
			state_updated.emit()
		elif is_host and ptype == 4: # REQUEST_SNAPSHOT from client
			if sim.call("is_initialized"):
				var snap: PackedByteArray = sim.call("serialize_world_bytes")
				net.call("send_full_snapshot_to_peer", peer_id, snap)


# =========================================================================
# HANDSHAKE, LOBBY ROSTER & CO-OP COUNTRY SHARING LOGIC
# =========================================================================
func _send_client_handshake() -> void:
	if net == null:
		return
	var hs := {
		"nickname": player_nickname,
		"version": GAME_VERSION,
		"password": pending_connect_password,
		"country_id": player_country_id,
		"country_name": "",
	}
	net.call("send_lobby_packet_to_server", 12, JSON.stringify(hs).to_utf8_buffer())


func _host_handle_handshake(peer_id: int, hs: Dictionary) -> void:
	var client_ver := str(hs.get("version", ""))
	var client_pw := str(hs.get("password", ""))
	var client_nick := str(hs.get("nickname", "Игрок #%d" % peer_id)).strip_edges().replace("|", " ").substr(0, 20)
	if client_nick == "":
		client_nick = "Игрок #%d" % peer_id

	# 1. Verify version & optional room password
	if client_ver != "" and client_ver != GAME_VERSION:
		var rej_v := {"ok": false, "reason": "Несовместимая версия игры (нужна v%s)" % GAME_VERSION}
		net.call("send_lobby_packet_to_peer", peer_id, 13, JSON.stringify(rej_v).to_utf8_buffer())
		net.call("disconnect_peer", peer_id, 2)
		return
	if room_password != "" and client_pw != room_password:
		var rej_p := {"ok": false, "reason": "Неверный пароль комнаты"}
		net.call("send_lobby_packet_to_peer", peer_id, 13, JSON.stringify(rej_p).to_utf8_buffer())
		net.call("disconnect_peer", peer_id, 1)
		return

	# Ensure unique display nickname inside the room
	var final_nick := client_nick
	var suffix := 2
	while _is_nick_taken(final_nick, peer_id):
		final_nick = "%s (%d)" % [client_nick, suffix]
		suffix += 1

	# Assign initial unclaimed country (never steal host's or another player's country silently!)
	var req_cid := int(hs.get("country_id", 0))
	var chosen_cid := 0
	var chosen_role := "spectator"
	if req_cid > 0 and not mp_country_owners.has(req_cid):
		chosen_cid = req_cid
		chosen_role = "leader"
		mp_country_owners[chosen_cid] = peer_id
	else:
		# Pick a clean fallback country ID not already claimed (e.g., 2..20)
		for cand in [2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12]:
			if not mp_country_owners.has(cand):
				chosen_cid = cand
				chosen_role = "leader"
				mp_country_owners[chosen_cid] = peer_id
				break

	mp_players[peer_id] = {
		"id": peer_id,
		"name": final_nick,
		"country_id": chosen_cid,
		"country_name": str(hs.get("country_name", "")),
		"role": chosen_role,
		"ready": false,
		"ping_ms": int(net.call("get_peer_ping_ms", peer_id)) if net.has_method("get_peer_ping_ms") else 1,
	}

	var ack := {
		"ok": true,
		"your_peer_id": peer_id,
		"room_name": active_room_name,
		"in_match": mp_in_match,
		"assigned_country_id": chosen_cid,
		"assigned_role": chosen_role,
		"nickname": final_nick,
	}
	net.call("send_lobby_packet_to_peer", peer_id, 13, JSON.stringify(ack).to_utf8_buffer())

	_update_host_beacon_count()
	host_broadcast_roster()
	notification_received.emit("network", "Игрок %s подключился к комнате (%d/8)" % [final_nick, mp_players.size()])

	# Late joiner while match is already running: send MATCH_START + full snapshot right away!
	if mp_in_match and sim != null and sim.call("is_initialized"):
		if sim.has_method("set_human_countries"):
			sim.call("set_human_countries", get_all_human_country_ids())
		var start_cfg := {
			"random_seed": mp_random_seed,
			"difficulty": difficulty,
			"room_name": active_room_name,
			"players": _serialize_players_list(),
			"country_owners": _serialize_country_owners(),
			"late_join": true,
		}
		net.call("send_lobby_packet_to_peer", peer_id, 7, JSON.stringify(start_cfg).to_utf8_buffer())
		var snap: PackedByteArray = sim.call("serialize_world_bytes")
		if snap.size() > 0:
			net.call("send_full_snapshot_to_peer", peer_id, snap)


func _is_nick_taken(nick: String, ignore_peer: int) -> bool:
	for k in mp_players.keys():
		if int(k) == ignore_peer:
			continue
		if str(mp_players[k].get("name", "")).to_lower() == nick.to_lower():
			return true
	return false


func _client_handle_handshake_ack(ack: Dictionary) -> void:
	if bool(ack.get("ok", false)):
		my_peer_id = int(ack.get("your_peer_id", 1))
		mp_handshake_done = true
		active_room_name = str(ack.get("room_name", active_room_name))
		var assigned_cid := int(ack.get("assigned_country_id", 0))
		if assigned_cid > 0:
			player_country_id = assigned_cid
		handshake_accepted.emit(my_peer_id, active_room_name, bool(ack.get("in_match", false)))
	else:
		mp_handshake_done = false
		var reason := str(ack.get("reason", "Подключение отклонено сервером"))
		if net != null:
			net.call("disconnect_all")
		handshake_rejected.emit(reason)


func _host_handle_peer_disconnected(peer_id: int) -> void:
	if not mp_players.has(peer_id):
		return
	var p: Dictionary = mp_players[peer_id]
	var pname := str(p.get("name", "Игрок"))
	var old_cid := int(p.get("country_id", 0))
	mp_players.erase(peer_id)
	coop_cursors.erase(peer_id)

	# If disconnecting peer was Leader of a country, promote first remaining co-ruler (if any), else free the country!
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

	if mp_in_match and sim != null and sim.call("is_initialized") and sim.has_method("set_human_countries"):
		sim.call("set_human_countries", get_all_human_country_ids())
	_update_host_beacon_count()
	host_broadcast_roster()
	notification_received.emit("network", "Игрок %s покинул комнату" % pname)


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
		# Client can ONLY directly claim an UNOCCUPIED country; occupied countries require Co-op request!
		if not mp_country_owners.has(req_cid):
			_release_player_country_slot(peer_id)
			p["country_id"] = req_cid
			p["country_name"] = req_cname
			p["role"] = "leader"
			mp_country_owners[req_cid] = peer_id
	elif req_cid == cur_cid and req_cname != "":
		p["country_name"] = req_cname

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
	coop_cursors.clear()

	mp_players[0] = {
		"id": 0,
		"name": player_nickname,
		"country_id": country_id,
		"country_name": country_name,
		"role": "leader",
		"ready": true,
		"ping_ms": 0,
	}
	mp_country_owners[country_id] = 0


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


func host_broadcast_roster() -> void:
	if not is_host:
		return
	sync_co_op_members_to_sim()
	var state := {
		"room_name": active_room_name,
		"difficulty": difficulty,
		"has_password": room_password != "",
		"in_match": mp_in_match,
		"players": _serialize_players_list(),
		"country_owners": _serialize_country_owners(),
	}
	if net != null and net.has_method("broadcast_lobby_packet"):
		net.call("broadcast_lobby_packet", 6, JSON.stringify(state).to_utf8_buffer())
	mp_roster_changed.emit()


func _client_apply_roster_state(state: Dictionary) -> void:
	active_room_name = str(state.get("room_name", active_room_name))
	difficulty = int(state.get("difficulty", difficulty))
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
	if player_country_id != old_cid:
		if sim != null and sim.call("is_initialized"):
			sim.call("set_human_country", player_country_id)
		country_context_changed.emit(player_country_id)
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
					if mp_in_match and net != null:
						net.call("request_full_snapshot")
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
	if bool(res.get("ok", false)) and is_multiplayer and is_host and net != null and net.call("is_server_running"):
		var snap: PackedByteArray = sim.call("serialize_world_bytes")
		if snap.size() > 0:
			net.call("broadcast_full_snapshot", snap)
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
				if bool(res.get("ok", false)) and net.call("is_server_running"):
					var snap: PackedByteArray = sim.call("serialize_world_bytes")
					if snap.size() > 0:
						net.call("broadcast_full_snapshot", snap)
				if net.has_method("broadcast_lobby_packet"):
					net.call("broadcast_lobby_packet", 9, JSON.stringify({"done": true, "ok": bool(res.get("ok", false)), "message": str(res.get("message", ""))}).to_utf8_buffer())
				territory_deal_resolved.emit(bool(res.get("ok", false)), str(res.get("message", "")))
				state_updated.emit()
			elif net.has_method("broadcast_lobby_packet"):
				net.call("broadcast_lobby_packet", 9, raw)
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
		var raw := JSON.stringify(cmd).to_utf8_buffer()
		net.call("send_command_to_server", raw)
	else:
		execute_authoritative_command(cmd, 0)


func execute_authoritative_command(cmd: Dictionary, peer_id: int) -> void:
	if sim == null:
		return
	var action: String = str(cmd.get("action", ""))
	var cid: int = int(cmd.get("country_id", player_country_id))

	# Server-side multiplayer validation via C++20 country.has_co_op_member(peer_id) (Owner OR approved Co-ruler!)
	var by_nick := player_nickname if peer_id == 0 else ""
	if is_multiplayer and is_host:
		if peer_id > 0:
			if not mp_players.has(peer_id):
				return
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
		"cancel_research":
			if sim.has_method("cmd_cancel_research"):
				sim.call("cmd_cancel_research", cid)
		"clear_lasso":
			sim.call("cmd_clear_lasso_orders", cid)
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
			var uids := PackedInt64Array()
			for uid in uids_raw:
				uids.append(int(uid))
			sim.call("cmd_submit_lasso_for_units", cid, poly2, bool(cmd.get("arrow_mode", false)), uids)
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
			sim.call("cmd_un_propose_resolution", cid, str(cmd.get("res_type", "")),
				int(cmd.get("target_cid", 0)), int(cmd.get("secondary_cid", 0)))
		"charter_action":
			sim.call("cmd_alliance_charter_action", cid, str(cmd.get("charter_action", "")))
		"nuke_strike":
			var tx := float(cmd.get("x", 0.0))
			var ty := float(cmd.get("y", 0.0))
			sim.call("cmd_launch_nuke", cid, tx, ty, bool(cmd.get("strategic", true)))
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
		"sign_peace_treaty":
			var pres: Dictionary = sim.call("cmd_sign_peace_treaty", cid, int(cmd.get("target_id", 0)), str(cmd.get("treaty_type", "keep_occupied")))
			if bool(pres.get("ok", false)) and is_multiplayer and is_host and net != null and net.call("is_server_running"):
				var snap_p: PackedByteArray = sim.call("serialize_world_bytes")
				if snap_p.size() > 0:
					net.call("broadcast_full_snapshot", snap_p)
			if str(pres.get("message", "")) != "":
				notification_received.emit("peace" if bool(pres.get("ok", false)) else "info_toast", str(pres.get("message", "")))
		"sign_peace_treaty_ex":
			var pres_ex: Dictionary = sim.call("cmd_sign_peace_treaty_ex", cid, int(cmd.get("target_id", 0)), str(cmd.get("treaty_type", "keep_occupied")), cmd.get("clauses", {}))
			if bool(pres_ex.get("ok", false)) and is_multiplayer and is_host and net != null and net.call("is_server_running"):
				var snap_pex: PackedByteArray = sim.call("serialize_world_bytes")
				if snap_pex.size() > 0:
					net.call("broadcast_full_snapshot", snap_pex)
			if str(pres_ex.get("message", "")) != "":
				notification_received.emit("peace" if bool(pres_ex.get("ok", false)) else "info_toast", str(pres_ex.get("message", "")))
				geo_action_feedback.emit(bool(pres_ex.get("ok", false)), str(pres_ex.get("message", "")))
		"set_fiscal_policy":
			sim.call("cmd_set_fiscal_policy", cid, int(cmd.get("tax_pct", 22)), int(cmd.get("mil_pct", 18)),
				int(cmd.get("social_pct", 14)), int(cmd.get("infra_pct", 12)), int(cmd.get("subsidy_pct", 8)), bool(cmd.get("auto_import", true)))
			geo_action_feedback.emit(true, "Параметры бюджета и автозакупки обновлены.")
		"issue_emission":
			var em_r: Dictionary = sim.call("cmd_issue_currency_emission", cid, int(cmd.get("amount_cents", 0)))
			geo_action_feedback.emit(bool(em_r.get("ok", false)), str(em_r.get("message", "")))
		"set_trade_policy":
			sim.call("cmd_set_trade_policy", cid, int(cmd.get("base_tariff_bps", -1)), int(cmd.get("transit_fee_bps", -1)),
				int(cmd.get("partner_id", 0)), int(cmd.get("partner_tariff_bps", -1)), int(cmd.get("export_ban_cid", 0)),
				bool(cmd.get("ban_val", false)), int(cmd.get("close_transit_cid", 0)), bool(cmd.get("close_val", false)))
			geo_action_feedback.emit(true, "Торговая политика обновлена.")
		"upgrade_pipeline":
			var up_r: Dictionary = sim.call("cmd_upgrade_pipeline", cid)
			geo_action_feedback.emit(bool(up_r.get("ok", false)), str(up_r.get("message", "")))
		"customs_union":
			var cu_r: Dictionary = sim.call("cmd_create_or_join_customs_union", cid, str(cmd.get("name", "Таможенный союз")),
				int(cmd.get("join_union_id", 0)), int(cmd.get("ext_tariff_bps", 1200)))
			geo_action_feedback.emit(bool(cu_r.get("ok", false)), str(cu_r.get("message", "")))
		"spot_trade":
			var sp_r: Dictionary = sim.call("cmd_spot_trade", cid, int(cmd.get("commodity_id", 0)), int(cmd.get("qty_units", 0)), bool(cmd.get("is_buy", true)))
			geo_action_feedback.emit(bool(sp_r.get("ok", false)), str(sp_r.get("message", "")))
		"propose_trade_offer":
			var oid: int = int(sim.call("cmd_propose_trade_offer", cid, cmd.get("offer", {})))
			geo_action_feedback.emit(oid > 0, "Торговое предложение отправлено." if oid > 0 else "Не удалось создать торговое предложение.")
		"counter_trade_offer":
			var cok: bool = bool(sim.call("cmd_counter_trade_offer", cid, int(cmd.get("offer_id", 0)), cmd.get("counter", {})))
			geo_action_feedback.emit(cok, "Контрпредложение отправлено." if cok else "Не удалось изменить условия сделки.")
		"respond_trade_offer":
			var ro_r: Dictionary = sim.call("cmd_respond_trade_offer", cid, int(cmd.get("offer_id", 0)), bool(cmd.get("accept", false)))
			geo_action_feedback.emit(bool(ro_r.get("ok", false)), str(ro_r.get("message", "")))
		"cancel_trade_contract":
			var cc_ok: bool = bool(sim.call("cmd_cancel_trade_contract", cid, int(cmd.get("contract_id", 0))))
			geo_action_feedback.emit(cc_ok, "Торговый контракт расторгнут." if cc_ok else "Контракт не найден.")
		"take_domestic_loan":
			var dl_r: Dictionary = sim.call("cmd_take_domestic_loan", cid, int(cmd.get("amount_cents", 0)), int(cmd.get("term_days", 180)), bool(cmd.get("monetize_cb", false)))
			geo_action_feedback.emit(bool(dl_r.get("ok", false)), str(dl_r.get("message", "")))
		"repay_loan":
			var rl_r: Dictionary = sim.call("cmd_repay_loan_early", cid, int(cmd.get("loan_id", 0)), int(cmd.get("pay_cents", 0)))
			geo_action_feedback.emit(bool(rl_r.get("ok", false)), str(rl_r.get("message", "")))
		"propose_external_loan":
			var lid: int = int(sim.call("cmd_propose_external_loan", cid, cmd.get("loan", {})))
			geo_action_feedback.emit(lid > 0, "Запрос внешнего кредита отправлен." if lid > 0 else "Не удалось сформировать заявку на кредит.")
		"counter_external_loan":
			var cl_ok: bool = bool(sim.call("cmd_counter_external_loan", cid, int(cmd.get("loan_id", 0)), cmd.get("counter", {})))
			geo_action_feedback.emit(cl_ok, "Контрпредложение по кредиту отправлено." if cl_ok else "Не удалось изменить условия кредита.")
		"respond_external_loan":
			var rel_r: Dictionary = sim.call("cmd_respond_external_loan", cid, int(cmd.get("loan_id", 0)), bool(cmd.get("accept", false)))
			geo_action_feedback.emit(bool(rel_r.get("ok", false)), str(rel_r.get("message", "")))
		"restructure_loan":
			var rst_r: Dictionary = sim.call("cmd_restructure_loan", cid, int(cmd.get("loan_id", 0)), int(cmd.get("extra_days", 180)), int(cmd.get("new_rate_bps", 600)), int(cmd.get("haircut_pct", 0)))
			geo_action_feedback.emit(bool(rst_r.get("ok", false)), str(rst_r.get("message", "")))
		"default_loan":
			var def_r: Dictionary = sim.call("cmd_default_loan", cid, int(cmd.get("loan_id", 0)))
			geo_action_feedback.emit(bool(def_r.get("ok", false)), str(def_r.get("message", "")))
		"deposit_foreign_reserve":
			var dep_r: Dictionary = sim.call("cmd_deposit_foreign_reserve", cid, int(cmd.get("custodian_id", 0)), bool(cmd.get("is_gold", false)), int(cmd.get("amount", 0)))
			geo_action_feedback.emit(bool(dep_r.get("ok", false)), str(dep_r.get("message", "")))
		"withdraw_foreign_reserve":
			var wd_r: Dictionary = sim.call("cmd_withdraw_foreign_reserve", cid, int(cmd.get("deposit_id", 0)), int(cmd.get("amount", 0)))
			geo_action_feedback.emit(bool(wd_r.get("ok", false)), str(wd_r.get("message", "")))
		"switch_clearing":
			var sw_ok: bool = bool(sim.call("cmd_switch_clearing_network", cid, int(cmd.get("network_id", 1))))
			geo_action_feedback.emit(sw_ok, "Расчётная система переключена." if sw_ok else "Переключение недоступно.")
		"create_fund":
			var fid: int = int(sim.call("cmd_create_fund", cid, str(cmd.get("name", "Фонд")), int(cmd.get("kind", 0)),
				int(cmd.get("strategy", 0)), int(cmd.get("custodian_hub_id", 0)), int(cmd.get("auto_bps", 500)), int(cmd.get("voting_mode", 0))))
			geo_action_feedback.emit(fid > 0, "Фонд учреждён." if fid > 0 else "Не удалось создать фонд.")
		"fund_transfer":
			var ft_r: Dictionary = sim.call("cmd_fund_transfer", cid, int(cmd.get("fund_id", 0)), bool(cmd.get("is_deposit", true)), bool(cmd.get("is_gold", false)), int(cmd.get("amount", 0)))
			geo_action_feedback.emit(bool(ft_r.get("ok", false)), str(ft_r.get("message", "")))
		"fund_propose_tranche":
			var pid: int = int(sim.call("cmd_fund_propose_tranche", cid, int(cmd.get("fund_id", 0)), int(cmd.get("recipient_id", 0)), int(cmd.get("tranche_kind", 0)), int(cmd.get("amount_cents", 0))))
			geo_action_feedback.emit(pid > 0, "Транш поставлен на голосование." if pid > 0 else "Не удалось вынести транш на голосование.")
		"fund_vote_tranche":
			var fv_r: Dictionary = sim.call("cmd_fund_vote_tranche", cid, int(cmd.get("fund_id", 0)), int(cmd.get("prop_id", 0)), bool(cmd.get("vote_yes", true)))
			geo_action_feedback.emit(bool(fv_r.get("ok", false)), str(fv_r.get("message", "")))
		"impose_sanctions":
			var sn_r: Dictionary = sim.call("cmd_impose_sanctions", cid, int(cmd.get("target_id", 0)), int(cmd.get("flags", 0)), bool(cmd.get("is_counter", false)), bool(cmd.get("require_gold", false)))
			geo_action_feedback.emit(bool(sn_r.get("ok", false)), str(sn_r.get("message", "")))
		"lift_sanctions":
			var ls_ok: bool = bool(sim.call("cmd_lift_sanctions", cid, int(cmd.get("target_id", 0))))
			geo_action_feedback.emit(ls_ok, "Санкции сняты." if ls_ok else "Активных санкций не найдено.")
		"manage_frozen_asset":
			var mf_r: Dictionary = sim.call("cmd_manage_frozen_asset", cid, int(cmd.get("frozen_id", 0)), int(cmd.get("op_action", 0)), int(cmd.get("beneficiary_cid", 0)), int(cmd.get("target_fund_id", 0)))
			geo_action_feedback.emit(bool(mf_r.get("ok", false)), str(mf_r.get("message", "")))
		"substantive_diplomacy":
			var sd_r: Dictionary = sim.call("cmd_substantive_diplomacy", cid, int(cmd.get("target_id", 0)), str(cmd.get("action_kind", "")), cmd.get("params", {}))
			geo_action_feedback.emit(bool(sd_r.get("ok", false)), str(sd_r.get("message", "")))
		"create_aid_request":
			var arid: int = int(sim.call("cmd_create_aid_request", cid, int(cmd.get("recipient_id", 0)), int(cmd.get("wanted_flags", 0)),
				int(cmd.get("comm_id", 0)), int(cmd.get("comm_qty", 0)), int(cmd.get("money_cents", 0)), int(cmd.get("divisions", 0))))
			geo_action_feedback.emit(arid > 0, "Запрос о помощи отправлен." if arid > 0 else "Запрос отклонён (кулдаун или неверные параметры).")
		"respond_aid_request":
			var ra_r: Dictionary = sim.call("cmd_respond_aid_request", cid, int(cmd.get("req_id", 0)), cmd.get("response", {}))
			geo_action_feedback.emit(bool(ra_r.get("ok", false)), str(ra_r.get("message", "")))
		"recall_expeditionary":
			var rcnt: int = int(sim.call("cmd_recall_expeditionary", cid, int(cmd.get("host_id", 0))))
			geo_action_feedback.emit(rcnt > 0, "Отозвано экспедиционных дивизий: %d" % rcnt if rcnt > 0 else "Экспедиционных соединений не найдено.")
		"execute_territory_deal":
			var dres: Dictionary = sim.call("cmd_execute_territory_deal", cmd.get("deal", {}), bool(cmd.get("force_accept", false)))
			if bool(dres.get("ok", false)) and is_multiplayer and is_host and net != null and net.call("is_server_running"):
				var snap_td: PackedByteArray = sim.call("serialize_world_bytes")
				if snap_td.size() > 0:
					net.call("broadcast_full_snapshot", snap_td)
			territory_deal_resolved.emit(bool(dres.get("ok", false)), str(dres.get("message", "")))

	_delta_push_pending = true
	if is_multiplayer and is_host and net != null and net.call("is_server_running"):
		var imm_delta: PackedByteArray = sim.call("pop_network_delta")
		if imm_delta.size() > 0:
			net.call("broadcast_state_delta", imm_delta)
		_delta_push_pending = false
	state_updated.emit()
