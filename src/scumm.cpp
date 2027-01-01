// Scripts, variables, objects, verbs and rooms.
//
// SPDX-License-Identifier: GPL-3.0-or-later
#include "save.h"

Pack pack;
BIG s32 vars[NUM_VARS];
BIG static u8 bits[NUM_BITS / 8];
BIG static u8 stateOwner[1024]; // state in the high nibble, owner in the low one
static u8 carried[128]; // a bit for each object that the player has ever had
BIG static u32 classes[1024];
BIG Verb verbs[NUM_VERBS];
BIG Room room;
BIG Speech speech;
BIG Sign signs[MAX_SIGNS];
int numSigns;
RoomChange roomChange;
bool shaking, restartWanted;
static u8 wipeOut, wipeIn; // for the next time that the room changes
int camX, camFrom, cursorState, userPut;
u32 playTime;
int camDest, camFollow;
static bool camMovingToActor;

enum { ROOM_OWNER = 15, MAX_INV = 80, NUM_SLOTS = 40, NUM_LOCALS = 25, NUM_STRINGS = 64 };

// changed: its owner, name or class was set since the last call to changedItem. icon and name are what it had then.
struct InvItem { u16 obj; u8 icon; bool changed; const u8 *code; u32 name; };
BIG static InvItem inventory[MAX_INV];
struct NameOverride { u16 obj; const u8 *name; };
BIG static NameOverride names[32];
static int nextName;

// Strings stay in ROM until a script changes one of their characters.
BIG static const u8 *strings[NUM_STRINGS];
enum { STR_BUFS = 14, STR_LEN = 160 };
BIG static u8 strBuf[STR_BUFS][STR_LEN];
BIG static u8 strBufOwner[STR_BUFS]; // string number, 0 = free

enum Where : u8 { W_GLOBAL, W_LOCAL, W_ROOM, W_INVENTORY };
struct Slot {
	bool alive, resistant, recursive, ran;
	Where where;
	u8 freeze, overrides;
	u16 number, gen;
	s32 delay;
	const u8 *pc;
	s32 local[NUM_LOCALS];
};
BIG static Slot slots[NUM_SLOTS];
static int cur = -1; // slot being run
static bool yielded;
static u8 op;
static int resultVar;
static int nesting;

struct Cutscene { const u8 *ptr; s32 data; s8 slot; u16 gen; }; // gen: the slot's, to tell if another script has it now
static Cutscene cut[6];
static int cutDepth, cutStarting = -1;

struct Sentence { u8 verb, freeze; u16 a, b; };
static Sentence sentences[6];
static int numSentences;

static const u8 *localScripts[256];
// Numbers from 128 up are places that share another room's data: the forest is
// one room under many numbers.
static u8 roomAlias[128];
static int realRoom(int num) { return num & 0x80 ? roomAlias[num & 0x7F] : num; }
static const u8 *roomData(int num) {
	int real = realRoom(num);
	if (!real || real >= pack.numRooms || !pack.rooms[real]) plat_fatal("missing room", num, real);
	return pack.base + pack.rooms[real];
}
static bool egoPositioned;
static TextStyle styles[4], styleDefault[4];
static int printActor;
BIG static u8 speechRaw[512];
static const u8 *speechPos;
static int talkDelay, haveMsg;
static bool talkAnims, keepText;
static const u8 *speechFrom; // its text in the pack, or null. Its recordings are found by where it is
static int speechPart, speechNumber = -1;
static u32 speechVoice; // the number of its voice in the Ultimate Talkie Edition, or 0

static u32 seed = 0x2545F491;
int randomNr(int max) {
	seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5;
	return (seed >> 8) % (max + 1);
}

const u8 *findBlock(const u8 *parent, u32 tag, int nth) {
	if (!parent) return 0;
	const u8 *end = parent + be32(parent + 4);
	for (const u8 *p = parent + 8; p + 8 <= end;) {
		u32 size = be32(p + 4);
		if (be32(p) == tag && nth-- == 0) return p;
		if (size < 8) break;
		p += size;
	}
	return 0;
}

// ---- Variables --------------------------------------------------------------
bool getBit(int n) { return n >= 0 && n < NUM_BITS && bits[n >> 3] >> (n & 7) & 1; }
void setBit(int n, bool v) {
	if (n < 0 || n >= NUM_BITS) return;
	if (v) bits[n >> 3] |= 1 << (n & 7); else bits[n >> 3] &= ~(1 << (n & 7));
}

static inline int fetch8() { return *slots[cur].pc++; }
static inline int fetch16() { int v = rds16(slots[cur].pc); slots[cur].pc += 2; return v; }

static s32 readVar(int v);
static int indexed(int v) {
	if (v & 0x2000) {
		int a = fetch16() & 0xFFFF;
		v += a & 0x2000 ? readVar(a & ~0x2000) : a & 0xFFF;
		v &= ~0x2000;
	}
	return v;
}
static s32 readVar(int v) {
	v = indexed(v & 0xFFFF);
	if (v & 0x8000) return getBit(v & 0x7FFF);
	if (v & 0x4000) { v &= 0xFFF; return v < NUM_LOCALS ? slots[cur].local[v] : 0; }
	return v < NUM_VARS ? vars[v] : 0;
}
static void writeVar(int v, s32 value) {
	if (v & 0x8000) setBit(v & 0x7FFF, value);
	else if (v & 0x4000) { v &= 0xFFF; if (v < NUM_LOCALS) slots[cur].local[v] = value; }
	else if (v < NUM_VARS) vars[v] = value;
}
static void getResult() { resultVar = indexed(fetch16() & 0xFFFF); }
static void result(s32 v) { writeVar(resultVar, v); }

// Parameters: the opcode has a bit per parameter saying it's a variable.
enum { P1 = 0x80, P2 = 0x40, P3 = 0x20 };
static int argB(int bit) { return op & bit ? readVar(fetch16()) : fetch8(); }
static int argW(int bit) { return op & bit ? readVar(fetch16()) : fetch16(); }
static int argList(s32 *out) {
	int n = 0;
	memset(out, 0, NUM_LOCALS * sizeof(s32));
	while ((op = fetch8()) != 0xFF) {
		int v = argW(P1);
		if (n < NUM_LOCALS) out[n++] = v;
	}
	return n;
}
static void jumpUnless(bool cond) {
	int off = fetch16();
	if (!cond) slots[cur].pc += off;
}

// ---- Languages --------------------------------------------------------------
int language;
bool hasLanguage(int which) { return which == ENGLISH || (which > ENGLISH && which < LANGUAGES && pack.translations[which]); }
const u8 *inLanguage(const u8 *text) {
	const Translation *t = pack.translations[language];
	uintptr_t at = (uintptr_t)text - (uintptr_t)pack.base; // something that isn't in the pack doesn't match any of them
	if (!t) return text;
	int low = 0, high = t->numPhrases;
	while (low < high) {
		int middle = (low + high) / 2;
		if (t->phrases[middle].from < at) low = middle + 1; else high = middle;
	}
	return low < (int)t->numPhrases && t->phrases[low].from == at ? pack.base + t->phrases[low].to : text;
}

// ---- Strings ----------------------------------------------------------------
static int msgLength(const u8 *s) {
	const u8 *p = s;
	while (*p) {
		if (*p++ == 0xFF) {
			int c = *p++;
			if (c != 1 && c != 2 && c != 3 && c != 8) p += 2;
		}
	}
	return p - s;
}
static const u8 *inlineString() {
	const u8 *s = slots[cur].pc;
	slots[cur].pc += msgLength(s) + 1;
	return s;
}
static void setString(int n, const u8 *s) {
	if (n >= NUM_STRINGS) return;
	for (int i = 0; i < STR_BUFS; i++) if (strBufOwner[i] == n) strBufOwner[i] = 0;
	strings[n] = s;
}
static bool isBuffer(const u8 *s) { return s >= strBuf[0] && s < strBuf[STR_BUFS]; }
static u8 *writableString(int n, int minLen) {
	if (n <= 0 || n >= NUM_STRINGS) return 0;
	for (int i = 0; i < STR_BUFS; i++) if (strBufOwner[i] == n) return strBuf[i];
	for (int i = 0; i < STR_BUFS; i++) {
		if (strBufOwner[i]) continue;
		strBufOwner[i] = n;
		memset(strBuf[i], 0, STR_LEN);
		int len = !strings[n] ? minLen : isBuffer(strings[n]) ? (int)STR_LEN : msgLength(strings[n]); // those can have zeros in the middle
		if (strings[n]) memcpy(strBuf[i], strings[n], len < STR_LEN ? len : STR_LEN - 1);
		strings[n] = strBuf[i];
		return strBuf[i];
	}
	plat_fatal("out of string buffers", n, 0);
	return 0;
}
static void copyString(int to, int from) {
	const u8 *s = from > 0 && from < NUM_STRINGS ? strings[from] : 0;
	setString(to, s);
	if (s && isBuffer(s)) writableString(to, 0); // or it would change together with the other one
}

static const RoomObj *roomObj(int obj) {
	for (int i = 1; i <= room.numObjs; i++) if (room.objs[i].id == obj) return &room.objs[i];
	return 0;
}
int getOwner(int obj) { return stateOwner[obj & 1023] & 15; }
bool everHad(int obj) { return carried[(obj & 1023) >> 3] >> (obj & 7) & 1; }
static void noteOwner(int obj) { if (getOwner(obj) == vars[V_EGO]) carried[(obj & 1023) >> 3] |= 1 << (obj & 7); }
int getState(int obj) { return stateOwner[obj & 1023] >> 4; }
static void putState(int obj, int s) { stateOwner[obj & 1023] = (stateOwner[obj & 1023] & 15) | (s & 15) << 4; }
static const u8 *objCode(int obj) {
	if (getOwner(obj) != ROOM_OWNER) {
		for (int i = 0; i < MAX_INV; i++) if (inventory[i].obj == obj) return inventory[i].code;
		return 0;
	}
	const RoomObj *o = roomObj(obj);
	return o ? o->code : 0;
}
const u8 *objName(int obj) {
	if (obj < NUM_ACTORS) return obj > 0 ? actors[obj].name : 0;
	for (auto &n : names) if (n.obj == obj) return n.name;
	const u8 *b = findBlock(objCode(obj), TAG('O', 'B', 'N', 'A'));
	return b ? b + 8 : 0;
}
static void itemChanged(int obj) { for (auto &it : inventory) if (it.obj == obj) it.changed = true; }
bool hasClass(int obj, int cls) { cls &= 0x7F; return cls >= 1 && cls <= 32 && classes[obj & 1023] >> (cls - 1) & 1; }
static void putClass(int obj, int cls, bool on) {
	cls &= 0x7F;
	if (cls < 1 || cls > 32) return;
	itemChanged(obj);
	if (on) classes[obj & 1023] |= 1u << (cls - 1); else classes[obj & 1023] &= ~(1u << (cls - 1));
}

