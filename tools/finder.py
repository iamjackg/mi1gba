"""Recognizes the versions of the game that build.py can use, by what's in the files instead of their names."""
import hashlib
import os
import re
import zipfile
from dataclasses import dataclass, field
from pathlib import Path

import italian
import notes
import special
import translate

# The CD version's MONKEY.000 and MONKEY.001. The special edition's copy is the same.
CD_HASHES = ("8f40364323a755b1b69fa026a4bb4f351cd3bf330cc005d91fa5d77f55cadefe",
             "d9c4098404e73fde279f4a4d3d819ccfa2c7a149c436dc7fce553018084db661")
TRACK = re.compile(r"track[ _-]?0*(\d+)\.(flac?|ogg|mp3|wav)$", re.IGNORECASE)
MUSIC_TRACKS = 20  # the ones after it are only background noises, or repeated
DEPTH = 3  # how many folders to go into
STEAM = "steamapps/common/The Secret of Monkey Island Special Edition"
SOUNDFONTS = [
    "/usr/share/scummvm/Roland_SC-55.sf2", "/usr/local/share/scummvm/Roland_SC-55.sf2", "/usr/share/soundfonts/default.sf2", "/usr/share/soundfonts/FluidR3_GM.sf2",
    "/usr/share/sounds/sf2/default-GM.sf2", "/usr/share/sounds/sf2/FluidR3_GM.sf2", "/opt/homebrew/share/scummvm/Roland_SC-55.sf2",
    "/Applications/ScummVM.app/Contents/Resources/Roland_SC-55.sf2",
]


@dataclass
class Found:
    game: tuple = None  # the contents of MONKEY.000 and MONKEY.001
    game_from: Path = None
    pak: Path = None
    audio: Path = None
    names: Path = None  # uiText.info
    installer: Path = None
    floppy: Path = None  # for its notes
    italian: Path = None  # the Italian floppy version
    tracks: dict = field(default_factory=dict)
    tracks_from: Path = None
    tracks_archive: Path = None  # the zip that they're in, or None
    soundfont: Path = None
    ignored: list = field(default_factory=list)  # (path, why)


class Folder:
    """A folder or a zip, with the files that are right in it, or in the zip at any level: {name in lower case: how to get it}"""

    def __init__(self, path):
        self.path, self.archive = path, path if path.is_file() else None
        if self.archive:
            with zipfile.ZipFile(path) as z:
                names = [n for n in z.namelist() if not n.endswith("/")]
            self.files = {n.rsplit("/", 1)[-1].lower(): n for n in names}
        else:
            self.files = {p.name.lower(): p for p in path.iterdir() if p.is_file()}

    def read(self, name):
        if not self.archive:
            return self.files[name].read_bytes()
        with zipfile.ZipFile(self.archive) as z:
            return z.read(self.files[name])


def places():
    """Where to look when nobody says where the files are: the games folder, and where Steam and GOG install the special edition."""
    home = Path.home()
    steam = [home / ".local/share/Steam", home / ".steam/steam", home / "snap/steam/common/.local/share/Steam", home / ".var/app/com.valvesoftware.Steam/data/Steam",
             home / "Library/Application Support/Steam", Path("C:/Program Files (x86)/Steam"), Path("/mnt/c/Program Files (x86)/Steam")]
    gog = [root / "Monkey Island SE" for root in (home / "GOG Games", Path("C:/GOG Games"), Path("C:/Program Files (x86)/GOG Galaxy/Games"))]
    return [p for p in (Path(__file__).resolve().parent.parent / "games", *(s / STEAM for s in steam), *gog) if p.is_dir()]


def _inside(path, depth=DEPTH):
    if path.is_file():
        yield path
        return
    yield path
    for p in sorted(path.iterdir()):
        if p.is_file() and p.suffix.lower() in (".zip", ".sf2") or p.is_dir() and depth and not p.name.startswith("."):
            yield from _inside(p, depth - 1)


def _look(found, folder):
    files, path = folder.files, folder.path
    if "monkey1.pak" in files and not folder.archive and not found.pak:
        found.pak = files["monkey1.pak"]
        found.game, found.game_from = special.classic(found.pak), path
        if all((path / "audio" / name).is_file() for name in ("speech.info", "Speech.xwb", "SFXNew.xwb", "MusicOriginal.xwb")):
            found.audio = path / "audio"
        if (path / "localization/uiText.info").is_file():
            found.names = path / "localization/uiText.info"
        return True
    if "patch10.000" in files and "patch10.001" in files and "monster.tbl" in files and folder.archive:
        found.installer = found.installer or path
        return True
    if "000.lfl" in files and any(n.endswith(".lec") for n in files):
        if len(notes.mt32_sounds(path)) < MUSIC_TRACKS - 1:
            found.ignored.append((path, "it doesn't have the music of a floppy version of Monkey Island 1"))
            return True
        found.floppy = found.floppy or path
        try:
            text = translate.old_phrases(path)
        except (ValueError, IndexError):
            return True  # another version, that's only good for its music
        if italian.known(text):
            found.italian = found.italian or path
        elif any(b"Versione Italiana" in p.text for p in text):
            found.ignored.append((path, "its Italian text isn't the same as in the version that we know, so only its music is used"))
        return True
    used = False
    index = next((n for n in files if n.endswith(".000")), None)
    if index and index[:-1] + "1" in files:
        game = folder.read(index), folder.read(index[:-1] + "1")
        used = tuple(hashlib.sha256(b).hexdigest() for b in game) == CD_HASHES
        if used and not found.game:
            found.game, found.game_from = game, path
        elif not used:
            found.ignored.append((path, "its .000 and .001 files aren't the ones of the English CD version of Monkey Island 1"))
    tracks = {int(m[1]): f for n, f in files.items() if (m := TRACK.search(n))}
    # Other games have tracks too, so they have to be next to the game.
    if used and set(range(1, MUSIC_TRACKS)) <= tracks.keys() and not found.tracks:
        found.tracks, found.tracks_from, found.tracks_archive = tracks, path, folder.archive
    return used


def find(paths):
    """Looks in all of these files and folders. The first one that has something is the one that's used for it."""
    found = Found()
    for root in paths:
        root = Path(os.path.expanduser(root))
        if not root.exists():
            raise SystemExit(f"{root} doesn't exist")
        for path in _inside(root):
            if path.suffix.lower() == ".sf2":
                found.soundfont = found.soundfont or path
                continue
            if path.is_file() and not zipfile.is_zipfile(path):
                found.ignored.append((path, "it isn't a zip or a soundfont"))
                continue
            try:
                known = _look(found, Folder(path))
            except (OSError, ValueError, KeyError, zipfile.BadZipFile) as e:
                found.ignored.append((path, f"it can't be read: {e}"))
                continue
            if path.is_file() and not known and not any(p == path for p, _ in found.ignored):
                found.ignored.append((path, "it isn't a version of the game that can be used here"))
    found.soundfont = found.soundfont or next((Path(p) for p in SOUNDFONTS if Path(p).is_file()), None)
    return found
