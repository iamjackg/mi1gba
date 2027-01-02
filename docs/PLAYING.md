# Playing it

Once you've [built the ROM](../README.md#building-the-rom), you can open it in an emulator such as [mGBA](https://mgba.io/), or copy it to a flash cart to play it on a real GBA.

| Button                 | What it does                                                                                                                                                                                                  |
| ---------------------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| D-pad                  | Walk, or move through a menu or a list                                                                                                                                                                        |
| L / R                  | Select the next thing to the left or to the right, out of everything that's close enough to see. In the inventory, R looks at an item, and L does something else with it if there's anything that makes sense |
| L + R                  | Skip a cutscene                                                                                                                                                                                               |
| A                      | Do whatever the verb bar is saying, go through the highlighted exit, or choose a verb or something to say                                                                                                     |
| B                      | Skip a line of dialogue, close the inventory or go back in a list, secondary verb, choose a verb, or cancel a sentence like "Give stairs to"                                                                  |
| Select                 | Open and close the inventory                                                                                                                                                                                  |
| Start                  | Open and close the [pause menu](#pausing-and-changing-the-settings). Pressing Select in the pause menu [gives you a hint](#getting-a-hint)                                                                    |
| A + B + Select + Start | Reset the game immediately, like in most GBA games. You'll lose anything that you haven't saved                                                                                                               |

If you forget what a button does, press Start and choose "Controls".

To leave a room, walk up to an exit. When you're close enough, you'll see an arrow pointing towards it: press A to go through it.

For everything else, walk up to it. Once you're within about one Guybrush of something, you'll see the cross from the original game on it. If there are two things next to each other, try turning Guybrush around with the D-pad: in the SCUMM Bar, you'll get the front door if he's looking left, and the pirate next to it if he's looking down. That means it's **selected**, and at the bottom of the screen, in the verb bar, you'll see what you can do with it, like "Talk to pirate". If there's an A button in front of those words, press A to do it.

You can use some things in **more than one way**. For those, you'll also see the B button in the bottom left corner of the picture:

- **If there's the name of a verb next to it**, like "Walk to", press B to do that instead.
- **If it says "More"**, press B to get a list of two or three verbs. Move through them with the D-pad, then press A to choose one, or B to close the list.

If you don't see the B button, you can't do anything else with what you've selected. 

If the **wrong thing is selected**, or you want something that's further away, press L or R. When there's something that you can select to the left or to the right, you'll see that button in the top corner on that side, with an arrow. If you keep going past the last thing, you'll start again from the other end. Your choice stays selected until you walk, at which point it will again switch to whatever is closest to Guybrush again.

You can also choose exits with L or R, and then press A to walk there from further away. For open doors, you can press B to close them.

## Using what you're carrying

Press Select to open the **inventory**, where you'll see a picture of each thing that Guybrush is carrying. Move between them with the D-pad. You'll see the name of the highlighted one under the pictures, and what the buttons do at the bottom of the screen. The game is paused while you're in there, so you can take your time.

- **To use something**, press A on it to put it in Guybrush's hand. You'll be taken back to the game, and you'll see "Put back" and the item's name in the bottom left corner of the picture. Walk up to what you want to use it on, or choose it with L or R, and press A. If you've chosen somebody who can be given things, Guybrush will give them the item instead.
- **To use two things together**, press A to choose an item in your inventory, open the inventory again, and press A on the other one.
- **To use something on its own**, like the breath mints, press A to choose it and then press A again. You can also give these items to people, but you have to choose who with L or R.
- **To put it back**, close the inventory if it's open, and press B. You'll have to do this before you can leave through an exit, because exits aren't selected when you walk up to them with something in his hand. If you select one with L or R, you'll use the item on it when you press A.
- **To close the inventory** without choosing anything, press B or Select.
- **To look at something**, press R in the inventory.
- **To open something**, or do anything to an object in the inventory, press L while highlighting it in the inventory. You'll only see the L button when there's something that you can do. If there's more than one thing, you'll get a list. Press A to choose from it, or B to go back.

When you get something new, or one of your items changes, you'll see a message in the corner with its picture and name. If you press Select while the message is there, you'll find that item already highlighted.

## Getting a hint

If you're stuck, press Start to pause the game, and then Select. You'll get a **hint** about what to do next, based on where you are and what you've done so far.

Most hints have two or three steps, and you're told a bit more with each one. At the bottom of the screen you can see which step you're on, for example "1 / 3". Press right for the next step, or left to go back. Press B to return to the pause menu, or Start to return to the game. If you ask again later and it's still the same hint, you'll be on the step where you left off.

Sometimes there isn't a hint that fits, and you'll be told so.

> You'll only get hints if you had the special edition of the game when you [built the ROM](../README.md#what-you-need), because that's where they're taken from.

## Saving and loading

Press Start to open the pause menu, and go down to "Save" or "Load". You can save at any time, even in the middle of a cutscene. The only exceptions are the title screen, and the moments when the screen is black between two scenes.

You'll see a picture of each game that you've saved, with the hours and minutes that you'd been playing for. Move between them with the D-pad and press A. If you're about to save over an old game, you'll be asked first. After saving, press A to go back to the game, or B for the pause menu.
To load a game right after turning the GBA on, press Start on the title screen.

If two of your saved games look the same, you can mark one with a **badge**, which is a small symbol, letter or number in the corner of its picture. Press R right after saving, or later, with the game highlighted on the "Save" or "Load" screen. Choose a symbol with the D-pad and a colour with L and R, then press A. To remove a badge, choose the cross at the start of the symbols. If you save over a game that has a badge, the badge is kept.

The number of games that you can save depends on your cartridge. See [Save memory](#save-memory).

> ⚠️ You can still load your saved games after building the same ROM again, but you might not be able to if you build it from different files or with different options. Changing the [language](#pausing-and-changing-the-settings) is fine. You'll still see the pictures of your old games, and if you try to load one, you'll be told that it's from a different version. That's because what's saved is your position in the game's scripts, and the scripts can be laid out differently in another ROM.

## Pausing and changing the settings

Press Start to pause the game and open a menu with the settings. You can do this at any time, even during cutscenes. Choose a setting with up and down, and change it with left and right. Press Start or B to close the menu. You won't hear the game's own music and sounds while it's open, and they go on from the same place when you close it.

- **Text speed** is how quickly spoken lines are cleared from the screen. Turn it down if you can't finish reading them. You'll see the difference from the next line on. If the voices are active, the text is always shown for the duration of the audio file.
- **Music** is the volume of the music.
- **SFX** is the volume of the sound effects.
- **Voices** is how loud people talk, and you'll only see it if you built the ROM with voices.
- **Dialogue** is for turning off the voices or the text, and you'll only see it in a ROM with voices. You start with "Both". Choose "Voices" to hide the text, or "Text" to read without hearing anybody talk. With "Voices", you'll still see the text of lines that don't have a recording, or of all the lines if the voice volume is at zero. With "Text", you'll still hear the sound effects.
- **Sound mode** starts out as "Speaker", which is made to sound better on a GBA speaker. If you're using headphones, change it to "Headphones" to get the low end back.
- **Language** is for switching all of the text between English and Italian, and you'll only see it if you built the ROM with the Italian text. If somebody is talking when you change it, you'll see the new language from the next line on. The voices are always in English.

On the last line of the menu you'll find **Save**, **Load**, and two more:

- **Controls**, to see what each button does.
- **Restart**, to start again from the title screen.

Your settings are saved in the cartridge when you close the menu, and you'll get them back the next time you turn the GBA on. You can find the cartridges that this works with under [Save memory](#save-memory).

## Save memory

How many games you can save depends on the memory that your cartridge has for saving. There are several kinds of it, and the type should be autodetected when the game starts.

| Memory                                                                                                                                       | Saved games |
| -------------------------------------------------------------------------------------------------------------------------------------------- | ----------- |
| 128 KB of [flash](https://en.wikipedia.org/wiki/Flash_memory), like in cartridges that are made for Pokémon                                  | 9           |
| 64 KB of flash, [SRAM](https://en.wikipedia.org/wiki/Static_random-access_memory) or [FRAM](https://en.wikipedia.org/wiki/Ferroelectric_RAM) | 4           |
| 32 KB of SRAM or FRAM                                                                                                                        | 1           |

Cartridges with [EEPROM](https://en.wikipedia.org/wiki/EEPROM) aren't supported. You can still play on those, but you won't be able to save your games or your settings.

If "Save" and "Load" are both grey while you're playing, it means that no usable save memory was found.

If you're asked which type of save to use by your emulator or flash cart, choose "Flash 128K" or "Flash 1M" if you see either one.

> ⚠️ We've only tried saving in mGBA, with 128 KB of flash and with 32 KB of SRAM, and on one real GBA with an insideGadgets cartridge with 1MiB of Flash. Things might be different on other cartridges, so save a game and load it again before you rely on it.
