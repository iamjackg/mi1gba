#!/usr/bin/env -S uv run --script
# /// script
# requires-python = ">=3.11"
# dependencies = ["pillow>=12.1"]
# ///
"""Makes the pictures in the README, with art, a font and text of our own in place of the game's: screenshots.py PACK HOST OUT_DIR

It changes a copy of a pack that build.py made with Italian text, and then the interpreter draws it like any other, so the menus and buttons in the pictures are the
real ones. PACK is something like build/mi1/game.bin, and HOST is build/scumm-host. The changed copy still has the rest of the game in it, so it's deleted at the end.
"""
import math
import random
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

from PIL import Image, ImageDraw

ROOM, ITEMS, EGO, MAN, FIRE = 38, 99, 1, 33, 48
W, H = 320, 144
FIRST = 16  # colours below this one are for text

# ---- Characters. Each letter is a colour of theirs -------------------------
LETTERS = ".ksShHjJwrbBygGo"
PALETTE = {
    "k": (28, 20, 36), "s": (240, 184, 140), "S": (200, 132, 100), "h": (236, 120, 44), "H": (172, 72, 32), "j": (64, 88, 160), "J": (40, 56, 112), "w": (244, 240, 228),
    "r": (200, 48, 56), "b": (104, 60, 36), "B": (64, 36, 28), "y": (252, 212, 64), "g": (176, 184, 192), "G": (112, 120, 136), "o": (200, 156, 36),
}
SIDE = """
....HHHHH......
...HhhhhhH.....
..HhhhhhhhH....
..HhhbbbbbH....
.HhhbbbbbbbH...
.HhhbbsssssH...
.HhhbsssssS....
.HhhbssskskS...
.HhhbssssssSS..
.HhhbsssssssS..
.HhhhsssssS....
..HhhSsskkS....
..HhhhSsssS....
...HhhhSSS.....
...HHhhhH......
..HhhhhhhH.....
..HhhhhhhhH....
.HhhhhhhhhH....
.HhhHhhhhwH....
.HhhHhhhhwH....
.HhhHhhhhwH....
.HhhHhhhhhH....
.HhhHhhhhhH....
.HhhHhhhhhH....
.HhhhHhhhhH....
.HHhhHhhhhH....
..HhhhHHhhH....
..HhhhhhHhH....
..HHhhhhhsH....
...HHHHHssH....
...JjjjjjjJ....
...JjjjjjjJ....
...JjjjjjjJ....
...JjjJjjjJ....
...JjjJjjjJ....
...JjjJJjjJ....
...JjjJJjjJ....
...JjjJJjjJ....
...JjjJJjjJ....
...JjjJJjjJ....
...JJJJJJJJ....
...rrrrrrrrr...
..rrrrrrrrrrr..
..wwwwwwwwwww..
"""
FRONT = """
.....HHHHH.....
....HhhhhhH....
...HhhhhhhhH...
...HhbbbbbhH...
..HhbbbbbbbhH..
..HhbbsssbbhH..
..HhbsssssbhH..
..HhsskskksHh..
..HhssssssshH..
..HhssSSsssHH..
..HhhsssssshH..
...HhsskkSshH..
...HhhsssShH...
....HhhSShhH...
...HHhhhhhHH...
..HhhwhhhwhhH..
.HhhhwhhhwhhhH.
.HhhhwhhhwhhhH.
.HhhHhhhhhHhhH.
.HhhHhhhhhHhhH.
.HhhHhhhhhHhhH.
.HhhHhhhhhHhhH.
.HhhHHHHHHHhhH.
.HhhHhhhhhHhhH.
.HhhHhhhhhHhhH.
.HhhHhhhhhHhhH.
.HhhHhhhhhHhhH.
.HHhHhhhhhHhHH.
.HssHhhhhhHssH.
..ssHHHHHHHss..
...JjjjjjjjJ...
...JjjjjjjjJ...
...JjjjJjjjJ...
...JjjjJjjjJ...
...JjjJJJjjJ...
...JjjJ.JjjJ...
...JjjJ.JjjJ...
...JjjJ.JjjJ...
...JjjJ.JjjJ...
...JjjJ.JjjJ...
...JJJJ.JJJJ...
...rrrr.rrrr...
..rrrrr.rrrrr..
..wwwww.wwwww..
"""
# A man in a raincoat, sitting on a crate with a fishing rod, facing left.
FISHER = """
......................................
.................yyyyyy...............
................yyyyyyyy..............
...............yyyyyyyyyy.............
..............oyyyyyyyyyyo............
............oooooooooooooooo..........
...............ssssssssSg.............
...............skssksssSgg............
.............sssssssssssgg............
.............SssssssssssSg............
..............wwwwwwwsssgg............
.............wwwwwwwwwwwgg............
.............wwwkkwwwwwwg.............
..............wwwwwwwwwwo.............
...............wwwwwwwwyyo............
...............owwwwwwyyyyo...........
..............oyywwwwyyyyyyo..........
.............oyyyywwyyyyyyyyo.........
.............oyyyyyyyyyyyyyyo.........
............oyyyyyyyyoyyyyyyyo........
B...........oyyyyyyyyoyyyyyyyo........
.BB.......ssoyyyyyyyooyyyyyyyo........
...BBB...sssooooooooooyyyyyyyo........
......BBBBssoyyyyyyyoyyyyyyyyo........
.........BBBoyyyyyyyyyyyyyyyyo........
............oyyyyyyyyyyyyyyyyo........
.......oooooyyyyyyyyyyyyyyyyyo........
......oyyyyyyyyyyyyyyyyyyyyyyo........
......oyyyyyyyyyyyyyyyyyyyyyyo........
......oyyyyoooooooooooyyyyyyo.........
......oyyyoBbbbbbbbbbbbbbbbbbB........
......oyyyoBbBBBBBBBBBBBBBBBbB........
......GGGG.BbbbbbbbbbbbbbbbbbB........
......GGGG.BbbbbbbbbbbbbbbbbbB........
......GGGG.BbBBBBBBBBBBBBBBBbB........
....GGGGGG.BbbbbbbbbbbbbbbbbbB........
...GGGGGGG.BbbbbbbbbbbbbbbbbbB........
...kkkkkkk.BBBBBBBBBBBBBBBBBBB........
"""


