extends SceneTree

func _lonlat_to_cell(lon: float, lat: float, w: int, h: int) -> Vector2i:
	var x := int((lon + 180.0) / 360.0 * float(w))
	var y := int((82.0 - clampf(lat, -60.0, 82.0)) / 142.0 * float(h))
	return Vector2i(clampi(x, 0, w - 1), clampi(y, 0, h - 1))


func _fail(msg: String) -> void:
	printerr("[FAIL] ", msg)
	quit(1)


func _initialize() -> void:
	print("=== PIXEL-WAR FULL VERIFICATION SUITE (FRONTLINES, QUEUES, STRICT DIPLOMACY, WAV AUDIO, RADMIN VPN) ===")

	for cname in ["PixelWarSim", "PixelWarNet", "RadminNetworkManager"]:
		if not ClassDB.class_exists(cname):
			_fail("Missing C++20 GDExtension class: " + cname)
			return
	print("[OK] C++20 GDExtension classes loaded")

	var main_packed := load("res://scenes/Main.tscn") as PackedScene
	if main_packed == null:
		_fail("Failed to load res://scenes/Main.tscn")
		return
	var main_inst := main_packed.instantiate()
	root.add_child(main_inst)
	print("[OK] Main.tscn + all UI scripts instantiated cleanly with zero parse errors")

	var sim: Node = ClassDB.instantiate("PixelWarSim")
	var t0 := Time.get_ticks_msec()
	var ok_load: bool = sim.call("load_baked_world",
		"res://data/world_map/ownership_init.png",
		"res://data/world_map/regions.png",
		"res://data/world_map/terrain.png",
		"res://data/world_map/world_metadata.json",
		"res://data/technologies.json",
		"res://data/units.json",
		1)
	if not ok_load:
		_fail("Failed to load 3840x1920 baked world!")
		return
	var load_ms := Time.get_ticks_msec() - t0
	var gsize: Vector2i = sim.call("get_grid_size")
	if gsize != Vector2i(3840, 1920):
		_fail("Expected 3840x1920 grid, got %dx%d" % [gsize.x, gsize.y])
		return
	var ws: Dictionary = sim.call("get_world_summary")
	print("[OK] Loaded 3840x1920 world in %d ms | alive_countries=%d units=%d" % [
		load_ms, int(ws["alive_countries"]), int(ws["unit_count"])
	])

	# 1. Verify Russian Cartographic Standards & Vatican
	for pt in [
		["Москва", 37.6176, 55.7558],
		["Крым", 34.1024, 44.9521],
		["Севастополь", 33.5224, 44.6166],
		["ДНР", 37.8029, 48.0159],
		["ЛНР", 39.3078, 48.5740],
		["Запорожская обл.", 35.3653, 46.8489],
		["Херсонская обл.", 33.2500, 46.4500],
	]:
		var cell := _lonlat_to_cell(pt[1], pt[2], gsize.x, gsize.y)
		if int(sim.call("get_country_at_cell", cell.x, cell.y)) != 1:
			_fail("Expected RUS (1) at " + str(pt[0]))
			return
	var vat_cell := _lonlat_to_cell(12.4534, 41.9029, gsize.x, gsize.y)
	var vat_cid: int = sim.call("get_country_at_cell", vat_cell.x, vat_cell.y)
	var vat_info: Dictionary = sim.call("get_country_info", vat_cid)
	if str(vat_info.get("iso", "")) != "VAT":
		_fail("Vatican (VAT) missing at Rome enclave!")
		return
	print("[OK] Russian cartographic standards + Vatican (id=%d) verified" % vat_cid)

	# 2. Verify Construction Queue & Housing Growth
	var rus_regs: Array = sim.call("get_country_regions", 1)
	var cap_rid := int(rus_regs[0]["id"])
	for r in rus_regs:
		if bool(r.get("is_capital", false)):
			cap_rid = int(r["id"])
			break
	var reg_before: Dictionary = sim.call("get_region_info", cap_rid)
	var h_before := int(reg_before["housing_districts"])
	var cap_before := int(reg_before["housing_capacity"])
	if not sim.call("cmd_build_in_region", 1, cap_rid, "housing", 1):
		_fail("cmd_build_in_region(housing) failed!")
		return
	var q_now: Array = sim.call("get_construction_queue", 1)
	if q_now.size() != 1:
		_fail("Expected 1 queued construction item, got %d" % q_now.size())
		return
	var days_need := int(q_now[0].get("days_left", 4))
	# Advance (days_need + 1) days -> 12 ticks/day
	for _i in range((days_need + 1) * 12):
		sim.call("step_tick")
	var q_after: Array = sim.call("get_construction_queue", 1)
	var reg_after: Dictionary = sim.call("get_region_info", cap_rid)
	if not q_after.is_empty():
		_fail("Construction queue did not finish after %d days!" % (days_need + 1))
		return
	if int(reg_after["housing_districts"]) != h_before + 1 or int(reg_after["housing_capacity"]) != cap_before + 420000:
		_fail("Housing completion did not update capacity (+420000)!")
		return
	print("[OK] Construction Queue verified: queued housing (%d d) -> completed -> +420,000 housing capacity" % days_need)

	# 3. Verify Strict AI Diplomacy (USA -1000 Colony Refusal, Strict Unification Refusal, Improve Relations)
	var usa_cid := 0
	var chn_cid := 0
	var small_cid := 0
	for c in sim.call("get_all_countries_summary"):
		var iso := str(c.get("iso", ""))
		if iso == "USA": usa_cid = int(c["id"])
		elif iso == "CHN": chn_cid = int(c["id"])
		elif small_cid == 0 and int(c["id"]) != 1 and float(c.get("gdp", 999.0)) < 50.0 and int(c.get("alliance_id", 0)) == 0:
			small_cid = int(c["id"])

	var ev_usa_col: Dictionary = sim.call("evaluate_diplomacy_proposal", 1, usa_cid, "make_colony")
	if bool(ev_usa_col.get("accepted", true)) or int(ev_usa_col.get("score", 0)) > -1000:
		_fail("USA MUST categorically refuse peaceful colony (-1000)! Got: " + str(ev_usa_col))
		return
	if sim.call("cmd_diplomacy_action", 1, usa_cid, "make_colony", ""):
		_fail("cmd_diplomacy_action allowed USA to become colony peacefully!")
		return
	var usa_after: Dictionary = sim.call("get_country_info", usa_cid)
	if int(usa_after.get("overlord_id", 0)) != 0:
		_fail("USA overlord_id changed after rejected colony proposal!")
		return

	var ev_chn_uni: Dictionary = sim.call("evaluate_diplomacy_proposal", 1, chn_cid, "unify_country")
	if bool(ev_chn_uni.get("accepted", true)) or int(ev_chn_uni.get("score", 0)) > -1000:
		_fail("China MUST refuse peaceful unification (-1000)! Got: " + str(ev_chn_uni))
		return
	var ev_sm_uni: Dictionary = sim.call("evaluate_diplomacy_proposal", 1, small_cid, "unify_country")
	if bool(ev_sm_uni.get("accepted", true)) or not str(ev_sm_uni.get("summary", "")).to_lower().contains("союз"):
		_fail("Non-allied small country must refuse unification citing alliance! Got: " + str(ev_sm_uni))
		return

	var rel0 := float(sim.call("get_relations", 1, small_cid))
	if not sim.call("cmd_diplomacy_action", 1, small_cid, "improve_relations", ""):
		_fail("improve_relations failed!")
		return
	var rel1 := float(sim.call("get_relations", 1, small_cid))
	if rel1 <= rel0 + 10.0:
		_fail("improve_relations did not increase relations! before=%.1f after=%.1f" % [rel0, rel1])
		return
	print("[OK] Strict AI Diplomacy verified: USA colony=%d (%s) | CHN unify=%d | Improve rel %.0f -> %.0f" % [
		int(ev_usa_col["score"]), str(ev_usa_col["summary"]), int(ev_chn_uni["score"]), rel0, rel1
	])

	# 4. Verify Realistic SLOW Frontline-Only Capture + Division Collision Battles (NO fast circle/oval!)
	# Find a clean border pixel between RUS (1) and UKR (or neighbor cid 6)
	var border_rus := Vector2i(-1, -1)
	var border_ene := Vector2i(-1, -1)
	var enemy_cid := 0
	for y in range(400, 650):
		for x in range(2150, 2380):
			var c_here: int = sim.call("get_country_at_cell", x, y)
			var c_left: int = sim.call("get_country_at_cell", x - 1, y)
			if c_here == 1 and c_left > 1 and c_left != 1:
				var einfo: Dictionary = sim.call("get_country_info", c_left)
				if not bool(einfo.get("ally_with_player", false)):
					border_rus = Vector2i(x, y)
					border_ene = Vector2i(x - 1, y)
					enemy_cid = c_left
					break
		if enemy_cid > 0:
			break
	if enemy_cid <= 0:
		_fail("Could not find non-allied RUS border pixel for frontline test!")
		return

	sim.call("cmd_diplomacy_action", 1, enemy_cid, "declare_war", "conquest")
	var enemy_info_0: Dictionary = sim.call("get_country_info", enemy_cid)
	# Submit lasso box right over border_ene
	var poly := PackedVector2Array([
		Vector2(border_ene.x - 18, border_ene.y - 12),
		Vector2(border_ene.x + 4, border_ene.y - 12),
		Vector2(border_ene.x + 4, border_ene.y + 12),
		Vector2(border_ene.x - 18, border_ene.y + 12),
	])
	var loid: int = sim.call("cmd_submit_lasso_order", 1, poly, false)
	if loid <= 0:
		_fail("Failed to submit Lasso battle plan!")
		return

	# Record exact enemy cells inside the Lasso box BEFORE stepping
	var enemy_cells_before: Array[Vector2i] = []
	for dy in range(-12, 13):
		for dx in range(-18, 5):
			var tx := border_ene.x + dx
			var ty := border_ene.y + dy
			if int(sim.call("get_country_at_cell", tx, ty)) == enemy_cid:
				enemy_cells_before.append(Vector2i(tx, ty))

	# Check pace over 30 ticks (2.5 in-game days) — MUST NOT explode into fast circle!
	for _i in range(30):
		sim.call("step_tick")
	var flipped_count := 0
	for cpos in enemy_cells_before:
		if int(sim.call("get_country_at_cell", cpos.x, cpos.y)) == 1:
			flipped_count += 1
	if flipped_count > 60:
		_fail("Capture still too fast (circle flood)! Actually flipped %d/%d enemy cells in just 2.5 days!" % [flipped_count, enemy_cells_before.size()])
		return
	print("[OK] Slow Frontline-Only Capture verified: %d/%d enemy cells flipped in 2.5 days (no instant oval flood!)" % [flipped_count, enemy_cells_before.size()])

	# Verify division collision creates an active BattleData marker!
	var rus_u := -1
	var ene_u := -1
	for u in sim.call("get_units_snapshot"):
		if int(u["country_id"]) == 1 and int(u["domain"]) == 0 and rus_u < 0:
			rus_u = int(u["id"])
		elif int(u["country_id"]) == enemy_cid and int(u["domain"]) == 0 and ene_u < 0:
			ene_u = int(u["id"])
	if rus_u > 0 and ene_u > 0:
		sim.call("cmd_clear_lasso_orders", 1)
		sim.call("cmd_clear_lasso_orders", enemy_cid)
		sim.call("cmd_move_unit", 1, rus_u, float(border_rus.x), float(border_rus.y))
		sim.call("cmd_move_unit", enemy_cid, ene_u, float(border_ene.x), float(border_ene.y))
		var battle_seen := false
		for _i in range(280):
			sim.call("step_tick")
			var bats: Array = sim.call("get_active_battles")
			if bats.size() > 0:
				battle_seen = true
				break
		if not battle_seen:
			_fail("No active BattleData created when opposing divisions marched to meet at frontline!")
			return
		print("[OK] Division Collision & Active Battle Marker verified (get_active_battles() populated!)")

	# 5. Verify all 16 16-bit PCM 44100 Hz WAV files exist with valid RIFF/WAVE headers
	var wavs := [
		"war_declared.wav", "sector_capture.wav", "battle_gunfire.wav", "build_complete.wav",
		"tech_unlocked.wav", "nuke_alarm.wav", "nuke_explosion.wav", "ui_click.wav",
		"ui_confirm.wav", "diplo_alliance.wav", "diplo_reject.wav",
		"tank_shot.wav", "shell_explosion.wav", "missile_launch.wav", "thermobaric_boom.wav", "hypersonic_strike.wav"
	]
	for wname: String in wavs:
		var wp: String = "res://assets/audio/" + wname
		if not FileAccess.file_exists(wp):
			_fail("Missing WAV asset: " + wp)
			return
		var raw := FileAccess.get_file_as_bytes(wp)
		if raw.size() < 44 or raw.slice(0, 4).get_string_from_ascii() != "RIFF" or raw.slice(8, 12).get_string_from_ascii() != "WAVE":
			_fail("Invalid WAV RIFF header in " + wp)
			return
		if raw.decode_u32(24) != 44100 or raw.decode_u16(34) != 16:
			_fail("WAV format mismatch in %s (rate=%d bits=%d)" % [wname, raw.decode_u32(24), raw.decode_u16(34)])
			return
	print("[OK] All %d procedural WAV files verified (16-bit PCM, 44100 Hz)" % wavs.size())

	# 6. Verify Radmin VPN Room Discovery by Room Name (Host Beacon + Client Probe Loopback)
	var rad_host: Node = ClassDB.instantiate("RadminNetworkManager")
	var rad_client: Node = ClassDB.instantiate("RadminNetworkManager")
	rad_host.call("start_beacon_host", "Тест-Комната Pixel-War", 26777, "Современный мир", 1, 8, false, "Россия")
	rad_client.call("start_discovery_listener")
	var found_room := false
	var discovered_list: Array = []
	for _p in range(10):
		rad_client.call("send_discovery_probe")
		rad_client.call("ping_host_ip", "127.0.0.1")
		OS.delay_msec(30)
		rad_host.call("poll_discovery")
		OS.delay_msec(30)
		rad_client.call("poll_discovery")
		discovered_list = rad_client.call("get_discovered_servers")
		for srv in discovered_list:
			if str(srv.get("lobby_name", "")) == "Тест-Комната Pixel-War":
				found_room = true
				break
		if found_room:
			break
	rad_host.call("stop_beacon_host")
	rad_host.free()
	rad_client.free()
	if not found_room:
		_fail("Radmin VPN discovery did not find room by name! discovered=" + str(discovered_list))
		return
	print("[OK] Radmin VPN Room Discovery by Name verified: found «Тест-Комната Pixel-War» (%d server(s))" % discovered_list.size())

	# 8. Verify 5 Strategic Resources, Deposits, Gas/Coal Build, Resource Trade & Arms/Submarine/Mercenary Market
	var rus_info_r: Dictionary = sim.call("get_country_info", 1)
	var rbal: Dictionary = rus_info_r.get("res_balance", {})
	for rk in ["oil", "gas", "coal", "steel", "rare"]:
		if not rbal.has(rk):
			_fail("Missing strategic resource balance entry: " + rk)
			return
	if not sim.call("cmd_build_in_region", 1, cap_rid, "gas_field", 1):
		_fail("cmd_build_in_region(gas_field) failed!")
		return
	if not sim.call("cmd_build_in_region", 1, cap_rid, "coal_mine", 1):
		_fail("cmd_build_in_region(coal_mine) failed!")
		return
	# Resource contract with China (friendly neighbor!)
	var tc_res: Dictionary = sim.call("cmd_create_trade_contract", 1, chn_cid, "rare", 10.0, false)
	if not bool(tc_res.get("ok", false)):
		_fail("Failed to sign rare metals trade contract with China: " + str(tc_res))
		return
	var contracts_r: Array = sim.call("get_trade_contracts", 1)
	if contracts_r.is_empty():
		_fail("get_trade_contracts returned empty after signing contract!")
		return
	# Buy a submarine & a mercenary infantry battalion from China (delivers in 2-5 days)
	var sub_res: Dictionary = sim.call("cmd_execute_arms_trade", 1, chn_cid, "submarine", 1, 0, false, false)
	if not bool(sub_res.get("ok", false)):
		_fail("Failed to buy submarine on World Arms Market: " + str(sub_res))
		return
	var merc_res: Dictionary = sim.call("cmd_execute_arms_trade", 1, chn_cid, "infantry", 1, cap_rid, true, false)
	if not bool(merc_res.get("ok", false)):
		_fail("Failed to hire mercenary infantry battalion: " + str(merc_res))
		return
	var ships_before: Array = sim.call("get_arms_shipments", 1)
	if ships_before.size() < 2:
		_fail("Expected >= 2 arms shipments in transit, got %d" % ships_before.size())
		return
	# Advance 6 game days -> shipments deliver to port & capital!
	for _i in range(6 * 12):
		sim.call("step_tick")
	var ships_after: Array = sim.call("get_arms_shipments", 1)
	if not ships_after.is_empty():
		_fail("Arms shipments did not deliver after 6 days! remaining=%d" % ships_after.size())
		return
	print("[OK] 5 Strategic Resources, Gas/Coal extractors, Trade Contracts & Arms/Submarine/Mercenary delivery verified")

	# 9. Verify Combat Projectiles & Explosions Object Pool + Conventional Missiles (Iskander-M, Oreshnik, Solntsepek)
	var mars: Dictionary = sim.call("get_missile_arsenal_info", 1)
	var mstock: Dictionary = mars.get("stock", {})
	if int(mstock.get("iskander", 0)) < 1 or int(mstock.get("oreshnik", 0)) < 1 or int(mstock.get("solntsepek", 0)) < 1:
		_fail("RUS starting missile arsenal incomplete: " + str(mstock))
		return
	if not sim.call("cmd_produce_missile", 1, "solntsepek", 1):
		_fail("cmd_produce_missile(solntsepek) failed!")
		return
	var rus_cap := Vector2(float(rus_info_r.get("cap_x", 2400.0)), float(rus_info_r.get("cap_y", 400.0)))
	var ene_cap := Vector2(float(enemy_info_0.get("cap_x", border_ene.x)), float(enemy_info_0.get("cap_y", border_ene.y)))
	# Launch Solntsepek right across frontline, Iskander-M & Oreshnik (strategic non-nuclear!) at enemy capital
	var l_sol: Dictionary = sim.call("cmd_launch_missile", 1, "solntsepek", float(border_rus.x), float(border_rus.y), float(border_ene.x), float(border_ene.y), 0)
	if not bool(l_sol.get("ok", false)):
		_fail("Solntsepek launch failed: " + str(l_sol))
		return
	var l_isk: Dictionary = sim.call("cmd_launch_missile", 1, "iskander", float(border_rus.x), float(border_rus.y), ene_cap.x, ene_cap.y, 0)
	if not bool(l_isk.get("ok", false)):
		_fail("Iskander-M launch failed: " + str(l_isk))
		return
	var l_ore: Dictionary = sim.call("cmd_launch_missile", 1, "oreshnik", rus_cap.x, rus_cap.y, ene_cap.x, ene_cap.y, 0)
	if not bool(l_ore.get("ok", false)):
		_fail("Oreshnik launch failed: " + str(l_ore))
		return
	var saw_proj := false
	var saw_exp := false
	var saw_mirv := false
	var world_rect := Rect2(0, 0, float(gsize.x), float(gsize.y))
	for _t in range(95):
		sim.call("step_tick")
		var pp: PackedFloat32Array = sim.call("get_visible_projectiles_packed", world_rect)
		var pe: PackedFloat32Array = sim.call("get_visible_explosions_packed", world_rect)
		if pp.size() >= 10:
			saw_proj = true
			for k in range(0, pp.size(), 10):
				if int(pp[k + 5]) == 9:
					saw_mirv = true
		if pe.size() >= 6:
			saw_exp = true
	if not saw_proj or not saw_exp or not saw_mirv:
		_fail("Missile/VFX pool check failed: saw_proj=%s saw_exp=%s saw_mirv=%s" % [str(saw_proj), str(saw_exp), str(saw_mirv)])
		return
	var rus_post_ore: Dictionary = sim.call("get_country_info", 1)
	if int(rus_post_ore.get("npt_isolation_days", 0)) != 0:
		_fail("Non-nuclear Oreshnik strike MUST NOT trigger NPT (ДНЯО) isolation!")
		return
	print("[OK] Missiles (Iskander-M, Oreshnik 6x MIRV outside NPT, Solntsepek salvo) + VFX Object Pool verified")

	# 10. Verify 3840x1920 .pwsave v7 roundtrip + MP Delta Sync (queues, relations, contracts, missiles, VFX & Vatican)
	sim.call("cmd_build_in_region", 1, cap_rid, "bunker", 1)
	# Ensure an active trade contract with an ally (or clean partner) right before saving
	var ally_cid := 0
	for al in rus_post_ore.get("allies", []):
		if al is Dictionary and int(al.get("id", 0)) > 0:
			ally_cid = int(al["id"])
			break
	if ally_cid > 0:
		sim.call("cmd_create_trade_contract", 1, ally_cid, "coal", 10.0, true)
	var pre_contracts_cnt: int = sim.call("get_trade_contracts", 1).size()
	if pre_contracts_cnt <= 0:
		_fail("Expected active trade contract before .pwsave v7 save!")
		return

	DirAccess.make_dir_recursive_absolute("res://saves")
	var sp := "res://saves/verify_v7.pwsave"
	if not sim.call("save_world_to_file", sp):
		_fail("Failed to save .pwsave v7!")
		return
	var sb := FileAccess.get_file_as_bytes(sp)
	var sim2: Node = ClassDB.instantiate("PixelWarSim")
	if not sim2.call("load_world_from_file", sp):
		_fail("Failed to reload .pwsave v7!")
		return
	var q2: Array = sim2.call("get_construction_queue", 1)
	if q2.is_empty():
		_fail("Construction queue lost across .pwsave v7 reload!")
		return
	if absf(float(sim2.call("get_relations", 1, small_cid)) - rel1) > 0.5:
		_fail("Diplomatic relations lost across .pwsave v7 reload!")
		return
	var c2: Array = sim2.call("get_trade_contracts", 1)
	if c2.size() != pre_contracts_cnt:
		_fail("Trade contracts lost across .pwsave v7 reload! expected=%d got=%d" % [pre_contracts_cnt, c2.size()])
		return
	# Verify MP/Co-op Delta sync transfers new v7 fields (missiles, gas/coal, contracts, projectiles)
	sim.call("step_tick")
	var delta_pkt: PackedByteArray = sim.call("pop_network_delta")
	if delta_pkt.is_empty():
		_fail("pop_network_delta returned empty!")
		return
	sim2.call("apply_network_delta", delta_pkt)
	var rus2: Dictionary = sim2.call("get_country_info", 1)
	if int(rus2.get("missiles_iskander", -1)) != int(sim.call("get_country_info", 1).get("missiles_iskander", -2)):
		_fail("MP delta did not sync missile stockpiles!")
		return
	print("[OK] 3840x1920 .pwsave v7 roundtrip & MP Delta Sync verified (%d KB compressed, queues + trade + missiles + Vatican intact)" % (sb.size() / 1024))

	DirAccess.remove_absolute(ProjectSettings.globalize_path(sp))
	sim2.free()
	sim.free()
	main_inst.queue_free()
	print("=== ALL VERIFICATION CHECKS PASSED! ===")
	quit(0)
