"""Per section group: a drum pattern (kick, snare, hat) and note patterns (bass, riff)."""
from __future__ import annotations

from collections import Counter

import numpy as np

STEPS = 16
BANDS = {"kick": (30, 100), "snare": (1500, 5000), "hat": (7000, 16000)}
HOP = 256


def _flux(spec: np.ndarray, freqs: np.ndarray, lo: float, hi: float) -> np.ndarray:
    """Spectral flux over a band: the rise in level, bin by bin, so steady tones count for little."""
    band = spec[(freqs >= lo) & (freqs < hi)]
    if band.size == 0:
        return np.zeros(spec.shape[1])
    level = np.sqrt(band)  # gentler than a log: a hit over a held note still rises by its own size
    return np.maximum(0.0, np.diff(level, axis=1, prepend=level[:, :1])).mean(axis=0)


def drum_hits(drums: np.ndarray, sr: int, grid) -> dict[str, np.ndarray]:
    """Per instrument, a (bars, 16) array of hit strengths, 0 to about 1."""
    import librosa

    spec = np.abs(librosa.stft(drums, n_fft=1024, hop_length=HOP))
    freqs = librosa.fft_frequencies(sr=sr, n_fft=1024)
    frame_time = HOP / sr
    out = {}
    for name, (lo, hi) in BANDS.items():
        flux = _flux(spec, freqs, lo, hi)
        values = np.zeros((grid.bars, STEPS))
        for b in range(grid.bars):
            for s in range(STEPS):
                t = grid.step_time(b, s)
                width = (grid.sixteenths[b * STEPS + s + 1] - t) * 0.45
                a = max(0, int((t - width) / frame_time))
                z = max(a + 1, int((t + width) / frame_time) + 1)
                values[b, s] = flux[a:z].max() if a < flux.size else 0.0
        top = np.percentile(values, 97) if values.size else 0.0
        out[name] = values / top if top > 1e-6 else values
    for name, values in out.items():
        # A hit's tail (a falling 808, a ringing cymbal) reaches the next step: only a clear rise counts.
        flat = values.reshape(-1)
        before = np.concatenate([[0.0], flat[:-1]])
        out[name] = np.where(flat < 0.7 * before, 0.0, flat).reshape(values.shape)
    # Sounds reach the band above: the kick's click the snare's, the snare's noise the hat's. There,
    # the upper sound needs a clearer hit to count.
    for lower, upper, needed in (("kick", "snare", 0.5), ("snare", "hat", 0.6)):
        shadowed = (out[lower] >= 0.5) & (out[upper] < needed)
        out[upper] = np.where(shadowed, 0.0, out[upper])
    return out


def _vote(rows: list[np.ndarray], positions: list[int], period: int) -> tuple[np.ndarray, float]:
    """Each bar votes for the steps of a pattern `period` bars long; returns it and how well it fits."""
    pattern = np.zeros(period * STEPS, dtype=bool)
    for p in range(period):
        bars = [r for r, pos in zip(rows, positions) if pos % period == p]
        if bars:
            pattern[p * STEPS: (p + 1) * STEPS] = np.mean(bars, axis=0) >= 0.5
    agree = [np.mean(r == pattern[(pos % period) * STEPS: (pos % period + 1) * STEPS]) for r, pos in zip(rows, positions)]
    return pattern, float(np.mean(agree)) if agree else 0.0


def _bars_and_positions(segments) -> tuple[list[int], list[int]]:
    bars, positions = [], []
    for s in segments:
        for i in range(s.bars):
            bars.append(s.start + i)
            positions.append(i)
    return bars, positions


def _periods(segments) -> list[int]:
    shortest = min(s.bars for s in segments)
    return [p for p in (1, 2, 4) if p <= shortest] or [1]


