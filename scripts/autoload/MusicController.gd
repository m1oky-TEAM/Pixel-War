extends Node
## Adaptive Music Controller for Pixel-War ("Music" audio bus).
## Features dual-deck equal-power crossfading (1.5-2.5s), sample-exact seamless WAV/OGG looping,
## user://music/ custom .ogg/.wav overrides without code edits, 4 thematic states
## (menu, gameplay_peace, war_victory, empire_reform), priority one-shot stingers,
## and full --headless / dummy audio driver safety.

signal theme_changed(state_name: String, track_key: String)
signal settings_changed(volume_pct: float, enabled: bool)

const BUS_MUSIC := "Music"
const RES_MUSIC_DIR := "res://assets/audio/music/"
const USER_MUSIC_DIR := "user://music/"

const STATE_MENU := "menu"
const STATE_PEACE := "gameplay_peace"
const STATE_WAR := "war_victory"
const STATE_REFORM := "empire_reform"

const DEFAULT_CROSSFADE_SEC: float = 2.0
const WAR_TO_PEACE_GRACE_SEC: float = 3.0
const PRIORITY_COOLDOWN_MS: int = 6000

const TRACK_LOOP_FLAGS: Dictionary = {
	"menu": true,
	"peace": true,
	"war": true,
	"victory_sting": false,
	"reform": false,
}

var _decks: Array[AudioStreamPlayer] = []
var _active_deck: int = 0
var _deck_gains: Array[float] = [0.0, 0.0]
var _deck_targets: Array[float] = [0.0, 0.0]
var _deck_tracks: Array[String] = ["", ""]
var _fade_speed: float = 1.0 / DEFAULT_CROSSFADE_SEC
var _crossfade_sec: float = DEFAULT_CROSSFADE_SEC

var _streams: Dictionary = {}        # track_key -> AudioStream
var _stream_sources: Dictionary = {} # track_key -> resolved file path

var _is_headless: bool = false
var _audio_output_ok: bool = false
var _bus_music_name: StringName = &"Master"

var _enabled: bool = true
var _volume_percent: float = 55.0
var _music_headroom_db: float = -3.0

var _in_gameplay: bool = false
var _base_state: String = STATE_MENU
var _current_state: String = STATE_MENU
var _current_track: String = ""

var _priority_active: bool = false
var _priority_state: String = ""
var _priority_track: String = ""
var _priority_remaining_sec: float = 0.0
var _last_victory_ms: int = -99999
var _last_reform_ms: int = -99999

var _poll_timer: float = 0.0
var _war_grace_timer: float = 0.0
var _tracked_cid: int = -1
var _tracked_cosmetic_tag: String = ""
var _tracked_government: String = ""


func _ready() -> void:
	process_mode = Node.PROCESS_MODE_ALWAYS
	_is_headless = (DisplayServer.get_name() == "headless")
	var drv := AudioServer.get_driver_name().to_lower()
	_audio_output_ok = (not _is_headless) and (drv != "dummy")

	_setup_music_bus()
	_bus_music_name = StringName(BUS_MUSIC) if AudioServer.get_bus_index(BUS_MUSIC) != -1 else &"Master"

	for i in range(2):
		var p := AudioStreamPlayer.new()
		p.name = "MusicDeck_%d" % i
		p.bus = _bus_music_name
		p.volume_db = -80.0
		p.finished.connect(_on_deck_finished.bind(i))
		add_child(p)
		_decks.append(p)

	_load_saved_settings()
	reload_music_tracks()
	_apply_bus_volume()
	_connect_game_signals()
	set_context_menu()


func _exit_tree() -> void:
	stop_all_immediately()


func _notification(what: int) -> void:
	if what == NOTIFICATION_WM_CLOSE_REQUEST or what == NOTIFICATION_PREDELETE:
		stop_all_immediately()


func _setup_music_bus() -> void:
	if not _audio_output_ok:
		return
	if AudioServer.get_bus_index(BUS_MUSIC) == -1:
		var idx := AudioServer.bus_count
		AudioServer.add_bus(idx)
		AudioServer.set_bus_name(idx, BUS_MUSIC)
		AudioServer.set_bus_send(idx, "Master")


