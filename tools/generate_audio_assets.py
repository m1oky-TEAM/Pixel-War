#!/usr/bin/env python3
"""Generate clean procedural 16-bit PCM 44100 Hz WAV sound effects for Pixel-War."""

import math
import os
import random
import struct
import wave

SAMPLE_RATE = 44100
OUT_DIR = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "assets", "audio")


def write_wav(filename: str, samples: list[float]) -> str:
    os.makedirs(OUT_DIR, exist_ok=True)
    path = os.path.join(OUT_DIR, filename)
    # Normalize softly if peak exceeds 0.92
    peak = max((abs(s) for s in samples), default=1.0)
    scale = 0.90 / peak if peak > 0.92 else 1.0
    # Tiny 3ms fade-in/out to prevent clicks
    fade = min(int(SAMPLE_RATE * 0.003), len(samples) // 4)
    pcm = bytearray(len(samples) * 2)
    for i, s in enumerate(samples):
        v = s * scale
        if i < fade:
            v *= i / max(1, fade)
        elif i >= len(samples) - fade:
            v *= (len(samples) - 1 - i) / max(1, fade)
        iv = max(-32767, min(32767, int(v * 32767.0)))
        struct.pack_into("<h", pcm, i * 2, iv)
    with wave.open(path, "wb") as wf:
        wf.setnchannels(1)
        wf.setsampwidth(2)
        wf.setframerate(SAMPLE_RATE)
        wf.writeframes(bytes(pcm))
    return path


def lowpass(samples: list[float], cutoff_hz: float) -> list[float]:
    rc = 1.0 / (2.0 * math.pi * max(20.0, cutoff_hz))
    dt = 1.0 / SAMPLE_RATE
    alpha = dt / (rc + dt)
    out = [0.0] * len(samples)
    y = 0.0
    for i, x in enumerate(samples):
        y += alpha * (x - y)
        out[i] = y
    return out


def gen_war_declared() -> list[float]:
    """Dramatic low military horn + urgent dual-tone warning siren."""
    dur = 1.35
    n = int(SAMPLE_RATE * dur)
    out = [0.0] * n
    phase_h = 0.0
    phase_s = 0.0
    for i in range(n):
        t = i / SAMPLE_RATE
        # Deep brassy horn dropping slightly in pitch
        f_horn = 128.0 - 16.0 * (t / dur)
        phase_h += 2.0 * math.pi * f_horn / SAMPLE_RATE
        horn = (
            0.55 * math.sin(phase_h)
            + 0.30 * math.sin(phase_h * 2.0)
            + 0.16 * math.sin(phase_h * 3.0)
            + 0.08 * math.sin(phase_h * 4.0)
        )
        horn = math.tanh(horn * 1.45)
        env_h = min(1.0, t / 0.08) * math.exp(-1.5 * max(0.0, t - 0.18))
        # Distant military klaxon pulse
        f_sir = 420.0 + 180.0 * math.sin(2.0 * math.pi * 2.4 * t)
        phase_s += 2.0 * math.pi * f_sir / SAMPLE_RATE
        sir = math.sin(phase_s) * 0.22 * math.exp(-2.1 * t) * min(1.0, t / 0.05)
        out[i] = (horn * env_h * 0.72) + sir
    return lowpass(out, 2600.0)


def gen_sector_capture() -> list[float]:
    """Crisp tactical radio chirp + clean mechanical map sector lock."""
    dur = 0.17
    n = int(SAMPLE_RATE * dur)
    rng = random.Random(101)
    out = [0.0] * n
    ph = 0.0
    for i in range(n):
        t = i / SAMPLE_RATE
        # Short mechanical click burst
        click = (rng.uniform(-1.0, 1.0) * math.exp(-t * 95.0)) * 0.42
        # Two-step tactical radio confirmation pip
        freq = 920.0 if t < 0.065 else 1320.0
        ph += 2.0 * math.pi * freq / SAMPLE_RATE
        pip = math.sin(ph) * math.exp(-t * 18.0) * 0.48
        out[i] = click + pip
    return lowpass(out, 4800.0)


def gen_battle_gunfire() -> list[float]:
    """Muffled distant artillery thump + short rifle/MG crackle bursts."""
    dur = 0.85
    n = int(SAMPLE_RATE * dur)
    rng = random.Random(2026)
    raw = [0.0] * n
    # Distant heavy artillery booms at t=0.05 and t=0.46
    for boom_t, amp in [(0.04, 0.78), (0.44, 0.56)]:
        b0 = int(boom_t * SAMPLE_RATE)
        for j in range(int(0.32 * SAMPLE_RATE)):
            idx = b0 + j
            if idx >= n:
                break
            lt = j / SAMPLE_RATE
            f = 95.0 * math.exp(-lt * 6.5) + 36.0
            thump = math.sin(2.0 * math.pi * f * lt) * math.exp(-lt * 8.5)
            rumble = rng.uniform(-1.0, 1.0) * math.exp(-lt * 11.0) * 0.65
            raw[idx] += (thump * 0.75 + rumble * 0.45) * amp
    # Muffled MG bursts
    for shot_t in [0.12, 0.19, 0.26, 0.55, 0.62, 0.69]:
        s0 = int(shot_t * SAMPLE_RATE)
        for j in range(int(0.045 * SAMPLE_RATE)):
            idx = s0 + j
            if idx >= n:
                break
            lt = j / SAMPLE_RATE
            raw[idx] += rng.uniform(-1.0, 1.0) * math.exp(-lt * 65.0) * 0.34
    return lowpass(raw, 1150.0)


def gen_build_complete() -> list[float]:
    """Clean industrial construction completion chime."""
    dur = 0.42
    n = int(SAMPLE_RATE * dur)
    out = [0.0] * n
    for i in range(n):
        t = i / SAMPLE_RATE
        s1 = math.sin(2.0 * math.pi * 440.0 * t) * math.exp(-t * 10.0) * 0.45
        s2 = 0.0
        if t >= 0.09:
            lt = t - 0.09
            s2 = (
                math.sin(2.0 * math.pi * 659.25 * lt) * 0.50
                + math.sin(2.0 * math.pi * 1318.5 * lt) * 0.14
            ) * math.exp(-lt * 7.5)
        out[i] = s1 + s2
    return out


def gen_tech_unlocked() -> list[float]:
    """Ascending harmonic scientific breakthrough triad."""
    dur = 0.68
    n = int(SAMPLE_RATE * dur)
    notes = [(0.00, 523.25), (0.11, 659.25), (0.22, 783.99), (0.33, 1046.50)]
    out = [0.0] * n
    for start_t, freq in notes:
        i0 = int(start_t * SAMPLE_RATE)
        for i in range(i0, n):
            lt = (i - i0) / SAMPLE_RATE
            env = min(1.0, lt / 0.012) * math.exp(-lt * 5.2)
            out[i] += (
                0.55 * math.sin(2.0 * math.pi * freq * lt)
                + 0.22 * math.sin(2.0 * math.pi * freq * 2.0 * lt)
            ) * env * 0.38
    return out


def gen_nuke_alarm() -> list[float]:
    """Haunting air-raid nuclear warning siren sweep."""
    dur = 1.45
    n = int(SAMPLE_RATE * dur)
    out = [0.0] * n
    ph = 0.0
    for i in range(n):
        t = i / SAMPLE_RATE
        # Rising then falling siren sweep (2 cycles)
        cyc = 0.5 - 0.5 * math.cos(2.0 * math.pi * (t / 0.72))
        freq = 360.0 + 460.0 * cyc
        ph += 2.0 * math.pi * freq / SAMPLE_RATE
        sig = math.tanh((math.sin(ph) + 0.35 * math.sin(ph * 2.0)) * 1.4)
        env = min(1.0, t / 0.08) * min(1.0, (dur - t) / 0.18)
        out[i] = sig * env * 0.62
    return lowpass(out, 2200.0)


def gen_nuke_explosion() -> list[float]:
    """Massive sub-bass shockwave blast + rolling filtered explosion tail."""
    dur = 2.05
    n = int(SAMPLE_RATE * dur)
    rng = random.Random(9999)
    raw = [0.0] * n
    for i in range(n):
        t = i / SAMPLE_RATE
        # Initial flash crack
        crack = rng.uniform(-1.0, 1.0) * math.exp(-t * 28.0) * 0.85
        # Deep sub-bass drop
        f_sub = 88.0 * math.exp(-t * 3.8) + 26.0
        sub = math.sin(2.0 * math.pi * f_sub * t) * math.exp(-t * 1.45) * 0.90
        # Sustained rolling roar
        roar = rng.uniform(-1.0, 1.0) * min(1.0, t / 0.04) * math.exp(-t * 1.35) * 0.72
        raw[i] = math.tanh((crack + sub + roar) * 1.25)
    return lowpass(raw, 620.0)


def gen_ui_click() -> list[float]:
    """Crisp minimal tactical UI micro-click."""
    dur = 0.045
    n = int(SAMPLE_RATE * dur)
    out = [0.0] * n
    for i in range(n):
        t = i / SAMPLE_RATE
        f = 780.0 + 280.0 * (1.0 - t / dur)
        out[i] = math.sin(2.0 * math.pi * f * t) * math.exp(-t * 85.0) * 0.42
    return out


def gen_ui_confirm() -> list[float]:
    """Clean dual-blip tactical confirmation."""
    dur = 0.12
    n = int(SAMPLE_RATE * dur)
    out = [0.0] * n
    for i in range(n):
        t = i / SAMPLE_RATE
        if t < 0.055:
            out[i] = math.sin(2.0 * math.pi * 620.0 * t) * math.exp(-t * 38.0) * 0.42
        else:
            lt = t - 0.055
            out[i] = math.sin(2.0 * math.pi * 930.0 * lt) * math.exp(-lt * 32.0) * 0.46
    return out


def gen_diplo_alliance() -> list[float]:
    """Warm diplomatic alliance chord fanfare."""
    dur = 0.72
    n = int(SAMPLE_RATE * dur)
    freqs = [261.63, 329.63, 392.00, 523.25]
    out = [0.0] * n
    for i in range(n):
        t = i / SAMPLE_RATE
        env = min(1.0, t / 0.04) * math.exp(-t * 3.2)
        s = 0.0
        for idx, f in enumerate(freqs):
            delay = idx * 0.045
            if t >= delay:
                lt = t - delay
                s += (math.sin(2.0 * math.pi * f * lt) + 0.25 * math.sin(2.0 * math.pi * f * 2.0 * lt)) * 0.24
        out[i] = s * env
    return lowpass(out, 3200.0)


def gen_diplo_reject() -> list[float]:
    """Clear muted low descending diplomatic rejection double-tone."""
    dur = 0.34
    n = int(SAMPLE_RATE * dur)
    out = [0.0] * n
    for i in range(n):
        t = i / SAMPLE_RATE
        if t < 0.14:
            s = math.sin(2.0 * math.pi * 240.0 * t) + 0.35 * math.sin(2.0 * math.pi * 255.0 * t)
            out[i] = s * math.exp(-t * 14.0) * 0.45
        else:
            lt = t - 0.14
            s = math.sin(2.0 * math.pi * 175.0 * lt) + 0.35 * math.sin(2.0 * math.pi * 188.0 * lt)
            out[i] = s * math.exp(-lt * 11.0) * 0.48
    return lowpass(out, 1600.0)


def main() -> None:
    generators = {
        "war_declared.wav": gen_war_declared,
        "sector_capture.wav": gen_sector_capture,
        "battle_gunfire.wav": gen_battle_gunfire,
        "build_complete.wav": gen_build_complete,
        "tech_unlocked.wav": gen_tech_unlocked,
        "nuke_alarm.wav": gen_nuke_alarm,
        "nuke_explosion.wav": gen_nuke_explosion,
        "ui_click.wav": gen_ui_click,
        "ui_confirm.wav": gen_ui_confirm,
        "diplo_alliance.wav": gen_diplo_alliance,
        "diplo_reject.wav": gen_diplo_reject,
    }
    for fname, fn in generators.items():
        path = write_wav(fname, fn())
        size_kb = os.path.getsize(path) / 1024.0
        print(f"Generated {fname:22s} -> {size_kb:6.1f} KB ({path})")


if __name__ == "__main__":
    main()