def rows(art):
    lines = art.strip("\n").split("\n")
    width = max(map(len, lines))
    return [line.ljust(width, ".") for line in lines]


def talking(art, y, x, w):
    """The same picture with an open mouth."""
    lines = rows(art)
    for i in range(2):
        lines[y + i] = lines[y + i][:x] + ("k" if not i else "r") * w + lines[y + i][x + w:]
    return "\n".join(lines)


def cel(art, x, y):
    lines = rows(art)
    w, h = len(lines[0]), len(lines)
    out = bytearray(struct.pack("<2H4h", w, h, x, y, 0, 0))
    pixels = [LETTERS.index(lines[j][i]) for i in range(w) for j in range(h)]
    i = 0
    while i < len(pixels):
        n = 1
        while i + n < len(pixels) and pixels[i + n] == pixels[i] and n < 255:
            n += 1
        out += bytes([pixels[i] << 4 | n]) if n < 16 else bytes([pixels[i] << 4, n])
        i += n
    return bytes(out)


def costume(pictures, poses, colors, mirrored):
    """poses: for each of the animations 1 to 5, the pictures to show for each direction (left, right, front, back)."""
    names = list(pictures)
    count = 6 * 4
    commands, animations, places = bytearray(), bytearray(), [0] * 4
    for pose in poses:
        for names_of in pose:
            places.append(len(animations))
            animations += struct.pack("<HHB", 0x8000, len(commands), len(names_of) - 1)
            commands += bytes(names.index(n) for n in names_of)
    base = 8 + 16  # where the tables start, counting like the offsets do
    animations_at = base + 2 + 32 + 2 * count
    commands_at = animations_at + len(animations)
    pics_at = commands_at + len(commands)
    data, offsets = bytearray(), []
    for n in names:
        offsets.append(pics_at + 2 * len(names) + len(data))
        data += pictures[n]
    c = bytearray(8)
    c[6], c[7] = count - 1, 0x58 | (0 if mirrored else 0x80)
    c += bytes(colors)
    c += struct.pack("<H16H", commands_at, *[pics_at] * 16)
    c += struct.pack(f"<{count}H", *[0] * 4, *(animations_at + p for p in places[4:]))
    c += animations + commands + struct.pack(f"<{len(names)}H", *offsets) + data
    return b"CO" + bytes(c)


