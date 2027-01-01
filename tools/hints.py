"""The hints of The Secret of Monkey Island Special Edition, for tools/pack.py.

They're in a binary table inside of Monkey1.pak. Each one has the room that it's for, a condition, and one to four steps, where each
step gives away a bit more than the last one. Conditions are formulas with the operator first, and src/hints.cpp works them out.
"""
import re
import struct

import special

NAME = "hints/monkey1.hints.csv"
ENGLISH, ITALIAN = 0x8EAA2364, 0xF59048AB  # checksums of the languages' names
RECORD = 24
# Instructions for a mouse and a typo, by hint and step, both from 1.
REWORDED = {
    ENGLISH: {
        (5, 3): "Walk up to the door and press A to open it. Then press A again to walk through.",
        (62, 2): "Open the cupboard.",
    },
    ITALIAN: {
        (5, 3): "Avvicinati alla porta e premi A per aprirla. Poi premi di nuovo A per attraversarla.",
        (9, 4): "Vai fino all'asse ballerino alla fine del pontile e fai saltare via l'uccello in modo da poter afferrare rapidamente il pesce. Potrebbero essere necessari vari tentativi.",
        (62, 2): "Apri la credenza.",
    },
}
# As a single word, it doesn't fit on a line.
CHICKEN = re.compile("(rubber-)?chicken-(with-)?a-pulley-in-the-middle", re.IGNORECASE)
# The end of the list is for when nothing else fits. Except for one, those are all about Melee Island, but some still fit after leaving it, like "go meet
# Stan at the dock". This goes in front of their conditions: only if he has never had the cinnamon sticks, which are on the ship.
FALLBACKS, ABOUT_THE_SHIP = range(197, 243), 216
AND, NOT, HAD, CINNAMON = 0, 2, 5, 88
NOT_SAILED = [AND, NOT, HAD, CINNAMON]


def read(pak, wanted=ENGLISH):
    """Yields (room, condition, steps) in the order in which they have to be tried. The room is -1 if it's for any of them."""
    d = special.read(pak, NAME)
    word = lambda a: struct.unpack_from("<i", d, a)[0]
    ref = lambda a: a + word(a)  # pointers count from where they are
    for i in range(word(0)):
        a = ref(4) + i * RECORD
        condition = [word(ref(a + 12) + 4 * j) for j in range(word(a + 8))]
        steps = []
        for j in range(word(a + 16)):
            language = ref(a + 20) + 12 * j
            if word(language) & 0xFFFFFFFF == wanted:
                strings = ref(language + 8)
                for k in range(word(language + 4)):
                    t = ref(strings + 4 * k)
                    text = " ".join(d[t:d.index(b"\0", t)].decode("cp1252").split())
                    steps.append(CHICKEN.sub(lambda m: ("rubber " if m[1] else "") + "chicken with a pulley in the middle", REWORDED[wanted].get((i + 1, k + 1), text)))
        if i + 1 in FALLBACKS and i + 1 != ABOUT_THE_SHIP:
            condition = NOT_SAILED + condition
        yield word(a), condition, steps


def pack(pak, language=ENGLISH):
    """How many there are, where each one starts, and then the hints: the room, the length of the condition and the number of steps in 16 bits each,
    the condition, also in 16 bits, and the text of the steps in the character set of old DOS computers, with a zero after each one."""
    records = []
    for room, condition, steps in read(pak, language):
        data = struct.pack(f"<3H{len(condition)}H", room & 0xFFFF, len(condition), len(steps), *condition)
        records.append(data + b"".join(s.encode("cp850") + b"\0" for s in steps))
    at = 4 + 4 * len(records)
    starts, body = [], b""
    for r in records:
        starts.append(at + len(body))
        body += r + b"\0" * (len(r) % 2)
    return struct.pack(f"<{len(starts) + 1}I", len(starts), *starts) + body
