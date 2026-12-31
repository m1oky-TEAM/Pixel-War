extends Node
## Tactical AudioManager with Soft LowPass Bus, Atmospheric Terrain Echo Bus,
## and Strict Camera Viewport/Zoom Spatial Attenuation (zero global combat noise!).

const POOL_SIZE: int = 24
const AUDIO_DIR: String = "res://assets/audio/"

const BUS_UI := "SFX_UI"
const BUS_COMBAT_DRY := "SFX_Combat_Dry"
const BUS_COMBAT_ECHO := "SFX_Combat_Echo"

const SOUND_FILES: Dictionary = {
	"war_declared": "war_declared.wav",
	"sector_capture": "sector_capture.wav",
	"battle_gunfire": "battle_gunfire.wav",
	"unit_move": "unit_move.wav",
	"build_complete": "build_complete.wav",
	"tech_unlocked": "tech_unlocked.wav",
	"nuke_alarm": "nuke_alarm.wav",
	"nuke_explosion": "nuke_explosion.wav",
	"ui_click": "ui_click.wav",
	"ui_confirm": "ui_confirm.wav",
	"diplo_alliance": "diplo_alliance.wav",
	"diplo_reject": "diplo_reject.wav",
}

var _pool: Array[AudioStreamPlayer] = []
var _streams: Dictionary = {}
var _last_played_ms: Dictionary = {}
var _muted: bool = false
var _volume_percent: float = 72.0
var _pool_cursor: int = 0

var _camera_ref: Camera2D = null
var _map_scale: float = 1.0
var _world_w: float = 5760.0
var _is_headless: bool = false
var _bus_ui_name: StringName = &"Master"
var _bus_dry_name: StringName = &"Master"
var _has_echo_bus: bool = false
var _sp_audible: bool = false
var _sp_dry: float = 0.0
var _sp_echo: float = 0.0
var _sp_dist_norm: float = 1.0
var _combat_frame_id: int = -1
var _combat_voices_this_frame: int = 0


func _ready() -> void:
	_is_headless = (DisplayServer.get_name() == "headless")
	_setup_audio_buses()
	_bus_ui_name = StringName(BUS_UI) if AudioServer.get_bus_index(BUS_UI) != -1 else &"Master"
	_bus_dry_name = StringName(BUS_COMBAT_DRY) if AudioServer.get_bus_index(BUS_COMBAT_DRY) != -1 else &"Master"
	_has_echo_bus = AudioServer.get_bus_index(BUS_COMBAT_ECHO) != -1
	for i in range(POOL_SIZE):
		var p := AudioStreamPlayer.new()
		p.name = "SfxPlayer_%d" % i
		p.bus = _bus_ui_name
		add_child(p)
		_pool.append(p)
	_load_all_wavs()


func _setup_audio_buses() -> void:
	if DisplayServer.get_name() == "headless":
		return
	# 1. Soft UI bus
	if AudioServer.get_bus_index(BUS_UI) == -1:
		var idx := AudioServer.bus_count
		AudioServer.add_bus(idx)
		AudioServer.set_bus_name(idx, BUS_UI)
		AudioServer.set_bus_send(idx, "Master")
		var lp_ui := AudioEffectLowPassFilter.new()
		lp_ui.cutoff_hz = 4200.0
		lp_ui.resonance = 0.5
		AudioServer.add_bus_effect(idx, lp_ui)

	# 2. Muffled deep tactical combat dry bus (AudioEffectLowPassFilter)
	if AudioServer.get_bus_index(BUS_COMBAT_DRY) == -1:
		var idx := AudioServer.bus_count
		AudioServer.add_bus(idx)
		AudioServer.set_bus_name(idx, BUS_COMBAT_DRY)
		AudioServer.set_bus_send(idx, "Master")
		var lp_dry := AudioEffectLowPassFilter.new()
		lp_dry.cutoff_hz = 1350.0
		lp_dry.resonance = 0.55
		AudioServer.add_bus_effect(idx, lp_dry)

	# 3. Atmospheric battlefield terrain echo bus (LowPass + Delay + Reverb!)
	if AudioServer.get_bus_index(BUS_COMBAT_ECHO) == -1:
		var idx := AudioServer.bus_count
		AudioServer.add_bus(idx)
		AudioServer.set_bus_name(idx, BUS_COMBAT_ECHO)
		AudioServer.set_bus_send(idx, "Master")
		var lp_ec := AudioEffectLowPassFilter.new()
		lp_ec.cutoff_hz = 780.0
		lp_ec.resonance = 0.5
		AudioServer.add_bus_effect(idx, lp_ec)

		var dly := AudioEffectDelay.new()
		dly.tap1_active = true
		dly.tap1_delay_ms = 175.0
		dly.tap1_level_db = -7.5
		dly.tap2_active = true
		dly.tap2_delay_ms = 310.0
		dly.tap2_level_db = -12.0
		dly.feedback_active = false
		dly.dry = 0.15
		AudioServer.add_bus_effect(idx, dly)

		var rev := AudioEffectReverb.new()
		rev.room_size = 0.68
		rev.damping = 0.74
		rev.spread = 0.85
		rev.wet = 0.62
		rev.dry = 0.18
		AudioServer.add_bus_effect(idx, rev)


