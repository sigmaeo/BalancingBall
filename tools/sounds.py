"""Render the three original sound effects as mono 16 kHz PCM for the StopWatch."""

import argparse
from pathlib import Path
import wave

import numpy as np

RATE = 16000
ROOT = Path(__file__).resolve().parents[1]


def seconds(duration):
    return np.arange(round(duration * RATE)) / RATE


def hit_envelope(t, attack, decay):
    return np.minimum(1, t / attack) * np.exp(-t / decay)


def mallet(t, frequency):
    # The upper modes decay faster than the fundamental, as in a struck wooden bar.
    phase = 2 * np.pi * frequency * t
    body = np.sin(phase) * np.exp(-t / .122)
    modes = (.29 * np.sin(2.78 * phase) * np.exp(-t / .031)
             + .11 * np.sin(4.21 * phase) * np.exp(-t / .014))
    return (body + modes) * np.minimum(1, t / .006)


def celebration():
    sound = np.zeros(round(.99 * RATE))
    for onset, frequency, volume in [
        (0, 659.25, .92), (.093, 783.99, .79), (.183, 1046.50, .86),
        (.324, 880, .74), (.415, 987.77, .77), (.505, 1318.51, 1),
    ]:
        start = round(onset * RATE)
        t = seconds(len(sound[start:]) / RATE)
        tail = np.minimum(1, (t[-1] - t) / .025)
        sound[start:] += volume * mallet(t, frequency) * tail
    return sound


def band_noise(rng, length, low, high):
    noise = rng.normal(0, 1, length)
    frequencies = np.fft.rfftfreq(length, 1 / RATE)
    band = (1 - np.exp(-(frequencies / low) ** 4)) * np.exp(-(frequencies / high) ** 4)
    return np.fft.irfft(np.fft.rfft(noise) * band, n=length)


def pavement():
    rng = np.random.default_rng(108)
    t = seconds(.25)
    grit = band_noise(rng, len(t), 440, 2900) * hit_envelope(t, .0011, .018)
    rubber_phase = 2 * np.pi * (282 * t + 5.4 * (1 - np.exp(-t / .023)))
    rubber = np.sin(rubber_phase) * hit_envelope(t, .0028, .019)
    bounce = np.maximum(0, t - .069)
    echo = (band_noise(rng, len(t), 520, 2000) + .55 * np.sin(2 * np.pi * 306 * bounce))
    return .62 * grit + .44 * rubber + .16 * echo * hit_envelope(bounce, .0017, .011)


def burst():
    rng = np.random.default_rng(2079)
    t = seconds(.21)
    crack = band_noise(rng, len(t), 980, 3800) * hit_envelope(t, .0008, .009)
    puff = band_noise(rng, len(t), 310, 1700) * hit_envelope(t, .004, .028)
    skin = np.sin(2 * np.pi * (330 * t + 4.6 * (1 - np.exp(-t / .012))))
    return .79 * crack + .59 * puff + .32 * skin * hit_envelope(t, .002, .018)


def write(name, signal, peak, preview):
    signal *= np.clip(np.arange(len(signal))[::-1] / (.010 * RATE), 0, 1)
    data = np.rint(signal * (peak / np.max(np.abs(signal)))).astype("<i2").tobytes()
    (ROOT / "assets" / f"{name}.pcm").write_bytes(data)
    if preview:
        preview.mkdir(parents=True, exist_ok=True)
        with wave.open(str(preview / f"{name}.wav"), "wb") as file:
            file.setparams((1, 2, RATE, 0, "NONE", "not compressed"))
            file.writeframes(data)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--preview", type=Path)
    args = parser.parse_args()
    write("fanfare", celebration(), 6050, args.preview)
    write("aufprall", pavement(), 7200, args.preview)
    write("baeng", burst(), 7500, args.preview)