func _load_saved_settings() -> void:
	var cfg := ConfigFile.new()
	if cfg.load(GameBridge.PROFILE_CFG_PATH) == OK:
		_volume_percent = clampf(float(cfg.get_value("music", "volume_pct", 55.0)), 0.0, 100.0)
		_enabled = bool(cfg.get_value("music", "enabled", true))


func _connect_game_signals() -> void:
	if GameBridge == null:
		return
	if not GameBridge.state_updated.is_connected(_on_game_state_updated):
		GameBridge.state_updated.connect(_on_game_state_updated)
	if not GameBridge.event_received.is_connected(_on_game_event_received):
		GameBridge.event_received.connect(_on_game_event_received)
	if not GameBridge.peace_conference_ready.is_connected(_on_peace_conference_ready):
		GameBridge.peace_conference_ready.connect(_on_peace_conference_ready)
	if not GameBridge.country_context_changed.is_connected(_on_country_context_changed):
		GameBridge.country_context_changed.connect(_on_country_context_changed)


# =========================================================================
# TRACK LOADING & USER OVERRIDES (user://music/<name>.ogg|.wav -> res://)
# =========================================================================
func reload_music_tracks() -> void:
	_streams.clear()
	_stream_sources.clear()
	for key: String in TRACK_LOOP_FLAGS.keys():
		var should_loop: bool = bool(TRACK_LOOP_FLAGS[key])
		var resolved := _resolve_track_stream(key, should_loop)
		if resolved.has("stream") and resolved["stream"] != null:
			_streams[key] = resolved["stream"]
			_stream_sources[key] = str(resolved.get("source", ""))


func _resolve_track_stream(track_key: String, should_loop: bool) -> Dictionary:
	var candidates: Array[String] = [
		USER_MUSIC_DIR + track_key + ".ogg",
		USER_MUSIC_DIR + track_key + ".wav",
		RES_MUSIC_DIR + track_key + ".ogg",
		RES_MUSIC_DIR + track_key + ".wav",
	]
	for path in candidates:
		var st: AudioStream = null
		if path.ends_with(".ogg"):
			st = _load_ogg_stream(path, should_loop)
		else:
			st = _load_wav_stream(path, should_loop)
		if st != null:
			return {"stream": st, "source": path}
	return {"stream": null, "source": ""}


func _load_ogg_stream(path: String, should_loop: bool) -> AudioStream:
	if FileAccess.file_exists(path):
		var bytes := FileAccess.get_file_as_bytes(path)
		if not bytes.is_empty():
			var ogg := AudioStreamOggVorbis.load_from_buffer(bytes)
			if ogg != null:
				ogg.loop = should_loop
				return ogg
		var ogg_f := AudioStreamOggVorbis.load_from_file(path)
		if ogg_f != null:
			ogg_f.loop = should_loop
			return ogg_f
	if path.begins_with("res://") and ResourceLoader.exists(path):
		var res := load(path)
		if res is AudioStreamOggVorbis:
			var dup := (res as AudioStreamOggVorbis).duplicate() as AudioStreamOggVorbis
			if dup != null:
				dup.loop = should_loop
				return dup
	return null


func _load_wav_stream(path: String, should_loop: bool) -> AudioStreamWAV:
	if FileAccess.file_exists(path):
		var f := FileAccess.open(path, FileAccess.READ)
		if f != null:
			var raw: PackedByteArray = f.get_buffer(f.get_length())
			f.close()
			if raw.size() >= 44:
				var mix_rate: int = 22050
				var channels: int = 2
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
				if not pcm_data.is_empty():
					var wav := AudioStreamWAV.new()
					wav.format = AudioStreamWAV.FORMAT_16_BITS if bits == 16 else AudioStreamWAV.FORMAT_8_BITS
					wav.mix_rate = mix_rate
					wav.stereo = (channels >= 2)
					wav.data = pcm_data
					var bytes_per_frame := (2 if bits == 16 else 1) * (2 if wav.stereo else 1)
					var total_frames := int(pcm_data.size() / maxi(1, bytes_per_frame))
					if should_loop and total_frames > 0:
						wav.loop_mode = AudioStreamWAV.LOOP_FORWARD
						wav.loop_begin = 0
						wav.loop_end = total_frames
					else:
						wav.loop_mode = AudioStreamWAV.LOOP_DISABLED
					return wav
	if path.begins_with("res://") and ResourceLoader.exists(path):
		var res := load(path)
		if res is AudioStreamWAV:
			var dup := (res as AudioStreamWAV).duplicate() as AudioStreamWAV
			if dup != null:
				if should_loop:
					var bpf := (2 if dup.format == AudioStreamWAV.FORMAT_16_BITS else 1) * (2 if dup.stereo else 1)
					var tf := int(dup.data.size() / maxi(1, bpf))
					dup.loop_mode = AudioStreamWAV.LOOP_FORWARD
					dup.loop_begin = 0
					dup.loop_end = tf
				else:
					dup.loop_mode = AudioStreamWAV.LOOP_DISABLED
				return dup
	return null


