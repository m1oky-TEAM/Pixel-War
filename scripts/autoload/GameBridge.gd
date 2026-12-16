extends Node
## Central autoload bridge connecting Godot UI/Map scenes to the native C++20 GDExtension core.

signal state_updated()
signal map_dirty(dirty_rect: Rect2i)
signal notification_received(category: String, message: String)
signal event_received(ev: Dictionary)
signal nuke_launched(from_pos: Vector2, to_pos: Vector2, attacker_id: int, target_id: int)
signal lobby_discovered(servers: Array)
signal network_status_changed(status: String)
signal lobby_peer_connected(peer_id: int)
signal lobby_peer_disconnected(peer_id: int)
signal lobby_state_received(state: Dictionary)
signal lobby_client_update_received(peer_id: int, update: Dictionary)
signal lobby_match_started(cfg: Dictionary)
signal peace_conference_ready(conf: Dictionary)
signal incoming_territory_deal(deal: Dictionary, from_peer_id: int)
signal territory_deal_resolved(ok: bool, message: String)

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
		elif ptype == 8:
			# Multiplayer Territory Deal Proposal between players
			var parsed_dp = JSON.parse_string(payload.get_string_from_utf8())
			if parsed_dp is Dictionary:
				var target_cid := int(parsed_dp.get("target_id", 0))
				if target_cid == player_country_id:
					incoming_territory_deal.emit(parsed_dp, peer_id)
				elif is_host:
					# Host checks if target is an AI or another human peer and forwards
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
		elif ptype == 9:
			# Multiplayer Territory Deal Response (Accept / Decline)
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
		"stop_units":
			var suids_raw: Array = cmd.get("unit_ids", [])
			var suids := PackedInt32Array()
			for uid in suids_raw:
				suids.append(int(uid))
			sim.call("cmd_stop_units", cid, suids)
		"build_base":
			sim.call("cmd_build_military_base", cid, float(cmd.get("x", 0.0)), float(cmd.get("y", 0.0)))
		"upgrade_base":
			sim.call("cmd_upgrade_military_base", cid, int(cmd.get("base_id", 0)))
		"garrison_to_base":
			var buids_raw: Array = cmd.get("unit_ids", [])
			var buids := PackedInt32Array()
			for uid in buids_raw:
				buids.append(int(uid))
			sim.call("cmd_garrison_units_to_base", cid, buids, int(cmd.get("base_id", 0)))
		"deploy_from_base":
			var duids_raw: Array = cmd.get("unit_ids", [])
			var duids := PackedInt32Array()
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
		"sign_peace_treaty":
			var pres: Dictionary = sim.call("cmd_sign_peace_treaty", cid, int(cmd.get("target_id", 0)), str(cmd.get("treaty_type", "keep_occupied")))
			if bool(pres.get("ok", false)) and is_multiplayer and is_host and net != null and net.call("is_server_running"):
				var snap_p: PackedByteArray = sim.call("serialize_world_bytes")
				if snap_p.size() > 0:
					net.call("broadcast_full_snapshot", snap_p)
			if str(pres.get("message", "")) != "":
				notification_received.emit("peace" if bool(pres.get("ok", false)) else "info_toast", str(pres.get("message", "")))
		"execute_territory_deal":
			var dres: Dictionary = sim.call("cmd_execute_territory_deal", cmd.get("deal", {}), bool(cmd.get("force_accept", false)))
			if bool(dres.get("ok", false)) and is_multiplayer and is_host and net != null and net.call("is_server_running"):
				var snap_td: PackedByteArray = sim.call("serialize_world_bytes")
				if snap_td.size() > 0:
					net.call("broadcast_full_snapshot", snap_td)
			territory_deal_resolved.emit(bool(dres.get("ok", false)), str(dres.get("message", "")))
	state_updated.emit()
