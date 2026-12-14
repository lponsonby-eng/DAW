"""The Freesound client: search, previews, the fit check, and saving a sound into a song.

Network access goes through `fetch` (url, headers) -> bytes, so tests use a fake Freesound. The
key travels only in the Authorization header to freesound.org; it's never written anywhere.
"""
from __future__ import annotations

import json
import re
import urllib.error
import urllib.parse
import urllib.request
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from typing import Any, Callable

API = "https://freesound.org/apiv2"
MAX_RESULTS = 15
MAX_SECONDS = 120.0
ANALYSE_SECONDS = 30.0  # the fit check looks at most at this much of a preview
FIELDS = "id,name,username,license,duration,previews,tags,url"

Fetch = Callable[[str, dict[str, str]], bytes]


class FreesoundError(Exception):
    """What went wrong, worded for the musician (and Claude)."""

    def __init__(self, kind: str, message: str):
        super().__init__(message)
        self.kind = kind
        self.message = message


def http_fetch(url: str, headers: dict[str, str], timeout: float = 20.0) -> bytes:
    request = urllib.request.Request(url, headers={"User-Agent": "LiveDAW", **headers})
    try:
        with urllib.request.urlopen(request, timeout=timeout) as response:
            return response.read()
    except urllib.error.HTTPError as err:
        if err.code in (401, 403):
            raise FreesoundError("key", "Freesound refused the key: check it in Samples... > Online > Freesound key...") from err
        if err.code == 429:
            raise FreesoundError("busy", "Freesound says too many requests: wait a minute and try again.") from err
        if err.code == 404:
            raise FreesoundError("missing", "That sound isn't on Freesound any more.") from err
        raise FreesoundError("server", f"Freesound answered with an error ({err.code}): try again later.") from err
    except (urllib.error.URLError, TimeoutError, OSError) as err:
        raise FreesoundError("offline", "Can't reach freesound.org: check the internet connection.") from err


# --- Licences ---------------------------------------------------------------------------------

def licence_name(url: str) -> str | None:
    """Freesound gives licences as URLs; None for one we never offer (Sampling+, unknown)."""
    u = url.lower()
    if "publicdomain/zero" in u:
        return "CC0"
    if "/by-nc/" in u:
        return "CC BY-NC"
    if "/by/" in u:
        return "CC BY"
    return None


def licence_filter(non_commercial: bool) -> str:
    names = ['"Creative Commons 0"', '"Attribution"'] + (['"Attribution NonCommercial"'] if non_commercial else [])
    return f"license:({' OR '.join(names)}) duration:[0 TO {MAX_SECONDS:.0f}]"


# --- Fit ----------------------------------------------------------------------------------------

_NOTES = ("C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B")
_FLATS = {"Db": "C#", "Eb": "D#", "Gb": "F#", "Ab": "G#", "Bb": "A#"}


def _parse_key(text: str | None) -> tuple[int, bool] | None:
    """"A minor", "Am", "C# major", "Eb" -> (pitch class, minor)."""
    if not text:
        return None
    m = re.fullmatch(r"\s*([A-Ga-g])([#b]?)\s*(m|min|minor|maj|major)?\s*", text)
    if not m:
        return None
    name = m.group(1).upper() + m.group(2)
    name = _FLATS.get(name, name)
    if name not in _NOTES:
        return None
    return _NOTES.index(name), (m.group(3) or "").lower() in ("m", "min", "minor")


def tempo_fit(bpm: float | None, song_bpm: float | None) -> str | None:
    """"fits", "fits at half/double" or "off by N%"; None when there's nothing to compare."""
    if not bpm or not song_bpm:
        return None
    for ratio, words in ((1.0, "fits"), (0.5, "fits (half the song's tempo)"), (2.0, "fits (double the song's tempo)")):
        if abs(bpm - song_bpm * ratio) <= 0.03 * song_bpm * ratio:
            return words
    return f"off by {round(100 * (bpm - song_bpm) / song_bpm)}%"


def key_fit(key: str | None, song_key: str | None) -> str | None:
    a, b = _parse_key(key), _parse_key(song_key)
    if a is None or b is None:
        return None
    if a == b:
        return "same key"
    # The relative major or minor shares every note.
    (pa, ma), (pb, mb) = a, b
    # A minor is the relative minor of C major: 9 semitones above it.
    if (ma and not mb and (pa - pb) % 12 == 9) or (mb and not ma and (pb - pa) % 12 == 9):
        return "relative key"
    return "different key"


