"""Choosing presets and working out how each one is transposed."""
from __future__ import annotations

from pathlib import Path

# 50 presets, weighted toward the categories a live set leans on.
CATEGORY_QUOTAS: dict[str, int] = {
    "Basses": 8,
    "Leads": 8,
    "Pads": 7,
    "Plucks": 7,
    "Polysynths": 6,
    "Keys": 5,
    "Brass": 3,
    "Winds": 2,
    "FX": 2,
    "Percussion": 2,
}
# Left out: Templates (blank starting points), Tutorials, MPE, Vocoder and
# Audio In patches (need an input signal), Sequences and Splits (a single
# held note doesn't show what they do), Chords.


def candidates(patches_dir: Path, category: str) -> list[str]:
    """
    Every patch in a category, ordered so the first picks are spread evenly
    through the alphabetical list (a stand-in for variety), followed by the
    rest as replacements for picks that fail checks.
    """
    names = sorted(p.name for p in (patches_dir / category).glob("*.fxp"))
    quota = CATEGORY_QUOTAS[category]
    if len(names) <= quota:
        order = names
    else:
        step = len(names) / quota
        first = [names[int(i * step + step / 2)] for i in range(quota)]
        order = first + [n for n in names if n not in first]
    return [f"{category}/{n}" for n in order]


def transpose_semitones(patch_path: Path) -> int:
    """
    How far the patch shifts the note you play, from its scene octave
    settings (e.g. -12 for a bass set an octave down). Oscillator-level
    octave settings are ignored: they usually add layers, not shift the whole sound.
    """
    import surgepy  # built from source by setup.sh

    synth = surgepy.createSurge(48_000)
    if not synth.loadPatch(str(patch_path)):
        raise RuntimeError(f"Surge could not load {patch_path}")
    patch = synth.getPatch()
    octaves = [int(float(synth.getParamDisplay(scene["octave"]))) for scene in patch["scene"]]
    mode = synth.getParamDisplay(patch["scenemode"])
    if mode == "Single":
        active = int(float(synth.getParamDisplay(patch["scene_active"])))
        octave = octaves[active]
    else:
        # Both scenes can sound; the lower one sets the pitch you hear.
        octave = min(octaves)
    return 12 * octave
