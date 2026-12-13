"""The key, and a chord per bar."""
from __future__ import annotations

import numpy as np

NOTE_NAMES = ("C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B")
_MAJOR = np.array([6.35, 2.23, 3.48, 2.33, 4.38, 4.09, 2.52, 5.19, 2.39, 3.66, 2.29, 2.88])
_MINOR = np.array([6.33, 2.68, 3.52, 5.38, 2.60, 3.53, 2.54, 4.75, 3.98, 2.69, 3.34, 3.17])


def bar_chroma(y: np.ndarray, sr: int, grid, hop: int = 512) -> np.ndarray:
    """Mean chroma per bar, shape (bars, 12)."""
    import librosa

    chroma = librosa.feature.chroma_cqt(y=y, sr=sr, hop_length=hop)
    out = np.zeros((grid.bars, 12))
    for b in range(grid.bars):
        a, z = librosa.time_to_frames([grid.bar_start(b), grid.bar_start(b + 1)], sr=sr, hop_length=hop)
        z = max(z, a + 1)
        out[b] = chroma[:, a:z].mean(axis=1) if a < chroma.shape[1] else 0
    return out


def key(chroma_bars: np.ndarray) -> str | None:
    profile = chroma_bars.mean(axis=0)
    if profile.max() <= 0 or profile.std() / (profile.mean() + 1e-9) < 0.15:
        return None
    best = max(((float(np.corrcoef(profile, np.roll(ref, t))[0, 1]), f"{NOTE_NAMES[t]} {name}")
                for t in range(12) for name, ref in (("major", _MAJOR), ("minor", _MINOR))))
    return best[1]


def _templates():
    for root in range(12):
        for quality, third in (("", 4), ("m", 3)):
            v = np.zeros(12)
            v[[root, (root + third) % 12, (root + 7) % 12]] = 1.0
            yield f"{NOTE_NAMES[root]}{quality}", v / np.linalg.norm(v)


_CHORDS = list(_templates())


def chords(chroma_bars: np.ndarray) -> list[str]:
    """The best-fitting major or minor triad per bar, or "N" when none fits."""
    out = []
    for c in chroma_bars:
        n = np.linalg.norm(c)
        if n < 1e-6:
            out.append("N")
            continue
        score, name = max((float(np.dot(c / n, t)), name) for name, t in _CHORDS)
        out.append(name if score >= 0.6 else "N")
    return out


def root_key(chord: str, octave: int = 2) -> int | None:
    """A chord's root as a MIDI key in the given octave ("Am", 2 -> A2 = 45)."""
    if chord == "N":
        return None
    name = chord[:2] if len(chord) > 1 and chord[1] == "#" else chord[:1]
    return NOTE_NAMES.index(name) + 12 * (octave + 1)
