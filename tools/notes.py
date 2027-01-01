"""Turn the MT-32 music of the VGA floppy version into something a small sample player can follow.

mt32_sounds() finds the tunes, events() and midi_events() read them, and compile_tunes() turns them into voice commands, plus the
parts of a General MIDI soundfont that they use. Pitches, volumes and envelopes are worked out
here, and every note already has its voice, so the player only follows commands and mixes.
sound.cpp describes both formats from the player's side.
"""
import math
import re
import struct
import zipfile
from array import array

CLOCK = 16777216
RATE = CLOCK / 924  # samples per second: 304 in a GBA video frame of 280896 cycles
STEP = 76           # samples between two moments when something can change
STEPS = RATE / STEP
TICKS = 240         # a second, in the MT-32 music, and in what the functions here pass around
VOICES = 12
LEVEL = -11         # average loudness of a tune, in dB below full scale
SILENT = -60        # dB: a voice this quiet can be given to another note
OVERSAMPLE = 2      # the player doesn't interpolate, and this makes up for some of it

START, RELEASE, CUT, VIBRATO, WAIT, END = 0x00, 0x10, 0x20, 0x30, 0x80, 0xFF
DRUMS = 9
BASSES = range(32, 40)  # General MIDI programs that the player can move up an octave
BASS = 1 << 23  # marks their notes, in the increment
# dB to add to a channel of a tune: {sound: {channel: dB}}. These are all organs, which were about this
# much louder than in the CD's version, compared to the melody.
BALANCE = {108: {1: -5}, 110: {3: -5}, 117: {4: -5}, 118: {3: -5}}


# The General MIDI program for each of the MT-32's instruments, from ScummVM's audio/mididrv.cpp.
TO_GM = [
    0, 1, 0, 2, 4, 4, 5, 3, 16, 17, 18, 16, 16, 19, 20, 21, 6, 6, 6, 7, 7, 7, 8, 112, 62, 62, 63, 63, 38, 38, 39, 39,
    88, 95, 52, 98, 97, 99, 14, 54, 102, 96, 53, 102, 81, 100, 14, 80, 48, 48, 49, 45, 41, 40, 42, 42, 43, 46, 45, 24, 25, 28, 27, 104,
    32, 32, 34, 33, 36, 37, 35, 35, 79, 73, 72, 72, 74, 75, 64, 65, 66, 67, 71, 71, 68, 69, 70, 22, 56, 59, 57, 57, 60, 60, 58, 61,
    61, 11, 11, 98, 14, 9, 14, 13, 12, 107, 107, 77, 78, 78, 76, 76, 47, 117, 127, 118, 118, 116, 115, 119, 115, 112, 55, 124, 123, 0, 14, 117,
]


# ---- The game's side ---------------------------------------------------------
def chunks(b, p, end):
    while p + 6 <= end:
        size = struct.unpack_from("<I", b, p)[0]
        if size < 6:
            return
        yield b[p + 4:p + 6], p, size
        p += size


def floppy(archive):
    """The files of a SCUMM v4 game, in a folder or a zip, and where its rooms are: {room: (contents of a file, position)}"""
    if archive.is_dir():
        files = {p.name.upper(): p.read_bytes() for p in archive.iterdir() if p.is_file()}
    else:
        with zipfile.ZipFile(archive) as z:
            files = {n.rsplit("/", 1)[-1].upper(): z.read(n) for n in z.namelist()}
    rooms = {}
    for name, data in sorted(files.items()):  # italian_floppy.map depends on the order of the rooms
        if not name.endswith(".LEC"):
            continue
        b = data.translate(bytes(i ^ 0x69 for i in range(256)))
        for tag, p, size in chunks(b, 0, len(b)):
            for tag2, q, _ in chunks(b, p + 6, p + size) if tag == b"LE" else ():
                if tag2 == b"FO":
                    for i in range(b[q + 6]):
                        room, at = struct.unpack_from("<BI", b, q + 7 + 5 * i)
                        rooms.setdefault(room, (b, at))
    return files, rooms