func get_loaded_tracks_info() -> Dictionary:
	var out: Dictionary = {}
	for k: String in TRACK_LOOP_FLAGS.keys():
		var st: AudioStream = _streams.get(k, null)
		out[k] = {
			"loaded": st != null,
			"source": str(_stream_sources.get(k, "")),
			"length_sec": st.get_length() if st != null else 0.0,
			"loop": bool(TRACK_LOOP_FLAGS[k]),
		}
	return out


# =========================================================================
# PUBLIC VOLUME / MUTE / SETTINGS API
# =========================================================================
func set_volume_percent(pct: float, persist: bool = false) -> void:
	var clamped := clampf(pct, 0.0, 100.0)
	if absf(clamped - _volume_percent) < 0.05 and not persist:
		return
	_volume_percent = clamped
	_apply_bus_volume()
	if _enabled and _volume_percent > 0.5 and _current_track != "":
		_ensure_active_deck_playing()
	if persist and GameBridge != null and GameBridge.has_method("save_profile"):
		GameBridge.save_profile()
	settings_changed.emit(_volume_percent, _enabled)


func get_volume_percent() -> float:
	return _volume_percent


func set_music_enabled(enabled: bool, persist: bool = false) -> void:
	if _enabled == enabled and not persist:
		return
	_enabled = enabled
	_apply_bus_volume()
	if not _enabled:
		for i in range(_decks.size()):
			if _decks[i].playing:
				_decks[i].stop()
	else:
		if _current_track != "":
			_start_crossfade_to(_current_track, 1.5, true)
	if persist and GameBridge != null and GameBridge.has_method("save_profile"):
		GameBridge.save_profile()
	settings_changed.emit(_volume_percent, _enabled)


func is_music_enabled() -> bool:
	return _enabled


func toggle_music_enabled(persist: bool = true) -> bool:
	set_music_enabled(not _enabled, persist)
	return _enabled


func compute_volume_db(pct: float) -> float:
	var clamped := clampf(pct, 0.0, 100.0)
	if clamped <= 0.5:
		return -80.0
	var lin := clampf(clamped / 100.0, 0.001, 1.0)
	return clampf(linear_to_db(lin) + _music_headroom_db, -80.0, 0.0)


func _apply_bus_volume() -> void:
	if not _audio_output_ok:
		return
	var idx := AudioServer.get_bus_index(BUS_MUSIC)
	if idx == -1:
		return
	var muted := (not _enabled) or (_volume_percent <= 0.5)
	AudioServer.set_bus_mute(idx, muted)
	AudioServer.set_bus_volume_db(idx, -80.0 if muted else compute_volume_db(_volume_percent))


# =========================================================================
# PUBLIC THEME STATE MACHINE
# =========================================================================
func set_context_menu() -> void:
	_in_gameplay = false
	_priority_active = false
	_priority_state = ""
	_priority_track = ""
	_priority_remaining_sec = 0.0
	_war_grace_timer = 0.0
	_tracked_cid = -1
	_tracked_cosmetic_tag = ""
	_tracked_government = ""
	_base_state = STATE_MENU
	_apply_effective_state(STATE_MENU, "menu", 2.0)


