"""Writes bass-3-a2.wav: Surge XT's "Bass 3" at pitches the sound library doesn't have (A2, then
a short E2), for the phase 7 manual test. The match should name Bass 3 first.

Needs surgepy (setup.sh). Run from analysis/: .venv/bin/python examples/make-held-out-clip.py
"""
import sys
import wave
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

import librosa  # noqa: E402
import numpy as np  # noqa: E402

from sound_match.build_set import DEFAULT_PATCHES
from sound_match.render import SAMPLE_RATE, render_note, trim_and_normalise

RATE = 44_100
PATCH = "Basses/Bass 3.fxp"
TRANSPOSE = -12  # Bass 3 sounds an octave below the note played


def note(sounding: int) -> np.ndarray:
    audio, *_ = trim_and_normalise(render_note(DEFAULT_PATCHES / PATCH, sounding - TRANSPOSE))
    return librosa.resample(audio, orig_sr=SAMPLE_RATE, target_sr=RATE)


def main() -> None:
    a2 = note(45)[:, : int(1.4 * RATE)]
    e2 = note(40)[:, : int(0.5 * RATE)]
    gap = np.zeros((2, int(0.15 * RATE)), dtype=np.float32)
    clip = np.concatenate([gap, a2, gap, e2], axis=1)
    clip *= 0.5 / np.abs(clip).max()
    pcm = (clip.T * 32767).astype("<i2")
    out = Path(__file__).with_name("bass-3-a2.wav")
    with wave.open(str(out), "wb") as w:
        w.setnchannels(2)
        w.setsampwidth(2)
        w.setframerate(RATE)
        w.writeframes(pcm.tobytes())
    print(f"{out}: {clip.shape[1] / RATE:.2f} s")


if __name__ == "__main__":
    main()
