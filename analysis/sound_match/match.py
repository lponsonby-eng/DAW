"""Matching a clip against the library: find a clear note, describe it, rank the presets.

The query is treated like a library render: one note, from its onset, up to 2.5 s, set to
the same loudness, with the same features. Each preset is compared through its render
nearest the query's pitch, because the same patch sounds different two octaves apart.
"""
from __future__ import annotations

from dataclasses import dataclass

import numpy as np

from .features import features
from .library import Library, group_weights
from .render import estimate_f0, hz_to_midi

MIN_NOTE_S = 0.2  # a kick or a short pluck is still a note
MAX_NOTE_S = 2.5  # as long as a library render (1 s held, 1.5 s of tail)
MIN_GAP_S = 0.1  # onsets closer than this are one note
QUIET_DB = -50.0  # below the clip's peak: silence

# How much say each feature group has (1.0 = equal), tuned on the dev set (F#3) by
# `python -m sound_match.evaluate --tune`. The MFCC means ("shape") are left out: they shift
# with pitch, and a query is rarely at the library's pitch.
DEFAULT_WEIGHTS: dict[str, float] = {"shape": 0.0, "spread": 1.0, "brightness": 1.5, "noise": 1.0, "envelope": 0.5, "movement": 1.0, "width": 1.0}


class BadAudio(ValueError):
    """The clip can't be matched; the message says why, in words for the musician."""


@dataclass
class Note:
    start: float  # seconds into the clip
    seconds: float
    sounding_note: int | None  # MIDI note, or None if unpitched
    audio: np.ndarray  # channels x samples


@dataclass
class Match:
    id: str
    name: str
    category: str
    score: float  # 0-1
    distance: float


def _mono(audio: np.ndarray) -> np.ndarray:
    return audio.mean(axis=0) if audio.ndim == 2 else audio


FRAME = 256  # level steps for finding notes, about 5 ms
LEVEL_WINDOW_S = 0.03  # each step's level is measured over this long: a period of 33 Hz (C1)
RISE_DB = 9.0  # a new note: the level jumps this much...
RISE_S = 0.08  # ...within this long
DIP_DB = 6.0  # ...after falling this far below the note before (so a slow attack or a swell isn't one)


