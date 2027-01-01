"""Lists what each translated phrase is in English, so that playthrough and itemtest can follow their steps in another language. tools/pack.py writes the list next to game.bin.

It has lines with the translated phrase, a tab, and the English ones that it stands for, with " / " between them. Don't add it to the repository: it's the text of the game.
"""
import re

import translate


def _plain(text):
    """Without the codes that aren't letters. 15 is the trademark symbol. Not with split(), because it takes \\x85, an accented letter here, for a space."""
    return re.sub(rb"[\x00-\x0e\x10-\x20]+", b" ", re.sub(rb"\{\d+\}", b"", text)).strip(b" ")


def write(path, pairs):
    """pairs are the English phrases and their translations."""
    found = {}
    for old, new in pairs:
        old, new = ([_plain(p) for p in translate.split(text.rstrip(b"\0"))] for text in (old, new))
        for i, part in enumerate(new):
            english = old[min(i, len(old) - 1)]
            if english and part:
                found.setdefault(part, {})[english] = True
    path.write_bytes(b"".join(new + b"\t" + b" / ".join(old) + b"\n" for new, old in found.items()))
