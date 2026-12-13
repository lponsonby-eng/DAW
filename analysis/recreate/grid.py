"""The beat grid: tempo, beats, where bar 1 starts, and a 16th grid that follows the beats."""
from __future__ import annotations

from dataclasses import dataclass

import numpy as np

MIN_BPM = 78.0  # a dance-music range: the tracker's half and double time are moved into it
MAX_BPM = 165.0


@dataclass
class Grid:
    bpm: float
    beats: np.ndarray        # beat times in seconds, from the first downbeat
    sixteenths: np.ndarray   # 16th times in seconds: 4 per beat, plus one closing time
    bars: int                # whole bars on the grid

    def bar_start(self, bar: int) -> float:
        return float(self.sixteenths[bar * 16])

    def step_time(self, bar: int, step: int) -> float:
        return float(self.sixteenths[bar * 16 + step])


def _band_onsets(y: np.ndarray, sr: int, fmin: float, fmax: float, hop: int) -> np.ndarray:
    """Spectral flux restricted to a band, one value per frame."""
    import librosa

    spec = np.abs(librosa.stft(y, n_fft=2048, hop_length=hop))
    freqs = librosa.fft_frequencies(sr=sr, n_fft=2048)
    band = spec[(freqs >= fmin) & (freqs < fmax)]
    if band.size == 0:
        return np.zeros(spec.shape[1])
    energy = np.log1p(100 * band.sum(axis=0))
    flux = np.maximum(0.0, np.diff(energy, prepend=energy[:1]))
    return flux


def _fill(beats: np.ndarray, period: float, duration: float) -> np.ndarray:
    """Beats extended at both ends with the typical period, so the grid covers the whole song."""
    before = []
    t = beats[0] - period
    while t > -period * 0.25:
        before.append(max(t, 0.0))
        t -= period
    after = []
    t = beats[-1] + period
    while t < duration - period * 0.25:
        after.append(t)
        t += period
    return np.concatenate([np.array(before[::-1]), beats, np.array(after)])


def _straighten(beats: np.ndarray) -> np.ndarray:
    """The beat tracker's times are quantized to its frames. A steady tempo (most dance music) is a
    straight line through them; a drifting one (a live band) keeps its own times."""
    idx = np.arange(beats.size)
    slope, offset = np.polyfit(idx, beats, 1)
    line = offset + slope * idx
    return line if np.std(beats - line) < 0.025 else beats


def _align(beats: np.ndarray, y: np.ndarray, sr: int, steady: bool) -> np.ndarray:
    """Moves the beats (by under half a 16th) to where the onsets are strongest on the 16th grid.
    A steady grid may also stretch a little (0.3% at most), to correct the tempo."""
    import librosa

    hop = 128
    env = librosa.onset.onset_strength(y=y, sr=sr, hop_length=hop)
    frame = hop / sr
    period = float(np.median(np.diff(beats)))
    reach = 0.4 * period / 4  # under half a 16th, so it can't slip a step
    origin = beats[0]
    best = (-1.0, beats)
    for scale in (np.linspace(0.997, 1.003, 31) if steady else [1.0]):
        stretched = origin + (beats - origin) * scale
        sixteenths = np.concatenate([np.linspace(a, b, 4, endpoint=False) for a, b in zip(stretched[:-1], stretched[1:])])
        for shift in np.arange(-reach, reach + 1e-9, 0.002):
            idx = np.round((sixteenths + shift) / frame).astype(int)
            idx = idx[(idx >= 0) & (idx < env.size)]
            score = float(env[idx].sum())
            if score > best[0]:
                best = (score, stretched + shift)
    return best[1]


