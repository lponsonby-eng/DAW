"""Features on synthetic sounds: each group moves the way its name says (no Surge needed)."""
import numpy as np
import pytest

from sound_match.features import FEATURE_NAMES, GROUPS, features

SR = 48_000
F0 = 220.0


def idx(name):
    return FEATURE_NAMES.index(name)


def tone(kind="sine", seconds=2.0, f0=F0, attack=0.005, decay=0.0):
    t = np.arange(int(seconds * SR)) / SR
    if kind == "sine":
        x = np.sin(2 * np.pi * f0 * t)
    elif kind == "saw":
        x = sum(np.sin(2 * np.pi * f0 * k * t) / k for k in range(1, 40) if f0 * k < SR / 2)
    else:  # noise
        x = np.random.default_rng(1).standard_normal(t.size)
    env = np.minimum(1.0, t / attack) * np.exp(-decay * t)
    return (0.3 * x * env).astype(np.float32)


def test_one_value_per_name_and_groups_cover_them():
    f = features(tone(), SR, F0)
    assert f.shape == (len(FEATURE_NAMES),) and np.all(np.isfinite(f))
    assert set(GROUPS) == {"shape", "spread", "brightness", "noise", "envelope", "movement", "width"}


def test_a_saw_is_brighter_than_a_sine():
    assert features(tone("saw"), SR, F0)[idx("centroid.octaves")] > features(tone("sine"), SR, F0)[idx("centroid.octaves")] + 1


def test_brightness_is_relative_to_pitch():
    low = features(tone("saw", f0=110.0), SR, 110.0)[idx("centroid.octaves")]
    high = features(tone("saw", f0=440.0), SR, 440.0)[idx("centroid.octaves")]
    assert abs(low - high) < 0.6  # same timbre an octave or two apart


def test_noise_is_flatter_and_less_harmonic_than_a_tone():
    n, s = features(tone("noise"), SR, None), features(tone("saw"), SR, F0)
    assert n[idx("flatness")] > s[idx("flatness")] + 1
    assert n[idx("harmonic.ratio")] < s[idx("harmonic.ratio")]


def test_envelopes_tell_a_pluck_from_a_pad():
    pluck = features(tone("saw", attack=0.002, decay=8.0), SR, F0)
    pad = features(tone("saw", attack=0.4), SR, F0)
    assert pluck[idx("attack")] < pad[idx("attack")] - 1
    assert pluck[idx("level.0.5s")] < -20
    assert pad[idx("level.0.5s")] > -3
    assert pluck[idx("decay")] < -30


def test_loudness_doesnt_matter():
    a = features(tone("saw"), SR, F0)
    b = features(0.05 * tone("saw"), SR, F0)
    np.testing.assert_allclose(a, b, rtol=1e-2, atol=1e-2)


def test_width_from_stereo():
    mono = tone("saw")
    rng = np.random.default_rng(2)
    wide = np.stack([mono, mono + 0.2 * rng.standard_normal(mono.size).astype(np.float32)])
    assert features(np.stack([mono, mono]), SR, F0)[idx("side.mid")] == -40.0
    assert features(wide, SR, F0)[idx("side.mid")] > -25


def test_a_filter_sweep_moves_more_than_a_steady_tone():
    t = np.arange(2 * SR) / SR
    sweep = sum(np.sin(2 * np.pi * F0 * k * t) * np.exp(-k / (2 + 30 * (0.5 + 0.5 * np.sin(2 * np.pi * 3 * t)))) for k in range(1, 40))
    assert features(sweep.astype(np.float32), SR, F0)[idx("flux")] > features(tone("saw"), SR, F0)[idx("flux")] * 1.5


def test_silence_and_tiny_clips_are_refused():
    with pytest.raises(ValueError, match="silent"):
        features(np.zeros(SR, dtype=np.float32), SR, None)
    with pytest.raises(ValueError, match="0.1 s"):
        features(tone(seconds=0.05), SR, F0)
