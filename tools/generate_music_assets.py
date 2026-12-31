#!/usr/bin/env python3
"""
Generate warm, multi-layered, studio-filtered 16-bit stereo PCM WAV music tracks
for Pixel-War in assets/audio/music/:
  - menu.wav          (20.0s seamless loop: calm dark war-room ambient)
  - peace.wav         (24.0s seamless loop: atmospheric geopolitical map bed)
  - war.wav           (20.0s seamless loop: rhythmic low brass & percussion drive)
  - victory_sting.wav (6.5s one-shot: triumphant brass/string resolution cadence)
  - reform.wav        (14.5s one-shot: solemn imperial/nation-reformation anthem)

All looping tracks use cyclic reverb/pad tail wraparound for sample-exact seamless
looping with zero clicks or dips. Every track is DC-blocked, Butterworth low-passed,
soft-limited, and normalized to comfortable non-fatiguing loudness.
"""

from __future__ import annotations

import math
import os
import random
import struct
import wave

SAMPLE_RATE = 22050
TWO_PI = 2.0 * math.pi
OUT_DIR = os.path.join(
    os.path.dirname(os.path.dirname(os.path.abspath(__file__))),
    "assets",
    "audio",
    "music",
)


def midi_to_hz(midi: float) -> float:
    return 440.0 * (2.0 ** ((midi - 69.0) / 12.0))


def biquad_lowpass(buf: list[float], cutoff_hz: float, q: float = 0.707) -> list[float]:
    w0 = TWO_PI * min(cutoff_hz, SAMPLE_RATE * 0.45) / SAMPLE_RATE
    cos_w0 = math.cos(w0)
    sin_w0 = math.sin(w0)
    alpha = sin_w0 / (2.0 * max(0.2, q))
    b0 = (1.0 - cos_w0) * 0.5
    b1 = 1.0 - cos_w0
    b2 = b0
    a0 = 1.0 + alpha
    a1 = -2.0 * cos_w0
    a2 = 1.0 - alpha

    inv_a0 = 1.0 / a0
    b0 *= inv_a0
    b1 *= inv_a0
    b2 *= inv_a0
    a1 *= inv_a0
    a2 *= inv_a0

    out = [0.0] * len(buf)
    x1 = x2 = y1 = y2 = 0.0
    for i, x0 in enumerate(buf):
        y0 = b0 * x0 + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2
        out[i] = y0
        x2, x1 = x1, x0
        y2, y1 = y1, y0
    return out


def dc_block(buf: list[float], r: float = 0.994) -> list[float]:
    out = [0.0] * len(buf)
    x_prev = 0.0
    y_prev = 0.0
    for i, x in enumerate(buf):
        y = x - x_prev + r * y_prev
        out[i] = y
        x_prev = x
        y_prev = y
    return out


def add_stereo_reverb(left: list[float], right: list[float], wet: float = 0.24) -> None:
    """Warm stereo multi-tap comb/diffuse reverb in-place (tail fits in buffer)."""
    n = len(left)
    taps_l = [(int(0.037 * SAMPLE_RATE), 0.34), (int(0.089 * SAMPLE_RATE), 0.24),
              (int(0.163 * SAMPLE_RATE), 0.16), (int(0.271 * SAMPLE_RATE), 0.10)]
    taps_r = [(int(0.043 * SAMPLE_RATE), 0.34), (int(0.097 * SAMPLE_RATE), 0.24),
              (int(0.179 * SAMPLE_RATE), 0.16), (int(0.293 * SAMPLE_RATE), 0.10)]
    wl = [0.0] * n
    wr = [0.0] * n
    for d, g in taps_l:
        for i in range(d, n):
            wl[i] += left[i - d] * g + right[i - d] * (g * 0.35)
    for d, g in taps_r:
        for i in range(d, n):
            wr[i] += right[i - d] * g + left[i - d] * (g * 0.35)
    wl = biquad_lowpass(wl, 1400.0, 0.7)
    wr = biquad_lowpass(wr, 1400.0, 0.7)
    for i in range(n):
        left[i] += wl[i] * wet
        right[i] += wr[i] * wet


