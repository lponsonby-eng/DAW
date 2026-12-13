"""Taking a synthesized song apart: the tempo, bar 1, the key, the sections and the parts are known."""
import json

import numpy as np
import pytest
import soundfile as sf

from recreate import analyse as analyse_mod
from recreate import harmony, structure

SR = 44_100
BPM = 124.0
LEAD_IN = 0.37  # seconds of silence before bar 1
SIXTEENTH = 60.0 / BPM / 4
rng = np.random.default_rng(7)


def kick():
    t = np.arange(int(0.25 * SR)) / SR
    f = 50 + 100 * np.exp(-t * 30)
    return 0.9 * np.sin(2 * np.pi * np.cumsum(f) / SR) * np.exp(-t * 14)


def _band(noise, lo, hi):
    from scipy.signal import butter, sosfilt

    return sosfilt(butter(4, [lo, hi], btype="band", fs=SR, output="sos"), noise)


def snare():
    t = np.arange(int(0.15 * SR)) / SR
    noise = _band(rng.standard_normal(t.size), 1200, 6000)
    return (0.9 * noise + 0.3 * np.sin(2 * np.pi * 200 * t)) * np.exp(-t * 25)


def hat():
    t = np.arange(int(0.04 * SR)) / SR
    noise = _band(rng.standard_normal(t.size), 7000, 16000)
    return 0.5 * noise * np.exp(-t * 80)


def tone(freq, seconds, level, harmonics=1):
    t = np.arange(int(seconds * SR)) / SR
    wave = sum(np.sin(2 * np.pi * freq * k * t) / k for k in range(1, harmonics + 1))
    env = np.minimum(1.0, t / 0.015) * np.minimum(1.0, (seconds - t) / 0.02)
    return level * wave * env


def midi_hz(key):
    return 440.0 * 2 ** ((key - 69) / 12)


PARTS = {
    "A": {"kick": [0, 4, 8, 12], "snare": [4, 12], "hat": [2, 6, 10, 14],
          "bass": [(0, 45, 6), (8, 48, 6)], "chord": [57, 60, 64]},          # A2, C3 / A minor
    "B": {"kick": [0, 4, 8, 12], "snare": [], "hat": [0, 2, 4, 6, 8, 10, 12, 14],
          "bass": [(0, 41, 4), (4, 41, 4), (8, 43, 8)], "chord": [53, 57, 60]},  # F major
}
FORM = [("A", 8), ("B", 8), ("A", 8)]


def render(path, bpm=BPM, lead_in=LEAD_IN, form=FORM):
    sixteenth = 60.0 / bpm / 4
    bars = sum(n for _, n in form)
    out = np.zeros(int((lead_in + bars * 16 * sixteenth + 2) * SR))

    def add(at, sound):
        i = int(round(at * SR))
        out[i: i + sound.size] += sound[: out.size - i]

    bar = 0
    for name, count in form:
        p = PARTS[name]
        for _ in range(count):
            start = lead_in + bar * 16 * sixteenth
            for inst, sound in (("kick", kick()), ("snare", snare()), ("hat", hat())):
                for s in p[inst]:
                    add(start + s * sixteenth, sound)
            for step, key, length in p["bass"]:
                add(start + step * sixteenth, tone(midi_hz(key), length * sixteenth * 0.95, 0.35, harmonics=3))
            for key in p["chord"]:
                add(start, tone(midi_hz(key), 16 * sixteenth, 0.06, harmonics=2))
            bar += 1
    sf.write(str(path), (0.7 * out / np.max(np.abs(out))).astype(np.float32), SR)
    return path


@pytest.fixture(scope="module")
def result(tmp_path_factory):
    folder = tmp_path_factory.mktemp("recreate")
    song = render(folder / "song.wav")
    return analyse_mod.analyse(song, folder / "out"), folder


def test_tempo_and_bar_one(result):
    r, _ = result
    assert abs(r["tempo"] - BPM) < 1.0
    assert abs(r["firstDownbeat"] - LEAD_IN) < 0.03
    assert r["bars"] >= 23