def find_grid(y: np.ndarray, sr: int, hop: int = 256) -> Grid:
    import librosa

    duration = y.size / sr
    _, beats = librosa.beat.beat_track(y=y, sr=sr, hop_length=hop, units="time", trim=False)
    beats = np.asarray(beats, dtype=float)
    if beats.size < 8:
        raise ValueError("no steady beat found")
    straight = _straighten(beats)
    steady = straight is not beats
    beats = straight
    period = float(np.median(np.diff(beats)))
    # Half or double time: bring the tempo into a dance-music range.
    while 60.0 / period < MIN_BPM - 0.5:
        mids = (beats[:-1] + beats[1:]) / 2
        beats = np.sort(np.concatenate([beats, mids]))
        period /= 2
    while 60.0 / period > MAX_BPM + 0.5:
        beats = beats[::2]
        period *= 2
    beats = _fill(beats, period, duration)
    # The tracker can lock onto offbeat hats: kicks sit on the beat, so move to where the low end hits.
    low_env = _band_onsets(y, sr, 20, 150, hop)

    def low_at(times: np.ndarray) -> float:
        idx = librosa.time_to_frames(times, sr=sr, hop_length=hop)
        idx = idx[(idx >= 2) & (idx < low_env.size - 2)]
        return float(np.mean([low_env[i - 2: i + 3].max() for i in idx])) if idx.size else 0.0

    shift = max(np.arange(0.0, period, 0.004), key=lambda d: low_at(beats + d))
    beats = beats + shift
    beats = _align(beats, y, sr, steady)
    beats = np.concatenate([[beats[0] - period], beats]) if beats[0] - period > -0.005 else beats
    beats = beats[beats >= -0.005]

    # Bar 1: kicks and chord changes mark downbeats, snares mark beats 2 and 4.
    frames = librosa.time_to_frames(beats, sr=sr, hop_length=hop)
    low = _band_onsets(y, sr, 20, 150, hop)
    mid = _band_onsets(y, sr, 150, 2500, hop)
    chroma = librosa.feature.chroma_stft(y=y, sr=sr, hop_length=hop)
    change = np.concatenate([[0.0], np.linalg.norm(np.diff(chroma, axis=1), axis=0)])

    def at(env: np.ndarray) -> np.ndarray:
        env = env / (np.mean(env) + 1e-9)
        idx = np.clip(frames, 2, max(2, env.size - 3))
        # the strongest value within a short window around each beat (frames are centred)
        return np.array([env[i - 2: i + 3].max() for i in idx])

    lo, mi, ch = at(low), at(mid), at(change)
    # Parts change on bar lines: how much the sound changes at each beat, compared over 4 beats.
    feats = np.vstack([librosa.util.sync(chroma, frames, aggregate=np.mean, pad=False),
                       librosa.util.sync(librosa.feature.mfcc(y=y, sr=sr, hop_length=hop, n_mfcc=13), frames, aggregate=np.mean, pad=False)])
    feats = (feats - feats.mean(axis=1, keepdims=True)) / (feats.std(axis=1, keepdims=True) + 1e-6)
    loudness = librosa.util.sync(librosa.feature.rms(y=y, hop_length=hop), frames, aggregate=np.mean, pad=False)[0]
    quiet = loudness < 0.1 * np.median(loudness)  # before and after the music
    nov = np.zeros(beats.size)
    for i in range(4, min(beats.size, feats.shape[1]) - 4):
        if not quiet[i - 4: i + 4].any():
            nov[i] = np.linalg.norm(feats[:, i: i + 4].mean(axis=1) - feats[:, i - 4: i].mean(axis=1))
    nov = nov / (np.mean(nov[nov > 0]) + 1e-9) if np.any(nov > 0) else nov
    peaks = np.zeros_like(nov)
    for i in range(1, nov.size - 1):
        if nov[i] >= nov[i - 1] and nov[i] >= nov[i + 1]:
            peaks[i] = nov[i]

    def phase_mean(v: np.ndarray, k: int) -> float:
        return float(np.mean(v[k % 4:: 4])) if v[k % 4:: 4].size else 0.0

    pair = max((0, 1), key=lambda p: phase_mean(lo, p) + phase_mean(lo, p + 2) + phase_mean(mi, p + 1) + phase_mean(mi, p + 3))
    # Big changes (a new section) are few but telling: they count in full, not averaged away.
    strong = np.maximum(peaks - 2.0, 0.0)
    first = max((pair, pair + 2), key=lambda k: phase_mean(lo, k) + phase_mean(ch, k) + float(strong[k % 4:: 4].sum()))
    beats = beats[first:]
    bars = (beats.size - 1) // 4
    if bars < 2:
        raise ValueError("the song is too short")
    beats = beats[: bars * 4 + 1]
    sixteenths = np.concatenate([np.linspace(a, b, 4, endpoint=False) for a, b in zip(beats[:-1], beats[1:])] + [beats[-1:]])
    bpm = 60.0 / float(np.polyfit(np.arange(beats.size), beats, 1)[0])
    return Grid(round(bpm, 1), beats, sixteenths, bars)
