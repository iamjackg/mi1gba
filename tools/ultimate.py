"""What tools/pack.py needs to know about the Ultimate Talkie Edition of Monkey Island 1, a version of the game by LogicDeLuxe with
the special edition's voices and lots of fixes: https://www.gratissaugen.de/ultimatetalkies/

It comes as an installer with patches for the game's files, in the format of bsdiff. Its scripts have a number in front of each line,
and monster.tbl says which recording of the special edition that is.
"""
import bz2
import re
import struct
import zipfile

SILENCE = "_cdt_silence"  # a recording of nothing. Its lines only need their text


def _price(source, start, length):
    return [(f"STN_59_stans_{source}", start, length, 0)]


def _hit(n):
    return [(f"FreddyFreak_Grunts_{n:02}", 0, None, 0), ("109_Head_Hit_01", 0, None, 0)]


# Recordings that the installer makes out of others: {name: [(recording, start, length, delay)]}, in seconds.
MIXES = {
    "_cdt_you_could": _price("89_1", 0, 3.375), "_cdt_pieces": _price("90_1", 4.531, 0.705), "_cdt_n50": _price("97_1", 4.593, 0.613),
    "_cdt_10000": _price("76_1", 3.002, 0.962), "_cdt_9000": _price("96_1", 3.344, 1.009), "_cdt_8000": _price("97_1", 3.396, 0.695),
    "_cdt_7000": _price("99_1", 3.204, 0.812), "_cdt_6000": _price("101_1", 3.159, 0.813), "_cdt_5000": _price("103_1", 3.402, 0.765),
    "_cdt_4000": _price("69_2", 0, 0.919), "_cdt_3000": _price("67_2", 0, 1.395), "_cdt_900": _price("113_1", 4.180, 0.430),
    "_cdt_800": _price("103_1", 4.180, 0.430), "_cdt_700": _price("101_1", 3.972, 0.626), "_cdt_600": _price("99_1", 4.016, 0.578),
    "_cdt_500": _price("89_1", 4.318, 0.508), "_cdt_400": _price("112_1", 3.713, 0.640), "_cdt_300": _price("102_1", 3.860, 0.692),
    "_cdt_200": _price("100_1", 3.830, 0.691), "_cdt_100": _price("98_1", 3.721, 0.663),
    "_cdt_psssst": [("Sheriff_UnknownFilename_03", 0, None, 0)],
    "_cdt_jamrum": [("PHN_35_low-street_63_4", 0, None, 0), ("FRK_35_low-street_63_5", 0, None, 0)],
    "_cdt_rumjam": [("PHN_35_low-street_63_2", 0, None, 0), ("FRK_35_low-street_63_3", 0, None, 0.25)],
    "_cdt_bride": [("130_Monkey_Bride", 5.382, 4.246, 0)],
    "_cdt_machine": [("SMK_43_trainers-house_16_22", 0, None, 0), ("50_sound_SBL_the-machine", 0, None, 0)],
    "_cdt_shredder": [("144_Fight_Stage_5_Shredder", 0.245, 5.121, 0)],
    "_cdt_guykick1": [("22_sound_SBL_whack_01", 0, None, 0), ("110_Guybrush_Punched", 0, None, 0)],
    "_cdt_stankick": [("22_sound_SBL_whack_01", 0, None, 0), ("StanTheSalesman_Grunt_03", 0, None, 0)],
    **{f"_cdt_hit{n:02}": _hit(n) for n in range(1, 11)},
}
# The ones without any sound effects in them.
SPOKEN_MIXES = {n for n, parts in MIXES.items() if n in ("_cdt_psssst", "_cdt_jamrum", "_cdt_rumjam") or parts[0][0].startswith("STN_")}

# Sounds that the original game doesn't have: {number: (recording, start, length)}. The installer replaces the original's too, but
# those sound right with the rest of the game.
EFFECTS = {
    170: ("81_Sword-disarm", 0.034, 1.737), 171: ("80_Sword-draw", 0.011, 0.710), 172: ("87_RootBeer-shake", 0, None),
    173: ("88_RootBeer-Spray", 0.003, 0.980), 174: ("100_Ghost_Die", 0.010, 1.255), 175: ("93_MetalDoorOpen", 0.014, 0.544),
    176: ("94_MetalDoorClose", 0.007, 0.614), 177: ("97_Chest-open", 0.051, 0.477), 178: ("99_Chest-close", 0.005, 0.568),
}

# The scripts start this CD track to find out if there's a CD, and play other music if it isn't running a moment later.
CD_TEST = 99
# Background noises from more CD tracks. The original game never plays its 120, which is music.
BACKGROUND = {120, 131, 132, 133, 134, 135}

VOICE = re.compile(rb"\xFF\x0A(..)\xFF\x0A(..)\xFF\x0A..\xFF\x0A..", re.S)


def patch(old, p):
    """Applies a patch of bsdiff."""
    def number(b):
        v = int.from_bytes(b, "little")
        return -(v & (1 << 63) - 1) if v >> 63 else v

    assert p[:8] == b"BSDIFF40", "not a bsdiff patch"
    control_size, diff_size, size = (number(p[i:i + 8]) for i in (8, 16, 24))
    control = bz2.decompress(p[32:32 + control_size])
    diff = bz2.decompress(p[32 + control_size:32 + control_size + diff_size])
    extra = bz2.decompress(p[32 + control_size + diff_size:])
    out = bytearray()
    at = diff_at = extra_at = 0
    for i in range(0, len(control), 24):
        add, insert, seek = (number(control[i + k:i + k + 8]) for k in (0, 8, 16))
        before = old[at:at + add].ljust(add, b"\0")
        out += bytes((x + y) & 255 for x, y in zip(diff[diff_at:diff_at + add], before))
        out += extra[extra_at:extra_at + insert]
        diff_at += add
        extra_at += insert
        at += add + seek
    assert len(out) == size, "the Ultimate Talkie Edition's patch is for other files: it needs the CD version of the game"
    return bytes(out)


class Installer:
    def __init__(self, path):
        with zipfile.ZipFile(path) as z:
            files = {n.rsplit("/", 1)[-1]: n for n in z.namelist()}
            self.patches = [z.read(files[f"patch10.00{n}"]) for n in range(2)]
            table = z.read(files["monster.tbl"]).decode("latin1").split()
        self.recordings = {int(entry[:8], 16): entry[8:] for entry in table}

    def changed(self, index, data):
        return patch(index, self.patches[0]), patch(data, self.patches[1])

    def lines(self, dat):
        """The recordings that the scripts use: {number: name}"""
        numbers = {struct.unpack("<I", a + b)[0] for a, b in VOICE.findall(dat)}
        if unknown := numbers - self.recordings.keys():
            raise SystemExit(f"these lines aren't in the installer's list: {sorted(unknown)[:9]}")
        return {n: self.recordings[n] for n in sorted(numbers) if self.recordings[n] != SILENCE}
