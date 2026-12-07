"""How well does matching find a preset from a sound of it?

Each library preset is rendered again at pitches the library doesn't have, and those renders
are matched as queries: clean, and through the kinds of damage a real clip has. Needs surgepy.

    python -m sound_match.evaluate                 # the test set: D3, A3, E4; writes results
    python -m sound_match.evaluate --tune          # tune the group weights on the dev set (F#3)

Rendered queries and their features are cached in renders/eval, so a second run takes seconds.
"""
from __future__ import annotations

import argparse
import itertools
import json
from collections import Counter
from dataclasses import dataclass
from pathlib import Path

import numpy as np

from .build_set import DEFAULT_PATCHES
from .features import FEATURE_VERSION, GROUPS
from .library import DEFAULT_OUT, Library, load
from .match import DEFAULT_WEIGHTS, BadAudio, Matcher, describe
from .render import SAMPLE_RATE, render_note, trim_and_normalise

TEST_NOTES = (50, 57, 64)  # D3, A3, E4: between the library's C2-C5
DEV_NOTES = (54,)  # F#3: for tuning only
CACHE = Path(__file__).resolve().parent.parent / "renders" / "eval"


def _quieter(a, sr, rng):
    return a * 10 ** (-10 / 20)


def _noise(a, sr, rng):
    rms = np.sqrt(np.mean(a**2))
    return a + rng.standard_normal(a.shape).astype(np.float32) * rms * 10 ** (-20 / 20)


def _room(a, sr, rng):
    """A small room: an exponentially decaying noise tail (RT60 0.4 s), different per channel,
    mixed 6 dB under the dry sound."""
    from scipy.signal import fftconvolve

    t = np.arange(int(0.5 * sr)) / sr
    out = []
    for ch in a:
        ir = rng.standard_normal(t.size) * np.exp(-6.9 * t / 0.4)
        ir /= np.sqrt(np.sum(ir**2))
        wet = fftconvolve(ch, ir)[: ch.size]
        out.append(ch + 0.5 * wet)
    return np.array(out, dtype=np.float32)


def _dull(a, sr, rng):
    from scipy.signal import butter, sosfilt

    sos = butter(6, 6000, btype="low", fs=sr, output="sos")
    return sosfilt(sos, a, axis=1).astype(np.float32)


def _cut(a, sr, rng):
    return a[:, : sr]


CONDITIONS = {
    "clean": lambda a, sr, rng: a,
    "10 dB quieter": _quieter,
    "noise at 20 dB SNR": _noise,
    "small room": _room,
    "6 kHz low-pass": _dull,
    "cut to 1 s": _cut,
}


@dataclass
class Query:
    preset: int  # index in the library
    note: int  # sounding note asked for
    condition: str
    sounding_note: int | None  # as measured from the clip
    candidates: list | None  # what describe() gives; None if the clip couldn't be matched


def render_queries(lib: Library, notes, patches_dir: Path = DEFAULT_PATCHES, cache: Path = CACHE, log=print) -> list[Query]:
    """Queries for every preset, note and condition; cached on disk."""
    cache.mkdir(parents=True, exist_ok=True)
    cache_file = cache / f"queries-{'-'.join(map(str, notes))}.npz"
    meta_file = cache_file.with_suffix(".json")
    if cache_file.exists() and meta_file.exists():
        meta = json.loads(meta_file.read_text())
        if meta["presets"] == [p.id for p in lib.presets] and meta["conditions"] == list(CONDITIONS) and meta.get("featureVersion") == FEATURE_VERSION:
            feats = np.load(cache_file)["features"]
            return [
                Query(q["preset"], q["note"], q["condition"], q["sounding_note"], [(p, feats[i, k]) for k, p in enumerate(q["pitches"])] if q["ok"] else None)
                for i, q in enumerate(meta["queries"])
            ]

    queries: list[Query] = []
    for p, preset in enumerate(lib.presets):
        log(f"  {preset.id}")
        for note in notes:
            raw = render_note(patches_dir / preset.id, note - preset.transpose)
            audio, *_ = trim_and_normalise(raw)
            rng = np.random.default_rng(p * 1000 + note)
            for name, damage in CONDITIONS.items():
                try:
                    clip, candidates = describe(damage(audio, SAMPLE_RATE, rng), SAMPLE_RATE)
                    queries.append(Query(p, note, name, clip.sounding_note, candidates))
                except BadAudio:
                    queries.append(Query(p, note, name, None, None))
    n = len(GROUPS)
    stored = np.zeros((len(queries), 3, n))
    for i, q in enumerate(queries):
        for k, (_, f) in enumerate(q.candidates or []):
            stored[i, k] = f
    np.savez_compressed(cache_file, features=stored)
    meta_file.write_text(json.dumps({
        "presets": [p.id for p in lib.presets],
        "featureVersion": FEATURE_VERSION,
        "conditions": list(CONDITIONS),
        "queries": [{"preset": q.preset, "note": q.note, "condition": q.condition, "sounding_note": q.sounding_note,
                     "ok": q.candidates is not None, "pitches": [p for p, _ in q.candidates or []]} for q in queries],
    }))
    return queries