# ---- The pier at sunset ----------------------------------------------------
def pier():
    rnd = random.Random(4)
    im = Image.new("RGB", (W, H))
    d = ImageDraw.Draw(im)
    sky = [(44, 28, 84), (76, 36, 104), (124, 48, 112), (180, 68, 100), (228, 104, 84), (248, 152, 84), (252, 200, 112)]
    horizon = 78
    dither = [[0, 8, 2, 10], [12, 4, 14, 6], [3, 11, 1, 9], [15, 7, 13, 5]]
    for y in range(horizon):
        t = y / horizon * (len(sky) - 1)
        for x in range(W):
            im.putpixel((x, y), sky[min(len(sky) - 1, int(t + dither[y % 4][x % 4] / 16))])
    d.ellipse((182, 52, 226, 96), fill=(255, 236, 160))
    for x, y, w in ((20, 18, 60), (52, 23, 70), (210, 14, 54), (236, 19, 66), (118, 36, 40)):
        for i, c in enumerate(((236, 132, 112), (200, 84, 108))):
            d.rounded_rectangle((x + i * 6, y + i * 3, x + w - i * 3, y + 3 + i * 3), 2, fill=c)
    # An island that's shaped like nothing in particular
    d.polygon([(8, 78), (22, 66), (38, 62), (48, 54), (60, 58), (70, 66), (90, 70), (104, 78)], fill=(88, 44, 96))
    d.polygon([(48, 54), (60, 58), (70, 66), (90, 70), (104, 78), (62, 78)], fill=(68, 36, 84))
    sea = [(188, 92, 104), (132, 64, 116), (84, 52, 116), (52, 44, 104), (36, 36, 84)]
    for y in range(horizon, H):
        t = (y - horizon) / 30 * (len(sea) - 1)
        for x in range(W):
            im.putpixel((x, y), sea[min(len(sea) - 1, int(t + dither[y % 4][x % 4] / 16))])
    for _ in range(90):
        y = rnd.randrange(horizon + 1, 112)
        x, w = rnd.randrange(W), rnd.randrange(3, 12)
        d.line((x, y, x + w, y), fill=(244, 168, 108) if abs(x - 204) < 34 else (124, 84, 144))
    # A boat
    d.polygon([(262, 74), (306, 74), (298, 84), (270, 84)], fill=(120, 64, 44))
    d.line((262, 74, 306, 74), fill=(196, 124, 72))
    d.line((284, 40, 284, 73), fill=(80, 44, 40))
    d.polygon([(286, 42), (286, 70), (304, 70)], fill=(244, 232, 208))
    d.polygon([(282, 48), (282, 70), (270, 70)], fill=(216, 196, 184))
    # The pier
    wood, light, dark, edge = (140, 88, 60), (176, 116, 76), (96, 56, 48), (52, 32, 44)
    for x in range(6, W, 52):
        d.rectangle((x, 112, x + 8, H), fill=dark)
        d.line((x + 2, 112, x + 2, H), fill=wood)
    d.rectangle((0, 98, W, 118), fill=wood)
    for n, y in enumerate((98, 103, 109, 116)):
        d.line((0, y, W, y), fill=edge if n else light)
        for x in range(rnd.randrange(30), W, 46):
            d.line((x, y, x, y + 5), fill=edge)
            d.point((x + 2, y + 2), fill=edge)
            d.point((x - 2, y + 2), fill=edge)
    for _ in range(70):
        x, y = rnd.randrange(W), rnd.choice((100, 101, 105, 107, 111, 113))
        d.line((x, y, x + rnd.randrange(4, 14), y), fill=rnd.choice((light, dark)))
    d.rectangle((0, 117, W, 121), fill=dark)
    d.line((0, 122, W, 122), fill=edge)
    # Posts, a rope and a lamp
    for x in (24, 212, 300):
        d.rectangle((x, 82, x + 7, 101), fill=dark)
        d.line((x + 1, 82, x + 1, 101), fill=light)
        d.rectangle((x - 1, 80, x + 8, 83), fill=light)
    for a, b in ((220, 299),):
        for x in range(a, b):
            y = 88 + round(9 * math.sin((x - a) / (b - a) * math.pi))
            d.line((x, y, x, y + 1), fill=(220, 188, 132) if x % 4 else (148, 104, 80))
    d.rectangle((70, 42, 72, 100), fill=edge)
    d.line((70, 42, 82, 42), fill=edge)
    d.rectangle((79, 44, 86, 53), fill=(255, 228, 120))
    d.rectangle((79, 43, 86, 44), fill=edge)
    d.rectangle((78, 54, 87, 55), fill=edge)
    # A bucket with a fish, and a sign
    d.polygon([(134, 92), (146, 92), (144, 103), (136, 103)], fill=(112, 120, 136))
    d.line((134, 92, 146, 92), fill=(176, 184, 192))
    d.polygon([(138, 91), (140, 84), (137, 81), (145, 81), (142, 84), (143, 91)], fill=(84, 172, 164))
    return im


