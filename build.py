#!/usr/bin/env -S uv run --script
# /// script
# requires-python = ">=3.11"
# dependencies = []
# ///
"""Builds a Game Boy Advance ROM of The Secret of Monkey Island from your own copy of the game.

Give it the folders or zips that you have, or put them in the "games" folder. The special edition from Steam is found on its own. Use --check to see what it
finds, and which features you'd get, without building anything.
"""
import argparse
import os
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent
sys.path.insert(0, str(ROOT / "tools"))
sys.dont_write_bytecode = True

import finder  # noqa: E402
import italian  # noqa: E402
import pack  # noqa: E402
import special  # noqa: E402
import translate  # noqa: E402
import ultimate  # noqa: E402

BUILD = ROOT / "build"
IMAGE = "devkitpro/devkitarm@sha256:116afba8df8453961de2936ffab20dd441edf4d682856c1ec8b0e53d7ed0bbf5"
SOURCES = {  # the codecs for the voices, which are downloaded if you don't have them
    "silk": ("OPUS", "https://github.com/xiph/opus", "02ba31e11009478dfde4a0604f2e56a8cefd7548"),
    "ulc": ("ULC", "https://github.com/Aikku93/ulc-codec", "a46d5cac26215eca213e0bea2f3af7fb545bc4da"),
}
CARTRIDGE = 32 << 20


def arguments():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("paths", nargs="*", metavar="PATH", help="a folder, a zip or a soundfont to use, before the ones that are found")
    ap.add_argument("--check", action="store_true", help="only say what was found and which features the ROM would have")
    ap.add_argument("-o", "--output", type=Path, help="where to write the ROM (default: build/NAME.gba)")
    ap.add_argument("--voices", choices=["all", "intro", "none"], help='"intro" is only the first conversation, for a ROM of about 6 MB (default: all)')
    ap.add_argument("--music", choices=["notes", "recordings"], help="play the music from notes, or use the CD's recordings (default: notes, if there are any)")
    ap.add_argument("--scripts", choices=["original", "ultimate"], default="original", help='"ultimate" uses the scripts of the Ultimate Talkie Edition (default: original)')
    ap.add_argument("--languages", default="all", help='"english" leaves out the Italian text (default: all)', choices=["all", "english"])
    ap.add_argument("--only", action="store_true", help="only use the paths that you give, and don't look anywhere else")
    more = ap.add_argument_group("for trying changes")
    more.add_argument("--name", default="mi1", help="the name of the files in the build folder (default: mi1)")
    more.add_argument("--codec", choices=["silk", "ulc", "adpcm"], default="silk", help="how the voices are compressed (default: silk)")
    more.add_argument("--start", type=int, metavar="ROOM", help="start in this room, or with one of the game's shortcuts")
    more.add_argument("--items", metavar="LIST", help="start on the dock with these objects, like 377,164")
    more.add_argument("--data-only", action="store_true", help="stop when build/NAME/game.bin is ready, without compiling the ROM")
    more.add_argument("--scummvm", type=Path, help="record the effects that are only for AdLib cards with this ScummVM, instead of using the special edition's")
    return ap.parse_args()