def drum_pattern(hits: dict[str, np.ndarray], segments, threshold: float = 0.35) -> dict:
    bars, positions = _bars_and_positions(segments)
    periods = _periods(segments)
    results = {}
    for name, values in hits.items():
        rows = [values[b] >= threshold for b in bars]
        results[name] = {p: _vote(rows, positions, p) for p in periods}
    longest = periods[-1]
    best_fit = np.mean([results[n][longest][1] for n in hits])
    period = next(p for p in periods if np.mean([results[n][p][1] for n in hits]) >= best_fit - 0.02)
    out = {"bars": period}
    for name in hits:
        out[name] = [int(i) for i in np.flatnonzero(results[name][period][0])]
    out["confidence"] = round(float(np.mean([results[n][period][1] for n in hits])), 2)
    return out


def pitch_track(signal: np.ndarray, sr: int, fmin: float, fmax: float):
    """Frame times, MIDI pitch (nan when unvoiced or too quiet to be the part)."""
    import librosa

    hop = 128 if sr <= 11_025 else 256
    frame = 1024 if sr <= 11_025 else 2048
    f0, voiced, _ = librosa.pyin(signal, fmin=fmin, fmax=fmax, sr=sr, frame_length=frame, hop_length=hop)
    rms = librosa.feature.rms(y=signal, frame_length=frame, hop_length=hop)[0][: f0.size]
    loud = rms >= 0.2 * (np.percentile(rms, 90) if rms.size else 0.0)
    midi = np.where(voiced & loud, librosa.hz_to_midi(np.nan_to_num(f0, nan=1.0)), np.nan)
    times = librosa.frames_to_time(np.arange(midi.size), sr=sr, hop_length=hop)
    return times, midi


def step_keys(times: np.ndarray, midi: np.ndarray, grid) -> np.ndarray:
    """Per bar and 16th, the key sounding there (-1 for none): (bars, 16). Only the middle of each
    16th counts, so a note's neighbours don't bleed in."""
    out = np.full((grid.bars, STEPS), -1, dtype=int)
    for b in range(grid.bars):
        for s in range(STEPS):
            a, z = grid.sixteenths[b * STEPS + s], grid.sixteenths[b * STEPS + s + 1]
            a, z = a + (z - a) * 0.2, z - (z - a) * 0.2
            sel = midi[(times >= a) & (times < z)]
            if sel.size and np.mean(~np.isnan(sel)) >= 0.5:
                out[b, s] = int(round(float(np.nanmedian(sel))))
    return out


def step_onsets(signal: np.ndarray, sr: int, grid) -> np.ndarray:
    """Per bar and 16th, whether a new note starts there (for repeated notes of the same pitch)."""
    import librosa

    env = librosa.onset.onset_strength(y=signal, sr=sr, hop_length=HOP)
    frame_time = HOP / sr
    out = np.zeros((grid.bars, STEPS))
    for b in range(grid.bars):
        for s in range(STEPS):
            t = grid.step_time(b, s)
            width = (grid.sixteenths[b * STEPS + s + 1] - t) * 0.4
            a = max(0, int((t - width) / frame_time))
            z = max(a + 1, int((t + width) / frame_time) + 1)
            out[b, s] = env[a:z].max() if a < env.size else 0.0
    top = np.percentile(out, 95) if out.size else 0.0
    return out / top if top > 1e-6 else out


def step_dips(signal: np.ndarray, sr: int, grid) -> np.ndarray:
    """Per bar and 16th, whether the part's level dips just before the step and comes back: a
    held pitch played again. A kick on top adds level, so it doesn't look like one."""
    hop = 64
    import librosa

    rms = librosa.feature.rms(y=signal, frame_length=256, hop_length=hop)[0]
    frame = hop / sr
    out = np.zeros((grid.bars, STEPS), dtype=bool)

    def level(a: float, z: float) -> np.ndarray:
        return rms[max(0, int(a / frame)): max(int(a / frame) + 1, int(z / frame))]

    for b in range(grid.bars):
        for s in range(STEPS):
            i = b * STEPS + s
            t = grid.sixteenths[i]
            width = grid.sixteenths[i + 1] - t
            before = level(t - width * 0.8, t - width * 0.4)
            gap = level(t - width * 0.35, t + width * 0.1)
            after = level(t + width * 0.2, t + width * 0.6)
            if before.size and gap.size and after.size:
                held = min(before.mean(), after.mean())
                out[b, s] = held > 1e-4 and gap.min() < 0.6 * held
    return out


