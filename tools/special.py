"""Reads The Secret of Monkey Island Special Edition, for tools/pack.py: its copy of the original game, and its text.

Its Monkey1.pak has the files of the CD version. speech.info has a record for each recorded line, with the place in the original's scripts that it's for, and the line in five
languages. uiText.info has the names of things and verbs, in the same languages. The recordings are read by tools/pack.py, and the hints by tools/hints.py.
"""
import re
import struct
from collections import defaultdict, namedtuple

SPEECH_SIZE, SPEECH_TEXT, SPEECH_NAME = 0x530, 0x10, 0x510
NAME_SIZE = 1536  # a name, and then the text in each language
TEXT_SIZE = 256
LANGUAGES = ["english", "french", "italian", "german", "spanish"]
CLASSIC = "classic/en/monkey1.00"

# number is of the script that belongs to the room, or of the object, or 0. position is where the command is, and part is which part of the line it is.
Line = namedtuple("Line", "check room number position part guybrush pause text recording")


def read(pak, wanted):
    """A file from Monkey1.pak."""
    with open(pak, "rb") as f:
        head = struct.unpack("<4sf8I", f.read(40))
        if head[0] != b"KAPL":
            raise ValueError(f"{pak} isn't a pak file")
        files_at, names_at, data_at, _, files_size, names_size = head[3:9]
        f.seek(names_at)
        names = f.read(names_size).split(b"\0")
        f.seek(files_at)
        at, _, size, _, _ = list(struct.iter_unpack("<5I", f.read(files_size)))[names.index(wanted.encode())]
        f.seek(data_at + at)
        return f.read(size)


def classic(pak):
    """The original game's MONKEY.000 and MONKEY.001."""
    return tuple(read(pak, CLASSIC + n) for n in "01")


def check(text):
    """The special edition's number for a line. Only letters and digits matter."""
    number, factor = 0, 0x1EDD
    for c in text.upper():
        if chr(c).isdigit() and c < 128 or ord("A") <= c <= ord("Z"):
            factor += 1
            number ^= factor * c
    return number & 0xFFFFFFFF


def _texts(b, at):
    return [b[at + i * TEXT_SIZE:at + (i + 1) * TEXT_SIZE].split(b"\0", 1)[0].decode("cp1252") for i in range(len(LANGUAGES))]


def lines(audio):
    b, found = (audio / "speech.info").read_bytes(), []
    for at in range(0, len(b), SPEECH_SIZE):
        number, room, script, position, part, guybrush, pause = struct.unpack_from("<I6H", b, at)
        name = b[at + SPEECH_NAME:at + SPEECH_SIZE].split(b"\0", 1)[0].decode()
        found.append(Line(number, room, script, position, part, bool(guybrush), pause, _texts(b, at + SPEECH_TEXT), name))
    return found


def names(path):
    """{check(): the name in each language} for things, people and verbs."""
    b, found = path.read_bytes(), {}
    for at in range(0, len(b), NAME_SIZE):
        key = b[at:at + TEXT_SIZE].split(b"\0", 1)[0]
        texts = [t.strip() for t in _texts(b, at + TEXT_SIZE)]
        found.setdefault(check(texts[0].encode("cp1252")), texts)
        found[check(key)] = texts  # some of the English ones were changed
    return found


class Speech:
    """Finds the recording of a part of a line, and its text in other languages."""

    def __init__(self, listed):
        self.all, self.known = listed, defaultdict(list)
        for line in listed:
            self.known[line.check].append(line)

    def find(self, phrase, part, text):
        """Everything that fits a part of a phrase from translate.phrases() equally well. The same words can be in several places."""
        same = self.known.get(check(text), []) if re.search(rb"[A-Za-z0-9]", text) else []
        kind, number = phrase.script[0], phrase.script[-1] if phrase.script[0] in "LV" else 0
        def fits(line):
            return (line.room == phrase.room) + (line.number == number) + (line.position == phrase.position) + (line.part == part)
        best = max(map(fits, same), default=0)
        return [line for line in same if fits(line) == best]


def translated(texts, language):
    """One of them, with the characters that the game's fonts have. Verbs have an abbreviation in front, like "VV/Vai verso"."""
    text = re.sub(r"^[^/ ]{1,5}/(?=\w)", "", texts[LANGUAGES.index(language)])
    return re.sub(r"\s+", " ", re.sub(r"[\x01\xa0]", " ", text)).replace("…", "^").replace("—", "--").replace("™", "\x0f")
