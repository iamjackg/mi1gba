"""Finds the text in the game's scripts, for tools/pack.py. phrases() lists it for the CD version, and old_phrases() for a floppy version.

pairs() does it for two versions with the same scripts, apart from the text. They're read a command at a time, side by side, so if a command is different, it's noticed.
"""
import struct
from collections import namedtuple

import notes

JUMP, STRING = "jump", "string"  # what can be different


class _Reader:
    """Splits a script into commands, with the same rules as step() in src/scumm.cpp."""
    known = property(lambda self: COMMANDS)

    def __init__(self, b, at, end):
        self.b, self.at, self.end = b, at, end
        self.parts = []  # of the command that's being read: numbers, (JUMP, where to) or (STRING, start, end)

    def byte(self):
        self.at += 1
        self.parts.append(self.b[self.at - 1])
        return self.b[self.at - 1]

    def bytes(self, n):
        for _ in range(n):
            self.byte()

    def variable(self):
        self.byte()
        if self.byte() & 0x20:
            self.bytes(2)

    def value(self, op, bit, size):
        self.variable() if op & bit else self.bytes(size)

    def values(self, op, sizes):
        for i, size in enumerate(sizes):
            self.value(op, 0x80 >> i, size)

    def list(self):
        while (op := self.byte()) != 0xFF:
            self.value(op, 0x80, 2)

    def jump(self):
        self.at += 2
        self.parts.append((JUMP, self.at + struct.unpack_from("<h", self.b, self.at - 2)[0]))

    def string(self):
        start = self.at
        while self.b[self.at]:
            self.at += 1 if self.b[self.at] != 0xFF else 2 if self.b[self.at + 1] in (1, 2, 3, 8) else 4
        self.at += 1
        self.parts.append((STRING, start, self.at))

    def options(self, sizes, strings=()):
        """Commands with a list of others in them, up to 0xFF. sizes is what each one takes."""
        while (op := self.byte()) != 0xFF:
            if op & 31 in strings:
                self.string()
            else:
                self.values(op, sizes.get(op & 31, ()))

    def printing(self):
        while (op := self.byte()) != 0xFF:
            if op & 15 == 15:
                self.string()
                return
            self.values(op, {0: (2, 2), 1: (1,), 2: (2,), 3: (2, 2), 8: (2, 2)}.get(op & 15, ()))

    def expression(self):
        self.variable()
        while (op := self.byte()) != 0xFF:
            if op & 31 == 1:
                self.value(op, 0x80, 2)
            elif op & 31 == 6:
                self.command()

    def command(self):
        op = self.byte()
        if op not in self.known:
            raise ValueError(f"unknown command {op:02X} at {self.at - 1}")
        self.known[op](self, op)

    def commands(self):
        """Yields where each command starts, and its parts."""
        while self.at < self.end:
            start, self.parts = self.at, []
            self.command()
            yield start, self.parts
        if self.at != self.end:
            raise ValueError(f"a script ends at {self.end}, and its last command at {self.at}")


def _compare(r, op):
    r.variable()
    r.value(op, 0x80, 2)
    r.jump()


def _zero(r, op):
    r.variable()
    r.jump()


def _draw(r, op):
    r.value(op, 0x80, 2)
    sub = r.byte()
    r.values(sub, {1: (2, 2), 2: (2,)}.get(sub & 31, ()))


def _sentence(r, op):
    if op & 0x80:
        r.variable()
    elif r.byte() == 0xFE:
        return
    r.value(op, 0x40, 2)
    r.value(op, 0x20, 2)


def _resource(r, op):
    sub = r.byte()
    if sub & 63 != 17:
        r.values(sub, (1, 2) if sub & 63 == 20 else (1,))


def _range(r, op):
    r.variable()
    r.bytes(r.byte() * (2 if op & 0x80 else 1))


def _text(r, op):
    sub = r.byte()
    if sub & 31 == 1:
        r.value(sub, 0x80, 1)
        r.string()
    elif sub & 31 == 4:
        r.variable()
        r.values(sub, (1, 1))
    else:
        r.values(sub, {2: (1, 1), 3: (1, 1, 1), 5: (1, 1)}[sub & 31])


def _cursor(r, op):
    sub = r.byte()
    if sub & 31 == 14:
        r.list()
    else:
        r.values(sub, {10: (1, 1), 11: (1, 1, 1), 12: (1,), 13: (1,)}.get(sub & 31, ()))


