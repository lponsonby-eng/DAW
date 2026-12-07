"""The evaluation, end to end on 3 presets. Needs surgepy and Surge's factory patches."""
import pytest

from sound_match.build_set import DEFAULT_PATCHES
from sound_match.library import DEFAULT_OUT, Library, load


@pytest.fixture
def three_presets():
    pytest.importorskip("surgepy")
    if not DEFAULT_PATCHES.is_dir():
        pytest.skip("Surge's factory patches aren't here (run setup.sh)")
    lib = load(DEFAULT_OUT)
    pick = [next(p for p in lib.presets if p.category == c) for c in ("Basses", "Pads", "Plucks")]
    return Library(lib.synth, lib.surge_version, lib.feature_version, lib.feature_names, lib.mean, lib.std, pick)


def test_three_presets_find_themselves(three_presets, tmp_path):
    from sound_match.evaluate import CONDITIONS, render_queries, report, score
    from sound_match.match import Matcher

    queries = render_queries(three_presets, (57,), cache=tmp_path, log=lambda *_: None)
    assert len(queries) == 3 * len(CONDITIONS)
    result = score(Matcher(three_presets), queries)
    assert result["conditions"]["clean"]["top1"] == 1.0
    assert "| clean | 100% | 100% |" in report(result)
    # Cached: a second run reads the file instead of rendering.
    again = render_queries(three_presets, (57,), cache=tmp_path, log=lambda *_: pytest.fail("rendered again"))
    assert [q.sounding_note for q in again] == [q.sounding_note for q in queries]
