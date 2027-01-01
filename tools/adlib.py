#!/usr/bin/env -S uv run --script
# /// script
# requires-python = ">=3.11"
# dependencies = []
# ///
"""Record the sounds that only exist as AdLib music data, using ScummVM.

    adlib.py GAME_DIR SCUMMVM OUT_DIR [--seconds S]

Each sound gets a copy of the game whose boot script only plays that sound, and
ScummVM's output is written to OUT_DIR/N.wav, without the silence around it.
Sounds that repeat until they're stopped go to N.loop.wav, which can be played
round and round.
Sounds with an SBL (recorded) version are skipped, because pack.py uses that.
"""
import argparse
import os
import struct
import subprocess
import tempfile
import time
import wave
from array import array
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

from pack import Game

RATE = 44100
QUIET = 24  # out of 32767
LOOP_LENGTH, FADE = 6 * RATE, RATE // 4
JUMP = b"\x7d\x30"  # the iMUSE message that sends a sound back to its start


def record(game, sound, scummvm, seconds):
    """What ScummVM plays for one sound: mono samples at RATE."""
    # startSound(N); do { breakHere(); } while (true)
    boot = bytes([0x1C, sound, 0x80, 0x18, 0xFC, 0xFF])
    data = bytearray(game.dat)
    at = game.dirs["DSCR"][1] + 8
    data[at:at + len(boot)] = boot
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        (tmp / "MONKEY.000").write_bytes(game.index_file)
        (tmp / "MONKEY.001").write_bytes(bytes(b ^ 0x69 for b in data))
        # An empty track stops ScummVM from complaining that there's no CD audio.
        with wave.open(str(tmp / "track1.wav"), "wb") as w:
            w.setparams((2, 2, RATE, 0, "NONE", ""))
            w.writeframes(bytes(4 * RATE))
        out = tmp / "out.raw"
        env = dict(os.environ, SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="disk", SDL_DISKAUDIOFILE=str(out), HOME=str(tmp))
        cmd = [scummvm, "-c", str(tmp / "scummvm.ini"), "-l", str(tmp / "log.txt"), "-p", str(tmp), "-e", "adlib", "--opl-driver=nuked",
               "--music-volume=256", "--sfx-volume=256", f"--output-rate={RATE}", "--gfx-mode=surfacesdl", "monkey"]
        p = subprocess.Popen(cmd, env=env, cwd=tmp, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        time.sleep(seconds)
        early = p.poll()
        p.terminate()
        text = p.communicate(timeout=10)[0].decode(errors="replace")
        if early is not None or not out.exists():
            raise RuntimeError(f"ScummVM stopped early (exit {early}) on sound {sound}:\n{text}")
        raw = out.read_bytes()
    pcm = array("h", raw[:len(raw) // 4 * 4])
    return array("h", ((a + b) // 2 for a, b in zip(pcm[::2], pcm[1::2])))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("game", type=Path)
    ap.add_argument("scummvm")
    ap.add_argument("out", type=Path)
    ap.add_argument("--seconds", type=float, default=8)
    ap.add_argument("--sounds", type=int, nargs="*")
    args = ap.parse_args()
    game = Game(*((args.game / f"MONKEY.00{n}").read_bytes() for n in range(2)))
    args.out.mkdir(parents=True, exist_ok=True)
    sounds = args.sounds or [n for n in range(len(game.dirs["DSOU"])) if (p := game.sound_parts(n)) and "ADL " in p and "SBL " not in p]

    def one(n):
        for attempt in range(4):  # ScummVM sometimes crashes on startup
            try:
                pcm = record(game, n, args.scummvm, args.seconds)
                break
            except RuntimeError:
                if attempt == 3:
                    raise
        loud = [i for i in range(0, len(pcm) - 64, 64) if max(map(abs, pcm[i:i + 64])) > QUIET]
        if not loud:
            return f"  sound {n}: silent"
        cut = pcm[max(0, loud[0] - 64):loud[-1] + 128]
        loop = JUMP in game.sound_parts(n)["ADL "] and len(cut) >= LOOP_LENGTH + FADE
        if loop:
            # Fade what comes after the end into the start.
            after, cut = cut[LOOP_LENGTH:LOOP_LENGTH + FADE], cut[:LOOP_LENGTH]
            for i in range(FADE):
                cut[i] = (cut[i] * i + after[i] * (FADE - i)) // FADE
        with wave.open(str(args.out / f"{n}{'.loop' if loop else ''}.wav"), "wb") as w:
            w.setparams((1, 2, RATE, 0, "NONE", ""))
            w.writeframes(cut.tobytes())
        return f"  sound {n}: {len(cut) / RATE:.2f}s of {len(pcm) / RATE:.1f}s, peak {max(map(abs, cut))}{', loops' if loop else ''}"

    with ThreadPoolExecutor(8) as pool:
        for line in pool.map(one, sounds):
            print(line, flush=True)


if __name__ == "__main__":
    main()
