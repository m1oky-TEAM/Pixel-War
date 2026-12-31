extends Node
## Main scene orchestrator wiring WorldMapController, screen-space CityOverlay (behind HUD),
## MainMenuLobby, CustomMapEditorUI, TacticalHUD, CountryActionDialog, and CountryPassportDialog.

const EconomyTradeDialogScript := preload("res://scripts/ui/EconomyTradeDialog.gd")
const TransferAidDialogScript := preload("res://scripts/ui/TransferAidDialog.gd")
const TechTreeViewScript := preload("res://scripts/ui/TechTreeView.gd")
const SettingsKeybindsDialogScript := preload("res://scripts/ui/SettingsKeybindsDialog.gd")
const QuickHelpDialogScript := preload("res://scripts/ui/QuickHelpDialog.gd")
const UnionDialogScript := preload("res://scripts/ui/UnionDialog.gd")

var map_ctrl: WorldMapController
var weather_precip_overlay: ColorRect
var city_overlay: CityOverlay
var menu_lobby: MainMenuLobby
var custom_editor: CustomMapEditorUI
var hud: TacticalHUD
var country_action_dlg: CountryActionDialog
var passport_dlg: CountryPassportDialog
var war_analyzer_dlg: WarAnalyzerDialog
var un_charter_dlg: UNCharterDialog
var military_base_dlg: MilitaryBaseDialog
var peace_treaty_dlg: PeaceTreatyDialog
var territory_deal_dlg: TerritoryDealDialog
var economy_trade_dlg: Control
var transfer_aid_dlg: Control
var tech_tree_dlg: Control
var settings_dlg: Control
var quick_help_dlg: Control
var union_dlg: Control

# Clean Digital HQ sync/loading overlay for MP READY_BARRIER & RECONNECTING
var _sync_overlay: PanelContainer
var _sync_title_lbl: Label
var _sync_detail_lbl: Label
var _sync_bar: ProgressBar
var _mp_bound_world: bool = false
var _mp_bound_custom_map: bool = false