func bind_camera(cam: Camera2D, scale_val: float = 1.0, world_w: float = 5760.0) -> void:
	_camera_ref = cam
	_map_scale = maxf(0.1, scale_val)
	_world_w = maxf(256.0, world_w)


func _load_all_wavs() -> void:
	for key: String in SOUND_FILES.keys():
		var fname: String = str(SOUND_FILES[key])
		var path: String = AUDIO_DIR + fname
		var st: AudioStreamWAV = _load_pcm16_wav(path)
		if st != null:
			_streams[key] = st


func _load_pcm16_wav(path: String) -> AudioStreamWAV:
	if not FileAccess.file_exists(path):
		if ResourceLoader.exists(path):
			var res := load(path)
			if res is AudioStreamWAV:
				return res as AudioStreamWAV
		return null
	var f := FileAccess.open(path, FileAccess.READ)
	if f == null:
		return null
	var raw: PackedByteArray = f.get_buffer(f.get_length())
	if raw.size() < 44:
		return null
	var mix_rate: int = 44100
	var channels: int = 1
	var bits: int = 16
	var pcm_data := PackedByteArray()
	var pos: int = 12
	while pos + 8 <= raw.size():
		var chunk_id: String = raw.slice(pos, pos + 4).get_string_from_ascii()
		var chunk_sz: int = raw.decode_u32(pos + 4)
		var body_start: int = pos + 8
		var body_end: int = mini(raw.size(), body_start + chunk_sz)
		if chunk_id == "fmt " and body_end - body_start >= 16:
			channels = raw.decode_u16(body_start + 2)
			mix_rate = raw.decode_u32(body_start + 4)
			bits = raw.decode_u16(body_start + 14)
		elif chunk_id == "data":
			pcm_data = raw.slice(body_start, body_end)
			break
		pos = body_end + (chunk_sz & 1)
	if pcm_data.is_empty():
		return null
	var wav := AudioStreamWAV.new()
	wav.format = AudioStreamWAV.FORMAT_16_BITS if bits == 16 else AudioStreamWAV.FORMAT_8_BITS
	wav.mix_rate = mix_rate
	wav.stereo = (channels >= 2)
	wav.data = pcm_data
	return wav


func set_muted(m: bool) -> void:
	_muted = m
	if _is_headless:
		return
	for bname in [BUS_UI, BUS_COMBAT_DRY, BUS_COMBAT_ECHO]:
		var bidx := AudioServer.get_bus_index(bname)
		if bidx >= 0:
			AudioServer.set_bus_mute(bidx, _muted)


func is_muted() -> bool:
	return _muted


func set_volume_percent(pct: float) -> void:
	_volume_percent = clampf(pct, 0.0, 100.0)


func get_volume_percent() -> float:
	return _volume_percent


func get_loaded_sound_count() -> int:
	return _streams.size()


