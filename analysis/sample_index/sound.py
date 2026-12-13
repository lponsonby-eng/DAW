"""What a sample's sound says about it: length, level, loop or one-shot, tempo, key, pitch, and a
role guess when its name says nothing."""
from __future__ import annotations

import numpy as np

_NOTE_NAMES = ("C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B")
# Krumhansl-Kessler key profiles.
_MAJOR = np.array([6.35, 2.23, 3.48, 2.33, 4.38, 4.09, 2.52, 5.19, 2.39, 3.66, 2.29, 2.88])
_MINOR = np.array([6.33, 2.68, 3.52, 5.38, 2.60, 3.53, 2.54, 4.75, 3.98, 2.69, 3.34, 3.17])


def db(x: float) -> float:
    return float(20 * np.log10(max(x, 1e-9)))


def level(mono: np.ndarray) -> tuple[float, float]:
    """Peak and RMS in dBFS."""
    if mono.size == 0:
        return -180.0, -180.0
    return round(db(float(np.max(np.abs(mono)))), 1), round(db(float(np.sqrt(np.mean(mono.astype(np.float64) ** 2)))), 1)


def onsets(mono: np.ndarray, sr: int) -> np.ndarray:
    """Onset times in seconds."""
    import librosa

    return librosa.onset.onset_detect(y=mono, sr=sr, units="time", backtrack=False)


def looks_like_loop(mono: np.ndarray, sr: int) -> bool:
    """Long enough and with a steady run of hits: a loop. Long single sounds (pads, risers) aren't."""
    seconds = mono.size / sr
    if seconds < 1.5:
        return False
    return len(onsets(mono, sr)) >= 4


def loop_bpm(mono: np.ndarray, sr: int, hint: float | None = None) -> float | None:
    """A loop's tempo. Well-cut loops are a whole number of bars: the bar count (1, 2, 4, 8 or 16
    bars of 4/4) that puts the tempo nearest the beat tracker's estimate (or the name's) wins, and
    the tempo is then exact from the length."""
    import librosa

    seconds = mono.size / sr
    if hint is None:
        tempo, _ = librosa.beat.beat_track(y=mono, sr=sr)
        estimate = float(np.atleast_1d(tempo)[0])
    else:
        estimate = hint
    if not estimate or not np.isfinite(estimate):
        return None
    best = None
    for bars in (1, 2, 4, 8, 16):
        bpm = bars * 4 * 60 / seconds
        if not 60 <= bpm <= 200:
            continue
        # Compare as ratios, allowing for the tracker doubling or halving.
        err = min(abs(np.log2(bpm / estimate)), abs(np.log2(bpm / (2 * estimate))) + 0.05, abs(np.log2(bpm / (estimate / 2))) + 0.05)
        if best is None or err < best[0]:
            best = (err, bpm)
    if best is not None and best[0] < 0.08:
        return round(best[1], 2)
    return round(estimate, 1) if 60 <= estimate <= 200 else None


def key(mono: np.ndarray, sr: int) -> str | None:
    """The key that best fits the chroma (Krumhansl), or None for unpitched sound."""
    import librosa

    chroma = librosa.feature.chroma_cqt(y=mono, sr=sr)
    profile = chroma.mean(axis=1)
    if profile.max() <= 0 or profile.std() / (profile.mean() + 1e-9) < 0.25:
        return None  # flat chroma: noise or drums
    best = None
    for tonic in range(12):
        for name, ref in (("major", _MAJOR), ("minor", _MINOR)):
            r = float(np.corrcoef(profile, np.roll(ref, tonic))[0, 1])
            if best is None or r > best[0]:
                best = (r, f"{_NOTE_NAMES[tonic]} {name}")
    return best[1] if best and best[0] > 0.5 else None


def note(mono: np.ndarray, sr: int) -> str | None:
    """A one-shot's pitch as a note name ("A2"), or None if it has no clear pitch."""
    import librosa

    clip = mono[: int(sr * 1.0)]
    f0, voiced, _ = librosa.pyin(clip, fmin=30, fmax=2000, sr=sr, frame_length=4096)
    f0 = f0[voiced] if voiced is not None else np.array([])
    if f0.size < 5:
        return None
    midi = int(round(float(librosa.hz_to_midi(np.median(f0)))))
    return f"{_NOTE_NAMES[midi % 12]}{midi // 12 - 1}"


def role_from_sound(mono: np.ndarray, sr: int) -> str | None:
    """A rough guess for one-shots whose name says nothing: where the energy sits and how long it lasts."""
    if mono.size == 0:
        return None
    spectrum = np.abs(np.fft.rfft(mono[: min(mono.size, sr)] * np.hanning(min(mono.size, sr))))
    freqs = np.fft.rfftfreq(min(mono.size, sr), 1 / sr)
    total = float(spectrum.sum()) + 1e-9
    low = float(spectrum[freqs < 150].sum()) / total
    high = float(spectrum[freqs > 5000].sum()) / total
    seconds = mono.size / sr
    # How long until the level falls 30 dB below its peak.
    env = np.abs(mono)
    peak = float(env.max())
    above = np.nonzero(env > peak * 0.03)[0]
    ring = (above[-1] - above[0]) / sr if above.size else 0.0
    if low > 0.5 and ring < 1.2:
        return "kick"
    if high > 0.45 and ring < 0.6:
        return "hat"
    if high > 0.15 and ring < 0.6:
        return "snare"
    if low > 0.4 and seconds >= 0.3:
        return "bass"
    return None
