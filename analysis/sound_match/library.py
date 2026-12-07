"""
The sound library: every preset's features, as the app's analysis sidecar reads them.

Built offline from a step-2 render set (`python -m sound_match.library`), and
written to /library in the song-file style: fixed layout, strict loading, and
errors that name the field.
"""
from __future__ import annotations

import argparse
import json
import math
import re
from dataclasses import dataclass, field
from pathlib import Path

import numpy as np

from sound_match.audio import read_audio
from sound_match.features import FEATURE_NAMES, FEATURE_VERSION, GROUPS, features

FORMAT = "livedaw-sound-library"
VERSION = 1
DEFAULT_OUT = Path(__file__).resolve().parents[2] / "library" / "surge-xt-factory.json"


@dataclass
class LibraryRender:
    played_note: int
    sounding_note: int  # the pitch you hear, as a MIDI note
    features: np.ndarray


@dataclass
class Preset:
    id: str  # path inside Surge's patches_factory folder
    name: str
    category: str
    transpose: int
    renders: list[LibraryRender] = field(default_factory=list)


@dataclass
class Library:
    synth: str
    surge_version: str
    feature_version: int
    feature_names: list[str]
    mean: np.ndarray
    std: np.ndarray
    presets: list[Preset]


class LibraryError(ValueError):
    pass


def sounding_note(render: dict) -> int:
    """The measured pitch when it's within a fifth of the expected one (pitch detection can be
    an octave out on pads); otherwise the pitch the transposition says."""
    target = render["target_note"]
    measured = render.get("sounding_note")
    if measured is not None and abs(measured - target) <= 7:
        return int(measured)
    return int(target)


def build(manifest_path: Path, log=print) -> Library:
    manifest = json.loads(manifest_path.read_text())
    folder = manifest_path.parent
    presets = []
    for p in manifest["presets"]:
        preset = Preset(id=p["patch"], name=p["name"], category=p["category"], transpose=p["transpose"])
        for r in p["renders"]:
            audio, sr = read_audio(folder / r["file"])
            preset.renders.append(LibraryRender(r["note"], sounding_note(r), features(audio, sr, r["f0_hz"])))
        presets.append(preset)
        log(f"{preset.id}: {len(preset.renders)} renders")
    all_features = np.stack([r.features for p in presets for r in p.renders])
    std = all_features.std(axis=0)
    return Library(
        synth="Surge XT",
        surge_version=manifest["surge_version"],
        feature_version=FEATURE_VERSION,
        feature_names=list(FEATURE_NAMES),
        mean=all_features.mean(axis=0),
        std=np.where(std > 1e-9, std, 1.0),  # a feature that never varies doesn't count
        presets=presets,
    )


def _round(values: np.ndarray) -> list[float]:
    return [float(f"{v:.5g}") for v in values]


def to_json(lib: Library) -> str:
    data = {
        "format": FORMAT,
        "version": VERSION,
        "synth": lib.synth,
        "surgeVersion": lib.surge_version,
        "featureVersion": lib.feature_version,
        "featureNames": lib.feature_names,
        "scale": {"mean": _round(lib.mean), "std": _round(lib.std)},
        "presets": [
            {
                "id": p.id,
                "name": p.name,
                "category": p.category,
                "transpose": p.transpose,
                "renders": [
                    {"playedNote": r.played_note, "soundingNote": r.sounding_note, "features": _round(r.features)}
                    for r in p.renders
                ],
            }
            for p in lib.presets
        ],
    }
    # Lists of numbers and names on one line each keep the file short and its diffs readable.
    text = json.dumps(data, indent=1)
    text = re.sub(r"\[\s*\n([^\[\]{}]*?)\n\s*\]", lambda m: "[" + ", ".join(x.strip().rstrip(",") for x in m.group(1).split("\n")) + "]", text)
    return text + "\n"