def _room(r, op):
    sub = r.byte()
    n = sub & 31
    if n in (13, 14):
        r.value(sub, 0x80, 1)
        r.string()
        return
    r.values(sub, {1: (2, 2), 3: (2, 2), 4: (2, 2, 2), 7: (1, 1), 8: (1, 1, 1), 9: (1, 1), 10: (2,), 11: (2, 2, 2), 12: (2, 2, 2), 15: (1,), 16: (1, 1)}.get(n, ()))
    if n == 4:
        r.values(r.byte(), (1,))
    elif n in (11, 12):
        r.values(r.byte(), (1, 1))
    elif n == 7:
        r.values(r.byte(), (1, 1))
        r.value(r.byte(), 0x40, 1)
    elif n == 15:
        r.values(r.byte(), (1, 1))
        r.values(r.byte(), (1,))


def _box(r, op):
    r.values(op, (2, 2))
    r.values(r.byte(), (2, 2, 1))


def _actor(r, op):
    r.value(op, 0x80, 1)
    r.options({0: (1,), 1: (1,), 2: (1, 1), 3: (1,), 4: (1,), 5: (1, 1), 6: (1,), 7: (1, 1, 1), 9: (2,), 11: (1, 1), 12: (1,), 14: (1,), 16: (1,), 17: (1, 1), 19: (1,), 22: (1,), 23: (1,)}, (13,))


def _verb(r, op):
    r.value(op, 0x80, 1)
    r.options({1: (2,), 3: (1,), 4: (1,), 5: (2, 2), 16: (1,), 18: (1,), 20: (2,), 22: (2, 1), 23: (1,)}, (2,))


def _printed(r, op):
    if op != 0xD8:
        r.value(op, 0x80, 1)
    r.printing()


def _named(r, op):
    r.value(op, 0x80, 2)
    r.string()


def _aliases(r, op):
    r.byte()
    while r.byte():
        pass


def _wait(r, op):
    sub = r.byte()
    if sub & 31 == 1:
        r.value(sub, 0x80, 1)


def _effect(r, op):
    sub = r.byte()
    if sub & 31 == 3:
        r.value(sub, 0x80, 2)


def _override(r, op):
    r.byte()  # the jump is a command of its own


def _nothing(r, op):
    pass


