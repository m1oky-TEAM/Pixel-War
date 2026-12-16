#!/usr/bin/env python3
"""
Generate soft, warm, studio-filtered 16-bit PCM 44100 Hz tactical sound effects for Pixel-War.
Uses multi-pass biquad/cascade lowpass filtering and raised-cosine soft envelopes:
ZERO harsh high-frequency clicks, ZERO screeching synth beeps.
"""

import math
import os
import random
import struct
import wave

SAMPLE_RATE = 44100
OUT_DIR = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "assets", "audio")


def write_wav(filename: str, samples: list[float], target_peak: float = 0.62) -> str:
    os.makedirs(OUT_DIR, exist_ok=True)
    path = os.path.join(OUT_DIR, filename)
    peak = max((abs(s) for s in samples), default=1.0)
    scale = (target_peak / peak) if peak > 1e-6 else 1.0
    # Smooth 8ms cosine fade-in/out to eliminate clicks completely
    fade = min(int(SAMPLE_RATE * 0.008), len(samples) // 4)
    pcm = bytearray(len(samples) * 2)
    for i, s in enumerate(samples):
        v = s * scale
        if i < fade:
            v *= 0.5 - 0.5 * math.cos(math.pi * i / max(1, fade))
        elif i >= len(samples) - fade:
            rem = len(samples) - 1 - i
            v *= 0.5 - 0.5 * math.cos(math.pi * rem / max(1, fade))
        iv = max(-32767, min(32767, int(v * 32767.0)))
        struct.pack_into("<h", pcm, i * 2, iv)
    with wave.open(path, "wb") as wf:
        wf.setnchannels(1)
        wf.setsampwidth(2)
        wf.setframerate(SAMPLE_RATE)
        wf.writeframes(bytes(pcm))
    return path


def lowpass_cascade(samples: list[float], cutoff_hz: float, passes: int = 3) -> list[float]:
    rc = 1.0 / (2.0 * math.pi * max(25.0, cutoff_hz))
    dt = 1.0 / SAMPLE_RATE
    alpha = dt / (rc + dt)
    cur = list(samples)
    for _ in range(passes):
        out = [0.0] * len(cur)
        y = 0.0
        for i, x in enumerate(cur):
            y += alpha * (x - y)
            out[i] = y
        cur = out
    return cur


def soft_env(t: float, attack: float, decay_rate: float) -> float:
    atk = 1.0 if attack <= 0.0 or t >= attack else (0.5 - 0.5 * math.cos(math.pi * t / attack))
    return atk * math.exp(-max(0.0, t - attack * 0.4) * decay_rate)


def gen_war_declared() -> list[float]:
    """Deep warm cinematic low brass fifth horn (solemn, zero harsh siren)."""
    dur = 1.45
    n = int(SAMPLE_RATE * dur)
    out = [0.0] * n
    ph1 = 0.0
    ph2 = 0.0
    for i in range(n):
        t = i / SAMPLE_RATE
        f1 = 87.31 - 5.0 * (t / dur)  # Warm F2 low brass
        f2 = 130.81 - 7.5 * (t / dur)  # Fifth C3
        ph1 += 2.0 * math.pi * f1 / SAMPLE_RATE
        ph2 += 2.0 * math.pi * f2 / SAMPLE_RATE
        brass1 = 0.65 * math.sin(ph1) + 0.24 * math.sin(ph1 * 2.0) + 0.08 * math.sin(ph1 * 3.0)
        brass2 = 0.45 * math.sin(ph2) + 0.14 * math.sin(ph2 * 2.0)
        env = soft_env(t, 0.14, 1.8)
        out[i] = math.tanh((brass1 + brass2) * 0.85) * env
    return lowpass_cascade(out, 780.0, 3)


def gen_sector_capture() -> list[float]:
    """Subtle warm parchment/map-table stamp thud (zero high-pitched radio beep)."""
    dur = 0.18
    n = int(SAMPLE_RATE * dur)
    rng = random.Random(101)
    out = [0.0] * n
    ph = 0.0
    for i in range(n):
        t = i / SAMPLE_RATE
        freq = 165.0 * math.exp(-t * 14.0) + 92.0
        ph += 2.0 * math.pi * freq / SAMPLE_RATE
        body = math.sin(ph) * soft_env(t, 0.012, 22.0) * 0.72
        brush = rng.uniform(-1.0, 1.0) * soft_env(t, 0.010, 42.0) * 0.26
        out[i] = body + brush
    return lowpass_cascade(out, 880.0, 3)


def gen_battle_gunfire() -> list[float]:
    """Deep muffled distant artillery thumps & soft filtered combat rumble."""
    dur = 0.92
    n = int(SAMPLE_RATE * dur)
    rng = random.Random(2026)
    raw = [0.0] * n
    # Two warm low artillery thuds
    for boom_t, amp in [(0.05, 0.82), (0.48, 0.58)]:
        b0 = int(boom_t * SAMPLE_RATE)
        ph = 0.0
        for j in range(int(0.38 * SAMPLE_RATE)):
            idx = b0 + j
            if idx >= n:
                break
            lt = j / SAMPLE_RATE
            f = 78.0 * math.exp(-lt * 7.0) + 34.0
            ph += 2.0 * math.pi * f / SAMPLE_RATE
            thump = math.sin(ph) * soft_env(lt, 0.014, 7.2)
            rumble = rng.uniform(-1.0, 1.0) * soft_env(lt, 0.018, 9.5) * 0.55
            raw[idx] += (thump * 0.78 + rumble * 0.42) * amp
    # Very muffled low-passed distant bursts
    for shot_t in [0.16, 0.24, 0.32, 0.62, 0.70]:
        s0 = int(shot_t * SAMPLE_RATE)
        for j in range(int(0.055 * SAMPLE_RATE)):
            idx = s0 + j
            if idx >= n:
                break
            lt = j / SAMPLE_RATE
            raw[idx] += rng.uniform(-1.0, 1.0) * soft_env(lt, 0.006, 48.0) * 0.26
    return lowpass_cascade(raw, 620.0, 3)


def gen_unit_move() -> list[float]:
    """Soft brief armored engine/column departure pulse."""
    dur = 0.24
    n = int(SAMPLE_RATE * dur)
    rng = random.Random(303)
    out = [0.0] * n
    ph = 0.0
    for i in range(n):
        t = i / SAMPLE_RATE
        f = 74.0 + 18.0 * math.sin(math.pi * t / dur)
        ph += 2.0 * math.pi * f / SAMPLE_RATE
        hum = (0.65 * math.sin(ph) + 0.25 * math.sin(ph * 2.0)) * soft_env(t, 0.035, 11.0)
        grit = rng.uniform(-1.0, 1.0) * soft_env(t, 0.025, 18.0) * 0.28
        out[i] = hum + grit
    return lowpass_cascade(out, 480.0, 3)


def gen_build_complete() -> list[float]:
    """Warm wooden-marimba two-note construction completion chime."""
    dur = 0.46
    n = int(SAMPLE_RATE * dur)
    out = [0.0] * n
    for start_t, freq, amp in [(0.0, 293.66, 0.52), (0.11, 440.0, 0.58)]:
        i0 = int(start_t * SAMPLE_RATE)
        for i in range(i0, n):
            lt = (i - i0) / SAMPLE_RATE
            env = soft_env(lt, 0.015, 8.5)
            out[i] += (math.sin(2.0 * math.pi * freq * lt) + 0.12 * math.sin(2.0 * math.pi * freq * 2.0 * lt)) * env * amp
    return lowpass_cascade(out, 1450.0, 2)


def gen_tech_unlocked() -> list[float]:
    """Gentle warm acoustic chord arpeggio for research completion."""
    dur = 0.72
    n = int(SAMPLE_RATE * dur)
    notes = [(0.00, 293.66), (0.10, 369.99), (0.20, 440.00), (0.31, 587.33)]
    out = [0.0] * n
    for start_t, freq in notes:
        i0 = int(start_t * SAMPLE_RATE)
        for i in range(i0, n):
            lt = (i - i0) / SAMPLE_RATE
            env = soft_env(lt, 0.020, 5.5)
            out[i] += (math.sin(2.0 * math.pi * freq * lt) + 0.14 * math.sin(2.0 * math.pi * freq * 2.0 * lt)) * env * 0.34
    return lowpass_cascade(out, 1650.0, 2)


def gen_nuke_alarm() -> list[float]:
    """Deep muffled low-frequency civil-defense swell (serious, non-piercing)."""
    dur = 1.45
    n = int(SAMPLE_RATE * dur)
    out = [0.0] * n
    ph = 0.0
    for i in range(n):
        t = i / SAMPLE_RATE
        cyc = 0.5 - 0.5 * math.cos(2.0 * math.pi * (t / 0.72))
        freq = 195.0 + 135.0 * cyc
        ph += 2.0 * math.pi * freq / SAMPLE_RATE
        sig = 0.75 * math.sin(ph) + 0.22 * math.sin(ph * 2.0)
        env = min(1.0, t / 0.12) * min(1.0, (dur - t) / 0.22)
        out[i] = sig * env * 0.65
    return lowpass_cascade(out, 880.0, 3)


def gen_nuke_explosion() -> list[float]:
    """Deep sub-bass shockwave + warm filtered rolling thunder."""
    dur = 2.10
    n = int(SAMPLE_RATE * dur)
    rng = random.Random(9999)
    raw = [0.0] * n
    ph = 0.0
    for i in range(n):
        t = i / SAMPLE_RATE
        f_sub = 68.0 * math.exp(-t * 3.5) + 24.0
        ph += 2.0 * math.pi * f_sub / SAMPLE_RATE
        sub = math.sin(ph) * soft_env(t, 0.020, 1.35) * 0.88
        roar = rng.uniform(-1.0, 1.0) * soft_env(t, 0.045, 1.25) * 0.68
        raw[i] = math.tanh((sub + roar) * 1.1)
    return lowpass_cascade(raw, 420.0, 3)


def gen_ui_click() -> list[float]:
    """Ultra-soft muted wooden tactical map tap."""
    dur = 0.055
    n = int(SAMPLE_RATE * dur)
    out = [0.0] * n
    ph = 0.0
    for i in range(n):
        t = i / SAMPLE_RATE
        f = 240.0 * math.exp(-t * 36.0) + 110.0
        ph += 2.0 * math.pi * f / SAMPLE_RATE
        out[i] = math.sin(ph) * soft_env(t, 0.005, 65.0)
    return lowpass_cascade(out, 850.0, 2)


def gen_ui_confirm() -> list[float]:
    """Warm velvet double-tap confirmation."""
    dur = 0.14
    n = int(SAMPLE_RATE * dur)
    out = [0.0] * n
    for start_t, freq, amp in [(0.0, 280.0, 0.55), (0.055, 375.0, 0.65)]:
        i0 = int(start_t * SAMPLE_RATE)
        for i in range(i0, n):
            lt = (i - i0) / SAMPLE_RATE
            out[i] += math.sin(2.0 * math.pi * freq * lt) * soft_env(lt, 0.008, 30.0) * amp
    return lowpass_cascade(out, 1250.0, 2)


def gen_diplo_alliance() -> list[float]:
    """Warm muted brass/pad diplomatic agreement chord."""
    dur = 0.78
    n = int(SAMPLE_RATE * dur)
    freqs = [220.0, 277.18, 329.63, 440.0]
    out = [0.0] * n
    for idx, f in enumerate(freqs):
        delay = idx * 0.055
        i0 = int(delay * SAMPLE_RATE)
        for i in range(i0, n):
            lt = (i - i0) / SAMPLE_RATE
            env = soft_env(lt, 0.065, 3.0)
            out[i] += (math.sin(2.0 * math.pi * f * lt) + 0.15 * math.sin(2.0 * math.pi * f * 2.0 * lt)) * env * 0.25
    return lowpass_cascade(out, 1250.0, 2)


def gen_diplo_reject() -> list[float]:
    """Gentle low muted double-note diplomatic refusal."""
    dur = 0.36
    n = int(SAMPLE_RATE * dur)
    out = [0.0] * n
    for start_t, freq, amp in [(0.0, 220.0, 0.55), (0.14, 185.0, 0.62)]:
        i0 = int(start_t * SAMPLE_RATE)
        for i in range(i0, n):
            lt = (i - i0) / SAMPLE_RATE
            out[i] += math.sin(2.0 * math.pi * freq * lt) * soft_env(lt, 0.018, 11.0) * amp
    return lowpass_cascade(out, 900.0, 2)


def gen_tank_shot() -> list[float]:
    """Punchy tactical armored cannon report with low breech thump."""
    dur = 0.42
    n = int(SAMPLE_RATE * dur)
    rng = random.Random(4101)
    raw = [0.0] * n
    ph = 0.0
    for i in range(n):
        t = i / SAMPLE_RATE
        f = 138.0 * math.exp(-t * 16.0) + 46.0
        ph += 2.0 * math.pi * f / SAMPLE_RATE
        punch = math.sin(ph) * soft_env(t, 0.005, 11.5) * 0.88
        crack = rng.uniform(-1.0, 1.0) * soft_env(t, 0.004, 18.0) * 0.65
        raw[i] = math.tanh((punch + crack) * 1.15)
    return lowpass_cascade(raw, 1150.0, 3)


def gen_shell_explosion() -> list[float]:
    """Tight artillery/tank shell impact blast with warm debris decay."""
    dur = 0.88
    n = int(SAMPLE_RATE * dur)
    rng = random.Random(4202)
    raw = [0.0] * n
    ph = 0.0
    for i in range(n):
        t = i / SAMPLE_RATE
        f = 92.0 * math.exp(-t * 7.5) + 32.0
        ph += 2.0 * math.pi * f / SAMPLE_RATE
        thump = math.sin(ph) * soft_env(t, 0.008, 4.8) * 0.85
        debris = rng.uniform(-1.0, 1.0) * soft_env(t, 0.015, 5.2) * 0.68
        raw[i] = math.tanh((thump + debris) * 1.1)
    return lowpass_cascade(raw, 760.0, 3)


def gen_missile_launch() -> list[float]:
    """Heavy solid-fuel ballistic booster ignition roar & rising whoosh."""
    dur = 1.35
    n = int(SAMPLE_RATE * dur)
    rng = random.Random(4303)
    raw = [0.0] * n
    ph = 0.0
    for i in range(n):
        t = i / SAMPLE_RATE
        f = 58.0 + 48.0 * min(1.0, t / 0.55)
        ph += 2.0 * math.pi * f / SAMPLE_RATE
        env = min(1.0, t / 0.14) * math.exp(-max(0.0, t - 0.35) * 2.4)
        rumble = (0.55 * math.sin(ph) + 0.25 * math.sin(ph * 2.0)) * env
        whoosh = rng.uniform(-1.0, 1.0) * env * 0.78
        raw[i] = math.tanh((rumble + whoosh) * 1.05)
    return lowpass_cascade(raw, 940.0, 3)


def gen_thermobaric_boom() -> list[float]:
    """Volumetric double-stage thermobaric fuel-air detonation (TOS-1A Solntsepek)."""
    dur = 1.65
    n = int(SAMPLE_RATE * dur)
    rng = random.Random(4404)
    raw = [0.0] * n
    ph = 0.0
    for i in range(n):
        t = i / SAMPLE_RATE
        f = 74.0 * math.exp(-t * 4.0) + 26.0
        ph += 2.0 * math.pi * f / SAMPLE_RATE
        stage1 = (math.sin(ph) * 0.7 + rng.uniform(-1.0, 1.0) * 0.45) * soft_env(t, 0.010, 9.5) * 0.65
        t2 = max(0.0, t - 0.14)
        stage2 = (math.sin(ph * 0.85) * 0.92 + rng.uniform(-1.0, 1.0) * 0.72) * (soft_env(t2, 0.025, 2.2) if t >= 0.14 else 0.0)
        raw[i] = math.tanh((stage1 + stage2) * 1.15)
    return lowpass_cascade(raw, 520.0, 3)


def gen_hypersonic_strike() -> list[float]:
    """Mach-10 kinetic dive crack + colossal multi-warhead shockwave (Oreshnik)."""
    dur = 1.85
    n = int(SAMPLE_RATE * dur)
    rng = random.Random(4505)
    raw = [0.0] * n
    ph_w = 0.0
    ph_b = 0.0
    for i in range(n):
        t = i / SAMPLE_RATE
        # Brief descending hypersonic shriek before impact at t=0.22s
        if t < 0.26:
            fw = 520.0 * math.exp(-t * 4.5) + 140.0
            ph_w += 2.0 * math.pi * fw / SAMPLE_RATE
            raw[i] += math.sin(ph_w) * min(1.0, t / 0.05) * (1.0 - t / 0.26) * 0.48
        if t >= 0.18:
            tb = t - 0.18
            fb = 82.0 * math.exp(-tb * 3.8) + 24.0
            ph_b += 2.0 * math.pi * fb / SAMPLE_RATE
            boom = math.sin(ph_b) * soft_env(tb, 0.008, 1.85) * 0.95
            roar = rng.uniform(-1.0, 1.0) * soft_env(tb, 0.014, 2.15) * 0.78
            raw[i] += math.tanh((boom + roar) * 1.2)
    return lowpass_cascade(raw, 680.0, 3)


def main() -> None:
    generators = {
        "war_declared.wav": (gen_war_declared, 0.62),
        "sector_capture.wav": (gen_sector_capture, 0.52),
        "battle_gunfire.wav": (gen_battle_gunfire, 0.64),
        "unit_move.wav": (gen_unit_move, 0.50),
        "build_complete.wav": (gen_build_complete, 0.52),
        "tech_unlocked.wav": (gen_tech_unlocked, 0.54),
        "nuke_alarm.wav": (gen_nuke_alarm, 0.62),
        "nuke_explosion.wav": (gen_nuke_explosion, 0.68),
        "ui_click.wav": (gen_ui_click, 0.44),
        "ui_confirm.wav": (gen_ui_confirm, 0.48),
        "diplo_alliance.wav": (gen_diplo_alliance, 0.54),
        "diplo_reject.wav": (gen_diplo_reject, 0.50),
        "tank_shot.wav": (gen_tank_shot, 0.60),
        "shell_explosion.wav": (gen_shell_explosion, 0.62),
        "missile_launch.wav": (gen_missile_launch, 0.64),
        "thermobaric_boom.wav": (gen_thermobaric_boom, 0.68),
        "hypersonic_strike.wav": (gen_hypersonic_strike, 0.70),
    }
    for fname, (fn, peak) in generators.items():
        path = write_wav(fname, fn(), peak)
        sz = os.path.getsize(path)
        print(f"Generated {fname:22s} ({sz:6d} bytes, soft lowpassed 16-bit PCM 44100 Hz)")


if __name__ == "__main__":
    main()
