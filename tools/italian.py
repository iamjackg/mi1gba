"""The Italian text, for tools/pack.py. It can come from two places:

- The Italian floppy version, with the translation from the nineties. italian_floppy.map says which of its phrases goes with each one of the CD version (see floppymap.py).
  It also has the pictures with the names of the parts of the game.
- The special edition, which has a newer translation. It doesn't have the pictures.

If both are there, the floppy version's text is used, and the special edition fills in what's missing. OWN is for what neither of them has.
"""
import hashlib
import re
import struct
from collections import defaultdict
from pathlib import Path

import notes
import special
import translate

MAP = Path(__file__).with_name("italian_floppy.map")
TEXT_HASH = "e9e371042d0e061e54dcfb50e6a3ce51927ffb343af420a53c3bf4a2a818ef8c"  # of the floppy version that the map is for


def known(phrases):
    """Whether these are the phrases of that floppy version, in the same order. With any others, the map would mix up the lines."""
    return hashlib.sha256(b"\0".join(p.text for p in phrases)).hexdigest() == TEXT_HASH


# The text has the character set of old DOS computers.
ENCODING = "cp850"
PARTS = range(95, 99)  # rooms with the name of a part of the game, which is a picture. They have the same numbers in both versions
CODE = re.compile(rb"\xFF([\x04-\x07])(..)", re.S)
VOICE = re.compile(rb"(?:\xFF\x0A..){4}", re.S)  # the Ultimate Talkie Edition's number for a recording, in front of a part of a line

# Mistakes in the floppy version.
CORRECTIONS = {
    "s'ínnamorò": "s'innamorò", "E'giá": "E' già", "peró.": "però.", "potró": "potrò", "migliorerá": "migliorerà", "dovró": "dovrò", "qual'è": "qual è",
}
CORRECTIONS = {a.encode(ENCODING): b.encode(ENCODING) for a, b in CORRECTIONS.items()}

