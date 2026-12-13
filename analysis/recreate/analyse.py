"""Takes a song apart into what the app needs to rebuild it (docs/phase14-recreate.md).

    python -m recreate.analyse song.wav --out folder [--stems]

writes folder/analysis.json and folder/slices/*.wav, and prints a summary.
"""
from __future__ import annotations

import argparse
import json
import os
import sys
from pathlib import Path

import numpy as np

from . import grid as grid_mod
from . import harmony, parts, stems, structure

FORMAT = "livedaw-song-analysis"
VERSION = 1
ANALYSER = 1  # bump when results change, so cached analyses are redone
SR = 22_050
MAX_SECONDS = 15 * 60


class AnalysisError(Exception):
    pass


def _load(path: Path, sr: int) -> np.ndarray:
    import librosa

    try:
        y, _ = librosa.load(str(path), sr=sr, mono=True, duration=MAX_SECONDS)
    except Exception as err:  # noqa: BLE001 - any decoder failure means the same to the musician
        raise AnalysisError(f"couldn't read {path.name}: {err}") from err
    if y.size < sr * 4:
        raise AnalysisError(f"{path.name} is too short to take apart")
    return y


def _lowpass(y: np.ndarray, sr: int, hz: float) -> np.ndarray:
    from scipy.signal import butter, sosfiltfilt

    return sosfiltfilt(butter(6, hz, btype="low", fs=sr, output="sos"), y)


def _slice(source: Path, start: float, seconds: float, dest: Path) -> None:
    import soundfile as sf

    with sf.SoundFile(str(source)) as f:
        sr = f.samplerate
        f.seek(min(int(round(start * sr)), f.frames))
        data = f.read(int(round(seconds * sr)), dtype="float32", always_2d=True)
        frames = int(round(seconds * sr))
        if data.shape[0] < frames:
            data = np.vstack([data, np.zeros((frames - data.shape[0], data.shape[1]), dtype="float32")])
    dest.parent.mkdir(parents=True, exist_ok=True)
    sf.write(str(dest), data, sr, subtype="PCM_24")


def _readable_by_soundfile(path: Path) -> bool:
    import soundfile as sf

    try:
        sf.info(str(path))
        return True
    except Exception:  # noqa: BLE001
        return False


def cached(out: Path, want_stems: bool) -> dict | None:
    try:
        data = json.loads((out / "analysis.json").read_text(encoding="utf-8"))
    except (OSError, ValueError):
        return None
    if data.get("format") != FORMAT or data.get("version") != VERSION or data.get("analyser") != ANALYSER:
        return None
    if want_stems and not data.get("stems") and stems.available():
        return None
    return data