func _ready() -> void:
	# Apply crisp three-tier MSDF typography globally (IBM Plex Sans UI body + JetBrains Mono numbers + Tektur display)
	var proj_theme := ThemeDB.get_project_theme()
	if proj_theme != null:
		proj_theme.default_font = IconLibrary.get_ui_font("regular")
		proj_theme.set_font("bold_font", "RichTextLabel", IconLibrary.get_ui_font("semibold"))
		proj_theme.set_font("mono_font", "RichTextLabel", IconLibrary.get_mono_font(false))
		proj_theme.set_font("font", "SpinBox", IconLibrary.get_mono_font(false))

	var world_root := get_node_or_null("WorldRoot")
	if world_root == null:
		world_root = Node2D.new()
		world_root.name = "WorldRoot"
		add_child(world_root)

	var ui_layer := get_node_or_null("UILayer")
	if ui_layer == null:
		ui_layer = CanvasLayer.new()
		ui_layer.name = "UILayer"
		add_child(ui_layer)

	map_ctrl = WorldMapController.new()
	map_ctrl.name = "WorldMapController"
	map_ctrl.visible = false
	world_root.add_child(map_ctrl)

	# Single-pass GPU Precipitation Overlay (slanted rain/snow/dust by wind) BEHIND city names & HUD!
	weather_precip_overlay = ColorRect.new()
	weather_precip_overlay.name = "WeatherPrecipOverlay"
	weather_precip_overlay.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	weather_precip_overlay.mouse_filter = Control.MOUSE_FILTER_IGNORE
	weather_precip_overlay.color = Color(1.0, 1.0, 1.0, 1.0)
	weather_precip_overlay.visible = false
	ui_layer.add_child(weather_precip_overlay)
	map_ctrl.set_weather_precip_overlay(weather_precip_overlay)

	# Screen-space CityOverlay mounted FIRST inside UILayer so labels stay crisp at native px
	# while ALWAYS rendering cleanly BEHIND HUD panels and dialogs!
	city_overlay = CityOverlay.new()
	city_overlay.name = "CityOverlay"
	city_overlay.visible = false
	ui_layer.add_child(city_overlay)
	map_ctrl.set_city_overlay(city_overlay)

	hud = TacticalHUD.new()
	hud.name = "TacticalHUD"
	ui_layer.add_child(hud)

	country_action_dlg = CountryActionDialog.new()
	country_action_dlg.name = "CountryActionDialog"
	ui_layer.add_child(country_action_dlg)

	custom_editor = CustomMapEditorUI.new()
	custom_editor.name = "CustomMapEditorUI"
	ui_layer.add_child(custom_editor)

	menu_lobby = MainMenuLobby.new()
	menu_lobby.name = "MainMenuLobby"
	ui_layer.add_child(menu_lobby)

	passport_dlg = CountryPassportDialog.new()
	passport_dlg.name = "CountryPassportDialog"
	ui_layer.add_child(passport_dlg)

	war_analyzer_dlg = WarAnalyzerDialog.new()
	war_analyzer_dlg.name = "WarAnalyzerDialog"
	ui_layer.add_child(war_analyzer_dlg)

	un_charter_dlg = UNCharterDialog.new()
	un_charter_dlg.name = "UNCharterDialog"
	ui_layer.add_child(un_charter_dlg)

	military_base_dlg = MilitaryBaseDialog.new()
	military_base_dlg.name = "MilitaryBaseDialog"
	ui_layer.add_child(military_base_dlg)

	peace_treaty_dlg = PeaceTreatyDialog.new()
	peace_treaty_dlg.name = "PeaceTreatyDialog"
	ui_layer.add_child(peace_treaty_dlg)

	territory_deal_dlg = TerritoryDealDialog.new()
	territory_deal_dlg.name = "TerritoryDealDialog"
	ui_layer.add_child(territory_deal_dlg)

	economy_trade_dlg = EconomyTradeDialogScript.new()
	economy_trade_dlg.name = "EconomyTradeDialog"
	ui_layer.add_child(economy_trade_dlg)

	transfer_aid_dlg = TransferAidDialogScript.new()
	transfer_aid_dlg.name = "TransferAidDialog"
	ui_layer.add_child(transfer_aid_dlg)

	tech_tree_dlg = TechTreeViewScript.new()
	tech_tree_dlg.name = "TechTreeView"
	ui_layer.add_child(tech_tree_dlg)

	settings_dlg = SettingsKeybindsDialogScript.new()
	settings_dlg.name = "SettingsKeybindsDialog"
	ui_layer.add_child(settings_dlg)

	quick_help_dlg = QuickHelpDialogScript.new()
	quick_help_dlg.name = "QuickHelpDialog"
	ui_layer.add_child(quick_help_dlg)

	union_dlg = UnionDialogScript.new()
	union_dlg.name = "UnionDialog"
	ui_layer.add_child(union_dlg)

	_build_sync_overlay(ui_layer)

	if not GameBridge.native_loaded:
		_show_native_module_error_overlay(ui_layer)

	hud.bind_controllers(map_ctrl, passport_dlg, country_action_dlg, war_analyzer_dlg, un_charter_dlg, military_base_dlg, peace_treaty_dlg, territory_deal_dlg, economy_trade_dlg)
	if hud.has_method("bind_extended_dialogs"):
		hud.bind_extended_dialogs(transfer_aid_dlg, tech_tree_dlg, settings_dlg, quick_help_dlg, union_dlg)

	menu_lobby.start_modern_world.connect(_on_start_modern_world)
	menu_lobby.start_custom_editor.connect(_on_start_custom_editor)
	custom_editor.launch_custom_game.connect(_on_launch_custom_game)
	custom_editor.back_to_menu.connect(_on_return_to_menu)
	hud.return_to_menu_requested.connect(_on_return_to_menu)
	if hud.has_signal("open_saves_browser_requested"):
		hud.open_saves_browser_requested.connect(func():
			if menu_lobby != null and menu_lobby.has_method("open_saves_overlay_from_game"):
				menu_lobby.call("open_saves_overlay_from_game")
		)
	if passport_dlg != null and passport_dlg.has_signal("pick_capital_on_map_requested"):
		passport_dlg.pick_capital_on_map_requested.connect(func(cid: int):
			if map_ctrl != null and map_ctrl.has_method("start_capital_pick_mode"):
				map_ctrl.start_capital_pick_mode(cid)
		)
	if passport_dlg != null and passport_dlg.has_signal("open_union_requested"):
		passport_dlg.open_union_requested.connect(func(aid: int):
			if union_dlg != null and union_dlg.has_method("open_dialog"):
				union_dlg.call("open_dialog", aid)
		)
	if map_ctrl != null and map_ctrl.has_signal("capital_region_picked"):
		map_ctrl.capital_region_picked.connect(func(rid: int):
			if passport_dlg != null and passport_dlg.has_method("on_map_capital_picked"):
				passport_dlg.on_map_capital_picked(rid)
		)
	if country_action_dlg != null and country_action_dlg.has_signal("pick_war_goal_region_requested"):
		country_action_dlg.pick_war_goal_region_requested.connect(func(target_cid: int):
			if map_ctrl != null and map_ctrl.has_method("start_war_goal_region_pick_mode"):
				map_ctrl.start_war_goal_region_pick_mode(target_cid)
		)
	if map_ctrl != null and map_ctrl.has_signal("war_goal_region_picked"):
		map_ctrl.war_goal_region_picked.connect(func(rid: int):
			if country_action_dlg != null and country_action_dlg.has_method("on_map_war_goal_region_picked"):
				country_action_dlg.on_map_war_goal_region_picked(rid)
		)
	if war_analyzer_dlg != null and war_analyzer_dlg.has_signal("war_goal_highlight_changed"):
		war_analyzer_dlg.war_goal_highlight_changed.connect(func(rids: PackedInt32Array):
			if map_ctrl != null and map_ctrl.has_method("set_war_goal_highlight_regions"):
				map_ctrl.set_war_goal_highlight_regions(rids)
		)
	if peace_treaty_dlg != null and peace_treaty_dlg.has_signal("war_goal_highlight_changed"):
		peace_treaty_dlg.war_goal_highlight_changed.connect(func(rids: PackedInt32Array):
			if map_ctrl != null and map_ctrl.has_method("set_war_goal_highlight_regions"):
				map_ctrl.set_war_goal_highlight_regions(rids)
		)

	GameBridge.mp_sync_progress.connect(_on_mp_sync_progress)
	GameBridge.mp_match_ready_to_enter.connect(_on_mp_match_ready_to_enter)
	GameBridge.mp_sync_failed.connect(_on_mp_sync_failed)
	GameBridge.mp_state_changed.connect(_on_mp_state_changed)
	GameBridge.session_reloaded_from_save.connect(_on_session_reloaded_from_save)