static const u8 *verbText(int id) {
	for (auto &vb : verbs) if (id && vb.id == id && !vb.saved && !vb.isImage) return vb.text;
	return 0;
}
// Some messages are only a code for text that another command wrote, like what the player has chosen to say. This finds that text.
static const u8 *wholeText(const u8 *s) {
	enum { VERB = 5, STRING = 7, DEPTH = 4 };
	for (int i = 0; s && i < DEPTH && s[0] == 0xFF && (s[1] == VERB || s[1] == STRING) && !s[4]; i++) {
		int n = rd16(s + 2);
		s = s[1] == VERB ? verbText(readVar(n)) : n > 0 && n < NUM_STRINGS ? strings[n] : 0;
	}
	return s && placeOf(s) != NOWHERE ? s : 0; // our own text isn't in the game's data
}
static u32 voiceNumber; // of the last message that had one
// Replaces variables and names in a message. Keeps the codes that matter while
// it's being spoken.
static char *expandInto(const u8 *s, char *out, char *end, int depth) {
	if (!s || depth > 4) return out;
	s = inLanguage(s);
	bool spaced = false;
	while (*s && out < end - 4) {
		u8 c = *s++;
		if (c == '@') continue;
		if (c == 0xFE && (*s == 1 || *s == 8)) {
			// Long choices are divided by hand for a 320-pixel screen, with 0xFE instead of 0xFF. The second half of a sentence
			// always comes after code 8 or at least 5 spaces, and is joined to the first one, because our screen is narrower.
			enum { INDENT = 5 };
			int spaces = 0;
			while (s[1 + spaces] == ' ') spaces++;
			bool joined = *s == 8 || spaces >= INDENT;
			if (!joined) *out++ = '\n';
			else if (!spaced) *out++ = ' ';
			s += joined ? 1 + spaces : 1;
			continue;
		}
		spaced = c == ' ';
		if (c != 0xFF) { *out++ = c; continue; }
		u8 code = *s++;
		if (code == 1 || code == 2 || code == 3 || code == 8) { *out++ = (char)0xFF; *out++ = code; continue; }
		int v = rd16(s);
		s += 2;
		if (code == 10) { // the Ultimate Talkie Edition's number for a voice, in two halves with this code, and two more that we don't need
			voiceNumber = v | rd16(s + 2) << 16;
			s += 12;
			continue;
		}
		if (code == 4) {
			int n = readVar(v);
			char tmp[12];
			int len = 0;
			unsigned u = n < 0 ? -n : n;
			do tmp[len++] = '0' + u % 10; while ((u /= 10));
			if (n < 0) tmp[len++] = '-';
			while (len && out < end) *out++ = tmp[--len];
		} else if (code == 5) {
			out = expandInto(verbText(readVar(v)), out, end, depth + 1);
		} else if (code == 6) {
			out = expandInto(objName(readVar(v)), out, end, depth + 1);
		} else if (code == 7) {
			if (v > 0 && v < NUM_STRINGS) out = expandInto(strings[v], out, end, depth + 1);
		}
	}
	return out;
}
const char *expand(const u8 *msg, char *out, int size) {
	*expandInto(msg, out, out + size - 1, 0) = 0;
	return out;
}

// ---- Script slots -----------------------------------------------------------
bool isRunning(int script) {
	for (auto &s : slots) if (s.alive && s.number == script && (s.where == W_GLOBAL || s.where == W_LOCAL)) return true;
	return false;
}
static void killSlot(Slot &s) {
	if (s.alive && s.overrides) s.overrides = 0;
	s.alive = false;
	s.gen++;
}
static void stopScript(int script) {
	if (!script) return;
	for (auto &s : slots) if (s.alive && s.number == script && (s.where == W_GLOBAL || s.where == W_LOCAL)) killSlot(s);
}
static void stopObjScript(int obj) {
	for (auto &s : slots) if (s.alive && s.number == obj && (s.where == W_ROOM || s.where == W_INVENTORY)) killSlot(s);
}

static void step();
static void runSlot(int n) {
	int saved = cur;
	u8 savedOp = op;
	int savedResult = resultVar;
	u16 gen = slots[n].gen;
	if (++nesting > 15) plat_fatal("scripts nested too deep", slots[n].number, 0);
	cur = n;
	yielded = false;
	int budget = 200000;
	while (slots[n].alive && slots[n].gen == gen && !slots[n].freeze && !yielded) {
		step();
		if (!--budget) plat_fatal("script never yields", slots[n].number, 0);
	}
	yielded = false;
	nesting--;
	cur = saved;
	op = savedOp;
	resultVar = savedResult;
}
static int newSlot(int number, Where where, const u8 *pc, bool resistant, bool recursive, const s32 *args) {
	for (int i = 1; i < NUM_SLOTS; i++) {
		Slot &s = slots[i];
		if (s.alive) continue;
		u16 gen = s.gen + 1;
		memset(&s, 0, sizeof s);
		s.gen = gen;
		s.alive = true; s.number = number; s.where = where; s.pc = pc;
		s.resistant = resistant; s.recursive = recursive; s.ran = true;
		if (args) memcpy(s.local, args, sizeof s.local);
		return i;
	}
	plat_fatal("out of script slots", number, 0);
	return 0;
}
static void runScript(int script, bool resistant, bool recursive, const s32 *args) {
	if (!script) return;
	if (!recursive) stopScript(script);
	const u8 *pc;
	Where w = W_GLOBAL;
	if (script < 200) {
		if (script >= pack.numScripts || !pack.scripts[script]) plat_fatal("missing script", script, 0);
		pc = pack.base + pack.scripts[script] + 8;
	} else {
		pc = script < 256 ? localScripts[script] : 0;
		if (!pc) plat_fatal("missing local script", script, room.num);
		w = W_LOCAL;
	}
	runSlot(newSlot(script, w, pc, resistant, recursive, args));
}

static const u8 *verbEntry(int obj, int verb) {
	const u8 *v = findBlock(objCode(obj), TAG('V', 'E', 'R', 'B'));
	if (!v) return 0;
	for (const u8 *p = v + 8; *p; p += 3)
		if (*p == verb || *p == 0xFF) return v + rd16(p + 1);
	return 0;
}
static bool codeHasVerb(const u8 *code, int verb) {
	const u8 *v = findBlock(code, TAG('V', 'E', 'R', 'B'));
	if (v) for (const u8 *p = v + 8; *p && *p != 0xFF; p += 3) if (*p == verb) return true;
	return false;
}
bool objHasVerb(const RoomObj &o, int verb) { return codeHasVerb(o.code, verb); }
static const u8 *codeAnswer(const u8 *code, int verb) {
	enum { SET_BIT = 0x1A, START_SCRIPT = 0x0A, START_OBJECT = 0x37, IF_EQUAL = 0x48, IF_TRUE = 0xA8, ITEM = 0x4000, VERB_USE = 7 };
	enum { SENTENCE_WITH_ITEM = 0x79, SENTENCE_WITH_ME = 0x59, GENERIC_LINE = 3, OPEN_OR_CLOSE = 31 };
	const u8 *v = findBlock(code, TAG('V', 'E', 'R', 'B')), *p = v ? v + 8 : 0;
	while (p && *p && *p != verb) p += 3;
	if (!p || !*p) return 0;
	const u8 *start = v + rd16(p + 1), *s = start;
	if (*s == SET_BIT) s += 5; // some do that before anything else
	// A lot of them check which item is being used. There isn't one here, so go to where the script would without it.
	while (true) {
		if (*s == IF_EQUAL && rd16(s + 1) == ITEM) s += 7 + (rd16(s + 3) ? (s16)rd16(s + 5) : 0);
		else if (*s == IF_TRUE && rd16(s + 1) == ITEM) s += 5 + (s16)rd16(s + 3);
		else break;
	}
	if (!*s || (*s == START_SCRIPT && (s[1] == GENERIC_LINE || s[1] == OPEN_OR_CLOSE))) return 0;
	// These do another verb instead, or wait for an item.
	if (verb == VERB_USE && (*s == SENTENCE_WITH_ITEM || *s == SENTENCE_WITH_ME)) return 0;
	if (*s == START_OBJECT && !codeAnswer(objCode(rd16(s + 1)), s[3])) return 0;
	return start;
}
const u8 *objAnswer(const RoomObj &o, int verb) { return codeAnswer(o.code, verb); }
const u8 *itemAnswer(int obj, int verb) { return codeAnswer(objCode(obj), verb); }
bool itemHasVerb(int obj, int verb) { return codeHasVerb(objCode(obj), verb); }
bool objLeadsOut(const RoomObj &o) {
	enum { VERB_WALK = 11 };
	// These do it through another script or object, or lead to another part of the same room: the archways in
	// the town (435 and 436) and the poles at the ends of the cable (600 and 601).
	static const u16 others[] = { 24, 25, 31, 66, 170, 232, 263, 274, 316, 387, 435, 436, 480, 495, 496, 497, 498, 521, 577, 600, 601,
		618, 619, 620, 621, 632, 637, 686, 754, 770, 771 };
	for (int id : others) if (o.id == id) return true;
	const u8 *v = findBlock(o.code, TAG('V', 'E', 'R', 'B'));
	if (!v) return false;
	int from = 0, to = be32(v + 4);
	for (const u8 *p = v + 8; *p && !from; p += 3) if (*p == VERB_WALK || *p == 0xFF) from = rd16(p + 1);
	if (!from) return false;
	for (const u8 *p = v + 8; *p; p += 3) { int start = rd16(p + 1); if (start > from && start < to) to = start; }
	// Looks for loadRoomWithEgo(object, room, x, y) and putActorInRoom(VAR_EGO, room).
	// The numbers of the voices can look like them, and so can the length of a jump, but then the object doesn't exist.
	for (const u8 *p = v + from; p + 8 <= v + to; p++) {
		if (p[0] == 0xFF && p[1] == 10) { p += 3; continue; }
		if (!(p[0] == 0x24 && rd16(p + 1) < pack.numObjects) && !(p[0] == 0xAD && p[1] == V_EGO && !p[2])) continue;
		int r = realRoom(p[3]);
		if (r && r < pack.numRooms && pack.rooms[r] && p[3] != room.num) return true;
	}
	return false;
}
static void runObjScript(int obj, int verb, bool resistant, bool recursive, const s32 *args) {
	if (!obj) return;
	if (!recursive) stopObjScript(obj);
	const u8 *pc = verbEntry(obj, verb);
	if (!pc) return;
	runSlot(newSlot(obj, getOwner(obj) != ROOM_OWNER ? W_INVENTORY : W_ROOM, pc, resistant, recursive, args));
}
static void runVarScript(int var, const s32 *args = 0) { if (vars[var]) runScript(vars[var], false, false, args); }