def analyse(path: Path, out: Path, want_stems: bool = False) -> dict:
    """Analyses (or reuses the cached analysis of) a song; returns what analysis.json holds."""
    path = Path(path)
    out = Path(out)
    if (hit := cached(out, want_stems)) is not None:
        return hit
    notes: list[str] = []
    y = _load(path, SR)
    try:
        grid = grid_mod.find_grid(y, SR)
    except ValueError as err:
        raise AnalysisError(f"couldn't find the beat: {err}") from err

    stem_files: dict[str, Path] = {}
    if want_stems:
        if stems.available():
            try:
                stem_files = stems.separate(path, out / "stems")
            except RuntimeError as err:
                notes.append(f"No stems: {err}")
        else:
            notes.append("No stems: Demucs isn't installed (pip install -r requirements-stems.txt adds it).")

    # Silence or a fade after the music isn't a section.
    loud = structure.bar_loudness(y, SR, grid)
    while grid.bars > 2 and loud[grid.bars - 1] < 0.1 * float(np.median(loud)):
        grid.bars -= 1
    chroma = harmony.bar_chroma(y, SR, grid)
    features = structure.bar_features(y, SR, grid, chroma)
    loudness = structure.bar_loudness(y, SR, grid)
    segments = structure.segment(features)
    groups = structure.group(features, segments, loudness)

    import librosa

    def stem(name: str, sr: int) -> np.ndarray | None:
        if name not in stem_files:
            return None
        s, _ = librosa.load(str(stem_files[name]), sr=sr, mono=True, duration=MAX_SECONDS)
        return s

    drums = stem("drums", SR)
    if drums is None:
        drums = y
    hits = parts.drum_hits(drums, SR, grid)

    bass_sr = 11_025
    bass = stem("bass", bass_sr)
    if bass is None:
        # Without stems, the harmonic part keeps the kick out of the bass's pitch.
        harmonic = librosa.effects.harmonic(y, margin=2.0)
        bass = librosa.resample(_lowpass(harmonic, SR, 250), orig_sr=SR, target_sr=bass_sr)
    times, midi = parts.pitch_track(bass, bass_sr, fmin=librosa.note_to_hz("E1"), fmax=librosa.note_to_hz("G3"))
    bass_keys = parts.step_keys(times, midi, grid)
    bass_dips = parts.step_dips(bass, bass_sr, grid)
    bass_onsets = parts.step_onsets(stem("bass", bass_sr) if "bass" in stem_files else _lowpass(y, SR, 250), bass_sr if "bass" in stem_files else SR, grid)

    riff_keys = riff_onsets = None
    other = stem("other", SR)
    if other is not None:
        times, midi = parts.pitch_track(other, SR, fmin=librosa.note_to_hz("C3"), fmax=librosa.note_to_hz("C6"))
        riff_keys = parts.step_keys(times, midi, grid)
        riff_onsets = parts.step_onsets(other, SR, grid)

    seconds_per_bar = 4 * 60.0 / grid.bpm
    can_slice = _readable_by_soundfile(path)
    if not can_slice:
        notes.append("No audio slices: the song's format can't be cut here (use WAV, AIFF or FLAC).")
    group_out = []
    for g in groups:
        first = g.segments[0]
        entry = {
            "id": g.id,
            "name": g.name,
            "bars": g.bars,
            "drums": parts.drum_pattern({k: v for k, v in hits.items()}, g.segments),
            "bass": parts.note_pattern(bass_keys, bass_onsets, g.segments, bass_dips),
            "riff": parts.note_pattern(riff_keys, riff_onsets, g.segments) if riff_keys is not None else None,
            "audio": {},
        }
        if can_slice:
            start = grid.bar_start(first.start)
            _slice(path, start, g.bars * seconds_per_bar, out / "slices" / f"{g.id}.wav")
            entry["audio"]["original"] = f"slices/{g.id}.wav"
            for name, file in stem_files.items():
                _slice(file, start, g.bars * seconds_per_bar, out / "slices" / f"{g.id}-{name}.wav")
                entry["audio"][name] = f"slices/{g.id}-{name}.wav"
        group_out.append(entry)

    result = {
        "format": FORMAT,
        "version": VERSION,
        "analyser": ANALYSER,
        "source": path.name,
        "duration": round(y.size / SR, 2),
        "tempo": grid.bpm,
        "firstDownbeat": round(float(grid.beats[0]), 3),
        "bars": grid.bars,
        "key": harmony.key(chroma),
        "chords": harmony.chords(chroma),
        "stems": bool(stem_files),
        "sections": [{"group": groups[s.group].id, "start": s.start, "bars": s.bars} for s in segments],
        "groups": group_out,
        "notes": notes,
    }
    out.mkdir(parents=True, exist_ok=True)
    tmp = out / "analysis.json.tmp"
    tmp.write_text(json.dumps(result, indent=1), encoding="utf-8")
    os.replace(tmp, out / "analysis.json")
    return result


def summary(result: dict) -> str:
    order = " ".join(next(g["name"] for g in result["groups"] if g["id"] == s["group"]) for s in result["sections"])
    return (f"{result['source']}: {result['tempo']} BPM, {result['key'] or 'no clear key'}, {result['bars']} bars\n"
            f"Sections: {order}")


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(prog="recreate.analyse", description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("song", type=Path)
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--stems", action="store_true", help="split stems with Demucs first, if installed")
    args = parser.parse_args(argv)
    try:
        print(summary(analyse(args.song, args.out, args.stems)))
    except AnalysisError as err:
        print(err, file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