func _build_sync_overlay(ui_layer: CanvasLayer) -> void:
	_sync_overlay = PanelContainer.new()
	_sync_overlay.name = "MPSyncOverlay"
	_sync_overlay.visible = false
	_sync_overlay.anchor_left = 0.5
	_sync_overlay.anchor_right = 0.5
	_sync_overlay.anchor_top = 0.5
	_sync_overlay.anchor_bottom = 0.5
	_sync_overlay.offset_left = -240
	_sync_overlay.offset_right = 240
	_sync_overlay.offset_top = -84
	_sync_overlay.offset_bottom = 84
	_sync_overlay.add_theme_stylebox_override("panel", DesignTokens.make_flat(DesignTokens.BG_BASE, DesignTokens.ACCENT_AMBER, 1, 2, 18, 14))
	ui_layer.add_child(_sync_overlay)

	var vb := VBoxContainer.new()
	vb.add_theme_constant_override("separation", 10)
	_sync_overlay.add_child(vb)

	_sync_title_lbl = Label.new()
	_sync_title_lbl.text = "СИНХРОНИЗАЦИЯ ПАРТИИ"
	DesignTokens.apply_display(_sync_title_lbl, 14, true, DesignTokens.ACCENT_AMBER)
	vb.add_child(_sync_title_lbl)

	_sync_detail_lbl = Label.new()
	_sync_detail_lbl.text = "Ожидание данных от хоста..."
	_sync_detail_lbl.autowrap_mode = TextServer.AUTOWRAP_WORD
	DesignTokens.apply_ui(_sync_detail_lbl, 12, "regular", DesignTokens.TEXT_PRIMARY)
	vb.add_child(_sync_detail_lbl)

	_sync_bar = ProgressBar.new()
	_sync_bar.min_value = 0.0
	_sync_bar.max_value = 100.0
	_sync_bar.value = 0.0
	_sync_bar.custom_minimum_size = Vector2(0, 18)
	_sync_bar.show_percentage = true
	vb.add_child(_sync_bar)

	var btn_row := HBoxContainer.new()
	btn_row.alignment = BoxContainer.ALIGNMENT_END
	vb.add_child(btn_row)

	var cancel_btn := Button.new()
	cancel_btn.text = "Выйти в лобби"
	DesignTokens.style_button(cancel_btn, "danger", 12, 4)
	cancel_btn.pressed.connect(_on_return_to_menu)
	btn_row.add_child(cancel_btn)


