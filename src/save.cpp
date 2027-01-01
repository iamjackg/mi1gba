// Saved games and settings.
//
// The first sector of the save memory has the settings, and the rest is divided into blocks with a saved game in each. There's
// one block more than there are slots. A game is always written to a block that isn't in use, and its header goes last, so if the power
// goes out halfway, the slot still has what it had before.
//
// SPDX-License-Identifier: GPL-3.0-or-later
#include "save.h"

enum { BLOCK = 3 * SAVE_SECTOR, MAX_BLOCKS = 10 };
static_assert(MAX_BLOCKS == (int)MAX_SLOTS + 1);
// A block has a header, the badges, the picture and the state. The badge can change without erasing the block, because each new one
// is written after the last one.
static constexpr int BADGES = 96;
struct Header {
	u32 magic, sequence, game, length, check, time;
	u8 version, slot, room, unused;
	u32 own; // checksum of everything above
};
enum : u32 { MAGIC = 0x31474753 }; // "SGG1"

static u32 crc(u32 c, const void *data, int n) {
	static const u32 table[16] = {
		0x00000000, 0x1DB71064, 0x3B6E20C8, 0x26D930AC, 0x76DC4190, 0x6B6B51F4, 0x4DB26158, 0x5005713C,
		0xEDB88320, 0xF00F9344, 0xD6D6A3E8, 0xCB61B38C, 0x9B64C2B0, 0x86D3D2D4, 0xA00AE278, 0xBDBDF21C };
	for (const u8 *p = (const u8 *)data; n--; p++) {
		c ^= *p;
		c = c >> 4 ^ table[c & 15];
		c = c >> 4 ^ table[c & 15];
	}
	return c;
}
// Tells different versions of the game apart. It stays the same if the ROM is built again, even if the data moves.
static u32 gameId() {
	static u32 id;
	if (id) return id;
	id = 1;
	for (int i = 0; i < pack.numRooms; i++) if (pack.rooms[i]) id = crc(id + i, pack.base + pack.rooms[i], 8);
	for (int i = 0; i < pack.numScripts; i++) if (pack.scripts[i]) id = crc(id + i, pack.base + pack.scripts[i], 8);
	return id;
}

// ---- Reading and writing ----------------------------------------------------
// Most of the state is zeros, so those are stored as a zero and how many there are.
static struct {
	u32 at, end, check;
	int zeros; // still to write, or left from the last ones that were read
	u8 buffer[64];
	int used, size; // of the buffer
	bool failed;
} io;
static void flush() {
	if (io.at + io.used > io.end) io.failed = true;
	if (!io.failed && io.used) {
		io.check = crc(io.check, io.buffer, io.used);
		if (!plat_saveWrite(io.at, io.buffer, io.used)) io.failed = true;
		io.at += io.used;
	}
	io.used = 0;
}
static void put(u8 b) {
	io.buffer[io.used++] = b;
	if (io.used == sizeof io.buffer) flush();
}
static void putZeros() {
	if (!io.zeros) return;
	put(0);
	put(io.zeros);
	io.zeros = 0;
}
static u8 get() {
	if (io.used == io.size) {
		io.size = io.end - io.at < sizeof io.buffer ? io.end - io.at : sizeof io.buffer;
		if (!io.size) plat_fatal("saved game is too short", io.at, 0);
		plat_saveRead(io.at, io.buffer, io.size);
		io.at += io.size;
		io.used = 0;
	}
	return io.buffer[io.used++];
}
void Sync::bytes(void *data, int n) {
	for (u8 *p = (u8 *)data; n--; p++) {
		if (loading) {
			if (io.zeros) { io.zeros--; *p = 0; continue; }
			*p = get();
			if (!*p) io.zeros = get() - 1;
		} else if (*p) { putZeros(); put(*p); }
		else if (++io.zeros == 255) putZeros();
	}
}
void Sync::changes(void *data, const void *from, int n) {
	u8 *p = (u8 *)data;
	for (int i = 0; i < n; i++) {
		u8 c = p[i] ^ ((const u8 *)from)[i];
		bytes(&c, 1);
		if (loading) p[i] = c ^ ((const u8 *)from)[i];
	}
}
void Sync::pointer(const u8 *&p) {
	u32 place = loading ? 0 : placeOf(p);
	if (place == NOWHERE) failed = true;
	values(place);
	if (loading) p = atPlace(place);
}
static bool sync(bool loading, int version) {
	Sync s = { loading, version, false };
	syncScripts(s);
	syncRoutes(s);
	syncActors(s);
	syncPicture(s);
	syncSound(s);
	syncUi(s);
	return !s.failed;
}

