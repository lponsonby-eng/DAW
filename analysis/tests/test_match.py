"""Finding the note in a clip, and ranking presets, on synthetic sounds (no Surge needed)."""
import numpy as np
import pytest

from sound_match.features import FEATURE_NAMES, FEATURE_VERSION, features
from sound_match.library import Library, LibraryRender, Preset
from sound_match.match import BadAudio, Matcher, describe, find_note, midi_to_hz

SR = 48_000


def tone(kind, note, seconds=1.5, attack=0.005, decay=0.0):
    t = np.arange(int(seconds * SR)) / SR
    f0 = midi_to_hz(note)
    if kind == "saw":
        x = sum(np.sin(2 * np.pi * f0 * k * t) / k for k in range(1, 60) if f0 * k < SR / 2)
    elif kind == "square":
        x = sum(np.sin(2 * np.pi * f0 * k * t) / k for k in range(1, 60, 2) if f0 * k < SR / 2)
    elif kind == "sine":
        x = np.sin(2 * np.pi * f0 * t)
    else:
        x = np.random.default_rng(note).standard_normal(t.size)
    env = np.minimum(1.0, t / attack) * np.exp(-decay * t)
    return (0.3 * x * env).astype(np.float32)


def silence(seconds):
    return np.zeros(int(seconds * SR), dtype=np.float32)


def test_a_single_note_is_the_whole_note():
    note = find_note(tone("saw", 45), SR)
    assert note.start == pytest.approx(0.0, abs=0.001)
    assert note.seconds == pytest.approx(1.5, abs=0.01)
    assert note.sounding_note == 45


def test_the_longest_clear_note_in_a_loop():
    loop = np.concatenate([silence(0.3), tone("saw", 40, 0.15, decay=30), silence(0.1),
                           tone("saw", 45, 1.0), silence(0.05), tone("square", 52, 0.4, decay=10), silence(0.2)])
    note = find_note(loop, SR)
    assert note.start == pytest.approx(0.55, abs=0.005)
    assert note.seconds == pytest.approx(1.0, abs=0.04)
    assert note.sounding_note == 45


def test_long_notes_are_cut_to_2_5_s():
    assert find_note(tone("saw", 45, 4.0), SR).seconds == pytest.approx(2.5, abs=0.01)


def test_a_slow_attack_or_a_swell_is_one_note():
    pad = tone("saw", 50, 2.0, attack=0.8)
    t = np.arange(pad.size) / SR
    pad *= (1 + 0.4 * np.sin(2 * np.pi * 3 * t)).astype(np.float32)  # a 7 dB tremolo
    note = find_note(pad, SR)
    assert note.start < 0.05 and note.seconds > 1.9


def test_a_low_bass_isnt_split_by_its_own_waveform():
    note = find_note(tone("saw", 24, 1.2), SR)  # C1, 33 Hz
    assert note.start == pytest.approx(0.0, abs=0.001) and note.seconds == pytest.approx(1.2, abs=0.01)


def test_clips_that_cant_be_matched_say_why():
    with pytest.raises(BadAudio, match="silent"):
        find_note(silence(1.0), SR)
    clicks = np.concatenate([np.concatenate([tone("saw", 60, 0.05, decay=200), silence(0.1)]) for _ in range(8)])
    with pytest.raises(BadAudio, match="No clear note"):
        find_note(clicks, SR)


def test_octave_candidates_for_pitched_notes_and_one_for_noise():
    _, pitched = describe(tone("saw", 45), SR)
    assert [p for p, _ in pitched] == [45, 33, 57]
    _, unpitched = describe(tone("noise", 60), SR)
    assert [p for p, _ in unpitched] == [None]


def small_library():
    kinds = {"Saw": ("saw", 0.005, 0.0), "Square": ("square", 0.005, 0.0), "Pluck": ("saw", 0.002, 8.0), "Pad": ("sine", 0.5, 0.0), "Noise": ("noise", 0.005, 0.0)}
    presets = []
    for name, (kind, attack, decay) in kinds.items():
        renders = []
        for note in (36, 48, 60, 72):
            pitch = None if kind == "noise" else midi_to_hz(note)
            renders.append(LibraryRender(note, note, features(tone(kind, note, attack=attack, decay=decay), SR, pitch)))
        presets.append(Preset(f"Test/{name}.fxp", name, "Test", 0, renders))
    rows = np.array([r.features for p in presets for r in p.renders])
    std = rows.std(axis=0)
    return Library("test", "0", FEATURE_VERSION, list(FEATURE_NAMES), rows.mean(axis=0), np.where(std > 1e-9, std, 1.0), presets), kinds


@pytest.mark.parametrize("name", ["Saw", "Square", "Pluck", "Pad", "Noise"])
def test_each_sound_finds_its_preset_at_a_pitch_the_library_doesnt_have(name):
    # D3: between the library's C3 and C4 (the real evaluation covers the harder pitches)
    lib, kinds = small_library()
    kind, attack, decay = kinds[name]
    note, matches = Matcher(lib).match(tone(kind, 50, attack=attack, decay=decay), SR, count=3)
    assert matches[0].name == name
    assert len(matches) == 3
    assert matches[0].score > matches[1].score
    assert 0.0 <= matches[-1].score <= matches[0].score <= 1.0


def test_an_exact_render_scores_100():
    lib, _ = small_library()
    _, matches = Matcher(lib).match(tone("saw", 48), SR)
    assert matches[0].name == "Saw" and matches[0].score == pytest.approx(1.0, abs=0.01)


def test_group_weights_change_the_ranking():
    lib, _ = small_library()
    query = tone("saw", 54, attack=0.5)  # a saw with a pad's attack
    by_tone = Matcher(lib, {"envelope": 0.0}).match(query, SR)[1][0].name
    by_envelope = Matcher(lib, {"shape": 0, "spread": 0, "brightness": 0, "noise": 0, "movement": 0, "width": 0}).match(query, SR)[1][0].name
    assert by_tone == "Saw" and by_envelope == "Pad"
