extends Node
## Main scene orchestrator wiring WorldMapController, screen-space CityOverlay (behind HUD),
## MainMenuLobby, CustomMapEditorUI, TacticalHUD, CountryActionDialog, and CountryPassportDialog.

var map_ctrl: WorldMapController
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
var trade_market_dlg: TradeMarketDialog
var missile_strike_dlg: MissileStrikeDialog


func _ready() -> void:
	# Apply crisp MSDF default UI font globally so fullscreen / 2K / 125% DPI stays razor-sharp
	var proj_theme := ThemeDB.get_project_theme()
	if proj_theme != null:
		proj_theme.default_font = IconLibrary.get_mono_font(false)
		proj_theme.set_font("bold_font", "RichTextLabel", IconLibrary.get_mono_font(true))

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

	trade_market_dlg = TradeMarketDialog.new()
	trade_market_dlg.name = "TradeMarketDialog"
	ui_layer.add_child(trade_market_dlg)

	missile_strike_dlg = MissileStrikeDialog.new()
	missile_strike_dlg.name = "MissileStrikeDialog"
	ui_layer.add_child(missile_strike_dlg)

	hud.bind_controllers(map_ctrl, passport_dlg, country_action_dlg, war_analyzer_dlg, un_charter_dlg, military_base_dlg, peace_treaty_dlg, territory_deal_dlg, trade_market_dlg, missile_strike_dlg)

	menu_lobby.start_modern_world.connect(_on_start_modern_world)
	menu_lobby.start_custom_editor.connect(_on_start_custom_editor)
	custom_editor.launch_custom_game.connect(_on_launch_custom_game)
	custom_editor.back_to_menu.connect(_on_return_to_menu)
	hud.return_to_menu_requested.connect(_on_return_to_menu)


func _on_start_modern_world(country_id: int, difficulty: int, mp_mode: String,
		host_ip: String, port: int, save_path: String) -> void:
	GameBridge.player_country_id = country_id
	GameBridge.difficulty = difficulty
	GameBridge.game_mode = "modern_world"
	GameBridge.is_multiplayer = (mp_mode == "host" or mp_mode == "client" or mp_mode == "host_lobby" or mp_mode == "client_lobby")
	GameBridge.is_host = (mp_mode != "client" and mp_mode != "client_lobby")

	if GameBridge.sim == null:
		return

	var loaded := false
	if save_path != "":
		loaded = GameBridge.sim.call("load_world_from_file", save_path)
	if not loaded:
		loaded = GameBridge.sim.call("load_baked_world",
			"res://data/world_map/ownership_init.png",
			"res://data/world_map/regions.png",
			"res://data/world_map/terrain.png",
			"res://data/world_map/world_metadata.json",
			"res://data/technologies.json",
			"res://data/units.json",
			difficulty)

	if not loaded:
		return

	if GameBridge.is_multiplayer:
		GameBridge.mp_in_match = true
		if GameBridge.sim.has_method("set_random_seed"):
			GameBridge.sim.call("set_random_seed", GameBridge.mp_random_seed)
		GameBridge.sim.call("set_human_country", country_id)
		if GameBridge.sim.has_method("set_human_countries"):
			GameBridge.sim.call("set_human_countries", GameBridge.get_all_human_country_ids())
	else:
		GameBridge.mp_in_match = false
		GameBridge.sim.call("set_human_country", country_id)

	map_ctrl.visible = true
	city_overlay.visible = true
	map_ctrl.bind_world_from_sim("res://data/world_map/terrain.png", true)

	if mp_mode == "host" and GameBridge.net != null:
		GameBridge.net.call("start_server", "0.0.0.0", port, 8)
		if GameBridge.radmin != null:
			var cinfo: Dictionary = GameBridge.sim.call("get_country_info", country_id)
			GameBridge.radmin.call("start_beacon_host", menu_lobby.get_lobby_name(), port,
				"Современный мир", 1, 8, save_path != "", str(cinfo.get("name", "")))
	elif mp_mode == "host_lobby" and GameBridge.net != null:
		# ENet server & Radmin beacon are ALREADY running from the shared pre-match lobby!
		# Push authoritative initial snapshot to all connected friends right away.
		var snap: PackedByteArray = GameBridge.sim.call("serialize_world_bytes")
		if snap.size() > 0:
			GameBridge.net.call("broadcast_full_snapshot", snap)
	elif mp_mode == "client" and GameBridge.net != null:
		GameBridge.net.call("connect_to_host", host_ip, port)
	elif mp_mode == "client_lobby" and GameBridge.net != null:
		# Already connected to host ENet from the shared pre-match lobby — request snapshot!
		GameBridge.net.call("request_full_snapshot")

	menu_lobby.visible = false
	custom_editor.visible = false
	country_action_dlg.visible = false
	hud.visible = true
	GameBridge.game_speed = 1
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
	if GameBridge.sim:
		GameBridge.sim.call("set_human_country", country_id)
	map_ctrl.focus_on_country(country_id, true)
	hud.visible = true
	GameBridge.game_speed = 1
	hud.refresh_hud()


func _on_return_to_menu() -> void:
	GameBridge.game_speed = 0
	GameBridge.reset_multiplayer_session()
	hud.visible = false
	custom_editor.visible = false
	country_action_dlg.visible = false
	passport_dlg.visible = false
	if peace_treaty_dlg != null:
		peace_treaty_dlg.visible = false
	if territory_deal_dlg != null:
		territory_deal_dlg.close_dialog()
	if trade_market_dlg != null:
		trade_market_dlg.visible = false
	if missile_strike_dlg != null:
		missile_strike_dlg.visible = false
	city_overlay.visible = false
	map_ctrl.visible = false
	menu_lobby.visible = true