def note_pattern(keys: np.ndarray, onsets: np.ndarray, segments, dips: np.ndarray | None = None) -> dict | None:
    """The part's pattern for a section group. `onsets` (bars, 16) are where notes may start;
    `dips`, where a held pitch is played again (by default, an onset on it)."""
    bars, positions = _bars_and_positions(segments)
    rows = [keys[b] for b in bars]
    if not rows or np.mean([np.mean(r >= 0) for r in rows]) < 0.1:
        return None
    periods = _periods(segments)

    def vote(period: int):
        pattern = np.full(period * STEPS, -1, dtype=int)
        for p in range(period):
            chosen = [r for r, pos in zip(rows, positions) if pos % period == p]
            for s in range(STEPS):
                pattern[p * STEPS + s] = Counter(int(r[s]) for r in chosen).most_common(1)[0][0]
        agree = np.mean([np.mean(r == pattern[(pos % period) * STEPS: (pos % period + 1) * STEPS]) for r, pos in zip(rows, positions)])
        return pattern, float(agree)

    results = {p: vote(p) for p in periods}
    best = results[periods[-1]][1]
    period = next(p for p in periods if results[p][1] >= best - 0.05)
    pattern, fit = results[period]
    # Where a new note starts: a change of pitch, or an onset on a held pitch.
    starts = np.zeros(period * STEPS, dtype=bool)
    again = np.zeros(period * STEPS, dtype=bool)
    for p in range(period):
        chosen = [onsets[b] for b, pos in zip(bars, positions) if pos % period == p]
        if chosen:
            starts[p * STEPS: (p + 1) * STEPS] = np.mean(chosen, axis=0) >= 0.5
            replayed = [dips[b] for b, pos in zip(bars, positions) if pos % period == p] if dips is not None else chosen
            again[p * STEPS: (p + 1) * STEPS] = np.mean(replayed, axis=0) >= 0.5
    # Separating the bass from the drums smears it a little earlier: a note that begins just
    # before an onset (out of a rest) really begins on the onset.
    size = pattern.size
    for i in range(size):
        k, prev, nxt = pattern[i], pattern[i - 1], pattern[(i + 1) % size]
        if k >= 0 and prev < 0 and nxt == k and not starts[i] and starts[(i + 1) % size]:
            pattern[i] = -1
    notes = []
    for i, k in enumerate(pattern):
        if k < 0:
            continue
        if notes and pattern[i - 1] == k and not again[i] and notes[-1]["step"] + notes[-1]["length"] == i:
            notes[-1]["length"] += 1
        else:
            notes.append({"step": i, "key": int(np.clip(k, 0, 127)), "length": 1, "velocity": 100})
    # A one-step note a semitone from its neighbour is a slide between them, not a note.
    tidy = []
    for i, n in enumerate(notes):
        nxt = notes[i + 1] if i + 1 < len(notes) else None
        if n["length"] == 1 and nxt and nxt["step"] == n["step"] + 1 and abs(nxt["key"] - n["key"]) <= 1:
            nxt["step"] -= 1
            nxt["length"] += 1
            continue
        if n["length"] == 1 and tidy and tidy[-1]["step"] + tidy[-1]["length"] == n["step"] and abs(tidy[-1]["key"] - n["key"]) <= 1:
            tidy[-1]["length"] += 1
            continue
        tidy.append(n)
    notes = tidy
    voiced = float(np.mean([np.mean(r >= 0) for r in rows]))
    return {"bars": period, "notes": notes, "confidence": round(fit * min(1.0, 2 * voiced), 2)}