COMMANDS = {
    **dict.fromkeys((0x00, 0xA0, 0x80, 0x20, 0xC0, 0xA7), _nothing),
    **dict.fromkeys((0x04, 0x84, 0x08, 0x88, 0x38, 0xB8, 0x44, 0xC4, 0x48, 0xC8, 0x78, 0xF8), _compare),
    0x28: _zero, 0xA8: _zero, 0x18: lambda r, op: r.jump(), 0x58: _override,
    **dict.fromkeys((0x05, 0x45, 0x85, 0xC5), _draw),
    **dict.fromkeys((0x19, 0x39, 0x59, 0x79, 0x99, 0xB9, 0xD9, 0xF9), _sentence),
    0x0C: _resource, 0x8C: _resource, 0x26: _range, 0xA6: _range, 0x27: _text, 0x2C: _cursor, 0x2E: lambda r, op: r.bytes(3), 0x2B: lambda r, op: r.variable(),
    **dict.fromkeys((0x30, 0xB0), lambda r, op: (lambda sub: r.values(sub, (1, 1) if sub & 31 in (1, 2, 3) else ()))(r.byte())),
    **dict.fromkeys((0x33, 0x73, 0xB3, 0xF3), _room), **dict.fromkeys((0x3F, 0x7F, 0xBF, 0xFF), _box),
    0x40: lambda r, op: r.list(), 0x4C: lambda r, op: r.list(), 0x46: lambda r, op: r.variable(), 0xC6: lambda r, op: r.variable(),
    **dict.fromkeys((0x13, 0x53, 0x93, 0xD3), _actor), 0x14: _printed, 0x94: _printed, 0xD8: _printed, 0x54: _named, 0xD4: _named,
    0x5C: _effect, 0xDC: _effect, 0x7A: _verb, 0xFA: _verb, 0x98: lambda r, op: r.byte(),
    **dict.fromkeys(range(0x0A, 0x100, 0x20), lambda r, op: (r.value(op, 0x80, 1), r.list())),
    0xAB: lambda r, op: r.values(r.byte(), (1, 1, 1)), 0xAC: lambda r, op: r.expression(), 0xAE: _wait, 0xCC: _aliases,
}
_jumps, _lists = lambda r: r.jump(), lambda r: r.list()
# The rest: the sizes of their parameters, if they start with where the result goes, and what comes after.
_PLAIN = {
    0x01: ((1, 2, 2), False, None), 0x02: ((1,), False, None), 0x03: ((1,), True, None), 0x06: ((1,), True, None), 0x07: ((2, 1), False, None),
    0x09: ((1, 2), False, None), 0x0B: ((2, 2), True, None), 0x0D: ((1, 1), False, lambda r: r.byte()), 0x0E: ((1, 2), False, None),
    0x0F: ((2,), True, None), 0x10: ((2,), True, None), 0x11: ((1, 1), False, None), 0x12: ((2,), False, None), 0x15: ((2, 2), True, None),
    0x16: ((1,), True, None), 0x17: ((2,), True, None), 0x1A: ((2,), True, None), 0x1B: ((2,), True, None), 0x1C: ((1,), False, None),
    0x1D: ((2,), False, lambda r: (r.list(), r.jump())), 0x1E: ((1, 2, 2), False, None), 0x1F: ((1, 1), False, _jumps), 0x22: ((1,), True, None),
    0x23: ((2,), True, None), 0x24: ((2, 1), False, lambda r: r.bytes(4)), 0x25: ((2, 1), False, None), 0x29: ((2, 1), False, None),
    0x2D: ((1, 1), False, None), 0x31: ((1,), True, None), 0x32: ((2,), False, None), 0x34: ((2, 2), True, None), 0x35: ((1, 1), True, None),
    0x36: ((1, 2), False, None), 0x37: ((2, 1), False, _lists), 0x3A: ((2,), True, None), 0x3B: ((1,), True, None), 0x3C: ((1,), False, None),
    0x3D: ((1, 1), True, None), 0x42: ((1,), False, _lists), 0x43: ((2,), True, None), 0x52: ((1,), False, None), 0x56: ((1,), True, None),
    0x57: ((2,), True, None), 0x5A: ((2,), True, None), 0x5B: ((2,), True, None), 0x5D: ((2,), False, _lists), 0x60: ((1,), False, None),
    0x62: ((1,), False, None), 0x63: ((1,), True, None), 0x66: ((2,), True, None), 0x67: ((1,), True, None), 0x68: ((1,), True, None),
    0x6B: ((2,), False, None), 0x6C: ((1,), True, None), 0x6E: ((2,), False, None), 0x70: ((1,), False, lambda r: r.bytes(2)),
    0x71: ((1,), True, None), 0x72: ((1,), False, None), 0x7B: ((1,), True, None), 0x7C: ((1,), True, None),
}


def _plain(sizes, result, after):
    def read(r, op):
        if result:
            r.variable()
        r.values(op, sizes)
        if after:
            after(r)
    return read


# The highest bits say which parameters are variables, so each command has several numbers.
for _base, (_sizes, *_rest) in _PLAIN.items():
    for _bits in range(1 << len(_sizes)):
        _op = _base & (0xFF >> len(_sizes)) | _bits << (8 - len(_sizes))
        assert _op not in COMMANDS, f"{_op:02X} is there twice"
        COMMANDS[_op] = _plain(_sizes, *_rest)


# ---- Floppy versions, which have SCUMM v4 scripts ----------------------------
# The CD version's numbers for the parts of the command for actors.
_OLD_ACTOR = (1, 0, 0, 2, 0, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 20)
_OLD_ACTOR_SIZES = {0: (1,), 1: (1,), 2: (1, 1), 3: (1,), 4: (1,), 5: (1, 1), 6: (1,), 7: (1, 1, 1), 9: (2,), 11: (1, 1), 12: (1,), 14: (1,), 16: (1,), 17: (1,)}


def _old_actor(r, op):
    r.value(op, 0x80, 1)
    while (sub := r.byte()) != 0xFF:
        kind = _OLD_ACTOR[(sub & 31) - 1]
        if kind == 13:
            r.string()
        else:
            r.values(sub, _OLD_ACTOR_SIZES.get(kind, ()))


def _old_room(r, op):
    if r.b[r.at] & 31 in (2, 4):
        r.values(r.byte(), (2, 2))
    else:
        _room(r, op)


def _old_state(r, op):
    r.values(op, (2, 1))
    r.jump()


def _old_variables(r, op):
    r.byte()
    while sub := r.byte():
        if sub & 31 == 1:
            r.variable()
            r.variable()
        elif sub & 31 == 2:
            r.values(sub, (1, 1))
        elif sub & 31 == 3:
            r.string()
        elif sub & 31 in (4, 31):
            return