func _show_native_module_error_overlay(ui_layer: CanvasLayer) -> void:
	var backdrop := ColorRect.new()
	backdrop.name = "NativeErrorBackdrop"
	backdrop.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	backdrop.color = Color(0.04, 0.05, 0.07, 0.92)
	ui_layer.add_child(backdrop)

	var panel := PanelContainer.new()
	panel.anchor_left = 0.5
	panel.anchor_right = 0.5
	panel.anchor_top = 0.5
	panel.anchor_bottom = 0.5
	panel.offset_left = -310
	panel.offset_right = 310
	panel.offset_top = -135
	panel.offset_bottom = 135
	panel.add_theme_stylebox_override("panel", DesignTokens.make_flat(DesignTokens.BG_BASE, DesignTokens.ACCENT_RED, 1, 2, 22, 18))
	backdrop.add_child(panel)

	var vb := VBoxContainer.new()
	vb.add_theme_constant_override("separation", 12)
	panel.add_child(vb)

	var title := Label.new()
	title.text = "МОДУЛЬ СИМУЛЯЦИИ НЕ ЗАГРУЖЕН"
	DesignTokens.apply_display(title, 16, true, DesignTokens.ACCENT_RED)
	vb.add_child(title)

	var body := Label.new()
	body.text = "Нативная библиотека ядра игры (libpixelwar_core) не была инициализирована движком Godot 4.\n\nРекомендуемое действие:\n1. Закройте окно и перезапустите игру через штатный лаунчер проекта.\n2. Проверьте целостность файлов в папке bin/ и убедитесь, что антивирус не заблокировал модуль ядра."
	body.autowrap_mode = TextServer.AUTOWRAP_WORD
	DesignTokens.apply_ui(body, 13, "regular", DesignTokens.TEXT_PRIMARY)
	vb.add_child(body)

	var btn_row := HBoxContainer.new()
	btn_row.alignment = BoxContainer.ALIGNMENT_END
	vb.add_child(btn_row)

	var quit_btn := Button.new()
	quit_btn.text = "Закрыть игру"
	DesignTokens.style_button(quit_btn, "danger", 13, 6)
	quit_btn.pressed.connect(func(): get_tree().quit(1))
	btn_row.add_child(quit_btn)


