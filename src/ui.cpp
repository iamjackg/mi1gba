// Controls and on-screen text for the GBA's screen and buttons.
//
// D-pad walks. L and R step through the things in the room, and A does what the bar at
// the bottom says to the chosen one: if there's an A in front of the sentence, that's what
// the button does. B does the other thing that can be done with it. If there are several, it opens a list
// that stays open: the D-pad moves through it, A does one and B closes it. Whatever is closest to Guybrush is selected on its
// own while he walks. If it's a way out, an arrow appears and A goes through, or opens the door
// if it's closed. In conversations the D-pad and A
// choose a line. B skips a spoken line, and L and R together skip a cutscene.
//
// Start opens the pause menu at any time, cutscenes included. A, B, Select and Start together restart the game.
//
// Select opens the inventory, and the game waits while it's open. A takes an item in
// hand, and then A uses it on what's selected. People and animals
// that take things are given the item instead. B puts it away. In the inventory, B closes it, R looks at an
// item, and L does what else can be done with it, like opening it.
//
// SPDX-License-Identifier: GPL-3.0-or-later
#include "save.h"

enum { VERB_GIVE = 4, VERB_USE = 7, VERB_TALK = 10, VERB_PREPOSITIONS = 128, VERB_ITEMS = 200, V_ITEMS = 133 }; // the original's pictures of items, and what's in them
enum { CLASS_TAKES = 5, CLASS_TALKS = 13 };
enum { V_CUR_VERB = 107, V_DEFAULT_VERB = 111, V_OBJECT = 108, V_PREPOSITION = 110, V_LAST_HOVERED = 181, V_SUGGESTED = 182, VERB_SENTENCE = 100, VERB_WALK = 11, VERB_LOOK = 8, VERB_OPEN = 2, WORLD_VERB_SCRIPT = 4, V_ACTOR_SCRIPTS = 396 };
enum { EDGE = 16 }; // how close to the sides of a room the D-pad walks
// The same for the sides of the part that the camera is allowed to show. On the dock, that part only ends when he gets within 11 pixels of its side.
enum { CAMERA_EDGE = 8 };
enum { FIT = 190 }; // two people who are closer than this can both be on the screen
enum { AREA_VERB = 1, AREA_SCENE = 2, LEFT = 1, RIGHT = 2 };

enum { DPAD = K_RIGHT | K_LEFT | K_UP | K_DOWN };

// People aren't objects, but some of them can be given things. They get numbers after the room's objects.
static constexpr int PERSON = MAX_OBJS;
BIG static RoomObj people[NUM_ACTORS];
static const RoomObj &thing(int i) { return i < PERSON ? room.objs[i] : people[i - PERSON]; }

static int hand; // the item in his hand, 0 = none
static bool dropHand; // the room changed, so the game has to forget the sentence that it was in
static bool bag; // the inventory is open
static enum { OPEN, BEHIND, WINDOW } opening; // what's drawn next, if it's just been opened
BIG static u16 items[80]; // what's in it
static int numItems, bagPos, bagTop; // bagTop is the first row that's shown
static int lastItem; // the one that was lit when it closed
static constexpr int COLUMNS = 5, ROWS = 4, MAX_EXTRA = 5;
static u8 extra[MAX_EXTRA]; // the verbs that the lit item has, apart from the ones that have their own button
static int numExtra, extraPos;
static bool extraOpen;
static struct { u8 verb; u16 item, with; } todo; // what was chosen in the inventory
// Things that he just got or that changed, waiting to be shown.
enum { TOAST_TIME = 150, SHORT_TOAST = 60 };
static u16 toasts[8];
static int numToasts;
static u32 toastStart;

static int selected; // for thing(), 0 = nothing
static bool prompted; // it was selected because he's close to it, and not by the player
static int aimedAt, aimedState; // what was selected when the scripts last looked at the cursor, and its state
struct Sides { int left, right, first, last; };
static Sides sides; // from findSides(), which is too slow for every picture
static Point spot; // the point of the selected thing that gets clicked
static int menuPos;
static constexpr int MAX_LIST = 9;
static bool list; // the verbs are open
static int listPos; // the one that's lit
static bool armed; // B has to do the other verb or open the list, once the scripts have seen what's selected
static bool tapped; // A has to do the main thing with it
static int doing, doingVerb; // what was last done to which thing. 0 = something that the game's sentence describes
static int taken; // buttons that uiFrame has used since the last tick, so uiTick doesn't
static int queued; // a verb to use on the selected thing
static bool click; // its second half
static bool dpadOff; // the D-pad was choosing a verb, so it doesn't walk until it's released
static int lastHeld;
static int walkRepeat;
static bool arrived;
// The path to the dock starts behind a cliff, above CLIFF_Y. Guybrush walks out from there on his own, when he
// arrives and if he ever stops there, and the controls wait until he can be seen. The D-pad doesn't
// take him back in.
enum { DOCK = 33, CLIFF_Y = 79 };
static const Point OUT = { 22, 83 };
static bool behindCliff(Point p) { return room.num == DOCK && p.y < CLIFF_Y; }
static bool comingIn;
// Stepping on the loose plank behind the kitchen makes the bird fly away, in a cutscene that freezes all of the other scripts. If he
// did it again before the bird is back, it would stop in the air, and its next flight wouldn't be longer than this one. With
// the D-pad that takes no time at all, so he waits next to the plank until the bird is done. These are the scripts that move it.
enum { KITCHEN = 41, PLANK_X = 294, BIRD_ARRIVES = 205, BIRD_FLIES = 206, BIRD_LEAVES = 211 };
static bool birdFlying() { return room.num == KITCHEN && (isRunning(BIRD_ARRIVES) || isRunning(BIRD_FLIES) || isRunning(BIRD_LEAVES)); }
static int hidden; // how long he's been standing there
static u32 clock; // the last time that uiFrame got
// How to skip a line or a cutscene is shown at the start of each scene, and again after pressing a button that doesn't do anything.
enum { HINT_TIME = 240, FADE_TIME = 48, SKIP = K_L | K_R };
static bool hint; // a button like that was pressed
static u32 sceneEnd, lineEnd; // when each of the two goes away
enum { LINE_GAP = 90 }; // how long the one for lines can stay after a line, so that it doesn't blink between two of them
static u32 lineSeen;
static bool menu; // the pause menu is open
static u32 lineSkipped; // when. For a moment after it, B only skips, or pressing it once too often would open the verbs
enum { LINE_PAUSE = 30 };
static bool justSkipped() { return clock - lineSkipped < LINE_PAUSE; }
static int speaker, partner, quiet; // who spoke last, who the player is talking to, and ticks since then
static int talkers; // people other than Guybrush who have been taking turns to speak, and fit on the screen together, as bits

// The island map and a few other rooms fill the whole screen, without verbs.
static bool fullScreen() { return room.height > SCREEN_H - BAR_H; }
// The map of Monkey Island has five parts. The original goes from one to the next when the player clicks on the edge of the picture, where
// there are objects without a name for it. With the D-pad, walking up to one of them does the same.
enum { CLICK_SCRIPT = 33 };
static bool crossing; // he's on his way there, and mustn't be stopped by the button that's still held
static bool edgeAhead(const Actor &ego, int dx, int dy, Point &p) {
	enum { CLASS_EDGE = 10, REACH = 24 };
	if (!fullScreen()) return false;
	for (int i = 1; i <= room.numObjs; i++) {
		const RoomObj &o = room.objs[i];
		const u8 *name = objName(o.id);
		if (!hasClass(o.id, CLASS_EDGE) || !objTouchable(i) || (name && *name)) continue;
		// He arrives on the edge that leads back, so he has to be walking towards it.
		if (!((dx < 0 && !o.x) || (dx > 0 && o.x + o.w >= room.width) || (dy < 0 && !o.y) || (dy > 0 && o.y + o.h >= room.height))) continue;
		for (int j = 1; j <= REACH; j++) {
			int x = ego.pos.x + dx * j, y = ego.pos.y + dy * j;
			x = x < 0 ? 0 : x >= room.width ? room.width - 1 : x;
			y = y < 0 ? 0 : y >= room.height ? room.height - 1 : y;
			if (x < o.x || x >= o.x + o.w || y < o.y || y >= o.y + o.h) continue;
			p = { (s16)x, (s16)y };
			return true;
		}
	}
	return false;
}
// The title screen: a 640x200 picture with the Lucasfilm logo in its right half.
enum { TITLE_ROOM = 10, TITLE_OBJ = 109, TITLE_TEXT_TOP = 119, LOGO_X = 354 };
static bool titleScreen() { return room.num == TITLE_ROOM; }
// 18 to 29 replace the usual ones for a while in room 37.
static bool worldVerb(const Verb &v) { return ((v.id >= 2 && v.id <= 10) || (v.id >= 18 && v.id <= 29)) && !v.saved && v.mode == 1 && v.text && !v.isImage; }
// Some rooms have their own script for the usual verbs, so the script isn't enough to tell.
static bool conversation() {
	if (vars[V_VERB_SCRIPT] == WORLD_VERB_SCRIPT) return false;
	if (!fullScreen()) {
		for (Verb &v : verbs) if (worldVerb(v)) return false;
		return true;
	}
	for (Verb &v : verbs) if (v.id > VERB_SENTENCE && !v.saved && v.mode == 1 && v.text && !v.isImage) return true;
	return false;
}
static bool control() { return cursorState > 0 && userPut > 0; }
// Pages and close-ups that go away when the player clicks anywhere.
static bool reading() {
	enum { ANY_CLICK_SCRIPT = 66 };
	return vars[V_VERB_SCRIPT] == ANY_CLICK_SCRIPT && userPut > 0;
}
// Whether B skips what's written. The credits aren't for skipping one by one, and what nobody in particular says
// while he can walk around doesn't need it: it's the name of a place on a map, or the snoring of the ghost guard.
static bool skippable() {
	if (!lineShown() || titleScreen()) return false;
	return vars[V_TALK_ACTOR] != 0xFF || !control() || conversation();
}

static bool takesThings(int obj) { return hasClass(obj, CLASS_TAKES); }
// If "Use" waits for a second thing, the verb with the word that goes between them: "in", "with" or "on".
static int preposition(int item) {
	for (int i = 1; i <= 4; i++) if (hasClass(item, i)) return VERB_PREPOSITIONS + i;
	return 0;
}
static bool usedWith(int item) { return preposition(item); }
// On the map of Monkey Island, walking up to the monkey leads into the jungle until he's had enough bananas and follows Guybrush around.
static bool monkeyWaits(int who) {
	enum { MONKEY = 2, ISLAND = 2, WAITS = 200 };
	return who == MONKEY && room.num == ISLAND && isRunning(WAITS);
}
// Whether a click there would be on this person. The game looks for objects first.
static bool personAt(int who, int x, int y) {
	int there = actorFromPos(x, y);
	if (there == vars[V_EGO] && monkeyWaits(who)) return true; // the game takes this click for the monkey too if they're close enough
	return there == who && !takesThings(findObject(x, y));
}
static void findPeople() {
	enum { DOT = 4 }; // people on a map are only two pixels wide, and this gives them some space around them
	for (int i = 1; i < NUM_ACTORS; i++) {
		Actor &a = actors[i];
		RoomObj &o = people[i];
		o = RoomObj();
		if (i == vars[V_EGO] || !a.visible || a.room != room.num || a.right <= a.left) continue;
		if (hand ? !takesThings(i) : !monkeyWaits(i)) continue;
		bool seen = false; // somebody else can be in front
		for (int j = 1; j < 64 && !seen; j++)
			seen = personAt(i, a.left + (a.right - a.left) * (j % 8) / 8, a.top + (a.bottom - a.top) * (j / 8) / 8);
		if (!seen) continue;
		o.id = i;
		o.x = a.left; o.y = a.top; o.w = a.right - a.left; o.h = a.bottom - a.top + 1;
		o.walk = a.pos;
		if (monkeyWaits(i)) { o.x -= DOT; o.y -= DOT; o.w += 2 * DOT; o.h += 2 * DOT; }
	}
}
static bool selectable(int i) {
	char t[64];
	const RoomObj &o = thing(i);
	if (hand && !usedWith(hand) && !takesThings(o.id)) return false;
	if (i >= PERSON) return o.id;
	if (!o.w || !o.h || getOwner(o.id) != 15 || !objTouchable(i)) return false;
	expand(objName(o.id), t, sizeof t);
	for (char *p = t; *p; p++) if (*p != ' ') return true;
	return false;
}
// The part of an object that's in the 320 pixels the original would show.
static int middleOfScene();
static bool inView(const RoomObj &o, int *middle = 0) {
	int a = o.x, b = o.x + o.w, from = middleOfScene() - 160, to = from + 320;
	if (a < from) a = from;
	if (b > to) b = to;
	if (middle) *middle = (a + b) / 2;
	return b - a >= 8;
}
// Some objects stand for a person, but aren't in the same place as the person's picture. These are the ones with a single person.
static int personOf(int obj) {
	static const struct { u16 obj; u8 person; } pairs[] = { { 394, 11 }, { 405, 4 }, { 441, 3 }, { 489, 2 }, { 655, 5 }, { 744, 5 } };
	for (auto &p : pairs) if (p.obj == obj && actors[p.person].visible && actors[p.person].room == room.num) return p.person;
	return 0;
}
// People always get clicked on the same part of them. Their middle moves around when they swing their arms.
static int spotPerson; // who that is, or 0 if the spot is on something else
static Point chest(const Actor &a, Point feet) {
	enum { HEIGHT = 24 };
	return { feet.x, (s16)(feet.y - a.elevation - HEIGHT * a.scaley / 255) };
}
// Where the cross goes. Between ticks, it moves together with the person that it's on.
static Point crossAt() { return spotPerson ? chest(actors[spotPerson], actorShown(actors[spotPerson])) : spot; }
// Somebody who's pacing, like Otis in his cell, doesn't get the cross on them, or it would go back and forth too. They
// only stop for a moment when they turn around.
enum { STANDING_STILL = 10 }; // ticks
BIG static u8 walked[NUM_ACTORS]; // how many more ticks they count as walking for
// The middle of an object, or the closest point to it where a click isn't on something else.
static void findSpot() {
	const RoomObj &o = thing(selected);
	int person = selected >= PERSON ? (int)o.id : personOf(o.id);
	int from = middleOfScene() - 160, to = from + 320, left = o.x > from ? (int)o.x : from, right = o.x + o.w < to ? o.x + o.w : to;
	if (right <= left) { left = o.x; right = o.x + o.w; }
	int w = right - left, best = 0x7FFFFFFF;
	auto hit = [&](int x, int y) {
		if (selected >= PERSON) return personAt(o.id, x, y);
		int who = actorFromPos(x, y);
		return findObject(x, y) == o.id && !(who && vars[V_ACTOR_SCRIPTS + who]);
	};
	spot = { (s16)(left + w / 2), (s16)(o.y + o.h / 2) };
	if (person && !walked[person]) {
		Point p = chest(actors[person], actors[person].pos);
		if (hit(p.x, p.y)) { spot = p; spotPerson = person; return; }
	}
	spotPerson = 0;
	if (hit(spot.x, spot.y)) return;
	Point middle = spot;
	for (int j = 1; j < 8; j++)
		for (int i = 1; i < 8; i++) {
			int x = left + w * i / 8, y = o.y + o.h * j / 8, dx = x - middle.x, dy = y - middle.y;
			if (dx * dx + dy * dy < best && hit(x, y)) { best = dx * dx + dy * dy; spot = { (s16)x, (s16)y }; }
		}
}
static Sides findSides();
static void aim() {
	findPeople();
	if (selected && !selectable(selected)) selected = 0; // picked up, for example
	if (selected) findSpot();
	sides = findSides();
	vars[V_VIRT_MOUSE_X] = selected ? (int)spot.x : -1; // or over nothing
	vars[V_VIRT_MOUSE_Y] = selected ? (int)spot.y : -1;
	vars[V_MOUSE_X] = selected ? spot.x - (camX - 160) : 0;
	vars[V_MOUSE_Y] = vars[V_VIRT_MOUSE_Y];
	// The game only thinks of a verb when the cursor gets to something. If a door opens or closes while it's
	// selected, that has to happen again.
	int now = selected ? getState(thing(selected).id) : 0;
	if (aimedAt == selected && now != aimedState) vars[V_LAST_HOVERED] = -1;
	aimedState = now;
	aimedAt = selected;
}
// What L and R select: the next things to the left and to the right of the selected one, or of Guybrush if there isn't
// one. 0 if there aren't any. first and last are the ones at the ends of the room.
static Sides findSides() {
	Sides s = {};
	auto key = [](int i) { return thing(i).x * 256 + i; };
	auto middle = [](int i) { return (thing(i).x + thing(i).w / 2) * 256; };
	int ego = actors[vars[V_EGO]].pos.x * 256;
	for (int i = 1; i < PERSON + NUM_ACTORS; i++) {
		if (i == room.numObjs + 1) i = PERSON + 1;
		if (!inView(thing(i)) || !selectable(i)) continue;
		if (!s.first || key(i) < key(s.first)) s.first = i;
		if (!s.last || key(i) > key(s.last)) s.last = i;
		if (i == selected) continue;
		bool right = selected ? key(i) > key(selected) : middle(i) > ego;
		int &best = right ? s.right : s.left;
		int d = selected ? key(i) : middle(i), other = !best ? 0 : selected ? key(best) : middle(best);
		if (!best || (right ? d < other : d > other)) best = i;
	}
	return s;
}
static void cycle(int step) {
	prompted = false;
	findPeople();
	Sides s = findSides();
	int next = step > 0 ? s.right : s.left;
	if (!next) next = selected ? step > 0 ? s.first : s.last : step > 0 ? s.left : s.right; // around to the other end
	if (next) selected = next;
	sides = findSides();
}

