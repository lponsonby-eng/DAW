"""
Step 2: render the 50-preset set.

Each preset is played so that it *sounds* at C2, C3, C4 and C5, whatever its
transposition (step 1 found presets an octave or two down rendering
sub-audibly at fixed notes). A preset that renders silent, too short, or
unpitched (outside FX and Percussion) is swapped for the next candidate in its
category, and the manifest says why.
"""
from __future__ import annotations

import argparse
import json
from dataclasses import asdict
from pathlib import Path

from sound_match.presets import CATEGORY_QUOTAS, candidates, transpose_semitones
from sound_match.render import SAMPLE_RATE, Render, render_preset

SOUNDING_NOTES = (36, 48, 60, 72)  # C2, C3, C4, C5
MIN_SECONDS = 0.3
UNPITCHED_OK = {"FX", "Percussion"}
DEFAULT_PATCHES = Path(__file__).resolve().parent.parent / "vendor/surge/resources/data/patches_factory"


def played_notes(transpose: int, sounding=SOUNDING_NOTES) -> list[int]:
    """The notes to play so the preset sounds at `sounding`, kept inside MIDI's range."""
    return [min(127, max(0, n - transpose)) for n in sounding]


def problem(renders: list[Render], category: str) -> str | None:
    """Why a preset can't go in the set, or None if it can."""
    for r in renders:
        if r.silent:
            return f"silent at note {r.note}"
        if r.seconds < MIN_SECONDS:
            return f"only {r.seconds} s long at note {r.note}"
    if category not in UNPITCHED_OK:
        unpitched = sum(r.f0_hz is None for r in renders)
        if unpitched * 2 >= len(renders):
            return f"no clear pitch in {unpitched} of {len(renders)} renders"
    return None


def pitch_warning(renders: list[Render], transpose: int) -> str | None:
    """Renders whose measured pitch class is off the expected one by more than a semitone.
    Not a reason to drop a preset (detuned layers, fifths), but worth knowing."""
    off = []
    for r in renders:
        if r.sounding_note is None:
            continue
        diff = (r.sounding_note - (r.note + transpose)) % 12
        if min(diff, 12 - diff) > 1:
            off.append(f"note {r.note} sounds as {r.sounding_note}")
    return "; ".join(off) or None


def build(patches_dir: Path, out_dir: Path, quotas: dict[str, int] = CATEGORY_QUOTAS, log=print) -> dict:
    out_dir.mkdir(parents=True, exist_ok=True)
    presets, rejected = [], []
    for category, quota in quotas.items():
        picked = 0
        for patch in candidates(patches_dir, category):
            if picked == quota:
                break
            try:
                transpose = transpose_semitones(patches_dir / patch)
                renders = render_preset(patches_dir, patch, out_dir, notes=played_notes(transpose))
            except Exception as err:  # noqa: BLE001 - a preset Surge can't load is just skipped
                rejected.append({"patch": patch, "reason": f"{type(err).__name__}: {err}"})
                log(f"skip {patch}: {err}")
                continue
            why = problem(renders, category)
            if why:
                for r in renders:
                    (out_dir / r.file).unlink(missing_ok=True)
                rejected.append({"patch": patch, "reason": why})
                log(f"skip {patch}: {why}")
                continue
            picked += 1
            entry = {
                "patch": patch,
                "category": category,
                "name": Path(patch).stem,
                "transpose": transpose,
                "renders": [asdict(r) | {"target_note": r.note + transpose} for r in renders],
            }
            if warning := pitch_warning(renders, transpose):
                entry["pitch_warning"] = warning
            presets.append(entry)
            log(f"ok   {patch} (transpose {transpose:+})" + (f"  [{warning}]" if warning else ""))
        if picked < quota:
            log(f"only {picked} of {quota} {category} presets passed")
    import surgepy

    return {
        "surge_version": surgepy.getVersion(),
        "sample_rate": SAMPLE_RATE,
        "sounding_notes": list(SOUNDING_NOTES),
        "presets": presets,
        "rejected": rejected,
    }


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--patches", type=Path, default=DEFAULT_PATCHES, help="Surge patches_factory folder")
    parser.add_argument("--out", type=Path, required=True, help="folder for the WAVs and manifest.json")
    args = parser.parse_args()
    manifest = build(args.patches, args.out)
    (args.out / "manifest.json").write_text(json.dumps(manifest, indent=2))
    print(f"{len(manifest['presets'])} presets, {len(manifest['rejected'])} skipped")


if __name__ == "__main__":
    main()
