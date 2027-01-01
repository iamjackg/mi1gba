<p align="center"><img src="docs/images/mi1gba.png" alt="mi1gba" width="600"></p>

> I want to be extremely upfront: yes, **the code for this project was written entirely by Generative AI**. I have my own reservations about AI, and if this is a dealbreaker for you, I fully understand and I truly think you have a right to feel that way.
>
> I also don't want to imply that I had any direct code oversight over the 12k lines of this project. Anthropic doubled all token limits over the 2026 winter holidays, so the project went from "haha wouldn't this be silly" to "holy crap, this is actually doable" *very* quickly. My input was limited to "product management," UI/UX design, playtesting, and helping Claude with my knowledge of the game and its edge cases, and the general GBA homebrew ecosystem.
>
> This was built over two days, and is definitely standing on the shoulders of giants like ScummVM. I still don't quite know how to feel about that but, despite everything, the final product generated enough joy for me that I felt it was worth sharing.

# The Secret of Monkey Island for the Game Boy Advance

This is a SCUMM interpreter built specifically to run The Secret of Monkey Island on the Game Boy Advance. The game is fully playable from start to end on real hardware (I gave Claude a walkthrough and it built a script that plays through the entire game, finding plenty of bugs along the way).  

None of the original game files are in this repo: instead, it contains a script that is able to build the final ROM from a variety of official sources ***you*** have to provide, building a different set of features depending on what game files/versions it has access to. 

Quite excitingly, if built from the Special Edition it also includes **full voice acting** and the hint system from that version. I didn't think it would be feasible on the GBA, but it was. See further down for more details on what features are available for each of the source versions.

The interface has been completely rebuilt to work with the GBA's layout, and was inspired by the GBA version of Broken Sword. You now control Guybrush directly with the D-pad, and items and exits show up as hotspots you can highlight either by moving close to them or by pressing L/R. Similarly to MI2SE, the list of available verbs for each object has been trimmed down to just the ones that actually do something useful (or result in a joke of some sort) which makes things a lot more manageable.

Here are some screenshots featuring some Similar But Legally Distinct Pixel Art™ to give you an idea of what the interface looks like.