OLD_COMMANDS = {
    **COMMANDS, **dict.fromkeys((base | bits << 5 for base in (0x05, 0x25) for bits in range(8)), lambda r, op: r.values(op, (2, 2, 2))),
    **dict.fromkeys((0x50, 0xD0), lambda r, op: r.value(op, 0x80, 2)), **dict.fromkeys((base | bits << 6 for base in (0x0F, 0x2F) for bits in range(4)), _old_state),
    0xA7: _old_variables, **dict.fromkeys((0x22, 0xA2), lambda r, op: (r.variable(), r.value(op, 0x80, 1))),
    **dict.fromkeys((0x13, 0x53, 0x93, 0xD3), _old_actor), **dict.fromkeys((0x33, 0x73, 0xB3, 0xF3), _old_room),
}


class _OldReader(_Reader):
    known = OLD_COMMANDS


# ---- Lists of text -----------------------------------------------------------
# script is ("S", number) for a global script, ("L", room, number), ("E", room) and ("X", room) for entering and leaving a room, ("V", object) or ("N", object) for an
# object's verbs and its name. op is the command that has the text, or None for a name, position is where the command is in the script, and at is where the text is in the file.
Phrase = namedtuple("Phrase", "script room op position at text")


def _in_script(reader, script, room, b, start, end, entries=()):
    for at, parts in reader(b, start, end).commands():
        # Positions in an object's scripts are counted from the start of each verb.
        base = max((e for e in entries if e <= at), default=start)
        for part in parts:
            if isinstance(part, tuple) and part[0] == STRING:
                yield Phrase(script, room, b[at], at - base, part[1], bytes(b[part[1]:part[2] - 1]))


def phrases(game):
    """All of the text in the CD version, or another one with SCUMM v5 scripts."""
    b, found = game.dat, []
    room_of = lambda at: max((start, room) for room, start in enumerate(game.rooms) if 0 < start <= at)[1]
    size = lambda at: struct.unpack_from(">I", b, at + 4)[0]
    for n, at in enumerate(game.dirs["DSCR"]):
        if at:
            found += _in_script(_Reader, ("S", n), room_of(at), b, at + 8, at + size(at))
    for room, start in enumerate(game.rooms):
        for tag, p, length in _inside(b, start + 8, start + size(start)) if start else ():
            end = p + length
            if tag == b"LSCR":
                found += _in_script(_Reader, ("L", room, b[p + 8]), room, b, p + 9, end)
            elif tag in (b"ENCD", b"EXCD"):
                found += _in_script(_Reader, ("E" if tag == b"ENCD" else "X", room), room, b, p + 8, end)
            elif tag == b"OBCD":
                parts = {t: (q, q + n) for t, q, n in _inside(b, p + 8, end)}
                obj = struct.unpack_from("<H", b, parts[b"CDHD"][0] + 8)[0]
                name, name_end = parts[b"OBNA"]
                found.append(Phrase(("N", obj), room, None, 0, name + 8, bytes(b[name + 8:name_end - 1])))
                verbs, code = _verbs(b, parts[b"VERB"][0] + 8)
                if verbs:
                    found += _in_script(_Reader, ("V", obj), room, b, code, parts[b"VERB"][1], [v for _, v in verbs])
    return found


def old_phrases(archive):
    """The same for a floppy version. Its files don't have different positions for the text, so at is None."""
    files, rooms = notes.floppy(archive)
    index, found = files["000.LFL"], []
    size = lambda b, at: struct.unpack_from("<I", b, at)[0]
    HEADER = 8  # of a room: its size, "LF" and its number
    for tag, p, _ in notes.chunks(index, 0, len(index)):
        for n in range(struct.unpack_from("<H", index, p + 6)[0]) if tag == b"0S" else ():
            room, at = struct.unpack_from("<BI", index, p + 8 + 5 * n)
            if room not in rooms:
                continue
            b, start = rooms[room]
            at += start + HEADER
            if b[at + 4:at + 6] == b"SC":  # scripts that were taken out still have a number
                found += _in_script(_OldReader, ("S", n), room, b, at + 6, at + size(b, at))
    for room, (b, start) in rooms.items():
        start += HEADER
        for tag, p, length in notes.chunks(b, start + 6, start + size(b, start)):
            end = p + length
            if tag == b"LS":
                found += _in_script(_OldReader, ("L", room, b[p + 6]), room, b, p + 7, end)
            elif tag in (b"EN", b"EX"):
                found += _in_script(_OldReader, ("E" if tag == b"EN" else "X", room), room, b, p + 6, end)
            elif tag == b"OC":
                obj = struct.unpack_from("<H", b, p + 6)[0]
                name = p + b[p + 18]
                name_end = b.index(0, name)
                found.append(Phrase(("N", obj), room, None, 0, None, bytes(b[name:name_end])))
                entries, at = [], p + 19
                while b[at]:
                    entries.append(p + struct.unpack_from("<H", b, at + 1)[0])
                    at += 3
                if entries:
                    found += _in_script(_OldReader, ("V", obj), room, b, max(name_end, at) + 1, end, entries)
    return [f._replace(at=None) for f in found]


