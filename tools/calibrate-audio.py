#!/usr/bin/env python3
"""Measure a local chart against its audio. Output one TSV row only for a consistent small shift."""
import argparse
import hashlib
from pathlib import Path
import subprocess
import sys

import numpy as np


def read_grid(chart):
    section = None
    timing, notes = [], []
    lines = chart.read_text(encoding="utf-8-sig", errors="replace").splitlines()
    if not lines or not lines[0].startswith("osu file format v") or int(lines[0].split("v")[-1]) < 5:
        raise ValueError("Unsupported chart format")
    for line in lines:
        line = line.strip()
        if line.startswith("["):
            section = line
        elif line and not line.startswith("//"):
            values = line.split(",")
            if section == "[TimingPoints]" and float(values[1]) > 0:
                timing.append((float(values[0]), float(values[1])))
            elif section == "[HitObjects]":
                notes.append(float(values[2]))
    if not timing or len(notes) < 128:
        raise ValueError("Too few notes or timing points")
    grid = []
    for (begin, step), (end, _) in zip(timing, timing[1:] + [(notes[-1] + 1, 0)]):
        if not (20 <= step <= 10000 and -60000 <= begin <= end <= 3600000):
            raise ValueError("Unsupported beat length or duration")
        grid.extend(np.arange(begin, end - 0.5, step))
    return np.array(grid), np.unique(notes)


def flux(pcm, width):
    """Positive spectral change every millisecond, with a centred Hann window."""
    windows = np.lib.stride_tricks.sliding_window_view(np.pad(pcm, width // 2), width)[::24]
    weight = np.hanning(width).astype("f")
    last = np.zeros(width // 2 + 1)
    result = []
    for i in range(0, len(windows), 4096):
        spectrum = np.log1p(5 * np.abs(np.fft.rfft(windows[i:i + 4096] * weight)))
        result.append(np.maximum(0, np.diff(spectrum, axis=0, prepend=last[None, :])).sum(axis=1))
        last = spectrum[-1]
    return np.concatenate(result)


def peak(signal, points):
    indices = points.round().astype(int)
    # Limit the contribution from any single strong attack.
    events = signal[indices[:, None] + np.arange(-65, 66)]
    events /= np.quantile(events, 0.9, axis=1, keepdims=True) + 0.01 * signal.mean() + 1e-10
    mean = np.clip(events, 0, 6).mean(axis=0)
    smooth = np.convolve(mean, np.hanning(11) / 5, mode="same")
    i = smooth.argmax()
    return int(i - 65), smooth[i] / max(0.01, np.median(smooth))


def measure(chart, audio):
    grid, notes = read_grid(chart)
    raw = subprocess.check_output(["ffmpeg", "-nostdin", "-v", "error", "-protocol_whitelist", "file",
                                   "-i", str(audio.resolve()), "-t", "3600", "-ac", "1", "-ar", "24000",
                                   "-f", "f32le", "-"])
    pcm = np.frombuffer(raw, "<f4")
    grid, notes = [x[(x > 100) & (x < len(pcm) / 24 - 100)] for x in (grid, notes)]
    if min(len(grid), len(notes)) < 128:
        raise ValueError("Too few audible timing references")
    estimates = []
    for width in (96, 288):
        signal = flux(pcm, width)
        beat, contrast = peak(signal, grid)
        note, note_contrast = peak(signal, notes)
        sections = [peak(signal, part)[0] for part in np.array_split(grid, 8)]
        print(f"Beat {beat} ms, note {note} ms, section peaks {sections}", file=sys.stderr)
        if min(contrast, note_contrast) < 1.2 or max(sections) - min(sections) > 4 or abs(beat - note) > 3:
            raise ValueError("Weak or inconsistent transients")
        estimates.extend((beat, note))
    if max(estimates) - min(estimates) > 4:
        raise ValueError("Analysis windows disagree")
    return float(np.median(estimates))


def digest(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("chart", type=Path)
    parser.add_argument("audio", type=Path)
    parser.add_argument("--global-ms", type=float, required=True, help="Global offset used for calibration")
    parser.add_argument("--online-ms", type=int, required=True, help="Server offset before the client's sign flip")
    parser.add_argument("--response-ms", type=float, required=True, help="Measured hitsound minus judgement on a zero-offset test chart")
    args = parser.parse_args()
    try:
        attack = measure(args.chart, args.audio)
        # At a perfect hit the sound lands at response - global + online - map.
        correction = round(args.response_ms - args.global_ms + args.online_ms - attack)
        if abs(correction) > 8:
            raise ValueError("Shift exceeds 8 ms")
    except ValueError as error:
        print(f"No correction. {error}", file=sys.stderr)
        return
    print(f"Attack estimate {attack} ms, correction {correction:+d} ms", file=sys.stderr)
    if correction:
        print(digest(args.chart), digest(args.audio), args.online_ms, correction, sep="\t")


if __name__ == "__main__":
    main()