# ==================== SPATIAL ATTENUATION & TERRAIN ECHO MATH ====================
func _compute_spatial_fast(cell_x: float, cell_y: float, min_zoom: float = 1.15) -> bool:
	_sp_audible = false
	_sp_dry = 0.0
	_sp_echo = 0.0
	_sp_dist_norm = 1.0
	if _camera_ref == null or not is_instance_valid(_camera_ref):
		return false
	var z := maxf(0.1, _camera_ref.zoom.x)
	if z < min_zoom:
		return false
	var vp := _camera_ref.get_viewport()
	if vp == null:
		return false
	var vp_size := vp.get_visible_rect().size
	var half_ext := (vp_size * 0.5) / z
	var cam_pos := _camera_ref.position
	var wx := cell_x * _map_scale
	var wy := cell_y * _map_scale
	var dx := fposmod((wx - cam_pos.x) + _world_w * 0.5, _world_w) - _world_w * 0.5
	var dy := wy - cam_pos.y
	if absf(dx) > half_ext.x or absf(dy) > half_ext.y:
		return false
	var max_rad := maxf(1.0, half_ext.length())
	var dist_norm := clampf(Vector2(dx, dy).length() / max_rad, 0.0, 1.0)
	var z_factor := clampf((z - min_zoom) / 2.2, 0.18, 1.0)
	_sp_dry = clampf((1.0 - dist_norm * 0.78) * z_factor, 0.0, 1.0)
	_sp_echo = clampf((0.24 + dist_norm * 0.56) * z_factor, 0.0, 1.0)
	_sp_dist_norm = dist_norm
	_sp_audible = (_sp_dry > 0.02 or _sp_echo > 0.02)
	return _sp_audible


func compute_spatial_attenuation(cell_x: float, cell_y: float, min_zoom: float = 1.15) -> Dictionary:
	# Public API kept for diagnostics & tests; hot combat path uses zero-alloc _compute_spatial_fast()
	_compute_spatial_fast(cell_x, cell_y, min_zoom)
	return {"audible": _sp_audible, "dry_linear": _sp_dry, "echo_linear": _sp_echo, "dist_norm": _sp_dist_norm}


func _can_spawn_combat_voice() -> bool:
	var fid := Engine.get_process_frames()
	if fid != _combat_frame_id:
		_combat_frame_id = fid
		_combat_voices_this_frame = 0
	if _combat_voices_this_frame >= 3:
		return false
	_combat_voices_this_frame += 1
	return true


func play_world_sound(key: String, cell_x: float, cell_y: float, base_db: float = -12.0,
		cooldown_ms: int = 450, min_zoom: float = 1.15) -> bool:
	if _muted or _volume_percent <= 0.5 or _is_headless:
		return false
	if not _streams.has(key):
		return false
	if not _compute_spatial_fast(cell_x, cell_y, min_zoom):
		return false

	var now_ms: int = Time.get_ticks_msec()
	var prev_ms: int = int(_last_played_ms.get(key, -99999))
	if now_ms - prev_ms < cooldown_ms:
		return false
	_last_played_ms[key] = now_ms

	var master_db: float = linear_to_db(clampf(_volume_percent / 100.0, 0.001, 1.0))
	var pitch_v: float = randf_range(0.96, 1.04)

	if _sp_dry > 0.03:
		var p_dry := _acquire_player(false)
		if p_dry != null:
			p_dry.bus = _bus_dry_name
			p_dry.stream = _streams[key] as AudioStream
			p_dry.volume_db = clampf(master_db + base_db + linear_to_db(_sp_dry), -52.0, -4.0)
			p_dry.pitch_scale = pitch_v
			p_dry.play()

	if _sp_echo > 0.04 and _has_echo_bus:
		var p_echo := _acquire_player(false)
		if p_echo != null:
			p_echo.bus = BUS_COMBAT_ECHO
			p_echo.stream = _streams[key] as AudioStream
			p_echo.volume_db = clampf(master_db + base_db - 2.5 + linear_to_db(_sp_echo), -52.0, -6.0)
			p_echo.pitch_scale = pitch_v * 0.98
			p_echo.play()
	return true


# ==================== COMFORTABLE UI & SPATIAL GAMEPLAY HELPERS (-10..-14 dB) ====================
func play_click() -> void:
	_play_ui_sound("ui_click", -14.0, 45)


func play_confirm() -> void:
	_play_ui_sound("ui_confirm", -13.0, 70)


