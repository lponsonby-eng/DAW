"""Sections: where the song changes, which parts are the same part again, and what to call them."""
from __future__ import annotations

from dataclasses import dataclass, field

import numpy as np

MAX_SECTION_BARS = 16
PHRASE = 4  # sections start on 4-bar lines
SAME_PART = 0.35  # mean cosine distance under which two sections are the same part


@dataclass
class Segment:
    start: int  # first bar
    bars: int
    group: int = -1


@dataclass
class Group:
    index: int
    segments: list[Segment] = field(default_factory=list)
    name: str = ""
    id: str = ""

    @property
    def bars(self) -> int:
        return self.segments[0].bars


def bar_features(y: np.ndarray, sr: int, grid, chroma_bars: np.ndarray, hop: int = 512) -> np.ndarray:
    """Per bar: chroma, timbre (MFCC) and loudness, each standardized across the song."""
    import librosa

    mfcc = librosa.feature.mfcc(y=y, sr=sr, n_mfcc=13, hop_length=hop)
    rms = librosa.feature.rms(y=y, hop_length=hop)[0]
    timbre = np.zeros((grid.bars, 13))
    loud = np.zeros((grid.bars, 1))
    for b in range(grid.bars):
        a, z = librosa.time_to_frames([grid.bar_start(b), grid.bar_start(b + 1)], sr=sr, hop_length=hop)
        z = max(z, a + 1)
        timbre[b] = mfcc[:, a:z].mean(axis=1)
        loud[b] = rms[a:z].mean()
    chroma = chroma_bars / (np.linalg.norm(chroma_bars, axis=1, keepdims=True) + 1e-9)

    def standard(m: np.ndarray) -> np.ndarray:
        return (m - m.mean(axis=0)) / (m.std(axis=0) + 1e-6)

    return np.hstack([standard(chroma), standard(timbre), 2.0 * standard(loud)])


def bar_loudness(y: np.ndarray, sr: int, grid) -> np.ndarray:
    out = np.zeros(grid.bars)
    for b in range(grid.bars):
        a, z = int(grid.bar_start(b) * sr), int(grid.bar_start(b + 1) * sr)
        seg = y[a:z]
        out[b] = float(np.sqrt(np.mean(seg ** 2))) if seg.size else 0.0
    return out


def _novelty(features: np.ndarray, width: int = PHRASE) -> np.ndarray:
    """How much the song changes at each bar line: a checkerboard kernel over the self-similarity."""
    n = features.shape[0]
    norm = features / (np.linalg.norm(features, axis=1, keepdims=True) + 1e-9)
    sim = norm @ norm.T
    out = np.zeros(n + 1)
    for b in range(1, n):
        w = min(width, b, n - b)
        before = sim[b - w: b, b - w: b].mean()
        after = sim[b: b + w, b: b + w].mean()
        across = sim[b - w: b, b: b + w].mean()
        out[b] = (before + after) / 2 - across
    return out


def _split(start: int, bars: int) -> list[Segment]:
    """Sections longer than MAX_SECTION_BARS, split into equal-ish runs of whole phrases."""
    if bars <= MAX_SECTION_BARS:
        return [Segment(start, bars)]
    count = -(-bars // MAX_SECTION_BARS)
    phrases = bars // PHRASE
    out, at = [], start
    for i in range(count):
        size = (phrases // count + (1 if i < phrases % count else 0)) * PHRASE
        if i == count - 1:
            size = start + bars - at
        out.append(Segment(at, size))
        at += size
    return out


def segment(features: np.ndarray) -> list[Segment]:
    n = features.shape[0]
    nov = _novelty(features)
    candidates = list(range(PHRASE, n - 1, PHRASE))
    if candidates:
        values = np.array([nov[c] for c in candidates])
        threshold = max(0.1, float(np.median(values) + 0.5 * values.std()))
        cuts = [c for c, v in zip(candidates, values) if v >= threshold]
    else:
        cuts = []
    edges = [0] + cuts + [n]
    out: list[Segment] = []
    for a, z in zip(edges[:-1], edges[1:]):
        out.extend(_split(a, z - a))
    return out


def _distance(features: np.ndarray, a: Segment, b: Segment) -> float:
    fa = features[a.start: a.start + a.bars]
    fb = features[b.start: b.start + b.bars]
    na = fa / (np.linalg.norm(fa, axis=1, keepdims=True) + 1e-9)
    nb = fb / (np.linalg.norm(fb, axis=1, keepdims=True) + 1e-9)
    return float(np.mean(1.0 - np.sum(na * nb, axis=1)))


def group(features: np.ndarray, segments: list[Segment], loudness: np.ndarray) -> list[Group]:
    groups: list[Group] = []
    for s in segments:
        best = None
        for g in groups:
            if g.bars != s.bars:
                continue
            d = _distance(features, g.segments[0], s)
            if d < SAME_PART and (best is None or d < best[0]):
                best = (d, g)
        if best is None:
            g = Group(len(groups))
            groups.append(g)
        else:
            g = best[1]
        s.group = g.index
        g.segments.append(s)
    _name(groups, segments, loudness)
    return groups


def _name(groups: list[Group], segments: list[Segment], loudness: np.ndarray) -> None:
    def loud(g: Group) -> float:
        return float(np.mean([loudness[s.start: s.start + s.bars].mean() for s in g.segments]))

    names: dict[int, str] = {}
    first, last = segments[0].group, segments[-1].group
    single = [g.index for g in groups if len(g.segments) == 1]
    if len(segments) > 2 and first in single:
        names[first] = "Intro"
    if len(segments) > 2 and last in single and last != first:
        names[last] = "Outro"
    repeated = [g for g in groups if len(g.segments) > 1 and g.index not in names]
    if repeated:
        chorus = max(repeated, key=loud)
        names[chorus.index] = "Chorus"
        rest = [g for g in repeated if g.index != chorus.index]
        if rest:
            verse = max(rest, key=lambda g: (len(g.segments), -g.segments[0].start))
            names[verse.index] = "Verse"
    if len(groups) == 1:
        names = {groups[0].index: "Loop"}
    taken: dict[str, int] = {}
    for g in sorted(groups, key=lambda g: g.segments[0].start):
        base = names.get(g.index, "Break")
        taken[base] = taken.get(base, 0) + 1
        g.name = base if taken[base] == 1 else f"{base} {taken[base]}"
        g.id = g.name.lower().replace(" ", "-")