|                                                                                                                                                                       |                                                                                                     |
| --------------------------------------------------------------------------------------------------------------------------------------------------------------------- | --------------------------------------------------------------------------------------------------- |
| ![Dudeguy Fourhood next to an old man who's fishing on a pier. The bottom of the screen says "Talk to old guy", with a picture of the A button](docs/images/game.png) | ![A list of four things that Dudeguy can say](docs/images/dialogue.png)                             |
| ![The inventory, with a rubber duck, a waffle and a flashlight](docs/images/inventory.png)                                                                            | ![The pause menu, with settings for the volume, the voices and the language](docs/images/pause.png) |
| ![Dudeguy says "Hi! My name's Dudeguy Fourhood."](docs/images/speech.png)                                                                                             | ![The screen for saving, with a picture of a saved game](docs/images/saves.png)                     |

Other neat features:

- The music can be either MIDI-based (better size and quality) or audio based (lower quality to fit with the voices) depending on which versions you provide
- Two sound modes, one tuned for the GBA's speaker and one for headphones
- Up to nine save game slots (depending on your flashcart's size) complete with thumbnails, similar to what ScummVM does
- Support for both English and Italian text, which you can switch between at any time

The music version, voices, hints and Italian text depend on which versions of the game you have when you build it. The [next section](#what-you-need) has more information.

## What you need

You need at least **one** of these:

- **The special edition**, for PC, from [Steam](https://store.steampowered.com/app/32360/) or GOG. This is the best one to have: it includes the files of the original game, the voices, the hints and the Italian text.
- **The English CD version** for DOS. The files are called `MONKEY.000` and `MONKEY.001`.

Everything else is optional, but it adds some additional features:

| If you also have                                                                                              | You get                                                                                                                                                                                                                                                                                        |
| ------------------------------------------------------------------------------------------------------------- | ---------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| The installer of the [Ultimate Talkie Edition](https://www.gratissaugen.de/ultimatetalkies/), a free download | MIDI music. This might seem silly, but the voices take up most of the cartridge space, so using MIDI music gives you a better soundtrack than squishing the CD or SE music tracks into the remaining space. You can also choose to play with UTE's fixes to the game with `--scripts ultimate` |
| Any floppy version for DOS, in any language                                                                   | MIDI music. See above for why you'd ever want this.                                                                                                                                                                                                                                            |
| The Italian floppy version for DOS, with 256 colours                                                          | MIDI music, the original Italian translation, and the chapter screens graphics in Italian                                                                                                                                                                                                      |
| The audio tracks from the CD version                                                                          | The original recordings of the music, if you have the CD version and not the special edition.                                                                                                                                                                                                  |
| [ScummVM](https://www.scummvm.org/)                                                                           | Two background noises that the special edition doesn't have. See [`--scummvm`](#options)                                                                                                                                                                                                       |

If you have the special edition, it's definitely worth adding the Ultimate Talkie Edition's installer or a floppy version. Without either of them, the ROM uses recordings of the music, and they have to be at a much lower quality to fit on a cartridge next to the voices.

Note that to play MIDI music, you also need a General MIDI **soundfont**, which is a file with samples of instruments. The one that comes with ScummVM, `Roland_SC-55.sf2`, is found automatically if ScummVM is installed. Any other `.sf2` file should work too (size permitting).

This is what's missing if you only have some of the files:

|                     | Special edition        | CD version                              | CD version and a floppy version    |
| ------------------- | ---------------------- | --------------------------------------- | ---------------------------------- |
| The game in English | ✓                      | ✓                                       | ✓                                  |
| Voices              | ✓                      |                                         |                                    |
| Music               | Low quality recordings | Recordings, if you have the CD's tracks | MIDI                               |
| Sound effects       | All but 2              | All but 15 (all, with `--scummvm`)      | All but 15 (all, with `--scummvm`) |
| Hints               | ✓                      |                                         |                                    |
| Italian text        | ✓                      |                                         | With the Italian floppy version    |

### Programs

The build runs on Linux. It probably works on macOS and in [WSL](https://learn.microsoft.com/windows/wsl/) on Windows too, but we haven't tried it on either. Install these first:

- [uv](https://docs.astral.sh/uv/), which runs the Python scripts
- [Docker](https://docs.docker.com/engine/install/), which runs the compiler for the GBA. [Podman](https://podman.io/) should work too, but we haven't tried it. If you already have [devkitARM](https://devkitpro.org/) with libtonc, you don't need either of them.
- `make`, `gcc`, `g++`, `cmake`, `git` and [`ffmpeg`](https://ffmpeg.org/)

On Debian and Ubuntu, this should install the last ones:

    sudo apt install build-essential cmake git ffmpeg

## Building the ROM

1. Get the code. Replace the address with this repository's:

       git clone https://github.com/iamjackg/mi1gba.git
       cd mi1gba

2. Make a folder called `games` in it, and copy the files that you have there. They can be in folders or in zips, and their names don't matter: they'll be recognized automatically. If the special edition is installed in the usual place for Steam or GOG, you don't have to copy it here.

3. See what the builder can find, and which features you'd get:

       ./build.py --check

   It will also tell you what you'd need to add for each feature that's missing.

4. Build it:

       ./build.py

You'll get `build/mi1.gba`. The first time takes a few minutes, because it has to download the compiler and compress two and a half hours of speech. After that, it takes less than a minute.

If your files are somewhere else, you can give their folders or zips to `build.py` instead of copying them:

    ./build.py ~/games/monkey1 ~/Downloads/MI1_Ultimate_Talkie_Edition_1.02.zip

## Playing it

Open the ROM in an emulator like [mGBA](https://mgba.io/), or copy it to a flash cart. With voices, it's between 25 and 32 MB, so the cart needs to have space for 32 MB. If it asks for the type of save, choose "Flash 128K".

| Button | What it does                                                                                          |
| ------ | ----------------------------------------------------------------------------------------------------- |
| D-pad  | Walks                                                                                                 |
| A      | Does what it says at the bottom of the screen                                                         |
| B      | Does what it says in the corner, or skips a line of dialogue                                          |
| L / R  | Selects something else                                                                                |
| L + R  | Skips a cutscene                                                                                      |
| Select | Opens the inventory                                                                                   |
| Start  | Opens the pause menu, where you can save, load and change the settings. Press Select there for a hint |

[PLAYING.md](docs/PLAYING.md) explains the rest, like how to use items and which cartridges can save.

## Options

- `--voices intro`: only adds voices to the first conversation, kinda like what some of the floppy editions of talkie games used to do. This makes the resulting ROM only take up about 7 MB, so use it if your cartridge is small or slow to flash. `--voices none` leaves all of them out.
- `--music recordings`: uses recordings of the music even if the MIDI files are available in your source files. Use it with `--voices none` if you'd rather have the CD soundtrack in good quality than the voices.
- `--scripts ultimate`: plays the Ultimate Talkie Edition's version of the game, which fixes dozens of the original's bugs and has a narrator. You need the UTE installer for this.
- `--languages english`: leaves out the Italian text.
- `--scummvm PROGRAM`: uses that copy of ScummVM to record the sound effects that were made for AdLib cards. Use it if you don't have the special edition, or if you want the two noises that the SE is missing.
- `--only`: only uses the files that you give it, and doesn't look in `games` or in Steam's and GOG's folders.
- `-o FILE`: writes the ROM to that file.

`./build.py --help` lists a few more, for trying changes.

## If something goes wrong

- **The game isn't found.** `./build.py --check` lists the files that it couldn't use, and why. The EGA DOS versions of the game with 16 colours are only used for the MIDI music: they're not enough on their own.
- **The ROM is too large.** Add the Ultimate Talkie Edition's installer or a floppy version to use MIDI music, or use `--voices intro` or `--voices none`.

## Working on the code

[DEVELOPMENT.md](docs/DEVELOPMENT.md) explains how it's put together, how to test it, and how the sound works.

## Credits

What this project is based on, or has inside:

- [ScummVM](https://www.scummvm.org/): the file formats and the behaviour of the interpreter follow its SCUMM engine. The table that turns the MT-32's instruments into General MIDI ones comes from it too.
- The [Ultimate Talkie Edition](https://www.gratissaugen.de/ultimatetalkies/), by LogicDeLuxe: its installer has the General MIDI music and the scripts used by `--scripts ultimate`.
- [Opus](https://opus-codec.org/), by Xiph.Org and others: the voices are compressed with SILK, the part of it that was made by Skype. Its library compresses them, and our decoder and its tables are based on it.
- [ulc-codec](https://github.com/Aikku93/ulc-codec), by Ruben Nunez (Aikku93): the other codec that the voices can use.
- The Roland SC-55 soundfont that comes with ScummVM.

Tools:

- [devkitARM](https://devkitpro.org/) and [libtonc](https://github.com/devkitPro/libtonc), for compiling the ROM

- [mGBA](https://mgba.io/), for testing it

- [FFmpeg](https://ffmpeg.org/), [uv](https://docs.astral.sh/uv/) and [Pillow](https://python-pillow.github.io/)

- [Claude](https://claude.com/claude-code), which wrote all of the code

This is a fan project. It isn't affiliated with or endorsed by Lucasfilm, Disney or Nintendo.

## License

The code is under the [GPL, version 3](COPYING) or later, like ScummVM's. That doesn't include any part of the game, obviously.

Remember: never pay more than $0 for a GBA homebrew game (but do pay for the original game)! If somebody is trying to sell you a cartridge with this game on it, they're scamming you.
