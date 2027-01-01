# Working on it

This is for changing the interpreter or the build tools, and for finding out how they work. The [README](../README.md) is about building the ROM, and [PLAYING.md](PLAYING.md) is about the controls.

## How it's put together

`build.py` looks for the game's files with `tools/finder.py`, which recognizes them by what's in them. Then `tools/pack.py` turns them into one file, `build/mi1/game.bin`, which has everything laid out so that the GBA can read it in place. The interpreter in `src` is compiled
together with that file into the ROM. The file formats and behaviour follow [ScummVM](https://www.scummvm.org/)'s.

If you only want the data, for the test programs, `./build.py --data-only` stops before compiling the ROM. The options at the end of `./build.py --help` are for trying changes too.

## Testing it

There are two main test programs, and both write screenshots without opening a window. The first is
the interpreter built for the PC, with checks for memory errors. It's the quickest way to see
what the scripts are doing:

    make host
    mkdir -p build/shots
    ./build/scumm-host build/mi1/game.bin build/shots 400 -t -n 10:R 20:A 300:shot

- `-t`: prints the state of the game each time it changes
- `-n`: skips the title and the arrival scene, for when you only want to try the lookout
- `-r28`: starts in room 28 instead, for trying one that's far from the start. Not all rooms work that way, because
  the game normally gets them ready in earlier scenes. Numbers from 100 up are the shortcuts that the original's developers used, which do get everything ready: 113 is right before the fight with the
  Sword Master, and 333 is the ending. The rest are in script 1.
- `-fgames.sav`: keeps the save memory in that file, for trying saved games. mGBA can open it too.
- `-i377`: gives Guybrush object 377, the chicken, for trying the inventory. You can use it more than once.
- `20:A`: presses A at tick 20 (there are about 10 ticks a second)
- `300:shot`: saves a picture at tick 300

To look for crashes, `tools/monkeytest.sh 64 6000` presses random buttons in that program, here
in 64 runs of 6000 ticks. You can add the options above at the end, like `-n -i377`.

If you change how exits work, try all of the game's exits with `exittest`, which only takes a few seconds:

    make exittest
    ./build/exittest build/mi1/game.bin | sort -t' ' -k2n

It starts the game in each room, puts Guybrush next to each exit and presses A. You'll get a line for each one that
says if he went somewhere else. Locked doors and exits that need a puzzle solved first are listed as
`STILL THERE` or `hidden`, and there should be at least 94 that say `ok`.

If you change how things are selected when Guybrush gets close to them, add `near`. It puts him where he'd stand to use each thing, and
checks that it's the one that gets selected:

    ./build/exittest build/mi1/game.bin near | sort -t' ' -k2n

At least 170 should say `ok`. The rest are things that he can't get to at that point in the game, or that share their place with something else, like
two pirates at the same table. You can still choose those with L and R.

If you change which verbs are offered, `verbs` lists what A does with each thing, and what B offers after the `|`. The names use the character set of old
DOS computers, so they have to be converted:

    ./build/exittest build/mi1/game.bin verbs | iconv -f cp850 -t utf8 | sort -t' ' -k2n

If you change how people walk, `maze` tries the rooms where scripts open and close paths. It walks between all of the open places in the captain's cabin and in 12 layouts of the maze under Monkey Island, and all 13
lines should end with `ok`:

    ./build/exittest build/mi1/game.bin maze | sort -t' ' -k4n

If you change the inventory, the verbs, the pause menu or how lines and cutscenes are skipped, run `itemtest`. It opens the inventory, uses things, gives them to people and skips what
some of them say, in about 50 short checks that take a few seconds. It also uses the pause menu to change the settings, save and load, skips the title screen, and watches Guybrush's arrival all the way to the dock. The last line should say `0 failed`:

    make itemtest
    ./build/itemtest build/mi1/game.bin

If you change anything that the game has to remember, run `savetest`. It plays with random buttons in different rooms, saves, and checks that the game goes on in exactly the same way after loading. It
also cuts the power in the middle of saving, fills up the memory, and damages a saved game. The last line should say `0 failed`, and how large the largest saved game was:

    make savetest
    ./build/savetest build/mi1/game.bin 200

> ⚠️ Don't run two copies of `savetest` from the same folder at once. They write their saved games to the same files in `build`, so you'd get failures that aren't real.

If you change how the view moves, run `chasetest`. It follows the shopkeeper to the Sword Master's house, and checks that you can always see where he leaves. The last line should start with `0 ticks`:

    make chasetest
    ./build/chasetest build/mi1/game.bin

With `itemtest`, you can also write your own check. This one starts in room 57, gives Guybrush object 568, the fish, puts it in his hand and uses it on object 655, the troll.
All of the steps are listed at the top of `tools/itemtest.cpp`:

    ./build/itemtest build/mi1/game.bin 57 568 take:568 on:655 lost:568

### Checking the hints

`playthrough`, from the next section, can also show you the hint that a player would get at each point of the game. Add `-h`, and it prints the last step of the hint each time that it changes. It gives away the whole game!

    ./build/playthrough build/mi1/game.bin tools/playthrough.txt -q -h

### Playing the whole game

To find out if the game can still be finished after a change, run `playthrough`. It plays from the title to the end of the credits with the GBA's buttons, by following the steps in `tools/playthrough.txt`.
That's more than two and a half hours of game, and it takes about five seconds:

    make playthrough
    mkdir -p build/play
    ./build/playthrough build/mi1/game.bin tools/playthrough.txt -q

You'll see the name of each chapter, and the last line should start with the time and `The end of the script`. If a step doesn't work, it stops there, tells you what else could have been
done, and saves a picture of the screen in `build/play/stuck.ppm`.

- `-q`: only prints the chapters, for when you want to know if it still works. Without it, you'll get every step.
- `-v`: also prints everything that's said, for finding out why a step doesn't work
- `-s5`: uses other random numbers. They decide things like which pirates you meet and where the paths go under Monkey Island, so try a few of these
  if you change how people walk or how things are selected.
- `-wstates.txt`: writes the room, the inventory and the game's variables to a file after each step, for comparing two versions of the interpreter
- `-h`: prints the [hints](#checking-the-hints)
- `-m`: lists the lines that people say without a voice
- `-t`: plays with the voices turned off, like "Text" in the pause menu. Try it if you change how long lines stay on the screen, because scripts often wait for them.
- `-lbuild/mi1/phrases.tsv`: plays [in Italian](#the-italian-text). Try it if you change how text is shown or translated.
- `-dbuild/other`: puts the pictures in that folder, for running several at once

The script has one step on each line, like `use 568 fish on 655 troll`, and all of them are explained at the top of `tools/playthrough.cpp`. Most of them don't say which way to walk or which button to press, because the program works that out
from what's on the screen. It also follows the shopkeeper to the Sword Master's house, and finds the ghost ship with the navigator's head, so there aren't any fixed paths for those.

> It can tell you that the game can be finished, but it doesn't notice if something looks or sounds wrong.

### Starting with some items

It takes a while to find something to pick up, so if you want to try the inventory in an emulator or on a GBA, build a ROM that starts with some things in it.
It skips the title and the lookout, and starts on the dock, next to the poster and a short walk from the SCUMM Bar. `--name` keeps it apart from your usual ROM:

    ./build.py --name items --items 377,164,362,363,395

To try one part of the game, `--start 51` builds a ROM that starts in room 51, the circus. It works with the same numbers as `-r` in the first test program. `--voices intro` makes a ROM of about 7 MB, which is a lot quicker to flash.

### Running the ROM in mGBA

The second main program runs the real ROM in mGBA. It reports how many pictures a second it draws and
saves the sound too. It needs [mGBA](https://github.com/mgba-emu/mgba)'s source, built in its `build` folder. Set `MGBA` to where it is, if it isn't `~/gits/mgba`:

    make gbarun
    mkdir -p build/t1
    ./build/gbarun build/mi1.gba build/t1 1700 0-60:B 120:R 300:shot

The save memory is empty each time you run it. To keep it in a file, add `save=FILE` before the first event. mGBA can also open that file, if it has the same name as the ROM and ends in `.sav`.

To see how variables change while the ROM runs, add `watch=` and up to 8 addresses in hexadecimal, separated by commas. You'll get their values, as 16-bit numbers, each time there's a new picture. `arm-none-eabi-nm -C` lists the addresses of all of the
variables in the `.elf` file that's built next to the ROM.

If the ROM is slow somewhere, add an event like `2000-2090:profile` to record what the
processor does between those frames, and then list the busiest functions with
`tools/profile.sh build/t1/profile.txt`.

The times here are in frames, 60 a second. `tools/sheet.py` puts screenshots from either
program on one sheet.

You can also have the code reviewed by other language models with `tools/review.py`, which uses [llm](https://llm.datasette.io/). It puts all of the code in one question and saves each model's answer in the folder that you
give it. Without `-y`, it only tells you how long the question is:

    tools/review.py build/review
    tools/review.py -y build/review gpt-6.2-astra

> ⚠️ Each answer costs between $1 and $1.50, and the models can be wrong about what the game does. Check what they say against ScummVM's source and the game's scripts before you change anything.

## Sound

The background noises that the CD version plays at the dock, the beach, the forest, the village and the jungle are left out unless there's space for them, which is only when the music is recorded and there aren't voices for the whole game.
The sounds come from five places:

- **Most of the music** is played from notes, using samples of real instruments, the way many
  GBA games did it. The notes are the ones that the floppy version sends to a
  [Roland MT-32](https://en.wikipedia.org/wiki/Roland_MT-32), or the General MIDI ones from the Ultimate Talkie Edition's installer, and the samples come from the
  soundfont. If there are both, the floppy version's are used, except for Stan's music, which it doesn't have.
- **Recordings** are used for two short jingles that don't have notes, and for all of the music if there aren't any notes. They come from the CD's tracks, or from the special edition's copy of them.
- **Recorded effects** are in the game's files as samples already.
- **AdLib effects** are 15 sounds that the game only has instructions for. The special edition has new recordings of 13 of them. With `--scummvm`, `tools/adlib.py`
  makes ScummVM play each one and records it.
- **Voices** come from the special edition.

The GBA plays one piece of music, with up to 12 notes at a time, and up to two effects at once.
The sound is mono, at 18157 Hz in 8 bits.

All of the recordings, effects included, are compressed to 4 bits a sample (IMA ADPCM). The ones that come
from the game's files stay at their own sample rate, which is about 7 kHz for almost all of them, and the
GBA fills in the samples in between while it plays them. That makes high notes quieter, so `tools/pack.py`
makes them louder first to compensate.

To listen to one sound on the PC exactly as the GBA mixes it, use its number in the game. This
plays 90 seconds of the title music:

    make playsound
    ./build/playsound build/mi1/game.bin 110 90 | ffplay -f s8 -ar 18157 -

That's the sound for headphones. Add `speaker` after the `90` to hear the other mode.

If something is too quiet or too loud on headphones, change `LEVEL` in `tools/notes.py` for the music that's
played from notes, or `MUSIC_LEVEL` in `tools/pack.py` for the CD's. Both are average levels in
dB, so numbers closer to 0 are louder. The loudest peaks are rounded off, and you'll hear more
distortion as you raise them.

If one instrument is too loud in a tune, add its channel to `BALANCE` in `tools/notes.py`, with how many dB to change it by.
The rest of the tune gets a bit louder to make up for it.

### Voices

The recordings come from the special edition, and `tools/special.py` finds the one for each line of the original scripts by comparing their text, because that's the only thing that they have in common. A line can have several recordings: some are said by Guybrush or by a pirate,
and others have a number in them, like how many pieces of eight he has. `voiceStart()` in `src/sound.cpp` chooses between those while the game runs. The Ultimate Talkie Edition's scripts already have the number of each recording in them.

The voices are compressed with SILK, which is the half of [Opus](https://opus-codec.org/) that's made for speech. The two and a half hours of dialogue fit in about 20 MB. Finished lines are kept in `build/voice-cache`, so only the first build has to compress them. `--codec` has two other choices:

- `ulc` is a [codec by Ruben Nunez](https://github.com/Aikku93/ulc-codec) that works a bit like MP3. It's much easier for the GBA to decode, so try it if a scene is too slow, but it doesn't sound as clear and it's a bit larger.
- `adpcm` is the same compression as the sound effects', at the GBA's full 18157 Hz. It's the easiest one to decode, but it's about four times as large, so it only works with `--voices intro`.

`build.py` downloads the source of Opus or ULC to `build`. To use your own copy, set `OPUS` or `ULC` to its folder.

Before they're compressed, low notes are made quieter and consonants louder, which makes the words easier to understand on the GBA's speaker. That's `VOICE_EQ` in `tools/pack.py`.

In the speaker mode, the voices are played louder, and their loudest peaks could be more than the GBA can play. `tools/voicelimit.cpp` finds those before the voices are compressed, and turns the volume down gently around each one. If you make
the voices louder with `VOICE_SPEAKER_LEVEL`, lines with a lot of peaks will change less than the others.

With ULC, the recordings only have 13618 samples a second, so anything above 6800 Hz is missing from them. You'll still hear something up there: the GBA draws straight lines between the samples to play them at 18157 Hz, and that
leaves a mirror image of the highest notes above 6800 Hz. For an "s", which is only noise, that sounds about right. The lines also make the highest notes quieter, so `sharpen()` in `tools/pack.py` makes them louder beforehand.

Spoken lines stay on the screen for as long as the recording lasts, so "Text speed" doesn't change them. It only changes lines without a recording, and all of them if "Dialogue" is set to "Text".

You'll hear about a third of a second of silence between most lines. Part of it is a pause of 0.15 seconds, which is `PAUSE` in `tools/pack.py`, and the rest is the time that the game takes to go on to the next line. A few lines in the special edition ask for a longer pause.

In a ROM with voices, "Music" in the pause menu starts at 6 out of 10, so that you can hear what people say. It doesn't change when somebody talks. If you want more or less music, each step is 3 dB. The voices have a volume of their own.

If you load a game that was saved in the middle of a spoken line, you'll only see the rest of that line, and the voices start again with the next one.

`--voices intro` only includes the scripts that are listed in `INTRO` in `tools/pack.py`.

If you change anything about the voices, run `voicetest`. The last line should say `0 failed`:

    make voicetest
    ./build/voicetest build/mi1/game.bin

`make ulctest` builds a program that decodes a ULC file with the GBA's decoder, `src/ulc.cpp`, so that you can compare the result with the one from `ulcdecodetool`.

`make silktest` does the same for SILK. Give it a bitrate and some recordings, as raw signed 16-bit samples in mono, and it compresses them with Opus and compares what `src/silk.cpp` makes of them with Opus's own decoder.
The differences should be at least 30 dB quieter than the voice:

    ./build/silktest 16 LINE.s16 ...

SILK is made for 16000 samples a second, and the GBA's mixer plays 18157. We tell the encoder that the recordings are at 16000, and play them faster to make up for it. Every sample then goes straight to
the speaker without anything drawn in between, and you can hear frequencies up to 9000 Hz.

> ⚠️ Keep the compressed voices in Opus's own format if you change `tools/silkpack.cpp` or `src/silk.cpp`. Opus's patents are [free to use](https://opus-codec.org/license/), but only for programs that follow its standard, and a format of our
> own that's made out of its parts might not be covered.

### The Ultimate Talkie Edition's scripts

With `--scripts ultimate`, `tools/ultimate.py` applies the installer's patches to the CD version's files in memory, and the game runs those scripts instead. The background noises that they add to the town and the river are left out.

> ⚠️ Don't add any of the installer's files to the repository. Its license says that they can't be separated from the package, and that the game it makes can't be distributed.

The [test programs](#testing-it) work with these scripts too. Their boot script opens the code wheel when a game starts in room 1, so one failure in `itemtest`, the one with Herman, is expected. `exittest` should say that 96 exits are `ok`.

### The speaker and headphones modes

The GBA's speaker is tiny, and we couldn't hear anything below about 500 Hz when we [measured one](#measuring-your-gbas-speaker).
That's near the B above middle C, and most of the energy in the music is in notes lower than that. On the speaker they'd be lost, but they'd
still use up most of the range of volumes that the GBA has, and everything else would have to be quieter. The speaker also
resonates around 1000 Hz, so notes there sound a lot louder than the rest, especially when several of them play together.

The speaker mode changes four things:

- **Low notes** are taken out, which leaves room for making the rest louder.
- **Basses** play one octave higher, because you wouldn't hear them otherwise.
- **The resonance** is evened out by making everything around 1000 Hz up to 6 dB quieter.
- **The volume** of each sound has its own boost. All of the music is brought to about the same volume as heard through the speaker, and
  effects stay about as loud next to it as they are on headphones.

The headphones mode plays everything as it is. Games can't tell whether headphones are plugged in, so you have to choose
the mode yourself.

When you build the ROM, `tools/levels.cpp` plays every sound with the GBA's mixer and measures how much of it
would be heard on the speaker, and `tools/pack.py` works out the boosts from that. To make the music louder or
quieter in this mode, change `SPEAKER_LEVEL` in `tools/pack.py`. Tunes that would distort too much get a smaller boost. The filters for the low notes and
the resonance are in `fitSpeaker()` in `src/sound.cpp`.

> ⚠️ The speaker that we measured is an aftermarket one, in a single GBA. We haven't measured one of Nintendo's own. If yours
> resonates at another frequency, the filter will make the wrong notes quieter, so measure it and change the curve
> in `tools/speaker.h` and the filter in `fitSpeaker()`.

### How the notes are played

Almost all of the work is done on the PC. `tools/notes.py` changes the MT-32's instrument
numbers to General MIDI ones with ScummVM's table, and looks up each note in the soundfont to
get its sample, pitch, volume and envelope. It also decides which of the 12 voices plays each
note, and which note is cut short when there are too many. The result is a list of commands
such as "start voice 3 with this sample at this speed", and `src/sound.cpp` follows them.

`soundfont-test/render.py` makes recordings of each tune with two soundfonts, next to the CD's
version, for choosing between them.

### Measuring your GBA's speaker

If you want to know what your GBA's speaker does to the sound, there's a small ROM that plays a tone sliding from low to high,
and a script that works out how loud each frequency is from a recording of it. You need a PC or a phone with a microphone.

1. Build the ROM with `make sweep`, and copy `build/sweep.gba` to a flash cart.

2. Unplug the headphones and turn the GBA's volume up to about three quarters. Put its speaker 5 to 10 cm from the
   microphone.

3. On the PC, start a recording, which takes 70 seconds. Then press A on the GBA:

       uv run --script tools/sweep.py record build/gba.wav

4. See the result:

       uv run --script tools/sweep.py analyse build/gba.wav speaker-ir/gba.wav

You'll get a table with the volume at each frequency, for a quiet tone and for a loud one. `lost when loud`
is how many dB the loud one is missing, which happens when the speaker can't keep up. The last column is how much distortion the
speaker adds. `speaker-ir/gba.wav` is an impulse response, for hearing what other sounds would be like on that speaker.

Microphones aren't flat either, and the recording can't tell them apart from the speaker. Record with your phone at the same time, and
run the fourth step on that file as well. What's the same in both tables comes from the speaker.

## The Italian text

The game always runs the English scripts. When a phrase is about to be written on the screen, `inLanguage()` in `src/scumm.cpp` looks for its translation, by the place where the phrase is in the scripts. That's why you can change the language
at any time, and load a game that was saved in the other one.

`tools/italian.py` finds the translation of each phrase. The Italian floppy version has different scripts from the CD's, so `tools/italian_floppy.map` says which phrase of one is which phrase of the other. It only has numbers in it, and none of the game's text. What the floppy version doesn't have
comes from the special edition, whose lines have all five of its languages next to each other. `italian.py` also has a list of corrections for the floppy version's typos, and our own translations of the few lines that neither of them has. The special edition's text is used for everything if there isn't an Italian floppy version.

If you change how phrases are matched, make the map again with `tools/floppymap.py`, which needs the CD, the English floppy and the Italian floppy versions. It explains how at the top.

To add another language, like French, German or Spanish, which the special edition has too:

1. Add the language to the list at the top of `src/scumm.h`, and to `LANGUAGES` in `tools/pack.py`.
2. Make a version of `tools/italian.py` for it. Its `phrase()` gets a phrase of the game and returns the translation.
3. Translate our own menus. They're in `src/ui.cpp`, with all of the languages next to each other. Write accents with their numbers in the character set of DOS (CP850), like `\x85` for "à".
4. Draw any accents that `src/tiny.cpp` doesn't have yet. It's the font for the names of the buttons, and it only has the Italian ones.

Two of the [test programs](#testing-it) have steps with English words in them, so to try them in Italian, they need a list of what each Italian phrase is in English. `build.py` writes it next to `game.bin`, and `-l` tells them where it is:

    ./build/playthrough build/mi1/game.bin tools/playthrough.txt -q -lbuild/mi1/phrases.tsv
    ./build/itemtest build/mi1/game.bin -lbuild/mi1/phrases.tsv

You should get the same results as in English, and one more failure in `itemtest`: it looks for a page of the credits that starts with "Game Boy Advance", and in Italian it starts with "Versione". If you add `-c` to `playthrough`, it changes the language
all the time while it plays, also in the middle of a sentence. It should also get to the end of the script. It can choose other lines in conversations though, because a line that it has already said looks like a new one in the other language.

## Hints

The special edition has 242 hints, which take up 34 KB. They're read from its `Monkey1.pak`. Each hint has a room, or works in all of them, and a condition, like "he has never had the meat, and he's talked to the pirates". You get the first one in the list that fits. `tools/hints.py` copies the list,
and `src/hints.cpp` checks the conditions while the game is paused.

`tools/hints.py` also changes a few things. Two hints told you to click, so they're worded for the GBA's buttons. The hints at the end of the list, which are about Melee Island, don't show up anymore once you've sailed away.

## Pictures without the game's art

`tools/screenshots.py` makes pictures of the interface that you can share. They're drawn by the interpreter, with a room, characters, items, a font and text of our own in place of the game's, so that they don't have any of its art in them. If you change how something looks, make them again:

    make host
    tools/screenshots.py build/mi1/game.bin build/scumm-host docs/images

## What goes in the repository

The Git repository only contains our own code and notes. Everything that comes from the game stays
out of it, including the ROMs and the recordings in `soundfont-test/out`. The
exception is the photos in the README, which show the game running on a GBA.

`.gitignore` ignores every file that it doesn't list as allowed, so new kinds of files are left out
until you add them there. Before you do, check that they don't have any of the game's pictures,
sounds or dialogue in them.

## Files

| File                                                             | What's in it                                                                                               |
| ---------------------------------------------------------------- | ---------------------------------------------------------------------------------------------------------- |
| `build.py`                                                       | Finds the game's files and builds the ROM                                                                  |
| `src/scumm.cpp`                                                  | Scripts, rooms, objects and speech                                                                         |
| `src/actor.cpp`                                                  | Walking and character animation                                                                            |
| `src/gfx.cpp`                                                    | Pictures, characters and fonts                                                                             |
| `src/ui.cpp`                                                     | The controls, the inventory, the pause menu, conversations, on-screen text and the title screen's layout   |
| `src/hints.cpp`                                                  | Finds the hint for what's happening in the game                                                            |
| `src/sound.cpp`                                                  | Plays the music and mixes in the effects                                                                   |
| `src/silk.cpp`, `src/silk_arm.s`, `src/silk_tables.h`            | Decode the voices                                                                                          |
| `src/ulc.cpp`                                                    | Decodes the voices with `--codec ulc`                                                                      |
| `src/save.cpp`                                                   | Saves and loads games and settings                                                                         |
| `src/flash.cpp`, `src/flash_host.cpp`                            | The cartridge's save memory, and the PC's stand-in for it                                                  |
| `src/gba_main.cpp`, `src/host_main.cpp`                          | The GBA and PC front ends                                                                                  |
| `tools/pack.py`                                                  | Turns the game's files into `build/mi1/game.bin`, which goes into the ROM                                  |
| `tools/hints.py`                                                 | Reads the hints from the special edition                                                                   |
| `tools/ultimate.py`                                              | Reads the Ultimate Talkie Edition's installer                                                              |
| `tools/special.py`                                               | Reads the special edition's files, and finds the recording of each line                                    |
| `tools/italian.py`                                               | Finds the Italian text of each phrase, and corrects some of it                                             |
| `tools/italian_floppy.map`, `tools/floppymap.py`                 | Which phrase of the Italian floppy version is which one of the CD's, and the program that finds out        |
| `tools/screenshots.py`                                           | Makes pictures of the interface with our own art                                                           |
| `tools/finder.py`                                                | Recognizes the versions of the game                                                                        |
| `tools/translate.py`                                             | Finds the phrases in the scripts                                                                           |
| `tools/phrases.py`, `tools/phrases.h`                            | List what the Italian phrases are in English, for the test programs                                        |
| `tools/notes.py`                                                 | Prepares the notes and the instruments                                                                     |
| `tools/adpcm.c`                                                  | Compresses the recordings                                                                                  |
| `tools/exittest.cpp`                                             | Tries all of the game's exits on the PC, and selecting things by walking up to them, and lists their verbs |
| `tools/itemtest.cpp`                                             | Tries the inventory, the verbs and the pause menu on the PC                                                |
| `tools/savetest.cpp`                                             | Tries saving and loading on the PC                                                                         |
| `tools/chasetest.cpp`                                            | Follows the shopkeeper to the Sword Master's house on the PC                                               |
| `tools/playthrough.cpp`, `tools/playthrough.txt`                 | Plays the whole game on the PC, and the steps that it follows                                              |
| `tools/voicetest.cpp`, `tools/ulctest.cpp`, `tools/silktest.cpp` | Try the voices and their decoders on the PC                                                                |
| `tools/silkpack.cpp`, `tools/silk.h`                             | Compress the voices with SILK                                                                              |
| `tools/silktables.c`                                             | Prints the tables in `src/silk_tables.h`                                                                   |
| `tools/review.py`                                                | Asks other language models to review the code                                                              |
| `tools/playsound.cpp`                                            | Plays one sound on the PC                                                                                  |
| `tools/sweep.py`, `tools/sweep_rom.cpp`, `tools/sweep_data.s`    | Measure the GBA's speaker                                                                                  |
| `tools/levels.cpp`                                               | Measures how loud each sound is in both sound modes                                                        |
| `tools/voicelimit.cpp`                                           | Turns down the peaks of the voices that would be too loud for the GBA                                      |
| `tools/speaker.h`                                                | What a GBA's speaker does to the sound, for the two above                                                  |
| `tools/adlib.py`                                                 | Records the AdLib effects with ScummVM                                                                     |