# Our own translations. {4} is a number, {6} is the name of a thing, and {7} is other text.
OWN = {
    "It's a {6}.": "È: {6}.",
    "small piece of rope": "corda corta", "tiny piece of rope": "corda cortissima", "dinky little rope": "cordicella minuscola",
    "infinitesimally small rope": "corda infinitamente piccola", "It's a dinky little rope.": "È una cordicella minuscola.",
    "It's an infinitesimally small rope.": "È una corda infinitamente piccola.",
    "I have {4} pieces of eight.": "Ho {4} pezzi da otto.", "1 piece of eight": "1 pezzo da otto", "{4} pieces of eight": "{4} pezzi da otto",
    "I have one piece of eight.": "Ho un pezzo da otto.", "I have two pieces of eight.": "Ho due pezzi da otto.",
    "I have three pieces of eight.": "Ho tre pezzi da otto.", "I have four pieces of eight.": "Ho quattro pezzi da otto.",
    "Oh, it's you again, {7}.": "Oh, sei di nuovo tu, {7}.", "Where do you think you're going, {7}?": "Dove pensi di andare, {7}?",
    "We'll pay you {4} pieces of eight.": "Ti paghiamo {4} pezzi da otto.", "How about {4} pieces of eight?": "Che ne dici di {4} pezzi da otto?",
    "{4} pieces of eight?": "{4} pezzi da otto?", "Oh^ no more than {4} pieces of eight.": "Oh^ non più di {4} pezzi da otto.",
    "You could sail this puppy away TODAY, for just {4} pieces of eight.": "Puoi salpare con questo gioiellino OGGI STESSO, per soli {4} pezzi da otto.",
    "I can also tell from the Mêlée Times' sports page that you've won only {4} fights.":
        "E dalla pagina sportiva del Corriere di Mêlée vedo che hai vinto solo {4} duelli.",
    "I can also tell from the Mêlée Times' sports page that you've won only two fights.":
        "E dalla pagina sportiva del Corriere di Mêlée vedo che hai vinto solo due duelli.",
    "memos": "appunti", "native": "indigeno", "Otis": "Otis", "lens": "lente", "fish with condiment": "pesce condito", "The Sea Monkey": "La Sea Monkey",
    "You sneaky, light-fingered little weasel^": "Brutto ladruncolo dalle mani lunghe^", "`Let sleeping dogs lie.`": "`Non svegliare il can che dorme.`",
    "Oooh, that's nice.": "Oooh, che bello.",
    # Noises and dance steps.
    "Crunch": "Crunch", "DO THE MONKEY!!!": "BALLA LA SCIMMIA!!!", "Back! Two-three-four!": "Indietro! Due-tre-quattro!",
    "Left! Two-three-four!": "Sinistra! Due-tre-quattro!", "Right! Two-three-four!": "Destra! Due-tre-quattro!", "Back! Cha-cha-cha!": "Indietro! Cha-cha-cha!",
    "Clank!": "Clang!", "Bang!": "Bang!", "Thud!": "Tonf!", "Creak!": "Criiic!", "Snap!": "Crac!",
    # The credits, with the special edition's text. The names in them stay as they are.
    "You Win!": "Hai vinto!", "You scored 800 out of 800 points.": "Hai ottenuto 800 punti su 800.",
    "Featuring Spiffy as the dog in the bar": "Con Spiffy nel ruolo del cane nel bar", "Additional Design": "Altro design", "Additional additional Design": "Altro altro design",
    "Sword Fighting Insults": "Insulti per i duelli", "Last Minute Assistance": "Aiuto all'ultimo minuto", "Tami Borowick and Ron Baldwin": "Tami Borowick e Ron Baldwin",
    "Additional Art": "Altra grafica", "and Gary Winnick": "e Gary Winnick", "Special Guest Film Director": "Regista ospite",
    "Bulletproofing": "A prova di proiettile", "Chocolate Supply Supervision": "Responsabili della cioccolata", "Andrea Siegel and Alexa Eurich": "Andrea Siegel e Alexa Eurich",
    "Lucasfilm Games General Manager": "Direttore generale di Lucasfilm Games", "Managing Director": "Amministratore delegato", "Director of Operations": "Direttore operativo",
    "Marketing Manager": "Responsabile marketing", "Public Relations": "Pubbliche relazioni", "Art Department Supervisor": "Responsabile della grafica",
    "Associate Marketing Director": "Vicedirettore marketing", "Manufacturing Coordinator": "Coordinamento della produzione", "Product Support": "Assistenza",
    "Brandy Wilson (supervisor)": "Brandy Wilson (responsabile)", "Liz Nagy and Carla Green": "Liz Nagy e Carla Green", "Production Assistants": "Assistenti di produzione",
    "James Wood and Carol Traylor": "James Wood e Carol Traylor", "Administrative Support": "Amministrazione",
    "Debbie Ratto, Andrea Siegel and Lisa Star": "Debbie Ratto, Andrea Siegel e Lisa Star", "Additional Testing": "Altri collaudi",
    "and John Sinclair": "e John Sinclair", "Sam and Max appear courtesy of Steve Purcell": "Sam e Max appaiono grazie a Steve Purcell",
    "Cobb\x0f and Seagull\x0f appear courtesy of LOOM\x0f": "Cobb\x0f e il Gabbiano\x0f appaiono grazie a LOOM\x0f",
    "Soundtrack not available on Cassette or LP": "Colonna sonora non disponibile su cassetta o LP", "Book also not available": "Neanche il libro è disponibile",
    "A Lucasfilm Games Production": "Una produzione Lucasfilm Games", "All Rights Reserved.": "Tutti i diritti riservati.",
    "Turn your computer off and go to sleep!": "Spegni il computer e vai a dormire!", "Shut down your computer and go to sleep!": "Spegni il computer e vai a dormire!",
    # Lines that only the Ultimate Talkie Edition has.
    "There's a hole at the base of this stump!": "C'è un buco alla base di questo ceppo!", "I think I can squeeze through--": "Credo di riuscire a passarci^",
    "Wow! It's a tunnel that opens onto a system of catacombs!": "Wow! È un tunnel che porta a una rete di catacombe!",
    "Oh, well. I guess I can't go down there.": "Oh, beh. Mi sa che non posso scendere lì sotto.",
    "I'll just have to skip that part of the game.": "Vorrà dire che salterò quella parte del gioco.",
    "Insert Disc 22 and Press Button to Continue.": "Inserisci il disco 22 e premi un pulsante per continuare.",
    "Insert Disc 36 and Press Button to Continue.": "Inserisci il disco 36 e premi un pulsante per continuare.",
    "Insert Disc 114 and Press Button to Continue.": "Inserisci il disco 114 e premi un pulsante per continuare.",
}