def mt32_sounds(archive):
    """{sound: data} for the MT-32 ("RO") sounds in a SCUMM v4 game."""
    files, rooms = floppy(archive)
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


def events(x):
    """(tick, MIDI message) for each message of an RO sound, with General MIDI instruments, then
    (tick, None) at its end. The music repeats if the last byte is 0xFF."""
    p = tick = 0
    while p < len(x) and x[p] not in (0, 0xFF):
        kind = x[p] >> 4
        if x[p] == 0xF0:  # a delay
            tick += x[p + 1]
            p += 2
        elif kind == 0xA:  # a beat marker
            p += 1
        else:
            size = 2 if kind == 0xC else 3
            yield tick, bytes((x[p], TO_GM[x[p + 1]])) if kind == 0xC else x[p:p + size]
            p += size
    yield tick, None


def midi_events(x):
    """The same for a General MIDI file with one track, like the GMD sounds of a SCUMM v5 game."""
    p = x.index(b"MThd")
    tracks, division = struct.unpack_from(">HH", x, p + 10)
    p = x.index(b"MTrk", p) + 8
    assert tracks == 1
    now, tempo, status = 0, 500000, 0  # now is in ticks of 1/240 s, tempo in microseconds per quarter note

    def number():
        nonlocal p
        v = 0
        while True:
            p += 1
            v = v << 7 | x[p - 1] & 0x7F
            if x[p - 1] < 0x80:
                return v

    while True:
        now += number() * tempo / division * TICKS / 1000000
        if x[p] >= 0xF0:
            kind = x[p]
            p += 1
            if kind == 0xFF:
                kind = x[p]
                p += 1
            size = number()
            if kind == 0x51:
                tempo = int.from_bytes(x[p:p + size], "big")
            elif kind == 0x2F:
                yield now, None
                return
            p += size
        else:
            if x[p] >= 0x80:
                status = x[p]
                p += 1
            size = 1 if status >> 4 in (0xC, 0xD) else 2
            yield now, bytes((status,)) + x[p:p + size]
            p += size


# ---- The soundfont's side ----------------------------------------------------
ATTACK, DECAY, SUSTAIN, RELEASE_TIME, INSTRUMENT, KEYS, ATTENUATION = 34, 36, 37, 38, 41, 43, 48
COARSE, FINE, SAMPLE, LOOPS, SCALE, CUTS, ROOT = 51, 52, 53, 54, 56, 57, 58
FULL_DB = 96  # what an envelope's decay and release times refer to


class SoundFont:
    def __init__(self, path):
        self.data = d = path.read_bytes()
        self.at = {}
        self.find(0, len(d))
        def table(tag, fmt):
            at, size = self.at[tag]
            return list(struct.iter_unpack(fmt, d[at:at + size]))
        self.presets, self.preset_zones, self.preset_gens = table(b"phdr", "<20sHHHIII"), table(b"pbag", "<HH"), table(b"pgen", "<Hh")
        self.instruments, self.zones, self.gens = table(b"inst", "<20sH"), table(b"ibag", "<HH"), table(b"igen", "<Hh")
        self.samples = table(b"shdr", "<20sIIIIIBbHH")

    def find(self, p, end):
        while p + 8 <= end:
            tag, size = self.data[p:p + 4], struct.unpack_from("<I", self.data, p + 4)[0]
            if tag in (b"RIFF", b"LIST"):
                self.find(p + 12, p + 8 + size)
            else:
                self.at[tag] = (p + 8, size)
            p += 8 + size + (size & 1)

    @staticmethod
    def zone_list(zones, gens, first, last, leaf):
        """The zones of a preset or instrument, with the settings of its global zone added."""
        shared = {}
        for i in range(first, last):
            zone = dict(gens[zones[i][0]:zones[i + 1][0]])
            if leaf in zone:
                yield shared | zone
            elif i == first:
                shared = zone

    def lookup(self, bank, program, key):
        """Settings of every sample that sounds for a key."""
        def in_range(zone):
            keys = zone.get(KEYS, 0x7F00)
            return keys & 0xFF <= key <= keys >> 8
        i = next(i for i, p in enumerate(self.presets[:-1]) if (p[2], p[1]) == (bank, program))
        for outer in self.zone_list(self.preset_zones, self.preset_gens, self.presets[i][3], self.presets[i + 1][3], INSTRUMENT):
            if not in_range(outer):
                continue
            n = outer[INSTRUMENT]
            for zone in self.zone_list(self.zones, self.gens, self.instruments[n][1], self.instruments[n + 1][1], SAMPLE):
                if in_range(zone):
                    # The picked bass asks for a boost of 1000 dB. It's ignored.
                    extra = {g: outer[g] for g in (COARSE, FINE, ATTENUATION) if outer.get(g, 0) and outer[g] > -1200}
                    yield zone | {g: zone.get(g, 0) + v for g, v in extra.items()}

    def pcm(self, n):
        start, end = self.samples[n][1:3]
        at = self.at[b"smpl"][0]
        return array("h", self.data[at + 2 * start:at + 2 * end])