ITEM_ART = {
    "duck": lambda d: (d.ellipse((8, 11, 30, 21), fill=(252, 212, 64)), d.ellipse((20, 3, 31, 14), fill=(252, 212, 64)), d.polygon([(30, 8), (36, 9), (30, 11)], fill=(236, 120, 44)),
                       d.rectangle((26, 6, 27, 7), fill=(28, 20, 36)), d.arc((11, 11, 23, 18), 20, 160, fill=(200, 156, 36)), d.polygon([(8, 14), (5, 9), (13, 12)], fill=(252, 212, 64))),
    "waffle": lambda d: (d.rounded_rectangle((8, 2, 31, 21), 5, fill=(200, 132, 60)), [d.line((8 + i, 4, 8 + i, 19), fill=(140, 80, 40)) for i in (5, 11, 17)],
                         [d.line((10, 2 + i, 29, 2 + i), fill=(140, 80, 40)) for i in (5, 10, 15)], d.rectangle((17, 8, 22, 12), fill=(255, 236, 160))),
    "torch": lambda d: (d.rectangle((4, 9, 22, 15), fill=(200, 48, 56)), d.polygon([(22, 9), (28, 5), (28, 19), (22, 15)], fill=(176, 184, 192)), d.polygon([(29, 6), (37, 2), (37, 22), (29, 18)], fill=(255, 236, 160)),
                        d.rectangle((12, 8, 15, 9), fill=(244, 240, 228))),
}


def strips(pixels, w, h):
    """A picture without compression, in strips 8 pixels wide."""
    n = w // 8
    data = b"".join(b"\x01" + bytes(pixels[y * w + s * 8 + x] for y in range(h) for x in range(8)) for s in range(n))
    return block(b"SMAP", struct.pack(f"<{n}I", *(8 + 4 * n + s * (1 + 8 * h) for s in range(n))) + data)


def block(tag, data):
    return tag + struct.pack(">I", len(data) + 8) + data


def blocks(data):
    at = 0
    while at < len(data):
        n = struct.unpack(">I", data[at + 4:at + 8])[0]
        yield data[at:at + 4], data[at + 8:at + n]
        at += n


class Colors:
    def __init__(self, text):
        self.all = list(text)

    def index(self, color):
        if color not in self.all[FIRST:]:
            self.all.append(color)
        assert len(self.all) <= 256
        return self.all.index(color, FIRST)

    def picture(self, im):
        return bytes(self.index(p) for p in im.convert("RGB").get_flattened_data())


