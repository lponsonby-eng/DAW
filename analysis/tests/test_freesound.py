"""The Freesound client against a fake Freesound (docs/phase15-find-sounds-online.md)."""
import io
import json
import urllib.parse
import wave
from pathlib import Path

import numpy as np
import pytest
import soundfile

from freesound.client import (Freesound, FreesoundError, key_fit, licence_name, safe_name, search, tempo_fit, use)

CC0 = "http://creativecommons.org/publicdomain/zero/1.0/"
BY = "https://creativecommons.org/licenses/by/4.0/"
BY_NC = "https://creativecommons.org/licenses/by-nc/4.0/"
SAMPLING = "http://creativecommons.org/licenses/sampling+/1.0/"


def wav_bytes(seconds=0.4, sr=44_100, kick=True):
    t = np.arange(int(seconds * sr)) / sr
    audio = (0.8 * np.sin(2 * np.pi * 55 * t) * np.exp(-t * 18)).astype(np.float32) if kick else np.zeros_like(t, dtype=np.float32)
    buf = io.BytesIO()
    soundfile.write(buf, audio, sr, format="WAV", subtype="PCM_16")
    return buf.getvalue()


def result(i, licence=CC0, name=None):
    return {"id": i, "name": name or f"Kick {i}.wav", "username": f"user{i}", "license": licence, "duration": 0.4,
            "url": f"https://freesound.org/people/user{i}/sounds/{i}/", "tags": ["kick", "909"],
            "previews": {"preview-hq-mp3": f"https://cdn.freesound.org/previews/{i}-hq.mp3"}}


class FakeFreesound:
    """Answers the API and previews; records what was asked."""

    def __init__(self, results):
        self.results = results
        self.calls = []

    def __call__(self, url, headers):
        self.calls.append((url, headers))
        parsed = urllib.parse.urlparse(url)
        if parsed.path.endswith("/search/text/"):
            return json.dumps({"count": len(self.results), "results": self.results}).encode()
        if "/sounds/" in parsed.path and parsed.netloc == "freesound.org":
            sound_id = int(parsed.path.rstrip("/").split("/")[-1])
            return json.dumps(next(r for r in self.results if r["id"] == sound_id)).encode()
        if parsed.netloc == "cdn.freesound.org":
            return wav_bytes()  # a WAV stands in for the MP3: the reader takes either
        raise AssertionError(url)


def test_licences_offered_and_refused():
    assert licence_name(CC0) == "CC0"
    assert licence_name(BY) == "CC BY"
    assert licence_name("http://creativecommons.org/licenses/by/3.0/") == "CC BY"
    assert licence_name(BY_NC) == "CC BY-NC"
    assert licence_name(SAMPLING) is None


def test_fit_words():
    assert tempo_fit(124.5, 124) == "fits"
    assert tempo_fit(62, 124) == "fits (half the song's tempo)"
    assert tempo_fit(248, 124) == "fits (double the song's tempo)"
    assert tempo_fit(100, 124) == "off by -19%"
    assert tempo_fit(None, 124) is None
    assert key_fit("A minor", "A minor") == "same key"
    assert key_fit("A minor", "C major") == "relative key"
    assert key_fit("C", "Am") == "relative key"
    assert key_fit("D", "C") == "different key"
    assert key_fit("Eb minor", "D# minor") == "same key"
    assert key_fit(None, "C") is None


def test_search_asks_for_safe_licences_with_the_key_and_drops_the_rest(tmp_path):
    fake = FakeFreesound([result(1), result(2, BY), result(3, BY_NC), result(4, SAMPLING)])
    out = search({"key": "secret", "query": "909 kick", "count": 10, "bpm": 124, "cache": str(tmp_path)}, fake)
    assert [r["id"] for r in out["results"]] == [1, 2]
    url, headers = fake.calls[0]
    q = urllib.parse.parse_qs(urllib.parse.urlparse(url).query)
    assert q["query"] == ["909 kick"]
    assert '"Creative Commons 0"' in q["filter"][0] and '"Attribution"' in q["filter"][0] and "NonCommercial" not in q["filter"][0]
    assert headers == {"Authorization": "Token secret"}
    first = out["results"][0]
    assert first["licence"] == "CC0" and first["author"] == "user1"
    assert Path(first["previewFile"]).is_file()
    assert first["kind"] == "one-shot"
    assert "secret" not in json.dumps(out)