def seconds(zone, gen):
    return 2 ** (zone.get(gen, -12000) / 1200)


class Region:
    """One sample with its envelope, as a row in the player's table."""

    def __init__(self, zone, sample):
        self.sample = zone[SAMPLE]
        self.loops = zone.get(LOOPS, 0) in (1, 3)
        self.attack = max(1, round(seconds(zone, ATTACK) * STEPS))  # in steps
        self.decay = FULL_DB / seconds(zone, DECAY) / STEPS         # in dB a step
        self.sustain = -min(zone.get(SUSTAIN, 0) / 1000, 1) * FULL_DB
        self.release = FULL_DB / seconds(zone, RELEASE_TIME) / STEPS
        self.fastest = 0
        self.key = (self.sample, self.loops, self.attack, self.decay, self.sustain, self.release)


class Note:
    def __init__(self, region, at, increment, db):
        self.region, self.at, self.increment, self.db = region, at, increment, db
        self.off = None  # (step, dB) when it was released

    def held(self, step):
        t = step - self.at
        if t < self.region.attack:
            return 20 * math.log10((t + 1) / (self.region.attack + 1))
        return max(self.region.sustain, -(t - self.region.attack) * self.region.decay)

    def level(self, step):
        """Loudness in dB, or None when it's over."""
        if step >= self.over:
            return None
        env = self.held(step) if self.off is None else self.off[1] - (step - self.off[0]) * self.region.release
        return None if env < -FULL_DB + 1 or self.db + env < SILENT else self.db + env


# Half-band low-pass filter for doubling the sample rate: the samples in between.
TAPS = [math.sin(math.pi * (i + 0.5)) / (math.pi * (i + 0.5)) * math.cos(math.pi * (i + 0.5) / 17) ** 2 for i in range(-8, 8)]