# ---- The font ---------------------------------------------------------------
# Capitals are 7 pixels tall, and letters like g go 2 pixels lower. ^ is three dots, like in the game.
LETTER_ROWS = [
    ("ABCDEFGHIJ", """
.###.|####.|.###.|####.|#####|#####|.###.|#...#|###|..###
#...#|#...#|#...#|#...#|#....|#....|#...#|#...#|.#.|...#.
#...#|#...#|#....|#...#|#....|#....|#....|#...#|.#.|...#.
#####|####.|#....|#...#|####.|####.|#.###|#####|.#.|...#.
#...#|#...#|#....|#...#|#....|#....|#...#|#...#|.#.|...#.
#...#|#...#|#...#|#...#|#....|#....|#...#|#...#|.#.|#..#.
#...#|####.|.###.|####.|#####|#....|.###.|#...#|###|.##..
"""),
    ("KLMNOPQRST", """
#...#|#....|#...#|#...#|.###.|####.|.###.|####.|.####|#####
#..#.|#....|##.##|##..#|#...#|#...#|#...#|#...#|#....|..#..
#.#..|#....|#.#.#|#.#.#|#...#|#...#|#...#|#...#|#....|..#..
##...|#....|#.#.#|#..##|#...#|####.|#...#|####.|.###.|..#..
#.#..|#....|#...#|#...#|#...#|#....|#.#.#|#.#..|....#|..#..
#..#.|#....|#...#|#...#|#...#|#....|#..#.|#..#.|....#|..#..
#...#|#####|#...#|#...#|.###.|#....|.##.#|#...#|####.|..#..
"""),
    ("UVWXYZ", """
#...#|#...#|#...#|#...#|#...#|#####
#...#|#...#|#...#|#...#|#...#|....#
#...#|#...#|#...#|.#.#.|.#.#.|...#.
#...#|#...#|#.#.#|..#..|..#..|..#..
#...#|#...#|#.#.#|.#.#.|..#..|.#...
#...#|.#.#.|##.##|#...#|..#..|#....
.###.|..#..|#...#|#...#|..#..|#####
"""),
    ("abcdefghijklm", """
....|#...|....|...#|....|.##|....|#...|#|..#|#...|#.|.....
....|#...|....|...#|....|#..|....|#...|.|...|#...|#.|.....
.##.|###.|.###|.###|.##.|###|.###|###.|#|..#|#..#|#.|####.
...#|#..#|#...|#..#|#..#|#..|#..#|#..#|#|..#|#.#.|#.|#.#.#
.###|#..#|#...|#..#|####|#..|#..#|#..#|#|..#|##..|#.|#.#.#
#..#|#..#|#...|#..#|#...|#..|#..#|#..#|#|..#|#.#.|#.|#.#.#
.###|###.|.###|.###|.###|#..|.###|#..#|#|..#|#..#|.#|#.#.#
....|....|....|....|....|...|...#|....|.|..#|....|..|.....
....|....|....|....|....|...|.##.|....|.|##.|....|..|.....
"""),
    ("nopqrstuvwxyz", """
....|....|....|....|...|....|.#.|....|.....|.....|.....|....|....
....|....|....|....|...|....|.#.|....|.....|.....|.....|....|....
###.|.##.|###.|.###|#.#|.###|###|#..#|#...#|#...#|#...#|#..#|####
#..#|#..#|#..#|#..#|##.|#...|.#.|#..#|#...#|#.#.#|.#.#.|#..#|...#
#..#|#..#|#..#|#..#|#..|.##.|.#.|#..#|#...#|#.#.#|..#..|#..#|.##.
#..#|#..#|#..#|#..#|#..|...#|.#.|#..#|.#.#.|#.#.#|.#.#.|#..#|#...
#..#|.##.|###.|.###|#..|###.|.##|.###|..#..|.#.#.|#...#|.###|####
....|....|#...|...#|...|....|...|....|.....|.....|.....|...#|....
....|....|#...|...#|...|....|...|....|.....|.....|.....|.##.|....
"""),
    ("0123456789", """
.##.|.#.|.##.|###.|...#.|####|.##.|####|.##.|.##.
#..#|##.|#..#|...#|..##.|#...|#...|...#|#..#|#..#
#..#|.#.|...#|...#|.#.#.|###.|###.|..#.|#..#|#..#
#..#|.#.|..#.|.##.|#..#.|...#|#..#|..#.|.##.|.###
#..#|.#.|.#..|...#|#####|...#|#..#|.#..|#..#|...#
#..#|.#.|#...|...#|...#.|#..#|#..#|.#..|#..#|...#
.##.|###|####|###.|...#.|.##.|.##.|.#..|.##.|.##.
"""),
    ("!?.,'-:/()^", """
#|.##.|.|..|#|...|.|...#|.#|#.|.....
#|#..#|.|..|#|...|.|...#|#.|.#|.....
#|...#|.|..|.|...|#|..#.|#.|.#|.....
#|..#.|.|..|.|###|.|..#.|#.|.#|.....
#|.#..|.|..|.|...|.|.#..|#.|.#|.....
.|....|.|..|.|...|.|.#..|#.|.#|.....
#|.#..|#|.#|.|...|#|#...|.#|#.|#.#.#
.|....|.|#.|.|...|.|....|..|..|.....
"""),
]


