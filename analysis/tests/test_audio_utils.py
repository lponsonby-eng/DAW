"""Tests that need no Surge build: run everywhere, including CI."""
import numpy as np
import pytest

from sound_match.render import (
    PEAK_CEILING_DB,
    TARGET_RMS_DB,
    db,
    estimate_f0,
    hz_to_midi,
    midi_to_hz,
    trim_and_normalise,
)

SR = 48_000


def tone(freq: float, seconds: float = 1.2, amp: float = 0.3) -> np.ndarray:
    t = np.arange(int(seconds * SR)) / SR
    return (amp * np.sin(2 * np.pi * freq * t)).astype(np.float32)


@pytest.mark.parametrize("note", [24, 36, 60, 69, 96])
def test_midi_hz_round_trip(note):
    assert hz_to_midi(midi_to_hz(note)) == note


def test_a4_is_440():
    assert midi_to_hz(69) == pytest.approx(440.0)


def test_trim_removes_leading_and_trailing_silence():
    silence = np.zeros(SR // 2, dtype=np.float32)
    mono = np.concatenate([silence, tone(220, 0.5), silence])
    audio, *_ = trim_and_normalise(np.stack([mono, mono]))
    assert audio.shape[1] == pytest.approx(SR // 2, abs=SR // 100)


def test_normalises_quiet_audio_up_to_target_rms():
    quiet = tone(220, amp=0.01)  # -40 dBFS: quiet, but above the -60 dB silence threshold
    audio, *_ = trim_and_normalise(np.stack([quiet, quiet]))
    assert db(float(np.sqrt(np.mean(audio**2)))) == pytest.approx(TARGET_RMS_DB, abs=0.1)


def test_never_pushes_peaks_past_the_ceiling():
    # A spiky signal: low RMS but a high peak, so the ceiling must win.
    spiky = np.zeros(SR, dtype=np.float32)
    spiky[::4800] = 0.9
    audio, *_ = trim_and_normalise(np.stack([spiky, spiky]))
    assert db(float(np.abs(audio).max())) <= PEAK_CEILING_DB + 1e-3


def test_silence_is_reported_as_silent():
    audio, peak_db, _, gain = trim_and_normalise(np.zeros((2, SR), dtype=np.float32))
    assert peak_db == -np.inf and gain == 0.0


@pytest.mark.parametrize("note", [36, 48, 60, 72])
def test_estimates_pitch_of_a_harmonic_tone(note):
    f = midi_to_hz(note)
    harmonic = tone(f) + 0.5 * tone(2 * f) + 0.25 * tone(3 * f)
    assert hz_to_midi(estimate_f0(harmonic, SR)) == note


def test_noise_has_no_pitch():
    rng = np.random.default_rng(0)
    assert estimate_f0((0.3 * rng.standard_normal(SR)).astype(np.float32), SR) is None
