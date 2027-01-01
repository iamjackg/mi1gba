#!/usr/bin/env -S uv run --script
# /// script
# requires-python = ">=3.11"
# dependencies = []
# ///
"""Writes tools/italian_floppy.map, which says where the Italian floppy version has the text of the CD version:

    floppymap.py CD_GAME_DIR ENGLISH_FLOPPY_ZIP ITALIAN_FLOPPY_ZIP

It only has to run again if translate.phrases() or translate.old_phrases() list the text in another order. The two floppy versions have the same scripts, so the CD
version is compared with the English one. Each line of the map has three numbers: a position in translate.phrases(), one in translate.old_phrases(), and how many
phrases follow each other from there in both.
"""
import re
import sys
from collections import Counter, defaultdict
from difflib import SequenceMatcher
from pathlib import Path

import translate
from pack import Game

OUT = Path(__file__).with_name("italian_floppy.map")
CREDITS, SLEEPING_DOGS = ("S", 127), ("V", 475)  # the only scripts that aren't the same in both floppy versions
SAME_CREDITS, LAST_CREDITS = 112, 5  # how many lines are the same at the start and at the end
ALIKE = 0.75


def key(text):
    return b" ".join(translate.split(text)).lower().translate(None, b" .,!?'-^") or text.strip(b"@")


def by_script(phrases):
    found = defaultdict(list)
    for i, p in enumerate(phrases):
        found[p.script].append(i)
    return found


def main():
    cd_folder, *floppies = map(Path, sys.argv[1:])
    cd = translate.phrases(Game(*(next(p for p in cd_folder.iterdir() if p.suffix == f".00{n}").read_bytes() for n in range(2))))
    english, italian = map(translate.old_phrases, floppies)
    scripts, english_scripts, italian_scripts = map(by_script, (cd, english, italian))
    found = {}

    def add(i, j):
        found.setdefault(i, j)

    for script, ours in scripts.items():
        words = Counter(key(cd[i].text) for i in ours)
        # Objects have other numbers on the CD, so this looks for the script with the most text in common.
        def common(other):
            theirs = english_scripts[other]
            return sum((words & Counter(key(english[j].text) for j in theirs)).values()), other == script, -abs(len(theirs) - len(ours))
        best = max((s for s in english_scripts if s[0] == script[0]), key=common)
        if not common(best)[0]:
            continue
        theirs = english_scripts[best]
        a, b = [key(cd[i].text) for i in ours], [key(english[j].text) for j in theirs]
        for kind, i, i_end, j, j_end in SequenceMatcher(None, a, b, autojunk=False).get_opcodes():
            for x, y in zip(range(i, i_end), range(j, j_end)) if i_end - i == j_end - j else ():
                if kind == "equal" or SequenceMatcher(None, a[x], b[y]).ratio() > ALIKE:
                    add(ours[x], theirs[y])
    places = defaultdict(list)
    for j, p in enumerate(english):
        places[key(p.text)].append(j)
    for i, p in enumerate(cd):
        if i not in found and (same := places.get(key(p.text))):
            add(i, min(same, key=lambda j: (english[j].room != p.room, english[j].op != p.op)))

    def in_italian(j):
        script = english[j].script
        ours, theirs = english_scripts[script], italian_scripts[script]
        n = ours.index(j)
        if len(ours) == len(theirs):
            return theirs[n]
        assert script in (CREDITS, SLEEPING_DOGS), script
        if script == CREDITS and n >= len(ours) - LAST_CREDITS:
            return theirs[n - len(ours)]
        return theirs[n] if n < (SAME_CREDITS if script == CREDITS else len(theirs)) else None

    runs = []
    for i, j in sorted(found.items()):
        # Lines without any words don't have a translation.
        if (j := in_italian(j)) is None or not re.search(rb"[A-Za-z]", b" ".join(translate.split(cd[i].text))):
            continue
        if runs and i == runs[-1][0] + runs[-1][2] and j == runs[-1][1] + runs[-1][2]:
            runs[-1][2] += 1
        else:
            runs.append([i, j, 1])
    OUT.write_text("".join(f"{i} {j} {n}\n" for i, j, n in runs))
    print(f"{OUT.name}: {sum(n for *_, n in runs)} of {len(cd)} phrases, in {len(runs)} runs")


if __name__ == "__main__":
    main()