def _level_db(mono: np.ndarray, sr: int) -> np.ndarray:
    """Level every FRAME samples, over a window longer than a period of the lowest bass note,
    so the level doesn't ripple with the waveform."""
    window = max(FRAME, int(LEVEL_WINDOW_S * sr))
    power = np.concatenate([[0.0], np.cumsum(mono.astype(np.float64) ** 2)])
    centres = np.arange(0, max(1, mono.size - FRAME + 1), FRAME)
    starts = np.maximum(centres - window // 2, 0)
    ends = np.minimum(centres + window // 2, mono.size)
    rms = np.sqrt((power[ends] - power[starts]) / np.maximum(ends - starts, 1) + 1e-20)
    return 20 * np.log10(rms / rms.max())


def _onsets(level: np.ndarray, sr: int) -> list[int]:
    """Frames where a note starts: the level dips, then jumps by RISE_DB within RISE_S. Spectral onset
    detectors also fire on filter sweeps and FM inside one note; a level jump doesn't."""
    span = max(1, int(RISE_S * sr / FRAME))
    gap = int(MIN_GAP_S * sr / FRAME)
    onsets: list[int] = []
    i = 1
    while i < level.size:
        lo = max(0, i - span)
        # The latest quiet point before the rise (within 3 dB of the lowest).
        j = lo + int(np.flatnonzero(level[lo:i] <= level[lo:i].min() + 3.0)[-1])
        since = onsets[-1] if onsets else 0
        dipped = level[j] <= level[since : j + 1].max() - DIP_DB  # not just a slow attack
        if level[i] > QUIET_DB and level[i] - level[j] >= RISE_DB and dipped:
            # Start at the quiet point before the rise.
            if not onsets or j - onsets[-1] >= gap:
                onsets.append(j)
            i += gap
        else:
            i += 1
    return onsets


def find_note(audio: np.ndarray, sr: int) -> Note:
    """The longest clear note in a clip: from where it starts to where the next one starts,
    at least 0.2 s of it sounding, cut to 2.5 s. On a single held note, that's the whole note."""
    audio = np.atleast_2d(np.asarray(audio, dtype=np.float32))
    mono = _mono(audio)
    if mono.size < FRAME or np.abs(mono).max() < 1e-5:
        raise BadAudio("The clip is silent.")
    level = _level_db(mono, sr)
    loud = level > QUIET_DB
    first = int(np.argmax(loud))
    starts = sorted({first, *(o for o in _onsets(level, sr) if o > first)})

    best: tuple[float, float, int, int] | None = None  # (sounding seconds, peak, start, end) in frames
    for k, start in enumerate(starts):
        end = starts[k + 1] if k + 1 < len(starts) else level.size
        sounding = np.flatnonzero(loud[start:end])
        if sounding.size == 0:
            continue
        seconds = (sounding[-1] + 1) * FRAME / sr
        if seconds < MIN_NOTE_S:
            continue
        key = (min(seconds, MAX_NOTE_S), float(level[start:end].max()), start, end)
        if best is None or key[:2] > best[:2]:
            best = key
    if best is None:
        raise BadAudio(f"No clear note in this clip: every note is shorter than {MIN_NOTE_S} s.")

    start, end = best[2] * FRAME, min(best[3] * FRAME, best[2] * FRAME + int(MAX_NOTE_S * sr))
    if best[3] == level.size:
        end = min(mono.size, start + int(MAX_NOTE_S * sr))
    # The level is smoothed, so it rises a little before the note: start at the first audible sample.
    threshold = np.abs(mono).max() * 10 ** (QUIET_DB / 20)
    audible = np.flatnonzero(np.abs(mono[start : start + int(LEVEL_WINDOW_S * sr)]) > threshold)
    if audible.size:
        start += int(audible[0])
    segment = audio[:, start:end]
    f0 = estimate_f0(_mono(segment), sr, resolution=0.5)
    return Note(start / sr, (end - start) / sr, hz_to_midi(f0) if f0 else None, segment)


def midi_to_hz(note: int) -> float:
    return 440.0 * 2 ** ((note - 69) / 12)


def describe(audio: np.ndarray, sr: int) -> tuple[Note, list[tuple[int | None, np.ndarray]]]:
    """The note a match is based on, and its features: at the measured pitch and an octave
    either side, because pitch detection is often an octave out on basses and pads. Only the
    brightness features depend on the pitch, so the three differ only there."""
    note = find_note(audio, sr)
    pitches = [None] if note.sounding_note is None else [note.sounding_note, note.sounding_note - 12, note.sounding_note + 12]
    try:
        return note, [(p, features(note.audio, sr, None if p is None else midi_to_hz(p))) for p in pitches]
    except ValueError as e:
        raise BadAudio(f"Can't analyse this clip: {e}.") from e


class Matcher:
    """Ranks the library's presets against a query's features. Build once, reuse."""

    def __init__(self, lib: Library, weights: dict[str, float] | None = None):
        self.lib = lib
        self.w = group_weights(DEFAULT_WEIGHTS if weights is None else weights)
        self.presets = lib.presets
        # Standardised, weighted render features, with each render's preset and pitch.
        rows, owner, pitch = [], [], []
        for p, preset in enumerate(lib.presets):
            for r in preset.renders:
                rows.append(self._scale(r.features))
                owner.append(p)
                pitch.append(r.sounding_note)
        self.rows = np.array(rows)
        self.owner = np.array(owner)
        self.pitch = np.array(pitch, dtype=float)
        self.half = self._half_distance()

    def _scale(self, f: np.ndarray) -> np.ndarray:
        return (np.asarray(f) - self.lib.mean) / self.lib.std * self.w

    def _half_distance(self) -> float:
        """The distance that scores 50 %: the median, over renders, of the distance to the
        nearest render of another preset at the same pitch. A sound as close as a typical
        nearest neighbour is a fair match, not a strong one."""
        nearest = []
        for i, row in enumerate(self.rows):
            others = (self.owner != self.owner[i]) & (self.pitch == self.pitch[i])
            if others.any():
                nearest.append(np.min(np.linalg.norm(self.rows[others] - row, axis=1)))
        return float(np.median(nearest)) if nearest else 1.0

    def distances(self, candidates: list[tuple[int | None, np.ndarray]]) -> np.ndarray:
        """One distance per preset: the closest of the query's candidate readings, each compared
        with the preset's render nearest that pitch (or with every render, if unpitched)."""
        out = np.full(len(self.presets), np.inf)
        for pitch, f in candidates:
            d = np.linalg.norm(self.rows - self._scale(f), axis=1)
            if pitch is None:
                np.minimum.at(out, self.owner, d)
                continue
            gap = np.abs(self.pitch - pitch)
            best_gap = np.full(len(self.presets), np.inf)
            np.minimum.at(best_gap, self.owner, gap)
            nearest = gap == best_gap[self.owner]
            np.minimum.at(out, self.owner[nearest], d[nearest])
        return out

    def score(self, distance: float) -> float:
        """50 % at a typical nearest neighbour's distance; held-out renders of the right preset
        score about 70 %. It falls off gently, so a sound from outside the library (another
        synth, a recording) still shows a ranking, around 10-20 %, rather than a column of 0 %."""
        return float(1.0 / (1.0 + (distance / self.half) ** 2))

    def rank(self, candidates: list[tuple[int | None, np.ndarray]], count: int = 5) -> list[Match]:
        d = self.distances(candidates)
        order = np.argsort(d, kind="stable")[:count]
        return [Match(self.presets[i].id, self.presets[i].name, self.presets[i].category, round(self.score(d[i]), 3), float(d[i])) for i in order]

    def match(self, audio: np.ndarray, sr: int, count: int = 5) -> tuple[Note, list[Match]]:
        note, candidates = describe(audio, sr)
        return note, self.rank(candidates, count)
