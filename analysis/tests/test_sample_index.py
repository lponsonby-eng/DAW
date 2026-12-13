"""The sample indexer (docs/phase13-samples.md)."""
from __future__ import annotations

import json
from pathlib import Path

import numpy as np
import pytest
import soundfile

from sample_index import names, scan, sound

SR = 44_100


def write(path: Path, audio: np.ndarray, sr: int = SR) -> Path:
    path.parent.mkdir(parents=True, exist_ok=True)
    soundfile.write(str(path), audio.astype(np.float32), sr)
    return path


def kick(seconds: float = 0.4) -> np.ndarray:
    t = np.arange(int(SR * seconds)) / SR
    freq = 50 + 120 * np.exp(-t * 30)
    return 0.9 * np.sin(2 * np.pi * np.cumsum(freq) / SR) * np.exp(-t * 9)


def hat(seconds: float = 0.12) -> np.ndarray:
    rng = np.random.default_rng(1)
    n = rng.standard_normal(int(SR * seconds))
    n = np.diff(np.diff(n, prepend=0), prepend=0)  # tilt towards the top
    t = np.arange(n.size) / SR
    return 0.5 * n / np.abs(n).max() * np.exp(-t * 40)


def drum_loop(bpm: float, bars: int) -> np.ndarray:
    beat = 60 / bpm
    out = np.zeros(int(round(SR * beat * 4 * bars)))
    k = kick(0.3)
    for b in range(4 * bars):
        start = int(round(b * beat * SR))
        seg = k[: out.size - start]
        out[start : start + seg.size] += seg
    return out * 0.8


def test_names_give_role_kind_tempo_and_key():
    assert names.role_from_name("909/BD_909_01.wav") == "kick"
    assert names.role_from_name("Drums/Hats/tight 03.wav") == "hat"
    assert names.role_from_name("Kits/House/OH_long.wav") == "hat"
    assert names.role_from_name("Bassdrum Heavy.wav") == "kick"
    assert names.role_from_name("Loops/Bass Loop 124 Am.wav") == "bass"
    assert names.role_from_name("misc/take 7.wav") is None
    assert names.role_from_name("SnareRoll.wav") == "snare"
    assert names.role_from_name("Loops/Drum Loop 124.wav") == "drums"
    assert names.role_from_name("Kick Drum 3.wav") == "kick"
    assert names.kind_from_name("Loops/Bass Loop 124 Am.wav") == "loop"
    assert names.kind_from_name("One Shots/Kick 1.wav") == "one-shot"
    assert names.kind_from_name("Kick 1.wav") is None
    assert names.bpm_from_name("Bass Loop 124 Am.wav") == 124
    assert names.bpm_from_name("groove_128bpm_01.wav") == 128
    assert names.bpm_from_name("909 loop.wav") is None
    assert names.key_from_name("Bass Loop 124 Am.wav") == "A minor"
    assert names.key_from_name("Chords_C#maj_01.wav") == "C# major"
    assert names.key_from_name("Pad Ebm.wav") == "D# minor"
    assert names.key_from_name("Ambient Pad.wav") is None
    assert names.key_from_name("Kick A.wav") is None


def test_loop_tempo_comes_out_exact_from_its_length():
    loop = drum_loop(124, 2)
    assert sound.loop_bpm(loop.astype(np.float32), SR) == pytest.approx(124, abs=0.05)
    assert sound.loop_bpm(drum_loop(97, 1).astype(np.float32), SR, hint=97) == pytest.approx(97, abs=0.05)


def test_sound_guesses_kick_and_hat_when_names_say_nothing():
    assert sound.role_from_sound(kick().astype(np.float32), SR) == "kick"
    assert sound.role_from_sound(hat().astype(np.float32), SR) == "hat"


def test_scan_indexes_and_reuses_unchanged_files(tmp_path: Path):
    root = tmp_path / "Samples"
    write(root / "909" / "BD 01.wav", kick())
    write(root / "909" / "mystery.wav", hat())
    write(root / "Loops" / "Drum Loop 124.wav", drum_loop(124, 2))
    (root / "Loops" / "broken.wav").write_bytes(b"not audio")
    (root / "notes.txt").write_text("ignored")
    index_path = tmp_path / "index.json"

    summary = scan.run(index_path, [str(root), str(tmp_path / "gone")])
    assert summary["samples"] == 3
    assert summary["skipped"] == 1
    assert summary["missingFolders"] == [str(tmp_path / "gone")]

    index = json.loads(index_path.read_text(encoding="utf-8"))
    assert index["format"] == "livedaw-sample-index" and index["version"] == 1
    by_name = {e["name"]: e for e in index["samples"]}
    assert by_name["BD 01"]["role"] == "kick" and by_name["BD 01"]["roleFrom"] == "name"
    assert by_name["BD 01"]["kind"] == "one-shot"
    assert by_name["BD 01"]["folder"] == "909"
    assert by_name["mystery"]["role"] == "hat" and by_name["mystery"]["roleFrom"] == "sound"
    loop = by_name["Drum Loop 124"]
    assert loop["kind"] == "loop" and loop["bpm"] == pytest.approx(124, abs=0.05) and loop["bars"] == pytest.approx(2, abs=0.01)
    assert "broken.wav" in index["skipped"][0]["path"]

    # Rescan: unchanged files keep their entries (a marker survives), new ones are added.
    for e in index["samples"]:
        e["marker"] = True
    scan.write(index_path, index)
    write(root / "909" / "SD 01.wav", hat(0.2))
    again = json.loads(json.dumps(scan.scan([str(root)], scan.load(index_path))))
    assert len(again["samples"]) == 4
    assert sum(1 for e in again["samples"] if e.get("marker")) == 3

    # An index from an older indexer is analysed again.
    old = scan.load(index_path)
    old["indexer"] = scan.INDEXER - 1
    redone = scan.scan([str(root)], old)
    assert not any(e.get("marker") for e in redone["samples"])


def test_a_cancelled_scan_stops(tmp_path: Path):
    write(tmp_path / "a.wav", kick())
    with pytest.raises(KeyboardInterrupt):
        scan.scan([str(tmp_path)], cancelled=lambda: True)