void runInputScript(int area, int value, int button) {
	s32 args[NUM_LOCALS] = { area, value, button };
	runVarScript(V_VERB_SCRIPT, args);
}
static void inventoryChanged(int obj) {
	s32 args[NUM_LOCALS] = { obj };
	runVarScript(V_INVENTORY_SCRIPT, args);
}

static void freezeScripts(int flag) {
	if (!flag) {
		for (auto &s : slots) if (s.alive && s.freeze) s.freeze--;
		for (int i = 0; i < numSentences; i++) if (sentences[i].freeze) sentences[i].freeze--;
		return;
	}
	for (int i = 0; i < NUM_SLOTS; i++)
		if (i != cur && slots[i].alive && (!slots[i].resistant || flag >= 0x80)) slots[i].freeze++;
	for (int i = 0; i < numSentences; i++) sentences[i].freeze++;
	if (cutStarting >= 0) slots[cutStarting].freeze = 0;
}

// ---- Cutscenes --------------------------------------------------------------
static void beginCutscene(const s32 *args) {
	if (cutDepth >= 5) plat_fatal("cutscene stack full", 0, 0);
	slots[cur].overrides++;
	cut[++cutDepth] = { 0, args[0], -1, 0 };
	cutStarting = cur;
	runVarScript(V_CUT_START, args);
	cutStarting = -1;
}
static void endCutscene() {
	Slot &s = slots[cur];
	if (s.overrides) s.overrides--;
	s32 args[NUM_LOCALS] = { cut[cutDepth].data };
	vars[V_OVERRIDE] = 0;
	if (cut[cutDepth].ptr && s.overrides) s.overrides--;
	cut[cutDepth].ptr = 0;
	if (cutDepth) cutDepth--;
	runVarScript(V_CUT_END, args);
}
bool canAbortCutscene() {
	const Cutscene &c = cut[cutDepth];
	return c.ptr && slots[c.slot].alive && slots[c.slot].gen == c.gen;
}
bool abortCutscene() {
	if (!canAbortCutscene()) return false;
	Cutscene &c = cut[cutDepth];
	Slot &s = slots[c.slot];
	s.pc = c.ptr;
	s.freeze = 0;
	s.delay = 0;
	if (s.overrides) s.overrides--;
	vars[V_OVERRIDE] = 1;
	c.ptr = 0;
	skipLine();
	return true;
}

// ---- Speech -----------------------------------------------------------------
static void stopTalk() {
	voiceStop();
	speechFrom = 0;
	haveMsg = 0;
	talkDelay = 0;
	int who = vars[V_TALK_ACTOR];
	if (who > 0 && who < NUM_ACTORS && actors[who].room == room.num && talkAnims)
		actorStartAnim(actors[who], actors[who].talkEndFrame);
	talkAnims = false;
	vars[V_TALK_ACTOR] = 0xFF;
	speech.shown = false;
	keepText = false;
	numSigns = 0;
}
bool lineShown() { return speech.shown && haveMsg; }
void skipLine() { talkDelay = 0; }
int dialogue;
bool lineHidden() { return dialogue == VOICES_ONLY && speech.voiced && soundVolume(VOICES_VOLUME); }
void muteLine() {
	if (voiceSpeaking()) voiceStop();
	speech.voiced = false;
}

// Some lines, like the insults, can be said by Guybrush or by one of three voices of pirates. A pirate always has the same one, because their
// text has different colours.
static int speaker(const Actor *a) {
	enum { PIRATE, GUYBRUSH, OTHER_PIRATES };
	return !a ? (int)PIRATE : a->num == vars[V_EGO] ? (int)GUYBRUSH : a->talkColor % 3 ? OTHER_PIRATES + a->talkColor % 3 - 1 : (int)PIRATE;
}
// The number in a message that has one, for recordings that are only right for some of them.
static int numberIn(const u8 *s) {
	for (const u8 *end = s + msgLength(s); s < end; s++) {
		if (*s != 0xFF) continue;
		int c = *++s;
		if (c == 4) return readVar(rd16(s + 1));
		if (c != 1 && c != 2 && c != 3 && c != 8) s += 2;
	}
	return -1;
}
// Puts the next part of the message on screen once the previous one's time is up.
static void speechTick() {
	if (!haveMsg) return;
	int who = vars[V_TALK_ACTOR];
	Actor *a = who > 0 && who < NUM_ACTORS ? &actors[who] : 0;
	if (talkDelay) return;
	if (haveMsg == 1) { stopTalk(); return; }
	if (a) { actorStartAnim(*a, a->talkFrame); talkAnims = true; }
	if (!keepText) voiceStop();
	int voiced = !speechVoice ? voiceStart(speechFrom, speechPart, speaker(a), speechNumber) : !speechPart ? voiceStart(speechVoice) : 0;
	speechPart++;
	if (!voiced) voiced = voiceLeft(); // some lines are added to what's on the screen while somebody is still talking
	speech.voiced = voiceSpeaking();
	if (dialogue == TEXT_ONLY && speech.voiced) { muteLine(); voiced = 0; }
	talkDelay = 60;
	int n = 0;
	if (keepText) { n = strlen(speech.lines); keepText = false; }
	speech.shown = true;
	while (true) {
		u8 c = *speechPos;
		if (!c) { haveMsg = 1; break; }
		speechPos++;
		if (c == 0xFF) {
			c = *speechPos++;
			if (c == 1) { if (n < 255) speech.lines[n++] = '\n'; }
			else if (c == 2) { haveMsg = 0; keepText = true; break; }
			else if (c == 3) break;
			continue;
		}
		if (n < 255) speech.lines[n++] = c;
		if (c != '\n') talkDelay += vars[V_CHARINC];
	}
	speech.lines[n] = 0;
	if (voiced) talkDelay = voiced;
}
static void say(const u8 *msg) {
	TextStyle &st = styles[0];
	voiceNumber = 0;
	expand(msg, (char *)speechRaw, sizeof speechRaw);
	Actor *a = printActor > 0 && printActor < NUM_ACTORS && actors[printActor].room == room.num ? &actors[printActor] : 0;
	if (voiceNumber && !speechRaw[0]) { // the narrator reading a sign, or a sound effect
		int signs = numSigns;
		stopTalk();
		numSigns = signs;
		talkDelay = voiceStart(voiceNumber);
		if (!talkDelay) return;
		if (dialogue == TEXT_ONLY) muteLine(); // it takes just as long, so that there's time to read the sign
		vars[V_TALK_ACTOR] = a ? printActor : 0xFF;
		if (a) { actorStartAnim(*a, a->talkFrame); talkAnims = true; }
		vars[V_HAVE_MSG] = haveMsg = 1;
		return;
	}
	bool keep = keepText;
	if (!keep) stopTalk();
	vars[V_TALK_ACTOR] = a ? printActor : 0xFF;
	keepText = keep;
	speechVoice = voiceNumber;
	speech.style = st;
	speech.charset = st.charset;
	speech.color = a ? a->talkColor : st.color;
	speechPos = speechRaw;
	speechFrom = wholeText(msg);
	speechNumber = speechFrom ? numberIn(speechFrom) : -1;
	speechPart = 0;
	talkDelay = 0;
	haveMsg = 0xFF;
	vars[V_HAVE_MSG] = 0xFF;
	speechTick();
}
// Adds a page to the credits in the intro, after the one about the CD-ROM version. The script waits for the music when it's
// done with them, and there are about ten seconds left by then. Called when it waits, and returns true if it has to wait again.
static bool portCredits() {
	enum { CREDITS_SCRIPT = 152 };
	static const Words page = { "Game Boy Advance Version by\xFF\x01" "Claude, with human design help\xFF\x01" "from iamjackg\xFF\x02",
		"Versione Game Boy Advance di\xFF\x01" "Claude, con l'aiuto umano di\xFF\x01" "iamjackg per il design\xFF\x02" };
	static const Words before = { "CD-ROM Conversion", "Conversione CD-ROM" };
	static bool next;
	if (slots[cur].number != CREDITS_SCRIPT) return false;
	if (next) {
		next = false;
		styles[0] = styleDefault[0];
		keepText = false; // the Ultimate Talkie Edition's page would stay, and this one would be added to it
		say((const u8 *)(const char *)page);
	} else for (const char *b : before.in) if (strstr(speech.lines, b)) next = true; // the language could have changed after it was shown
	return next;
}

static void addSign(const Sign &s) {
	if (numSigns == MAX_SIGNS) plat_fatal("too many signs", room.num, 0);
	signs[numSigns++] = s;
}
// The left side of what the original has on its screen.
static int screenLeft() { return room.num ? (camX - 160) & ~7 : 0; }
static void printSign(const TextStyle &st, const u8 *msg) {
	char t[256];
	const char *p = expand(msg, t, sizeof t);
	while (*p == ' ') p++;
	if (*p) addSign({ (s16)(st.x + screenLeft()), st.y, 0, 0, st.color, st.charset, st.center, msg });
}
static void drawBox(int x, int y, int x2, int y2, int color) {
	x += screenLeft(); x2 += screenLeft();
	int n = 0;
	for (int i = 0; i < numSigns; i++) {
		const Sign &s = signs[i];
		if (s.x < x || s.x > x2 || s.y < y || s.y > y2) signs[n++] = s;
	}
	numSigns = n;
	if (room.num) addSign({ (s16)x, (s16)y, (s16)(x2 - x + 1), (s16)(y2 - y + 1), (u8)color, 0, false, 0 });
}
// The ones on an object go away with it.
static void removeSigns(const RoomObj &o) {
	int n = 0;
	for (int i = 0; i < numSigns; i++) {
		const Sign &s = signs[i];
		if (s.x < o.x || s.x >= o.x + o.w || s.y < o.y || s.y >= o.y + o.h) signs[n++] = s;
	}
	numSigns = n;
}