func set_context_gameplay() -> void:
	_in_gameplay = true
	_priority_active = false
	_priority_state = ""
	_priority_track = ""
	_priority_remaining_sec = 0.0
	_war_grace_timer = 0.0
	_snapshot_player_country()

	var at_war := _is_player_at_war()
	_base_state = STATE_WAR if at_war else STATE_PEACE
	_apply_effective_state(_base_state, "war" if at_war else "peace", 2.0)


func set_theme_state(state_name: String, crossfade_sec: float = DEFAULT_CROSSFADE_SEC, force: bool = false) -> void:
	match state_name:
		STATE_MENU:
			_in_gameplay = false
			_priority_active = false
			_base_state = STATE_MENU
			_apply_effective_state(STATE_MENU, "menu", crossfade_sec, force)
		STATE_PEACE:
			_in_gameplay = true
			_priority_active = false
			_base_state = STATE_PEACE
			_apply_effective_state(STATE_PEACE, "peace", crossfade_sec, force)
		STATE_WAR:
			_in_gameplay = true
			_priority_active = false
			_base_state = STATE_WAR
			_apply_effective_state(STATE_WAR, "war", crossfade_sec, force)
		STATE_REFORM:
			_trigger_priority_theme(STATE_REFORM, "reform", clampf(crossfade_sec, 1.0, 2.5))


func notify_war_started() -> void:
	if not _in_gameplay:
		return
	_war_grace_timer = 0.0
	_base_state = STATE_WAR
	if not _priority_active:
		_apply_effective_state(STATE_WAR, "war", 1.8)


func notify_victory() -> void:
	if not _in_gameplay:
		return
	var now_ms := Time.get_ticks_msec()
	if now_ms - _last_victory_ms < PRIORITY_COOLDOWN_MS:
		return
	_last_victory_ms = now_ms
	_trigger_priority_theme(STATE_WAR, "victory_sting", 0.85)


func notify_empire_reform() -> void:
	if not _in_gameplay:
		return
	var now_ms := Time.get_ticks_msec()
	if now_ms - _last_reform_ms < PRIORITY_COOLDOWN_MS:
		return
	_last_reform_ms = now_ms
	_trigger_priority_theme(STATE_REFORM, "reform", 1.5)


func _trigger_priority_theme(state_name: String, track_key: String, fade_in_sec: float) -> void:
	if not _streams.has(track_key):
		return
	var st: AudioStream = _streams[track_key]
	var dur: float = st.get_length() if st != null else 8.0
	_priority_active = true
	_priority_state = state_name
	_priority_track = track_key
	# Begin crossfading back cleanly slightly before the very end of the one-shot tail
	_priority_remaining_sec = maxf(1.5, dur - 1.5)
	_apply_effective_state(state_name, track_key, fade_in_sec, true)


func get_current_state() -> String:
	return _current_state


func get_base_state() -> String:
	return _base_state


func get_current_track() -> String:
	return _current_track


func is_priority_active() -> bool:
	return _priority_active


func get_crossfade_debug_state() -> Dictionary:
	var playing_cnt := 0
	for p in _decks:
		if p.playing:
			playing_cnt += 1
	return {
		"state": _current_state,
		"base_state": _base_state,
		"track": _current_track,
		"priority_active": _priority_active,
		"enabled": _enabled,
		"volume_pct": _volume_percent,
		"active_deck": _active_deck,
		"deck_gains": _deck_gains.duplicate(),
		"deck_targets": _deck_targets.duplicate(),
		"playing_decks": playing_cnt,
		"audio_output_ok": _audio_output_ok,
	}


func stop_all_immediately() -> void:
	for i in range(_decks.size()):
		if is_instance_valid(_decks[i]):
			_decks[i].stop()
			_decks[i].volume_db = -80.0
		_deck_gains[i] = 0.0
		_deck_targets[i] = 0.0
		_deck_tracks[i] = ""


# =========================================================================
# DUAL-DECK EQUAL-POWER CROSSFADE ENGINE
# =========================================================================
func _apply_effective_state(state_name: String, track_key: String, fade_sec: float, force: bool = false) -> void:
	var changed := (state_name != _current_state) or (track_key != _current_track)
	_current_state = state_name
	_current_track = track_key
	if changed or force:
		_start_crossfade_to(track_key, clampf(fade_sec, 0.5, 3.0), force)
		theme_changed.emit(_current_state, _current_track)