def _get(obj, key: str, kind, where: str):
    if not isinstance(obj, dict) or key not in obj:
        raise LibraryError(f"{where}{key} is missing")
    value = obj[key]
    ok = isinstance(value, kind) and not (kind in (int, (int, float)) and isinstance(value, bool))
    if not ok:
        raise LibraryError(f"{where}{key} has the wrong type")
    return value


def _vector(values, n: int, where: str) -> np.ndarray:
    if not isinstance(values, list) or len(values) != n:
        raise LibraryError(f"{where} must be a list of {n} numbers")
    if not all(isinstance(v, (int, float)) and not isinstance(v, bool) and math.isfinite(v) for v in values):
        raise LibraryError(f"{where} must hold only finite numbers")
    return np.asarray(values, dtype=np.float64)


def from_json(text: str) -> Library:
    try:
        data = json.loads(text)
    except json.JSONDecodeError as err:
        raise LibraryError(f"not JSON: {err}") from err
    if _get(data, "format", str, "") != FORMAT:
        raise LibraryError(f"format must be {FORMAT!r}")
    if _get(data, "version", int, "") != VERSION:
        raise LibraryError(f"version {data['version']} isn't supported (this sidecar reads version {VERSION})")
    feature_version = _get(data, "featureVersion", int, "")
    names = _get(data, "featureNames", list, "")
    if feature_version != FEATURE_VERSION or names != FEATURE_NAMES:
        raise LibraryError(f"the library was built with feature version {feature_version}; this sidecar computes "
                           f"version {FEATURE_VERSION}. Rebuild it with python -m sound_match.library")
    n = len(names)
    scale = _get(data, "scale", dict, "")
    mean = _vector(scale.get("mean"), n, "scale.mean")
    std = _vector(scale.get("std"), n, "scale.std")
    if np.any(std <= 0):
        raise LibraryError("scale.std must be above 0")
    presets = []
    seen = set()
    for i, p in enumerate(_get(data, "presets", list, "")):
        where = f"presets[{i}]."
        pid = _get(p, "id", str, where)
        if pid in seen:
            raise LibraryError(f"{where}id {pid!r} appears twice")
        seen.add(pid)
        preset = Preset(pid, _get(p, "name", str, where), _get(p, "category", str, where), _get(p, "transpose", int, where))
        renders = _get(p, "renders", list, where)
        if not renders:
            raise LibraryError(f"{where}renders must not be empty")
        for j, r in enumerate(renders):
            rw = f"{where}renders[{j}]."
            preset.renders.append(LibraryRender(
                _get(r, "playedNote", int, rw),
                _get(r, "soundingNote", int, rw),
                _vector(r.get("features"), n, f"{rw}features"),
            ))
        presets.append(preset)
    if not presets:
        raise LibraryError("presets must not be empty")
    return Library(_get(data, "synth", str, ""), _get(data, "surgeVersion", str, ""), feature_version, names, mean, std, presets)


def load(path: str | Path) -> Library:
    return from_json(Path(path).read_text(encoding="utf-8"))


def group_weights(weights: dict[str, float] | None = None) -> np.ndarray:
    """Per-feature weights that give each group the same say, however many numbers it has."""
    counts = {g: GROUPS.count(g) for g in set(GROUPS)}
    w = weights or {}
    return np.array([w.get(g, 1.0) / math.sqrt(counts[g]) for g in GROUPS])


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("manifest", type=Path, help="a step-2 manifest.json, e.g. renders/set50/manifest.json")
    parser.add_argument("--out", type=Path, default=DEFAULT_OUT)
    args = parser.parse_args()
    lib = build(args.manifest)
    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_text(to_json(lib), encoding="utf-8")
    from_json(args.out.read_text(encoding="utf-8"))  # it must load back
    print(f"{args.out}: {len(lib.presets)} presets, {sum(len(p.renders) for p in lib.presets)} renders")


if __name__ == "__main__":
    main()