func _on_start_modern_world(country_id: int, difficulty: int, mp_mode: String,
		host_ip: String, port: int, save_path: String) -> void:
	GameBridge.player_country_id = country_id
	GameBridge.difficulty = difficulty
	GameBridge.game_mode = "modern_world"
	GameBridge.is_multiplayer = (mp_mode == "host" or mp_mode == "client" or mp_mode == "host_lobby" or mp_mode == "client_lobby")
	GameBridge.is_host = (mp_mode != "client" and mp_mode != "client_lobby")
	_mp_bound_world = false

	if GameBridge.sim == null:
		return

	# MULTIPLAYER CLIENT: NEVER load a local world or run step_tick()! Wait strictly for verified host MatchManifest + Ch 1 snapshot!
	if GameBridge.is_multiplayer and not GameBridge.is_host:
		if mp_mode == "client" and GameBridge.net != null:
			GameBridge.net.call("connect_to_host", host_ip, port)
		menu_lobby.visible = false
		custom_editor.visible = false
		country_action_dlg.visible = false
		if GameBridge.mp_world_ready_pending and GameBridge.sim.call("is_initialized"):
			_enter_synced_mp_world()
		else:
			hud.visible = false
			map_ctrl.visible = false
			city_overlay.visible = false
			_sync_title_lbl.text = "ЗАГРУЗКА ПАРТИИ С ХОСТА"
			_sync_detail_lbl.text = "Ожидание подтверждённого снимка мира..."
			_sync_bar.value = float(GameBridge.net.call("get_client_snapshot_progress")) * 100.0 if GameBridge.net != null else 0.0
			_sync_overlay.visible = true
		return

	# SINGLEPLAYER OR MULTIPLAYER HOST:
	# - Guard: if host lobby is in save-load mode, NEVER regenerate a new world from seed!
	var effective_save_path := save_path
	if effective_save_path == "" and GameBridge.is_host and GameBridge.mp_from_save and GameBridge.loaded_save_path != "":
		effective_save_path = GameBridge.loaded_save_path

	# - If loading an explicit .pwsave: validate first, load WITHOUT overwriting world_seed or regenerating world!
	# - If starting a new world: apply fresh unique world_seed & dynamic_world_mode BEFORE load_baked_world!
	var loaded := false
	if effective_save_path != "":
		var insp: Dictionary = {}
		if GameBridge.sim.has_method("inspect_save_file"):
			insp = GameBridge.sim.call("inspect_save_file", effective_save_path, true)
			if not bool(insp.get("valid", false)):
				var err_detail := str(insp.get("error_ru", "Файл повреждён или несовместим."))
				var err_msg := "Не удалось загрузить сохранение «%s»: %s" % [effective_save_path.get_file(), err_detail]
				if menu_lobby != null and menu_lobby.has_method("show_save_error"):
					menu_lobby.call("show_save_error", err_msg)
				elif menu_lobby != null and menu_lobby.has_method("show_mp_error"):
					menu_lobby.call("show_mp_error", err_msg)
				GameBridge.notification_received.emit("info_toast", err_msg)
				return
		loaded = bool(GameBridge.sim.call("load_world_from_file", effective_save_path))
		if not loaded:
			var sim_err := str(GameBridge.sim.call("get_last_save_error")) if GameBridge.sim.has_method("get_last_save_error") else ""
			var err_msg := "Не удалось загрузить файл сохранения «%s»%s" % [effective_save_path.get_file(), (": " + sim_err) if sim_err != "" else ". Файл повреждён или недоступен."]
			if menu_lobby != null and menu_lobby.has_method("show_save_error"):
				menu_lobby.call("show_save_error", err_msg)
			elif menu_lobby != null and menu_lobby.has_method("show_mp_error"):
				menu_lobby.call("show_mp_error", err_msg)
			GameBridge.notification_received.emit("info_toast", err_msg)
			return
		GameBridge.mp_from_save = true
		GameBridge.loaded_save_path = effective_save_path
		GameBridge.mp_save_name = str(insp.get("slot_name", effective_save_path.get_file().get_basename()))
		GameBridge._last_autosave_ym = -1
		var ws_loaded: Dictionary = GameBridge.sim.call("get_world_summary")
		if ws_loaded.has("difficulty"):
			GameBridge.difficulty = clampi(int(ws_loaded.get("difficulty", GameBridge.difficulty)), 0, 4)
		if GameBridge.sim.has_method("get_random_seed"):
			GameBridge.mp_random_seed = int(GameBridge.sim.call("get_random_seed"))
		if GameBridge.sim.has_method("is_custom_map"):
			GameBridge.mp_is_custom_map = bool(GameBridge.sim.call("is_custom_map"))
			GameBridge.game_mode = "custom_map" if GameBridge.mp_is_custom_map else "modern_world"
		if GameBridge.sim.has_method("is_dynamic_world_mode"):
			GameBridge.dynamic_world_mode = bool(GameBridge.sim.call("is_dynamic_world_mode"))
		if GameBridge.sim.has_method("get_sandbox_settings"):
			GameBridge.sandbox_config = GameBridge.sim.call("get_sandbox_settings")
		# Verify selected country is alive in loaded save (fallback cleanly to main_country_id or first alive country)
		var alive_ids: Dictionary = {}
		for cb in GameBridge.sim.call("get_all_countries_summary"):
			if cb is Dictionary:
				alive_ids[int(cb.get("id", 0))] = true
		if not alive_ids.is_empty() and not alive_ids.has(country_id):
			var main_cid := int(insp.get("main_country_id", 0))
			if main_cid > 0 and alive_ids.has(main_cid):
				country_id = main_cid
			else:
				country_id = int(alive_ids.keys()[0])
			GameBridge.player_country_id = country_id
	else:
		GameBridge.mp_from_save = false
		GameBridge.loaded_save_path = ""
		GameBridge.mp_save_name = ""
		GameBridge.mp_is_custom_map = false
		GameBridge._last_autosave_ym = -1
		if GameBridge.sim.has_method("set_dynamic_world_mode"):
			GameBridge.sim.call("set_dynamic_world_mode", GameBridge.dynamic_world_mode)
		if GameBridge.sim.has_method("set_random_seed"):
			if GameBridge.mp_random_seed <= 0:
				GameBridge.mp_random_seed = GameBridge.generate_fresh_world_seed()
			GameBridge.sim.call("set_random_seed", GameBridge.mp_random_seed)
		loaded = bool(GameBridge.sim.call("load_baked_world",
			"res://data/world_map/ownership_init.png",
			"res://data/world_map/regions.png",
			"res://data/world_map/terrain.png",
			"res://data/world_map/world_metadata.json",
			"res://data/technologies.json",
			"res://data/units.json",
			difficulty))
		if loaded and GameBridge.sim.has_method("get_random_seed"):
			GameBridge.mp_random_seed = int(GameBridge.sim.call("get_random_seed"))
		if loaded and GameBridge.sim.has_method("cmd_sandbox_set_config"):
			GameBridge.sim.call("cmd_sandbox_set_config", true, GameBridge.sandbox_config)
			GameBridge.sandbox_config = GameBridge.sim.call("get_sandbox_settings")

	if not loaded:
		return

	if GameBridge.is_multiplayer:
		GameBridge.sim.call("set_human_country", country_id)
		GameBridge.sync_co_op_members_to_sim()
	else:
		GameBridge.mp_in_match = false
		GameBridge.sim.call("set_human_country", country_id)

	map_ctrl.visible = true
	city_overlay.visible = true
	var t_path := "" if GameBridge.mp_is_custom_map else "res://data/world_map/terrain.png"
	map_ctrl.bind_world_from_sim(t_path, not GameBridge.mp_is_custom_map)
	if effective_save_path != "":
		map_ctrl.focus_on_country(country_id, true)
	_mp_bound_world = true
	_mp_bound_custom_map = GameBridge.mp_is_custom_map

	if mp_mode == "host" and GameBridge.net != null:
		GameBridge.net.call("start_server", "0.0.0.0", port, 8)
		if GameBridge.radmin != null:
			var cinfo: Dictionary = GameBridge.sim.call("get_country_info", country_id)
			GameBridge.radmin.call("start_beacon_host", menu_lobby.get_lobby_name(), port,
				"Современный мир", 1, 8, effective_save_path != "", str(cinfo.get("name", "")))
		GameBridge.host_begin_match_sync(GameBridge.mp_random_seed, 1)
	elif mp_mode == "host_lobby" and GameBridge.net != null:
		# ENet server & Radmin beacon are ALREADY running from the shared pre-match lobby!
		# Begin authoritative MatchManifest + paced Ch 1 snapshot + READY_BARRIER!
		GameBridge.host_begin_match_sync(GameBridge.mp_random_seed, 1)
		if GameBridge.net_state == GameBridge.NetState.READY_BARRIER:
			_sync_title_lbl.text = "ОЖИДАНИЕ ИГРОКОВ"
			_sync_detail_lbl.text = "Передача снимка мира подключённым игрокам..."
			_sync_bar.value = 0.0
			_sync_overlay.visible = true
	else:
		GameBridge.game_speed = 1

	menu_lobby.visible = false
	custom_editor.visible = false
	country_action_dlg.visible = false
	hud.visible = true
	if MusicController != null and MusicController.has_method("set_context_gameplay"):
		MusicController.set_context_gameplay()
	if DiscordPresence != null and DiscordPresence.has_method("set_context_match"):
		DiscordPresence.set_context_match(true)
	if hud.has_method("on_session_reloaded"):
		hud.call("on_session_reloaded")
	else:
		hud.refresh_hud()


