// SCUMM v5 interpreter core. Portable: knows nothing about the GBA beyond the
// size of its screen. The platform side is gba_main.cpp or host_main.cpp.
//
// SPDX-License-Identifier: GPL-3.0-or-later
// Resource formats and engine behaviour follow ScummVM's engines/scumm.
#pragma once
#include <stdint.h>
#include <string.h>

#ifndef TONC_TYPES
typedef uint8_t u8;
typedef int8_t s8;
typedef uint16_t u16;
typedef int16_t s16;
typedef uint32_t u32;
typedef int32_t s32;
typedef uint64_t u64;
#endif

#ifdef __GBA__
#define HOT __attribute__((section(".iwram"), long_call, target("arm"), noinline))
#define BIG __attribute__((section(".sbss")))
#else
#define HOT
#define BIG
#endif

enum { SCREEN_W = 240, SCREEN_H = 160, BAR_H = 16 };

// ---- Platform side ----------------------------------------------------------
extern "C" {
void plat_fatal(const char *msg, int a, int b);
void plat_copy(void *dst, const void *src, int bytes); // bytes: a multiple of 4, or of 16 if src is odd
void plat_clear(void *dst, int bytes); // bytes: a multiple of 4
}

// ---- Languages --------------------------------------------------------------
// The scripts are always the English ones. Their text is only translated on its way to the screen, so the language can change at any time.
// To add another language, put it here and in LANGUAGES in tools/pack.py, and add its words to each Words.
enum { ENGLISH, ITALIAN, LANGUAGES };
extern int language;
bool hasLanguage(int which); // whether this ROM has it
const u8 *inLanguage(const u8 *text); // the same phrase in the chosen language, or text itself if it doesn't have a translation
struct Phrase { u32 from, to; }; // where it is in the scripts, and its translation. Both are counted from the start of the pack
enum { FIRST_PART = 95, LAST_PART = 98 }; // rooms with the name of a part of the game, which is a picture
struct Translation {
	u32 numPhrases, hints, parts[LAST_PART - FIRST_PART + 1]; // the last ones are pictures, or 0 if they're the same
	Phrase phrases[]; // in order
};

// ---- Resource pack ----------------------------------------------------------
struct Pack {
	const u8 *base;
	const u32 *rooms, *scripts, *costumes, *charsets;
	const u32 *clips; // sound, offset, samples, flags | increment << 8, boost: see sound.cpp
	const u32 *classes;
	const u8 *stateOwner;
	const struct Region *regions; // the instruments: see sound.cpp
	const u8 *hints; // or null. tools/hints.py says what's in it
	int numRooms, numScripts, numCostumes, numCharsets, numObjects, numClips;
	bool ultimate; // the scripts are the Ultimate Talkie Edition's: see tools/ultimate.py
	const struct Translation *translations[LANGUAGES]; // null for the ones that aren't in this ROM, and for the language of the scripts
};
enum { CLIP_WORDS = 5 };
extern Pack pack;

// Something that we write on the screen ourselves, in each language. The fonts have the character set of old DOS computers (CP850), where
// \x82 \x85 \x8A \x8D \x95 \x97 are é à è ì ò ù.
struct Words {
	const char *in[LANGUAGES];
	operator const char *() const { return in[language]; }
};

inline int rd16(const u8 *p) { return p[0] | p[1] << 8; }
inline int rds16(const u8 *p) { return (s16)(p[0] | p[1] << 8); }
inline u32 rd32(const u8 *p) { return p[0] | p[1] << 8 | p[2] << 16 | (u32)p[3] << 24; }
inline u32 be32(const u8 *p) { return p[3] | p[2] << 8 | p[1] << 16 | (u32)p[0] << 24; }
#define TAG(a, b, c, d) ((u32)(a) << 24 | (b) << 16 | (c) << 8 | (d))
// First child block with this tag, or null.
const u8 *findBlock(const u8 *parent, u32 tag, int nth = 0);