func play_war_horn(cell_x: float = -1.0, cell_y: float = -1.0, player_involved: bool = true) -> void:
	if player_involved or cell_x < 0.0:
		_play_ui_sound("war_declared", -11.0, 900)
	else:
		play_world_sound("war_declared", cell_x, cell_y, -13.0, 900, 1.05)


func play_sector_capture(cell_x: float = -1.0, cell_y: float = -1.0) -> void:
	if cell_x >= 0.0 and cell_y >= 0.0:
		play_world_sound("sector_capture", cell_x, cell_y, -13.5, 420, 1.15)
	else:
		_play_ui_sound("sector_capture", -14.0, 420)


func play_battle_gunfire(cell_x: float = -1.0, cell_y: float = -1.0) -> void:
	if cell_x >= 0.0 and cell_y >= 0.0:
		play_world_sound("battle_gunfire", cell_x, cell_y, -11.5, 950, 1.25)


func play_weapon_fire(weapon_type: int, cell_x: float, cell_y: float) -> void:
	# Spatial per-weapon-class combat audio with strict cooldowns & voice cap (100% silent at world zoom!)
	if _muted or _volume_percent <= 0.5 or _is_headless:
		return
	if not _streams.has("battle_gunfire"):
		return
	if not _compute_spatial_fast(cell_x, cell_y, 1.25):
		return
	var cd_key := "wf_small"
	var cd_ms := 260
	var pitch_base := 1.12
	var base_db := -14.5
	if weapon_type == 1:
		cd_key = "wf_auto"; cd_ms = 290; pitch_base = 0.96; base_db = -13.5
	elif weapon_type == 2:
		cd_key = "wf_tank"; cd_ms = 380; pitch_base = 0.72; base_db = -11.5
	elif weapon_type == 3 or weapon_type == 4:
		cd_key = "wf_arty"; cd_ms = 520; pitch_base = 0.58; base_db = -10.5
	elif weapon_type == 5:
		cd_key = "wf_aam"; cd_ms = 360; pitch_base = 1.24; base_db = -12.5
	elif weapon_type == 6:
		cd_key = "wf_naval"; cd_ms = 480; pitch_base = 0.54; base_db = -10.5
	elif weapon_type >= 7:
		cd_key = "wf_cas"; cd_ms = 280; pitch_base = 0.92; base_db = -12.0

	var now_ms: int = Time.get_ticks_msec()
	var prev_ms: int = int(_last_played_ms.get(cd_key, -99999))
	if now_ms - prev_ms < cd_ms:
		return
	if not _can_spawn_combat_voice():
		return
	_last_played_ms[cd_key] = now_ms

	var master_db: float = linear_to_db(clampf(_volume_percent / 100.0, 0.001, 1.0))
	var pitch_v: float = pitch_base * randf_range(0.95, 1.05)

	if _sp_dry > 0.03:
		var p_dry := _acquire_player(false)
		if p_dry != null:
			p_dry.bus = _bus_dry_name
			p_dry.stream = _streams["battle_gunfire"] as AudioStream
			p_dry.volume_db = clampf(master_db + base_db + linear_to_db(_sp_dry), -52.0, -5.0)
			p_dry.pitch_scale = pitch_v
			p_dry.play()
	if _sp_echo > 0.05 and _has_echo_bus:
		var p_echo := _acquire_player(false)
		if p_echo != null:
			p_echo.bus = BUS_COMBAT_ECHO
			p_echo.stream = _streams["battle_gunfire"] as AudioStream
			p_echo.volume_db = clampf(master_db + base_db - 2.5 + linear_to_db(_sp_echo), -52.0, -7.0)
			p_echo.pitch_scale = pitch_v * 0.94
			p_echo.play()


