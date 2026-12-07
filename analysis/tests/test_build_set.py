"""Choosing notes and checking renders for the 50-preset set (no Surge needed)."""
from sound_match.build_set import played_notes, pitch_warning, problem
from sound_match.render import Render


def render(note=48, seconds=2.0, f0=130.8, sounding=48, silent=False):
    return Render(patch="X/Y.fxp", note=note, file="f.wav", seconds=seconds, peak_db=-6.0, rms_db=-14.0,
                  gain_db=-6.0, f0_hz=f0, sounding_note=sounding, silent=silent)


def test_notes_compensate_for_transposition():
    assert played_notes(0) == [36, 48, 60, 72]
    assert played_notes(-12) == [48, 60, 72, 84]  # an octave-down bass is played an octave up
    assert played_notes(24) == [12, 24, 36, 48]
    assert played_notes(-120) == [127, 127, 127, 127]  # clamped to MIDI


def test_a_good_preset_passes():
    assert problem([render(), render(60, sounding=60)], "Basses") is None


def test_silent_short_or_unpitched_presets_are_rejected():
    assert "silent" in problem([render(), render(silent=True)], "Pads")
    assert "0.2 s" in problem([render(seconds=0.2)], "Plucks")
    assert "no clear pitch" in problem([render(f0=None, sounding=None), render(f0=None, sounding=None), render(), render()], "Leads")


def test_fx_and_percussion_may_be_unpitched():
    noise = [render(f0=None, sounding=None)] * 4
    assert problem(noise, "FX") is None
    assert problem(noise, "Percussion") is None


def test_pitch_warnings_ignore_octaves_but_flag_other_offsets():
    assert pitch_warning([render(48, sounding=36)], transpose=-12) is None
    assert pitch_warning([render(48, sounding=60)], transpose=-12) is None  # an octave off: fine
    assert pitch_warning([render(48, sounding=49)], transpose=0) is None  # a semitone: fine
    assert pitch_warning([render(60, sounding=55)], transpose=0) == "note 60 sounds as 55"
