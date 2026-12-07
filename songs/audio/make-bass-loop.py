"""Writes bass-loop.wav: one bar of offbeat house bass at 124 BPM, for songs/example.json.

Synthesized, so the example song needs no third-party audio. 44.1 kHz on purpose: the app
resamples it to the device rate when it loads. Run: python3 -I songs/audio/make-bass-loop.py
"""

import math
import struct
import wave
from pathlib import Path

RATE = 44100
BPM = 124
SIXTEENTH = 60.0 / BPM / 4
LENGTH = 85000  # just under one bar (85355 samples), so the loop restarts on silence

# (16th step, MIDI note): offbeat eighths, A minor
NOTES = [(2, 33), (6, 33), (10, 36), (14, 31)]


def note_hz(midi):
    return 440.0 * 2 ** ((midi - 69) / 12)


def main():
    out = [0.0] * LENGTH
    for step, midi in NOTES:
        start = round(step * SIXTEENTH * RATE)
        hz = note_hz(midi)
        length = round(0.26 * RATE)
        for i in range(length):
            n = start + i
            if n >= LENGTH:
                break
            t = i / RATE
            attack = min(1.0, t / 0.003)
            release = min(1.0, (length - i) / (0.02 * RATE))
            env = attack * release * math.exp(-t * 6.0)
            phase = 2 * math.pi * hz * t
            out[n] += 0.55 * env * (math.sin(phase) + 0.35 * math.sin(2 * phase) + 0.12 * math.sin(3 * phase))
    path = Path(__file__).with_name("bass-loop.wav")
    with wave.open(str(path), "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(RATE)
        w.writeframes(b"".join(struct.pack("<h", max(-32767, min(32767, round(s * 32767)))) for s in out))
    print(f"wrote {path} ({LENGTH} samples at {RATE} Hz)")


if __name__ == "__main__":
    main()