// ---- Slots ------------------------------------------------------------------
static int numBlocks() {
	int n = (plat_saveSize() - SAVE_SECTOR) / BLOCK;
	return n < 2 ? 0 : n > MAX_BLOCKS ? (int)MAX_BLOCKS : n;
}
static constexpr u32 PICTURE_AT = sizeof(Header) + BADGES, STATE_AT = PICTURE_AT + sizeof(Picture);
static u32 blockStart(int block) { return SAVE_SECTOR + block * BLOCK; }
static bool readHeader(int block, Header &h) {
	plat_saveRead(blockStart(block), &h, sizeof h);
	return h.magic == MAGIC && h.own == crc(0, &h, sizeof h - 4) && h.length <= BLOCK - STATE_AT && h.slot < MAX_SLOTS;
}
// The block with the newest game of this slot, or -1.
static int findSlot(int slot, Header &found) {
	Header h;
	int best = -1;
	for (int i = 0; i < numBlocks(); i++)
		if (readHeader(i, h) && h.slot == slot && (best < 0 || h.sequence > found.sequence)) { best = i; found = h; }
	return best;
}
// Returns how many have been written, and the last one.
static int findBadge(int block, u8 &badge) {
	u8 all[BADGES];
	int used = 0;
	badge = 0;
	plat_saveRead(blockStart(block) + sizeof(Header), all, sizeof all);
	for (int i = 0; i < BADGES; i++) {
		if (all[i] == 0xFF) continue;
		used = i + 1;
		if (all[i] < BADGE_COLORS * BADGE_COLOR) badge = all[i]; // or it lost power while writing it
	}
	return used;
}
static SaveFit fitOf(const Header &h) { return h.game != gameId() ? OTHER_SCRIPTS : h.version > SAVE_VERSION ? NEWER_FORMAT : FITS; }
int saveSlots() { return numBlocks() ? numBlocks() - 1 : 0; }
bool saveInfo(int slot, SaveInfo &info) {
	Header h;
	u8 badge;
	int block = findSlot(slot, h);
	if (block < 0) return false;
	findBadge(block, badge);
	info = { h.sequence, h.time, h.room, badge, fitOf(h) };
	return true;
}
bool setBadge(int slot, int badge) {
	Header h;
	u8 now, next = badge;
	int block = findSlot(slot, h);
	if (block < 0) return false;
	int used = findBadge(block, now);
	return now == next || (used < BADGES && plat_saveWrite(blockStart(block) + sizeof h + used, &next, 1));
}
void savedPicture(int slot, Picture &p) {
	Header h;
	int block = findSlot(slot, h);
	if (block >= 0) plat_saveRead(blockStart(block) + PICTURE_AT, &p, sizeof p);
}
bool saveGame(int slot, const Picture &p) {
	if (slot < 0 || slot >= saveSlots()) return false;
	Header h;
	bool inUse[MAX_BLOCKS] = {};
	u8 badge = 0;
	for (int i = 0; i < saveSlots(); i++) {
		int b = findSlot(i, h);
		if (b < 0) continue;
		inUse[b] = true;
		if (i == slot) findBadge(b, badge);
	}
	// The one that was written the longest time ago, so that they all wear out at the same speed.
	int block = -1;
	u32 oldest = 0, newest = 0;
	for (int i = 0; i < numBlocks(); i++) {
		u32 sequence = readHeader(i, h) ? h.sequence : 0;
		if (sequence > newest) newest = sequence;
		if (!inUse[i] && (block < 0 || sequence < oldest)) { block = i; oldest = sequence; }
	}
	if (block < 0) return false;
	u32 start = blockStart(block);
	for (int i = 0; i < BLOCK; i += SAVE_SECTOR) if (!plat_saveErase(start + i)) return false;
	io = {};
	if (badge && !plat_saveWrite(start + sizeof h, &badge, 1)) return false;
	if (!plat_saveWrite(start + PICTURE_AT, &p, sizeof p)) return false;
	io.at = start + STATE_AT;
	io.end = start + BLOCK;
	bool ok = sync(false, SAVE_VERSION);
	putZeros();
	flush();
	if (!ok || io.failed) return false;
	h = { MAGIC, newest + 1, gameId(), io.at - start - STATE_AT, io.check, playTime, SAVE_VERSION, (u8)slot, (u8)room.num, 0, 0 };
	h.own = crc(0, &h, sizeof h - 4);
	return plat_saveWrite(start, &h, sizeof h);
}
bool loadGame(int slot) {
	Header h;
	int block = findSlot(slot, h);
	if (block < 0 || fitOf(h) != FITS) return false;
	u32 start = blockStart(block) + STATE_AT, check = 0;
	for (u32 i = 0; i < h.length; i += sizeof io.buffer) {
		int n = h.length - i < sizeof io.buffer ? h.length - i : sizeof io.buffer;
		plat_saveRead(start + i, io.buffer, n);
		check = crc(check, io.buffer, n);
	}
	if (check != h.check) return false;
	io = {};
	io.at = start;
	io.end = start + h.length;
	int speed = vars[V_CHARINC]; // that's a setting
	sync(true, h.version);
	vars[V_CHARINC] = speed;
	playTime = h.time;
	return true;
}

