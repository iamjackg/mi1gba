#!/usr/bin/env -S uv run --script
# /// script
# requires-python = ">=3.11"
# dependencies = ["numpy"]
# ///
"""Measure the GBA's speaker with a microphone, using the ROM in sweep_rom.cpp.

    sweep.py record OUT.wav [SECONDS]   record from the PC's microphone, 70 seconds unless you say so
    sweep.py analyse IN [IR.wav]        read any kind of recording, show how loud each
                                        frequency is, and write the impulse response to IR.wav
    sweep.py data OUT.bin               the sound for the ROM: mono, signed 8-bit, 32768 Hz

The tone gets higher at a constant number of octaves per second. Comparing the recording with the
original gives the speaker's impulse response, and any distortion shows up before it, at
a different moment for each harmonic.
"""
import subprocess
import sys
import wave

import numpy as np

ROM_RATE, RATE = 32768, 48000
LOW, HIGH, LENGTH = 80, 14000, 8.0  # Hz, Hz, seconds
GAP = 1.0             # seconds of silence before each sweep, and at the end
QUIET, LOUD = 0.2, 0.9
BANDS = [100, 125, 160, 200, 250, 315, 400, 500, 630, 800, 1000, 1250, 1600, 2000, 2500, 3150, 4000, 5000, 6300, 8000, 10000, 12500]


def sweep(rate):
    t = np.arange(round(LENGTH * rate)) / rate
    k = np.log(HIGH / LOW)
    x = np.sin(2 * np.pi * LOW * LENGTH / k * (np.exp(t / LENGTH * k) - 1))
    fade = round(0.02 * rate)
    ramp = 0.5 - 0.5 * np.cos(np.pi * np.arange(fade) / fade)
    x[:fade] *= ramp
    x[-fade:] *= ramp[::-1]
    return x


def data(path):
    silence, x = np.zeros(round(GAP * ROM_RATE)), sweep(ROM_RATE)
    y = 127 * np.concatenate([silence, QUIET * x, silence, LOUD * x, silence])
    noise = np.random.default_rng(1)
    dither = noise.random(len(y)) - noise.random(len(y))  # so that rounding doesn't add harmonics
    y = np.where(y == 0, 0, np.clip(np.round(y + dither), -127, 127)).astype(np.int8)
    open(path, "wb").write(y.tobytes() + bytes(-len(y) % 4))


def record(path, seconds=70):
    print(f"Recording for {seconds} seconds. Press A on the GBA now, and keep the room quiet.")
    p = subprocess.Popen(["pw-record", "--rate", str(RATE), "--channels", "2", "--format", "s16", path])
    try:
        p.wait(timeout=float(seconds))
        sys.exit("pw-record stopped too early")
    except subprocess.TimeoutExpired:
        p.send_signal(2)
        p.wait()


def read(path):
    raw = subprocess.run(["ffmpeg", "-v", "error", "-i", path, "-ac", "2", "-ar", str(RATE), "-f", "f32le", "-"], check=True, capture_output=True).stdout
    x = np.frombuffer(raw, "<f4").reshape(-1, 2).astype(float)
    if abs(x).max() > 0.99:
        print("⚠️ The recording is too loud and got cut off. Lower the microphone's volume and try again.")
    return x[:, (x ** 2).mean(axis=0).argmax()]


def db(power):
    return 10 * np.log10(power + 1e-20)