int shakeOffset(u32 now) {
	static const u8 offsets[] = { 0, 1, 2, 1, 0, 2, 3, 1 };
	return shaking ? offsets[now / 2 % sizeof offsets] : 0;
}

static void printOp() {
	int slot = printActor == 252 ? 3 : printActor == 253 ? 2 : printActor == 254 ? 1 : 0;
	TextStyle &st = styles[slot];
	st = styleDefault[slot];
	while ((op = fetch8()) != 0xFF) {
		switch (op & 15) {
		case 0: st.x = argW(P1); st.y = argW(P2); st.overhead = false; break;
		case 1: st.color = argB(P1); break;
		case 2: st.right = argW(P1); break;
		case 4: st.center = true; st.overhead = false; break;
		case 6: st.center = false; st.overhead = false; break;
		case 7: st.overhead = true; break;
		case 15: {
			const u8 *s = inlineString();
			if (slot == 0) say(s);
			else if (slot == 1) printSign(st, s); // the rest are debug messages and system banners
			return;
		}
		default: plat_fatal("print: unknown code", op, slots[cur].number);
		}
	}
	styleDefault[slot] = st;
}

// ---- Rooms ------------------------------------------------------------------
static void loadObjects() {
	room.numObjs = 0;
	const u8 *b;
	for (int i = 0; (b = findBlock(room.base, TAG('O', 'B', 'C', 'D'), i)); i++) {
		if (room.numObjs >= MAX_OBJS - 1) plat_fatal("too many objects", room.num, 0);
		const u8 *h = findBlock(b, TAG('C', 'D', 'H', 'D')) + 8;
		RoomObj &o = room.objs[++room.numObjs];
		o.id = rd16(h);
		o.x = h[2] * 8; o.y = h[3] * 8; o.w = h[4] * 8; o.h = h[5] * 8;
		o.parentState = h[6] == 0x80 ? 1 : h[6] & 15;
		o.parent = h[7];
		o.walk = { (s16)rds16(h + 8), (s16)rds16(h + 10) };
		o.dir = h[12] & 3;
		o.code = b;
		o.image = 0;
	}
	for (int i = 0; (b = findBlock(room.base, TAG('O', 'B', 'I', 'M'), i)); i++) {
		int id = rd16(findBlock(b, TAG('I', 'M', 'H', 'D')) + 8);
		for (int j = 1; j <= room.numObjs; j++) if (room.objs[j].id == id) room.objs[j].image = b;
	}
}
static void setCamera(int x) {
	if (x < vars[V_CAM_MIN]) x = vars[V_CAM_MIN];
	if (x > vars[V_CAM_MAX]) x = vars[V_CAM_MAX];
	camX = camDest = x;
	if (!vars[V_SCROLL_SCRIPT]) return;
	vars[V_CAMERA_X] = x;
	runVarScript(V_SCROLL_SCRIPT);
}
static void runRoomCode(const u8 *block, int number) {
	if (block) runSlot(newSlot(number, W_ROOM, block + 8, false, false, 0));
}
static void loadRoom(int num) {
	room.base = roomData(num);
	const u8 *h = findBlock(room.base, TAG('R', 'M', 'H', 'D')) + 8;
	room.width = rd16(h);
	room.height = rd16(h + 2);
	loadObjects();
	loadBoxes();
	const u8 *b;
	for (int i = 0; (b = findBlock(room.base, TAG('L', 'S', 'C', 'R'), i)); i++) localScripts[b[8]] = b + 9;
	loadRoomGfx();
}
static void startScene(int num, Actor *a, int obj) {
	if (!roomChange.pending) roomChange.out = wipeOut;
	roomChange.in = wipeIn;
	roomChange.pending = true;
	stopTalk();
	// Room code that changes the room ends here.
	if (cur >= 0 && (slots[cur].where == W_ROOM || slots[cur].where == W_LOCAL)) killSlot(slots[cur]);
	vars[V_NEW_ROOM] = num;
	runVarScript(V_EXIT);
	runRoomCode(room.num ? findBlock(room.base, TAG('E', 'X', 'C', 'D')) : 0, 10001);
	runVarScript(V_EXIT2);
	for (auto &s : slots) if (s.alive && (s.where == W_ROOM || s.where == W_LOCAL)) killSlot(s);
	for (int i = 1; i < NUM_ACTORS; i++) actorHide(actors[i]);
	memset(localScripts, 0, sizeof localScripts);
	for (auto &n : names) if (n.obj && getOwner(n.obj) == ROOM_OWNER) n.obj = 0;

	room.num = num;
	room.numObjs = 0;
	room.numBoxes = 0;
	room.width = room.height = 0;
	vars[V_ROOM] = num;
	vars[V_ROOM_RES] = realRoom(num);
	camFollow = 0;
	camMovingToActor = false;
	if (!num) { uiRoomChanged(); return; }
	loadRoom(num);
	vars[V_CAM_MIN] = 160;
	vars[V_CAM_MAX] = room.width - 160;
	camX = camDest = 160;
	uiRoomChanged();
	if (a) {
		int x = 0, y = 0, dir = 0;
		if (!roomObj(obj)) plat_fatal("door isn't in the room", obj, num);
		objectXY(obj, x, y, &dir);
		actorPut(*a, x, y, num);
		actorSetDirection(*a, dir + 180);
		a->moving = 0;
	}
	for (int i = 1; i < NUM_ACTORS; i++) if (actors[i].room == num) actorShow(actors[i]);
	egoPositioned = false;
	runVarScript(V_ENTRY);
	runRoomCode(findBlock(room.base, TAG('E', 'N', 'C', 'D')), 10002);
	runVarScript(V_ENTRY2);
	if (a && !egoPositioned && room.num == num) {
		int x = 0, y = 0;
		objectXY(obj, x, y);
		actorPut(*a, x, y, num);
		a->moving = 0;
	}
}
static void followActor(int n) {
	if (n <= 0 || n >= NUM_ACTORS) return;
	camFollow = n;
	Actor &a = actors[n];
	if (a.room != room.num) {
		startScene(a.room, 0, 0);
		camFollow = n;
		setCamera(a.pos.x);
	}
	camMovingToActor = false;
	// Meathook thinks that he's running away if the camera moves to the left, so it can't be centred on him every time.
	int column = a.pos.x / 8 - (camX / 8 - 20);
	if (column < 10 || column > 30) setCamera(a.pos.x);
}
static void cameraTick() {
	int before = camX;
	camFrom = camX;
	camX &= ~7;
	if (camFollow) {
		int t = actors[camFollow].pos.x - (camX - 160);
		if (t < 80 || t > 240) camMovingToActor = true;
		if (camMovingToActor) camDest = actors[camFollow].pos.x;
	}
	if (camDest < vars[V_CAM_MIN]) camDest = vars[V_CAM_MIN];
	if (camDest > vars[V_CAM_MAX]) camDest = vars[V_CAM_MAX];
	if (vars[V_CAM_FAST]) camX = camFrom = camDest;
	else if (camX / 8 < camDest / 8) camX += 8;
	else if (camX / 8 > camDest / 8) camX -= 8;
	if (camMovingToActor && camX / 8 == actors[camFollow].pos.x / 8) camMovingToActor = false;
	vars[V_CAMERA_X] = camX;
	if (vars[V_SCROLL_SCRIPT] && camX != before) runVarScript(V_SCROLL_SCRIPT);
}

// ---- Objects ----------------------------------------------------------------
bool objectXY(int obj, int &x, int &y, int *dir) {
	if (obj < NUM_ACTORS) {
		if (obj <= 0 || actors[obj].room != room.num) return false;
		x = actors[obj].pos.x; y = actors[obj].pos.y;
		return true;
	}
	int owner = getOwner(obj);
	if (owner != ROOM_OWNER) return owner < NUM_ACTORS && objCode(obj) && objectXY(owner, x, y);
	const RoomObj *o = roomObj(obj);
	if (!o) return false;
	x = o->walk.x; y = o->walk.y;
	if (dir) *dir = dirFromOld(o->dir);
	return true;
}
// Whether an object's parents are all in the states that make it exist.
static bool objPresent(int i) {
	for (int depth = 0; depth < 16; depth++) {
		int want = room.objs[i].parentState;
		i = room.objs[i].parent;
		if (!i || i > room.numObjs) return true;
		if (getState(room.objs[i].id) != want) return false;
	}
	return true;
}
bool objTouchable(int i) { return !hasClass(room.objs[i].id, CLASS_UNTOUCHABLE) && objPresent(i); }
int findObject(int x, int y) {
	for (int i = 1; i <= room.numObjs; i++) {
		const RoomObj &o = room.objs[i];
		if (objTouchable(i) && x >= o.x && x < o.x + o.w && y >= o.y && y < o.y + o.h) return o.id;
	}
	return 0;
}
bool roomObjDrawn(int i) { return (getState(room.objs[i].id) & 15) && objPresent(i); }
// Sets an object's state, and redraws the ones that exist or not depending on it.
static void changeState(int obj, int s) {
	if (getState(obj) == s) return;
	putState(obj, s);
	for (int i = 1; i <= room.numObjs; i++) {
		int p = room.objs[i].parent;
		for (int depth = 0; depth < 16 && p && p <= room.numObjs; depth++, p = room.objs[p].parent)
			if (room.objs[p].id == obj) { redrawArea(room.objs[i].x, room.objs[i].w); break; }
	}
}
int roomObjState(int i) { return getState(room.objs[i].id); }