class Bank:
    """The samples and envelopes used by all the tunes."""

    def __init__(self, soundfont):
        self.font = soundfont
        self.regions, self.numbers = [], {}
        self.found, self.waves = {}, {}

    def wave(self, n):
        """(peak, RMS) of a sample, 1 being full scale."""
        if n not in self.waves:
            pcm = self.font.pcm(n)
            self.waves[n] = max(map(abs, pcm)) / 32768, math.sqrt(sum(v * v for v in pcm) / len(pcm)) / 32768
        return self.waves[n]

    def notes(self, drums, program, key):
        """(region number, increment, dB, cut group) for each sample a key plays."""
        octave = 2 if not drums and program in BASSES else 1
        found = self.found.get((drums, program, key))
        if found is None:
            found = []
            for zone in self.font.lookup(128 if drums else 0, 0 if drums else program, key):
                head = self.font.samples[zone[SAMPLE]]
                region = Region(zone, head)
                number = self.numbers.setdefault(region.key, len(self.regions))
                if number == len(self.regions):
                    self.regions.append(region)
                cents = ((key - zone.get(ROOT, head[6])) * zone.get(SCALE, 100) + 100 * zone.get(COARSE, 0) + zone.get(FINE, 0) + head[7])
                increment = round(2 ** (cents / 1200) * head[5] * OVERSAMPLE / RATE * 65536)
                region = self.regions[number]
                region.fastest = max(region.fastest, increment * octave)
                # The specification says 1 cB, but soundfonts are made for sound cards that used 0.4.
                found.append((number, increment, -0.04 * zone.get(ATTENUATION, 0), zone.get(CUTS, 0)))
            self.found[drums, program, key] = found
        return found

    def length(self, region):
        """In samples as they're stored, or infinity."""
        head = self.font.samples[region.sample]
        return math.inf if region.loops else (head[2] - head[1]) * OVERSAMPLE

    def pack(self, base):
        """The region table followed by the samples. base is where it goes in the pack."""
        spans = {}  # the furthest a voice can move in one step, with some room for vibrato
        for r in self.regions:
            spans[r.sample, r.loops] = max(spans.get((r.sample, r.loops), 0), math.ceil(r.fastest * 1.04 * STEP / 65536) + 2)
        body, where = bytearray(), {}
        for (n, loops), span in spans.items():
            pcm = self.font.pcm(n)
            _, start, end, loop_start, loop_end = self.font.samples[n][:5]
            if loops:
                cycle = pcm[loop_start - start:loop_end - start]
                times = math.ceil(span / (len(cycle) * OVERSAMPLE))
                size = loop_start - start + len(cycle) * times
                pcm = pcm[:loop_end - start]
                while len(pcm) < size + span + 16:
                    pcm += cycle
                loop = len(cycle) * times * OVERSAMPLE
            else:
                size, loop = len(pcm), 0
                pcm += array("h", bytes(2 * (span + 16)))
            size *= OVERSAMPLE
            assert size + span < 65536
            scale = 127 / (self.wave(n)[0] * 32768)
            padded = array("h", bytes(16)) + pcm + array("h", bytes(16))
            out = array("b")
            for i in range((size + span + 1) // 2):
                between = sum(t * padded[i + 1 + k] for k, t in enumerate(TAPS))
                out.append(round(pcm[i] * scale))
                out.append(max(-127, min(127, round(between * scale))))
            where[n, loops] = (len(body), size, loop)
            body += out.tobytes()
            body += bytes(-len(body) % 4)
        table = bytearray()
        data_at = base + 32 * len(self.regions)
        for r in self.regions:
            at, size, loop = where[r.sample, r.loops]
            fade = lambda db: min(0xFFFFFFFF, round(10 ** (-db / 20) * 2 ** 32))
            table += struct.pack("<8I", data_at + at, size << 16, loop << 16, 0x7FFFFFFF // r.attack,
                                 fade(r.decay), round(10 ** (r.sustain / 20) * 0x7FFFFFFF) if r.sustain > -FULL_DB else 0, fade(r.release), 0)
        return bytes(table + body)


# ---- Tunes -------------------------------------------------------------------
def arrange(tune, bank, balance={}):
    """Give the notes of a tune, from events() or midi_events(), to voices: a list of (step, command, arguments), and its stats.
    balance is how many dB to add to each channel."""
    out, voices, holding = [], [None] * VOICES, {}
    program, volume, wheel = [0] * 16, [127] * 16, [0] * 16
    stolen = 0

    def release(voice, step):
        note = voices[voice]
        if note.off is None and note.level(step) is not None:
            note.off = (step, note.held(step))
            out.append((step, RELEASE | voice, ()))

    for tick, message in tune:
        step = round(tick / TICKS * STEPS)
        if message is None:
            break
        kind, channel = message[0] >> 4, message[0] & 15
        if kind == 0xC:
            program[channel] = message[1]
        elif kind == 0xB and message[1] == 7:
            volume[channel] = message[2]
        elif kind == 0xB and message[1] == 1:
            wheel[channel] = message[2]
            for v, note in enumerate(voices):
                if note and note.channel == channel and note.level(step) is not None:
                    out.append((step, VIBRATO | v, (vibrato(message[2]),)))
        elif kind in (8, 9):
            key = message[1]
            for v, note in holding.pop((channel, key), ()):
                if voices[v] is note:
                    release(v, step)
            if kind == 8 or not message[2]:
                continue
            for number, increment, db, group in bank.notes(channel == DRUMS, program[channel], key):
                region = bank.regions[number]
                db += 40 * math.log10(message[2] / 127) + (40 * math.log10(volume[channel] / 127) if volume[channel] else -99)
                db += balance.get(channel, 0)
                note = Note(region, step, increment, db)
                note.channel, note.group, note.number = channel, group, number
                note.bass = channel != DRUMS and program[channel] in BASSES
                note.over = step + bank.length(region) * 65536 / increment / STEP
                if group:
                    for v, other in enumerate(voices):
                        if other and other.group == group and other.channel == channel and other.at < step and other.level(step) is not None:
                            out.append((step, CUT | v, ()))
                            other.over = step
                levels = [other.level(step) if other else None for other in voices]
                free = [v for v in range(VOICES) if levels[v] is None]
                if free:  # the one that has been free for the longest
                    v = min(free, key=lambda v: voices[v].at if voices[v] else -1)
                else:  # the quietest, preferably released already
                    v = min(range(VOICES), key=lambda v: levels[v] - (12 if voices[v].off else 0))
                    if levels[v] > db + 12:
                        continue
                    stolen += 1
                voices[v] = note
                holding.setdefault((channel, key), []).append((v, note))
                out.append((step, START | v, note))
                if wheel[channel]:
                    out.append((step, VIBRATO | v, (vibrato(wheel[channel]),)))
    return out, step, stolen


def vibrato(wheel):
    """Up to 50 cents either way. The player's wave goes from -12 to 12."""
    return round(50 * wheel / 127 * math.log(2) / 1200 / 12 * 65536)


def loudness(arranged, length, bank):
    """An estimate of a tune's average loudness in dB, taking its voices as unrelated to each other."""
    total, playing = 0, {}
    todo = iter(arranged + [(length, None, None)])
    event = next(todo)
    every = 8
    for step in range(0, length, every):
        while event[0] <= step and event[1] is not None:
            if event[1] >> 4 == START >> 4:
                playing[event[1] & 15] = event[2]
            event = next(todo)
        for note in playing.values():
            # Releases were worked out already, so look at the note as it was before them.
            off, note.off = note.off, None if note.off and note.off[0] > step else note.off
            db = note.level(step)
            note.off = off
            if db is not None:
                total += (10 ** (db / 20) * bank.wave(note.region.sample)[1]) ** 2 * every
    return 10 * math.log10(total / length)


def compile_tunes(tunes, bank):
    """{sound: commands}, with some statistics for each. tunes is {sound: events}."""
    result = {}
    for n, tune in tunes.items():
        arranged, length, stolen = arrange(tune, bank, BALANCE.get(n, {}))
        gain = LEVEL - loudness(arranged, length, bank)
        out, now, clipped = bytearray(), 0, 0
        for step, command, args in arranged + [(length, END, ())]:
            while now < step:
                wait = min(step - now, END - WAIT - 1)
                out.append(WAIT | wait)
                now += wait
            out.append(command)
            if isinstance(args, Note):
                volume = round(10 ** ((args.db + gain) / 20) * bank.wave(args.region.sample)[0] * 255)
                clipped += volume > 255
                out += struct.pack("<BB", args.number, max(1, min(255, volume)))
                assert args.increment < BASS
                out += (args.increment | (BASS if args.bass else 0)).to_bytes(3, "little")
            else:
                out += bytes(args)
        count = sum(c >> 4 == START >> 4 for _, c, _ in arranged)
        result[n] = bytes(out), f"{length / STEPS:.1f}s, {count} notes, {stolen} cut short, gain {gain:.1f} dB, {clipped} too loud"
    return result
