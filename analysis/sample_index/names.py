"""What a sample's file and folder names say about it: role, loop or one-shot, tempo, key.

Sample packs name their files well ("BD_909_01.wav", "Hats/OH_tight.wav", "Bass Loop 124 Am.wav"),
so names are trusted before the sound."""
from __future__ import annotations

import re
from pathlib import PurePath

ROLES = ("kick", "snare", "clap", "hat", "cymbal", "perc", "drums", "bass", "chord", "lead", "vocal", "fx")

# Whole words (after splitting names into words) that name a role. Checked in this order for
# each word, so "bassdrum" is a kick before "bass" could match.
KEYWORDS: dict[str, tuple[str, ...]] = {
    "kick": ("kick", "kicks", "kik", "kck", "bd", "bassdrum", "kickdrum"),
    "snare": ("snare", "snares", "snr", "sd", "rim", "rimshot", "sidestick"),
    "clap": ("clap", "claps", "clp", "cp", "snap", "snaps"),
    "hat": ("hat", "hats", "hihat", "hihats", "hh", "chh", "ohh", "ch", "oh", "openhat", "closedhat"),
    "cymbal": ("cymbal", "cymbals", "crash", "ride", "splash", "china", "cym"),
    "perc": ("perc", "percs", "percussion", "tom", "toms", "conga", "congas", "bongo", "bongos", "shaker", "shakers",
             "tamb", "tambourine", "cowbell", "clave", "claves", "woodblock", "timbale", "timbales", "cabasa", "guiro"),
    "drums": ("drum", "drums", "break", "breaks", "breakbeat", "groove", "grooves", "beat", "beats", "top", "tops", "kit"),
    "bass": ("bass", "basses", "sub", "subbass", "reese", "bassline"),
    "chord": ("chord", "chords", "stab", "stabs", "pad", "pads", "keys", "piano", "rhodes", "organ", "epiano"),
    "lead": ("lead", "leads", "synth", "arp", "arps", "pluck", "plucks", "riff", "melody", "hook"),
    "vocal": ("vocal", "vocals", "vox", "voice", "acapella", "acappella", "chant", "adlib", "adlibs"),
    "fx": ("fx", "sfx", "riser", "risers", "uplifter", "downlifter", "sweep", "sweeps", "impact", "impacts",
           "whoosh", "noise", "transition", "reverse", "boom", "zap"),
}
_WORD_ROLE = {word: role for role in ROLES for word in KEYWORDS[role]}

_LOOP_WORDS = {"loop", "loops", "lp", "groove", "grooves", "break", "breaks", "beat", "beats", "top", "tops"}
_ONESHOT_WORDS = {"oneshot", "oneshots", "shot", "shots", "hit", "hits", "single"}

_NOTE_NAMES = ("C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B")
_FLATS = {"Db": "C#", "Eb": "D#", "Gb": "F#", "Ab": "G#", "Bb": "A#"}


def words(text: str) -> list[str]:
    """Lower-case words: split on anything not a letter or digit, on camelCase, and between
    letters and digits ("BD909" -> "bd", "909")."""
    text = re.sub(r"([a-z])([A-Z])", r"\1 \2", text)
    text = re.sub(r"([A-Za-z])(\d)", r"\1 \2", text)
    text = re.sub(r"(\d)([A-Za-z])", r"\1 \2", text)
    return [w for w in re.split(r"[^A-Za-z0-9#]+", text.lower()) if w]


def role_from_name(path: str | PurePath) -> str | None:
    """The role the file name names, else the nearest folder's; None if no name says."""
    p = PurePath(path)
    for part in [p.stem, *reversed(p.parent.parts)]:
        for w in words(part):
            if w in _WORD_ROLE:
                return _WORD_ROLE[w]
    return None


def kind_from_name(path: str | PurePath) -> str | None:
    """"loop" or "one-shot" if the name says so, else None."""
    p = PurePath(path)
    for part in [p.stem, *reversed(p.parent.parts)]:
        ws = set(words(part))
        if ws & _LOOP_WORDS:
            return "loop"
        if ws & _ONESHOT_WORDS or "one shot" in part.lower() or "one-shot" in part.lower():
            return "one-shot"
    return None


def bpm_from_name(path: str | PurePath) -> float | None:
    """A tempo in the file name: "124bpm", "124 BPM", or else a lone whole number from 60 to 200
    ("Drum Loop 128.wav"). Only asked about loops: a one-shot's numbers are kit or take numbers."""
    stem = PurePath(path).stem
    m = re.search(r"(\d{2,3}(?:\.\d+)?)\s*-?\s*bpm", stem, re.IGNORECASE)
    if m and 50 <= float(m.group(1)) <= 220:
        return float(m.group(1))
    for w in re.findall(r"(?<![\d.])\d{2,3}(?![\d.])", stem):
        if 60 <= int(w) <= 200:
            return float(w)
    return None


def key_from_name(path: str | PurePath) -> str | None:
    """A key in the file name: "Am", "A min", "A minor", "C#maj", "F# Major", "Ebm". Returns
    "A minor" or "C# major"; None if none (a bare note letter isn't trusted: "A" is too common)."""
    stem = PurePath(path).stem
    m = re.search(r"(?<![A-Za-z])([A-G])([#b]?)[ _-]?((?i:minor|major|min|maj|m))(?![a-z])", stem)
    if not m:
        return None
    note = m.group(1).upper() + m.group(2)
    note = _FLATS.get(note, note)
    if note not in _NOTE_NAMES:
        return None
    quality = "major" if m.group(3).lower() in ("maj", "major") else "minor"
    return f"{note} {quality}"