def analyse(path, ir_path=None):
    y, x = read(path), sweep(RATE)
    if abs(y).max() < 0.001:
        sys.exit("The recording is silent. Check the microphone, and its privacy switch if it has one.")
    n = 1 << int(np.ceil(np.log2(len(y) + len(x))))
    X, Y = np.fft.rfft(x, n), np.fft.rfft(y, n)
    f = np.fft.rfftfreq(n, 1 / RATE)
    inside = (f > LOW * 1.1) & (f < HIGH * 0.95)
    power = abs(X) ** 2
    # Undo the sweep. The ROM's samples are steps, which makes high frequencies a little quieter, so undo that too.
    whole = np.fft.irfft(np.where(inside, Y * np.conj(X) / np.maximum(power, power[inside].min()) / np.sinc(f / ROM_RATE), 0), n)[:len(y)]

    # Each sweep is a sharp peak now.
    peaks, left = [], abs(whole)
    strongest = left.max()
    left = left.copy()
    while left.max() > strongest * 0.05 and len(peaks) < 40:
        at = int(left.argmax())
        peaks.append(at)
        left[max(0, at - round(4 * RATE)):at + round(4 * RATE)] = 0
    peaks.sort()
    size = [abs(whole[p]) for p in peaks]
    middle = np.sqrt(max(size) * min(size))
    if max(size) < 2 * min(size):
        sys.exit("Couldn't tell the quiet sweeps from the loud ones. Was the GBA close enough, and playing for 30 seconds or more?")

    before, after = round(0.003 * RATE), round(0.06 * RATE)
    size_fft = 16384
    q = np.fft.rfftfreq(size_fft, 1 / RATE)

    def bands(at):
        if at - before < 0 or at + after > len(whole):
            return None
        piece = whole[at - before:at + after] * np.concatenate([np.ones(before + after // 2), np.linspace(1, 0, after - after // 2)])
        p = abs(np.fft.rfft(piece, size_fft)) ** 2
        return np.array([p[(q > b / 2 ** (1 / 6)) & (q < b * 2 ** (1 / 6))].mean() for b in BANDS])

    def average(ats):
        found = [b for b in map(bands, ats) if b is not None]
        return np.mean(found, axis=0) if found else np.zeros(len(BANDS))

    groups = {"quiet": [p for p, s in zip(peaks, size) if s < middle], "loud": [p for p, s in zip(peaks, size) if s >= middle]}
    level = {k: average(v) for k, v in groups.items()}
    noise = {k: average([p + round(0.4 * RATE) for p in v]) for k, v in groups.items()}
    per_octave = LENGTH / np.log2(HIGH / LOW)
    harmonic = {k: {h: average([p - round(per_octave * np.log2(h) * RATE) for p in v]) for h in (2, 3)} for k, v in groups.items()}
    print(f"{len(groups['quiet'])} quiet sweeps and {len(groups['loud'])} loud ones, at {', '.join(f'{p / RATE:.1f}' for p in peaks)} seconds\n")
    around = [i for i, b in enumerate(BANDS) if 1000 <= b <= 3150]
    zero = {k: db(level[k][around]).mean() for k in level}
    difference = 20 * np.log10(LOUD / QUIET)
    print("Hz: dB compared to the average from 1000 to 3150 Hz. In brackets if the room's noise is too close to tell.")
    print(f"{'Hz':>6} {'quiet':>8} {'loud':>8} {'lost when loud':>15} {'distortion when loud':>21}")
    for i, b in enumerate(BANDS):
        cells = []
        for k in ("quiet", "loud"):
            text = f"{db(level[k][i]) - zero[k]:.1f}"
            cells.append(f"[{text}]" if level[k][i] < 4 * noise[k][i] else text)
        lost = db(level["quiet"][i]) + difference - db(level["loud"][i])
        # A harmonic is measured at its own frequency, so look up the one that this tone makes.
        bent = 0
        for h, v in harmonic["loud"].items():
            if b * h < HIGH * 0.9:
                j = int(np.argmin([abs(np.log(c / (b * h))) for c in BANDS]))
                bent += max(0, v[j] - noise["loud"][j])
        print(f"{b:>6} {cells[0]:>8} {cells[1]:>8} {lost:>14.1f} {100 * np.sqrt(bent / level['loud'][i]):>20.1f}%")
    if ir_path:
        best = groups["quiet"][0] if not groups["loud"] else max(groups["loud"], key=lambda p: abs(whole[p]))
        ir = whole[max(0, best - before):best + after]
        with wave.open(ir_path, "wb") as w:
            w.setparams((1, 2, RATE, 0, "NONE", None))
            w.writeframes((ir / abs(ir).max() * 32000).astype("<i2").tobytes())


if __name__ == "__main__":
    commands = {"data": data, "record": record, "analyse": analyse}
    if len(sys.argv) < 3 or sys.argv[1] not in commands:
        sys.exit(__doc__)
    commands[sys.argv[1]](*sys.argv[2:])
