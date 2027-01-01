"""Turns a SCUMM v5 DOS game (MONKEY.000/.001) into one file the GBA can read in place. build.py finds the files and calls build().

The resource file is copied without its 0x69 XOR and its sounds, behind tables of
absolute offsets, so the interpreter never has to parse the index.

The sounds are stored ready to play. All of the recordings are 4-bit ADPCM (see adpcm.c), apart from the voices:
  - music, as notes for the samples of a soundfont (see notes.py), if there's a version of the game that has them
  - other music, from the CD's tracks or the special edition's copy of them
  - recorded sound effects (SBL), at their own sample rate
  - effects that only have instructions for an AdLib card, from the files adlib.py writes, or from the special edition
  - the dialogue, from the special edition, as ULC, SILK or ADPCM. The Ultimate Talkie Edition's scripts also add sound effects
Each one comes with how much louder it has to be on the GBA's speaker, which levels.cpp measures.

The hints come from the special edition's Monkey1.pak (see hints.py), and the Italian text from italian.py.
"""
import hashlib
import inspect
import math
import os
import re
import struct
import subprocess
import tempfile
import wave
import zipfile
from array import array
from concurrent.futures import ProcessPoolExecutor, ThreadPoolExecutor
from dataclasses import dataclass
from multiprocessing import get_context
from pathlib import Path

import hints
import italian
import notes
import phrases
import special
import translate
import ultimate

RATE = 18157  # exactly 304 samples per GBA video frame
MAGIC = b"SGB8"
EFFECT, LOOP, NOTES, SPOKEN, ULC, SILK = 1, 2, 4, 8, 16, 32  # flags
CLIP = struct.Struct("<5I")  # sound, offset, length, flags | increment << 8, boost
ULTIMATE = 1  # a flag in the header: the scripts are the Ultimate Talkie Edition's
LANGUAGES = ["english", "italian"]  # in the order of the ones in src/scumm.h. The first one is the scripts' own
CLIPS_FIELD = 6  # where the number of them is in the header
MUSIC_LEVEL = -11  # average, in dB below full scale
SPEAKER_LEVEL = -17  # the same for what can be heard of the music on the GBA's speaker
SAME = 64  # a sound's boost, if it's as loud on the speaker as on headphones
BUSY = 72  # out of 127. Few samples of the music may be louder than this, because soundInit() rounds off the ones over 96
MAX_EFFECT_BOOST = 9  # dB: low rumbles would need a lot more, and it would only distort them

# The floppy version's MT-32 music has the numbers of the CD version's sounds plus 50.
MT32 = 50
# The Ultimate Talkie Edition's numbers are the ones of the CD's tracks plus 150, except for this one, which starts in the middle of a track.
TALKIE, TALKIE_NUMBERS = 150, {108: 160}
REPEATING = {108, 114}  # music that repeats, but the CD's version doesn't
# CD tracks with background noises: (start, length) in seconds of a part that can repeat.
AMBIENCE = {21: (4, 32.014), 22: (4, 30), 23: (4, 30), 24: (4, 30)}
FADE = 2  # seconds between the end of that part and its start
# The special edition's copies of the tracks have the numbers of the CD's plus one, and start a bit earlier.
SPECIAL_TRACK, SPECIAL_START = 1, 0.049
# Effects that go on until they're stopped, out of the ones that are only instructions for an AdLib card.
ENDLESS = {4, 30, 32, 36, 48, 66, 74, 76, 98}
SPECIAL_FADE = 0.25
CARTRIDGE, PROGRAM = 32 << 20, 256 << 10  # bytes, and how much of them our own code can take
WORST_RATE = 4000

