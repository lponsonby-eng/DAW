"""Scans sample folders into an index file the app searches (docs/phase13-samples.md).

    python -m sample_index.scan --index sample-index.json "D:/Samples" "C:/Users/me/Splice"

Rescans are quick: a file whose size and modification time haven't changed keeps its entry.
Unreadable files are listed under "skipped" with the reason; they never stop a scan.
"""
from __future__ import annotations

import argparse
import json
import os
import sys
import time
from pathlib import Path
from typing import Any, Callable

import numpy as np

from . import names, sound

FORMAT = "livedaw-sample-index"
VERSION = 1
INDEXER = 2  # bump when what's worked out changes: entries from an older indexer are analysed again
EXTENSIONS = {".wav", ".aif", ".aiff", ".flac"}
MAX_SECONDS = 120.0  # longer files are songs or stems, not samples
TONAL = {"bass", "chord", "lead", "vocal"}


def read(path: Path) -> tuple[np.ndarray, int]:
    """Mono float32 audio and its rate."""
    import soundfile

    data, sr = soundfile.read(str(path), dtype="float32", always_2d=True)
    return data.mean(axis=1), int(sr)


def describe(path: Path, root: Path) -> dict[str, Any]:
    """One sample's index entry. Raises on an unreadable file."""
    import soundfile

    info = soundfile.info(str(path))
    seconds = info.frames / info.samplerate if info.samplerate else 0.0
    if seconds <= 0:
        raise ValueError("no audio in it")
    if seconds > MAX_SECONDS:
        raise ValueError(f"{seconds:.0f} s long: too long for a sample")
    mono, sr = read(path)
    peak, rms = sound.level(mono)
    relative = path.relative_to(root)
    entry: dict[str, Any] = {
        "path": path.as_posix(),
        "name": path.stem,
        "folder": relative.parent.as_posix() if relative.parent != Path(".") else "",
        "seconds": round(seconds, 3),
        "channels": int(info.channels),
        "peakDb": peak,
        "rmsDb": rms,
    }
    if peak < -90:
        raise ValueError("silent")

    kind = names.kind_from_name(relative) or ("loop" if sound.looks_like_loop(mono, sr) else "one-shot")
    entry["kind"] = kind
    role = names.role_from_name(relative)
    entry["roleFrom"] = "name" if role else "sound"
    if role is None and kind == "one-shot":
        role = sound.role_from_sound(mono, sr)
    entry["role"] = role or "other"
    if kind == "loop":
        bpm = sound.loop_bpm(mono, sr, names.bpm_from_name(relative))
        if bpm:
            entry["bpm"] = bpm
            entry["bars"] = round(seconds * bpm / 240, 2)
    k = names.key_from_name(relative)
    if k is None and (role in TONAL or kind == "loop" and role not in {"kick", "snare", "clap", "hat", "cymbal", "perc"}):
        k = sound.key(mono, sr) if kind == "loop" or seconds >= 1.0 else None
    if k:
        entry["key"] = k
    if kind == "one-shot" and role in TONAL:
        n = sound.note(mono, sr)
        if n:
            entry["note"] = n
    entry["bytes"] = path.stat().st_size
    entry["mtime"] = int(path.stat().st_mtime)
    return entry


def scan(folders: list[str], previous: dict[str, Any] | None = None,
         progress: Callable[[int, str], None] | None = None,
         cancelled: Callable[[], bool] | None = None) -> dict[str, Any]:
    """Walks the folders and returns the index. Entries in previous are reused when the file's
    size and modification time match."""
    reusable = previous is not None and previous.get("indexer") == INDEXER
    known = {e["path"]: e for e in previous.get("samples", [])} if reusable else {}
    samples: list[dict[str, Any]] = []
    skipped: list[dict[str, str]] = []
    missing_folders: list[str] = []
    seen: set[str] = set()
    count = 0
    for folder in folders:
        root = Path(folder)
        if not root.is_dir():
            missing_folders.append(folder)
            continue
        for dirpath, dirnames, filenames in os.walk(root):
            dirnames[:] = sorted(d for d in dirnames if not d.startswith("."))
            for filename in sorted(filenames):
                path = Path(dirpath) / filename
                if path.suffix.lower() not in EXTENSIONS or filename.startswith("._"):
                    continue
                key = path.as_posix()
                if key in seen:
                    continue
                seen.add(key)
                if cancelled and cancelled():
                    raise KeyboardInterrupt
                count += 1
                if progress and count % 25 == 0:
                    progress(count, key)
                try:
                    stat = path.stat()
                    old = known.get(key)
                    if old and old.get("bytes") == stat.st_size and old.get("mtime") == int(stat.st_mtime):
                        samples.append(old)
                        continue
                    samples.append(describe(path, root))
                except Exception as err:  # noqa: BLE001 - one bad file never stops a scan
                    skipped.append({"path": key, "reason": str(err) or type(err).__name__})
    return {
        "format": FORMAT,
        "version": VERSION,
        "indexer": INDEXER,
        "scanned": time.strftime("%Y-%m-%dT%H:%M:%S"),
        "folders": list(folders),
        "missingFolders": missing_folders,
        "samples": samples,
        "skipped": skipped,
    }


def load(path: Path) -> dict[str, Any] | None:
    """A previous index, or None if there isn't a usable one."""
    try:
        data = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, ValueError):
        return None
    return data if isinstance(data, dict) and data.get("format") == FORMAT and data.get("version") == VERSION else None


def write(path: Path, index: dict[str, Any]) -> None:
    """Writes atomically: a crash mid-write leaves the old index."""
    path.parent.mkdir(parents=True, exist_ok=True)
    tmp = path.with_suffix(path.suffix + ".tmp")
    tmp.write_text(json.dumps(index, indent=1, ensure_ascii=False), encoding="utf-8")
    os.replace(tmp, path)


def run(index_path: Path, folders: list[str], **kwargs: Any) -> dict[str, Any]:
    """Scans and writes the index; returns a summary."""
    previous = load(index_path)
    reused = len(previous.get("samples", [])) if previous else 0
    index = scan(folders, previous, **kwargs)
    write(index_path, index)
    return {
        "index": index_path.as_posix(),
        "samples": len(index["samples"]),
        "skipped": len(index["skipped"]),
        "missingFolders": index["missingFolders"],
        "previous": reused,
    }


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(prog="sample_index.scan", description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--index", type=Path, required=True, help="the index file to write")
    parser.add_argument("folders", nargs="+")
    args = parser.parse_args(argv)
    summary = run(args.index, args.folders, progress=lambda n, p: print(f"{n}: {p}", file=sys.stderr))
    print(json.dumps(summary, indent=1))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