// The lines of a conversation, in the order they're meant to be read in.
// When there are more insults than fit, the original has pictures of arrows to click on. Here the list moves with up and down.
enum { VERB_EARLIER = 109, VERB_LATER = 110 };
static bool offered(int id) {
	for (Verb &v : verbs) if (v.id == id && !v.saved && v.mode == 1) return true;
	return false;
}
static int collect(Verb **out, int max) {
	enum { BELOW_SCREEN = 200 }; // where the ending keeps a second copy of a line that takes up two
	int n = 0;
	for (int i = 1; i < NUM_VERBS && n < max; i++) {
		Verb &v = verbs[i];
		if (v.id && !v.saved && v.mode == 1 && !v.isImage && v.text && v.id != VERB_SENTENCE && v.id != VERB_EARLIER && v.id != VERB_LATER && v.y < BELOW_SCREEN) out[n++] = &v;
	}
	for (int i = 1; i < n; i++)
		for (int j = i; j > 0 && (out[j]->y < out[j - 1]->y || (out[j]->y == out[j - 1]->y && out[j]->x < out[j - 1]->x)); j--) {
			Verb *t = out[j]; out[j] = out[j - 1]; out[j - 1] = t;
		}
	return n;
}
static bool menuOpen() { return control() && conversation(); }
// Whether L and R would skip what's happening now.
static bool canSkip() { return canAbortCutscene() && (titleScreen() || !control() || conversation()); }
static void showHints() { hint = canSkip(); sceneEnd = lineEnd = clock + HINT_TIME; }

static Verb *findVerb(int id) {
	for (Verb &v : verbs) if (v.id == id && !v.saved && v.text) return &v;
	return 0;
}
static bool pendingVerb() { return vars[V_CUR_VERB] != vars[V_DEFAULT_VERB]; }
// "Give stairs to", for example: A chooses the other thing, and B cancels it.
static bool unfinished() { return vars[V_PREPOSITION] || (pendingVerb() && !sentenceBusy()); }
// Without anything in his hand, the only person that can be selected is the monkey on the map.
static bool leadsOut(int i) { return i < PERSON ? objLeadsOut(thing(i)) : !hand; }
static bool wayOut() { return selected && leadsOut(selected); }
// What A does with the selected thing without asking: the verb that the game suggests, or else walking
// there. The game suggests closing doors that are open, but ways out are for going through.
static int mainVerb() {
	int suggested = vars[V_SUGGESTED] ? (int)vars[V_SUGGESTED] : (int)VERB_LOOK;
	if (fullScreen() || (suggested != VERB_OPEN && wayOut())) return VERB_WALK;
	return objHasVerb(thing(selected), suggested) ? suggested : (int)VERB_WALK;
}
// What B offers: the verbs that do something with the selected thing, apart from the one that A does. The ones that
// only get an answer like "I can't move it" are left out, and so are the ones that do the same as another.
static int otherVerbs(Verb **out) {
	enum { PICK_UP = 9, CLOSE = 3, PUSH = 5, PULL = 6, ANY = 0xFF, PARROT = 18, CABLE = 603, LAST_CABLE = 606 };
	static const u8 order[MAX_LIST + 1] = { VERB_LOOK, VERB_TALK, VERB_USE, PICK_UP, VERB_OPEN, CLOSE, PUSH, PULL, VERB_GIVE, VERB_WALK };
	if (!selected || selected >= PERSON) return 0;
	const RoomObj &o = thing(selected);
	int n = 0, starts = 0, main = mainVerb(), suggested = vars[V_SUGGESTED];
	for (Verb &v : verbs) if (n < MAX_LIST && v.id >= PARROT && worldVerb(v)) out[n++] = &v;
	if (n) return n; // these replace all of the usual ones
	const u8 *seen[MAX_LIST + 2];
	if (const u8 *start = objAnswer(o, main)) seen[starts++] = start;
	for (int id : order) {
		if (id == main || (id == VERB_WALK && wayOut())) continue;
		// The game suggests the one that makes sense at the moment.
		if ((id == CLOSE && suggested == VERB_OPEN) || (id == VERB_OPEN && suggested == CLOSE)) continue;
		if (id == VERB_USE && usedWith(o.id)) continue; // it has to be picked up first
		const u8 *start = objAnswer(o, id);
		bool same = false;
		for (int i = 0; i < starts; i++) if (start && seen[i] == start) same = true;
		if (same) continue;
		// Things that have a single answer for everything, like "I'd rather not touch it". The cables only have one for looking.
		int any = o.id >= CABLE && o.id <= LAST_CABLE ? (int)VERB_LOOK : (int)PICK_UP;
		if (!start && id == any && !wayOut()) start = objAnswer(o, ANY);
		if (!start && !(id == VERB_TALK && hasClass(o.id, CLASS_TALKS))) continue;
		Verb *v = findVerb(id);
		if (!v || (id != VERB_WALK && !worldVerb(*v))) continue; // some scenes only have a few of them
		if (start) seen[starts++] = start;
		if (n < MAX_LIST) out[n++] = v;
	}
	return n;
}
int uiVerbs(u8 *out) {
	Verb *v[MAX_LIST];
	int n = otherVerbs(v);
	out[0] = selected ? mainVerb() : 0;
	for (int i = 0; i < n; i++) out[i + 1] = v[i]->id;
	return n + 1;
}
void uiRoomChanged() {
	selected = aimedAt = 0; menuPos = 0;
	sides = {};
	list = armed = tapped = click = false;
	prompted = arrived = false;
	queued = taken = 0;
	partner = talkers = walkRepeat = hidden = doing = 0;
	if (hand) dropHand = true;
	hand = todo.verb = 0;
	bag = false;
	lineSeen = clock - LINE_GAP;
	spotPerson = 0;
}
int uiSelected() { return selected ? thing(selected).id : 0; }
bool uiPaused() { return bag || menu; }
bool uiOpening() { return (bag || list || menu) && opening == BEHIND; }

static int apart(int from, int to, int left, int right) { return left > to ? left - to : from > right ? from - right : 0; }
// Whether there's less than about one Guybrush between him and this, in every direction.
static bool within(const Actor &ego, const RoomObj &o) {
	enum { WIDTH = 24, HEIGHT = 46, LEAST = 12 };
	int w = WIDTH * ego.scalex / 255, h = HEIGHT * ego.scaley / 255, reach = w > LEAST ? w : (int)LEAST;
	return apart(ego.pos.x - w / 2, ego.pos.x + w / 2, o.x, o.x + o.w) <= reach && apart(ego.pos.y - h, ego.pos.y, o.y, o.y + o.h) <= reach;
}
// Exits at the side of a room where the floor goes on past the place where he'd use them, without anything to do there. The D-pad stops him
// at that place, or he'd have to walk back to go through. Exits with something else to use past them can't be here, because that
// wouldn't be selected on its own anymore.
struct Stop { u16 obj; u8 side; };
static const Stop stops[] = { { 315, LEFT }, { 316, RIGHT }, { 307, RIGHT }, { 387, LEFT }, { 436, LEFT }, { 450, RIGHT }, { 570, LEFT },
	{ 737, LEFT }, { 789, RIGHT }, { 794, RIGHT }, { 800, RIGHT }, { 801, LEFT }, { 822, LEFT } };
// The places between which the D-pad can take him. If a scene has left him past one of them, he can't go any further from it.
struct Range {
	int from, to;
	bool leaves(Point was, Point p) const { return (p.x < from && p.x < was.x) || (p.x > to && p.x > was.x); }
};
static Range betweenStops(Actor &ego) {
	enum { BEYOND = 80 }; // if he's further past it than this, he's in another part of the room, like the other side of the archway in the town
	Range r = { -0x7FFF, 0x7FFF };
	for (int i = 1; i <= room.numObjs; i++) for (const Stop &s : stops) {
		const RoomObj &o = room.objs[i];
		if (o.id != s.obj) continue;
		int x = nearestWalkable(ego, o.walk.x, o.walk.y, 0).x;
		if (s.side == LEFT && ego.pos.x > x - BEYOND) r.from = x;
		if (s.side == RIGHT && ego.pos.x < x + BEYOND) r.to = x;
	}
	return r;
}
// What gets selected when the player hasn't chosen anything, or 0. Ways out have to be close to where he'd stand to
// use them. Other things can also be close to him, because some have that place far away from them. If there are
// several, it's the one with the closest place. Which way he's looking can make up for a small difference, because things that are next to each
// other are often used from different directions, like the front door of the SCUMM Bar and the pirate at the table.
static int nearby() {
	const int nearX = fullScreen() ? 12 : 40, nearY = fullScreen() ? 10 : 24;
	enum { SLACK = 32 }; // how far the point to walk to can be from where he can really walk
	enum { STANDING = 16 }; // the same for things that are further from him
	enum { KEEP = 6 }; // how much closer something else has to be, so the selection doesn't flicker
	enum { FACING = 12 }; // the same, if he isn't looking the way that he would to use it and the other one is
	Actor &ego = actors[vars[V_EGO]];
	if (ego.room != room.num || getBit(5 + vars[V_EGO])) return 0; // the script wants him to stay put
	int best = 0, bestDist = 0x7FFFFFFF;
	for (int i = 1; i < PERSON + NUM_ACTORS; i++) {
		if (i == room.numObjs + 1) i = PERSON + 1;
		const RoomObj &o = thing(i);
		int x = o.walk.x, y = o.walk.y;
		if (x > room.width - EDGE) x = room.width - EDGE;
		if (x < EDGE) x = EDGE;
		int dx = x - ego.pos.x, dy = y - ego.pos.y;
		bool close = !fullScreen() && within(ego, o);
		if (!close && (dx > 2 * nearX + SLACK || dx < -2 * nearX - SLACK || dy > nearY + SLACK || dy < -nearY - SLACK)) continue;
		if (!selectable(i) || !inView(o)) continue;
		bool out = leadsOut(i);
		if (out ? hand : fullScreen()) continue; // with something in his hand, A would use it on the way out
		Point w = nearestWalkable(ego, x, y, 0);
		dx = w.x - ego.pos.x; dy = w.y - ego.pos.y;
		if (out && o.dir == 0 && dx > 0) dx /= 2; // he can be further away if he's walked past it
		if (out && o.dir == 1 && dx < 0) dx /= 2;
		if (dx < 0) dx = -dx;
		if (dy < 0) dy = -dy;
		if (out ? dx > nearX || dy > nearY : !close && (dx > STANDING || dy > STANDING)) continue;
		int dist = dx > dy ? dx + dy / 2 : dy + dx / 2; // roughly
		if (i == selected) dist -= KEEP;
		if (!fullScreen() && dirToOld(ego.moving ? ego.targetFacing : ego.facing) == (o.dir & 3)) dist -= FACING;
		if (dist < bestDist) { bestDist = dist; best = i; }
	}
	return best;
}
// Does the other verb if there's only one, or else opens the list. Returns true if there's something new to draw.
static bool chooseOther() {
	Verb *v[MAX_LIST];
	int n = otherVerbs(v);
	if (n == 1) queued = v[0]->id;
	if (n < 2) return false;
	listPos = 0;
	opening = BEHIND;
	return list = true;
}

