// Saved games and settings, in the cartridge's save memory.
//
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "scumm.h"

// ---- Platform side ----------------------------------------------------------
// Works like flash memory: a sector has to be erased before writing to it again, and that fills it with 0xFF.
enum { SAVE_SECTOR = 4096, SAVE_FREE = SAVE_SECTOR - 1 }; // the byte at SAVE_FREE is never used for anything
extern "C" {
int plat_saveSize(); // in bytes, 0 if there isn't any
void plat_saveRead(u32 at, void *out, int bytes);
bool plat_saveErase(u32 at); // the sector that starts there
bool plat_saveWrite(u32 at, const void *in, int bytes); // false if it doesn't read back the same
}

// ---- Saved games ------------------------------------------------------------
enum { MAX_SLOTS = 9 };
static constexpr int PICTURE_W = 60, PICTURE_H = 33, PICTURE_COLORS = 26;
struct Picture { u16 colors[PICTURE_COLORS]; u8 pixels[PICTURE_W * PICTURE_H]; }; // of the place where it was saved
void takePicture(Picture &p); // of what drawRoom() has drawn. It uses screen[] as scratch space, so that has to be drawn again
void savedPicture(int slot, Picture &p); // only if there's something in it
// A badge is a symbol, plus BADGE_COLOR for each step along the row of colours. 0 = none.
enum { BADGE_SYMBOLS = 16, BADGE_COLORS = 6, BADGE_COLOR = 16 };
// Positions in the scripts are part of a saved game, so it only works with the same scripts. The Ultimate Talkie Edition's are different.
enum SaveFit : u8 { FITS, OTHER_SCRIPTS, NEWER_FORMAT }; // whether this ROM can load it, if it isn't damaged
struct SaveInfo { u32 sequence, time; u8 room, badge; SaveFit fit; }; // sequence: higher ones are newer. time: in 60ths of a second
int saveSlots(); // how many fit in the memory, 0 if there isn't any
bool saveInfo(int slot, SaveInfo &info); // false if it's empty
// These two only work between ticks, and while soundHold() is on. If saving fails, what was in the slot is still there.
bool saveGame(int slot, const struct Picture &p); // it gets the badge of the one that was there
bool loadGame(int slot); // if it's false, nothing has changed

bool setBadge(int slot, int badge); // false if it's been changed too many times. Saving there again makes space for more

void loadSettings(); // the volumes, the sound mode and the text speed. Doesn't do anything if there aren't any
void saveSettings(); // only writes them if they've changed

// ---- What's in a saved game -------------------------------------------------
// Goes through the whole state in a fixed order, and either writes it or replaces it. That way the same code does both.
// If you add something to the state, put it behind "if (s.version >= N)" and increase SAVE_VERSION to N, so that older saves
// still work.
enum { SAVE_VERSION = 5 };
struct Sync {
	bool loading;
	int version;
	void bytes(void *p, int n);
	// For things that are mostly the same as in the game's data, which makes them a lot smaller. from has to be the same when it's loaded.
	void changes(void *p, const void *from, int n);
	template <typename... T> void values(T &...v) { (bytes(&v, sizeof v), ...); }
	// Pointers into the game's data are saved as a room or script and a position in it, so they still work if the ROM changes.
	void pointer(const u8 *&p);
	bool failed;
};
void syncScripts(Sync &s); // also loads the room
void syncActors(Sync &s);
void syncRoutes(Sync &s);
void syncPicture(Sync &s);
void syncSound(Sync &s);
void syncUi(Sync &s);
u32 placeOf(const u8 *p); // 0 for null, or NOWHERE
const u8 *atPlace(u32 place);
enum : u32 { NOWHERE = 0xFFFFFFFF };