# --- The client ---------------------------------------------------------------------------------

class Freesound:
    def __init__(self, key: str, fetch: Fetch = http_fetch):
        if not isinstance(key, str) or not key.strip():
            raise FreesoundError("key", "No Freesound key yet: add one in Samples... > Online > Freesound key...")
        self._key = key.strip()
        self._fetch = fetch

    def _get_json(self, path: str, params: dict[str, Any]) -> Any:
        url = f"{API}/{path}?{urllib.parse.urlencode(params)}"
        try:
            return json.loads(self._fetch(url, {"Authorization": f"Token {self._key}"}))
        except json.JSONDecodeError as err:
            raise FreesoundError("server", "Freesound sent something unexpected: try again later.") from err

    def search(self, query: str, count: int = 10, non_commercial: bool = False) -> list[dict[str, Any]]:
        """Sounds matching the words, with only the licences allowed, best first."""
        if not query.strip():
            raise FreesoundError("bad-request", "Say what to search for.")
        count = max(1, min(int(count), MAX_RESULTS))
        data = self._get_json("search/text/", {"query": query, "filter": licence_filter(non_commercial), "fields": FIELDS,
                                                "page_size": count, "sort": "score"})
        results = []
        for r in data.get("results", []):
            sound = self._sound(r, non_commercial)
            if sound:
                results.append(sound)
        return results[:count]

    def sound(self, sound_id: int, non_commercial: bool = True) -> dict[str, Any]:
        r = self._get_json(f"sounds/{int(sound_id)}/", {"fields": FIELDS})
        sound = self._sound(r, non_commercial)
        if sound is None:
            raise FreesoundError("licence", "That sound's licence isn't one Live DAW uses (CC0, CC BY, or CC BY-NC when allowed).")
        return sound

    @staticmethod
    def _sound(r: dict[str, Any], non_commercial: bool) -> dict[str, Any] | None:
        """One result as the app sees it; None if its licence or preview rules it out."""
        try:
            licence = licence_name(str(r["license"]))
            preview = (r.get("previews") or {}).get("preview-hq-mp3")
            sound = {
                "id": int(r["id"]),
                "name": str(r["name"]),
                "author": str(r["username"]),
                "licence": licence,
                "seconds": round(float(r.get("duration", 0.0)), 2),
                "url": str(r.get("url") or f"https://freesound.org/s/{int(r['id'])}/"),
                "tags": [str(t) for t in (r.get("tags") or [])][:8],
                "preview": preview,
            }
        except (KeyError, TypeError, ValueError):
            return None
        if licence is None or (licence == "CC BY-NC" and not non_commercial) or not preview:
            return None
        return sound

    def preview(self, sound: dict[str, Any], cache: Path) -> Path:
        """The sound's preview, downloaded once into the cache folder."""
        cache.mkdir(parents=True, exist_ok=True)
        path = cache / f"{int(sound['id'])}.mp3"
        if not path.is_file() or path.stat().st_size == 0:
            data = self._fetch(str(sound["preview"]), {"Authorization": f"Token {self._key}"})
            if not data:
                raise FreesoundError("server", "Freesound sent an empty preview.")
            partial = path.with_suffix(".part")
            partial.write_bytes(data)
            partial.replace(path)
        return path


# --- Analysis and saving -------------------------------------------------------------------------

def read_audio(path: Path):
    """Mono float32 and its rate, from an MP3 or WAV."""
    import numpy as np
    import soundfile

    try:
        data, sr = soundfile.read(str(path), dtype="float32", always_2d=True)
    except Exception:  # an older libsndfile without MP3: let librosa find a decoder
        import librosa

        mono, sr = librosa.load(str(path), sr=None, mono=True)
        return mono.astype(np.float32), int(sr)
    return data.mean(axis=1), int(sr)