// ---- Game state -------------------------------------------------------------
enum {
	V_EGO = 1, V_CAMERA_X = 2, V_HAVE_MSG = 3, V_ROOM = 4, V_OVERRIDE = 5, V_ME = 7,
	V_NUM_ACTOR = 8, V_LIGHTS = 9, V_TMR_1 = 11, V_MUSIC_TIMER = 14, V_CAM_MIN = 17, V_CAM_MAX = 18, V_TIMER_NEXT = 19,
	V_VIRT_MOUSE_X = 20, V_VIRT_MOUSE_Y = 21, V_ROOM_RES = 22, V_TALK_ACTOR = 25, V_CAM_FAST = 26,
	V_SCROLL_SCRIPT = 27, V_ENTRY = 28, V_ENTRY2 = 29, V_EXIT = 30, V_EXIT2 = 31, V_VERB_SCRIPT = 32,
	V_SENTENCE_SCRIPT = 33, V_INVENTORY_SCRIPT = 34, V_CUT_START = 35, V_CUT_END = 36, V_CHARINC = 37,
	V_WALKTO_OBJ = 38, V_MOUSE_X = 44, V_MOUSE_Y = 45, V_VIDEOMODE = 49, V_CURSORSTATE = 52,
	V_USERPUT = 53, V_TALK_Y = 54, V_NEW_ROOM = 72,
};
enum { NUM_VARS = 800, NUM_BITS = 2048, NUM_ACTORS = 13, MAX_OBJS = 128, NUM_VERBS = 100, NO_BOX = 255 };
enum { CLASS_NEVERCLIP = 20, CLASS_ALWAYSCLIP = 21, CLASS_YFLIP = 29, CLASS_XFLIP = 30, CLASS_UNTOUCHABLE = 32 };

struct Point { s16 x, y; };
struct Quad { Point p[4]; }; // upper left, upper right, lower right, lower left

struct Actor {
	u8 num, room, costume;
	bool visible, needInit, ignoreBoxes;
	Point pos;
	s16 elevation;
	u8 scalex, scaley, width, talkColor, forceClip;
	s16 facing, targetFacing;
	u8 moving, walkbox, speedx, speedy;
	u8 initFrame, walkFrame, standFrame, talkFrame, talkEndFrame, frame;
	u8 animSpeed, animProgress, animCounter;
	const u8 *name;
	u8 pal[32];
	Point dest, cur, next;
	u8 destBox, curBox;
	s16 destDir;
	s32 dxf, dyf;
	u16 xfrac, yfrac;
	u16 limbPos[16], limbStart[16], limbEnd[16], limbFrame[16];
	u16 limbStopped;
	s16 left, top, right, bottom; // where it was last drawn, in room pixels
};

struct RoomObj {
	u16 id;
	s16 x, y, w, h;
	Point walk;
	u8 parent, parentState, dir;
	const u8 *code, *image;
};

struct Verb {
	u16 id;
	u8 mode, saved, color, hicolor, dimcolor, charset, isImage;
	s16 x, y;
	const u8 *text; // SCUMM string; usually still in ROM
};

struct TextStyle {
	s16 x, y, right;
	u8 color, charset;
	bool center, overhead;
};

struct Room {
	int num, width, height;
	const u8 *base;
	u8 *bg;           // width * height palette indexes
	u8 *mask[4];      // [1..numMasks]: one bit per pixel, set where scenery hides actors
	int numMasks;
	int trns;
	int numBoxes;
	const u8 *boxes, *boxMatrix;
	u8 boxFlags[64];
	u16 boxScale[64];
	struct { s16 y1, y2, s1, s2; } scale[4];
	int numObjs;
	RoomObj objs[MAX_OBJS]; // from 1
};

extern s32 vars[NUM_VARS];
extern Actor actors[NUM_ACTORS];
extern Verb verbs[NUM_VERBS];
extern Room room;
extern int camDest, camFollow; // where it's going, and who it's following if there's somebody
extern int camX, camFrom; // the middle of the 320 pixels that the scripts expect to be on the screen, and where it was before the last tick
extern int cursorState, userPut;
extern u32 playTime; // in 60ths of a second

// Text being spoken or printed, already expanded.
struct Speech {
	char lines[256];     // the part on screen, lines separated by \n
	bool shown;
	bool voiced;         // somebody can be heard saying it
	u8 color, charset;
	TextStyle style;
};
extern Speech speech;
enum { BOTH, VOICES_ONLY, TEXT_ONLY, DIALOGUES };
extern int dialogue; // how people talk, from the pause menu
bool lineHidden(); // it can be heard, so it isn't written. Lines without a recording always are
void muteLine(); // stops the voice, but not the line