// ---- The inventory ----------------------------------------------------------
static bool canOpenBag() {
	if (titleScreen() || !control() || conversation() || comingIn) return false;
	for (Verb &v : verbs) if (v.id == VERB_USE && worldVerb(v)) return true;
	return false;
}
static void lightItem(int pos) {
	bagPos = pos;
	if (bagPos / COLUMNS < bagTop) bagTop = bagPos / COLUMNS;
	if (bagPos / COLUMNS >= bagTop + ROWS) bagTop = bagPos / COLUMNS - ROWS + 1;
	extraOpen = false;
	numExtra = extraPos = 0;
	if (!numItems) return;
	static const u8 others[MAX_EXTRA] = { VERB_OPEN, 3, 5, 6, VERB_TALK };
	const u8 *seen[MAX_EXTRA];
	for (int v : others) {
		const u8 *start = itemAnswer(items[pos], v);
		bool same = false; // as another one, like pushing and pulling most things
		for (int i = 0; i < numExtra; i++) if (start && seen[i] == start) same = true;
		if (same || !findVerb(v) || !(start || (v == VERB_TALK && hasClass(items[pos], CLASS_TALKS)))) continue;
		seen[numExtra] = start;
		extra[numExtra++] = v;
	}
}
static void openBag() {
	numItems = 0;
	for (int obj; numItems < 80 && (obj = carriedItem(numItems + 1)); numItems++) items[numItems] = obj;
	// Start at the one that just changed, or with something in his hand, at an untouched one of the same kind.
	// That's for the mugs, which have to be swapped quickly.
	int want = numToasts ? (int)toasts[0] : lastItem, at = 0;
	for (int i = 0; i < numItems; i++) if (items[i] == want) at = i;
	if (hand) for (int i = numItems - 1; i >= 0; i--) if (items[i] != hand && sameKind(items[i], hand) && !hasOwnName(items[i])) at = i;
	bag = true;
	opening = BEHIND;
	bagTop = 0;
	lightItem(at);
}
// What A does in the inventory with something in his hand. If that isn't used with anything, he takes the other one.
static bool combining() { return hand && usedWith(hand); }
static void choose(int verb, int item, int with = 0) { todo = { (u8)verb, (u16)item, (u16)with }; bag = false; }
static bool bagFrame(int pressed) {
	taken |= pressed;
	dpadOff = true;
	int item = numItems ? items[bagPos] : 0;
	lastItem = item;
	if (extraOpen) {
		if (pressed & K_A) choose(extra[extraPos], item);
		else if (pressed & (K_B | K_L)) extraOpen = false;
		else if (pressed & K_SELECT) bag = false;
		else if (pressed & K_DOWN) extraPos = (extraPos + 1) % numExtra;
		else if (pressed & K_UP) extraPos = (extraPos + numExtra - 1) % numExtra;
		else return false;
		return true;
	}
	if ((pressed & (K_SELECT | K_B)) || (!item && (pressed & K_A))) { bag = false; return true; }
	if (!item) return false;
	if (pressed & K_A) {
		if (item == hand) { hand = 0; dropHand = true; }
		else if (combining()) choose(VERB_USE, hand, item);
		else { hand = item; if (prompted && (wayOut() || !usedWith(hand))) selected = 0; }
		bag = false;
		return true;
	}
	if (pressed & K_R) { choose(VERB_LOOK, item); return true; }
	if ((pressed & K_L) && numExtra) {
		if (numExtra == 1) choose(extra[0], item);
		else { extraOpen = true; opening = BEHIND; }
		return true;
	}
	int col = bagPos % COLUMNS, to = bagPos;
	if ((pressed & K_LEFT) && col) to--;
	if ((pressed & K_RIGHT) && col < COLUMNS - 1) to++;
	if ((pressed & K_UP) && to >= COLUMNS) to -= COLUMNS;
	if ((pressed & K_DOWN) && to / COLUMNS < (numItems - 1) / COLUMNS) to += COLUMNS;
	if (to >= numItems) to = numItems - 1;
	if (to == bagPos) return false;
	lightItem(to);
	return true;
}
// Clicks on an item, wherever it is in the inventory.
static void clickItem(int obj) {
	s32 before[2] = { vars[V_ITEMS], vars[V_ITEMS + 1] };
	vars[V_ITEMS] = obj;
	vars[V_ITEMS + 1] = 0; // the script of the circus tent looks at the item after the one that was clicked
	runInputScript(AREA_VERB, VERB_ITEMS, LEFT);
	vars[V_ITEMS] = before[0];
	vars[V_ITEMS + 1] = before[1];
}
// Keeps the game's sentence up to date with what's in his hand and what's selected. Returns true if it had to change it.
static bool handSentence() {
	int verb = selected && takesThings(thing(selected).id) ? VERB_GIVE : VERB_USE;
	if (verb == VERB_USE && !usedWith(hand)) { // the game wouldn't wait for A
		if (pendingVerb()) runInputScript(AREA_VERB, vars[V_DEFAULT_VERB], LEFT);
		return false;
	}
	if (vars[V_CUR_VERB] == verb && vars[V_OBJECT] == hand && vars[V_PREPOSITION]) return false;
	runInputScript(AREA_VERB, verb, LEFT);
	clickItem(hand);
	return true;
}
static void toastTick() {
	int obj = numToasts < 8 ? changedItem() : 0;
	if (obj) {
		bool there = false;
		for (int i = 0; i < numToasts; i++) if (toasts[i] == obj) { there = true; if (!i) toastStart = clock; }
		if (!there) { if (!numToasts) toastStart = clock; toasts[numToasts++] = obj; }
	}
	if (menuOpen() || titleScreen()) toastStart = clock; // there isn't any space, so it waits
	while (numToasts && (getOwner(toasts[0]) != vars[V_EGO] || clock - toastStart > (numToasts > 1 ? SHORT_TOAST : TOAST_TIME))) {
		for (int i = 1; i < numToasts; i++) toasts[i - 1] = toasts[i];
		numToasts--;
		toastStart = clock;
	}
}

// ---- The pause menu ---------------------------------------------------------
enum { TEXT_SPEED, MUSIC_VOLUME, EFFECTS_LEVEL, VOICES_LEVEL, DIALOGUE, SOUND_MODE, LANGUAGE, SETTINGS, LAST_ROW = SETTINGS, MENU_ROWS, SLOWEST = 9 };
static int menuRow;
static bool translated() { for (int i = 0; i < LANGUAGES; i++) if (i != ENGLISH && hasLanguage(i)) return true; return false; }
static bool rowShown(int row) { return row == LANGUAGE ? translated() : hasVoices() || (row != VOICES_LEVEL && row != DIALOGUE); }
static enum { SAVE, LOAD, CONTROLS, RESTART, CHOICES } choice; // which one is lit in the last row
static bool asking; // if he really wants to restart
static bool explaining; // the page with the controls is open
static bool advising; // the page with a hint for the player is open
static int advice; // which one, or -1 if there isn't any
BIG static u8 stepsSeen[MAX_HINTS]; // the step that each one was left at
static bool canAdvise() { return pack.hints && room.num && !titleScreen(); }
static bool canSave() { return saveSlots() && room.num && !titleScreen(); }
static SaveInfo games[MAX_SLOTS];
static bool filled[MAX_SLOTS];
static void findGames() { for (int i = 0; i < MAX_SLOTS; i++) filled[i] = i < saveSlots() && saveInfo(i, games[i]); }
static bool canLoad() { for (bool f : filled) if (f) return true; return false; }
static bool canChoose(int c) { return c == SAVE ? canSave() : c == LOAD ? canLoad() : true; }

int uiHintStep() { return menu && advising && advice >= 0 ? stepsSeen[advice] + 1 : 0; }

// The screen with a picture of each saved game. It uses all of the colours, so the room can't be behind it.
static bool gallery;
static enum { CHOOSING, REPLACING, SAVING, SAVED, FAILED, WRONG_SCRIPTS, TOO_NEW, DAMAGED, BADGE, BADGE_FAILED } step, beforeBadge; // SAVING: it says so on the screen, and then it saves
static int symbol, symbolColor; // the ones that are lit in the table of badges
static constexpr int BADGE_COLUMNS = 8;
static int slot = -1; // the one that's lit
static bool picturesDrawn;
BIG static u16 menuPalette[256]; // what it was before
static void openGallery() {
	memcpy(menuPalette, palette, sizeof menuPalette);
	u32 newest = 0;
	if (slot < 0) {
		slot = 0;
		for (int i = 0; i < saveSlots(); i++) if (filled[i] && games[i].sequence > newest) { newest = games[i].sequence; slot = i; }
	}
	gallery = viewCut = true;
	picturesDrawn = false;
	step = CHOOSING;
	opening = OPEN;
}
static void leaveGallery() {
	gallery = false;
	memcpy(palette, menuPalette, sizeof menuPalette);
	paletteDirty = true;
	opening = BEHIND;
}
static int galleryColumns() { return saveSlots() > 4 ? 3 : saveSlots() > 1 ? 2 : 1; }
static u32 menuOpened, repeatAt;
static void openMenu() {
	list = armed = tapped = bag = extraOpen = hint = false;
	menu = true;
	asking = explaining = advising = false;
	opening = BEHIND;
	menuOpened = clock;
	menuRow = TEXT_SPEED;
	findGames();
	soundHold();
	menuColors(true);
}
static void closeMenu() {
	menu = false;
	saveSettings();
	toastStart += clock - menuOpened;
	soundResume();
	if (dialogue == TEXT_ONLY) muteLine();
	menuColors(false);
	showHints();
}
// Returns false if it's at the end already.
static bool changeSetting(int by) {
	enum { DOOR = 2 }; // a short sound, to hear how loud it is
	if (menuRow == SOUND_MODE) { soundSetSpeaker(!soundOnSpeaker()); return true; }
	if (menuRow == TEXT_SPEED) {
		int delay = vars[V_CHARINC] - by;
		if (delay < 0 || delay > SLOWEST) return false;
		vars[V_CHARINC] = delay;
		return true;
	}
	int kind = menuRow - MUSIC_VOLUME, volume = soundVolume(kind) + by;
	if (volume < 0 || volume > MAX_VOLUME) return false;
	soundSetVolume(kind, volume);
	if (kind == EFFECTS_VOLUME) soundStart(DOOR);
	return true;
}
// The settings that change the music have a song to try them with.
static void playExample() {
	enum { SCUMM_BAR = 101 };
	if (menuRow == MUSIC_VOLUME || menuRow == SOUND_MODE) soundStart(SCUMM_BAR);
	else soundStop(SCUMM_BAR);
	voiceExample(menuRow == VOICES_LEVEL);
}
static bool badgeFrame(int pressed) {
	if (pressed & (K_A | K_B)) {
		int badge = symbol ? symbol + symbolColor * BADGE_COLOR : 0;
		step = !(pressed & K_A) || setBadge(slot, badge) ? beforeBadge : BADGE_FAILED;
		findGames();
		picturesDrawn = false; // the table was on top of some of them
		return true;
	}
	int column = symbol % BADGE_COLUMNS, row = symbol / BADGE_COLUMNS;
	if (pressed & K_LEFT) column = (column + BADGE_COLUMNS - 1) % BADGE_COLUMNS;
	if (pressed & K_RIGHT) column = (column + 1) % BADGE_COLUMNS;
	if (pressed & (K_UP | K_DOWN)) row = !row;
	if (pressed & K_L) symbolColor = (symbolColor + BADGE_COLORS - 1) % BADGE_COLORS;
	if (pressed & K_R) symbolColor = (symbolColor + 1) % BADGE_COLORS;
	symbol = row * BADGE_COLUMNS + column;
	return true;
}
static bool galleryFrame(int pressed) {
	if (step == SAVING) {
		bool ok = uiSave(slot);
		findGames();
		openGallery();
		viewCut = false;
		step = ok ? SAVED : FAILED;
		return true;
	}
	if (!pressed) return false;
	if ((pressed & K_START) || (step == SAVED && (pressed & K_A))) { leaveGallery(); closeMenu(); return true; }
	if (step == BADGE) return badgeFrame(pressed);
	if ((pressed & K_R) && (step == SAVED || step == CHOOSING) && filled[slot]) {
		beforeBadge = step;
		step = BADGE;
		symbol = games[slot].badge % BADGE_COLOR;
		symbolColor = games[slot].badge / BADGE_COLOR;
		if (!symbol) symbol = 1;
		return true;
	}
	if (step == SAVED && !(pressed & K_B)) return false;
	if (step != CHOOSING && step != SAVED) {
		step = step == REPLACING && (pressed & K_A) ? SAVING : CHOOSING;
		return true;
	}
	if (pressed & K_B) { leaveGallery(); return true; }
	if (pressed & K_A) {
		if (choice == SAVE) step = filled[slot] ? REPLACING : SAVING;
		else if (!filled[slot]) return false;
		else if (!uiLoad(slot)) step = games[slot].fit == OTHER_SCRIPTS ? WRONG_SCRIPTS : games[slot].fit == NEWER_FORMAT ? TOO_NEW : DAMAGED;
		return true;
	}
	int columns = galleryColumns(), to = slot, last = saveSlots() - 1;
	if ((pressed & K_LEFT) && slot % columns) to--;
	if ((pressed & K_RIGHT) && slot % columns < columns - 1 && slot < last) to++;
	if ((pressed & K_UP) && slot >= columns) to -= columns;
	if ((pressed & K_DOWN) && slot + columns <= last) to += columns;
	if (to == slot) return false;
	slot = to;
	return true;
}
static bool menuFrame(int held, int pressed) {
	enum { REPEAT_AFTER = 24, REPEAT_EVERY = 6 };
	taken |= pressed;
	dpadOff = true;
	if (gallery) return galleryFrame(pressed);
	if (asking) {
		if (pressed & K_A) { closeMenu(); restartWanted = true; }
		else if (pressed & K_START) closeMenu();
		else if (!(pressed & K_B)) return false;
		asking = false;
		return true;
	}
	if (explaining) {
		if (pressed & K_START) closeMenu();
		else if (!(pressed & (K_A | K_B))) return false;
		explaining = false;
		return true;
	}
	if (advising) {
		if (pressed & (K_START | K_B | K_SELECT)) {
			if (pressed & K_START) closeMenu();
			advising = false;
			return true;
		}
		if (advice < 0) return false;
		u8 &step = stepsSeen[advice];
		if ((pressed & K_RIGHT) && step + 1 < hintSteps(advice)) step++;
		else if ((pressed & K_LEFT) && step) step--;
		else return false;
		return true;
	}
	if (pressed & (K_START | K_B)) { closeMenu(); return true; }
	if ((pressed & K_SELECT) && canAdvise()) {
		advising = true;
		advice = findHint();
		return true;
	}
	if (pressed & (K_DOWN | K_UP)) {
		do menuRow = (menuRow + (pressed & K_DOWN ? 1 : MENU_ROWS - 1)) % MENU_ROWS; while (!rowShown(menuRow));
		if (menuRow == LAST_ROW) choice = canSave() ? SAVE : canLoad() ? LOAD : CONTROLS;
	} else if (menuRow == LAST_ROW) {
		if (pressed & K_A) {
			if (choice == RESTART) asking = true;
			else if (choice == CONTROLS) explaining = true;
			else openGallery();
			return true;
		}
		if (!(pressed & (K_LEFT | K_RIGHT))) return false;
		int by = pressed & K_RIGHT ? 1 : -1, to = choice + by;
		while (to >= 0 && to < CHOICES && !canChoose(to)) to += by;
		if (to < 0 || to >= CHOICES) return false;
		choice = (decltype(choice))to;
		return true;
	}
	else if (menuRow == DIALOGUE) {
		int to = pressed & K_A ? (dialogue + 1) % DIALOGUES : dialogue + !!(pressed & K_RIGHT) - !!(pressed & K_LEFT);
		if (to == dialogue || to < 0 || to >= DIALOGUES) return false;
		dialogue = to;
		return true;
	}
	else if (menuRow == LANGUAGE) {
		int by = pressed & (K_RIGHT | K_A) ? 1 : pressed & K_LEFT ? -1 : 0, to = language;
		if (!by) return false;
		do to += by; while (to >= 0 && to < LANGUAGES && !hasLanguage(to));
		if (to == LANGUAGES && (pressed & K_A)) to = ENGLISH;
		if (to < 0 || to == LANGUAGES) return false;
		language = to;
		return true;
	}
	else if (menuRow == SOUND_MODE) return (pressed & (K_LEFT | K_RIGHT | K_A)) && changeSetting(1);
	else {
		int ways = held & (K_LEFT | K_RIGHT);
		if (pressed & ways) repeatAt = clock + REPEAT_AFTER;
		else if (ways && (s32)(clock - repeatAt) >= 0) repeatAt = clock + REPEAT_EVERY;
		else return false;
		if (!changeSetting(ways == K_RIGHT ? 1 : -1)) return false;
		if (menuRow == VOICES_LEVEL) voiceExample(true);
		return true;
	}
	playExample();
	return true;
}

