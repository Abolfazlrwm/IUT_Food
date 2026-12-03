#!/usr/bin/env python3
"""Regenerates the two notification chimes bundled in resources/sounds/.

The assets must stay reproducible from code (the same discipline as the
brand assets and the benchmark chart): the WAVs are not hand-recorded,
they are synthesized here - a soft two-note chime for the customer's
status/chat pushes and a brighter three-note rising figure for the
restaurant's "order landed" push.  Deterministic DSP, no randomness, no
external assets, so re-running the script byte-identically rebuilds the
resources the client embeds via resources.qrc.

Usage:  python3 scripts/make_sounds.py
"""

import math
import os
import struct
import wave

SR = 44100  # 16-bit mono PCM, the profile QSoundEffect plays everywhere
OUT_DIR = os.path.join(os.path.dirname(os.path.abspath(__file__)),
                       os.pardir, "resources", "sounds")


def tone(freq, dur, vol, attack=0.012, harmonics=((1, 1.0), (2, 0.22), (3, 0.06))):
    """One struck note: harmonics under an attack/decay envelope."""
    samples = []
    decay_tau = dur * 0.45  # exp(-t/tau) keeps ~28% amplitude at note end
    n = int(SR * dur)
    for i in range(n):
        t = i / SR
        env = (t / attack) if t < attack else math.exp(-(t - attack) / decay_tau)
        s = sum(amp * math.sin(2 * math.pi * freq * mult * t)
                for mult, amp in harmonics)
        samples.append(s * env * vol)
    return samples


def mix_at(base, add, offset_s):
    """Overlays 'add' onto 'base' starting at 'offset_s' seconds."""
    off = int(offset_s * SR)
    if len(base) < off + len(add):
        base.extend([0.0] * (off + len(add) - len(base)))
    for i, v in enumerate(add):
        base[off + i] += v
    return base


def normalize(samples, peak=0.85):
    loudest = max(abs(s) for s in samples) or 1.0
    gain = peak / loudest
    return [s * gain for s in samples]


def write_wav(path, samples):
    frames = bytearray()
    for s in samples:
        v = max(-1.0, min(1.0, s))
        frames += struct.pack("<h", int(v * 32767))
    with wave.open(path, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(SR)
        w.writeframes(bytes(frames))
    print(f"{path}: {len(samples) / SR:.2f}s, {os.path.getsize(path)} bytes")


def make_notify():
    """Customer chime - E5 then A5, gentle, for status updates and chat."""
    s = []
    mix_at(s, tone(659.25, 0.30, 0.50), 0.00)   # E5
    mix_at(s, tone(880.00, 0.34, 0.55), 0.14)   # A5, slightly brighter
    return normalize(s)


def make_neworder():
    """Restaurant chime - rising A4-C#5-E5, more urgent, 'order landed'."""
    s = []
    mix_at(s, tone(440.00, 0.22, 0.55), 0.00)   # A4
    mix_at(s, tone(554.37, 0.22, 0.55), 0.15)   # C#5
    mix_at(s, tone(659.26, 0.42, 0.60), 0.30)   # E5, held
    return normalize(s)


def main():
    os.makedirs(OUT_DIR, exist_ok=True)
    write_wav(os.path.join(OUT_DIR, "notify.wav"), make_notify())
    write_wav(os.path.join(OUT_DIR, "neworder.wav"), make_neworder())


if __name__ == "__main__":
    main()
