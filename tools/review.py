#!/usr/bin/env -S uv run --script
# /// script
# requires-python = ">=3.11"
# dependencies = []
# ///
"""Ask other language models to review the engine, with the llm program.

    review.py OUT_DIR [MODEL ...]     without -y, it only says how large the question is
    review.py -y OUT_DIR [MODEL ...]  asks, once per model, and writes OUT_DIR/MODEL.md

Each model gets all of the engine and the scripts that prepare its data in one question, so every call costs
real money: about 85,000 tokens to read, plus the answer. None of the game's own data is sent.
"""
import argparse
import subprocess
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
FILES = ["src/scumm.h", "src/scumm.cpp", "src/actor.cpp", "src/gfx.cpp", "src/ui.cpp", "src/sound.cpp",
         "src/gba_main.cpp", "src/host_main.cpp", "tools/pack.py", "tools/notes.py", "tools/adpcm.c"]
# Options for each model. The limits include the tokens that they think with.
MODELS = {
    "gemini-4-neon": {"thinking_level": "medium", "max_output_tokens": 60000, "timeout": 1500},
    "gpt-6.2-astra": {"reasoning_effort": "high", "max_tokens": 50000},
}

CONTEXT = """\
You're reviewing a hobby project: a small SCUMM v5 interpreter that plays The Secret of Monkey Island (VGA CD version) on a real
Game Boy Advance. All of its source is below. The file formats and behaviour are meant to follow ScummVM's engines/scumm.

How it works:
- tools/pack.py runs on the PC. It copies the game's resource file without its XOR and sounds, behind tables of offsets, into
  game.bin, which is linked into the ROM. Scripts, pictures and costumes are read in place from the cartridge.
- The ROM is built with devkitARM: g++ -std=gnu++20 -O2 -mthumb -mcpu=arm7tdmi -fno-exceptions -fno-rtti
  -fno-threadsafe-statics. HOT functions are ARM code in IWRAM (32 KB). BIG data is in EWRAM (256 KB, about 12 KB free).
- src/host_main.cpp runs the same engine on a PC with AddressSanitizer and UBSan, and random button presses have been run
  through it for hundreds of thousands of ticks without errors. The GBA front end is only tested in mGBA and by hand.
- Video is mode 4 with page flipping. A tick of the engine is normally 6 video frames.
- soundMix() runs in the vblank interrupt, once per frame, and can interrupt anything in the main loop.
- The player uses the D-pad and buttons, and there's no cursor. ui.cpp decides what's selected and feeds the game's own scripts
  with clicks. A does what the bar at the bottom says, B does another verb or goes back, L and R select, or skip a cutscene
  if they're pressed together, Select opens the inventory, and Start opens the pause menu, where the game waits.

Already known, so please don't report these:
- There's no saving (the pause menu shows it greyed out), no screen shake or wipes, and no boxes drawn by scripts. Text printed to slots other than
  0 is ignored.
- Rooms 19, 32, 51 and 88 stop if you start directly in them. Only the title, the lookout and part of the dock have been played
  carefully, so opcodes and situations from later in the game are the least tested part.
- The two cameras (camX and viewX) can fight each other, samples aren't interpolated or filtered when played high, and scrolling
  copies the whole picture.
- Constants for this one game (object, script and variable numbers) are intentional.
"""

REQUEST = """\
Review the code above. Look for real defects: things that would crash, corrupt memory, hang, stop the game from being finished,
or behave differently from the original interpreter in a way that this game would notice. Look at these too:
- opcodes that are decoded or implemented differently from ScummVM's v5 interpreter, including the parameter bits and signedness
- races between the vblank interrupt and the main loop, and GBA hardware rules (DMA, VRAM byte writes, FIFO timing, IRQs)
- undefined behaviour, overflows, and out-of-bounds or stale pointers
- anything else in the design that looks odd or that will hurt once saving is added

Rules:
- Trace each problem through the code before you report it. Leave out anything you talked yourself out of, style, naming, and
  general advice. A short list of real problems is worth much more than a long one.
- If a claim depends on how ScummVM or the GBA behaves, say whether you're certain or going from memory.
- Order by how much they matter, 20 at most. For each: a title, the file and function, a quote of the exact line or lines, what
  goes wrong and with which input or in which situation, the smallest fix, and your confidence (high, medium or low).
- End with up to five sentences on what's most worth testing.
"""


def prompt():
    parts = [CONTEXT]
    for name in FILES:
        parts.append(f"\n===== {name} =====\n{(ROOT / name).read_text()}")
    return "\n".join(parts) + "\n===== END OF THE SOURCE =====\n\n" + REQUEST


def ask(model, text, out):
    options = [a for k, v in MODELS[model].items() for a in ("-o", k, str(v))]
    done = subprocess.run(["llm", "-m", model, "-u", *options], input=text, capture_output=True, text=True, timeout=1800)
    (out / f"{model}.md").write_text(done.stdout)
    return f"{model}: exit {done.returncode}, {len(done.stdout)} characters\n{done.stderr[-1500:]}"


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("-y", action="store_true", help="really ask")
    ap.add_argument("out", type=Path)
    ap.add_argument("models", nargs="*", default=list(MODELS), metavar="MODEL")
    args = ap.parse_args()
    text = prompt()
    args.out.mkdir(parents=True, exist_ok=True)
    (args.out / "prompt.txt").write_text(text)
    print(f"{len(text)} characters, very roughly {len(text) * 10 // 32} tokens, for {', '.join(args.models)}")
    if args.y:
        with ThreadPoolExecutor() as pool:
            for line in pool.map(lambda m: ask(m, text, args.out), args.models):
                print(line)


if __name__ == "__main__":
    main()