def score(matcher: Matcher, queries: list[Query]) -> dict:
    """Top-1 and top-5 per condition, plus the presets most often mistaken for each other."""
    by_condition: dict[str, list[int]] = {}
    confusions: Counter = Counter()
    for q in queries:
        if q.candidates is None:
            rank = 10**6
        else:
            d = matcher.distances(q.candidates)
            rank = int(np.sum(d < d[q.preset]))
            if rank > 0 and q.condition == "clean":
                confusions[(q.preset, int(np.argmin(d)))] += 1
        by_condition.setdefault(q.condition, []).append(rank)
    table = {c: {"top1": float(np.mean(np.array(r) < 1)), "top5": float(np.mean(np.array(r) < 5)), "n": len(r)} for c, r in by_condition.items()}
    names = [p.id for p in matcher.presets]
    return {"conditions": table, "confusions": [(names[a], names[b], n) for (a, b), n in confusions.most_common(8)]}


def objective(result: dict) -> float:
    """For tuning: clean top-5 counts most, then robustness, then top-1."""
    t = result["conditions"]
    robust = np.mean([v["top5"] for c, v in t.items() if c != "clean"])
    return 2 * t["clean"]["top5"] + robust + 0.5 * t["clean"]["top1"]


def tune(lib: Library, queries: list[Query], log=print) -> dict[str, float]:
    """Coordinate search over group weights, a few passes, on the dev set."""
    groups = list(dict.fromkeys(GROUPS))
    weights = {g: 1.0 for g in groups}
    best = objective(score(Matcher(lib, weights), queries))
    log(f"  all 1.0: {best:.3f}")
    for _ in range(3):
        improved = False
        for g, v in itertools.product(groups, (0.0, 0.5, 1.0, 1.5, 2.0, 3.0)):
            trial = dict(weights, **{g: v})
            value = objective(score(Matcher(lib, trial), queries))
            if value > best + 1e-9:
                best, weights, improved = value, trial, True
                log(f"  {g}={v}: {best:.3f}")
        if not improved:
            break
    return weights


def report(result: dict) -> str:
    lines = ["| Query | Top 1 | Top 5 |", "| --- | --- | --- |"]
    for c, v in result["conditions"].items():
        lines.append(f"| {c} | {v['top1']:.0%} | {v['top5']:.0%} |")
    lines.append("")
    lines.append("Most often confused (clean; query preset → top match, times):")
    for a, b, n in result["confusions"]:
        lines.append(f"- {a} → {b} ({n})")
    return "\n".join(lines)


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--library", type=Path, default=DEFAULT_OUT)
    ap.add_argument("--patches", type=Path, default=DEFAULT_PATCHES)
    ap.add_argument("--tune", action="store_true", help="tune group weights on the dev set (F#3)")
    ap.add_argument("--out", type=Path, default=CACHE / "results.json")
    args = ap.parse_args()

    lib = load(args.library)
    if args.tune:
        print("Dev set (F#3):")
        queries = render_queries(lib, DEV_NOTES, args.patches)
        weights = tune(lib, queries)
        print("Weights:", json.dumps(weights))
        print(report(score(Matcher(lib, weights), queries)))
        return

    print("Test set (D3, A3, E4):")
    queries = render_queries(lib, TEST_NOTES, args.patches)
    result = score(Matcher(lib), queries)
    result["weights"] = DEFAULT_WEIGHTS
    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_text(json.dumps(result, indent=1))
    print(report(result))


if __name__ == "__main__":
    main()