// ---- Settings ---------------------------------------------------------------
// Each time that they change, they're written after the last ones. The sector is only erased once it's full.
struct Settings { u8 mark, textDelay, music, effects, speaker, voices, dialogue, check; }; // voices is one more than their volume, because it used to be 0. So did dialogue, and that's BOTH. Its higher half is the language
enum { MARK = 0x5B, OLD_MARK = 0x5A, MAX_SETTINGS = SAVE_SECTOR / sizeof(Settings) - 1 }; // one less because of SAVE_FREE
static u8 sum(const Settings &s) { return crc(0, &s, sizeof s - 1); }
// Returns how many places have been used.
static int findSettings(Settings &last, bool &found) {
	Settings s;
	int used = 0;
	found = false;
	for (int i = 0; i < MAX_SETTINGS; i++) {
		plat_saveRead(i * sizeof s, &s, sizeof s);
		bool empty = true;
		for (u32 j = 0; j < sizeof s; j++) if (((u8 *)&s)[j] != 0xFF) empty = false;
		if (empty) continue;
		used = i + 1;
		if ((s.mark == MARK || s.mark == OLD_MARK) && s.check == sum(s)) { last = s; found = true; }
	}
	return used;
}
void loadSettings() {
	Settings s;
	bool found;
	if (!saveSlots()) return;
	findSettings(s, found);
	if (!found || s.textDelay > 9 || s.music > MAX_VOLUME || s.effects > MAX_VOLUME) return;
	vars[V_CHARINC] = s.textDelay;
	if (s.mark == MARK) soundSetVolume(MUSIC, s.music); // the old ones are from when the loudest was the usual volume
	soundSetVolume(EFFECTS_VOLUME, s.effects);
	soundSetVolume(VOICES_VOLUME, s.voices && s.voices <= MAX_VOLUME + 1 ? s.voices - 1 : s.effects);
	soundSetSpeaker(s.speaker);
	dialogue = (s.dialogue & 15) < DIALOGUES ? s.dialogue & 15 : (int)BOTH;
	language = hasLanguage(s.dialogue >> 4) ? s.dialogue >> 4 : (int)ENGLISH;
}
void saveSettings() {
	if (!saveSlots()) return;
	Settings now = { MARK, (u8)vars[V_CHARINC], (u8)soundVolume(MUSIC), (u8)soundVolume(EFFECTS_VOLUME), soundOnSpeaker(), (u8)(soundVolume(VOICES_VOLUME) + 1), (u8)(dialogue | language << 4), 0 }, last;
	now.check = sum(now);
	bool found;
	int used = findSettings(last, found);
	if (found && !memcmp(&now, &last, sizeof now)) return;
	if (used == MAX_SETTINGS) { plat_saveErase(0); used = 0; }
	plat_saveWrite(used * sizeof now, &now, sizeof now);
}