def describe(path: Path, song_bpm: float | None, song_key: str | None) -> dict[str, Any]:
    """The fit check on a preview: loop or one-shot, tempo, key, role, and how it fits the song."""
    from sample_index import sound

    mono, sr = read_audio(path)
    mono = mono[: int(sr * ANALYSE_SECONDS)]  # enough to judge a long sound, and quick
    out: dict[str, Any] = {}
    if mono.size == 0:
        return out
    kind = "loop" if sound.looks_like_loop(mono, sr) else "one-shot"
    out["kind"] = kind
    if kind == "loop":
        bpm = sound.loop_bpm(mono, sr)
        if bpm:
            out["bpm"] = bpm
            fit = tempo_fit(bpm, song_bpm)
            if fit:
                out["tempoFit"] = fit
    else:
        role = sound.role_from_sound(mono, sr)
        if role:
            out["role"] = role
    if kind == "loop" or mono.size / sr >= 1.0:
        k = sound.key(mono, sr)
        if k:
            out["key"] = k
            fit = key_fit(k, song_key)
            if fit:
                out["keyFit"] = fit
    return out


def safe_name(name: str) -> str:
    """A file name from a sound's title: letters, digits, spaces, - and _ only, at most 60."""
    cleaned = re.sub(r"[^A-Za-z0-9 _-]+", " ", re.sub(r"\.[A-Za-z0-9]{2,4}$", "", name))
    cleaned = re.sub(r"\s+", " ", cleaned).strip()[:60].strip()
    return cleaned or "sound"


def save_wav(source: Path, out: Path) -> None:
    import soundfile

    mono_or_stereo, sr = _read_keep_channels(source)
    out.parent.mkdir(parents=True, exist_ok=True)
    partial = out.with_name(out.name + ".part")
    soundfile.write(str(partial), mono_or_stereo, sr, subtype="PCM_24", format="WAV")
    partial.replace(out)


def _read_keep_channels(path: Path):
    import soundfile

    try:
        data, sr = soundfile.read(str(path), dtype="float32", always_2d=True)
        return data, int(sr)
    except Exception:
        import librosa

        data, sr = librosa.load(str(path), sr=None, mono=False)
        return (data.T if data.ndim == 2 else data), int(sr)


def credit(sound: dict[str, Any], file: str) -> dict[str, Any]:
    return {"file": file, "title": sound["name"], "author": sound["author"], "licence": sound["licence"], "url": sound["url"]}


# --- The ops --------------------------------------------------------------------------------------

def search(request: dict[str, Any], fetch: Fetch = http_fetch) -> dict[str, Any]:
    """Op "freesound-search": {key, query, count, nonCommercial, bpm, songKey, cache} ->
    {"results": [sound + fit]}. Previews are fetched in parallel and checked."""
    client = Freesound(request.get("key", ""), fetch)
    cache = Path(str(request.get("cache") or ""))
    if not str(request.get("cache") or ""):
        raise FreesoundError("bad-request", "cache must be a folder path")
    sounds = client.search(str(request.get("query", "")), int(request.get("count", 10)), bool(request.get("nonCommercial", False)))
    song_bpm = request.get("bpm")
    song_key = request.get("songKey")

    def check(sound: dict[str, Any]) -> dict[str, Any]:
        try:
            path = client.preview(sound, cache)
            return {**sound, "previewFile": str(path), **describe(path, song_bpm, song_key)}
        except FreesoundError as err:
            return {**sound, "problem": err.message}
        except Exception as err:  # an undecodable preview: still listed, without a fit
            return {**sound, "problem": f"couldn't check the preview ({type(err).__name__})"}

    with ThreadPoolExecutor(max_workers=6) as pool:
        results = list(pool.map(check, sounds))
    return {"results": results}


def use(request: dict[str, Any], fetch: Fetch = http_fetch) -> dict[str, Any]:
    """Op "freesound-use": {key, soundId, songFolder, cache, nonCommercial} -> {"file": path in the song's
    folder, "credit": {...}}. Saves the preview as a WAV under samples/freesound/."""
    client = Freesound(request.get("key", ""), fetch)
    folder = str(request.get("songFolder") or "")
    if not folder:
        raise FreesoundError("bad-request", "The song must be saved first, so the sound has a folder to go into.")
    try:
        sound_id = int(request.get("soundId"))
    except (TypeError, ValueError) as err:
        raise FreesoundError("bad-request", "soundId must be a Freesound sound id") from err
    sound = client.sound(sound_id, bool(request.get("nonCommercial", False)))
    preview = client.preview(sound, Path(str(request.get("cache") or Path(folder) / ".freesound-cache")))
    relative = f"samples/freesound/{sound['id']} {safe_name(sound['name'])}.wav"
    save_wav(preview, Path(folder) / relative)
    return {"file": relative, "credit": credit(sound, relative)}