func _start_crossfade_to(track_key: String, fade_sec: float, force_restart: bool = false) -> void:
	if _decks.size() < 2:
		return
	var st: AudioStream = _streams.get(track_key, null)
	if st == null:
		return

	# Already playing the exact requested track on active deck? Smoothly ramp back to 1.0
	if not force_restart and _deck_tracks[_active_deck] == track_key:
		var other := 1 - _active_deck
		_crossfade_sec = maxf(0.4, fade_sec)
		_fade_speed = 1.0 / _crossfade_sec
		_deck_targets[_active_deck] = 1.0
		_deck_targets[other] = 0.0
		_ensure_active_deck_playing()
		return

	var next_deck := 1 - _active_deck
	var prev_deck := _active_deck

	# Stop any stale stream on next_deck cleanly before assigning new stream (zero overlap)
	if _decks[next_deck].playing:
		_decks[next_deck].stop()

	_decks[next_deck].bus = _bus_music_name
	_decks[next_deck].stream = st
	_deck_tracks[next_deck] = track_key
	_deck_gains[next_deck] = 0.0
	_decks[next_deck].volume_db = -80.0

	_active_deck = next_deck
	_crossfade_sec = maxf(0.4, fade_sec)
	_fade_speed = 1.0 / _crossfade_sec
	_deck_targets[next_deck] = 1.0
	_deck_targets[prev_deck] = 0.0

	if _audio_output_ok and _enabled and _volume_percent > 0.5:
		_decks[next_deck].play(0.0)


func _ensure_active_deck_playing() -> void:
	if not _audio_output_ok or not _enabled or _volume_percent <= 0.5:
		return
	if _decks.is_empty():
		return
	var p := _decks[_active_deck]
	if p.stream != null and not p.playing:
		p.play(0.0)


func _on_deck_finished(deck_idx: int) -> void:
	if _priority_active and deck_idx == _active_deck:
		_finish_priority_and_return()


func _finish_priority_and_return() -> void:
	if not _priority_active:
		return
	_priority_active = false
	_priority_state = ""
	_priority_track = ""
	_priority_remaining_sec = 0.0
	if not _in_gameplay:
		_base_state = STATE_MENU
		_apply_effective_state(STATE_MENU, "menu", 2.0)
	else:
		var at_war := _is_player_at_war()
		_base_state = STATE_WAR if at_war else STATE_PEACE
		_apply_effective_state(_base_state, "war" if at_war else "peace", 2.0)


func _process(delta: float) -> void:
	var dt := minf(delta, 0.1)
	if dt <= 0.0:
		return

	# 1. Advance dual-deck equal-power crossfade cleanly (zero clicks, stops outgoing deck at 0)
	for i in range(_decks.size()):
		var cur := _deck_gains[i]
		var tgt := _deck_targets[i]
		if absf(cur - tgt) > 0.0005:
			var step := _fade_speed * dt
			if cur < tgt:
				cur = minf(tgt, cur + step)
			else:
				cur = maxf(tgt, cur - step)
			_deck_gains[i] = cur
			if _audio_output_ok:
				var eq_gain := sin(clampf(cur, 0.0, 1.0) * PI * 0.5)
				_decks[i].volume_db = -80.0 if eq_gain <= 0.0005 else linear_to_db(eq_gain)
			if cur <= 0.0005 and tgt <= 0.0:
				_deck_gains[i] = 0.0
				if _decks[i].playing:
					_decks[i].stop()
				_deck_tracks[i] = ""

	# 2. Priority one-shot auto-return timer (works identically in GPU & --headless)
	if _priority_active:
		_priority_remaining_sec -= dt
		if _priority_remaining_sec <= 0.0:
			_finish_priority_and_return()

	# 3. Gentle war -> peace grace countdown when gameplay wars end
	if _in_gameplay and _war_grace_timer > 0.0:
		_war_grace_timer -= dt
		if _war_grace_timer <= 0.0:
			if not _is_player_at_war():
				_base_state = STATE_PEACE
				if not _priority_active:
					_apply_effective_state(STATE_PEACE, "peace", 2.2)


