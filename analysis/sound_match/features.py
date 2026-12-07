"""
Step 3: what a sound is like, as numbers that compare tone rather than waveforms.

`features()` takes one note (from its start, any length up to a few seconds)
and returns a fixed-length vector. Library renders and query clips go through
exactly this code. Groups and why: docs/phase7-sound-match.md, section 2.
"""
from __future__ import annotations

import numpy as np

FEATURE_VERSION = 2
SR = 22_050  # analysis rate: plenty for timbre, and quick
N_FFT = 2048
HOP = 512
ENV_HOP = 128  # finer steps for the envelope
SPECTRAL_SECONDS = 1.0  # the held part used for spectral statistics
SKIP_ONSET_S = 0.03  # the click of the attack says little about the tone
N_MFCC = 20
FLOOR_DB = 50.0  # spectra are floored this far below their peak
ENVELOPE_RANGE_DB = 30.0  # the envelope is read over its top 30 dB
N_CONTRAST_BANDS = 7  # librosa's 6 bands plus the residual
REFERENCE_HZ = 261.63  # brightness is relative to the pitch, or to C4 if there's none


def _names() -> list[tuple[str, str]]:
    names = [("shape", f"mfcc{i}.mean") for i in range(1, N_MFCC + 1)]
    names += [("spread", f"mfcc{i}.std") for i in range(1, N_MFCC + 1)]
    names += [("brightness", "centroid.octaves"), ("brightness", "rolloff.octaves")]
    names += [("brightness", f"contrast{i}") for i in range(N_CONTRAST_BANDS)]
    names += [("noise", "flatness"), ("noise", "harmonic.ratio")]
    names += [("envelope", "attack"), ("envelope", "level.0.5s"), ("envelope", "decay")]
    names += [("movement", "flux")]
    names += [("width", "side.mid")]
    return names


FEATURES = _names()
FEATURE_NAMES = [name for _, name in FEATURES]
GROUPS = [group for group, _ in FEATURES]


def _to_analysis(audio: np.ndarray, sr: int) -> tuple[np.ndarray, float]:
    """Mono at SR, set to unit RMS; and the stereo width in dB (side over mid)."""
    import librosa

    audio = np.asarray(audio, dtype=np.float32)
    if audio.ndim == 2:
        mid = audio.mean(axis=0)
        side = (audio[0] - audio[1]) / 2 if audio.shape[0] >= 2 else np.zeros_like(mid)
    else:
        mid, side = audio, np.zeros_like(audio)
    width = 10 * np.log10((np.mean(side**2) + 1e-12) / (np.mean(mid**2) + 1e-12))
    mono = librosa.resample(mid, orig_sr=sr, target_sr=SR) if sr != SR else mid
    rms = float(np.sqrt(np.mean(mono**2)))
    if rms < 1e-6:
        raise ValueError("the audio is silent")
    return mono / rms, float(np.clip(width, -40.0, 0.0))


def features(audio: np.ndarray, sr: int, f0_hz: float | None) -> np.ndarray:
    """One note, starting at its onset. audio: mono (n,) or channels-first (c, n).
    f0_hz: its pitch, or None if it has none. Returns len(FEATURE_NAMES) floats."""
    import librosa

    mono, width = _to_analysis(audio, sr)
    if mono.size < int(0.1 * SR):
        raise ValueError("the note is shorter than 0.1 s")

    # Spectral statistics over the held part.
    start = int(SKIP_ONSET_S * SR)
    held = mono[start : start + int(SPECTRAL_SECONDS * SR)]
    if held.size < N_FFT:
        held = np.pad(held, (0, N_FFT - held.size))
    spectrum = np.abs(librosa.stft(held, n_fft=N_FFT, hop_length=HOP))
    power = spectrum**2
    mel = librosa.feature.melspectrogram(S=power, sr=SR, n_mels=64)
    # Floored 50 dB below the peak: noise in a real recording fills the deep valleys between
    # harmonics that a clean synth render has, and they shouldn't decide the match.
    log_mel = librosa.power_to_db(mel + 1e-10, ref=np.max, top_db=FLOOR_DB)
    mfcc = librosa.feature.mfcc(S=log_mel, n_mfcc=N_MFCC + 1)[1:]

    reference = f0_hz if f0_hz else REFERENCE_HZ
    centroid = librosa.feature.spectral_centroid(S=spectrum, sr=SR)[0]
    rolloff = librosa.feature.spectral_rolloff(S=spectrum, sr=SR, roll_percent=0.85)[0]
    contrast = librosa.feature.spectral_contrast(S=spectrum, sr=SR, n_bands=N_CONTRAST_BANDS - 1)
    flatness = librosa.feature.spectral_flatness(S=spectrum)[0]
    harmonic, percussive = librosa.decompose.hpss(spectrum)
    harmonic_ratio = float(np.sum(harmonic**2) / (np.sum(harmonic**2) + np.sum(percussive**2) + 1e-12))

    # How much the spectrum moves: the mean change between successive frames, in dB.
    flux = float(np.mean(np.abs(np.diff(log_mel, axis=1)))) if log_mel.shape[1] > 1 else 0.0

    # Envelope over the whole note.
    env = librosa.feature.rms(y=mono, frame_length=4 * ENV_HOP, hop_length=ENV_HOP, center=True)[0]
    # Only the top 30 dB: noise and room tails change the quiet end of a decay, not its start.
    env_db = np.maximum(20 * np.log10(env + 1e-9), 20 * np.log10(env.max() + 1e-9) - ENVELOPE_RANGE_DB)
    peak_index = int(np.argmax(env))
    peak = env[peak_index]
    attack_index = int(np.argmax(env >= 0.9 * peak))
    attack_s = attack_index * ENV_HOP / SR
    t = np.arange(env.size) * ENV_HOP / SR
    at_half = min(int(0.5 * SR / ENV_HOP), env.size - 1)
    level_half = float(env_db[at_half] - env_db[peak_index])
    tail = (t >= t[peak_index]) & (t <= t[peak_index] + 0.8)
    decay = float(np.polyfit(t[tail], env_db[tail], 1)[0]) if tail.sum() >= 3 else 0.0  # dB per second

    values = [
        *mfcc.mean(axis=1),
        *mfcc.std(axis=1),
        np.log2(np.mean(centroid) / reference),
        np.log2(np.mean(rolloff) / reference),
        *contrast.mean(axis=1),
        np.log10(max(float(np.mean(flatness)), 1e-4)),  # below this, it's all "clean"
        harmonic_ratio,
        np.log10(attack_s + 0.005),
        level_half,
        float(np.clip(decay, -200.0, 50.0)),
        flux,
        width,
    ]
    out = np.asarray(values, dtype=np.float64)
    assert out.size == len(FEATURE_NAMES)
    return out