def describe(found, args):
    """Prints what there is, and what's missing. Returns what to use for each feature that has a choice."""
    print("Found:")
    for name, path in [
        ("the game", found.game_from), ("special edition", found.pak and found.pak.parent), ("floppy version", found.floppy), ("Italian floppy version", found.italian),
        ("Ultimate Talkie Edition", found.installer), ("CD tracks", found.tracks_from), ("soundfont", found.soundfont),
    ]:
        print(f"  {name + ':':<26}{path or '-'}")
    for path, why in found.ignored:
        print(f"  not used: {path}: {why}")
    if not found.game:
        raise SystemExit("\nYou need the special edition or the English CD version of the game. If you have one, add its folder to the command.")

    has_notes = bool((found.floppy or found.installer) and found.soundfont)
    has_recordings = bool(found.tracks or found.audio)
    music = args.music or ("notes" if has_notes else "recordings" if has_recordings else None)
    if music == "notes" and not has_notes:
        raise SystemExit("\n--music notes needs a floppy version or the Ultimate Talkie Edition's installer, and a soundfont.")
    if music == "recordings" and not has_recordings:
        raise SystemExit("\n--music recordings needs the special edition or the CD's tracks.")
    voices = args.voices or ("all" if found.audio else "none")
    if voices != "none" and not found.audio:
        raise SystemExit("\n--voices needs the special edition.")
    if args.scripts == "ultimate" and not found.installer:
        raise SystemExit("\n--scripts ultimate needs the Ultimate Talkie Edition's installer.")
    if args.scripts == "ultimate" and voices == "intro":
        raise SystemExit("\n--voices intro only works with --scripts original.")
    text = args.languages == "all" and bool(found.italian or found.audio and found.names)
    effects = bool(args.scummvm or found.audio)

    print("\nFeatures:")
    def feature(there, name, missing=""):
        print(f"  [{'x' if there else ' '}] {name}" + (f": {missing}" if not there and missing else ""))
    feature(True, "The whole game in English")
    turned_off = lambda flag, need: f"turned off with {flag}" if flag else f"needs {need}"
    feature(voices == "all", "Voices for the whole game",
            "only for the first conversation, because of --voices intro" if voices == "intro" else turned_off(args.voices and "--voices none", "the special edition"))
    feature(music == "notes", "Music from notes",
            turned_off(args.music == "recordings" and has_notes and "--music recordings",
                       "a floppy version or the Ultimate Talkie Edition's installer" if found.soundfont else "a soundfont, and a floppy version or the Ultimate Talkie Edition's installer"))
    if music != "notes":
        feature(music, "Recorded music" + (", at a lower quality so that it fits next to the voices" if voices == "all" else ""), "needs the special edition or the CD's tracks")
    feature(effects, "The 15 sound effects that were only for AdLib cards", "needs the special edition or --scummvm")
    if effects and not args.scummvm:
        print("      (without --scummvm, one is missing in the hold of the ghost ship, and one in the giant monkey head)")
    feature(found.pak, "Hints", "needs the special edition")
    feature(text, "Italian text", turned_off(args.languages == "english" and "--languages english", "the special edition or the Italian floppy version"))
    if text:
        feature(found.italian, "The original Italian translation, with the names of the parts of the game",
                "needs the Italian floppy version. You'll get the special edition's text, and those names in English")
    feature(args.scripts == "ultimate", "The Ultimate Talkie Edition's fixes and narrator",
            "add --scripts ultimate to use them" if found.installer else "needs the Ultimate Talkie Edition's installer, and --scripts ultimate")
    print()
    return music, voices, text


def run(*command, quiet=False):
    """quiet only shows what the command says if it fails."""
    done = subprocess.run([str(c) for c in command], cwd=ROOT, text=True, **({"stdout": subprocess.PIPE, "stderr": subprocess.STDOUT} if quiet else {}))
    if done.returncode:
        raise SystemExit(f"{done.stdout or ''}\nThis command failed: {' '.join(map(str, command))}")


def compiler():
    """How to run make with devkitARM: with the one that's installed, or in a container."""
    if (devkit := os.environ.get("DEVKITARM")) and Path(devkit).is_dir() and (Path(devkit).parent / "libtonc").is_dir():
        return ["make", f"DEVKITPRO={Path(devkit).parent}"]
    for program in ("docker", "podman"):
        if shutil.which(program):
            user = ["-u", f"{os.getuid()}:{os.getgid()}"] if program == "docker" else []
            return [program, "run", "--rm", *user, "-v", f"{ROOT}:/work", "-w", "/work", IMAGE, "make"]
    return None