class Italian:
    def __init__(self, cd_phrases, floppy=None, listed=None, names=None):
        """cd_phrases are the ones of the CD version. The rest is where the text comes from: the zip of the floppy version, and lines() and names() from special.py."""
        self.floppy, self.names = floppy, names or {}
        self.speech = special.Speech(listed) if listed else None
        self.whole, self.parts = {}, defaultdict(list)
        self.own = {" ".join(a.split()).lower(): b for a, b in OWN.items()}
        if not floppy:
            return
        theirs = translate.old_phrases(floppy)
        if not known(theirs):
            raise ValueError(f"{floppy.name} isn't the Italian floppy version that we know")
        for line in MAP.read_text().splitlines():
            ours, other, count = map(int, line.split())
            for i in range(count):
                phrase, text = cd_phrases[ours + i], theirs[other + i].text
                for wrong, right in CORRECTIONS.items():
                    text = text.replace(wrong, right)
                self.whole[phrase.at] = text = self._fit(phrase.text, text)
                before, after = translate.split(phrase.text), translate.split(text)
                if len(before) == len(after):
                    for a, b in zip(before, after):
                        self.parts[special.check(a)].append((phrase.room, b.strip()))

    @staticmethod
    def _fit(old, new):
        """The same number of parts, because each one has a recording, and the same variables, because they have other numbers in the floppy version."""
        extra = new.count(b"\xFF\x03") - old.count(b"\xFF\x03")
        if extra > 0:
            head, *tail = new.rsplit(b"\xFF\x03", extra)
            new = head + b" " + b" ".join(tail)
        codes = iter(CODE.findall(old))
        def variable(m):
            _, value = next((c for c in codes if c[0] == m[1]), m.groups())
            return b"\xFF" + m[1] + value
        return CODE.sub(variable, new)

    def _part(self, phrase, n, text):
        words = b" ".join(text.split())
        if not re.search(rb"[A-Za-z]", re.sub(rb"\{\d\}", b"", words)):
            return text
        if own := self.own.get(words.decode(ENCODING).lower()):
            return own.encode(ENCODING)
        if b"{" in words:
            return None
        if same := self.parts.get(special.check(words)):
            return next((t for room, t in same if room == phrase.room), same[0][1])
        found = self.speech and self.speech.find(phrase, n, words)
        texts = found[0].text if found else self.names.get(special.check(words))
        return special.translated(texts, "italian").encode(ENCODING, "replace") if texts else None

    def phrase(self, phrase):
        """A phrase of any version of the game in Italian, or None."""
        if phrase.at in self.whole:
            return self.whole[phrase.at]
        numbers = [VOICE.match(p) for p in phrase.text.split(b"\xFF\x03")]
        parts = []
        for n, text in enumerate(translate.split(phrase.text)):
            new = self._part(phrase, n, text)
            if new is None:
                return None
            parts.append((numbers[n][0] if numbers[n] else b"") + new)
        ending = b"\xFF\x02" if phrase.text.endswith(b"\xFF\x02") else b""
        codes = iter(CODE.finditer(phrase.text))
        return re.sub(rb"\{[4-7]\}", lambda m: next(codes)[0], b"\xFF\x03".join(parts)) + ending

    def picture(self, original, room):
        """The picture with the name of a part of the game, from the floppy version, in the same format as translate.picture(). original is that one's."""
        _, rooms = notes.floppy(self.floppy)
        return _with_strips(original, _strips(rooms, room))


def _strips(rooms, room):
    """The picture of a room of the floppy version, as a block for the CD version. Both are compressed in the same way, but the positions of the
    strips are counted from another place."""
    b, start = rooms[room]
    start += 8  # after the header and the number of the room
    found = {tag: b[p + 6:p + size] for tag, p, size in notes.chunks(b, start + 6, start + struct.unpack_from("<I", b, start)[0])}
    width = struct.unpack_from("<H", found[b"HD"])[0]
    picture = found[b"BM"]
    count = width // 8
    size = struct.unpack_from("<I", picture)[0]
    strips = struct.unpack_from(f"<{count}I", picture, 4)
    return b"SMAP" + struct.pack(">I", size + 4) + struct.pack(f"<{count}I", *(s + 4 for s in strips)) + picture[4 + 4 * count:size]


def _with_strips(block, strips):
    """A block with a picture, IM00, with other strips in it."""
    out, p = b"", 8
    while p < len(block):
        size = struct.unpack_from(">I", block, p + 4)[0]
        out += strips if block[p:p + 4] == b"SMAP" else block[p:p + size]
        p += size
    return block[:4] + struct.pack(">I", 8 + len(out)) + out