static int distance(int a, int b) {
	int x, y, x2, y2;
	if (!objectXY(a, x, y) || !objectXY(b, x2, y2)) return 0xFF;
	if (a < NUM_ACTORS && b >= NUM_ACTORS) {
		Point p = nearestWalkable(actors[a], x2, y2, 0);
		x2 = p.x; y2 = p.y;
	}
	int dx = x > x2 ? x - x2 : x2 - x, dy = y > y2 ? y - y2 : y2 - y;
	return dx > dy ? dx : dy;
}
static void setOwner(int obj, int owner) {
	if (!owner) {
		for (auto &it : inventory) if (it.obj == obj) it.obj = 0;
		stopObjScript(obj);
	}
	stateOwner[obj & 1023] = (stateOwner[obj & 1023] & 0xF0) | (owner & 15);
	noteOwner(obj);
	itemChanged(obj);
	inventoryChanged(0);
}
static void pickUp(int obj, int num) {
	if (!obj) return;
	if (!num) num = room.num;
	const u8 *base = roomData(num), *b;
	for (int i = 0; (b = findBlock(base, TAG('O', 'B', 'C', 'D'), i)); i++)
		if (rd16(findBlock(b, TAG('C', 'D', 'H', 'D')) + 8) == obj) break;
	if (!b) plat_fatal("object to pick up isn't there", obj, num);
	// Scripts can take things away and give them back, so they don't always belong to the room.
	InvItem *slot = 0;
	for (auto &it : inventory) if (it.obj == obj) slot = &it;
	for (auto &it : inventory) if (!slot && !it.obj) { slot = &it; it = { (u16)obj, 0, true, b, 0 }; }
	if (!slot) plat_fatal("too many things", obj, 0);
	changeState(obj, 1);
	stateOwner[obj & 1023] = 0x10 | (vars[V_EGO] & 15);
	noteOwner(obj);
	putClass(obj, CLASS_UNTOUCHABLE, true);
	if (const RoomObj *o = roomObj(obj)) redrawArea(o->x, o->w);
	inventoryChanged(1);
}
static int nthItem(int owner, int n) {
	for (auto &it : inventory) if (it.obj && getOwner(it.obj) == owner && --n == 0) return it.obj;
	return 0;
}

int carriedItem(int n) { return nthItem(vars[V_EGO], n); }
bool sameKind(int a, int b) {
	const u8 *x = findBlock(objCode(a), TAG('O', 'B', 'N', 'A')), *y = findBlock(objCode(b), TAG('O', 'B', 'N', 'A'));
	return x && y && !strcmp((const char *)x + 8, (const char *)y + 8);
}
bool hasOwnName(int obj) {
	for (auto &n : names) if (n.obj == obj) return true;
	return false;
}
int itemIcon(int obj) {
	enum { ICON_ENTRY = 91, V_ICON = 376, PLAIN = 1031 };
	if (!itemHasVerb(obj, ICON_ENTRY)) return PLAIN;
	s32 args[NUM_LOCALS] = {}, before = vars[V_ICON];
	runObjScript(obj, ICON_ENTRY, false, true, args);
	int icon = vars[V_ICON];
	vars[V_ICON] = before;
	return icon;
}
int changedItem() {
	for (auto &it : inventory) {
		if (!it.obj || !it.changed) continue;
		it.changed = false;
		if (getOwner(it.obj) != vars[V_EGO]) { it.icon = 0; continue; } // it's new if it comes back
		char t[64];
		u32 name = 0;
		bool blank = true;
		int chosen = language;
		language = ENGLISH; // or changing the language would look like a new name
		for (const char *p = expand(objName(it.obj), t, sizeof t); *p; p++) { name = name * 31 + (u8)*p; if (*p != ' ') blank = false; }
		language = chosen;
		u8 icon = itemIcon(it.obj); // the low bits are enough to tell if it's another one
		if (!icon) icon = 1;
		if (icon == it.icon && name == it.name) continue;
		it.icon = icon;
		it.name = name;
		if (!blank) return it.obj;
	}
	return 0;
}
void giveItem(int obj) {
	for (int r = 1; r < pack.numRooms; r++) {
		if (!pack.rooms[r]) continue;
		const u8 *b, *base = pack.base + pack.rooms[r];
		for (int i = 0; (b = findBlock(base, TAG('O', 'B', 'C', 'D'), i)); i++)
			if (rd16(findBlock(b, TAG('C', 'D', 'H', 'D')) + 8) == obj) { pickUp(obj, r); return; }
	}
}

// ---- Opcodes with their own sub-codes ---------------------------------------
static Actor &actorArg(int n) {
	if (n < 1 || n >= NUM_ACTORS) { if (n) plat_fatal("bad actor", n, slots[cur].number); n = 1; }
	return actors[n];
}

static void actorOps() {
	Actor &a = actorArg(argB(P1));
	int i, j;
	while ((op = fetch8()) != 0xFF) {
		switch (op & 31) {
		case 0: argB(P1); break;
		case 1: actorSetCostume(a, argB(P1)); break;
		case 2: a.speedx = argB(P1); a.speedy = argB(P2); break;
		case 3: argB(P1); break; // footstep sound
		case 4: a.walkFrame = argB(P1); break;
		case 5: a.talkFrame = argB(P1); a.talkEndFrame = argB(P2); break;
		case 6: a.standFrame = argB(P1); break;
		case 7: argB(P1); argB(P2); argB(P3); break;
		case 8: actorReset(a, false); classes[a.num] = 0; break;
		case 9: a.elevation = argW(P1); break;
		case 10: a.initFrame = 1; a.walkFrame = 2; a.standFrame = 3; a.talkFrame = 4; a.talkEndFrame = 5; break;
		case 11: i = argB(P1); j = argB(P2); if (i < 32) a.pal[i] = j; break;
		case 12: a.talkColor = argB(P1); break;
		case 13: a.name = inlineString(); break;
		case 14: a.initFrame = argB(P1); break;
		case 16: a.width = argB(P1); break;
		case 17: a.scalex = argB(P1); a.scaley = argB(P2); break;
		case 18: a.forceClip = 0; break;
		case 19: a.forceClip = argB(P1); break;
		case 20: case 21:
			a.ignoreBoxes = !(op & 1);
			a.forceClip = 0;
			if (a.room == room.num) actorPut(a, a.pos.x, a.pos.y, a.room);
			break;
		case 22: a.animSpeed = a.animProgress = argB(P1); break;
		case 23: argB(P1); break; // shadow table
		default: plat_fatal("actorOps: unknown code", op, slots[cur].number);
		}
	}
}

static Verb *findVerb(int id, int saved) {
	for (int i = 1; i < NUM_VERBS; i++) if (verbs[i].id == id && verbs[i].saved == saved) return &verbs[i];
	return 0;
}
static void verbOps() {
	int id = argB(P1);
	Verb *v = findVerb(id, 0);
	if (!v) { v = &verbs[0]; v->id = id; } // slot 0 absorbs changes to verbs that don't exist
	while ((op = fetch8()) != 0xFF) {
		switch (op & 31) {
		case 1: argW(P1); v->isImage = 1; break;
		case 2: v->text = inlineString(); v->isImage = 0; break;
		case 3: v->color = argB(P1); break;
		case 4: v->hicolor = argB(P1); break;
		case 5: v->x = argW(P1); v->y = argW(P2); break;
		case 6: v->mode = 1; break;
		case 7: v->mode = 0; break;
		case 8: *v = Verb(); break;
		case 9:
			v = findVerb(id, 0);
			for (int i = 1; !v && i < NUM_VERBS; i++) if (!verbs[i].id) v = &verbs[i];
			if (!v) plat_fatal("too many verbs", id, 0);
			*v = Verb();
			v->id = id; v->color = 2; v->dimcolor = 8; v->charset = styleDefault[0].charset;
			break;
		case 16: v->dimcolor = argB(P1); break;
		case 17: v->mode = 2; break;
		case 18: argB(P1); break; // keyboard shortcut
		case 19: break;           // centred
		case 20: { int s = argW(P1); v->text = s > 0 && s < NUM_STRINGS ? strings[s] : 0; v->isImage = 0; break; }
		case 22: argW(P1); argB(P2); v->isImage = 1; break;
		case 23: argB(P1); break; // background colour
		default: plat_fatal("verbOps: unknown code", op, slots[cur].number);
		}
	}
	verbs[0].id = 0;
}
static void saveRestoreVerbs() {
	op = fetch8();
	int a = argB(P1), b = argB(P2), c = argB(P3);
	for (; a <= b; a++) {
		Verb *live = findVerb(a, 0), *saved = findVerb(a, c);
		switch (op & 31) {
		case 1: if (live && c) live->saved = c; break;
		case 2: if (saved && c) { if (live) memset(live, 0, sizeof *live); saved->saved = 0; } break;
		case 3: if (saved) memset(saved, 0, sizeof *saved); break;
		default: plat_fatal("saveRestoreVerbs: unknown code", op, 0);
		}
	}
}

static void roomOps() {
	int a, b, c, d, e;
	op = fetch8();
	switch (op & 31) {
	case 1:
		a = argW(P1); b = argW(P2);
		if (a < 160) a = 160;
		if (b < 160) b = 160;
		if (a > room.width - 160) a = room.width - 160;
		if (b > room.width - 160) b = room.width - 160;
		vars[V_CAM_MIN] = a; vars[V_CAM_MAX] = b;
		break;
	case 3: argW(P1); argW(P2); break; // how the 320x200 screen is split
	case 4:
		a = argW(P1); b = argW(P2); c = argW(P3);
		op = fetch8();
		setColorNow(argB(P1) & 255, a, b, c);
		break;
	case 5: shaking = true; break;
	case 6: shaking = false; break;
	case 7:
		a = argB(P1); b = argB(P2); op = fetch8();
		c = argB(P1); d = argB(P2); op = fetch8();
		e = argB(P2);
		if (e >= 1 && e <= 4) room.scale[e - 1] = { (s16)b, (s16)d, (s16)a, (s16)c };
		break;
	case 8: a = argB(P1); b = argB(P2); c = argB(P3); darken(a, a, a, b, c); break;
	case 9: argB(P1); argB(P2); break; // save or load a game
	case 10: a = argW(P1); if (a) { wipeIn = a; wipeOut = a >> 8; } break;
	case 11: case 12:
		d = op & 31;
		a = argW(P1); b = argW(P2); c = argW(P3); op = fetch8();
		{ int first = argB(P1), last = argB(P2); if (d == 11) darken(a, b, c, first, last); }
		break;
	case 13: case 14: argB(P1); while (fetch8()) {} break; // strings in a file
	case 15: argB(P1); op = fetch8(); argB(P1); argB(P2); op = fetch8(); argB(P1); break;
	case 16: argB(P1); argB(P2); break;
	default: plat_fatal("roomOps: unknown code", op, slots[cur].number);
	}
}