def add_pad_voice(
    left: list[float],
    right: list[float],
    start_s: float,
    dur_s: float,
    freq: float,
    amp: float,
    attack_s: float = 0.9,
    release_s: float = 1.4,
    pan: float = 0.0,
    warmth: float = 0.32,
    detune: float = 0.0022,
    phase0: float = 0.0,
) -> None:
    i0 = max(0, int(start_s * SAMPLE_RATE))
    total_s = dur_s + release_s
    n_tot = int(total_s * SAMPLE_RATE)
    i1 = min(len(left), i0 + n_tot)
    if i1 <= i0:
        return

    w_l = TWO_PI * freq * (1.0 - detune) / SAMPLE_RATE
    w_r = TWO_PI * freq * (1.0 + detune) / SAMPLE_RATE
    pan_l = math.cos((pan + 1.0) * math.pi * 0.25)
    pan_r = math.sin((pan + 1.0) * math.pi * 0.25)
    atk_n = max(1, int(attack_s * SAMPLE_RATE))
    rel_start = max(atk_n, int(dur_s * SAMPLE_RATE))
    rel_n = max(1, n_tot - rel_start)

    sin = math.sin
    cos = math.cos
    pi = math.pi
    w2_amp = warmth
    w3_amp = warmth * 0.34
    ph_l = phase0
    ph_r = phase0 + 0.7

    for k in range(i1 - i0):
        if k < atk_n:
            env = 0.5 - 0.5 * cos(pi * k / atk_n)
        elif k < rel_start:
            env = 1.0
        else:
            u = (k - rel_start) / rel_n
            env = 0.5 + 0.5 * cos(pi * min(1.0, u))

        ph_l += w_l
        ph_r += w_r
        sl = sin(ph_l) + w2_amp * sin(ph_l * 2.0) + w3_amp * sin(ph_l * 3.0)
        sr = sin(ph_r) + w2_amp * sin(ph_r * 2.0) + w3_amp * sin(ph_r * 3.0)
        idx = i0 + k
        g = amp * env
        left[idx] += sl * g * pan_l
        right[idx] += sr * g * pan_r


def add_plucked_bell(
    left: list[float],
    right: list[float],
    start_s: float,
    freq: float,
    amp: float,
    decay_rate: float = 2.6,
    pan: float = 0.0,
    dur_s: float = 2.6,
) -> None:
    i0 = max(0, int(start_s * SAMPLE_RATE))
    i1 = min(len(left), i0 + int(dur_s * SAMPLE_RATE))
    if i1 <= i0:
        return
    w = TWO_PI * freq / SAMPLE_RATE
    pan_l = math.cos((pan + 1.0) * math.pi * 0.25)
    pan_r = math.sin((pan + 1.0) * math.pi * 0.25)
    atk_n = max(1, int(0.014 * SAMPLE_RATE))
    sin = math.sin
    exp = math.exp
    cos = math.cos
    pi = math.pi
    inv_sr = 1.0 / SAMPLE_RATE
    ph = 0.0
    for k in range(i1 - i0):
        t = k * inv_sr
        atk = (0.5 - 0.5 * cos(pi * k / atk_n)) if k < atk_n else 1.0
        env = atk * exp(-t * decay_rate)
        ph += w
        s = sin(ph) + 0.24 * sin(ph * 2.0) * exp(-t * 3.2) + 0.08 * sin(ph * 3.0) * exp(-t * 5.0)
        idx = i0 + k
        g = amp * env
        left[idx] += s * g * pan_l
        right[idx] += s * g * pan_r