func _close_all_session_dialogs() -> void:
	if country_action_dlg != null:
		if country_action_dlg.has_method("close_submodals"):
			country_action_dlg.close_submodals()
		country_action_dlg.visible = false
	if passport_dlg != null:
		passport_dlg.visible = false
	if war_analyzer_dlg != null:
		war_analyzer_dlg.visible = false
	if un_charter_dlg != null:
		if un_charter_dlg.has_method("dismiss_confirm_overlay"):
			un_charter_dlg.dismiss_confirm_overlay()
		un_charter_dlg.visible = false
	if military_base_dlg != null:
		military_base_dlg.visible = false
	if peace_treaty_dlg != null:
		peace_treaty_dlg.visible = false
	if territory_deal_dlg != null:
		territory_deal_dlg.close_dialog()
	if economy_trade_dlg != null:
		economy_trade_dlg.close_dialog()
	if transfer_aid_dlg != null:
		transfer_aid_dlg.close_dialog()
	if tech_tree_dlg != null:
		tech_tree_dlg.close_dialog()
	if settings_dlg != null:
		settings_dlg.close_dialog()
	if quick_help_dlg != null:
		quick_help_dlg.close_dialog()
	if union_dlg != null:
		union_dlg.close_dialog()


func _show_sync_overlay(title_txt: String, detail_txt: String, reset_bar: bool = false) -> void:
	if _sync_overlay == null:
		return
	var was_visible := _sync_overlay.visible
	if title_txt != "":
		_sync_title_lbl.text = title_txt
	if detail_txt != "":
		_sync_detail_lbl.text = detail_txt
	if reset_bar and not was_visible:
		_sync_bar.value = 0.0
	if not was_visible:
		_sync_overlay.visible = true
		if _mp_bound_world:
			GameBridge.mp_blocking_overlay_count += 1


