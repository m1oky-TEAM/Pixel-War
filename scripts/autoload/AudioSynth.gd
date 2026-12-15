extends Node
## Pooled WAV AudioManager for Pixel-War (loads 16-bit PCM 44100 Hz WAV samples directly).

const POOL_SIZE: int = 12
const AUDIO_DIR: String = "res://assets/audio/"

const SOUND_FILES: Dictionary = {
	"war_declared": "war_declared.wav",
	"sector_capture": "sector_capture.wav",
	"battle_gunfire": "battle_gunfire.wav",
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
var _volume_percent: float = 78.0
var _pool_cursor: int = 0


func _ready() -> void:
	for i in range(POOL_SIZE):
		var p := AudioStreamPlayer.new()
		p.name = "SfxPlayer_%d" % i
		add_child(p)
		_pool.append(p)
	_load_all_wavs()


func _load_all_wavs() -> void:
	for key: String in SOUND_FILES.keys():
		var fname: String = str(SOUND_FILES[key])
		var path: String = AUDIO_DIR + fname
		var st: AudioStreamWAV = _load_pcm16_wav(path)
		if st != null:
			_streams[key] = st


func _load_pcm16_wav(path: String) -> AudioStreamWAV:
	if not FileAccess.file_exists(path):
		return null
	var f := FileAccess.open(path, FileAccess.READ)
	if f == null:
		return null
	var raw: PackedByteArray = f.get_buffer(f.get_length())
	if raw.size() < 44:
		return null
	# Parse RIFF/WAVE chunks cleanly so extra metadata chunks never break playback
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


func is_muted() -> bool:
	return _muted


func set_volume_percent(pct: float) -> void:
	_volume_percent = clampf(pct, 0.0, 100.0)


func get_volume_percent() -> float:
	return _volume_percent


func get_loaded_sound_count() -> int:
	return _streams.size()


func play_click() -> void:
	_play_sound("ui_click", -8.0, 40)


func play_confirm() -> void:
	_play_sound("ui_confirm", -6.0, 60)


func play_war_horn() -> void:
	_play_sound("war_declared", -2.0, 800)


func play_sector_capture() -> void:
	# Mandatory 0.4s cooldown so rapid frontlines never overlap audio
	_play_sound("sector_capture", -7.0, 400)


func play_battle_gunfire(intensity: float = 0.65) -> void:
	var clamped_i: float = clampf(intensity, 0.12, 1.0)
	var atten_db: float = linear_to_db(clamped_i) - 5.0
	_play_sound("battle_gunfire", atten_db, 950)


func play_build() -> void:
	play_build_complete()


func play_build_complete() -> void:
	_play_sound("build_complete", -5.0, 200)


func play_tech_unlocked() -> void:
	_play_sound("tech_unlocked", -4.0, 300)


func play_nuke_alarm() -> void:
	_play_sound("nuke_alarm", -1.5, 800)


func play_nuke_explosion() -> void:
	_play_sound("nuke_explosion", 0.0, 800)


func play_alliance() -> void:
	_play_sound("diplo_alliance", -3.5, 300)


func play_diplo_reject() -> void:
	_play_sound("diplo_reject", -4.0, 250)


func _play_sound(key: String, gain_db: float, cooldown_ms: int) -> void:
	if _muted or _volume_percent <= 0.5 or DisplayServer.get_name() == "headless":
		return
	if not _streams.has(key):
		return
	var now_ms: int = Time.get_ticks_msec()
	var prev_ms: int = int(_last_played_ms.get(key, -99999))
	if now_ms - prev_ms < cooldown_ms:
		return
	_last_played_ms[key] = now_ms

	var player: AudioStreamPlayer = _acquire_player()
	if player == null:
		return
	var master_db: float = linear_to_db(clampf(_volume_percent / 100.0, 0.001, 1.0))
	player.stream = _streams[key] as AudioStream
	player.volume_db = clampf(master_db + gain_db, -48.0, 4.0)
	player.pitch_scale = randf_range(0.97, 1.03) if key == "sector_capture" or key == "battle_gunfire" else 1.0
	player.play()


func _acquire_player() -> AudioStreamPlayer:
	for p in _pool:
		if not p.playing:
			return p
	if _pool.is_empty():
		return null
	_pool_cursor = (_pool_cursor + 1) % _pool.size()
	return _pool[_pool_cursor]