def add_timpani_hit(
    left: list[float],
    right: list[float],
    start_s: float,
    base_hz: float,
    amp: float,
    pan: float = 0.0,
    dur_s: float = 0.52,
    rng: random.Random | None = None,
) -> None:
    i0 = max(0, int(start_s * SAMPLE_RATE))
    i1 = min(len(left), i0 + int(dur_s * SAMPLE_RATE))
    if i1 <= i0:
        return
    pan_l = math.cos((pan + 1.0) * math.pi * 0.25)
    pan_r = math.sin((pan + 1.0) * math.pi * 0.25)
    atk_n = max(1, int(0.008 * SAMPLE_RATE))
    sin = math.sin
    exp = math.exp
    cos = math.cos
    pi = math.pi
    inv_sr = 1.0 / SAMPLE_RATE
    ph = 0.0
    for k in range(i1 - i0):
        t = k * inv_sr
        atk = (0.5 - 0.5 * cos(pi * k / atk_n)) if k < atk_n else 1.0
        f = base_hz * (1.0 + 0.65 * exp(-t * 28.0))
        ph += TWO_PI * f * inv_sr
        body = (sin(ph) + 0.30 * sin(ph * 1.5)) * atk * exp(-t * 7.8)
        thud = (rng.uniform(-1.0, 1.0) if rng else 0.0) * atk * exp(-t * 42.0) * 0.18
        idx = i0 + k
        g = amp * (body + thud)
        left[idx] += g * pan_l
        right[idx] += g * pan_r


def fold_loop(left: list[float], right: list[float], loop_n: int) -> tuple[list[float], list[float]]:
    """Wrap tail [loop_n:] back into [0:tail] for exact seamless looping."""
    ol = left[:loop_n]
    or_ = right[:loop_n]
    tail_n = len(left) - loop_n
    for k in range(tail_n):
        idx = k % loop_n
        ol[idx] += left[loop_n + k]
        or_[idx] += right[loop_n + k]
    return ol, or_