enum { RESET = K_A | K_B | K_SELECT | K_START }; // restarts most GBA games
bool uiFrame(int held, u32 now) {
	int pressed = held & ~lastHeld;
	lastHeld = held;
	clock = now;
	if ((held & RESET) == RESET) { restartWanted = true; return false; }
	if (menu) return menuFrame(held, pressed);
	if ((pressed & K_START) && (room.num || speech.shown || numSigns)) { // not while a room loads
		taken |= pressed;
		openMenu();
		return true;
	}
	if ((pressed & SKIP) && (held & SKIP) == SKIP && canSkip()) {
		taken |= pressed;
		hint = false;
		sceneEnd = lineEnd = clock;
		abortCutscene();
	}
	if (titleScreen() || !control() || reading() || conversation()) {
		bool was = list || bag;
		list = armed = tapped = bag = false;
		return was;
	}
	if (bag) return bagFrame(pressed);
	if ((pressed & K_SELECT) && canOpenBag()) {
		list = armed = tapped = false;
		taken |= pressed;
		openBag();
		return true;
	}
	if (list) {
		Verb *v[MAX_LIST];
		int n = otherVerbs(v);
		if (listPos >= n) { list = false; return true; } // it isn't there anymore, or it has changed
		if (pressed & (K_A | K_B)) {
			if (!(pressed & K_B)) queued = v[listPos]->id;
			taken |= pressed & (K_A | K_B);
			list = false;
			dpadOff = true;
			return true;
		}
		if (pressed & K_DOWN) listPos = (listPos + 1) % n;
		else if (pressed & K_UP) listPos = (listPos + n - 1) % n;
		else return false;
		return true;
	}
	// Not while a verb is on its way to the selected thing, or it would be done to the next one.
	if ((pressed & (K_L | K_R)) && !queued && !click) {
		if (pressed & K_R) cycle(1);
		if (pressed & K_L) cycle(-1);
		if (selected) findSpot();
		armed = tapped = false;
		return true;
	}
	if ((pressed & K_A) && !selected && hand && !usedWith(hand)) {
		taken |= K_A;
		choose(VERB_USE, hand);
		return true;
	}
	if ((pressed & K_A) && selected) { tapped = true; armed = false; taken |= K_A; }
	else if ((pressed & K_B) && selected && !skippable() && !justSkipped() && !hand && !fullScreen() && !unfinished()) { armed = true; taken |= K_B; }
	if ((tapped || armed) && !wayOut()) prompted = false; // it stays selected when he's done with it
	if (!armed || aimedAt != selected) return false; // the scripts haven't suggested anything yet
	armed = false;
	return chooseOther();
}

// The middle of the people in a group, who are bits, and how far apart the ones at the ends are.
struct Span { int middle, width, people; };
static Span spanOf(int group, bool before) {
	int left = 0, right = 0, people = 0;
	for (int i = 1; i < NUM_ACTORS; i++) {
		const Actor &a = actors[i];
		if (!(group >> i & 1) || !a.visible || a.room != room.num) continue;
		int x = before ? actorFrom(a).x : a.pos.x;
		if (!people || x < left) left = x;
		if (!people || x > right) right = x;
		people++;
	}
	return { (left + right) / 2, right - left, people };
}
// Whether they can all be on the screen at once.
static bool fit(int group) { return spanOf(group, false).width < FIT; }
// The view stops showing who he was talking with once the player sends him somewhere, unless they're still talking.
static void leavePartner() {
	if (!speech.shown || vars[V_TALK_ACTOR] != partner) partner = 0;
}

void uiTick(int held, int pressed) {
	pressed &= ~taken;
	taken = 0;
	if (!(held & DPAD)) dpadOff = false;
	if (!arrived) {
		arrived = true;
		comingIn = room.num == DOCK;
	}
	if (comingIn && (!actors[vars[V_EGO]].moving || !behindCliff(actors[vars[V_EGO]].pos))) comingIn = false;
	for (int i = 1; i < NUM_ACTORS; i++) walked[i] = actors[i].moving ? (int)STANDING_STILL : walked[i] ? walked[i] - 1 : 0;
	int who = vars[V_TALK_ACTOR];
	if (who > 0 && who < NUM_ACTORS && speech.shown) {
		speaker = who;
		if (who != vars[V_EGO]) {
			if (!partner) talkers = 0;
			int group = talkers | 1 << who;
			if (!fit(group)) group = 1 << who | (partner ? 1 << partner : 0); // only the last two
			talkers = fit(group) ? group : 1 << who;
			partner = who;
		}
		quiet = 0;
	} else if (!conversation() && ++quiet > 20) partner = 0;
	if (hint && (s32)(clock - sceneEnd) >= 0) hint = false;
	toastTick();
	if ((pressed & K_B) && skippable()) { skipLine(); lineSkipped = clock; return; }
	if (justSkipped()) pressed &= ~K_B;
	if (pressed && !menuOpen() && (canSkip() || skippable())) showHints();
	if (titleScreen()) return;
	bool busy = !control() || reading() || conversation() || comingIn || list || armed || tapped || queued || click || (hand && !usedWith(hand)) || sentenceBusy();
	if (!busy && (!selected || prompted)) {
		selected = pendingVerb() && !hand && !dropHand ? 0 : nearby();
		prompted = selected;
	}
	bool aimedNow = aimedAt == selected; // or else the scripts haven't seen it yet
	aim();
	if (hand && getOwner(hand) != vars[V_EGO]) hand = 0; // it's gone, like the mugs that melt
	if (!control()) { menuPos = 0; queued = todo.verb = 0; click = false; return; }
	if (reading()) {
		if (pressed & (K_A | K_B)) runInputScript(AREA_SCENE, 0, LEFT);
		return;
	}
	if (comingIn) return;
	Actor &ego = actors[vars[V_EGO]];
	hidden = behindCliff(ego.pos) && !ego.moving && !sentenceBusy() ? hidden + 1 : 0;
	if (hidden > 2) {
		hidden = 0;
		comingIn = true;
		actorStartWalk(ego, OUT.x, OUT.y, -1);
		return;
	}

	if (menuOpen()) {
		Verb *v[16];
		int n = collect(v, 16);
		if (!n) return;
		if (menuPos >= n) menuPos = 0;
		if ((pressed & K_DOWN) && menuPos == n - 1 && offered(VERB_LATER)) { runInputScript(AREA_VERB, VERB_LATER, LEFT); return; }
		if ((pressed & K_UP) && !menuPos && offered(VERB_EARLIER)) { runInputScript(AREA_VERB, VERB_EARLIER, LEFT); return; }
		if (pressed & K_DOWN) menuPos = (menuPos + 1) % n;
		if (pressed & K_UP) menuPos = (menuPos + n - 1) % n;
		if (pressed & K_A) {
			int id = v[menuPos]->id;
			vars[V_MOUSE_Y] = v[menuPos]->y; // some scripts use this to tell which line it was
			menuPos = 0;
			runInputScript(AREA_VERB, id, LEFT);
		}
		return;
	}

	if (dropHand && !sentenceBusy()) {
		dropHand = false;
		if (pendingVerb() && !hand) runInputScript(AREA_VERB, vars[V_DEFAULT_VERB], LEFT);
	}
	if (todo.verb) {
		stopInput();
		runInputScript(AREA_VERB, todo.verb, LEFT);
		clickItem(todo.item);
		if (todo.with) clickItem(todo.with);
		if (todo.verb == VERB_USE) hand = 0;
		todo.verb = 0;
		doing = 0;
		return;
	}
	if (hand && !sentenceBusy() && handSentence()) return; // the scripts have to see it before the next click
	if (click) {
		click = false;
		runInputScript(AREA_SCENE, 0, LEFT);
		// Some verbs don't work on everything, and then the game would keep waiting for something else.
		if (!sentenceBusy() && pendingVerb() && !vars[V_PREPOSITION]) runInputScript(AREA_VERB, vars[V_DEFAULT_VERB], LEFT);
		return;
	}
	if (pressed & K_B) {
		tapped = false;
		if (list || dpadOff) return;
		if (fullScreen()) { selected = 0; return; }
		if (hand) { hand = 0; dropHand = true; return; }
		if (unfinished()) { runInputScript(AREA_VERB, vars[V_DEFAULT_VERB], LEFT); return; }
	}
	if (queued) {
		stopInput(); // it would forget the new verb when it ends
		runInputScript(AREA_VERB, queued, LEFT);
		queued = 0;
		doing = selected;
		doingVerb = vars[V_CUR_VERB];
		click = selected; // on the next tick, because the scripts have to see what's under the cursor first
		return;
	}
	if (tapped && selected && aimedNow) {
		tapped = false;
		if (sentenceBusy() && doing == selected) return; // he's on it
		doing = selected;
		leavePartner();
		doingVerb = pendingVerb() ? 0 : mainVerb();
		hand = 0;
		if (pendingVerb()) runInputScript(AREA_SCENE, 0, LEFT);
		else if (mainVerb() != VERB_WALK) runInputScript(AREA_SCENE, 0, RIGHT);
		else if (selected >= PERSON || findObject(spot.x, spot.y) == thing(selected).id) runInputScript(AREA_SCENE, 0, LEFT);
		else walkTo(thing(selected).id); // there's something in front of all of it
		return;
	}
	if (!selected) tapped = false;
	if (list || dpadOff) return;
	int dx = !!(held & K_RIGHT) - !!(held & K_LEFT), dy = !!(held & K_DOWN) - !!(held & K_UP);
	if (dx || dy) {
		if (getBit(5 + vars[V_EGO])) return; // the script wants him to stay put
		crossing = crossing && isRunning(CLICK_SCRIPT);
		if (crossing) return;
		Point edge;
		if (edgeAhead(ego, dx, dy, edge)) {
			vars[V_VIRT_MOUSE_X] = edge.x;
			vars[V_VIRT_MOUSE_Y] = edge.y;
			stopInput();
			runInputScript(AREA_SCENE, 0, LEFT);
			crossing = true;
			walkRepeat = 0;
			return;
		}
		// Walkboxes carry on past the picture, for walking out of it. In the town, they also do past the
		// part of it that the camera is allowed to show.
		int from = vars[V_CAM_MIN] - 160, to = vars[V_CAM_MAX] + 160;
		if (from < 0) from = 0;
		if (to > room.width || to <= from) to = room.width;
		from += from ? (int)CAMERA_EDGE : (int)EDGE;
		to -= to < room.width ? (int)CAMERA_EDGE : (int)EDGE;
		Range range = betweenStops(ego);
		if (from < range.from) from = range.from;
		if (to > range.to) to = range.to;
		int tx = ego.pos.x + dx * 24;
		if (dx > 0 && tx > to) tx = ego.pos.x > to ? (int)ego.pos.x : to;
		if (dx < 0 && tx < from) tx = ego.pos.x < from ? (int)ego.pos.x : from;
		Point p;
		if (!pathStep(ego, dx, dy, p)) p = nearestWalkable(ego, tx, ego.pos.y + dy * 12, 0);
		// The closest place can still be past a stop, if the floor ends at an angle. Then he only goes as far up or down as he can without that.
		for (int far = 10; range.leaves(ego.pos, p); far -= 2) p = far ? nearestWalkable(ego, tx, ego.pos.y + dy * far, 0) : ego.pos;
		if (behindCliff(p)) p = OUT;
		if (p.x > PLANK_X && birdFlying()) return;
		// If there's nowhere to go, he carries on with whatever he's doing, or turns that way.
		if (p.x == ego.pos.x && p.y == ego.pos.y) {
			int dir = dy ? (dy > 0 ? 180 : 0) : dx > 0 ? 90 : 270;
			if (ego.moving || sentenceBusy() || isRunning(CLICK_SCRIPT) || dirToOld(ego.facing) == dirToOld(dir)) return;
			if (selected && !(hand && !usedWith(hand))) prompted = true;
			actorTurn(ego, dir);
			return;
		}
		// The notice about the poodles waits for a click, and the original can't be walked around without any.
		if (numSigns && vars[V_VERB_SCRIPT] != WORLD_VERB_SCRIPT) {
			vars[V_VIRT_MOUSE_X] = ego.pos.x;
			vars[V_VIRT_MOUSE_Y] = ego.pos.y;
			runInputScript(AREA_SCENE, 0, LEFT);
		}
		stopInput();
		if (selected && !prompted) {
			if (hand && !usedWith(hand)) selected = 0; // or A wouldn't use it on its own anymore
			else prompted = true; // until something else is closer
		}
		walkRepeat = 2;
		leavePartner();
		actorStartWalk(ego, p.x, p.y, -1);
	} else if (walkRepeat && !--walkRepeat && ego.moving && !sentenceBusy()) {
		actorAnimate(ego, 252);
	}
}