static void stringOps() {
	int a, b, c;
	op = fetch8();
	switch (op & 31) {
	case 1: a = argB(P1); setString(a, inlineString()); break;
	case 2: a = argB(P1); b = argB(P2); if (a != b) copyString(a, b); break;
	case 3: {
		a = argB(P1); b = argB(P2); c = argB(P3);
		u8 *s = writableString(a, b + 1);
		if (s && b >= 0 && b < STR_LEN - 1) s[b] = c;
		break;
	}
	case 4: {
		getResult(); a = argB(P1); b = argB(P2);
		const u8 *s = a > 0 && a < NUM_STRINGS ? strings[a] : 0;
		result(s && b >= 0 && (b < STR_LEN || !isBuffer(s)) ? s[b] : 0);
		break;
	}
	case 5: a = argB(P1); b = argB(P2); setString(a, 0); if (b) writableString(a, b); break;
	default: plat_fatal("stringOps: unknown code", op, 0);
	}
}

static void cursorOps() {
	s32 list[NUM_LOCALS];
	op = fetch8();
	switch (op & 31) {
	case 1: cursorState = 1; break;
	case 2: cursorState = 0; break;
	case 3: userPut = 1; break;
	case 4: userPut = 0; break;
	case 5: cursorState++; break;
	case 6: cursorState--; break;
	case 7: userPut++; break;
	case 8: userPut--; break;
	case 10: argB(P1); argB(P2); break;
	case 11: argB(P1); argB(P2); argB(P3); break;
	case 12: argB(P1); break;
	case 13: {
		int c = argB(P1);
		for (int i = 0; i < 4; i++) styles[i].charset = styleDefault[i].charset = c;
		break;
	}
	case 14: argList(list); setFontColors(styleDefault[1].charset, list); break;
	default: plat_fatal("cursorOps: unknown code", op, 0);
	}
	vars[V_CURSORSTATE] = cursorState;
	vars[V_USERPUT] = userPut;
}

static void execute();
static void expression() {
	s32 stack[16];
	int n = 0;
	getResult();
	int dest = resultVar;
	while ((op = fetch8()) != 0xFF) {
		int code = op & 31;
		if (code == 1) stack[n++] = argW(P1);
		else if (code == 6) { op = fetch8(); execute(); stack[n++] = vars[0]; }
		else {
			if (n < 2) plat_fatal("expression stack empty", slots[cur].number, 0);
			s32 b = stack[--n], &a = stack[n - 1];
			if (code == 2) a += b;
			else if (code == 3) a -= b;
			else if (code == 4) a *= b;
			else if (code == 5) a = b ? a / b : 0;
			else plat_fatal("expression: unknown code", code, 0);
		}
		if (n > 15) plat_fatal("expression stack full", slots[cur].number, 0);
	}
	resultVar = dest;
	result(n ? stack[n - 1] : 0);
}

static void waitOp(const u8 *start) {
	bool wait = false;
	op = fetch8();
	switch (op & 31) {
	case 1: { int n = argB(P1); wait = n > 0 && n < NUM_ACTORS && actors[n].room == room.num && actors[n].moving; break; }
	case 2: wait = vars[V_HAVE_MSG]; break;
	case 3: wait = camX / 8 != camDest / 8; break;
	case 4:
		if (numSentences) wait = !sentences[numSentences - 1].freeze || isRunning(vars[V_SENTENCE_SCRIPT]);
		else wait = isRunning(vars[V_SENTENCE_SCRIPT]);
		break;
	default: plat_fatal("wait: unknown code", op, 0);
	}
	if (wait) { slots[cur].pc = start; yielded = true; }
}

static void matrixOps() {
	op = fetch8();
	int a, b;
	switch (op & 31) {
	case 1: a = argB(P1); b = argB(P2); if (a < 64) room.boxFlags[a] = b; break;
	case 2: a = argB(P1); b = argB(P2); if (a < 64) room.boxScale[a] = b; break;
	case 3: a = argB(P1); b = argB(P2); if (a < 64) room.boxScale[a] = (b - 1) | 0x8000; break;
	case 4: rebuildRoutes(); break;
	default: plat_fatal("matrixOps: unknown code", op, 0);
	}
}

static void drawObject() {
	int obj = argW(P1), state = 1, x = 255, y = 255;
	op = fetch8();
	if ((op & 31) == 1) { x = argW(P1); y = argW(P2); }
	else if ((op & 31) == 2) state = argW(P1);
	for (int i = 1; i <= room.numObjs; i++) {
		RoomObj &o = room.objs[i];
		if (o.id != obj) continue;
		if (x != 255 && (x * 8 != o.x || y * 8 != o.y)) {
			redrawArea(o.x, o.w);
			o.walk.x += x * 8 - o.x; o.x = x * 8;
			o.walk.y += y * 8 - o.y; o.y = y * 8;
		}
		for (int j = 1; j <= room.numObjs; j++) {
			const RoomObj &p = room.objs[j];
			if (p.x == o.x && p.y == o.y && p.w == o.w && p.h == o.h && p.id != obj) changeState(p.id, 0);
		}
		changeState(obj, state);
		redrawObject(i);
		return;
	}
}

void stopSentence() {
	numSentences = 0;
	stopScript(vars[V_SENTENCE_SCRIPT]);
}
void stopInput() {
	enum { BAR = 28, BAR_DOOR_SCRIPT = 203 };
	stopSentence();
	stopScript(vars[V_VERB_SCRIPT]);
	if (room.num == BAR) stopScript(BAR_DOOR_SCRIPT);
}
void walkTo(int obj) {
	enum { VERB_WALK = 11 };
	stopSentence();
	sentences[numSentences++] = { VERB_WALK, 0, (u16)obj, 0 };
}
bool sentenceBusy() { return numSentences || isRunning(vars[V_SENTENCE_SCRIPT]); }

// ---- The interpreter --------------------------------------------------------
#define C2(x) case x: case (x) | 0x80
#define C4(x) case x: case (x) | 0x40: case (x) | 0x80: case (x) | 0xC0
#define C8(x) case x: case (x) | 0x20: case (x) | 0x40: case (x) | 0x60: case (x) | 0x80: case (x) | 0xA0: case (x) | 0xC0: case (x) | 0xE0

static void step() {
	op = fetch8();
	execute();
}