func _enter_synced_mp_world() -> void:
	GameBridge.mp_world_ready_pending = false
	_sync_overlay.visible = false
	menu_lobby.visible = false
	custom_editor.visible = false
	var t_path := "" if GameBridge.mp_is_custom_map else "res://data/world_map/terrain.png"
	var first_bind := (not _mp_bound_world) or (_mp_bound_custom_map != GameBridge.mp_is_custom_map)
	if first_bind:
		_close_all_session_dialogs()
		map_ctrl.visible = true
		city_overlay.visible = true
		map_ctrl.bind_world_from_sim(t_path, not GameBridge.mp_is_custom_map)
		_mp_bound_world = true
		_mp_bound_custom_map = GameBridge.mp_is_custom_map
		map_ctrl.focus_on_country(GameBridge.player_country_id, true)
	else:
		# Same grid (mid-match save reload or rare emergency resync): incremental dirty-chunk refresh!
		if GameBridge.mp_sync_reason == "Загрузка сохранения":
			_close_all_session_dialogs()
		map_ctrl.refresh_world_after_snapshot(t_path, not GameBridge.mp_is_custom_map)
		if GameBridge.mp_sync_reason == "Загрузка сохранения":
			map_ctrl.focus_on_country(GameBridge.player_country_id, true)
	hud.visible = true
	if MusicController != null and MusicController.has_method("set_context_gameplay"):
		MusicController.set_context_gameplay()
	if DiscordPresence != null and DiscordPresence.has_method("set_context_match"):
		DiscordPresence.set_context_match(first_bind)
	if hud.has_method("on_session_reloaded"):
		hud.call("on_session_reloaded")
	else:
		hud.refresh_hud()


func _on_mp_sync_progress(progress_pct: float, label_ru: String) -> void:
	if _sync_overlay == null:
		return
	if GameBridge.net_state == GameBridge.NetState.LOADING_SNAPSHOT or GameBridge.net_state == GameBridge.NetState.READY_BARRIER or GameBridge.net_state == GameBridge.NetState.RECONNECTING:
		_sync_bar.value = clampf(progress_pct, 0.0, 100.0)
		if label_ru != "":
			_sync_detail_lbl.text = label_ru
		if not _mp_bound_world and not menu_lobby.visible and not _sync_overlay.visible:
			var r_title := GameBridge.mp_sync_reason.to_upper() if GameBridge.mp_sync_reason != "" else "ВХОД В ПАРТИЮ"
			_show_sync_overlay(r_title, label_ru, false)