func play_unit_explosion(cell_x: float, cell_y: float) -> void:
	if _muted or _volume_percent <= 0.5 or _is_headless:
		return
	var skey := "nuke_explosion" if _streams.has("nuke_explosion") else "battle_gunfire"
	if not _streams.has(skey):
		return
	if not _compute_spatial_fast(cell_x, cell_y, 1.20):
		return
	var now_ms: int = Time.get_ticks_msec()
	var prev_ms: int = int(_last_played_ms.get("unit_boom", -99999))
	if now_ms - prev_ms < 420:
		return
	if not _can_spawn_combat_voice():
		return
	_last_played_ms["unit_boom"] = now_ms

	var master_db: float = linear_to_db(clampf(_volume_percent / 100.0, 0.001, 1.0))
	if _sp_dry > 0.03:
		var p_dry := _acquire_player(false)
		if p_dry != null:
			p_dry.bus = _bus_dry_name
			p_dry.stream = _streams[skey] as AudioStream
			p_dry.volume_db = clampf(master_db - 12.0 + linear_to_db(_sp_dry), -52.0, -5.0)
			p_dry.pitch_scale = randf_range(1.25, 1.42) if skey == "nuke_explosion" else randf_range(0.50, 0.62)
			p_dry.play()
	if _sp_echo > 0.05 and _has_echo_bus:
		var p_echo := _acquire_player(false)
		if p_echo != null:
			p_echo.bus = BUS_COMBAT_ECHO
			p_echo.stream = _streams[skey] as AudioStream
			p_echo.volume_db = clampf(master_db - 14.5 + linear_to_db(_sp_echo), -52.0, -7.0)
			p_echo.pitch_scale = 1.15 if skey == "nuke_explosion" else 0.52
			p_echo.play()


func play_unit_move(cell_x: float, cell_y: float) -> void:
	play_world_sound("unit_move", cell_x, cell_y, -13.5, 220, 0.65)


func play_build() -> void:
	play_build_complete()


func play_build_complete() -> void:
	_play_ui_sound("build_complete", -13.0, 240)


func play_tech_unlocked() -> void:
	_play_ui_sound("tech_unlocked", -12.0, 320)


func play_nuke_alarm(cell_x: float = -1.0, cell_y: float = -1.0, player_involved: bool = true) -> void:
	if player_involved or cell_x < 0.0:
		_play_ui_sound("nuke_alarm", -10.5, 900)
	else:
		play_world_sound("nuke_alarm", cell_x, cell_y, -11.5, 900, 0.85)


func play_nuke_explosion(cell_x: float = -1.0, cell_y: float = -1.0) -> void:
	if cell_x >= 0.0 and cell_y >= 0.0:
		play_world_sound("nuke_explosion", cell_x, cell_y, -10.0, 800, 0.55)
	else:
		_play_ui_sound("nuke_explosion", -10.5, 800)


func play_abm_intercept(cell_x: float, cell_y: float) -> void:
	if cell_x >= 0.0 and cell_y >= 0.0:
		play_world_sound("sector_capture", cell_x, cell_y, -11.5, 450, 0.70)


func play_alliance() -> void:
	_play_ui_sound("diplo_alliance", -12.5, 350)


func play_diplo_reject() -> void:
	_play_ui_sound("diplo_reject", -13.0, 280)


func _play_ui_sound(key: String, gain_db: float, cooldown_ms: int) -> void:
	if _muted or _volume_percent <= 0.5 or _is_headless:
		return
	if not _streams.has(key):
		return
	var now_ms: int = Time.get_ticks_msec()
	var prev_ms: int = int(_last_played_ms.get(key, -99999))
	if now_ms - prev_ms < cooldown_ms:
		return
	_last_played_ms[key] = now_ms

	var player: AudioStreamPlayer = _acquire_player(true)
	if player == null:
		return
	var master_db: float = linear_to_db(clampf(_volume_percent / 100.0, 0.001, 1.0))
	player.bus = _bus_ui_name
	player.stream = _streams[key] as AudioStream
	player.volume_db = clampf(master_db + gain_db, -52.0, -4.0)
	player.pitch_scale = 1.0
	player.play()


func _acquire_player(allow_steal: bool = true) -> AudioStreamPlayer:
	# Reserve last 4 slots for UI sounds so heavy combat never starves clicks/confirmations!
	var limit := _pool.size() if allow_steal else maxi(1, _pool.size() - 4)
	for i in range(limit):
		var p := _pool[i]
		if not p.playing:
			return p
	if not allow_steal or _pool.is_empty():
		return null
	_pool_cursor = (_pool_cursor + 1) % _pool.size()
	return _pool[_pool_cursor]