def font():
    """One bit per pixel, with a column of space after each letter."""
    count = 256
    glyphs, starts, first = bytearray(), [0] * count, 4 + 4 * count
    shapes = {" ": ["..."]}
    for letters, art in LETTER_ROWS:
        for line in art.split():
            for letter, row in zip(letters, line.split("|"), strict=True):
                shapes.setdefault(letter, []).append(row + ".")
    for letter, lines in shapes.items():
        assert len({len(line) for line in lines}) == 1, letter
        starts[ord(letter)] = first + len(glyphs)
        bits = "".join(lines).replace("#", "1").replace(".", "0")
        bits += "0" * (-len(bits) % 8)
        glyphs += struct.pack("<2B2b", len(lines[0]), len(lines), 0, 0) + bytes(int(bits[i:i + 8], 2) for i in range(0, len(bits), 8))
    return b"\0" * 14 + bytes(range(1, 16)) + struct.pack("<2BH", 1, 9, count) + struct.pack(f"<{count}I", *starts) + glyphs


# ---- The words --------------------------------------------------------------
WORDS = {
    b"lookout": b"old guy", b"stairs": b"ladder", b"path": b"pier",
    b"I heard there was going to be a weenie roast here.": b"Hi!  My name's Dudeguy Fourhood.",
    b"I'm looking for fun.  Seen any?": b"Is this the way to the plot?",
    b"What's green and hairy and has a thousand legs?": b"Which way to the insult fencing?",
    b"Do you ever wonder if we're all just characters in a novel?": b"Do you ever feel like a stand-in?",
    b"I'm not sure, but I think he may be asleep.": b"His hat is bigger than my whole apartment.",
}
ICONS = {961: "duck", 979: "waffle", 960: "torch"}  # the numbers of the pictures of the THINGS
THINGS = {b"chicken@@@@@@@@": b"rubber duck@@@@", b"cereal": b"waffle", b"breath mints": b"flashlight"}


def replace(data, words):
    for old, new in words.items():
        assert len(new) <= len(old) and old in data, old
        data = data.replace(old + b"\0", new.ljust(len(old), b"@") + b"\0")
    return data