static void startSound(int id) { if (soundStart(id)) vars[V_MUSIC_TIMER] = 0; }
static void execute() {
	enum { VERB_HOVER = 90 };
	Slot &s = slots[cur];
	const u8 *start = s.pc - 1;
	s32 list[NUM_LOCALS];
	int a, b, c;
	u8 code = op;
	switch (code) {
	case 0x00: case 0xA0: killSlot(s); break;
	C8(0x01): { Actor &w = actorArg(argB(P1)); a = argW(P2); b = argW(P3); actorPut(w, a, b, w.room); if (w.num == vars[V_EGO]) egoPositioned = true; break; }
	C2(0x02): startSound(argB(P1)); break;
	C2(0x03): getResult(); a = argB(P1); result(a > 0 && a < NUM_ACTORS ? actors[a].room : 0); break;
	// Comparisons only look at the low 16 bits, like in the original, although variables have 32 here.
	C2(0x04): a = (s16)readVar(fetch16()); b = (s16)argW(P1); jumpUnless(b >= a); break;
	C2(0x05): drawObject(); break;
	C2(0x06): getResult(); result(actorArg(argB(P1)).elevation); break;
	C4(0x07): a = argW(P1); b = argB(P2); changeState(a, b & 15); if (const RoomObj *o = roomObj(a)) { redrawArea(o->x, o->w); removeSigns(*o); } break;
	C2(0x08): a = (s16)readVar(fetch16()); b = (s16)argW(P1); jumpUnless(b != a); break;
	C4(0x09): { a = argB(P1); b = argW(P2); if (a > 0 && a < NUM_ACTORS) actorFace(actors[a], b); break; }
	C8(0x0A): a = argB(P1); argList(list); runScript(a, code & 0x20, code & 0x40, list); break;
	C4(0x0B): { getResult(); a = argW(P1); b = argW(P2); const u8 *p = verbEntry(a, b); result(p ? p - objCode(a) : 0); break; }
	C2(0x0C): // loading and locking: everything is already in ROM
		op = fetch8();
		if (op != 17) argB(P1);
		if ((op & 0x3F) == 20) argW(P2);
		break;
	C4(0x0D): {
		a = argB(P1); b = argB(P2); c = fetch8();
		if (a < 1 || a >= NUM_ACTORS || b < 1 || b >= NUM_ACTORS) break;
		Actor &w = actors[a], &t = actors[b];
		if (w.room != room.num || t.room != room.num) break;
		if (c == 0xFF) c = (w.scalex * w.width / 255 + t.scalex * t.width / 255) / 2;
		actorStartWalk(w, w.pos.x < t.pos.x ? t.pos.x - c : t.pos.x + c, t.pos.y, -1);
		break;
	}
	C4(0x0E): { Actor &w = actorArg(argB(P1)); a = argW(P2); int x = 240, y = 120; objectXY(a, x, y); actorPut(w, x, y, w.room); break; }
	C2(0x0F): getResult(); result(getState(argW(P1))); break;
	C2(0x10): getResult(); result(getOwner(argW(P1))); break;
	C4(0x11): { Actor &w = actorArg(argB(P1)); a = argB(P2); actorAnimate(w, a); break; }
	C2(0x12): camDest = argW(P1); camFollow = 0; camMovingToActor = false; break;
	C4(0x13): actorOps(); break;
	C2(0x14): printActor = argB(P1); printOp(); break;
	case 0xD8: printActor = vars[V_EGO]; printOp(); break;
	C4(0x15): getResult(); a = argW(P1); b = argW(P2); result(actorFromPos(a, b)); break;
	C2(0x16): getResult(); result(randomNr(argB(P1))); break;
	C2(0x17): getResult(); a = argW(P1); result(readVar(resultVar) & a); break;
	C2(0x57): getResult(); a = argW(P1); result(readVar(resultVar) | a); break;
	case 0x18: jumpUnless(false); break;
	C8(0x19): {
		a = argB(P1);
		if (a == 0xFE) { stopSentence(); break; }
		b = argW(P2); c = argW(P3);
		if (numSentences < 6) sentences[numSentences++] = { (u8)a, 0, (u16)b, (u16)c };
		break;
	}
	C2(0x1A): getResult(); result(argW(P1)); break;
	C2(0x1B): getResult(); a = argW(P1); result(readVar(resultVar) * a); break;
	C2(0x5B): getResult(); a = argW(P1); result(a ? readVar(resultVar) / a : 0); break;
	C2(0x5A): getResult(); a = argW(P1); result(readVar(resultVar) + a); break;
	C2(0x3A): getResult(); a = argW(P1); result(readVar(resultVar) - a); break;
	case 0x46: getResult(); result(readVar(resultVar) + 1); break;
	case 0xC6: getResult(); result(readVar(resultVar) - 1); break;
	C2(0x1C): startSound(argB(P1)); break;
	C2(0x3C): soundStop(argB(P1)); break;
	C2(0x7C): getResult(); a = argB(P1); result(a ? soundRunning(a) : 0); break;
	case 0x20: soundStop(-1); break;
	case 0x4C: argList(list); break; // commands for the sound driver
	C2(0x1D): {
		a = argW(P1);
		bool ok = true;
		while ((op = fetch8()) != 0xFF) { b = argW(P1); if (hasClass(a, b) != !!(b & 0x80)) ok = false; }
		jumpUnless(ok);
		break;
	}
	case 0x1E: case 0x3E: case 0x5E: case 0x7E: case 0x9E: case 0xBE: case 0xDE: case 0xFE: {
		Actor &w = actorArg(argB(P1)); a = argW(P2); b = argW(P3); actorStartWalk(w, a, b, -1); break;
	}
	case 0x1F: case 0x5F: case 0x9F: case 0xDF: {
		Actor &w = actorArg(argB(P1)); a = argB(P2); jumpUnless(inBox(a, w.pos.x, w.pos.y)); break;
	}
	C2(0x22): getResult(); result(actorArg(argB(P1)).animCounter); break;
	C2(0x23): getResult(); { int x = -1, y = -1; objectXY(argW(P1), x, y); result(y); } break;
	C2(0x43): getResult(); { int x = -1, y = -1; objectXY(argW(P1), x, y); result(x); } break;
	C4(0x24): {
		a = argW(P1); b = argB(P2);
		int x = fetch16(), y = fetch16();
		Actor &ego = actorArg(vars[V_EGO]);
		actorPut(ego, 0, 0, b);
		vars[V_WALKTO_OBJ] = a;
		startScene(b, &ego, a);
		vars[V_WALKTO_OBJ] = 0;
		followActor(ego.num);
		setCamera(ego.pos.x);
		uiAimView(true);
		if (x != -1) actorStartWalk(ego, x, y, -1);
		break;
	}
	C4(0x25): a = argW(P1); b = argB(P2); pickUp(a, b); break;
	C2(0x26): {
		getResult();
		int v = resultVar;
		for (int n = fetch8(); n > 0; n--) writeVar(v++, code & 0x80 ? fetch16() : fetch8());
		break;
	}
	case 0x27: stringOps(); break;
	case 0x28: jumpUnless(readVar(fetch16()) == 0); break;
	case 0xA8: jumpUnless(readVar(fetch16()) != 0); break;
	C4(0x29): a = argW(P1); b = argB(P2); setOwner(a, b); break;
	case 0x2B: s.delay = readVar(fetch16()); yielded = true; break;
	case 0x2C: cursorOps(); break;
	C4(0x2D): {
		Actor &w = actorArg(argB(P1)); a = argB(P2);
		if (w.visible && room.num != a && vars[V_TALK_ACTOR] == w.num) stopTalk();
		w.room = a;
		if (!a) actorPut(w, 0, 0, 0);
		break;
	}
	case 0x2E: s.delay = s.pc[0] | s.pc[1] << 8 | s.pc[2] << 16; s.pc += portCredits() ? -1 : 3; yielded = true; break;
	C2(0x30): matrixOps(); break;
	C2(0x31): getResult(); a = argB(P1); for (b = 0; nthItem(a, b + 1); b++) {} result(b); break;
	C2(0x32): camFollow = 0; camMovingToActor = false; a = camX; setCamera(argW(P1)); if (camX != a) uiAimView(true); break;
	C4(0x33): roomOps(); break;
	C4(0x34): getResult(); a = argW(P1); b = argW(P2); result(distance(a, b)); break;
	C4(0x35): getResult(); a = argB(P1); b = argB(P2); result(findObject(a, b)); break;
	C4(0x36): {
		Actor &w = actorArg(argB(P1)); a = argW(P2);
		int x, y, dir = -1;
		if (w.room == room.num && objectXY(a, x, y, &dir)) actorStartWalk(w, x, y, dir);
		break;
	}
	C4(0x37):
		a = argW(P1); b = argB(P2); argList(list);
		// An object's script normally ends when another one of its own starts. Verb 90 only finds out which verb to suggest when the
		// pointer gets to something, and here that's often what Guybrush has just used, so it leaves the other one running.
		runObjScript(a, b, false, b == VERB_HOVER, list);
		break;
	C2(0x38): a = (s16)readVar(fetch16()); b = (s16)argW(P1); jumpUnless(b <= a); break;
	C2(0x3B): getResult(); result(actorArg(argB(P1)).scalex); break;
	C4(0x3D): getResult(); a = argB(P1); b = argB(P2); result(nthItem(a, b)); break;
	case 0x3F: case 0x7F: case 0xBF: case 0xFF: {
		a = argW(P1); b = argW(P2); op = fetch8();
		int x2 = argW(P1), y2 = argW(P2);
		drawBox(a, b, x2, y2, argB(P3));
		break;
	}
	case 0x40: argList(list); beginCutscene(list); break;
	case 0xC0: endCutscene(); break;
	C2(0x42): {
		a = argB(P1); argList(list);
		bool r = s.resistant, rec = s.recursive;
		killSlot(s);
		runScript(a, r, rec, list);
		break;
	}
	C2(0x44): a = (s16)readVar(fetch16()); b = (s16)argW(P1); jumpUnless(b < a); break;
	C2(0x48): a = (s16)readVar(fetch16()); b = (s16)argW(P1); jumpUnless(b == a); break;
	C2(0x78): a = (s16)readVar(fetch16()); b = (s16)argW(P1); jumpUnless(b > a); break;
	C2(0x52): followActor(argB(P1)); break;
	C2(0x54): {
		a = argW(P1);
		const u8 *t = inlineString();
		NameOverride *n = 0;
		for (auto &e : names) if (e.obj == a) n = &e;
		for (auto &e : names) if (!n && !e.obj) n = &e;
		if (!n) n = &names[nextName++ % 32];
		*n = { (u16)a, t };
		itemChanged(a);
		break;
	}
	C2(0x56): getResult(); result(actorArg(argB(P1)).moving); break;
	case 0x58:
		if (fetch8()) { cut[cutDepth].ptr = s.pc; cut[cutDepth].slot = cur; cut[cutDepth].gen = s.gen; s.pc += 3; }
		else cut[cutDepth].ptr = 0;
		vars[V_OVERRIDE] = 0;
		break;
	C2(0x5D):
		a = argW(P1);
		while ((op = fetch8()) != 0xFF) { b = argW(P1); if (!b) { classes[a & 1023] = 0; itemChanged(a); } else putClass(a, b, b & 0x80); }
		break;
	C2(0x60): freezeScripts(argB(P1)); break;
	C2(0x62): a = argB(P1); if (a) stopScript(a); else killSlot(s); break;
	C2(0x63): getResult(); result(dirToOld(actorArg(argB(P1)).facing)); break;
	C2(0x66): {
		getResult(); a = argW(P1);
		int best = 0xFF;
		for (int i = 1, d; i < NUM_ACTORS; i++) if (i != a && (d = distance(a, i)) < best) { best = d; b = i; }
		result(best == 0xFF ? 0xFF : b);
		break;
	}
	C2(0x67): { getResult(); a = argB(P1); char t[128]; result(a < NUM_STRINGS ? textWidth(expand(strings[a], t, sizeof t), styleDefault[0].charset) : 0); break; }
	C2(0x68): getResult(); result(isRunning(argB(P1))); break;
	C2(0x6B): argW(P1); break;
	C2(0x6C): getResult(); result(actorArg(argB(P1)).width); break;
	C2(0x6E): stopObjScript(argW(P1)); break;
	C2(0x70): a = argB(P1); fetch8(); if (!fetch8()) vars[V_LIGHTS] = a; break;
	C2(0x71): getResult(); result(actorArg(argB(P1)).costume); break;
	C2(0x72): startScene(argB(P1), 0, 0); uiAimView(true); break;
	C2(0x7A): verbOps(); break;
	C2(0x7B): getResult(); result(actorArg(argB(P1)).walkbox); break;
	case 0x80: yielded = true; break;
	case 0x98: if (fetch8() != 2) { restartWanted = true; yielded = true; } break; // the others are for quitting and pausing
	case 0xA7: break;
	case 0xAB: saveRestoreVerbs(); break;
	case 0xAC: expression(); break;
	case 0xAE: waitOp(start); break;
	case 0xCC: a = fetch8(); while ((b = fetch8())) if (b & 0x80) roomAlias[b & 0x7F] = a; break;
	default: plat_fatal("unknown opcode", code, s.number);
	}
}

