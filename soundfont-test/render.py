#!/usr/bin/env -S uv run --script
# /// script
# requires-python = ">=3.11"
# dependencies = []
# ///
"""Render Monkey Island 1's MT-32 music with General MIDI soundfonts, to compare them by ear.

    render.py [--floppy ZIP] [--cd ZIP] [--mt32-to-gm MIDIDRV_CPP] [--out DIR]

The music comes from the "RO" sounds of the VGA floppy version. Each tune is written as
NAME.mid and as one recording per soundfont, next to the CD's recording of the same
tune. The recordings are limited to what the GBA can play: mono, 8 bits, 18157 Hz
and 12 voices. They're all brought to the same average volume.
"""
import argparse
import re
import struct
import subprocess
import tempfile
import zipfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

HOME = Path.home()
RATE = 18157
VOICES = 12
MEAN_DB = -20
SOUNDFONTS = {"timgm6mb": "/usr/share/sounds/sf2/TimGM6mb.sf2", "sc55": "/usr/share/scummvm/Roland_SC-55.sf2"}
# MT-32 sound: (name, CD track, where it starts in the track in seconds). Sounds 155 to 157 repeat 154.
TUNES = {
    160: ("title", 17, 0), 154: ("part-one", 6, 0), 150: ("lechuck", 12, 0), 158: ("lookout", 17, 95.6),
    162: ("melee-map", 5, 0), 151: ("scumm-bar", 8, 0), 165: ("fortune-teller", 1, 0), 153: ("church", 4, 0),
    164: ("jail", 3, 0), 159: ("forest", 2, 0), 163: ("circus", 11, 0), 152: ("ship", 15, 0),
    166: ("monkey-island", 14, 0), 161: ("ghost-ship", 9, 0), 167: ("dock-1", 7, 0), 168: ("dock-2", 16, 0),
}
TICKS_PER_BEAT = 120  # at 120 beats a minute, like ScummVM's MidiParser_RO


def chunks(b, p, end):
    while p + 6 <= end:
        size = struct.unpack_from("<I", b, p)[0]
        if size < 6:
            return
        yield b[p + 4:p + 6], p, size
        p += size


def mt32_sounds(archive):
    """{sound: data} for the MT-32 sounds in a SCUMM v4 game."""
    with zipfile.ZipFile(archive) as z:
        files = {n.upper(): z.read(n) for n in z.namelist()}
    rooms = {}
    for name, data in files.items():
        if not name.endswith(".LEC"):
            continue
        b = data.translate(bytes(i ^ 0x69 for i in range(256)))
        for tag, p, size in chunks(b, 0, len(b)):
            for tag2, q, _ in chunks(b, p + 6, p + size) if tag == b"LE" else ():
                if tag2 == b"FO":
                    for i in range(b[q + 6]):
                        room, at = struct.unpack_from("<BI", b, q + 7 + 5 * i)
                        rooms.setdefault(room, (b, at))
    index, sounds = files["000.LFL"], {}
    for tag, p, _ in chunks(index, 0, len(index)):
        if tag != b"0N":
            continue
        for n in range(struct.unpack_from("<H", index, p + 6)[0]):
            room, at = struct.unpack_from("<BI", index, p + 8 + 5 * n)
            if room in rooms:
                b, base = rooms[room]
                q = base + at + 8
                if b[q + 4:q + 6] == b"RO":
                    sounds[n] = b[q + 6:q + struct.unpack_from("<I", b, q)[0]]
    return sounds


def varlen(n):
    out = [n & 127]
    while n := n >> 7:
        out.insert(0, n & 127 | 128)
    return bytes(out)


def midi_file(x, to_gm):
    """A standard MIDI file from an RO sound, and its length in seconds."""
    track, p, delay, ticks = bytearray(), 0, 0, 0
    while p < len(x) and x[p] not in (0, 0xFF):
        c = x[p]
        if c == 0xF0:  # a delay
            delay += x[p + 1]
            ticks += x[p + 1]
            p += 2
        elif c >> 4 == 0xA:  # a beat marker
            p += 1
        else:
            size = {0x8: 3, 0x9: 3, 0xB: 3, 0xC: 2}[c >> 4]
            event = bytearray(x[p:p + size])
            if size == 2:
                event[1] = to_gm[event[1]]
            track += varlen(delay) + event
            delay = 0
            p += size
    track += varlen(delay) + b"\xff\x2f\x00"
    head = b"MThd" + struct.pack(">IHHH", 6, 0, 1, TICKS_PER_BEAT)
    return head + b"MTrk" + struct.pack(">I", len(track)) + track, ticks / TICKS_PER_BEAT / 2


def run(*args):
    return subprocess.run(args, check=True, capture_output=True, text=True)


def like_gba(src, dst, start, length):
    cut = ["-ss", str(start), "-t", str(length), "-i", str(src)]
    level = run("ffmpeg", "-hide_banner", *cut, "-ac", "1", "-af", "volumedetect", "-f", "null", "-").stderr
    mean = float(re.search(r"mean_volume: (\S+) dB", level)[1])
    run("ffmpeg", "-v", "error", "-y", *cut, "-ac", "1", "-c:a", "pcm_u8", "-ar", str(RATE),
        "-af", f"volume={MEAN_DB - mean}dB,alimiter=limit=0.95:level=false,aresample={RATE}", str(dst))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--floppy", type=Path, default=HOME / "data/scumm/The Secret of Monkey Island (Floppy DOS VGA).zip")
    ap.add_argument("--cd", type=Path, default=HOME / "data/scumm/mi1cd/The Secret of Monkey Island (CD DOS VGA).zip")
    ap.add_argument("--mt32-to-gm", type=Path, default=HOME / "gits/scummvm/audio/mididrv.cpp")
    ap.add_argument("--out", type=Path, default=Path(__file__).parent / "out")
    args = ap.parse_args()
    table = re.search(r"_mt32ToGm\[128\] = \{(.*?)\};", args.mt32_to_gm.read_text(), re.S)[1]
    to_gm = [int(v) for line in table.splitlines() for v in re.findall(r"\d+", line.split("//")[0])]
    assert len(to_gm) == 128
    sounds = mt32_sounds(args.floppy)
    args.out.mkdir(parents=True, exist_ok=True)

    def one(item):
        n, (sound, (name, track, start)) = item
        stem = f"{n:02}-{name}"
        midi, seconds = midi_file(sounds[sound], to_gm)
        mid = args.out / f"{stem}.mid"
        mid.write_bytes(midi)
        with tempfile.TemporaryDirectory() as tmp:
            tmp = Path(tmp)
            (tmp / "setup").write_text("interp 0\n")  # like a simple mixer, without smoothing
            for label, font in SOUNDFONTS.items():
                run("fluidsynth", "-ni", "-q", "-R", "0", "-C", "0", "-g", "0.5", "-r", "44100", "-o", f"synth.polyphony={VOICES}",
                    "-f", str(tmp / "setup"), "-F", str(tmp / f"{label}.wav"), font, str(mid))
                like_gba(tmp / f"{label}.wav", args.out / f"{stem}.{label}.wav", 0, seconds + 1)
            with zipfile.ZipFile(args.cd) as z:
                (tmp / "cd.flac").write_bytes(z.read(f"Track{track}.fla"))
            like_gba(tmp / "cd.flac", args.out / f"{stem}.cd.wav", start, seconds + 1)
        return f"{stem}: {seconds:.1f}s"

    with ThreadPoolExecutor() as pool:
        for line in pool.map(one, enumerate(TUNES.items(), 1)):
            print(line)


if __name__ == "__main__":
    main()
