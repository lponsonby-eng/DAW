"""
Render Surge XT presets to audio, headless, through surgepy.

Each preset is played as one held note at several pitches. Every render
uses a fresh synth so reverb and delay tails never leak between renders.
"""
from __future__ import annotations

import argparse
import json
import wave
from dataclasses import asdict, dataclass
from pathlib import Path

import librosa
import numpy as np

SAMPLE_RATE = 48_000
# C2, C3, C4, C5: covers bass to lead registers.
DEFAULT_NOTES = (36, 48, 60, 72)
VELOCITY = 100
PRE_ROLL_S = 0.1  # let the patch settle before the note
HOLD_S = 1.0
TAIL_S = 1.5  # release and effect tails
SILENCE_DB = -60.0
TARGET_RMS_DB = -20.0
PEAK_CEILING_DB = -1.0


@dataclass
class Render:
    patch: str  # path relative to the patches folder, e.g. "Basses/Bass 1.fxp"
    note: int
    file: str  # wav path relative to the output folder
    seconds: float
    peak_db: float  # before normalisation
    rms_db: float  # before normalisation
    gain_db: float  # applied by normalisation
    f0_hz: float | None  # estimated pitch of the render
    # The pitch you hear, as a MIDI note. Differs from `note` when the patch
    # transposes (e.g. many basses sit an octave down). None if unpitched.
    sounding_note: int | None
    silent: bool


def db(x: float) -> float:
    return 20 * np.log10(max(x, 1e-12))


def midi_to_hz(note: int) -> float:
    return 440.0 * 2 ** ((note - 69) / 12)


def hz_to_midi(hz: float) -> int:
    return int(round(69 + 12 * np.log2(hz / 440.0)))


def render_note(patch_path: Path, note: int, sample_rate: int = SAMPLE_RATE) -> np.ndarray:
    """Render one held note; returns stereo float32 audio, shape (2, n)."""
    if not patch_path.is_file():
        raise FileNotFoundError(patch_path)
    import surgepy  # built from source by setup.sh; imported here so the rest of this module works without it

    synth = surgepy.createSurge(sample_rate)
    if not synth.loadPatch(str(patch_path)):
        raise RuntimeError(f"Surge could not load {patch_path}")
    block = synth.getBlockSize()

    def blocks(seconds: float) -> int:
        return int(np.ceil(seconds * sample_rate / block))

    pre = synth.createMultiBlock(blocks(PRE_ROLL_S))
    synth.processMultiBlock(pre)  # discarded

    hold = synth.createMultiBlock(blocks(HOLD_S))
    tail = synth.createMultiBlock(blocks(TAIL_S))
    synth.playNote(0, note, VELOCITY, 0)
    synth.processMultiBlock(hold)
    synth.releaseNote(0, note, 0)
    synth.processMultiBlock(tail)
    return np.concatenate([hold, tail], axis=1).astype(np.float32)


def trim_and_normalise(audio: np.ndarray) -> tuple[np.ndarray, float, float, float]:
    """Trim silence at both ends and set RMS loudness. Returns audio, peak, rms, gain (dB)."""
    mono = audio.mean(axis=0)
    loud = np.flatnonzero(np.abs(mono) > 10 ** (SILENCE_DB / 20))
    if loud.size == 0:
        return audio, -np.inf, -np.inf, 0.0
    audio = audio[:, loud[0] : loud[-1] + 1]
    peak = float(np.abs(audio).max())
    rms = float(np.sqrt(np.mean(audio**2)))
    gain_db = TARGET_RMS_DB - db(rms)
    gain_db = min(gain_db, PEAK_CEILING_DB - db(peak))  # never clip
    return audio * 10 ** (gain_db / 20), db(peak), db(rms), gain_db


def estimate_f0(mono: np.ndarray, sample_rate: int, resolution: float = 0.1) -> float | None:
    """Median pitch of the held part of a note (pYIN), or None if unpitched.
    resolution: pitch steps in semitones; 0.5 is about 100 times quicker and plenty to name the note."""
    seg = mono[int(0.1 * sample_rate) : int(HOLD_S * sample_rate)]
    if seg.size < sample_rate // 4 or np.abs(seg).max() < 1e-4:
        return None
    f0, voiced, _ = librosa.pyin(
        seg, fmin=25.0, fmax=2100.0, sr=sample_rate, frame_length=8192, hop_length=1024, resolution=resolution
    )
    pitched = f0[voiced & np.isfinite(f0)]
    # Require most frames to agree that the note is pitched.
    if pitched.size < 0.5 * f0.size:
        return None
    median = float(np.median(pitched))
    # pYIN pins sub-audible notes to its floor; treat those as unknown.
    return None if median < 27.0 else median


def write_wav(path: Path, audio: np.ndarray, sample_rate: int) -> None:
    pcm = (np.clip(audio, -1, 1) * 32767).astype("<i2").T.copy()
    with wave.open(str(path), "wb") as w:
        w.setnchannels(audio.shape[0])
        w.setsampwidth(2)
        w.setframerate(sample_rate)
        w.writeframes(pcm.tobytes())


def safe_name(patch: str) -> str:
    return "".join(c if c.isalnum() else "_" for c in Path(patch).with_suffix("").as_posix()).strip("_")


def render_preset(patches_dir: Path, patch: str, out_dir: Path, notes=DEFAULT_NOTES) -> list[Render]:
    results = []
    for note in notes:
        raw = render_note(patches_dir / patch, note)
        audio, peak_db, rms_db, gain_db = trim_and_normalise(raw)
        file = f"{safe_name(patch)}__{note}.wav"
        write_wav(out_dir / file, audio, SAMPLE_RATE)
        f0 = estimate_f0(audio.mean(axis=0), SAMPLE_RATE)
        results.append(
            Render(
                patch=patch,
                note=note,
                file=file,
                seconds=round(audio.shape[1] / SAMPLE_RATE, 3),
                peak_db=round(peak_db, 1),
                rms_db=round(rms_db, 1),
                gain_db=round(gain_db, 1),
                f0_hz=None if f0 is None else round(f0, 1),
                sounding_note=None if f0 is None else hz_to_midi(f0),
                silent=not np.isfinite(peak_db),
            )
        )
    return results


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--patches",
        type=Path,
        default=Path(__file__).resolve().parent.parent / "vendor/surge/resources/data/patches_factory",
        help="Surge patches_factory folder (default: the copy setup.sh fetches)",
    )
    parser.add_argument("--out", type=Path, required=True, help="Output folder for wavs and manifest.json")
    parser.add_argument("patch", nargs="+", help='Patch paths relative to --patches, e.g. "Basses/Bass 1.fxp"')
    args = parser.parse_args()

    args.out.mkdir(parents=True, exist_ok=True)
    renders = [r for patch in args.patch for r in render_preset(args.patches, patch, args.out)]
    import surgepy

    manifest = {
        "surge_version": surgepy.getVersion(),
        "sample_rate": SAMPLE_RATE,
        "velocity": VELOCITY,
        "hold_s": HOLD_S,
        "tail_s": TAIL_S,
        "target_rms_db": TARGET_RMS_DB,
        "renders": [asdict(r) for r in renders],
    }
    (args.out / "manifest.json").write_text(json.dumps(manifest, indent=2))
    for r in renders:
        expected = midi_to_hz(r.note)
        print(f"{r.patch} note {r.note} ({expected:.1f} Hz): f0 {r.f0_hz} Hz = note {r.sounding_note}, {r.seconds}s, peak {r.peak_db} dB, gain {r.gain_db:+} dB")


if __name__ == "__main__":
    main()
