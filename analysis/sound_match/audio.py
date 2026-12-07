"""Reading audio files for analysis."""
from __future__ import annotations

import wave
from pathlib import Path

import numpy as np


def read_audio(path: str | Path) -> tuple[np.ndarray, int]:
    """Channels-first float32 audio and its sample rate. 16-bit WAV is read directly;
    anything else (24-bit, AIFF, FLAC, Ogg, MP3) goes through librosa."""
    path = Path(path)
    if not path.is_file():
        raise FileNotFoundError(path)
    try:
        with wave.open(str(path), "rb") as w:
            if w.getsampwidth() == 2 and w.getcomptype() == "NONE":
                raw = np.frombuffer(w.readframes(w.getnframes()), dtype="<i2")
                return (raw.reshape(-1, w.getnchannels()).T / 32768.0).astype(np.float32), w.getframerate()
    except wave.Error:
        pass
    import librosa

    audio, sr = librosa.load(str(path), sr=None, mono=False)
    return np.atleast_2d(audio).astype(np.float32), int(sr)
