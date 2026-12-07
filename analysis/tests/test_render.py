import numpy as np
import pytest

surgepy = pytest.importorskip("surgepy")

from sound_match.render import (  # noqa: E402
    SAMPLE_RATE,
    TARGET_RMS_DB,
    db,
    estimate_f0,
    hz_to_midi,
    render_note,
    trim_and_normalise,
)
from pathlib import Path  # noqa: E402

PATCHES = Path(__file__).resolve().parent.parent / "vendor/surge/resources/data/patches_factory"
pytestmark = pytest.mark.skipif(not PATCHES.exists(), reason="run setup.sh first")


@pytest.mark.parametrize("note", [36, 48, 60, 72])
def test_init_sine_plays_the_requested_pitch(note):
    audio, *_ = trim_and_normalise(render_note(PATCHES / "Templates/Init Sine.fxp", note))
    f0 = estimate_f0(audio.mean(axis=0), SAMPLE_RATE)
    assert f0 is not None and hz_to_midi(f0) == note


def test_normalises_loudness_without_clipping():
    audio, peak_db, _, _ = trim_and_normalise(render_note(PATCHES / "Basses/Bass 1.fxp", 48))
    rms = db(float(np.sqrt(np.mean(audio**2))))
    assert np.isfinite(peak_db)
    assert np.abs(audio).max() <= 10 ** (-1 / 20) + 1e-6
    assert rms <= TARGET_RMS_DB + 0.1


def test_reports_the_sounding_pitch_of_a_transposed_patch():
    # "Bass 1" is set an octave down: note 60 sounds as C3 (48).
    audio, *_ = trim_and_normalise(render_note(PATCHES / "Basses/Bass 1.fxp", 60))
    assert hz_to_midi(estimate_f0(audio.mean(axis=0), SAMPLE_RATE)) == 48


def test_unknown_patch_raises():
    with pytest.raises(FileNotFoundError):
        render_note(PATCHES / "Nope/Missing.fxp", 60)