// ---- Saved games ------------------------------------------------------------
// A place is what it's in, its number, and how far from its start.
enum { IN_ROOM = 1, IN_SCRIPT, IN_STRING, PLACE_BITS = 22 };
static u32 place(int kind, int number, u32 at) { return (u32)kind << 30 | (u32)number << PLACE_BITS | at; }
u32 placeOf(const u8 *p) {
	if (!p) return 0;
	if (isBuffer(p)) return place(IN_STRING, 0, p - strBuf[0]);
	for (int kind = IN_ROOM; kind <= IN_SCRIPT; kind++) {
		const u32 *starts = kind == IN_ROOM ? pack.rooms : pack.scripts;
		for (int i = 0, n = kind == IN_ROOM ? pack.numRooms : pack.numScripts; i < n; i++) {
			const u8 *start = pack.base + starts[i];
			if (starts[i] && p >= start && p < start + be32(start + 4)) return place(kind, i, p - start);
		}
	}
	return NOWHERE;
}
const u8 *atPlace(u32 p) {
	int number = p >> PLACE_BITS & 0xFF;
	u32 at = p & ((1 << PLACE_BITS) - 1);
	switch (p >> 30) {
	case IN_ROOM: return pack.base + pack.rooms[number] + at;
	case IN_SCRIPT: return pack.base + pack.scripts[number] + at;
	case IN_STRING: return strBuf[0] + at;
	}
	return 0;
}
static void syncStyle(Sync &s, TextStyle &t) { s.values(t.x, t.y, t.right, t.color, t.charset, t.center, t.overhead); }
void syncScripts(Sync &s) {
	s.values(vars, bits, roomAlias, seed);
	s.changes(stateOwner, pack.stateOwner, pack.numObjects);
	s.changes(classes, pack.classes, pack.numObjects * 4);
	for (Verb &v : verbs) {
		s.values(v.id, v.mode, v.saved, v.color, v.hicolor, v.dimcolor, v.charset, v.isImage, v.x, v.y);
		s.pointer(v.text);
	}
	for (InvItem &it : inventory) { s.values(it.obj, it.icon, it.changed, it.name); s.pointer(it.code); }
	for (NameOverride &n : names) { s.values(n.obj); s.pointer(n.name); }
	s.values(nextName, strBufOwner, strBuf);
	for (const u8 *&p : strings) s.pointer(p);
	for (Slot &t : slots) {
		s.values(t.alive, t.gen); // cutscenes remember gen, even if the script has ended
		if (!t.alive) continue;
		s.values(t.resistant, t.recursive, t.where, t.freeze, t.overrides, t.number, t.delay, t.local);
		s.pointer(t.pc);
	}
	s.values(cutDepth, numSentences, sentences);
	for (Cutscene &c : cut) { s.pointer(c.ptr); s.values(c.data, c.slot, c.gen); }

	for (int i = 0; i < 4; i++) { syncStyle(s, styles[i]); syncStyle(s, styleDefault[i]); }
	int spoken = speechPos - speechRaw;
	s.values(printActor, speechRaw, spoken, talkDelay, haveMsg, talkAnims, keepText);
	if (s.loading) { speechPos = speechRaw + spoken; speechFrom = 0; speechPart = speechVoice = 0; speech.voiced = false; }
	if (s.version >= 3) { s.pointer(speechFrom); s.values(speechPart); }
	s.values(speech.lines, speech.shown, speech.color, speech.charset);
	syncStyle(s, speech.style);
	if (s.loading) { numSigns = 0; shaking = false; wipeIn = wipeOut = WIPE_CUT; }
	if (s.version >= 2) {
		s.values(shaking, wipeIn, wipeOut, numSigns);
		for (int i = 0; i < numSigns; i++) {
			Sign &t = signs[i];
			s.values(t.x, t.y, t.w, t.h, t.color, t.charset, t.center);
			s.pointer(t.text);
		}
	}

	s.values(camX, camDest, camFollow, camMovingToActor, cursorState, userPut, egoPositioned);
	s.values(room.num);
	if (s.loading) {
		memset(localScripts, 0, sizeof localScripts);
		room.numObjs = room.numBoxes = room.width = room.height = 0;
		if (room.num) loadRoom(room.num);
	}
	if (s.version >= 5) s.values(carried);
	else if (s.loading) // a good guess: something that isn't in its room anymore has probably been his
		for (int i = 0; i < pack.numObjects; i++) {
			bool his = getOwner(i) != ROOM_OWNER && (pack.stateOwner[i] & 15) == ROOM_OWNER;
			carried[i >> 3] = (carried[i >> 3] & ~(1 << (i & 7))) | his << (i & 7);
		}
	if (!room.num) return;
	// Scripts can change these after the room is loaded.
	s.values(room.boxFlags, room.boxScale, room.scale);
	for (int i = 1; i <= room.numObjs; i++) { RoomObj &o = room.objs[i]; s.values(o.x, o.y, o.walk); }
}

// ---- Main loop --------------------------------------------------------------
void engineInit(const u8 *p) {
	const u32 *h = (const u32 *)p;
	if (memcmp(p, "SGB8", 4)) plat_fatal("no game data in this ROM", 0, 0);
	pack.base = p;
	pack.numRooms = h[1]; pack.numScripts = h[2];
	pack.numCostumes = h[3]; pack.numCharsets = h[4]; pack.numObjects = h[5]; pack.numClips = h[6];
	pack.regions = (const Region *)(p + h[8]);
	pack.ultimate = h[9] & 1;
	pack.hints = h[10] ? p + h[10] : 0;
	memset(pack.translations, 0, sizeof pack.translations);
	const u32 *list = h[11] ? (const u32 *)(p + h[11]) : 0; // how many, and then where each one is
	for (int i = 1; list && i < LANGUAGES && i <= (int)list[0]; i++) if (list[i]) pack.translations[i] = (const Translation *)(p + list[i]);
	if (!hasLanguage(language)) language = ENGLISH;
	pack.rooms = h + 12;
	pack.scripts = pack.rooms + pack.numRooms;
	pack.costumes = pack.scripts + pack.numScripts;
	pack.charsets = pack.costumes + pack.numCostumes;
	pack.clips = pack.charsets + pack.numCharsets;
	pack.classes = pack.clips + CLIP_WORDS * pack.numClips;
	pack.stateOwner = (const u8 *)(pack.classes + pack.numObjects);
	if (pack.numObjects > 1024) plat_fatal("too many objects", pack.numObjects, 0);

	soundInit();
	resetFontColors();
	memset(vars, 0, sizeof vars);
	memset(bits, 0, sizeof bits);
	memset(verbs, 0, sizeof verbs);
	memset(slots, 0, sizeof slots);
	memset(inventory, 0, sizeof inventory);
	memset(names, 0, sizeof names);
	memset(strings, 0, sizeof strings);
	memset(strBufOwner, 0, sizeof strBufOwner);
	memset(&room, 0, sizeof room);
	memset(&speech, 0, sizeof speech);
	memcpy(stateOwner, pack.stateOwner, pack.numObjects);
	memset(carried, 0, sizeof carried);
	memcpy(classes, pack.classes, pack.numObjects * 4);
	cur = -1;
	cutDepth = numSentences = numSigns = 0;
	shaking = restartWanted = false;
	wipeIn = wipeOut = WIPE_NONE;
	roomChange = { false, WIPE_NONE, WIPE_NONE };
	playTime = 0;
	cursorState = userPut = 1;
	for (int i = 0; i < 4; i++) styles[i] = styleDefault[i] = { 2, 5, 319, 15, 2, false, false };
	for (int i = 0; i < NUM_ACTORS; i++) { memset(&actors[i], 0, sizeof(Actor)); actors[i].num = i; actorReset(actors[i], true); }
	vars[V_CHARINC] = 4;
	vars[V_LIGHTS] = 11;
	vars[V_VIDEOMODE] = 19;
	vars[V_TALK_Y] = -0x50;
	vars[V_TALK_ACTOR] = 0xFF;
	vars[V_NUM_ACTOR] = NUM_ACTORS - 1;
	vars[V_CURSORSTATE] = vars[V_USERPUT] = 1;
	vars[74] = 1225; // CD track size the boot script checks
}

int engineFrameDelay() { int d = vars[V_TIMER_NEXT]; return d < 1 ? 1 : d > 30 ? 30 : d; }

static void runAll() {
	for (auto &s : slots) s.ran = false;
	for (int i = 0; i < NUM_SLOTS; i++) {
		Slot &s = slots[i];
		if (s.alive && !s.freeze && !s.delay && !s.ran) { s.ran = true; runSlot(i); }
	}
}
static void sentenceTick() {
	if (!numSentences) return;
	for (auto &s : slots) if (s.alive && s.number == vars[V_SENTENCE_SCRIPT] && s.where == W_GLOBAL && !s.freeze) return;
	if (sentences[numSentences - 1].freeze) return;
	Sentence st = sentences[--numSentences];
	if (st.b && st.a == st.b) return;
	s32 args[NUM_LOCALS] = { st.verb, st.a, st.b };
	runVarScript(V_SENTENCE_SCRIPT, args);
}

void engineTick() {
	int delta = engineFrameDelay();
	playTime += delta;
	for (int i = 0; i < 3; i++) vars[V_TMR_1 + i] += delta;
	vars[V_MUSIC_TIMER] += delta;
	for (auto &s : slots) if (s.alive && !s.freeze && s.delay) { s.delay -= delta; if (s.delay < 0) s.delay = 0; }
	talkDelay -= delta;
	if (talkDelay < 0) talkDelay = 0;
	vars[V_HAVE_MSG] = haveMsg;
	runAll();
	sentenceTick();
	if (!room.num) { speechTick(); return; }
	actorsBeforeWalk();
	for (int i = 1; i < NUM_ACTORS; i++) if (actors[i].room == room.num) actorWalkTick(actors[i]);
	cameraTick();
	speechTick();
	for (int i = 1; i < NUM_ACTORS; i++) if (actors[i].room == room.num && actors[i].visible) actorAnimTick(actors[i]);
	cycleTick(delta);
	uiAimView(false);
}

void engineStart(bool fromTitle, int start) {
	enum { LOOKOUT_SOUND = 98, V_DEBUG = 39, FIRST_SHORTCUT = 100 };
	s32 args[NUM_LOCALS] = { fromTitle ? 0 : start };
	vars[V_DEBUG] = !fromTitle && (start >= FIRST_SHORTCUT || pack.ultimate); // or the Ultimate Talkie Edition starts from the title
	runScript(1, false, false, args);
	if (fromTitle) return;
	// Some rooms begin with a cutscene, which freezes the boot script. By then, it's done with everything else.
	auto booting = [] { for (Slot &s : slots) if (s.alive && s.number == 1 && s.where == W_GLOBAL) return !s.freeze; return false; };
	for (int i = 0; i < 60 && booting(); i++) engineTick();
	if (booting()) plat_fatal("boot script never finished", 0, 0);
	vars[V_DEBUG] = 0;
	if (start == LOOKOUT) startSound(LOOKOUT_SOUND); // the room leaves it out while the boot script runs
	uiAimView(true);
}