def finalize_and_write(
    filename: str,
    left: list[float],
    right: list[float],
    cutoff_hz: float,
    target_peak: float,
    is_loop: bool,
    fade_out_s: float = 0.0,
) -> dict[str, float | int | str]:
    os.makedirs(OUT_DIR, exist_ok=True)
    path = os.path.join(OUT_DIR, filename)

    # For looping tracks, filter on a doubled/extended buffer so filter warm-up matches seamlessly
    if is_loop:
        pad = min(len(left), int(1.5 * SAMPLE_RATE))
        ext_l = left[-pad:] + left
        ext_r = right[-pad:] + right
        ext_l = biquad_lowpass(dc_block(ext_l), cutoff_hz, 0.707)
        ext_r = biquad_lowpass(dc_block(ext_r), cutoff_hz, 0.707)
        left = ext_l[pad:]
        right = ext_r[pad:]
    else:
        left = biquad_lowpass(dc_block(left), cutoff_hz, 0.707)
        right = biquad_lowpass(dc_block(right), cutoff_hz, 0.707)

    n = len(left)
    if not is_loop:
        fi = min(int(0.04 * SAMPLE_RATE), n // 8)
        fo = min(int(max(0.08, fade_out_s) * SAMPLE_RATE), n // 3)
        for i in range(fi):
            g = 0.5 - 0.5 * math.cos(math.pi * i / max(1, fi))
            left[i] *= g
            right[i] *= g
        for i in range(fo):
            g = 0.5 - 0.5 * math.cos(math.pi * i / max(1, fo))
            left[n - 1 - i] *= g
            right[n - 1 - i] *= g

    # Gentle soft saturation + exact peak normalization
    raw_peak = max(max((abs(v) for v in left), default=1e-6), max((abs(v) for v in right), default=1e-6))
    drive = 0.92 / max(raw_peak, 1e-6)
    for i in range(n):
        left[i] = math.tanh(left[i] * drive)
        right[i] = math.tanh(right[i] * drive)

    peak = max(max((abs(v) for v in left), default=1e-6), max((abs(v) for v in right), default=1e-6))
    scale = target_peak / max(peak, 1e-6)

    pcm = bytearray(n * 4)
    sq_sum = 0.0
    final_peak = 0.0
    for i in range(n):
        vl = max(-0.98, min(0.98, left[i] * scale))
        vr = max(-0.98, min(0.98, right[i] * scale))
        ap = max(abs(vl), abs(vr))
        if ap > final_peak:
            final_peak = ap
        sq_sum += vl * vl + vr * vr
        il = max(-32767, min(32767, int(vl * 32767.0)))
        ir = max(-32767, min(32767, int(vr * 32767.0)))
        struct.pack_into("<hh", pcm, i * 4, il, ir)

    with wave.open(path, "wb") as wf:
        wf.setnchannels(2)
        wf.setsampwidth(2)
        wf.setframerate(SAMPLE_RATE)
        wf.writeframes(bytes(pcm))

    rms = math.sqrt(sq_sum / max(1, n * 2))
    peak_db = 20.0 * math.log10(max(final_peak, 1e-9))
    rms_db = 20.0 * math.log10(max(rms, 1e-9))
    seam_diff = max(abs(left[-1] - left[0]), abs(right[-1] - right[0])) * scale
    return {
        "file": filename,
        "duration_s": round(n / SAMPLE_RATE, 2),
        "bytes": os.path.getsize(path),
        "peak": round(final_peak, 4),
        "peak_db": round(peak_db, 2),
        "rms_db": round(rms_db, 2),
        "seam_diff": round(seam_diff, 5),
    }


def gen_menu() -> dict[str, float | int | str]:
    """20.0s seamless loop: calm strategic war-room ambient (Dm9 -> Bbmaj7 -> Gm9 -> Asus4)."""
    loop_s = 20.0
    tail_s = 3.5
    loop_n = int(loop_s * SAMPLE_RATE)
    tot_n = int((loop_s + tail_s) * SAMPLE_RATE)
    l_buf = [0.0] * tot_n
    r_buf = [0.0] * tot_n

    # 4 chords x 5.0s each
    chords = [
        (0.0, [38, 50, 57, 60, 64]),   # Dm9
        (5.0, [34, 46, 53, 57, 62]),   # Bbmaj7
        (10.0, [43, 55, 58, 62, 65]),  # Gm7/9
        (15.0, [33, 45, 52, 57, 62]),  # Asus4 -> Dm9
    ]
    for st, notes in chords:
        for idx, m in enumerate(notes):
            pan = -0.35 + 0.175 * idx
            amp = 0.28 if idx == 0 else (0.16 if idx == 1 else 0.11)
            add_pad_voice(l_buf, r_buf, st, 4.6, midi_to_hz(m), amp,
                          attack_s=1.2, release_s=1.8, pan=pan, warmth=0.28, detune=0.0020, phase0=idx * 0.9)

    # Sparse contemplative warm bell motif
    motif = [
        (1.25, 69, 0.11, -0.25), (3.75, 65, 0.09, 0.22),
        (6.25, 69, 0.10, -0.18), (8.75, 62, 0.09, 0.28),
        (11.25, 70, 0.10, -0.24), (13.75, 67, 0.09, 0.20),
        (16.25, 69, 0.10, -0.15), (18.50, 64, 0.09, 0.18),
    ]
    for st, m, amp, pan in motif:
        add_plucked_bell(l_buf, r_buf, st, midi_to_hz(m), amp, decay_rate=1.4, pan=pan, dur_s=3.0)

    add_stereo_reverb(l_buf, r_buf, wet=0.28)
    l_loop, r_loop = fold_loop(l_buf, r_buf, loop_n)
    return finalize_and_write("menu.wav", l_loop, r_loop, cutoff_hz=1450.0, target_peak=0.36, is_loop=True)


def gen_peace() -> dict[str, float | int | str]:
    """24.0s seamless loop: unobtrusive atmospheric gameplay bed (Am9 -> Fmaj7 -> Cmaj9 -> G6 -> Em7 -> Fmaj7)."""
    loop_s = 24.0
    tail_s = 3.5
    loop_n = int(loop_s * SAMPLE_RATE)
    tot_n = int((loop_s + tail_s) * SAMPLE_RATE)
    l_buf = [0.0] * tot_n
    r_buf = [0.0] * tot_n

    # 6 chords x 4.0s each
    chords = [
        (0.0, [45, 52, 60, 64, 71]),   # Am9
        (4.0, [41, 53, 57, 60, 64]),   # Fmaj7
        (8.0, [36, 48, 55, 62, 64]),   # Cmaj9
        (12.0, [43, 50, 55, 59, 64]),  # G6
        (16.0, [40, 52, 55, 59, 62]),  # Em7
        (20.0, [41, 53, 57, 62, 64]),  # Fmaj7(13) -> Am9
    ]
    for st, notes in chords:
        for idx, m in enumerate(notes):
            pan = -0.38 + 0.19 * idx
            amp = 0.25 if idx == 0 else (0.14 if idx == 1 else 0.10)
            add_pad_voice(l_buf, r_buf, st, 3.7, midi_to_hz(m), amp,
                          attack_s=1.0, release_s=1.6, pan=pan, warmth=0.26, detune=0.0018, phase0=idx * 1.1)

    # Gentle warm marimba-like strategic map pulse (eighth/quarter calm arpeggio)
    arp_bars = [
        [57, 60, 64, 60, 57, 64, 60, 57],
        [53, 57, 60, 57, 53, 60, 57, 53],
        [55, 60, 62, 60, 55, 64, 62, 60],
        [55, 59, 62, 59, 55, 62, 59, 55],
        [52, 55, 59, 55, 52, 59, 55, 52],
        [53, 57, 60, 64, 60, 57, 55, 52],
    ]
    for bar_i, bar_notes in enumerate(arp_bars):
        for step_i, m in enumerate(bar_notes):
            t = bar_i * 4.0 + step_i * 0.5
            pan = -0.22 if (step_i % 2 == 0) else 0.22
            amp = 0.085 if (step_i % 2 == 0) else 0.055
            add_plucked_bell(l_buf, r_buf, t, midi_to_hz(m), amp, decay_rate=3.4, pan=pan, dur_s=1.4)

    add_stereo_reverb(l_buf, r_buf, wet=0.26)
    l_loop, r_loop = fold_loop(l_buf, r_buf, loop_n)
    return finalize_and_write("peace.wav", l_loop, r_loop, cutoff_hz=1750.0, target_peak=0.35, is_loop=True)


def gen_war() -> dict[str, float | int | str]:
    """20.0s seamless loop: dynamic tactical war theme (Em -> C -> Am -> B7 -> Em -> G -> D -> Bm)."""
    loop_s = 20.0
    tail_s = 3.0
    loop_n = int(loop_s * SAMPLE_RATE)
    tot_n = int((loop_s + tail_s) * SAMPLE_RATE)
    l_buf = [0.0] * tot_n
    r_buf = [0.0] * tot_n
    rng = random.Random(202601)

    # 8 bars x 2.5s (96 BPM, beat = 0.625s)
    beat = 0.625
    bars = [
        (0.0,  [40, 47, 52, 55, 59], 40),  # Em
        (2.5,  [36, 48, 52, 55, 60], 36),  # C
        (5.0,  [33, 45, 52, 57, 60], 33),  # Am
        (7.5,  [35, 47, 51, 54, 59], 35),  # B
        (10.0, [40, 47, 52, 55, 64], 40),  # Em high
        (12.5, [43, 50, 55, 59, 62], 43),  # G
        (15.0, [38, 50, 54, 57, 62], 38),  # D
        (17.5, [35, 47, 54, 59, 62], 35),  # Bm -> Em
    ]
    for st, notes, root_m in bars:
        # Driving low brass/strings pad
        for idx, m in enumerate(notes):
            pan = -0.40 + 0.20 * idx
            amp = 0.26 if idx == 0 else (0.15 if idx == 1 else 0.11)
            add_pad_voice(l_buf, r_buf, st, 2.25, midi_to_hz(m), amp,
                          attack_s=0.35, release_s=0.85, pan=pan, warmth=0.45, detune=0.0028, phase0=idx * 0.6)

        # Rhythmic staccato cello ostinato (8th notes)
        ost_intervals = [0, 0, 7, 0, 12, 7, 0, 7]
        for k, iv in enumerate(ost_intervals):
            ot = st + k * (beat * 0.5)
            o_amp = 0.14 if (k % 2 == 0) else 0.09
            add_plucked_bell(l_buf, r_buf, ot, midi_to_hz(root_m + 12 + iv), o_amp,
                             decay_rate=6.5, pan=(-0.18 if k % 2 == 0 else 0.18), dur_s=0.42)

        # Deep tactical war drums (timpani / low taiko)
        drum_hits = [(0.0, 1.0, -0.08), (1.5 * beat, 0.68, 0.14), (2.0 * beat, 0.85, -0.10), (3.5 * beat, 0.62, 0.16)]
        for dt_b, da, dpan in drum_hits:
            add_timpani_hit(l_buf, r_buf, st + dt_b, midi_to_hz(root_m), 0.34 * da, pan=dpan, dur_s=0.45, rng=rng)

    # Heroic upper brass fifth motif over bars 4..7
    heroic = [
        (10.0, 64, 1.1), (11.25, 67, 1.1),
        (12.5, 71, 1.7), (14.375, 69, 0.55),
        (15.0, 66, 1.7), (16.875, 64, 0.55),
        (17.5, 66, 1.1), (18.75, 62, 1.1),
    ]
    for st, m, dur in heroic:
        add_pad_voice(l_buf, r_buf, st, dur, midi_to_hz(m), 0.13,
                      attack_s=0.14, release_s=0.45, pan=0.05, warmth=0.52, detune=0.0020)

    add_stereo_reverb(l_buf, r_buf, wet=0.22)
    l_loop, r_loop = fold_loop(l_buf, r_buf, loop_n)
    return finalize_and_write("war.wav", l_loop, r_loop, cutoff_hz=2300.0, target_peak=0.46, is_loop=True)


def gen_victory_sting() -> dict[str, float | int | str]:
    """6.5s one-shot: noble triumphant brass & string resolution (F -> G -> Cmaj9)."""
    dur_s = 6.5
    tot_n = int(dur_s * SAMPLE_RATE)
    l_buf = [0.0] * tot_n
    r_buf = [0.0] * tot_n
    rng = random.Random(202602)

    chords = [
        (0.05, 1.15, [41, 53, 57, 60, 65]),      # F major
        (1.25, 1.15, [43, 55, 59, 62, 67]),      # G major
        (2.45, 2.75, [36, 48, 55, 60, 64, 72]),  # C major triumph
    ]
    for st, dur, notes in chords:
        for idx, m in enumerate(notes):
            pan = -0.35 + 0.14 * idx
            amp = 0.28 if idx == 0 else 0.14
            add_pad_voice(l_buf, r_buf, st, dur, midi_to_hz(m), amp,
                          attack_s=0.14, release_s=1.4, pan=pan, warmth=0.48, detune=0.0024)

    # Brass fanfare notes
    fanfare = [
        (0.05, 65, 0.50), (0.60, 69, 0.55),
        (1.25, 67, 0.50), (1.80, 71, 0.55),
        (2.45, 72, 2.20),
    ]
    for st, m, dur in fanfare:
        add_pad_voice(l_buf, r_buf, st, dur, midi_to_hz(m), 0.16,
                      attack_s=0.08, release_s=1.1, pan=0.0, warmth=0.55, detune=0.0018)
        add_plucked_bell(l_buf, r_buf, st, midi_to_hz(m + 12), 0.08, decay_rate=1.8, pan=0.12, dur_s=2.0)

    # Timpani accent rolls
    for dt_s, hz, a in [(0.05, 87.31, 0.30), (1.25, 98.0, 0.32), (2.22, 98.0, 0.18), (2.34, 98.0, 0.24), (2.45, 65.41, 0.42)]:
        add_timpani_hit(l_buf, r_buf, dt_s, hz, a, pan=0.0, dur_s=0.65, rng=rng)

    add_stereo_reverb(l_buf, r_buf, wet=0.30)
    return finalize_and_write("victory_sting.wav", l_buf, r_buf, cutoff_hz=2600.0, target_peak=0.50, is_loop=False, fade_out_s=1.6)


def gen_reform() -> dict[str, float | int | str]:
    """14.5s one-shot: solemn majestic imperial / nation-formation anthem (D -> Bm7 -> Gmaj7 -> A -> Dmaj9)."""
    dur_s = 14.5
    tot_n = int(dur_s * SAMPLE_RATE)
    l_buf = [0.0] * tot_n
    r_buf = [0.0] * tot_n
    rng = random.Random(202603)

    chords = [
        (0.10, 2.4, [38, 50, 57, 62, 66]),      # D major
        (2.60, 2.4, [35, 47, 54, 59, 62]),      # Bm7
        (5.10, 2.4, [43, 55, 59, 62, 66]),      # Gmaj7
        (7.60, 2.2, [33, 45, 52, 57, 61]),      # A major
        (9.90, 2.6, [38, 50, 57, 62, 66, 74]),  # Dmaj9 solemn resolution
    ]
    for st, dur, notes in chords:
        for idx, m in enumerate(notes):
            pan = -0.40 + 0.16 * idx
            amp = 0.27 if idx == 0 else (0.15 if idx == 1 else 0.11)
            add_pad_voice(l_buf, r_buf, st, dur, midi_to_hz(m), amp,
                          attack_s=0.65, release_s=1.9, pan=pan, warmth=0.38, detune=0.0022)

    # Solemn melodic horn / chime line
    melody = [
        (0.20, 66, 1.8), (2.60, 69, 1.9), (5.10, 71, 1.8),
        (7.60, 73, 1.1), (8.80, 71, 0.9), (9.90, 74, 2.6),
    ]
    for st, m, dur in melody:
        add_pad_voice(l_buf, r_buf, st, dur, midi_to_hz(m), 0.13,
                      attack_s=0.22, release_s=1.4, pan=0.04, warmth=0.44, detune=0.0016)
        add_plucked_bell(l_buf, r_buf, st, midi_to_hz(m), 0.09, decay_rate=1.3, pan=-0.10, dur_s=2.8)

    # Soft ceremonial bass drum beats on chord changes
    for st, hz in [(0.10, 73.42), (5.10, 98.0), (9.90, 73.42)]:
        add_timpani_hit(l_buf, r_buf, st, hz, 0.26, pan=0.0, dur_s=0.7, rng=rng)

    add_stereo_reverb(l_buf, r_buf, wet=0.32)
    return finalize_and_write("reform.wav", l_buf, r_buf, cutoff_hz=2100.0, target_peak=0.44, is_loop=False, fade_out_s=2.4)


def main() -> None:
    results = [
        gen_menu(),
        gen_peace(),
        gen_war(),
        gen_victory_sting(),
        gen_reform(),
    ]
    total_bytes = 0
    for r in results:
        total_bytes += int(r["bytes"])
        print(
            f"Generated {r['file']:18s} | {r['duration_s']:5.2f}s | {int(r['bytes']) / 1024:7.1f} KB | "
            f"peak={r['peak']:.4f} ({r['peak_db']:6.2f} dBFS) | RMS={r['rms_db']:6.2f} dBFS | "
            f"seam={r['seam_diff']:.5f}"
        )
    print(f"Total music footprint: {total_bytes / (1024 * 1024):.2f} MB (16-bit stereo PCM {SAMPLE_RATE} Hz)")


if __name__ == "__main__":
    main()