def split(text):
    """The parts of a line that are shown one after the other, without the codes. The ones for a number or a name are like {4}."""
    parts, i = [b""], 0
    while i < len(text):
        if text[i] not in (0xFF, 0xFE):
            parts[-1] += text[i:i + 1] if text[i] != ord("@") else b""
            i += 1
            continue
        code = text[i + 1]
        if code == 3:
            parts.append(b"")
        elif code in (1, 8):
            parts[-1] += b" "
        elif code not in (2, 10):  # 10 is the Ultimate Talkie Edition's number for a voice
            parts[-1] += b"{%d}" % code
        i += 2 if code in (1, 2, 3, 8) else 4
    return parts


def _inside(b, start, end):
    """The blocks between two places: (tag, start, size)."""
    while start + 8 <= end:
        size = struct.unpack_from(">I", b, start + 4)[0]
        yield bytes(b[start:start + 4]), start, size
        start += size


def _blocks(b, start, end):
    """All of the blocks with text or commands: (tag, start, end)."""
    for tag, p, size in _inside(b, start, end):
        if tag in (b"LECF", b"LFLF", b"ROOM", b"OBCD"):
            yield from _blocks(b, p + 8, p + size)
        elif tag in (b"SCRP", b"LSCR", b"ENCD", b"EXCD", b"VERB", b"OBNA"):
            yield tag, p + 8, p + size


def _verbs(b, start):
    """An object's list of verbs: what each one is, and where its script starts. And where the list ends."""
    found, p = [], start
    while b[p]:
        found.append((b[p], start - 8 + struct.unpack_from("<H", b, p + 1)[0]))
        p += 3
    return found, p + 1


def pairs(one, other):
    """{where a phrase starts in one: (it, the same one in other)}. Both are the contents of a MONKEY.001, already readable."""
    found = {}
    blocks = [list(_blocks(b, 0, len(b))) for b in (one, other)]
    assert [t for t, *_ in blocks[0]] == [t for t, *_ in blocks[1]], "the rooms are different"

    def add(a, a_end, b, b_end):
        found[a] = bytes(one[a:a_end]), bytes(other[b:b_end])

    for (tag, a, a_end), (_, b, b_end) in zip(*blocks):
        if tag == b"OBNA":
            add(a, a_end, b, b_end)
            continue
        entries = []
        if tag == b"LSCR":
            assert one[a] == other[b]
            a, b = a + 1, b + 1
        elif tag == b"VERB":
            (verbs, a), (verbs_b, b) = _verbs(one, a), _verbs(other, b)
            assert [v for v, _ in verbs] == [v for v, _ in verbs_b]
            entries = [(x, y) for (_, x), (_, y) in zip(verbs, verbs_b)]
        places = {a_end: b_end}  # of the commands, to compare the jumps
        for (x, old), (y, new) in zip(_Reader(one, a, a_end).commands(), _Reader(other, b, b_end).commands(), strict=True):
            places[x] = y
            assert len(old) == len(new), f"the commands at {x} and {y} are different"
            for p, q in zip(old, new):
                if isinstance(p, tuple) and isinstance(q, tuple) and p[0] == q[0]:
                    if p[0] == STRING:
                        add(*p[1:], *q[1:])
                    else:
                        entries.append((p[1], q[1]))
                else:
                    assert p == q, f"the commands at {x} and {y} are different"
        for x, y in entries:
            assert places.get(x) == y, f"a jump goes to {x} in one, and to {y} in the other"
    return found


def picture(b, room):
    """The background of a room, with its header."""
    for tag, p, size in _inside(b, 8, len(b)):
        if tag == b"LOFF":
            start = next(struct.unpack_from("<I", b, p + 10 + 5 * i)[0] for i in range(b[p + 8]) if b[p + 9 + 5 * i] == room)
            break
    end = start + struct.unpack_from(">I", b, start + 4)[0]
    for wanted in (b"RMIM", b"IM00"):
        start, end = next((p, p + size) for tag, p, size in _inside(b, start + 8, end) if tag == wanted)
    return bytes(b[start:end])