// ---- The view ---------------------------------------------------------------
// The game's camera shows 320 pixels, and the screen only has space for 240 of them, so the view has to choose. While the player is
// in control, it follows Guybrush and ignores that camera. Some rooms make it jump between two halves, which would leave him out of
// the picture. When a scene moves the camera somewhere, the view stays inside of what it shows.
//
// It moves together with the people that it's following, so they stay still on the screen while the room goes by. When it has to go to
// something else, like the next person who speaks, how far away it is from there goes down to zero on its own, whether or not
// that's moving too.
struct Track {
	int from, to;   // where it's supposed to be at the start and at the end of this tick
	int away;       // how far it still is from there, in 256ths of a pixel
	int speed;      // how quickly that changes, per 60th of a second
	int time;       // how many of those there are in the tick
	void aim(int start, int end, int ticks) {
		if (start != to) { // it's following something else now
			away += (to - start) * 256;
			speed += (to - from) * 256 / time - (end - start) * 256 / ticks;
		}
		from = start; to = end; time = ticks;
	}
	void snap(int at) { *this = { at, at, 0, 0, 1 }; }
	// It gets up to speed in a few frames and then slows down gently, and it can turn around smoothly if what it's going to changes before it gets there.
	void approach(int frames) {
		enum { SPEED_UP = 256, SLOW_DOWN = 56 };
		while (away && frames--) {
			int dir = away > 0 ? -1 : 1, left = -away * dir, fast = speed * dir;
			// Whether there's enough space to stop after moving at this speed.
			auto fits = [&](int v) { return v <= 0 || v * v + v * SLOW_DOWN <= 2 * SLOW_DOWN * left; };
			if (fits(fast + SPEED_UP)) fast += SPEED_UP;
			else if (!fits(fast)) fast -= SLOW_DOWN;
			if (fast >= 0 && fast < SLOW_DOWN) fast = SLOW_DOWN;
			if (fast >= left && fast <= 3 * SLOW_DOWN) { away = 0; break; } // any faster, and it goes past and comes back
			away += fast * dir;
			speed = fast * dir;
		}
		if (!away) speed = 0;
	}
	int at(int part) const { return from + glide(to - from, part) + (away >> 8); }
};
static Track across, down;
static u32 viewTime;
static bool roaming; // it doesn't have to stay inside of what the game's camera shows

// The fortune teller's house and the maze with the lava change what's in one half while the camera shows the other one.
static bool inHalves() { return room.num == 29 || room.num == 39; }
// The middle of the 320 pixels where things can be selected.
static int middleOfScene() {
	const Actor &ego = actors[vars[V_EGO]];
	if (inHalves() || !control() || ego.room != room.num || room.width <= 320) return camX;
	int from = vars[V_CAM_MIN] < 160 ? 160 : vars[V_CAM_MIN], to = vars[V_CAM_MAX] > room.width - 160 ? room.width - 160 : vars[V_CAM_MAX], x = ego.pos.x;
	return x > to ? to : x < from ? from : x;
}
// What the view is following. This is only decided once per tick. If it were different at the two ends of the tick, going from one thing to
// the other would look like somebody walking very quickly, and it wouldn't slow down on the way.
// atX and atY are for things, if person is 0. group is for several people who are talking, as bits.
struct Focus { enum { EGO, BOTH, OTHER, GROUP } x, y; int person, atX, atY, group; };
static Focus chooseFocus() {
	Focus f = { Focus::EGO, Focus::EGO, 0, 0, 0, 0 };
	const Actor &ego = actors[vars[V_EGO]];
	bool there = false;
	if (partner && actors[partner].room == room.num) { f.person = partner; f.atX = actors[partner].pos.x; there = true; }
	else if (selected && !prompted && control()) { inView(thing(selected), &f.atX); there = true; }
	// When people take turns to speak and fit together, the view stays between them instead of going from one to the other.
	int group = partner && fit(talkers) && spanOf(talkers, false).people > 1 ? talkers : 0;
	int everybody = group | (ego.visible && ego.room == room.num) << vars[V_EGO];
	if (group && fit(everybody)) group = everybody;
	else if (speaker == vars[V_EGO]) group = 0;
	if (group) {
		f.x = Focus::GROUP;
		f.group = group;
	} else if (there) {
		// Show both if they fit, or else whoever spoke last.
		int d = f.atX - (ego.room == room.num ? (int)ego.pos.x : camX);
		if (d > -FIT && d < FIT) f.x = Focus::BOTH;
		else if (!partner || speaker != vars[V_EGO]) f.x = Focus::OTHER;
	}
	if (selected && !prompted && control()) {
		f.atY = thing(selected).y + thing(selected).h / 2;
		int d = f.atY - ego.pos.y;
		f.y = d > -120 && d < 120 ? Focus::BOTH : Focus::OTHER;
	}
	return f;
}
// The close-ups are 320 pixels wide, and some faces are too far to one side to be cut the same on both. This is where the
// left edge of the view goes in each room, and -1 is for the other rooms.
static int closeUpX() {
	switch (room.num) {
	case 23: return 24;
	case 62: return 72;
	case 76: return 60;
	case 79: return 16;
	case 81: return 72;
	case 82: return 80; // Cobb
	default: return -1;
	}
}
// Where the left edge of the view should be, either now or before the last tick's walking.
static int wantedX(const Focus &f, bool before) {
	enum { MARGIN = 24 }; // what has to be seen on each side of Guybrush while the player controls him
	auto place = [&](const Actor &a) { return before ? actorFrom(a).x : a.pos.x; };
	int max = room.width - SCREEN_W, camera = before ? camFrom : camX;
	if (max <= 0) return 0;
	const Actor &ego = actors[vars[V_EGO]];
	bool here = ego.room == room.num;
	int focus = here ? place(ego) : camera, other = f.person ? place(actors[f.person]) : f.atX;
	if (f.x == Focus::BOTH) focus = (focus + other) / 2;
	if (f.x == Focus::OTHER) focus = other;
	if (f.x == Focus::GROUP) focus = spanOf(f.group, before).middle;
	// If the camera is on its way somewhere, the view can be there already. Otherwise it would be pushed away and then come back.
	bool ahead = !inHalves();
	int want = focus - SCREEN_W / 2, from = (ahead && camDest < camera ? camDest : camera) - 160, to = (ahead && camDest > camera ? camDest : camera) + 160 - SCREEN_W;
	if (roaming) { from = vars[V_CAM_MIN] - 160; to = vars[V_CAM_MAX] + 160 - SCREEN_W; }
	if (want < from) want = from;
	if (want > to) want = to;
	if (here && control() && f.x == Focus::EGO) {
		if (want > place(ego) - MARGIN) want = place(ego) - MARGIN;
		if (want < place(ego) + MARGIN - SCREEN_W) want = place(ego) + MARGIN - SCREEN_W;
	}
	return want < 0 ? 0 : want > max ? max : want;
}
static int wantedY(const Focus &f, bool before) {
	int max = fullScreen() && !squeezed() ? room.height - SCREEN_H : 0, y = (before ? actorFrom(actors[vars[V_EGO]]) : actors[vars[V_EGO]].pos).y;
	if (max <= 0) return 0;
	int want = (f.y == Focus::EGO ? y : f.y == Focus::BOTH ? (y + f.atY) / 2 : f.atY) - SCREEN_H / 2;
	return want < 0 ? 0 : want > max ? max : want;
}
// The shopkeeper walks to the Sword Master's house on his own, and the player has to see where he leaves each room. The script starts him
// where he can be seen in the camera's 320 pixels, which can be off the side of the view. This moves it as little as possible to have him in the
// picture until he leaves the camera's. Then it stays there until Guybrush has caught up, or it would go back to him and then forward again.
enum { SHOPKEEPER = 11, CHASE = 67 };
static bool chasing() {
	const Actor &a = actors[SHOPKEEPER];
	return isRunning(CHASE) && a.room == room.num && a.pos.x > camX - 160 && a.pos.x < camX + 160 && !conversation();
}
static int chaseX(int x, bool before) {
	enum { AROUND = 60 }; // what has to be seen on each side of him
	int him = before ? actorFrom(actors[SHOPKEEPER]).x : actors[SHOPKEEPER].pos.x, from = camX - 160, to = camX + 160 - SCREEN_W;
	if (x > him - AROUND) x = him - AROUND;
	if (x < him + AROUND - SCREEN_W) x = him + AROUND - SCREEN_W;
	return x < from ? from : x > to ? to : x;
}
// Whether the view should still stay at x, when Guybrush would like it to be at want. side is where that was when it started to wait.
static bool waitHere(int x, int want, int side) {
	const Actor &ego = actors[vars[V_EGO]];
	int walked = ego.pos.x - actorFrom(ego).x;
	bool seen = ego.pos.x > x && ego.pos.x < x + SCREEN_W;
	return (want - x) * side > 0 && (seen || walked * side < 0);
}
void uiAimView(bool snap) {
	if (snap) actorsStop();
	if (titleScreen()) {
		// Once the title appears, move down a little to make space for the credits under it.
		bool logo = camX > 320;
		int x = logo ? LOGO_X : 34, y = logo || (getState(TITLE_OBJ) & 15) ? 20 : 0;
		if (snap && viewX != x) viewCut = true;
		across.snap(x);
		if (snap) down.snap(y);
		else down.snap(down.to + (y > down.to) - (y < down.to));
	} else if (!room.num) { across.snap(0); down.snap(0); }
	else if (closeUpX() >= 0) { across.snap(closeUpX()); down.snap(0); }
	else if (partName()) { across.snap((room.width - SCREEN_W) / 2); down.snap((room.height - SCREEN_H) / 2); }
	else {
		// Some scenes have several cutscenes in a row, so wait a little before moving away from the camera, unless he's walking.
		enum { PAUSE = 5 };
		static int calm, goal; // goal: where the camera was going when the player was last in control
		const Actor &ego = actors[vars[V_EGO]];
		bool free = control() && !reading() && !conversation() && !inHalves();
		calm = free ? calm + 1 : 0;
		if (free) { roaming = roaming || snap || calm > PAUSE || actorFrom(ego).x != ego.pos.x; goal = camDest; }
		else if (snap || inHalves() || (camDest != goal && camFollow != vars[V_EGO])) roaming = false;
		Focus focus = chooseFocus();
		// Using something can take control away for a moment. The view keeps showing it, unless he walks off or the camera moves.
		static Focus kept;
		static Point stood;
		if (control()) { kept = focus; stood = ego.pos; }
		else if (roaming && !kept.person && !focus.person && !kept.group && !focus.group && ego.pos.x == stood.x && ego.pos.y == stood.y) focus = kept;
		static int stay = -1, side; // where the view waits for Guybrush after the shopkeeper has left, or -1
		int was = wantedX(focus, true), want = wantedX(focus, false);
		if (snap) stay = -1;
		if (chasing()) {
			int away = want;
			was = chaseX(was, true);
			want = stay = chaseX(want, false);
			side = away > stay ? 1 : -1;
		} else if (stay >= 0) {
			bool shown = stay >= camX - 160 && stay <= camX + 160 - SCREEN_W; // by the game's camera
			if ((control() || shown) && focus.x == Focus::EGO && waitHere(stay, want, side)) was = want = stay;
			else stay = -1;
		}
		if (snap) { calm = PAUSE; camFrom = camX; across.snap(want); down.snap(wantedY(focus, false)); }
		else {
			int time = engineFrameDelay();
			across.aim(was, want, time);
			down.aim(wantedY(focus, true), wantedY(focus, false), time);
		}
	}
	uiMoveView(WHOLE_TICK, clock);
}
bool uiMoveView(int part, u32 now) {
	enum { MAX_FRAMES = 12 };
	if (menu) return false;
	int frames = now - viewTime > MAX_FRAMES ? (int)MAX_FRAMES : (int)(now - viewTime), oldX = viewX, oldY = viewY;
	viewTime = now;
	across.approach(frames);
	down.approach(frames);
	int maxX = room.width > SCREEN_W ? room.width - SCREEN_W : 0, maxY = room.height > SCREEN_H ? room.height - SCREEN_H : 0;
	int x = across.at(part), y = down.at(part);
	viewX = x < 0 ? 0 : x > maxX ? maxX : x;
	viewY = y < 0 ? 0 : y > maxY ? maxY : y;
	bool moved = actorsGlide(part, across.away ? -SCREEN_W : viewX + SCREEN_W / 2);
	return moved || viewX != oldX || viewY != oldY;
}

// A picture of a button with its name, for saying what it does.
static constexpr int KEY_H = TINY_H + 4, KEY_COLOR = 15, LABEL_COLOR = 7, KEY_GAP = 9; // the space between two of them
static int keyWidth(const char *name) { return tinyWidth(name) + 6; }
static void drawKey(int x, int y, const char *name, int color = KEY_COLOR) {
	int w = keyWidth(name);
	fillRect(x + 2, y, w - 4, KEY_H, color);
	fillRect(x + 1, y + 1, w - 2, KEY_H - 2, color);
	fillRect(x, y + 2, w, KEY_H - 4, color);
	drawTiny(x + 3, y + 2, name, 0);
}
static void drawKeyOutlined(int x, int y, const char *name) {
	int w = keyWidth(name);
	fillRect(x + 1, y - 1, w - 2, KEY_H + 2, 0); // the same shape, a pixel larger on each side
	fillRect(x, y, w, KEY_H, 0);
	fillRect(x - 1, y + 1, w + 2, KEY_H - 2, 0);
	drawKey(x, y, name);
}
// One of those, and what it does. Returns where the next one goes.
static int drawButton(int x, int y, const char *button, const char *what, bool measure = false, int color = KEY_COLOR, int whatColor = LABEL_COLOR) {
	int w = keyWidth(button) + 3, end = x + w + tinyWidth(what) + KEY_GAP;
	if (measure) return end;
	drawKey(x, y, button, color);
	drawTiny(x + w, y + 2, what, whatColor);
	return end;
}
static constexpr int LIST_LINE = 11, OTHER_H = KEY_H + 6;
static int barTop, listTop; // where they start
static bool barFree; // nothing is written in it
static const Words MORE = { "More", "Altro" }, BACK = { "Back", "Indietro" }, CLOSE = { "Close", "Chiudi" }, CHOOSE = { "Choose", "Scegli" }, PUT_BACK = { "Put back", "Riponi" },
	SAVE_NAME = { "Save", "Salva" }, LOAD_NAME = { "Load", "Carica" }, CONTROLS_NAME = { "Controls", "Comandi" }, RESTART_NAME = { "Restart", "Ricomincia" }, HINT_NAME = { "Hint", "Aiuto" }, NOTHING = {};
