"""Optional stem separation with Demucs (installed by `setup.sh --stems`); runs on the machine."""
from __future__ import annotations

import importlib.util
import subprocess
import sys
from pathlib import Path

NAMES = ("drums", "bass", "vocals", "other")
MODEL = "htdemucs"


def available() -> bool:
    return importlib.util.find_spec("demucs") is not None


def separate(audio: Path, out: Path) -> dict[str, Path]:
    """Splits a song into drums, bass, vocals and other WAVs. Raises RuntimeError on failure."""
    out.mkdir(parents=True, exist_ok=True)
    result = subprocess.run([sys.executable, "-m", "demucs", "-n", MODEL, "-o", str(out), str(audio)],
                            capture_output=True, text=True)
    if result.returncode != 0:
        raise RuntimeError("Demucs failed: " + (result.stderr.strip().splitlines() or ["no output"])[-1])
    folder = out / MODEL / audio.stem
    files = {name: folder / f"{name}.wav" for name in NAMES}
    missing = [n for n, f in files.items() if not f.is_file()]
    if missing:
        raise RuntimeError("Demucs didn't write " + ", ".join(missing))
    return files