// Text and boxes that scripts print on the picture, like signs and the credits. They're gone when somebody talks or the room changes.
struct Sign {
	s16 x, y, w, h; // in the room, or on a 320x200 screen if there isn't one. w and h are only for boxes
	u8 color, charset;
	bool center;
	const u8 *text; // SCUMM string, or null for a box
};
enum { MAX_SIGNS = 40 };
extern Sign signs[MAX_SIGNS];
extern int numSigns;

// How the picture changes when the room does. They have the original's numbers.
enum { WIPE_NONE = 0, WIPE_IRIS = 1, WIPE_DISSOLVE = 128, WIPE_CUT = 129 };
struct RoomChange { bool pending; u8 out, in; }; // pending: the new room hasn't been shown yet
extern RoomChange roomChange;
extern bool shaking; // the whole screen
extern bool restartWanted; // from the beginning of the game
int shakeOffset(u32 now); // how many pixels to move the screen up, with the time in 60ths of a second

int getState(int obj);
bool getBit(int n);
void setBit(int n, bool v);

void engineInit(const u8 *packData);
enum { LOOKOUT = 38 };
// Either the whole opening from the title screen, or straight to a room. Numbers from 100 up are shortcuts that the game's boot script
// has for its developers. They start later in the story, with the things that Guybrush would have by then.
void engineStart(bool fromTitle, int start = LOOKOUT);
void engineTick();
int engineFrameDelay(); // 60ths of a second until the next tick
bool sentenceBusy();
bool isRunning(int script); // even if a cutscene has frozen it

void runInputScript(int area, int value, int button);
void stopSentence();
void stopInput(); // the same, and the scripts that a click started and that wait for him to arrive
void walkTo(int obj); // and use it, if it's a way out
bool lineShown(); // something is being said, by somebody on the screen or not, and skipLine() would cut it short
void skipLine();
bool canAbortCutscene();
bool abortCutscene(); // false if there wasn't one that can be skipped
int getOwner(int obj);
bool everHad(int obj); // whether the player has carried it at some point
bool hasClass(int obj, int cls);
bool objTouchable(int index);
int findObject(int x, int y); // the one that a click there would be on
bool objHasVerb(const RoomObj &o, int verb); // ignoring the catch-all entry
// Where the object's script for this verb starts, or for all the ones without a script if it's 0xFF. 0 if there isn't one, or
// if it only does what any object would do, like "I can't move it".
const u8 *objAnswer(const RoomObj &o, int verb);
const u8 *itemAnswer(int obj, int verb); // the same, for things that somebody has
int carriedItem(int n); // the player's things, from 1. 0 = there aren't that many
bool itemHasVerb(int obj, int verb); // the same as objHasVerb, for things that somebody has
int itemIcon(int obj); // the object of room 99 with its picture
bool sameKind(int a, int b); // whether two items had the same name at the start of the game
bool hasOwnName(int obj);    // whether a script has given it another name
int changedItem(); // one that the player has just got, or that has a new name or picture, or 0. Tells each change once
void giveItem(int obj); // only for testing
bool objLeadsOut(const RoomObj &o); // whether walking to it goes to another place
const char *expand(const u8 *msg, char *out, int size);
const u8 *objName(int obj);
int randomNr(int max);