// What B does, in the left corner above the bar. The list of verbs opens in the same place.
static void drawOther(const char *what) {
	enum { LEFT_SIDE = 3 };
	int top = barTop - OTHER_H + 3;
	drawKeyOutlined(LEFT_SIDE, top, "B");
	drawTinyOutlined(LEFT_SIDE + keyWidth("B") + 3, top + 2, what, KEY_COLOR);
}
static void drawBar() {
	bool whole = fullScreen() || (!room.num && numSigns); // the credits use all of the screen too
	barTop = listTop = SCREEN_H - (whole ? 0 : BAR_H);
	barFree = false;
	if (whole) return;
	clearRows(SCREEN_H - BAR_H, SCREEN_H);
	barFree = true;
	if (conversation()) return;
	// Cutscenes can write sentences too, like the fight in the governor's mansion.
	if (!control() && !pendingVerb() && !vars[V_OBJECT]) return;
	Verb *v = findVerb(VERB_SENTENCE), *action = 0;
	if (!v || v->mode != 1) return;
	barFree = false;
	char t[160];
	// The game's sentence says "Walk to" until a verb is chosen, so say what A does instead. While he's
	// busy with something, it's the game's sentence, unless something else has been selected.
	Verb *others[MAX_LIST];
	bool ready = control() && !pendingVerb(), busy = sentenceBusy(), pressA = false;
	int object = selected ? thing(selected).id : 0;
	if (list) {
		int n = otherVerbs(others);
		if (listPos < n) action = others[listPos];
		pressA = action;
		listTop -= n * LIST_LINE + 2;
	} else if (hand && ready && !busy) {
		action = findVerb(VERB_USE);
		object = hand;
		pressA = !selected && !usedWith(hand);
	} else if (selected && ready && aimedAt == selected && !(busy && doing == selected)) {
		action = findVerb(mainVerb());
		pressA = true;
	} else if (ready && !busy) return; // A doesn't do anything
	else if (selected && ready && doingVerb) action = findVerb(doingVerb); // the game has gone back to "Walk to"
	else pressA = selected && control() && !busy;
	if (action) {
		expand(action->text, t, 32);
		if (object) {
			strcat(t, " ");
			expand(objName(object), t + strlen(t), 64);
		}
	} else expand(v->text, t, sizeof t);
	// The original lights it up from the click until he's done. Its scripts dim ours too soon, because they get
	// the click before the sentence has started.
	Verb *use = findVerb(VERB_USE);
	int color = use && control() && busy && !pressA && !list ? use->hicolor : v->color;
	int icon = pressA ? keyWidth("A") + 4 : 0, y = SCREEN_H - BAR_H + 4, x = (SCREEN_W + icon) / 2;
	int extra = (wrapText(t, v->charset, SCREEN_W - 4 - icon) - 1) * fontHeight(v->charset);
	if (extra) fillRect(0, y - 4 - extra, SCREEN_W, extra, 0);
	barTop -= extra;
	listTop -= extra;
	drawText(x, y - extra, t, v->charset, color, true);
	if (pressA) drawKey(x - textWidth(t, v->charset) / 2 - icon, y - extra - 1, "A");
	if (!pressA || !action || list || hand || skippable()) return;
	int n = otherVerbs(others);
	if (!n) return;
	char other[32];
	drawOther(n == 1 ? expand(others[0]->text, other, sizeof other) : MORE);
}
static void dot(int x, int y, int color) {
	if (x >= 0 && x < SCREEN_W && y >= 0 && y < SCREEN_H - (fullScreen() ? 0 : BAR_H)) putPixel(canvas + y * SCREEN_W + x, color);
}
// Points left, right, down or up, like RoomObj::dir, and moves back and forth a little.
enum { ARROW_BORDER = 8 }; // between its middle and the sides of the screen
static void drawArrowAt(int x, int y, int dir) {
	enum { WHITE = 15, LONG = 11 };
	// How far the arrow goes on each side of its middle, from the tail to the tip.
	static const s8 half[LONG] = { 2, 2, 2, 2, 2, 6, 5, 4, 3, 2, 0 };
	static const s8 sway[4] = { 0, 1, 2, 1 };
	int step = sway[clock / 12 & 3];
	auto put = [&](int along, int across, int color) {
		along += step - LONG / 2 - 1;
		if (dir == 0) dot(x - along, y + across, color);
		else if (dir == 1) dot(x + along, y + across, color);
		else dot(x + across, dir == 2 ? y + along : y - along, color);
	};
	auto width = [&](int i) { return i < 0 || i >= LONG ? -1 : (int)half[i]; };
	for (int i = -1; i <= LONG; i++) {
		// The black outline goes one pixel further than the arrow in each direction.
		int white = width(i), black = white < 0 ? -1 : white + 1;
		if (width(i - 1) > black) black = width(i - 1);
		if (width(i + 1) > black) black = width(i + 1);
		for (int j = -black; j <= black; j++) put(i, j, j >= -white && j <= white ? (int)WHITE : 0);
	}
}
// Which way he goes at a way out.
static void drawArrow(int dir) {
	enum { BORDER = ARROW_BORDER };
	const RoomObj &o = thing(selected);
	const Actor &ego = actors[vars[V_EGO]];
	int bottom = SCREEN_H - (fullScreen() ? 0 : BAR_H), x = spot.x - viewX, y = spot.y - viewY;
	if (fullScreen()) { dir = 2; y = o.y - viewY - BORDER; } // places on a map: point at them from above
	else if (dir == 3) y = o.y - viewY + BORDER;
	else if (dir == 2) y = o.y + o.h - viewY - BORDER;
	else {
		int body = actorShown(ego).x - viewX, clear = 24; // next to him instead of on top of him
		if (dir == 0 && x > body - clear) x = body - clear;
		if (dir == 1 && x < body + clear) x = body + clear;
	}
	if (x < BORDER) x = BORDER;
	if (x > SCREEN_W - 1 - BORDER) x = SCREEN_W - 1 - BORDER;
	if (y < BORDER) y = BORDER;
	if (y > bottom - 1 - BORDER) y = bottom - 1 - BORDER;
	drawArrowAt(x, y, dir);
}
// Goes back and forth between 0 and 2 pixels, about once a second.
static int bounce() {
	static const u8 steps[4] = { 0, 1, 2, 1 };
	return steps[clock / 14 & 3];
}
// The original's cross, on the point that A clicks, in the original's colours. Ways out have an arrow instead.
enum { CROSS_GAP = 2, CROSS_SIZE = 7 }; // where its arms start and end
static void drawSelection() {
	static const u8 colors[4] = { 15, 15, 7, 8 };
	if (!selected || !control() || conversation()) return;
	if (speech.shown && !(fullScreen() && vars[V_TALK_ACTOR] == 0xFF)) return; // on maps, it can be the name of a place
	bool known = aimedAt == selected;
	if (!known && (prompted || wayOut())) return; // it isn't clear yet if it gets an arrow
	if (prompted && sentenceBusy()) return;
	if (!pendingVerb() && !list && wayOut() && mainVerb() == VERB_WALK) { drawArrow(thing(selected).dir); return; }
	int x = crossAt().x - viewX, y = crossAt().y - viewY;
	for (int pass = 0; pass < 2; pass++) { // a black outline first
		int c = pass ? colors[clock / 12 & 3] : 0, wide = !pass;
		for (int i = CROSS_GAP - wide; i <= CROSS_SIZE + wide; i++)
			for (int j = -wide; j <= wide; j++) {
				dot(x + i, y + j, c); dot(x - i, y + j, c);
				dot(x + j, y + i, c); dot(x + j, y - i, c);
			}
	}
}
// What B offers when there's more than one thing. It comes in from the left, so it doesn't have a border there.
static constexpr int SMALL_FONT = 1;
static int listWidth(Verb **v, int n, char (*names)[32]) {
	enum { PAD = 6 };
	int w = 0;
	for (int i = 0; i < n; i++) {
		int tw = textWidth(expand(v[i]->text, names[i], sizeof names[i]), SMALL_FONT) + 2 * PAD;
		if (tw > w) w = tw;
	}
	return (w + 2) & ~1; // copies to the screen are at least two pixels wide
}
static void drawChoices(int y, int w, const char (*names)[32], int n, int lit) {
	Verb *use = findVerb(VERB_USE);
	int plain = use ? use->color : 7, high = use ? use->hicolor : 15;
	fillRect(0, y, w, n * LIST_LINE + 2, plain);
	fillRect(0, y + 1, w - 1, n * LIST_LINE, 0);
	for (int i = 0; i < n; i++) {
		int top = y + 1 + i * LIST_LINE;
		if (i == lit) fillRect(0, top, w - 1, LIST_LINE, high);
		drawText((w - 1) / 2, top + 2, names[i], SMALL_FONT, i == lit ? 0 : high, true);
	}
}
static void drawList() {
	Verb *v[MAX_LIST];
	char names[MAX_LIST][32];
	int n = otherVerbs(v);
	if (n) drawChoices(listTop, listWidth(v, n, names), names, n, listPos);
}
// The same for the lit item in the inventory, above the picture of L.
static int extraList(char (*names)[32], int &y) { // returns how wide it is
	Verb *v[MAX_EXTRA];
	for (int i = 0; i < numExtra; i++) v[i] = findVerb(extra[i]);
	y = SCREEN_H - BAR_H - numExtra * LIST_LINE - 2;
	return listWidth(v, numExtra, names);
}
static void drawExtra() {
	char names[MAX_EXTRA][32];
	int y, w = extraList(names, y);
	drawChoices(y, w, names, numExtra, extraPos);
}
// The pause menu.
static constexpr int PAUSE_LEFT = 16, PAUSE_TOP = 32, PAUSE_W = SCREEN_W - 2 * PAUSE_LEFT;
bool uiWindow(Window &w) {
	if (menu) { w = { Window::BOTTOM, PAUSE_LEFT, PAUSE_TOP, PAUSE_W, SCREEN_H - PAUSE_TOP }; return true; }
	if (bag && extraOpen) {
		char names[MAX_EXTRA][32];
		int y, wide = extraList(names, y);
		w = { Window::FROM_LEFT, 0, y, wide, numExtra * LIST_LINE + 2 };
		return true;
	}
	if (bag) { w = { Window::BOTTOM, BAG_LEFT, BAG_TOP, BAG_W, SCREEN_H - BAG_TOP }; return true; }
	if (!list) return false;
	Verb *v[MAX_LIST];
	char names[MAX_LIST][32];
	int n = otherVerbs(v);
	w = { Window::FROM_LEFT, 0, listTop, listWidth(v, n, names), n * LIST_LINE + 2 };
	return true;
}
// In a row of these, B goes before A, like on the GBA.
struct Button { const char *name, *what; };
static void drawButtons(int left, int right, int y, const Button *b, int n) {
	int w = 0;
	for (int i = 0; i < n; i++) if (b[i].what) w = drawButton(w, 0, b[i].name, b[i].what, true);
	int x = left + (right - left - w + KEY_GAP) / 2; // the last one doesn't need the gap
	for (int i = 0; i < n; i++) if (b[i].what) x = drawButton(x, y, b[i].name, b[i].what);
}
static void frame(int x, int y, int w, int h, int color) {
	fillRect(x, y, w, 1, color); fillRect(x, y + h - 1, w, 1, color);
	fillRect(x, y, 1, h, color); fillRect(x + w - 1, y, 1, h, color);
}
static const char *verbName(int id, char *out, int size) {
	Verb *v = findVerb(id);
	return expand(v ? v->text : 0, out, size);
}
// Unpacking the pictures takes a while, so they stay on the screen while the lit item changes.
static struct { bool valid; int top, viewX, viewY, pos; } drawn;
static bool bagStays() { return bag && drawn.valid && drawn.top == bagTop && drawn.viewX == viewX && drawn.viewY == viewY; }
static void drawBag() {
	constexpr int SMALL = 1, CELL_W = ITEM_W + 2, CELL_H = ITEM_H + 2, NAME_H = 12, EMPTY = 1,
		X = (SCREEN_W - COLUMNS * CELL_W) / 2, BOTTOM = SCREEN_H - BAR_H, Y = BOTTOM - NAME_H - ROWS * CELL_H - 2;
	static_assert(X - 3 == BAG_LEFT && Y - 2 == BAG_TOP && COLUMNS * CELL_W + 6 == BAG_W);
	Verb *use = findVerb(VERB_USE);
	int plain = use ? use->color : 7, high = use ? use->hicolor : 15;
	bool stays = bagStays();
	if (stays) {
		int x = X + drawn.pos % COLUMNS * CELL_W, y = Y + (drawn.pos / COLUMNS - bagTop) * CELL_H;
		frame(x, y, CELL_W, CELL_H, 0);
		frame(x - 1, y - 1, CELL_W + 2, CELL_H + 2, 0);
		fillRect(X - 2, BOTTOM - NAME_H, COLUMNS * CELL_W + 4, NAME_H, 0);
	} else {
		fillRect(X - 3, Y - 2, COLUMNS * CELL_W + 6, SCREEN_H, plain);
		fillRect(X - 2, Y - 1, COLUMNS * CELL_W + 4, SCREEN_H, 0);
	}
	fillRect(0, BOTTOM, SCREEN_W, BAR_H, 0);
	for (int i = 0; i < COLUMNS * ROWS; i++) {
		int n = bagTop * COLUMNS + i, x = X + i % COLUMNS * CELL_W, y = Y + i / COLUMNS * CELL_H;
		if (stays) {}
		else if (n < numItems) drawItem(itemIcon(items[n]), x + 1, y + 1);
		else fillRect(x + 1, y + 1, ITEM_W, ITEM_H, EMPTY);
		if (n < numItems && items[n] == hand) frame(x, y, CELL_W, CELL_H, plain);
	}
	// Dots at the side for the rows above and below.
	for (int i = 0; i < 3; i++) {
		if (bagTop) fillRect(X + COLUMNS * CELL_W + 5, Y + 2 + i * 4, 2, 2, high);
		if ((bagTop + ROWS) * COLUMNS < numItems) fillRect(X + COLUMNS * CELL_W + 5, Y + ROWS * CELL_H - 4 - i * 4, 2, 2, high);
	}
	char t[160], a[24], other[24], look[24];
	if (!numItems) {
		drawText(SCREEN_W / 2, BOTTOM - NAME_H + 1, Words{ "Your pockets are empty", "Hai le tasche vuote" }, SMALL, plain, true);
		const Button b[] = { { "B", CLOSE } };
		drawButtons(0, SCREEN_W, BOTTOM + 3, b, 1);
		return;
	}
	drawn = { true, bagTop, viewX, viewY, bagPos };
	int item = items[bagPos], cx = X + bagPos % COLUMNS * CELL_W, cy = Y + (bagPos / COLUMNS - bagTop) * CELL_H;
	frame(cx, cy, CELL_W, CELL_H, high);
	frame(cx - 1, cy - 1, CELL_W + 2, CELL_H + 2, high);
	bool with = combining() && item != hand;
	t[0] = 0;
	if (with) {
		verbName(VERB_USE, t, 32);
		strcat(t, " ");
		expand(objName(hand), t + strlen(t), 64);
		strcat(t, " ");
		verbName(preposition(hand), t + strlen(t), 16);
		strcat(t, " ");
	}
	expand(objName(item), t + strlen(t), 48);
	if (textWidth(t, SMALL) > COLUMNS * CELL_W) expand(objName(item), t, 64);
	drawText(SCREEN_W / 2, BOTTOM - NAME_H + 1, t, SMALL, high, true);
	if (extraOpen) {
		const Button b[] = { { "B", BACK }, { "A", verbName(extra[extraPos], a, sizeof a) } };
		drawButtons(0, SCREEN_W, BOTTOM + 3, b, 2);
		return;
	}
	const Button b[] = { { "B", CLOSE }, { "A", item == hand ? PUT_BACK : with ? verbName(VERB_USE, a, sizeof a) : CHOOSE } };
	drawButtons(0, SCREEN_W, BOTTOM + 3, b, 2);
	// L and R are at the sides, like on the GBA.
	constexpr int MARGIN = 4;
	if (numExtra) drawButton(MARGIN, BOTTOM + 3, "L", numExtra == 1 ? verbName(extra[0], other, sizeof other) : MORE);
	verbName(VERB_LOOK, look, sizeof look);
	drawButton(SCREEN_W - MARGIN - (drawButton(0, 0, "R", look, true) - KEY_GAP), BOTTOM + 3, "R", look);
}
// The inventory, and the list on top of it if it's open.
static void drawBagAndList() {
	drawBag();
	if (!extraOpen) return;
	if (opening == BEHIND) { opening = WINDOW; return; }
	opening = OPEN;
	drawExtra();
}
// L and R in the top corners, with an arrow, if there's something to select in that direction.
static constexpr int TOP = 3;
static void drawSides() {
	enum { WHITE = 15, LONG = 7 };
	const int w = keyWidth("L"), y = TOP + KEY_H / 2;
	for (int right = 0; right < 2; right++) {
		if (!(right ? sides.right : sides.left)) continue;
		drawKeyOutlined(right ? SCREEN_W - TOP - w : TOP, TOP, right ? "R" : "L");
		int tip = TOP + w + 4 + 2 - bounce(); // from the side of the screen. They move apart and together
		auto put = [&](int x, int y, int color) { dot(right ? SCREEN_W - 1 - x : x, y, color); };
		for (int pass = 0; pass < 2; pass++) // a black outline first
			for (int i = 0; i < LONG; i++)
				for (int j = -2; j <= 2; j++) {
					if (j && (i > 2 || i < (j < 0 ? -j : j))) continue;
					if (pass) { put(tip + i, y + j, WHITE); continue; }
					for (int k = -1; k <= 1; k++) { put(tip + i + k, y + j, 0); put(tip + i, y + j + k, 0); }
				}
	}
}
// How to put away what's in his hand.
static void drawHand() {
	char what[80];
	strcpy(what, PUT_BACK);
	strcat(what, " ");
	expand(objName(hand), what + strlen(what), 64);
	drawOther(what);
}
// Something new in the inventory, or something in it that changed.
static void drawToast() {
	constexpr int SMALL = 1, PAD = 5, H = ITEM_H + 2;
	char t[64];
	expand(objName(toasts[0]), t, sizeof t);
	int w = ITEM_W + 2 + textWidth(t, SMALL) + 2 * PAD, x = SCREEN_W - w - 2, y = SCREEN_H - H - 2;
	if (!fullScreen()) y = (hand ? barTop - OTHER_H : barTop) - H - 2; // the names of items can be long
	Verb *use = findVerb(VERB_USE);
	fillRect(x, y, w, H, 0);
	frame(x, y, w, H, use ? use->color : 7);
	drawItem(itemIcon(toasts[0]), x + 1, y + 1);
	drawText(x + ITEM_W + 2 + PAD, y + (H - fontHeight(SMALL)) / 2, t, SMALL, use ? use->hicolor : 15, false);
}
static void drawMenu() {
	Verb *v[16];
	int n = collect(v, 16);
	if (!n) return;
	if (menuPos >= n) menuPos = 0;
	// Conversation lines, wrapped, scrolled so that the chosen one shows.
	static char text[16][160];
	int h[16] = {}, total = 0, before = 0;
	int lh = fontHeight(v[0]->charset) + 1;
	bool earlier = offered(VERB_EARLIER), later = offered(VERB_LATER);
	for (int i = 0; i < n; i++) {
		expand(v[i]->text, text[i], sizeof text[i]);
		h[i] = wrapText(text[i], v[i]->charset, SCREEN_W - (earlier || later ? 28 : 16)) * lh + 2;
		if (i < menuPos) before += h[i];
		total += h[i];
	}
	int height = total + 4 > 100 ? 100 : total + 4;
	int scroll = 0;
	if (before + h[menuPos] > height - 4) scroll = before + h[menuPos] - (height - 4);
	int top = SCREEN_H - height, y = top + 3 - scroll;
	fillRect(0, top, SCREEN_W, height, 0);
	for (int i = 0; i < n; y += h[i++])
		if (y >= top && y + h[i] <= SCREEN_H + 2) drawText(8, y, text[i], v[i]->charset, i == menuPos ? v[i]->hicolor : v[i]->color, false);
	enum { WHITE = 15, TALL = 5, X = SCREEN_W - 10 };
	for (int i = 0; i < TALL; i++) {
		if (earlier) fillRect(X - i, top + 4 + i, 2 * i + 1, 1, WHITE);
		if (later) fillRect(X - i, SCREEN_H - 5 - i, 2 * i + 1, 1, WHITE);
	}
}
static void drawSpeech() {
	if (!speech.shown || !speech.lines[0] || lineHidden()) return;
	constexpr int LEFT = 6;
	static char t[300];
	strcpy(t, speech.lines);
	int who = vars[V_TALK_ACTOR];
	const TextStyle &st = speech.style;
	bool center = st.center || st.overhead;
	int charset = speech.charset, wide = titleScreen() ? SCREEN_W - 4 : center ? 208 : SCREEN_W - 2 * LEFT;
	int lines = wrapText(t, charset, wide), h = lines * fontHeight(charset);
	int x, y;
	if (titleScreen()) {
		int space = (int)SCREEN_H - TITLE_TEXT_TOP;
		if (h > space) { // too tall in the big font
			charset = 2;
			strcpy(t, speech.lines);
			h = wrapText(t, charset, wide) * fontHeight(charset);
		}
		y = h < space ? TITLE_TEXT_TOP + (space - h) / 2 : SCREEN_H - h;
		drawText(SCREEN_W / 2, y, t, charset, speech.color, true);
		return;
	}
	if (st.overhead && who > 0 && who < NUM_ACTORS) {
		Actor &a = actors[who];
		int lift = vars[V_TALK_Y], scaled = a.scaley * lift / 255;
		x = actorShown(a).x - viewX;
		y = lift < 0 ? actorShown(a).y - viewY - a.elevation + (lift - scaled) / 2 + scaled : lift;
	} else if (fullScreen()) { // next to things in the picture
		x = st.x - viewX;
		y = st.y - viewY;
	} else { // laid out for 320x200
		x = center ? st.x * SCREEN_W / 320 : LEFT;
		y = st.y * SCREEN_H / 200;
	}
	if (center) {
		int half = textWidth(t, charset) / 2 + 2;
		if (x > SCREEN_W - half) x = SCREEN_W - half;
		if (x < half) x = half;
	}
	else {
		// "Meanwhile..." has a room of its own in the Ultimate Talkie Edition, where the edge of the text is outside of our screen.
		int right = SCREEN_W - LEFT - textWidth(t, charset);
		if (x > right) x = right;
		if (x < LEFT) x = LEFT;
	}
	if (y > SCREEN_H - BAR_H - h) y = SCREEN_H - BAR_H - h;
	if (y < 1) y = 1;
	drawText(x, y, t, charset, speech.color, center);
}
// What the buttons do, in the window of the pause menu.
static void drawControls(int y) {
	enum { PLAIN = 6 };
	constexpr int SMALL = 1, LINE = 12, KEYS = PAUSE_LEFT + 14, WORDS = KEYS + 46;
	static const struct { const char *first, *between, *second; Words what; } rows[] = {
		{ "D-pad", 0, 0, { "Walk", "Cammina" } },
		{ "L", "/", "R", { "Previous / next object", "Oggetto prec. / succ." } },
		{ "A", 0, 0, { "Main action", "Azione principale" } },
		{ "B", 0, 0, { "Other actions / skip line", "Altre azioni / salta frase" } },
		{ "Select", 0, 0, { "Inventory", "Inventario" } },
		{ "L", "+", "R", { "Skip cutscene", "Salta scena" } },
		{ "Start", 0, 0, { "Pause / hints", "Pausa / aiuto" } },
	};
	for (auto &row : rows) {
		drawKey(KEYS, y, row.first);
		if (row.second) {
			int x = KEYS + keyWidth(row.first) + 2;
			drawTiny(x, y + 2, row.between, PLAIN);
			drawKey(x + tinyWidth(row.between) + 2, y, row.second);
		}
		drawText(WORDS, y + 2, row.what, SMALL, PLAIN, false);
		y += LINE;
	}
}
// One step of a hint, in the same place.
static void drawAdvice(int y) {
	constexpr int SMALL = 1, PAD = 14, LINE = 11, PLAIN = 6, DARK = 8, BOTTOM = SCREEN_H - BAR_H;
	static char text[256];
	int steps = advice < 0 ? 0 : hintSteps(advice), step = steps ? stepsSeen[advice] : 0;
	strcpy(text, steps ? hintText(advice, step) : Words{ "There aren't any hints for this moment.", "Non ci sono suggerimenti per questo momento." });
	int lines = wrapText(text, SMALL, PAUSE_W - 2 * PAD);
	for (char *line = text; lines--; y += LINE) {
		char *end = line + strcspn(line, "\n");
		*end = 0;
		drawText(PAUSE_LEFT + PAD, y, line, SMALL, PLAIN, false);
		line = end + 1;
	}
	if (steps > 1) {
		char count[] = { (char)('1' + step), ' ', '/', ' ', (char)('0' + steps), 0 };
		drawText(SCREEN_W / 2, BOTTOM - 13, count, SMALL, DARK, true);
	}
	const Button b[] = { { "B", BACK }, { "<", step ? Words{ "Previous", "Precedente" } : NOTHING }, { ">", step + 1 < steps ? Words{ "Tell me more", "Dimmi di pi\x97" } : NOTHING } };
	drawButtons(0, SCREEN_W, BOTTOM + 3, b, 3);
}
static void drawPause() {
	enum { PLAIN = 6, HIGH = 3, DARK = 8, ROWS_H = 70, MOST = 14 }; // the colours of the verbs, which might not be there yet, and the space for the settings
	constexpr int SMALL = 1, PAD = 12, BLOCK = 8, BLOCK_H = 7, BOTTOM = SCREEN_H - BAR_H,
		LEFT_X = PAUSE_LEFT + PAD, RIGHT_X = PAUSE_LEFT + PAUSE_W - PAD, SLIDER = RIGHT_X - MAX_VOLUME * BLOCK + 1;
	static const Words names[SETTINGS] = { { "Text speed", "Velocit\x85 testo" }, { "Music", "Musica" }, { "SFX", "Effetti" }, { "Voices", "Voci" }, { "Dialogue", "Dialoghi" }, { "Sound mode", "Audio" }, { "Language", "Lingua" } };
	static const Words modes[] = { { "Headphones", "Cuffie" }, { "Speaker", "Altoparlante" } }, dialogues[DIALOGUES] = { { "Text", "Testo" }, { "Voices", "Voci" }, { "Both", "Entrambi" } }; // from right to left
	static const char *const languages[LANGUAGES] = { "English", "Italiano" };
	const int filled[] = { SLOWEST - (int)vars[V_CHARINC] + 1, soundVolume(MUSIC), soundVolume(EFFECTS_VOLUME), soundVolume(VOICES_VOLUME) };
	fillRect(PAUSE_LEFT, PAUSE_TOP, PAUSE_W, SCREEN_H, PLAIN);
	fillRect(PAUSE_LEFT + 1, PAUSE_TOP + 1, PAUSE_W - 2, SCREEN_H, 0);
	fillRect(0, BOTTOM, SCREEN_W, BAR_H, 0);
	drawText(SCREEN_W / 2, PAUSE_TOP + 6, explaining ? CONTROLS_NAME : advising ? HINT_NAME : Words{ "Paused", "Pausa" }, SMALL, HIGH, true);
	if (explaining) {
		drawControls(PAUSE_TOP + 18);
		const Button b[] = { { "B", BACK } };
		drawButtons(0, SCREEN_W, BOTTOM + 3, b, 1);
		return;
	}
	if (advising) { drawAdvice(PAUSE_TOP + 22); return; }
	int y = PAUSE_TOP + 22, shown = 0;
	for (int row = 0; row < SETTINGS; row++) shown += rowShown(row);
	int line = ROWS_H / shown < MOST ? ROWS_H / shown : (int)MOST;
	for (int row = 0; row < SETTINGS; row++) {
		if (!rowShown(row)) continue;
		int color = row == menuRow ? HIGH : PLAIN;
		drawText(LEFT_X, y, names[row], SMALL, color, false);
		if (row < DIALOGUE) {
			for (int i = 0; i < MAX_VOLUME; i++) fillRect(SLIDER + i * BLOCK, y, BLOCK - 1, BLOCK_H, i < filled[row] ? color : (int)DARK);
			y += line;
			continue;
		}
		int count = row == DIALOGUE ? (int)DIALOGUES : row == LANGUAGE ? (int)LANGUAGES : 2;
		int lit = row == DIALOGUE ? DIALOGUES - 1 - dialogue : row == LANGUAGE ? LANGUAGES - 1 - language : soundOnSpeaker();
		for (int i = 0, x = RIGHT_X; i < count; i++, x -= PAD) {
			int which = LANGUAGES - 1 - i;
			if (row == LANGUAGE && !hasLanguage(which)) { x += PAD; continue; }
			const char *name = row == DIALOGUE ? dialogues[i] : row == LANGUAGE ? languages[which] : modes[i];
			x -= textWidth(name, SMALL);
			drawText(x, y, name, SMALL, i == lit ? color : (int)DARK, false);
		}
		y += line;
	}
	fillRect(LEFT_X, y, PAUSE_W - 2 * PAD, 1, DARK);
	bool lit = menuRow == LAST_ROW;
	if (asking) {
		drawText(SCREEN_W / 2, y + 7, Words{ "Go back to the title?", "Tornare al titolo?" }, SMALL, HIGH, true);
		const Button b[] = { { "B", BACK }, { "A", RESTART_NAME } };
		drawButtons(0, SCREEN_W, BOTTOM + 3, b, 2);
		return;
	}
	const char *const choices[CHOICES] = { SAVE_NAME, LOAD_NAME, CONTROLS_NAME, RESTART_NAME };
	int space = RIGHT_X - LEFT_X, x = LEFT_X;
	for (const char *c : choices) space -= textWidth(c, SMALL);
	for (int i = 0; i < CHOICES; i++) {
		drawText(x, y + 7, choices[i], SMALL, !canChoose(i) ? DARK : lit && choice == i ? HIGH : PLAIN, false);
		x += textWidth(choices[i], SMALL) + space / (CHOICES - 1);
	}
	const Button b[] = { { "Select", canAdvise() ? HINT_NAME : NOTHING }, { "B", CLOSE }, { lit ? "A" : "<>", lit ? CHOOSE : Words{ "Change", "Cambia" } } };
	drawButtons(0, SCREEN_W, BOTTOM + 3, b, 3);
}
// In the order of the table. The first one is for not having a badge.
static constexpr int BADGE_SIZE = 7, BADGE_PALETTE = 250;
static const char *const symbols[BADGE_SYMBOLS] = {
	"",
	"...#..." "...#..." "#######" ".#####." "..###.." ".##.##." ".#...#.", // star
	".##.##." "#######" "#######" "#######" ".#####." "..###.." "...#...", // heart
	".#####." "#######" "#..#..#" "#######" ".##.##." ".#####." ".#.#.#.", // skull
	"##....." "####..." "######." "####..." "##....." "#......" "#......", // flag
	".###..." "##.##.." "##.##.." ".###..." "..#...." "..###.." "..###..", // key
	"...#..." "...#..." "...#..." "...#..." ".#####." "...#..." "..###..", // sword
	"..###.." "..#.#.." "...#..." ".#####." "#..#..#" "##.#.##" "..###..", // anchor
	"..###.." "..###.." "..###.." "..###.." "......." "..###.." "..###..", // !
	".#####." "##...##" "....##." "...##.." "......." "...##.." "...##..", // ?
	"..###.." ".##.##." "##...##" "##...##" "#######" "##...##" "##...##", // A
	"######." "##...##" "##...##" "######." "##...##" "##...##" "######.", // B
	".#####." "##...##" "##....." "##....." "##....." "##...##" ".#####.", // C
	"..##..." ".###..." "..##..." "..##..." "..##..." "..##..." ".####..", // 1
	".#####." "##...##" "....###" "..###.." ".###..." "##....." "#######", // 2
	".#####." "##...##" ".....##" "..####." ".....##" "##...##" ".#####.", // 3
};
static void drawSymbol(int x, int y, int n, int color) {
	const char *p = symbols[n];
	for (int i = 0; *p; p++, i++) {
		if (i == BADGE_SIZE) { i = 0; y++; }
		if (*p == '#') screen[y * SCREEN_W + x + i] = color;
	}
}
// Above or below the chosen game, which starts at y.
static void drawBadgeTable(int y, int height) {
	enum { PLAIN = 6, HIGH = 3, DARK = 8 };
	constexpr int CELL = 14, SIDES = 5, PAD = 2, W = BADGE_COLUMNS * CELL + 2 * SIDES, H = 2 * CELL + KEY_H + 2 * PAD, X = (SCREEN_W - W) / 2;
	int top = y + height + H <= SCREEN_H - BAR_H ? y + height : y - 4 - H;
	fillRect(X, top, W, H, 0);
	frame(X, top, W, H, PLAIN);
	for (int i = 0; i < BADGE_SYMBOLS; i++) {
		int x = X + SIDES + i % BADGE_COLUMNS * CELL, cy = top + PAD + i / BADGE_COLUMNS * CELL;
		if (i == symbol) frame(x, cy, CELL - 1, CELL - 1, HIGH);
		if (i) drawSymbol(x + 3, cy + 3, i, BADGE_PALETTE + symbolColor);
		else for (int j = 0; j < BADGE_SIZE; j++) screen[(cy + 3 + j) * SCREEN_W + x + 3 + j] = screen[(cy + 3 + j) * SCREEN_W + x + 9 - j] = DARK; // a cross
	}
	constexpr int STEP = 14, LEFT = (SCREEN_W - BADGE_COLORS * STEP) / 2;
	int cy = top + PAD + 2 * CELL;
	drawKey(LEFT - 4 - keyWidth("L"), cy, "L");
	drawKey(LEFT + BADGE_COLORS * STEP + 3, cy, "R");
	for (int i = 0; i < BADGE_COLORS; i++) {
		if (i == symbolColor) frame(LEFT + i * STEP, cy, STEP - 1, KEY_H, HIGH);
		fillRect(LEFT + i * STEP + 2, cy + 2, STEP - 5, KEY_H - 4, BADGE_PALETTE + i);
	}
}
static void drawGallery() {
	enum { PLAIN = 6, HIGH = 3, DARK = 8 };
	constexpr int SMALL = 1, FIRST_COLOR = 16, ACROSS = PICTURE_W + 8, DOWN = PICTURE_H + 11, TOP = 13, BOTTOM = SCREEN_H - BAR_H;
	static_assert(FIRST_COLOR + MAX_SLOTS * PICTURE_COLORS <= BADGE_PALETTE && BADGE_PALETTE + (int)BADGE_COLORS <= 256 && TOP + 3 * DOWN <= BOTTOM + 1);
	BIG static Picture p;
	int columns = galleryColumns(), rows = (saveSlots() + columns - 1) / columns;
	int left = (SCREEN_W - columns * ACROSS + ACROSS - PICTURE_W) / 2, top = TOP + (3 - rows) * DOWN / 2;
	if (!picturesDrawn) memset(screen, 0, sizeof screen);
	static const u16 badgeColors[BADGE_COLORS] = { 0x7FFF, 31 | 11 << 5 | 11 << 10, 31 | 25 << 5 | 7 << 10, 13 | 28 << 5 | 13 << 10, 12 | 24 << 5 | 31 << 10, 30 | 15 << 5 | 31 << 10 };
	for (int i = 0; i < BADGE_COLORS; i++) palette[BADGE_PALETTE + i] = badgeColors[i];
	for (int i = 0; i < saveSlots(); i++) {
		int x = left + i % columns * ACROSS, y = top + i / columns * DOWN, first = FIRST_COLOR + i * PICTURE_COLORS, color = i == slot ? HIGH : DARK;
		if ((!picturesDrawn || (step == BADGE && i == slot)) && filled[i]) {
			savedPicture(i, p);
			for (int c = 0; c < PICTURE_COLORS; c++) palette[first + c] = p.colors[c];
			const u8 *from = p.pixels;
			for (int row = 0; row < PICTURE_H; row++) {
				u8 *to = screen + (y + row) * SCREEN_W + x;
				for (int n = PICTURE_W; n--; from++) *to++ = first + (*from < PICTURE_COLORS ? *from : 0);
			}
			int badge = games[i].badge;
			if (step == BADGE && i == slot) badge = symbol + symbolColor * BADGE_COLOR; // what it would look like
			if (badge % BADGE_COLOR) {
				fillRect(x + PICTURE_W - BADGE_SIZE - 4, y, BADGE_SIZE + 4, BADGE_SIZE + 4, 0);
				drawSymbol(x + PICTURE_W - BADGE_SIZE - 2, y + 2, badge % BADGE_COLOR, BADGE_PALETTE + badge / BADGE_COLOR);
			}
		}
		frame(x - 1, y - 1, PICTURE_W + 2, PICTURE_H + 2, color);
		frame(x - 2, y - 2, PICTURE_W + 4, PICTURE_H + 4, i == slot ? (int)HIGH : 0);
		char t[12];
		strcpy(t, Words{ "Empty", "Vuoto" });
		if (filled[i]) { // hours and minutes
			int minutes = games[i].time / 3600, hours = minutes / 60, n = 0;
			if (hours > 999) hours = 999;
			if (hours > 99) t[n++] = '0' + hours / 100;
			if (hours > 9) t[n++] = '0' + hours / 10 % 10;
			t[n++] = '0' + hours % 10;
			t[n++] = ':';
			t[n++] = '0' + minutes % 60 / 10;
			t[n++] = '0' + minutes % 10;
			t[n] = 0;
		}
		drawTiny(x + (PICTURE_W - tinyWidth(t)) / 2, filled[i] ? y + PICTURE_H + 3 : y + (PICTURE_H - TINY_H) / 2, t, i == slot ? HIGH : filled[i] ? PLAIN : DARK);
	}
	if (step == BADGE) drawBadgeTable(top + slot / columns * DOWN, DOWN);
	picturesDrawn = paletteDirty = true;
	static const Words titles[] = { {}, { "Replace this one?", "Sostituire questa partita?" }, { "Saving...", "Salvataggio..." }, { "Saved", "Partita salvata" },
		{ "It couldn't be saved", "Non \x8A stato possibile salvare" }, { "Can't load saves from a different version", "Questa partita \x8A di un'altra versione" },
		{ "Can't load saves from a newer version", "Questa partita \x8A di una versione futura" }, { "Can't load this save because it's damaged", "Questa partita \x8A danneggiata" },
		{ "Choose a badge", "Scegli un simbolo" }, { "Save here again to change it", "Salva di nuovo qui per cambiarlo" } };
	fillRect(0, 0, SCREEN_W, top - 2 < 10 ? top - 2 : 10, 0);
	drawText(SCREEN_W / 2, 1, step != CHOOSING ? titles[step] : choice == LOAD ? LOAD_NAME : SAVE_NAME, SMALL, HIGH, true);
	fillRect(0, BOTTOM + 1, SCREEN_W, BAR_H - 1, 0);
	const char *yes = step == REPLACING ? Words{ "Replace", "Sostituisci" } : step == SAVED ? Words{ "Resume game", "Riprendi" } : step == BADGE ? CHOOSE
		: step != CHOOSING || (choice == LOAD && !filled[slot]) ? NOTHING : choice == LOAD ? LOAD_NAME : Words{ "Save here", "Salva qui" };
	const char *change = (step != SAVED && step != CHOOSING) || !filled[slot] ? NOTHING : games[slot].badge ? Words{ "Change badge", "Cambia simbolo" } : Words{ "Add badge", "Aggiungi simbolo" };
	const Button b[] = { { "B", step == SAVING ? NOTHING : BACK }, { "A", yes }, { "R", change } };
	drawButtons(0, SCREEN_W, BOTTOM + 3, b, 3);
}
// The colour that looks the most like a darker version of this grey, because the room is using the whole palette.
static int faded(int color, int light) {
	enum { FULL = 256 };
	if (light >= FULL) return color;
	int r = (palette[color] & 31) * light >> 8, g = (palette[color] >> 5 & 31) * light >> 8, b = (palette[color] >> 10 & 31) * light >> 8;
	int best = 0, least = 0x7FFFFFFF;
	for (int i = 0; i < 256 && least; i++) {
		int dr = (palette[i] & 31) - r, dg = (palette[i] >> 5 & 31) - g, db = (palette[i] >> 10 & 31) - b, d = dr * dr + dg * dg + db * db;
		d += 4 * ((dr - dg) * (dr - dg) + (dg - db) * (dg - db)); // a slightly wrong brightness looks better than a tint
		if (d < least) { least = d; best = i; }
	}
	return best;
}
// How to skip a line and the whole cutscene. They're in the bar at the bottom if there's nothing else in it. If there isn't
// any space, the one for the cutscene only shows up after pressing a button that doesn't do anything. The
// credits are at the bottom of the title screen, so it's at the top there.
static void drawHints() {
	enum { PAD = 3, NEW_SCENE = 60 }; // the player has to be in control for that long, or it's still the same scene
	static u32 busySeen;
	static bool sceneDone, lineDone; // they've been shown in this scene
	bool busy = (!control() || conversation()) && !titleScreen(), free = !control() && barFree && !titleScreen() && room.num;
	if (busy) {
		if (clock - busySeen > NEW_SCENE) sceneDone = lineDone = false;
		busySeen = clock;
	}
	if (skippable()) lineSeen = clock;
	if (free && !sceneDone && canSkip()) { sceneDone = true; sceneEnd = clock + HINT_TIME; }
	if (free && !lineDone && skippable()) { lineDone = true; lineEnd = clock + HINT_TIME; }
	auto light = [](u32 end) { int left = end - clock; return left <= 0 ? 0 : left * 256 / FADE_TIME; };
	int bright = light(lineEnd);
	if (free && bright && clock - lineSeen < LINE_GAP)
		drawButton(PAD, SCREEN_H - BAR_H + ((int)BAR_H - (int)KEY_H) / 2, "B", Words{ "Skip line", "Salta frase" }, false, faded(KEY_COLOR, bright), faded(LABEL_COLOR, bright));
	bright = light(sceneEnd);
	if (!bright || !canSkip() || !(free || hint)) return;
	const char *what = Words{ "Skip cutscene", "Salta scena" };
	const int plus = keyWidth("L") + 2, second = plus + tinyWidth("+") + 2, color = faded(KEY_COLOR, bright), label = faded(LABEL_COLOR, bright);
	int w = second + drawButton(0, 0, "R", what, true) - KEY_GAP + 2 * PAD, x = SCREEN_W - w, y = titleScreen() ? 0 : SCREEN_H - BAR_H;
	fillRect(x, y, w, BAR_H, 0);
	x += PAD;
	y += ((int)BAR_H - (int)KEY_H) / 2;
	drawKey(x, y, "L", color);
	drawTiny(x + plus, y + 2, "+", label);
	drawButton(x + second, y, "R", what, false, color, label);
}
bool uiRedraw() {
	if (menu && gallery) { drawGallery(); return true; }
	if (menu) {
		if (opening == BEHIND) return false;
		opening = OPEN;
		drawPause();
		return true;
	}
	static bool covered; // by the list
	if (covered && !extraOpen) drawn.valid = false;
	covered = extraOpen;
	if (opening == WINDOW && !extraOpen && (bag || list)) {
		opening = OPEN;
		bag ? drawBag() : drawList();
		return true;
	}
	if (!bagStays()) return false;
	drawBagAndList();
	return true;
}
void uiDraw() {
	drawn.valid = false; // the room has been drawn over it
	if (opening == BEHIND && (menu || (bag && !extraOpen))) {
		fillRect(0, SCREEN_H - BAR_H, SCREEN_W, BAR_H, 0);
		opening = WINDOW;
		return;
	}
	if (bag) { drawBagAndList(); return; }
	drawSelection();
	drawBar();
	// B skips the line first if there is one. On maps, it can be the name of a place.
	bool talking = speech.shown && !(fullScreen() && vars[V_TALK_ACTOR] == 0xFF);
	if (control() && !reading() && !conversation() && !titleScreen() && !comingIn && !list && !talking) {
		drawSides();
		if (hand) drawHand();
	}
	if (numToasts && !menuOpen() && !titleScreen()) drawToast();
	drawSpeech();
	if (list && opening == BEHIND) opening = WINDOW;
	else if (list) drawList();
	if (menuOpen()) drawMenu();
	drawHints();
}

// ---- Saved games ------------------------------------------------------------
void syncUi(Sync &s) {
	if (s.loading) uiRoomChanged();
	u32 shown = (menu ? menuOpened : clock) - toastStart, skipped = clock - lineSkipped;
	s.values(hand, dropHand, lastItem, todo.verb, todo.item, todo.with, selected, prompted, aimedAt, aimedState, spot, menuPos, tapped, armed,
		doing, doingVerb, queued, click, walkRepeat, arrived, comingIn, hidden, speaker, partner, quiet, toasts, numToasts, shown, skipped);
	if (!s.loading) return;
	toastStart = clock - shown;
	lineSkipped = clock - skipped;
}
bool uiSave(int slot) {
	BIG static Picture p;
	if (gallery) leaveGallery();
	menuColors(false);
	drawRoom();
	takePicture(p);
	bool ok = saveGame(slot, p);
	menuColors(true);
	return ok;
}
bool uiLoad(int slot) {
	if (!loadGame(slot)) return false; // replaces the palette, so the menu's colours are gone too
	menu = gallery = list = hint = false;
	soundResume();
	uiAimView(true);
	viewCut = true;
	return true;
}
