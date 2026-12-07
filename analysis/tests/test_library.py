"""The library file: round trip, strict loading, equal say per feature group (no Surge needed)."""
import json
import wave

import numpy as np
import pytest

from sound_match.audio import read_audio
from sound_match.features import FEATURE_NAMES, FEATURE_VERSION, GROUPS
from sound_match.library import Library, LibraryError, LibraryRender, Preset, from_json, group_weights, sounding_note, to_json

N = len(FEATURE_NAMES)


def small_library():
    rng = np.random.default_rng(3)
    presets = [
        Preset("Basses/A.fxp", "A", "Basses", -12, [LibraryRender(48, 36, rng.standard_normal(N)), LibraryRender(60, 48, rng.standard_normal(N))]),
        Preset("Pads/B.fxp", "B", "Pads", 0, [LibraryRender(48, 48, rng.standard_normal(N))]),
    ]
    return Library("Surge XT", "1.4", FEATURE_VERSION, list(FEATURE_NAMES), np.zeros(N), np.ones(N), presets)


def test_round_trip():
    lib = small_library()
    back = from_json(to_json(lib))
    assert [p.id for p in back.presets] == ["Basses/A.fxp", "Pads/B.fxp"]
    assert back.presets[0].renders[1].sounding_note == 48
    np.testing.assert_allclose(back.presets[0].renders[0].features, lib.presets[0].renders[0].features, rtol=1e-4)
    assert to_json(back) == to_json(lib)  # stable


def edited(change):
    data = json.loads(to_json(small_library()))
    change(data)
    return json.dumps(data)


@pytest.mark.parametrize(
    "change, message",
    [
        (lambda d: d.update(format="other"), "format must be"),
        (lambda d: d.update(version=2), "version 2 isn't supported"),
        (lambda d: d.update(featureVersion=0), "Rebuild it"),
        (lambda d: d["scale"].update(std=[1.0] * (N - 1)), "scale.std must be a list"),
        (lambda d: d["scale"]["std"].__setitem__(0, 0.0), "scale.std must be above 0"),
        (lambda d: d["presets"][1].pop("category"), "presets[1].category is missing"),
        (lambda d: d["presets"][0]["renders"][1].update(soundingNote="C3"), "presets[0].renders[1].soundingNote has the wrong type"),
        (lambda d: d["presets"][0]["renders"][0]["features"].__setitem__(5, None), "presets[0].renders[0].features must hold only finite"),
        (lambda d: d["presets"][1].update(id="Basses/A.fxp"), "appears twice"),
        (lambda d: d["presets"][1].update(renders=[]), "presets[1].renders must not be empty"),
        (lambda d: d.update(presets=[]), "presets must not be empty"),
    ],
)
def test_errors_name_the_field(change, message):
    with pytest.raises(LibraryError, match=message.replace("[", r"\[").replace("]", r"\]").replace(".", r"\.")):
        from_json(edited(change))


def test_not_json():
    with pytest.raises(LibraryError, match="not JSON"):
        from_json("{")


def test_each_group_has_the_same_say():
    w = group_weights()
    for g in set(GROUPS):
        mask = np.array([x == g for x in GROUPS])
        assert np.sum(w[mask] ** 2) == pytest.approx(1.0)
    assert np.sum(group_weights({"width": 0.0})[np.array([x == "width" for x in GROUPS])]) == 0


def test_sounding_note_trusts_measurement_only_near_the_expected_pitch():
    assert sounding_note({"target_note": 48, "sounding_note": 43}) == 43  # a fifth down: real
    assert sounding_note({"target_note": 48, "sounding_note": 36}) == 48  # an octave out: detection error
    assert sounding_note({"target_note": 48, "sounding_note": None}) == 48


def test_the_committed_library_loads():
    from sound_match.library import DEFAULT_OUT, load

    lib = load(DEFAULT_OUT)
    assert len(lib.presets) == 50
    assert all(len(p.renders) == 4 for p in lib.presets)


def test_read_audio_16_bit_wav(tmp_path):
    path = tmp_path / "x.wav"
    with wave.open(str(path), "wb") as w:
        w.setnchannels(2)
        w.setsampwidth(2)
        w.setframerate(44100)
        w.writeframes(np.array([[16384, -16384]] * 10, dtype="<i2").tobytes())
    audio, sr = read_audio(path)
    assert sr == 44100 and audio.shape == (2, 10)
    assert audio[0, 0] == pytest.approx(0.5) and audio[1, 0] == pytest.approx(-0.5)
    with pytest.raises(FileNotFoundError):
        read_audio(tmp_path / "missing.wav")