// ---- actor.cpp --------------------------------------------------------------
void actorReset(Actor &a, bool full);
void actorPut(Actor &a, int x, int y, int room);
void actorShow(Actor &a);
void actorHide(Actor &a);
void actorSetCostume(Actor &a, int costume);
void actorStartAnim(Actor &a, int frame);
void actorAnimate(Actor &a, int anim);
void actorSetDirection(Actor &a, int dir);
void actorTurn(Actor &a, int dir);
void actorFace(Actor &a, int obj);
void actorStartWalk(Actor &a, int x, int y, int dir);
void actorWalkTick(Actor &a);
// Walking only moves people once per tick, so they're drawn on the way from where they were to where they are.
void actorsBeforeWalk();
Point actorFrom(const Actor &a);  // where the last tick's walking started
Point actorShown(const Actor &a); // where to draw it
void actorsStop();                // draws them all where they are
// part is how much of the last tick has passed, in 256ths. If the player is a pixel away from middle, that's where he's drawn. Returns
// true if somebody on the screen has moved.
enum { WHOLE_TICK = 256 };
bool actorsGlide(int part, int middle);
// How far to go in that part of a tick.
inline int glide(int distance, int part) { return part >= WHOLE_TICK ? distance : distance * part / WHOLE_TICK; }
void actorAnimTick(Actor &a);
int actorFromPos(int x, int y);
Point nearestWalkable(Actor &a, int x, int y, int *box);
bool pathStep(const Actor &a, int dx, int dy, Point &out);
bool inBox(int box, int x, int y);
void loadBoxes();
void rebuildRoutes();
bool objectXY(int obj, int &x, int &y, int *dir = 0);
inline int dirFromOld(int d) { return d == 0 ? 270 : d == 1 ? 90 : d == 2 ? 180 : 0; }
inline int dirToOld(int d) { return d >= 71 && d <= 109 ? 1 : d >= 109 && d <= 251 ? 2 : d >= 251 && d <= 289 ? 0 : 3; }

// ---- gfx.cpp ----------------------------------------------------------------
extern u8 screen[SCREEN_W * SCREEN_H];
extern u8 *canvas; // where everything is drawn: screen, or a page of the GBA's video memory
// Video memory can only be written two pixels at a time.
inline void putPixel(u8 *at, int color) {
	u16 *pair = (u16 *)((uintptr_t)at & ~(uintptr_t)1);
	*pair = (uintptr_t)at & 1 ? (*pair & 0xFF) | color << 8 : (*pair & 0xFF00) | (color & 0xFF);
}
void clearRows(int from, int to);
extern u16 palette[256]; // GBA BGR555
extern bool paletteDirty;
extern int viewX, viewY;
extern bool viewCut; // set when the picture jumps to another place

// ---- sound.cpp
enum { SOUND_FRAME = 304 }; // samples in a video frame, at 18157 Hz
void soundInit();
bool soundStart(int id); // true if it started new music
void soundStop(int id);  // -1 stops everything
int soundRunning(int id);
void soundMix(s8 *out);  // writes the next SOUND_FRAME samples
void soundSetSpeaker(bool on); // or else it's for headphones
bool soundOnSpeaker();
enum { MUSIC, EFFECTS_VOLUME, VOICES_VOLUME, VOLUMES, MAX_VOLUME = 10 };
void soundSetVolume(int kind, int volume); // from 0 to MAX_VOLUME
int soundVolume(int kind);
// For the pause menu. Everything stops, and other sounds can be played until soundResume(). Then it all goes on from where it was.
void soundHold();
void soundResume();

// Recorded lines of dialogue. text is where the line is in the game's data, and part is which part of it, from 0. If several people can say it,
// speaker chooses one of the recordings: see speaker() in scumm.cpp. number is the one that's in the line, or -1. Returns how long it takes in 60ths of
// a second, with the pause after it, or 0 if there isn't a recording.
int voiceStart(const u8 *text, int part, int speaker = 0, int number = -1);
int voiceStart(u32 number); // of a line in the Ultimate Talkie Edition
int voiceLeft(); // until the end of what's being said
void voiceStop();
bool voiceSpeaking(); // it's a person, and not one of the Ultimate Talkie Edition's sound effects
bool hasVoices();
// For trying their volume in the pause menu, with a short line from the game. Only while soundHold() is on.
void voiceExample(bool on);