def missing_programs(voices, args):
    needed = ["make", "gcc", "g++", "ffmpeg"]
    if voices != "none" and args.codec != "adpcm":
        needed += ["git"] + (["cmake"] if args.codec == "silk" else [])
    missing = [p for p in needed if not shutil.which(p)]
    if not args.data_only and not compiler():
        missing.append("docker (or podman, or devkitARM with libtonc)")
    return missing


def codec_source(codec):
    """The folder with a codec's source: the one in the environment, or a copy that's downloaded once."""
    variable, address, commit = SOURCES[codec]
    if given := os.environ.get(variable):
        return Path(given).expanduser().resolve()
    folder = BUILD / f"{codec}-source"
    if not (folder / ".git" / "ready").exists():
        print(f"Downloading {address}")
        folder.mkdir(parents=True, exist_ok=True)
        run("git", "init", "-q", folder)
        run("git", "-C", folder, "fetch", "-q", "--depth", "1", address, commit)
        run("git", "-C", folder, "checkout", "-q", "FETCH_HEAD")
        (folder / ".git" / "ready").touch()
    return folder


def main():
    args = arguments()
    found = finder.find([*args.paths, *([] if args.only else finder.places())])
    music, voices, text = describe(found, args)
    if missing := missing_programs(voices, args):
        print("These programs have to be installed first:", ", ".join(missing))
        if not args.check:
            sys.exit(1)
    if args.check:
        return

    folder = BUILD / args.name
    folder.mkdir(parents=True, exist_ok=True)
    helpers = ["build/adpcm", "build/levels"]
    options = []
    if voices != "none":
        helpers.append("build/voicelimit")
        if args.codec != "adpcm":
            helpers.append({"silk": "build/silkpack", "ulc": "build/ulcencodetool"}[args.codec])
            options.append(f"{SOURCES[args.codec][0]}={codec_source(args.codec)}")
    run("make", "-s", *helpers, *options, quiet=True)

    adlib = None
    if args.scummvm:
        adlib = BUILD / "adlib"
        if not adlib.is_dir():
            game = BUILD / "game"
            game.mkdir(exist_ok=True)
            for n, b in enumerate(found.game):
                (game / f"MONKEY.00{n}").write_bytes(b)
            run(sys.executable, "tools/adlib.py", game, args.scummvm.expanduser(), adlib)

    translated = None
    if text:
        translated = italian.Italian(translate.phrases(pack.Game(*found.game)), found.italian,
                                     special.lines(found.audio) if found.audio else None, special.names(found.names) if found.names else None)
    tracks = pack.Tracks(found.tracks, found.tracks_archive, found.audio) if found.tracks or found.audio else None
    sources = pack.Sources(
        game=found.game, installer=ultimate.Installer(found.installer) if found.installer else None, use_ultimate=args.scripts == "ultimate",
        floppy=found.floppy if music == "notes" else None, soundfont=found.soundfont if music == "notes" else None, tracks=tracks, adlib=adlib,
        audio=found.audio, pak=found.pak, italian=translated)
    print("Reading the game. If it has voices, the first time takes a few minutes.")
    # The background noises only fit if there aren't any voices.
    pack.build(sources, folder / "game.bin", voices, args.codec, ambience=music == "recordings" and voices != "all", tools=BUILD, cache=BUILD / "voice-cache")
    if args.data_only:
        return

    print("Compiling")
    run(*compiler(), "-s", "rom-inside", f"NAME={args.name}", f"CODEC={args.codec if voices != 'none' else ''}", f"ITEMS={args.items or ''}", f"START={args.start or ''}", quiet=True)
    rom = BUILD / f"{args.name}.gba"
    size = rom.stat().st_size
    if size > CARTRIDGE:
        raise SystemExit(f"The ROM is {size / (1 << 20):.1f} MB, and cartridges only have 32. Try --voices intro or --voices none.")
    if args.output:
        rom = Path(shutil.copy(rom, args.output))
    print(f"\n{rom}: {size / (1 << 20):.1f} MB. It has parts of the game in it, so don't share it.")


if __name__ == "__main__":
    main()