def test_non_commercial_only_when_asked(tmp_path):
    fake = FakeFreesound([result(3, BY_NC)])
    assert search({"key": "k", "query": "pad", "cache": str(tmp_path)}, fake)["results"] == []
    out = search({"key": "k", "query": "pad", "nonCommercial": True, "cache": str(tmp_path)}, fake)
    assert [r["licence"] for r in out["results"]] == ["CC BY-NC"]
    assert "NonCommercial" in urllib.parse.parse_qs(urllib.parse.urlparse(fake.calls[-2][0]).query)["filter"][0]


def test_previews_are_cached(tmp_path):
    fake = FakeFreesound([result(1)])
    search({"key": "k", "query": "kick", "cache": str(tmp_path)}, fake)
    search({"key": "k", "query": "kick", "cache": str(tmp_path)}, fake)
    assert sum(1 for url, _ in fake.calls if "cdn." in url) == 1


def test_no_key_bad_key_and_offline_say_what_to_do(tmp_path):
    with pytest.raises(FreesoundError) as e:
        search({"key": "", "query": "kick", "cache": str(tmp_path)}, FakeFreesound([]))
    assert e.value.kind == "key"

    def refused(url, headers):
        raise FreesoundError("key", "Freesound refused the key")

    with pytest.raises(FreesoundError) as e:
        search({"key": "k", "query": "kick", "cache": str(tmp_path)}, refused)
    assert e.value.kind == "key"


def test_a_preview_that_fails_still_lists_the_sound(tmp_path):
    fake = FakeFreesound([result(1)])

    def flaky(url, headers):
        if "cdn." in url:
            raise FreesoundError("offline", "Can't reach freesound.org")
        return fake(url, headers)

    out = search({"key": "k", "query": "kick", "cache": str(tmp_path)}, flaky)
    assert out["results"][0]["problem"].startswith("Can't reach")


def test_use_saves_a_wav_in_the_song_folder_with_its_credit(tmp_path):
    fake = FakeFreesound([result(7, BY, name="Dusty/../../Vinyl: crackle!.mp3")])
    song = tmp_path / "song"
    out = use({"key": "k", "soundId": 7, "songFolder": str(song), "cache": str(tmp_path / "cache")}, fake)
    assert out["file"] == "samples/freesound/7 Dusty Vinyl crackle.wav"
    info = soundfile.info(str(song / out["file"]))
    assert info.format == "WAV" and info.frames > 0
    assert out["credit"] == {"file": out["file"], "title": "Dusty/../../Vinyl: crackle!.mp3", "author": "user7", "licence": "CC BY",
                             "url": "https://freesound.org/people/user7/sounds/7/"}


def test_use_needs_a_saved_song_and_an_allowed_licence(tmp_path):
    with pytest.raises(FreesoundError):
        use({"key": "k", "soundId": 1, "songFolder": ""}, FakeFreesound([result(1)]))
    with pytest.raises(FreesoundError) as e:
        use({"key": "k", "soundId": 4, "songFolder": str(tmp_path)}, FakeFreesound([result(4, SAMPLING)]))
    assert e.value.kind == "licence"
    with pytest.raises(FreesoundError) as e:
        use({"key": "k", "soundId": 3, "songFolder": str(tmp_path)}, FakeFreesound([result(3, BY_NC)]))
    assert e.value.kind == "licence"


def test_safe_names():
    assert safe_name("909 Kick (tight).wav") == "909 Kick tight"
    assert safe_name("../../etc/passwd") == "etc passwd"
    assert safe_name("???") == "sound"
    assert len(safe_name("x" * 200)) == 60


def test_the_sidecar_reports_freesound_problems_as_errors_of_their_own_kind(tmp_path):
    from sound_match.server import RequestError, freesound_op

    with pytest.raises(RequestError) as e:
        freesound_op("search")({"key": "", "query": "kick", "cache": str(tmp_path)})
    assert e.value.kind == "freesound-key"


def test_use_reads_the_sound_from_soundId_not_the_request_id(tmp_path):
    # The sidecar link puts its own request number in "id"; the sound must come from soundId.
    fake = FakeFreesound([result(7)])
    out = use({"id": 3, "key": "k", "soundId": 7, "songFolder": str(tmp_path / "song"), "cache": str(tmp_path / "cache")}, fake)
    assert out["file"].startswith("samples/freesound/7 ")