void setColor(int i, int r, int g, int b);
void setColorNow(int i, int r, int g, int b); // only until the next darken(), which starts from the setColor() ones
void darken(int r, int g, int b, int first, int last);
void menuColors(bool on); // makes the colours for text show up even if the room is dark, or puts them back
void loadRoomGfx();
bool partName(); // the room is one of the screens with the name of a part of the game
void redrawArea(int x, int w); // unpacks this part of the room again when it's next shown
void redrawObject(int i);      // draws it on top of what's there, or removes it if its state is 0
bool unpackAhead();            // gets a bit of the room outside the view ready. False if it all is
void cycleTick(int jiffies);
void drawScene();
void drawRoom(); // only the picture and the people in it
static constexpr int ITEM_W = 40, ITEM_H = 24;
void drawItem(int icon, int x, int y); // all of it has to be on the screen
bool squeezed(); // whether this room is one of the pages that are made less tall, to fit on the screen
int textWidth(const char *s, int charset);
int fontHeight(int charset);
int wrapText(char *s, int charset, int maxWidth); // puts \n in, returns the line count
void drawText(int x, int y, const char *s, int charset, int color, bool center);
void resetFontColors();
void setFontColors(int charset, const s32 *colors);
void fillRect(int x, int y, int w, int h, int color);

// ---- ulc.cpp ----------------------------------------------------------------
enum { ULC_SAMPLES = 256 }; // in a block
void ulcReset(const u8 *data); // before the first block of a recording
void ulcDecode(s16 *out);      // the next one
void ulcHold(const s16 *block); // remembers where it is, and the block that's being played, so that something else can be decoded
void ulcResume(s16 *block);     // goes back there

// ---- silk.cpp ---------------------------------------------------------------
enum { SILK_SAMPLES = 320 }; // in a frame
void silkReset(const u8 *data); // before the first frame of a recording
const s16 *silkDecode();        // the next one
void silkHold();                // remembers where it is, so that something else can be decoded
void silkResume();              // goes back there

// ROMs only have the codec that they use, because there isn't room in fast memory for more. On a PC, all of them work.
#if defined VOICES_ulc || !defined __GBA__
static constexpr bool HAS_ULC = true;
#else
static constexpr bool HAS_ULC = false;
#endif
#if defined VOICES_silk || !defined __GBA__
static constexpr bool HAS_SILK = true;
#else
static constexpr bool HAS_SILK = false;
#endif

// ---- hints.cpp --------------------------------------------------------------
// The special edition's hints. Each one has a few steps, and each step gives away more than the one before.
enum { MAX_HINTS = 256 };
int findHint(); // the one for what's happening now, or -1
int hintSteps(int hint);
const char *hintText(int hint, int step); // from 0

// ---- tiny.cpp ---------------------------------------------------------------
enum { TINY_H = 6 }; // of a capital letter
int tinyWidth(const char *s);
void drawTiny(int x, int y, const char *s, int color);
void drawTinyOutlined(int x, int y, const char *s, int color); // in black, for on top of the picture

// ---- ui.cpp -----------------------------------------------------------------
enum { K_A = 1, K_B = 2, K_SELECT = 4, K_START = 8, K_RIGHT = 16, K_LEFT = 32, K_UP = 64, K_DOWN = 128, K_R = 256, K_L = 512 };
bool uiFrame(int held, u32 now); // as often as possible, with the time in 60ths of a second. True if there's something new to draw
void uiTick(int held, int pressed); // once per engine tick, before it
bool uiPaused(); // the game waits, so uiTick and engineTick shouldn't be called
// The inventory comes up from the bottom of the screen, and lists of verbs come in from the sides. When one of them opens, the
// first drawScene() leaves it out and the second one only draws the window, so that it can be slid in.
static constexpr int BAG_LEFT = 12, BAG_TOP = 24, BAG_W = 216;
bool uiOpening(); // the next drawScene() is the first one
struct Window { enum { BOTTOM, FROM_LEFT } side; int x, y, w, h; };
bool uiWindow(Window &w); // the one that's open, or false
int uiVerbs(u8 *out); // what A does with the selected thing, and then what B offers. There's space for 10
bool uiRedraw(); // before drawing a picture. True if it could change the last one instead, and the rest isn't needed
void uiDraw();
void uiAimView(bool snap); // after each tick. Finds where the view has to go, or puts it there at once
bool uiMoveView(int part, u32 now); // before drawing. part is the same as for actorsGlide(). True if something on the screen has moved
void uiRoomChanged();
int uiSelected(); // object number, 0 = nothing
int uiHintStep(); // of the hint that's on the screen, from 1. 0 = there isn't one
// While the pause menu is open. If a game is loaded, the menu closes.
bool uiSave(int slot); // draws over the screen
bool uiLoad(int slot);
