#!/bin/bash
# Turns gbarun's profile into a list of functions by share of the time: profile.sh PROFILE.txt [ELF]
# ELF is the one that was built with the ROM, build/lookout-midi.elf if you leave it out.
cd "$(dirname "$0")/.." || exit 1
docker run --rm -v "$PWD":/work -w /work devkitpro/devkitarm:latest /opt/devkitpro/devkitARM/bin/arm-none-eabi-nm -nC "${2:-build/lookout-midi.elf}" |
python3 -c '
import sys, bisect, collections
syms = [(int(l[:8], 16), l[11:].strip()) for l in sys.stdin if l[9] in "tTwW"]
at = [a for a, _ in syms]
hits = collections.Counter()
for l in open(sys.argv[1]):
    pc = int(l, 16)
    i = bisect.bisect(at, pc) - 1
    hits["(BIOS: waiting)" if pc < 0x4000 else syms[i][1]] += 1
total = sum(hits.values())
for name, n in hits.most_common(16): print(f"{100 * n / total:5.1f}%  {name}")
' "$1"