def change(pack):
    """The pack, with our own room, items, characters, font and words."""
    pack = bytearray(pack)
    counts = struct.unpack("<4I", pack[4:20])
    table = 4 * (1 + 4 + 7)
    rooms, costumes = table, table + 4 * (counts[0] + counts[1])
    charsets = costumes + 4 * counts[2]
    word = lambda at: struct.unpack("<I", pack[at:at + 4])[0]
    pack[:] = replace(bytes(pack), THINGS)

    def put(entry, data):
        pack.extend(b"\0" * (-len(pack) % 4))
        struct.pack_into("<I", pack, entry, len(pack))
        pack.extend(data)

    def room(n):
        at = word(rooms + 4 * n)
        return bytes(pack[at:at + struct.unpack(">I", pack[at + 4:at + 8])[0]])

    old = replace(room(ROOM), WORDS)
    clut = next(b for t, b in blocks(old[8:]) if t == b"CLUT")
    colors = Colors([tuple(clut[i * 3:i * 3 + 3]) for i in range(FIRST)])
    background = strips(colors.picture(pier()), W, H)
    mask = block(b"ZP01", struct.pack(f"<{W // 8}H", *[0] * (W // 8)))
    people = [0] + [colors.index(PALETTE[c]) for c in LETTERS[1:]]
    items = {}
    for name, art in ITEM_ART.items():
        im = Image.new("RGB", (40, 24), (28, 20, 36))
        art(ImageDraw.Draw(im))
        items[name] = strips(colors.picture(im), 40, 24)
    out = b""
    for tag, body in blocks(old[8:]):
        if tag == b"CLUT":
            body = b"".join(bytes(c) for c in colors.all).ljust(768, b"\0")
        elif tag == b"CYCL":
            body = b"\0\0"
        elif tag == b"RMIM":
            body = block(b"RMIH", struct.pack("<H", 1)) + block(b"IM00", background + mask)
        out += block(tag, body)
    put(rooms + 4 * ROOM, block(b"ROOM", out))

    out = b""
    for tag, body in blocks(room(ITEMS)[8:]):
        if tag == b"OBIM":
            number = struct.unpack("<H", body[8:10])[0]
            body = b"".join(block(t, items[ICONS.get(number, "waffle")] if t == b"IM01" else b) for t, b in blocks(body))
        out += block(tag, body)
    put(rooms + 4 * ITEMS, block(b"ROOM", out))

    side, front = (-7, -43), (-7, -43)
    dude = {"side": cel(SIDE, *side), "side-talk": cel(talking(SIDE, 11, 7, 2), *side), "front": cel(FRONT, *front), "front-talk": cel(talking(FRONT, 11, 7, 2), *front)}
    still, chat = [["side"], ["side"], ["front"], ["front"]], [["side-talk", "side"], ["side-talk", "side"], ["front-talk", "front"], ["front"]]
    put(costumes + 4 * EGO, costume(dude, [still, still, still, chat, still], people, True))
    fisher = {"sit": cel(FISHER, -26, -36), "talk": cel(talking(FISHER, 12, 15, 4), -26, -36)}
    put(costumes + 4 * MAN, costume(fisher, [[["sit"]] * 4] * 3 + [[["talk", "sit"]] * 4, [["sit"]] * 4], people, False))
    put(costumes + 4 * FIRE, costume({"none": cel(".", 0, 0)}, [[["none"]] * 4] * 5, people, False))
    for n in range(1, counts[3]):
        if word(charsets + 4 * n):
            put(charsets + 4 * n, font())
    return bytes(pack)


# What to press for each picture, and when. Items are objects of the game.
SCENES = {
    "game": (["-n"], "60:shot"),
    "dialogue": (["-n"], "40:A 140:shot"),
    "speech": (["-n"], "40:A 140:A 146:shot"),
    "inventory": (["-n", "-i377", "-i164", "-i395"], "40:SELECT 60:RIGHT 80:shot"),
    "pause": (["-n"], "40:START 60:shot"),
    "saves": (["-n"], "40:START 50:UP 60:A 80:A 100:B 110:A 130:shot"),
}


def main():
    pack, host, out = Path(sys.argv[1]), Path(sys.argv[2]).resolve(), Path(sys.argv[3])
    out.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        (tmp / "game.bin").write_bytes(change(pack.read_bytes()))
        for name, (options, events) in SCENES.items():
            folder = tmp / name
            folder.mkdir()
            events = events.split()
            subprocess.run([host, tmp / "game.bin", folder, "200", *options, *events], check=True)
            shots = sorted(folder.glob("*.ppm"))
            im = Image.open(shots[-1])
            im.resize((im.width * 2, im.height * 2), Image.NEAREST).quantize(255).save(out / f"{name}.png", optimize=True)


if __name__ == "__main__":
    main()