func _on_mp_state_changed(new_state: int, status_ru: String) -> void:
	if new_state == GameBridge.NetState.IN_GAME:
		_sync_overlay.visible = false
	elif new_state == GameBridge.NetState.READY_BARRIER and GameBridge.is_host:
		var h_title := "ЗАГРУЗКА СОХРАНЕНИЯ" if GameBridge.mp_from_save else "ОЖИДАНИЕ ИГРОКОВ"
		_show_sync_overlay(h_title, status_ru if status_ru != "" else "Ожидание подтверждения готовности...", false)
	elif (new_state == GameBridge.NetState.LOADING_SNAPSHOT or new_state == GameBridge.NetState.RECONNECTING) and not GameBridge.is_host and not menu_lobby.visible and not GameBridge.mp_quiet_desync_mode:
		var reason_txt := GameBridge.mp_sync_reason if GameBridge.mp_sync_reason != "" else ("Загрузка сохранения" if GameBridge.mp_from_save else "Вход в партию")
		var detail_txt := status_ru if status_ru != "" else reason_txt
		_show_sync_overlay(reason_txt.to_upper(), detail_txt, not _sync_overlay.visible)


func _on_mp_match_ready_to_enter(_manifest: Dictionary) -> void:
	if GameBridge.is_multiplayer and not GameBridge.is_host:
		_enter_synced_mp_world()


func _on_mp_sync_failed(reason: String) -> void:
	_sync_overlay.visible = false
	_on_return_to_menu()
	if menu_lobby != null and menu_lobby.has_method("show_mp_error"):
		menu_lobby.call("show_mp_error", reason)


func _on_session_reloaded_from_save(_save_name: String) -> void:
	_close_all_session_dialogs()
	if map_ctrl != null:
		map_ctrl.visible = true
		var t_path := "" if GameBridge.mp_is_custom_map else "res://data/world_map/terrain.png"
		map_ctrl.bind_world_from_sim(t_path, not GameBridge.mp_is_custom_map)
		map_ctrl.focus_on_country(GameBridge.player_country_id, true)
	if hud != null:
		if hud.has_method("on_session_reloaded"):
			hud.call("on_session_reloaded")
		else:
			hud.refresh_hud()


func _on_start_custom_editor(difficulty: int) -> void:
	GameBridge.difficulty = difficulty
	GameBridge.game_mode = "custom_map"
	GameBridge.is_multiplayer = false
	GameBridge.is_host = true
	GameBridge.game_speed = 0
	menu_lobby.visible = false
	hud.visible = false
	country_action_dlg.visible = false
	map_ctrl.visible = true
	city_overlay.visible = true
	custom_editor.open_editor(map_ctrl, passport_dlg)


func _on_launch_custom_game(country_id: int) -> void:
	GameBridge.player_country_id = country_id
	GameBridge.game_mode = "custom_map"
	GameBridge.mp_is_custom_map = true
	if GameBridge.sim:
		if GameBridge.sim.has_method("set_is_custom_map"):
			GameBridge.sim.call("set_is_custom_map", true)
		if GameBridge.sim.has_method("cmd_sandbox_set_config"):
			GameBridge.sim.call("cmd_sandbox_set_config", true, GameBridge.sandbox_config)
			GameBridge.sandbox_config = GameBridge.sim.call("get_sandbox_settings")
		GameBridge.sim.call("set_human_country", country_id)
	map_ctrl.focus_on_country(country_id, true)
	hud.visible = true
	GameBridge.game_speed = 1
	if MusicController != null and MusicController.has_method("set_context_gameplay"):
		MusicController.set_context_gameplay()
	if DiscordPresence != null and DiscordPresence.has_method("set_context_match"):
		DiscordPresence.set_context_match(true)
	hud.refresh_hud()


func _on_return_to_menu() -> void:
	GameBridge.game_speed = 0
	GameBridge.reset_multiplayer_session()
	_mp_bound_world = false
	_mp_bound_custom_map = false
	if _sync_overlay != null:
		_sync_overlay.visible = false
	hud.visible = false
	custom_editor.visible = false
	_close_all_session_dialogs()
	if weather_precip_overlay != null:
		weather_precip_overlay.visible = false
	city_overlay.visible = false
	map_ctrl.visible = false
	if menu_lobby != null and menu_lobby.has_method("reset_to_start_screen"):
		menu_lobby.call("reset_to_start_screen")
	menu_lobby.visible = true
	if MusicController != null and MusicController.has_method("set_context_menu"):
		MusicController.set_context_menu()
	if DiscordPresence != null and DiscordPresence.has_method("set_context_menu"):
		DiscordPresence.set_context_menu()
