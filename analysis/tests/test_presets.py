"""Preset selection, tested against a fake patch folder (no Surge needed)."""
from sound_match.presets import CATEGORY_QUOTAS, candidates


def test_quotas_add_up_to_fifty():
    assert sum(CATEGORY_QUOTAS.values()) == 50


def test_first_picks_are_spread_and_rest_follow(tmp_path):
    folder = tmp_path / "Basses"
    folder.mkdir()
    names = [f"P{i:02}.fxp" for i in range(40)]
    for name in names:
        (folder / name).touch()
    order = candidates(tmp_path, "Basses")
    quota = CATEGORY_QUOTAS["Basses"]

    assert len(order) == 40 and len(set(order)) == 40  # every patch, once
    first = [int(p[len("Basses/P") : -4]) for p in order[:quota]]
    assert first == sorted(first)
    gaps = [b - a for a, b in zip(first, first[1:])]
    assert max(gaps) - min(gaps) <= 1  # evenly spread


def test_small_category_returns_everything(tmp_path):
    (tmp_path / "Winds").mkdir()
    (tmp_path / "Winds" / "Only.fxp").touch()
    assert candidates(tmp_path, "Winds") == ["Winds/Only.fxp"]