def test_key_and_chords(result):
    r, _ = result
    assert r["key"] in ("A minor", "C major")  # relative keys share their notes
    assert r["chords"][1] == "Am"
    assert r["chords"][9] == "F"


def test_sections_are_found_and_grouped(result):
    r, _ = result
    sections = r["sections"][:3]
    assert [(s["start"], s["bars"]) for s in sections] == [(0, 8), (8, 8), (16, 8)]
    assert sections[0]["group"] == sections[2]["group"] != sections[1]["group"]


def group_of(r, start):
    gid = next(s["group"] for s in r["sections"] if s["start"] == start)
    return next(g for g in r["groups"] if g["id"] == gid)


def steps_of(pattern, name):
    return [s % 16 for s in pattern[name] if s < 16]


def test_drum_patterns(result):
    r, _ = result
    for start, part in ((0, "A"), (8, "B")):
        drums = group_of(r, start)["drums"]
        assert drums["bars"] == 1
        for inst in ("kick", "snare", "hat"):
            assert steps_of(drums, inst) == PARTS[part][inst], (part, inst)
        assert drums["confidence"] >= 0.9


def test_bass_lines(result):
    r, _ = result
    for start, part in ((0, "A"), (8, "B")):
        bass = group_of(r, start)["bass"]
        assert bass is not None
        found = [(n["step"], n["key"]) for n in bass["notes"] if n["step"] < 16]
        assert found == [(s, k) for s, k, _ in PARTS[part]["bass"]], part
    assert group_of(r, 0)["riff"] is None  # no stems, no riff


def test_slices_are_whole_sections(result):
    r, folder = result
    g = group_of(r, 0)
    info = sf.info(str(folder / "out" / g["audio"]["original"]))
    assert abs(info.duration - 8 * 4 * 60 / r["tempo"]) < 0.01


def test_a_second_run_reuses_the_analysis(result):
    r, folder = result
    stamp = (folder / "out" / "analysis.json").stat().st_mtime_ns
    again = analyse_mod.analyse(folder / "song.wav", folder / "out")
    assert again == json.loads((folder / "out" / "analysis.json").read_text())
    assert (folder / "out" / "analysis.json").stat().st_mtime_ns == stamp


@pytest.mark.parametrize("bpm, lead_in", [(98.0, 1.1), (128.0, 0.0), (140.0, 0.62)])
def test_other_tempos(tmp_path, bpm, lead_in):
    song = render(tmp_path / "song.wav", bpm=bpm, lead_in=lead_in, form=[("A", 4), ("B", 4)])
    r = analyse_mod.analyse(song, tmp_path / "out")
    assert abs(r["tempo"] - bpm) < 1.0
    assert abs(r["firstDownbeat"] - lead_in) < 0.03
    drums = group_of(r, 0)["drums"]
    assert steps_of(drums, "kick") == PARTS["A"]["kick"]
    assert steps_of(drums, "snare") == PARTS["A"]["snare"]


def test_unreadable_and_beatless_audio(tmp_path):
    bad = tmp_path / "bad.wav"
    bad.write_bytes(b"not audio")
    with pytest.raises(analyse_mod.AnalysisError):
        analyse_mod.analyse(bad, tmp_path / "o1")
    hum = tmp_path / "hum.wav"
    sf.write(str(hum), tone(110, 12, 0.3).astype(np.float32), SR)
    with pytest.raises(analyse_mod.AnalysisError):
        analyse_mod.analyse(hum, tmp_path / "o2")


def test_long_sections_split_into_phrases():
    assert [(s.start, s.bars) for s in structure._split(0, 24)] == [(0, 12), (12, 12)]
    assert [(s.start, s.bars) for s in structure._split(4, 34)] == [(4, 12), (16, 12), (28, 10)]
    assert all(s.bars <= 16 for s in structure._split(0, 64))


def test_chord_names():
    assert harmony.root_key("Am") == 45
    assert harmony.root_key("F#") == 42
    assert harmony.root_key("N") is None