# Scripts whose lines get a voice if it isn't for the whole game, as (kind of script, room, number). It's the conversation with the lookout when Guybrush arrives.
INTRO = {("L", 38, 203)}
# The number of a line is LINE | where its text is * PARTS * SPEAKERS | speaker * PARTS | part, like in voiceStart() in src/sound.cpp. If the line has a number in it, it's
# LINE | NUMBERED | where its text is % TEXTS * NUMBERS | that number.
# The Ultimate Talkie Edition's lines come with a number of their own, and theirs are LINE | that number.
LINE, PARTS, SPEAKERS = 1 << 30, 8, 4
NUMBERED, NUMBERS, TEXTS = 1 << 29, 1 << 16, 8191
# Who can say the same line: the first pirate is everybody who doesn't share one with Guybrush.
WHO = {"GUY": 1, "SO2": 2, "SO3": 3}
SAYS = {0x14, 0x94, 0xD8, 0x27, 0x7A, 0xFA}  # commands with text that somebody can say, now or later
# With this rate and bitrate, the whole game's dialogue would fit on a cartridge as ULC, and it sounds better than ADPCM at the same size.
ULC_KBPS, ULC_BLOCK, ULC_HEADER = 22, 256, 24
SILK_KBPS = 16  # the encoder thinks that the rate is 16000 Hz, so it's 13% more
VOICE_RATE = {"ulc": RATE * 3 // 4, "silk": RATE, "adpcm": RATE}
VOICE_LEVEL = -14
VOICE_SPEAKER_LEVEL = -14  # what can be heard of them on the GBA's speaker, before voicelimit.cpp turns the peaks down. The music is at SPEAKER_LEVEL - 12
VOICE_SPEAKER_PEAK = 100  # out of 127, see voicelimit.cpp. Codecs make some peaks louder, and there's music too
# The speaker can't play low notes, and without them, there's space to make the rest louder. Consonants are around 2800 Hz.
# It has to be in floating point: with 16-bit samples, the equalizer would cut off the peaks that it makes too loud.
VOICE_EQ = "aformat=fltp,highpass=f=200,lowshelf=f=500:g=-6,equalizer=f=2800:t=o:w=1.6:g=4"
PAUSE = 150  # milliseconds after a line, if it doesn't have its own. The special edition has 100, but that sounds rushed

# Seconds to keep of tracks that the game always stops early.
KEEP = {110: 100}
# Music that no script plays.
UNUSED = {120}


def u16(b, p):
    return struct.unpack_from("<H", b, p)[0]


def u32(b, p):
    return struct.unpack_from("<I", b, p)[0]


def blocks(buf, start, end):
    p = start
    while p + 8 <= end:
        size = struct.unpack_from(">I", buf, p + 4)[0]
        yield buf[p:p + 4].decode("latin1"), p, size
        if size < 8:
            break
        p += size


class Game:
    """The two files of a SCUMM v5 game, with the index parsed."""

    def __init__(self, index, data):
        unxor = bytes(b ^ 0x69 for b in range(256))
        idx, dat = index.translate(unxor), data.translate(unxor)
        self.index_file, self.dat = index, dat
        loff = {}
        for tag, p, _ in blocks(dat, 8, len(dat)):
            if tag == "LOFF":
                for i in range(dat[p + 8]):
                    room, off = struct.unpack_from("<BI", dat, p + 9 + 5 * i)
                    loff[room] = off
                break
        self.dirs = {}
        for tag, p, _ in blocks(idx, 0, len(idx)):
            n = u16(idx, p + 8)
            if tag in ("DSCR", "DSOU", "DCOS", "DCHR"):
                rooms = idx[p + 10:p + 10 + n]
                offs = struct.unpack_from(f"<{n}I", idx, p + 10 + n)
                # 0 marks a missing resource: no block can start at the file's first byte.
                self.dirs[tag] = [loff[r] + o if r in loff else 0 for r, o in zip(rooms, offs)]
            elif tag == "DOBJ":
                state_owner = idx[p + 10:p + 10 + n]
                classes = idx[p + 10 + n:p + 10 + 5 * n]
                self.objects = classes + state_owner
                self.num_objects = n
        self.rooms = [loff.get(r, 0) for r in range(max(loff) + 1)]

    def sound_parts(self, n):
        """The versions of a sound for different sound cards, by tag. {"CD": ...} for CD audio."""
        p = self.dirs["DSOU"][n]
        if not p:
            return {}
        if self.dat[p + 8:p + 12] != b"SOU ":
            return {"CD": self.dat[p + 24:p + 29]}
        # In here, sizes leave out the 8-byte header.
        end = p + 16 + struct.unpack_from(">I", self.dat, p + 12)[0]
        p += 16
        parts = {}
        while p + 8 <= end:
            size = struct.unpack_from(">I", self.dat, p + 4)[0]
            parts[self.dat[p:p + 4].decode("latin1")] = self.dat[p + 8:p + 8 + size]
            p += 8 + size
        return parts


def without_sounds(dat):
    """The resource file without its SOUN blocks, and a function that converts offsets to match."""
    kept, cuts, start = bytearray(), [], 0
    for tag, p, size in blocks(dat, 8, len(dat)):
        for tag2, q, size2 in blocks(dat, p + 8, p + size) if tag == "LFLF" else ():
            if tag2 == "SOUN":
                kept += dat[start:q]
                start = q + size2
                cuts.append((q, size2))
    kept += dat[start:]
    return bytes(kept), lambda offset: offset - sum(size for q, size in cuts if q < offset)


def ffmpeg(args, filters, fmt, data=None, rate=RATE):
    return subprocess.run(["ffmpeg", "-v", "error", *args, "-ac", "1", "-af", filters, "-ar", str(rate), "-f", fmt, "-"],
                          check=True, capture_output=True, input=data).stdout


def loudness(pcm):
    """The average, in dB below full scale."""
    return 20 * math.log10(max(1, math.sqrt(sum(v * v for v in pcm) / max(1, len(pcm)))) / 32768)


def sharpen_filter(taps=8, points=256):
    """The player draws straight lines between samples, which makes high frequencies quieter: by
    sinc(f / rate) squared, or 8 dB at the highest one. This filter makes them louder by the same amount."""
    def wanted(f):
        return (math.pi * f / math.sin(math.pi * f)) ** 2
    middle = [(i + 0.5) / points / 2 for i in range(points)]  # in cycles per sample
    half = [sum(wanted(f) * math.cos(2 * math.pi * f * k) for f in middle) / points for k in range(taps + 1)]
    # Tapered, so that cutting it short doesn't add ripples.
    half = [c * (0.5 + 0.5 * math.cos(math.pi * k / (taps + 1))) for k, c in enumerate(half)]
    total = half[0] + 2 * sum(half[1:])
    return [half[abs(k)] / total for k in range(-taps, taps + 1)]


SHARPEN = sharpen_filter()


def sharpen(pcm):
    side = len(SHARPEN) // 2
    padded = [0] * side + list(pcm) + [0] * side
    return [sum(c * v for c, v in zip(SHARPEN, padded[i:i + len(SHARPEN)])) for i in range(len(pcm))]


def louder(data, level=None, rate=RATE):
    """16-bit samples brought to a level. Without one, quiet sounds are raised more than loud ones."""
    pcm = array("h", data)
    now = loudness(pcm)
    gain = level - now if level is not None else max(0, (-8 - now) / 2)
    if rate != RATE:
        pcm = sharpen(pcm)
    data = array("f", (v / 32768 for v in pcm)).tobytes()
    return ffmpeg(["-f", "f32le", "-ar", str(rate), "-ac", "1", "-i", "-"], f"volume={gain:.2f}dB,alimiter=limit=0.95:level=false", "s16le", data, rate)


def encode(pcm, encoder, rate=RATE):
    """(how far to go in a recording for each sample that's played, in 1/65536ths, and its data)"""
    assert rate <= RATE  # the player decodes at most one sample for each one that it plays
    return round(rate / RATE * 65536), subprocess.run([encoder], check=True, capture_output=True, input=pcm).stdout


class Tracks:
    """The CD's music: {track: file}, in a zip if there's one, or the special edition's audio folder."""

    def __init__(self, files=None, archive=None, audio=None):
        self.files, self.archive, self.audio = files or {}, archive, audio
        self.bank = bank(audio / "MusicOriginal.xwb") if audio and not files else {}

    def __contains__(self, track):
        return track in self.files or f"track{track + SPECIAL_TRACK}" in self.bank

    def pcm(self, track, start, keep):
        limit = ["-t", str(keep)] if keep else []
        # The GBA's speaker can't play the lowest notes, which would only leave less room for the others.
        filters = f"highpass=f=80,aresample={RATE}"
        if track not in self.files:
            args, data = from_bank(self.audio / "MusicOriginal.xwb", *self.bank[f"track{track + SPECIAL_TRACK}"])
            return ffmpeg([*args, "-ss", f"{max(0, start - SPECIAL_START):.3f}", *limit], filters, "s16le", data)
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(self.files[track])
            if self.archive:
                with zipfile.ZipFile(self.archive) as z:
                    data = z.read(self.files[track])
                path = Path(tmp) / path.name
                path.write_bytes(data)
            return ffmpeg(["-ss", f"{start:.3f}", *limit, "-i", str(path)], filters, "s16le")


def cd_music(tracks, track, start, keep):
    part = AMBIENCE.get(track)
    if part:
        start, keep = part[0], part[1] + FADE
    pcm = tracks.pcm(track, start, keep)
    if part:
        # Fade what comes after the end into the start.
        pcm, size, fade = array("h", pcm), round(part[1] * RATE), FADE * RATE
        after, pcm = pcm[size:size + fade], pcm[:size]
        for i, v in enumerate(after):
            pcm[i] = (pcm[i] * i + v * (fade - i)) // fade
        pcm = pcm.tobytes()
    return louder(pcm, None if part else MUSIC_LEVEL)


def at_rate(pcm, rate, encoder):
    """A piece of music with fewer samples a second, to make it smaller."""
    if rate < RATE:
        pcm = ffmpeg(["-f", "s16le", "-ar", str(RATE), "-ac", "1", "-i", "-"], f"aresample={rate}", "s16le", pcm, rate)
        pcm = louder(pcm, MUSIC_LEVEL, rate)
    return encode(pcm, encoder, rate)


def recorded(sbl, encoder):
    """An SBL sound is a Creative Voice File data block after a 19-byte header."""
    assert sbl[19] == 1 and sbl[24] == 0
    size = int.from_bytes(sbl[20:23], "little") - 2
    rate = 1000000 // (256 - sbl[23])
    pcm = array("h", ((v - 128) * 256 for v in sbl[25:25 + size])).tobytes()
    return encode(louder(pcm, rate=rate), encoder, rate)


def synthesized(path, encoder):
    return encode(louder(ffmpeg(["-i", str(path)], f"aresample={RATE}", "s16le")), encoder)


def from_special(audio, known, name, endless, encoder):
    """The special edition's version of an effect. It has a fade at the end, or in the loop if it's endless."""
    args, data = from_bank(audio / "SFXNew.xwb", *known[name])
    pcm = array("h", ffmpeg(args, f"aresample={RATE}", "s16le", data))
    if endless:
        fade = min(round(SPECIAL_FADE * RATE), len(pcm) // 4)
        after, pcm = pcm[-fade:], pcm[:-fade]
        for i, v in enumerate(after):
            pcm[i] = (pcm[i] * i + v * (fade - i)) // fade
    return encode(louder(pcm.tobytes()), encoder)


def bank(path):
    """Everything in a sound bank of the special edition: {name: (format, position, size)}"""
    with open(path, "rb") as f:
        assert f.read(4) == b"WBND"
        f.seek(12)
        segments = [struct.unpack("<II", f.read(8)) for _ in range(5)]
        f.seek(segments[0][0])
        _, count, _, entry_size, name_size = struct.unpack("<II64sII", f.read(80))
        f.seek(segments[1][0])
        entries = f.read(segments[1][1])
        f.seek(segments[3][0])
        names = f.read(segments[3][1])
    found = {}
    for i in range(count):
        _, kind, at, size = struct.unpack_from("<4I", entries, i * entry_size)
        found[names[i * name_size:(i + 1) * name_size].split(b"\0")[0].decode()] = kind, segments[4][0] + at, size
    return found


def from_bank(path, kind, at, size):
    """A recording from a sound bank, as arguments for ffmpeg and its data."""
    tag, channels, rate, align = kind & 3, kind >> 2 & 7, kind >> 5 & 0x3FFFF, kind >> 23 & 0xFF
    with open(path, "rb") as f:
        f.seek(at)
        data = f.read(size)
    if tag == 0:
        assert kind >> 31, "8-bit recordings aren't supported"
        return ["-f", "s16le", "-ar", str(rate), "-ac", str(channels), "-i", "-"], data
    assert tag == 3, "only WMA is supported, or no compression"
    # The format has tables for these two, and align is an index into them.
    average = (12000, 24000, 4000, 6000, 8000, 20000, 2500)[align >> 5]
    block = (929, 1487, 1280, 2230, 8917, 8192, 4459, 5945, 2304, 1536, 1485, 1008, 2731, 4096, 6827, 5462, 1280)[align & 31]
    header = struct.pack("<HHIIHHH", 0x161, channels, rate, average, block, 16, 0)
    body = b"XWMAfmt " + struct.pack("<I", len(header)) + header + b"data" + struct.pack("<I", len(data)) + data
    return ["-f", "xwma", "-i", "-"], b"RIFF" + struct.pack("<I", len(body)) + body


def recorded_lines(listed, speech, only=None):
    """The dialogue in translate.phrases(), or in some of the scripts: {(where its text is, speaker, part): name of the recording}, and the same for lines with a number in them, as
    {(where, number): name}"""
    lines, numbered = {}, {}
    for phrase in listed:
        if phrase.op not in SAYS or only and phrase.script not in only:
            continue
        for part, text in enumerate(translate.split(phrase.text)):
            if part >= PARTS:
                break
            if b"{4}" in text and not part and text.count(b"{") == 1:
                wanted = re.compile(re.escape(" ".join(text.replace(b"{4}", b"@").decode("cp850").split())).replace("@", r"(\d+)") + "$", re.IGNORECASE)
                for line in speech.all:
                    if line.room == phrase.room and (m := wanted.match(line.text[0].replace("...", "^").replace("\u2026", "^"))) and int(m[1]) < NUMBERS:
                        numbered[phrase.at, int(m[1])] = line.recording
            for line in reversed(speech.find(phrase, part, text)):
                if line.recording:
                    lines[phrase.at, WHO.get(line.recording[:3], 0), part] = line.recording
                    if line.recording[:3] in WHO:
                        lines.setdefault((phrase.at, 0, part), line.recording)
    return lines, numbered


def voices(folder, lines, codec, encoder, ulc, silk, limiter, cache, listed):
    """The recordings of some lines, from {key: name}: [(key, how loud it should be on
    the speaker, flags, increment, length, data)]"""
    pauses = {line.recording: line.pause for line in listed}
    speech, others = bank(folder / "Speech.xwb"), bank(folder / "SFXNew.xwb")
    lines = {key: name for key, name in lines.items() if name in speech or name in others or name in ultimate.MIXES}  # the list has one that isn't there
    rate = VOICE_RATE[codec]
    tool = {"ulc": ulc, "silk": silk, "adpcm": encoder}[codec]
    settings = repr((codec, rate, ULC_KBPS, ULC_BLOCK, SILK_KBPS, VOICE_LEVEL, VOICE_SPEAKER_LEVEL, VOICE_SPEAKER_PEAK, VOICE_EQ, PAUSE,
                     *(inspect.getsource(f) for f in (voices, from_bank, ffmpeg, loudness, sharpen_filter, sharpen, louder, encode)),
                     *(hashlib.sha256(Path(p).read_bytes()).hexdigest() for p in (limiter, encoder, tool))))

    def source(name):
        known, path = (speech, folder / "Speech.xwb") if name in speech else (others, folder / "SFXNew.xwb")
        return from_bank(path, *known[name])

    def original(name):
        """A recording as arguments for ffmpeg and its data, or several mixed together."""
        if name not in ultimate.MIXES:
            return source(name)
        mixed = array("f")
        for part, start, length, delay in ultimate.MIXES[name]:
            args, data = source(part)
            trim = f"atrim=start={start}" + (f":duration={length}" if length else "")
            pcm = array("f", ffmpeg(args, f"aformat=fltp,{trim},asetpts=N/SR/TB,adelay={round(delay * 1000)}", "f32le", data))
            if len(pcm) > len(mixed):
                pcm, mixed = mixed, pcm
            for i, v in enumerate(pcm):
                mixed[i] += v
        return ["-f", "f32le", "-ar", str(RATE), "-ac", "1", "-i", "-"], mixed.tobytes()

    def prepare(name):
        recording, data = original(name)
        spoken = name in speech or name in ultimate.SPOKEN_MIXES
        if not spoken:
            increment, data = encode(louder(ffmpeg(recording, "alimiter=limit=0.95:level=false", "s16le", data)), encoder)
            return 0, SPOKEN | EFFECT, increment, 2 * (len(data) - 4), data[:3] + b"\0" + data[4:]
        # Evens out the volume, so that quiet words can be heard over the music.
        data = ffmpeg(recording,
                      VOICE_EQ + ",acompressor=threshold=-22dB:ratio=3:attack=5:release=100", "f32le", data)
        limited = subprocess.run([limiter, str(VOICE_SPEAKER_LEVEL), str(VOICE_SPEAKER_PEAK)], check=True, capture_output=True, input=data)
        data, heard = limited.stdout, float(limited.stderr)
        if rate != RATE:
            data = ffmpeg(["-f", "f32le", "-ar", str(RATE), "-ac", "1", "-i", "-"], "aformat=fltp", "f32le", data, rate)
            data = array("f", sharpen(array("f", data))).tobytes()
        gain = VOICE_LEVEL - loudness([v * 32768 for v in array("f", data)])
        # ULC and SILK make some peaks a bit louder, so this leaves space for them.
        data = ffmpeg(["-f", "f32le", "-ar", str(rate), "-ac", "1", "-i", "-"], f"volume={gain:.2f}dB,alimiter=limit=0.85:level=false", "s16le", data, rate)
        length = len(data) // 2
        if codec == "ulc":
            with tempfile.TemporaryDirectory() as tmp:
                wav, out = Path(tmp) / "line.wav", Path(tmp) / "line.ulc"
                with wave.open(str(wav), "wb") as w:
                    w.setparams((1, 2, rate, 0, "NONE", ""))
                    w.writeframes(data)
                subprocess.run([ulc, wav, out, str(ULC_KBPS), f"-blocksize:{ULC_BLOCK}"], check=True, capture_output=True)
                encoded = out.read_bytes()
            length = ULC_BLOCK * u32(encoded, 8)
            assert u32(encoded, 20) == ULC_HEADER
            data = b"\0" * 4 + encoded[ULC_HEADER:]
            flags, increment = SPOKEN | ULC, round(rate / RATE * 65536)
        elif codec == "silk":
            flags, increment = SPOKEN | SILK, 65536
            encoded = subprocess.run([silk, str(SILK_KBPS)], check=True, capture_output=True, input=data).stdout
            data = encoded[:2] + b"\0\0" + encoded[2:]
        else:
            flags, (increment, data) = SPOKEN, encode(data, encoder, rate)
        # The fourth byte is the pause, in 60ths of a second. The parts that a line is made from follow each other right away.
        pause = 0 if name in ultimate.MIXES else pauses.get(name) or PAUSE
        return heard, flags, increment, length, data[:3] + bytes([min(255, round(pause * 60 / 1000))]) + data[4:]

    def cached(name):
        known = speech if name in speech else others
        path = cache / (hashlib.sha256(repr((settings, name, known.get(name), pauses.get(name), ultimate.MIXES.get(name))).encode()).hexdigest()[:32] + ".line")
        layout = struct.Struct("<dIII")
        if not path.exists():
            *numbers, data = prepare(name)
            part = path.with_suffix(".part")
            part.write_bytes(layout.pack(*numbers) + data)
            part.rename(path)
        saved = path.read_bytes()
        return *layout.unpack_from(saved), saved[layout.size:]

    cache.mkdir(parents=True, exist_ok=True)
    names = sorted(set(lines.values()))
    with ProcessPoolExecutor(mp_context=get_context("fork")) as pool:
        ready = dict(zip(names, pool.map(Shared(cached), names, chunksize=8)))
    return [(key, *ready[name]) for key, name in lines.items()]


class Shared:
    """A function for the processes of a pool, which are copies of this one, because functions inside of others can't be sent to them."""
    functions = []

    def __init__(self, function):
        self.at = len(self.functions)
        self.functions.append(function)

    def __call__(self, *args):
        return self.functions[self.at](*args)


def special_effect(folder, name, start, length, encoder):
    args, data = from_bank(folder / "SFXNew.xwb", *bank(folder / "SFXNew.xwb")[name])
    trim = f"atrim=start={start}" + (f":duration={length}" if length else "")
    return encode(louder(ffmpeg(args, trim, "s16le", data)), encoder)


def all_sounds(game, tunes, tracks, adlib, special_audio, ultimate_effects, ambience, encoder):
    """{sound: (flags, increment, data)}, and the music that isn't compressed yet: {sound: (flags, samples)}. The size of that depends on how much space is left."""
    empty = lambda: (0, b"")
    known = bank(special_audio / "SFXNew.xwb") if special_audio else {}
    remade = {int(m[1]): name for name in known if (m := re.match(r"(\d+)_sound_ADL_[a-z-]+(-\d+)?$", name))}
    # Both fires have the same instructions, but the special edition only has a recording of one.
    by_data = {game.sound_parts(n).get("ADL "): name for n, name in remade.items()}
    jobs, music, missing = {}, {}, []
    with ThreadPoolExecutor() as pool:
        for n in range(len(game.dirs["DSOU"])):
            parts = game.sound_parts(n)
            track = parts["CD"][0] if "CD" in parts else None
            if ultimate_effects and n in ultimate.EFFECTS:
                if special_audio:
                    jobs[n] = (EFFECT, pool.submit(special_effect, special_audio, *ultimate.EFFECTS[n], encoder))
            elif ultimate_effects and n == ultimate.CD_TEST:
                jobs[n] = (NOTES, pool.submit(lambda: (0, b"\xFE" * 4 + b"\xFF")))  # two seconds of silence
            elif ultimate_effects and n in ultimate.BACKGROUND and not ambience:
                jobs[n] = (NOTES, pool.submit(empty))
            elif n in tunes:
                commands, repeats = tunes[n]
                jobs[n] = (NOTES | (LOOP if repeats else 0), pool.submit(lambda c=commands: (0, c)))
            elif n in UNUSED:
                continue
            elif track in AMBIENCE and not ambience:
                # Starting these has to stop the music of the last room, which empty music does.
                jobs[n] = (NOTES, pool.submit(empty))
            elif track is not None and tracks and track in tracks:
                _, loops, m, s, f = parts["CD"]
                key = ("cd", track, m, s, f, KEEP.get(n))
                job = jobs[key] = jobs.get(key) or pool.submit(cd_music, tracks, track, m * 60 + s + f / 75, KEEP.get(n))
                music[n] = LOOP if loops == 0xFF else 0, job
            elif track is not None:
                jobs[n] = (NOTES, pool.submit(empty))
                missing.append(n)
            elif "SBL " in parts:
                job = jobs.get(parts["SBL "]) or pool.submit(recorded, parts["SBL "], encoder)
                jobs[parts["SBL "]] = job
                jobs[n] = (EFFECT, job)
            elif adlib and (found := [f for f in (adlib / f"{n}.wav", adlib / f"{n}.loop.wav") if f.exists()]):
                job = jobs.get(parts["ADL "]) or pool.submit(synthesized, found[0], encoder)
                jobs[parts["ADL "]] = job
                jobs[n] = (EFFECT | (LOOP if ".loop" in found[0].name else 0), job)
            elif parts.get("ADL ") in by_data:
                endless = n in ENDLESS
                jobs[n] = (EFFECT | (LOOP if endless else 0), pool.submit(from_special, special_audio, known, by_data[parts["ADL "]], endless, encoder))
            elif parts:
                missing.append(n)
    if missing:
        print("  silent sounds:", *missing)
    return {n: (v[0], *v[1].result()) for n, v in jobs.items() if isinstance(n, int)}, {n: (flags, job.result()) for n, (flags, job) in music.items()}


def music_that_fits(music, space, encoder):
    """The recorded music, with as many samples a second as there's space for: {sound: (flags, increment, data)}"""
    if not music:
        return {}
    pieces = {id(pcm): pcm for _, pcm in music.values()}
    seconds = sum(len(pcm) for pcm in pieces.values()) / 2 / RATE
    rate = min(RATE, int(space / seconds * 2 * 0.99))  # two samples in each byte
    if rate < WORST_RATE:
        raise SystemExit("There isn't enough space on a 32 MB cartridge for the recorded music. Leave out some of the voices, or use a version of the game that has notes.")
    print(f"  recorded music: {seconds / 60:.0f} minutes at {rate} samples a second" + (", because that's what fits" if rate < RATE else ""))
    with ThreadPoolExecutor() as pool:
        done = dict(zip(pieces, pool.map(lambda pcm: at_rate(pcm, rate, encoder), pieces.values())))
    return {n: (flags, *done[id(pcm)]) for n, (flags, pcm) in music.items()}


def set_boosts(path, table, program, heard):
    """Write how much louder each sound is in the speaker mode into a finished pack. table is where its sounds start, and
    heard has the volume of the voices."""
    out, boosts = bytearray(path.read_bytes()), {}
    parts = os.cpu_count() or 1
    with ThreadPoolExecutor(parts) as pool:
        run = lambda i: subprocess.run([program, path, str(i), str(parts)], check=True, capture_output=True, text=True).stdout.splitlines()
        lines = [line.split() for part in pool.map(run, range(parts)) for line in part]
    for sound, flags, level, on_speaker, busy in lines:
        if int(flags) & EFFECT:
            # As loud next to the music as they are on headphones.
            db = min(MAX_EFFECT_BOOST, max(0, float(level) - float(on_speaker) + SPEAKER_LEVEL - MUSIC_LEVEL))
        elif int(flags) & SPOKEN:
            db = heard[int(sound)] - float(on_speaker)
        else:
            # Only 6% of the samples may go over BUSY.
            db = min(SPEAKER_LEVEL - float(on_speaker), 20 * math.log10(BUSY / int(busy)))
        boosts[int(sound)] = db
    for at in range(table, table + CLIP.size * u32(out, 4 * CLIPS_FIELD), CLIP.size):
        db = boosts.get(u32(out, at), 0)
        struct.pack_into("<I", out, at + CLIP.size - 4, round(SAME * 10 ** (db / 20)))
    path.write_bytes(out)
    print("  dB louder on the speaker:", *(f"{n}:{db:+.1f}" for n, db in sorted(boosts.items()) if n < LINE))
    if spoken := [db for n, db in boosts.items() if n >= LINE]:
        print(f"  voices: {min(spoken):+.1f} to {max(spoken):+.1f} dB louder on the speaker")


def translation(found, pictures, advice, start):
    """The text of another language, for Translation in src/scumm.h: [(where the original is in the pack, its text)], the pictures with the names of the parts of the game,
    or b"" for the ones that are the same, and the hints. start is where all of this goes."""
    at = start + 4 * (2 + len(pictures)) + 8 * len(found)
    data, places = bytearray(), {b"": 0}
    for part in (advice, *pictures, *(b for _, b in found)):
        if part not in places:
            places[part] = at + len(data)
            data += part
    head = struct.pack(f"<{2 + len(pictures)}I", len(found), places[advice], *(places[p] for p in pictures))
    return head + b"".join(struct.pack("<2I", at, places[b]) for at, b in found) + data


@dataclass
class Sources:
    """What build.py has found. Only game is needed, and everything else can be None."""
    game: tuple  # the contents of the CD version's MONKEY.000 and MONKEY.001
    installer: ultimate.Installer = None  # for its notes, and also for its scripts with use_ultimate
    use_ultimate: bool = False
    floppy: Path = None  # a folder or a zip with any floppy version that has music for the MT-32, for its notes
    soundfont: Path = None  # without one, the notes aren't used
    tracks: Tracks = None  # recordings of the music
    adlib: Path = None  # a folder that adlib.py has filled
    audio: Path = None  # the special edition's folder with the recordings
    pak: Path = None  # its Monkey1.pak, for the hints
    italian: "italian.Italian" = None


def find_tunes(sources, game):
    """The music that there are notes for: {sound: commands and whether it repeats}, and its instruments."""
    if not sources.soundfont:
        return {}, None
    found, repeats = {}, {}
    if sources.installer:
        with_notes = Game(*sources.installer.changed(*sources.game))
        for n in range(len(game.dirs["DSOU"])):
            if "CD" not in (parts := game.sound_parts(n)):
                continue
            number = TALKIE_NUMBERS.get(n, TALKIE + parts["CD"][0])
            if number < len(with_notes.dirs["DSOU"]) and "GMD " in (theirs := with_notes.sound_parts(number)):
                found[n], repeats[n] = notes.midi_events(theirs["GMD "]), parts["CD"][1] == 0xFF or n in REPEATING
    if sources.floppy:
        for n, x in notes.mt32_sounds(sources.floppy).items():
            if "CD" in game.sound_parts(n - MT32):
                found[n - MT32], repeats[n - MT32] = notes.events(x), x[-1] == 0xFF
    if not found:
        return {}, None
    instruments = notes.Bank(notes.SoundFont(sources.soundfont))
    tunes = {}
    for n, (commands, stats) in notes.compile_tunes(dict(sorted(found.items())), instruments).items():
        tunes[n] = commands, repeats[n]
        print(f"  tune {n}: {stats}")
    return tunes, instruments


def build(sources, out_path, voiced="all", codec="silk", ambience=False, tools=Path("build"), cache=Path("build/voice-cache")):
    """Writes the pack. voiced is "all", "intro" or "none"."""
    encoder = tools / "adpcm"
    game = original = Game(*sources.game)
    listed = original_text = translate.phrases(original)
    if sources.use_ultimate:
        game = Game(*sources.installer.changed(*sources.game))
        listed = translate.phrases(game)
        # Some of its sounds are empty until the installer replaces them. The ones that it adds are music for sound cards, and ultimate.EFFECTS.
        game.sound_parts = lambda n: original.sound_parts(n) if n < len(original.dirs["DSOU"]) else {}
    dat, moved = without_sounds(game.dat)
    tunes, bank = find_tunes(sources, original)
    sounds, music = all_sounds(game, tunes, sources.tracks, sources.adlib, sources.audio, sources.use_ultimate, ambience, encoder)
    lines = []
    if voiced != "none":
        speech = special.Speech(special.lines(sources.audio))
        if sources.use_ultimate:
            wanted = {LINE | n: name for n, name in sources.installer.lines(dat).items()}
        else:
            static, numbered = recorded_lines(listed, speech, INTRO if voiced == "intro" else None)
            wanted = {(at, "line", who, part): name for (at, who, part), name in static.items()} | {(at, "number", number, 0): name for (at, number), name in numbered.items()}
        lines = voices(sources.audio, wanted, codec, encoder, tools / "ulcencodetool", tools / "silkpack", tools / "voicelimit", cache, speech.all)

    advice = hints.pack(sources.pak) if sources.pak else b""
    translated, pictures, advice_italian = [], [b""] * len(italian.PARTS), b""
    if sources.italian:
        translated = [(p.at, bytes(game.dat[p.at:p.at + len(p.text) + 1]), new + b"\0") for p in listed if (new := sources.italian.phrase(p)) is not None and new != p.text]
        if sources.italian.floppy:
            pictures = [sources.italian.picture(translate.picture(game.dat, room), room) for room in italian.PARTS]
        advice_italian = hints.pack(sources.pak, hints.ITALIAN) if sources.pak else b""

    tables = [game.rooms, *(game.dirs[t] for t in ("DSCR", "DCOS", "DCHR"))]
    head = 4 * (1 + len(tables) + 7)
    size = head + 4 * sum(map(len, tables)) + CLIP.size * (len(sounds) + len(music) + len(lines)) + len(game.objects)
    data_at = (size + 15) & ~15

    text_size = sum(8 + len(new) for *_, new in translated) + sum(map(len, pictures)) + len(advice_italian)
    taken = data_at + len(dat) + sum(len(d) + 16 for d in {s[-1] for s in (*sounds.values(), *lines)}) + (len(bank.pack(0)) if bank else 0) + len(advice) + text_size
    sounds |= music_that_fits(music, CARTRIDGE - PROGRAM - taken, encoder)

    # Sounds with the same data are stored once.
    where, pos = {}, (data_at + len(dat) + 15) & ~15
    for data in [s[-1] for s in (*sounds.values(), *lines)]:
        if data not in where:
            where[data] = pos
            pos = (pos + len(data) + 15) & ~15

    instruments = bank.pack(pos) if bank else b""
    advice_at = (pos + len(instruments) + 3) & ~3
    others_at = (advice_at + len(advice) + 3) & ~3
    others, starts = bytearray(), dict.fromkeys(LANGUAGES[1:], 0)
    if sources.italian:
        starts["italian"] = others_at + 4 * len(LANGUAGES)
        text = translation([(data_at + moved(at), new) for at, _, new in sorted(translated)], pictures, advice_italian, starts["italian"])
        others += text
        print(f"  italian: {len(translated)} phrases, {len(text)} bytes")
        phrases.write(out_path.with_name("phrases.tsv"), [(old, new) for _, old, new in translated])

    def number(key):
        if sources.use_ultimate:
            return key
        at, kind, *rest = key
        at = data_at + moved(at)
        return LINE | (NUMBERED | at % TEXTS * NUMBERS | rest[0] if kind == "number" else at * PARTS * SPEAKERS | rest[0] * PARTS | rest[1])

    out = bytearray(MAGIC)
    out += struct.pack(f"<{len(tables) + 7}I", *map(len, tables), game.num_objects, len(sounds) + len(lines), data_at, pos,
                       ULTIMATE if sources.use_ultimate else 0, advice_at if advice else 0, others_at if others else 0)
    for t in tables:
        out += struct.pack(f"<{len(t)}I", *(data_at + moved(o) if o else 0 for o in t))
    clips_at = len(out)
    for n, (flags, increment, data) in sorted(sounds.items()):
        length = len(data) if flags & NOTES else 2 * (len(data) - 4)
        out += CLIP.pack(n, where[data], length, flags | increment << 8, SAME)
    heard = {}
    for n, level, flags, increment, length, data in sorted((number(key), *line) for key, *line in lines):
        assert n not in heard, "two lines have the same number"
        heard[n] = level
        out += CLIP.pack(n, where[data], length, flags | increment << 8, SAME)
    out += game.objects
    out += b"\0" * (data_at - len(out))
    out += dat
    for data, at in where.items():
        out += b"\0" * (at - len(out)) + data
    out += b"\0" * (pos - len(out)) + instruments
    out += b"\0" * (advice_at - len(out)) + advice
    if others:
        out += b"\0" * (others_at - len(out)) + struct.pack(f"<{len(LANGUAGES)}I", len(starts), *starts.values()) + others
    out_path.write_bytes(out)
    set_boosts(out_path, clips_at, tools / "levels", heard)
    music = sum(len(d) for d in where if any(not f & EFFECT and x is d for f, _, x in sounds.values()))
    spoken = sum(map(len, {line[-1] for line in lines}))
    print(f"{out_path}: {len(out)} bytes, {len(game.rooms)} rooms, {len(game.dirs['DSCR'])} scripts, "
          f"{len(sounds)} sounds ({music} bytes of music, {sum(map(len, where)) - music - spoken} of effects, {len(instruments)} of instruments), "
          f"{len(lines)} spoken lines ({spoken} bytes), {len(advice)} bytes of hints")