# =========================================================================
# GAMEPLAY STATE & EVENT LISTENERS (READ-ONLY, ZERO SIM MUTATIONS)
# =========================================================================
func _snapshot_player_country() -> void:
	_tracked_cid = -1
	_tracked_cosmetic_tag = ""
	_tracked_government = ""
	if GameBridge == null or GameBridge.sim == null or not GameBridge.sim.call("is_initialized"):
		return
	var pid := GameBridge.player_country_id
	var ci: Dictionary = GameBridge.sim.call("get_country_info", pid)
	if ci.is_empty():
		return
	_tracked_cid = pid
	_tracked_cosmetic_tag = str(ci.get("cosmetic_tag", ""))
	_tracked_government = str(ci.get("government", ""))


func _is_player_at_war() -> bool:
	if GameBridge == null or GameBridge.sim == null or not GameBridge.sim.call("is_initialized"):
		return false
	var ci: Dictionary = GameBridge.sim.call("get_country_info", GameBridge.player_country_id)
	var wars: Array = ci.get("wars", [])
	return not wars.is_empty()


func _on_country_context_changed(_new_cid: int) -> void:
	if not _in_gameplay:
		return
	_snapshot_player_country()
	var at_war := _is_player_at_war()
	_war_grace_timer = 0.0
	_base_state = STATE_WAR if at_war else STATE_PEACE
	if not _priority_active:
		_apply_effective_state(_base_state, "war" if at_war else "peace", 2.0)


func _on_peace_conference_ready(conf: Dictionary) -> void:
	if not _in_gameplay:
		return
	if int(conf.get("winner_id", 0)) == GameBridge.player_country_id:
		notify_victory()


func _on_game_event_received(ev: Dictionary) -> void:
	if not _in_gameplay or GameBridge == null:
		return
	var pid := GameBridge.player_country_id
	var cat := str(ev.get("category", ""))
	var aid := int(ev.get("actor_id", 0))
	var tid := int(ev.get("target_id", 0))
	var msg_l := str(ev.get("message", "")).to_lower()

	if cat == "war" and (aid == pid or tid == pid):
		notify_war_started()
	elif cat == "capitulation_ready" and aid == pid:
		notify_victory()
	elif cat == "peace" and (aid == pid or tid == pid):
		var player_won := (aid == pid) and (
			msg_l.find("аннекс") >= 0 or msg_l.find("капитул") >= 0 or
			msg_l.find("побед") >= 0 or msg_l.find("репарац") >= 0 or
			msg_l.find("вассал") >= 0 or msg_l.find("мирный договор") >= 0
		)
		if player_won:
			notify_victory()
	elif cat == "unification" and aid == pid:
		notify_empire_reform()


func _on_game_state_updated() -> void:
	if not _in_gameplay or GameBridge == null or GameBridge.sim == null:
		return
	if not GameBridge.sim.call("is_initialized"):
		return
	var now_s := Time.get_ticks_msec() * 0.001
	if now_s - _poll_timer < 0.45:
		return
	_poll_timer = now_s

	var pid := GameBridge.player_country_id
	var ci: Dictionary = GameBridge.sim.call("get_country_info", pid)
	if ci.is_empty():
		return

	# 1. Detect war vs peace transitions
	var wars: Array = ci.get("wars", [])
	var at_war := not wars.is_empty()
	if at_war:
		_war_grace_timer = 0.0
		if _base_state != STATE_WAR:
			_base_state = STATE_WAR
			if not _priority_active:
				_apply_effective_state(STATE_WAR, "war", 1.8)
	else:
		if _base_state == STATE_WAR and _war_grace_timer <= 0.0:
			_war_grace_timer = WAR_TO_PEACE_GRACE_SEC

	# 2. Detect empire proclamation / country reformation on the SAME country
	var ctag := str(ci.get("cosmetic_tag", ""))
	var gov := str(ci.get("government", ""))
	if _tracked_cid == pid and pid > 0:
		var formed_empire := (ctag != _tracked_cosmetic_tag) and ctag.begins_with("formable_")
		var reformed_gov := (gov != _tracked_government) and (_tracked_government != "") and (gov != "")
		if formed_empire or reformed_gov:
			notify_empire_reform()
	_tracked_cid = pid
	_tracked_cosmetic_tag = ctag
	_tracked_government = gov
