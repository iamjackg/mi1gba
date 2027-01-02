// Plays the game on a PC by following a script like tools/playthrough.txt, with the same buttons that the player has.
//
//   playthrough PACK SCRIPT [-v] [-q] [-sSEED] [-wFILE] [-dDIR] [-lFILE] [-m] [-h] [-t] [-c] [-pFILE]
//
// It stops at the first step that doesn't work, says what could have been done instead, and writes a picture of the screen to DIR/stuck.ppm.
// -v prints everything that's said, -q leaves out the steps, -s changes the random numbers, and -w writes the state of the game after each step to a file.
// -m lists the lines that people say without a voice, for packs that have voices for the whole game.
// -h prints the hint that the player would get after each step, whenever it changes.
// -t plays with the text only, without the voices.
// -l plays in Italian, with the list of phrases that tools/phrases.py makes, because the script has words in English.
// -c changes the language all the time, also while somebody is talking. It needs -l too.
// -p writes to FILE each time that the view moves although Guybrush and the game's camera stay where they are, which is for finding movements that
//    aren't worth making. Ones that come back within a few seconds are marked, and at the end they're counted by room and reason, with the small ones.
//
// The script has one step per line, and # starts a comment. Things and people have their number in the game's data, and then a part of their name, which is
// checked so that the script can be read without looking the numbers up. VERB is walk, open, close, push, pull, look, pickup, talk, use, give or touch.
//
//   VERB 428 door               does that to something in the room, or to something that he has. "open" is fine with doors that are open already
//                               On the map of the island, "walk" also sends away the pirates who stop him
//   enter 428 door              opens it if it's closed, and goes through
//   use 568 fish on 655 troll   the same with two things. It can also be give, and "with" or "to"
//   talk 394 man or use 399 bell   does the second one if the first thing isn't there
//   say some words              chooses the line of the conversation that has these words
//   say a | b | c               chooses whichever is there, and the first one if there are several
//   chat a | b | c              the same, again and again until the conversation ends. It doesn't say anything twice, and fails if there's nothing left.
//                               The last one can be *, which is any other line
//   go 120 100                  walks to that place with the D-pad
//   cross 28 to 3               walks to the edge of a map, where object 28 is, and on to the next part, room 3
//   follow 11 to 61             walks after a person until he gets to that room
//   head to 70                  goes where the navigator's head points, until he gets to that room
//   skip                        waits for a cutscene that can be skipped, and skips it
//   room 28                     waits until he's in that room and the player is in control. "or" and another number accepts that one too
//   wait 100                    waits for that many ticks, about 10 a second
//   until bit 21 = 1            waits for a variable (var), a bit (bit), the state of an object (state), its owner (owner), or the room or
//                               position of a person (personroom, personx)
//   if bit 21 = 1               skips the steps until "end" if it isn't true. It can also be != < or >
//   while var 282 < 3           repeats the steps until "end"
//   own 568, lost 568           checks whether he has it
//   fight                       says insults and answers them until the sword fight is over
//   train 15                    waits on the map for pirates, and fights them until he knows that many answers and has won three times
//   safe                        opens the storekeeper's safe
//   read some words             waits until they're written on the picture, like in the credits
//   shot NAME                   writes a picture of the screen to DIR/NAME.ppm
//   == The Three Trials         prints the name of a chapter, with how long it took to get there
//
// SPDX-License-Identifier: GPL-3.0-or-later
#include "../src/ui.cpp" // for what's in the menus and the inventory
#include "phrases.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <strings.h>
#include <algorithm>
#include <map>
#include <string>
#include <vector>
using std::string;

enum { PATIENCE = 6000, CALM = 6 }; // ticks to wait for something, and how long nothing has to happen before the next step
static const char *dir = "build/play";
static bool verbose, quietSteps, listMute, listHints, changing;
static int spoken, mute;
static u32 now;
static int before, ticks, line;
static string order;
static FILE *states;

static string text(const char *s) { // from the character set of DOS, on one line
	string out, other;
	if (!english.empty()) s = (other = translated(s)).c_str();
	for (; *s; s++) {
		u8 c = *s;
		if (c == 0x88) out += "ê";
		else if (c == 0x82) out += "é";
		else if (c == 0x0F) out += "(TM)";
		else if (c == '^') out += "...";
		else out += c < ' ' ? ' ' : (char)c;
	}
	return out;
}
static string name(int obj) {
	char t[128];
	const u8 *n = objName(obj);
	return n ? text(expand(n, t, sizeof t)) : "";
}
static string clockText() {
	char t[32];
	int s = playTime / 60;
	snprintf(t, sizeof t, "%d:%02d:%02d", s / 3600, s / 60 % 60, s % 60);
	return t;
}
static void shot(const string &file) {
	string path = string(dir) + "/" + file + ".ppm";
	FILE *f = fopen(path.c_str(), "wb");
	if (!f) { perror(path.c_str()); return; }
	fprintf(f, "P6 %d %d 255\n", SCREEN_W, SCREEN_H);
	for (u8 p : screen) {
		u16 c = palette[p];
		u8 color[3] = { (u8)((c & 31) << 3), (u8)((c >> 5 & 31) << 3), (u8)((c >> 10 & 31) << 3) };
		fwrite(color, 1, 3, f);
	}
	fclose(f);
}
static const char *const verbNames[] = { 0, 0, "open", "close", "give", "push", "pull", "use", "look", "pickup", "talk", "walk", 0, 0, 0, 0, 0, 0, "touch" };
enum { NUM_NAMES = sizeof verbNames / sizeof *verbNames };
static string verbText(int v) { return v < NUM_NAMES && verbNames[v] ? verbNames[v] : "verb " + std::to_string(v); }

// What the player could do now, for finding out what's missing in the script.
static void describe() {
	Actor &ego = actors[vars[V_EGO]];
	printf("  at %s, room %d, Guybrush at (%d,%d) in box %d, control %d/%d, verb script %d\n", clockText().c_str(), room.num, ego.pos.x, ego.pos.y, ego.walkbox, (int)cursorState, (int)userPut, (int)vars[V_VERB_SCRIPT]);
	if (speech.shown) printf("  being said: %s\n", text(speech.lines).c_str());
	if (menuOpen()) {
		Verb *v[16];
		for (int i = 0, n = collect(v, 16); i < n; i++) {
			char t[256];
			printf("  say: %s\n", text(expand(v[i]->text, t, sizeof t)).c_str());
		}
	}
	int was = selected;
	for (int i = 1; i <= room.numObjs; i++) {
		if (!selectable(i)) continue;
		const RoomObj &o = room.objs[i];
		printf("  %d %s at (%d,%d) state %d%s", o.id, name(o.id).c_str(), o.walk.x, o.walk.y, getState(o.id), inView(o) ? "" : ", out of view");
		for (int v = 2; v < 12; v++) if (objAnswer(o, v)) printf(" %s", verbText(v).c_str());
		printf("\n");
	}
	selected = was;
	for (int i = 1; i < NUM_ACTORS; i++)
		if (i != vars[V_EGO] && actors[i].visible && actors[i].room == room.num) printf("  person %d %s at (%d,%d)\n", i, actors[i].name ? name(i).c_str() : "", actors[i].pos.x, actors[i].pos.y);
	printf("  has:");
	for (int i = 1, obj; (obj = carriedItem(i)); i++) printf(" %d %s,", obj, name(obj).c_str());
	printf("\n");
}
[[noreturn]] static void fail(const char *why, ...) {
	va_list args;
	va_start(args, why);
	printf("line %d: %s\n  ", line, order.c_str());
	vprintf(why, args);
	printf("\n");
	describe();
	shot("stuck");
	exit(1);
}
extern "C" {
void plat_fatal(const char *m, int a, int b) {
	printf("line %d: %s\n  the engine stopped: %s (%d, %d)\n", line, order.c_str(), m, a, b);
	exit(1);
}
void plat_copy(void *d, const void *s, int n) { memcpy(d, s, n); }
void plat_clear(void *d, int n) { memset(d, 0, n); }
}

// ---- The view's own movements (-p) ------------------------------------------
struct Pan {
	int room, line, from, fromY, to, toY, far, start, end;
	bool game, walked, cycled; // the game's camera moved, Guybrush walked, or L or R chose something
	string why;
};
static FILE *pans;
static Pan pan;
static bool panning;
static std::map<string, int> bounces, nudges; // how many times each one happened
// What the view is going to.
static string reason() {
	Focus f = chooseFocus();
	string why = !control() ? "cutscene" : conversation() ? "conversation" : "control";
	if (f.group) {
		why += ", between";
		for (int i = 1; i < NUM_ACTORS; i++) if (f.group >> i & 1) why += " " + std::to_string(i);
		return why;
	}
	if (f.person) return why + ", to person " + std::to_string(f.person) + " " + (actors[f.person].name ? name(f.person) : "");
	if (f.x != Focus::EGO || f.y != Focus::EGO) return why + ", to " + std::to_string(thing(selected).id) + " " + name(thing(selected).id);
	return why + ", to Guybrush";
}
static void endPan() {
	enum { SOON = 50, CLOSE_BY = 8, SMALL = 24 };
	static Pan before; // the last one that was written
	if (!panning) return;
	panning = false;
	if (pan.game || pan.walked || pan.cycled) return;
	bool back = before.room == pan.room && pan.start - before.end < SOON && abs(pan.to - before.from) <= CLOSE_BY && abs(pan.toY - before.fromY) <= CLOSE_BY && before.far >= 2;
	fprintf(pans, "line %4d tick %6d room %2d: %3d,%2d -> %3d,%2d (%3d px, %2d ticks) %s%s\n", pan.line, pan.start, pan.room, pan.from, pan.fromY, pan.to, pan.toY,
		pan.far, pan.end - pan.start + 1, pan.why.c_str(), back ? "  [there and back]" : "");
	string where = "room " + std::to_string(pan.room) + ": ";
	if (back) bounces[where + before.why + " / " + pan.why]++;
	else if (pan.far < SMALL) nudges[where + pan.why]++;
	before = pan;
}
static void watchView(int held) {
	enum { STILL = 3, AFTER_CYCLING = 3 };
	static struct { int room, x, y, cam; Point ego; } last;
	static int cycled = -AFTER_CYCLING;
	Point ego = actors[vars[V_EGO]].pos;
	if (held & (K_L | K_R)) cycled = ticks;
	bool moved = viewX != last.x || viewY != last.y;
	if (room.num != last.room) { endPan(); moved = false; } // a cut
	if (moved && !panning) {
		panning = true;
		pan = { room.num, line, last.x, last.y, 0, 0, 0, ticks, ticks, false, false, false, reason() };
	}
	if (panning) {
		pan.game |= camX != last.cam;
		pan.walked |= ego.x != last.ego.x || ego.y != last.ego.y;
		pan.cycled |= ticks - cycled < AFTER_CYCLING;
		if (moved) {
			pan.end = ticks;
			pan.to = viewX; pan.toY = viewY;
			pan.far = std::max({ pan.far, abs(viewX - pan.from), abs(viewY - pan.fromY) });
		} else if (ticks - pan.end > STILL) endPan();
	}
	last = { room.num, viewX, viewY, camX, ego };
}
static void countPans(const char *title, const std::map<string, int> &counts) {
	std::vector<std::pair<int, string>> most;
	for (auto &c : counts) most.push_back({ c.second, c.first });
	std::sort(most.rbegin(), most.rend());
	fprintf(pans, "\n%s\n", title);
	for (auto &m : most) fprintf(pans, "%5d  %s\n", m.first, m.second.c_str());
}

static struct { int room; Point at; } lastSeen[NUM_ACTORS]; // where everybody was before they left the room that Guybrush is in
static void frame(int held) {
	static string said;
	static int lastRoom;
	enum { CHANGE_EVERY = 7 };
	if (changing && ticks % CHANGE_EVERY == 0) language = language == ITALIAN ? ENGLISH : ITALIAN;
	uiFrame(held, now);
	if (!uiPaused()) { uiTick(held, held & ~before); engineTick(); }
	before = held;
	ticks++;
	for (int i = engineFrameDelay(); i; i--) {
		s8 pcm[SOUND_FRAME];
		soundMix(pcm); // some scenes wait for a sound to end
		uiFrame(held, ++now);
	}
	drawScene();
	if (pans) watchView(held);
	for (int i = 1; i < NUM_ACTORS; i++) if (actors[i].room == room.num) lastSeen[i] = { room.num, actors[i].pos };
	bool talking = speech.shown && vars[V_TALK_ACTOR] != 0xFF;
	static string lastLine;
	string words = talking ? text(speech.lines) : "";
	if (words != lastLine && words.find_first_not_of(' ') != string::npos) {
		spoken++;
		if (!voiceLeft()) { mute++; if (listMute) printf("    no voice in room %d, for %d: %s\n", room.num, (int)vars[V_TALK_ACTOR], words.c_str()); }
	}
	lastLine = words;
	if (!verbose) return;
	if (room.num != lastRoom) { lastRoom = room.num; printf("    [%s room %d]\n", clockText().c_str(), lastRoom); }
	string s = speech.shown ? text(speech.lines) : "";
	if (s != said && s.find_first_not_of(' ') != string::npos) printf("    %d: %s\n", (int)vars[V_TALK_ACTOR], s.c_str());
	said = s;
}
static void press(int key) { frame(key); frame(0); }
static string signText(int i) {
	char t[256];
	return text(expand(signs[i].text, t, sizeof t));
}
static bool worldVerbs() { return control() && !conversation() && !reading() && !titleScreen() && room.num; }
static bool idle() { return worldVerbs() && !skippable() && !sentenceBusy() && !comingIn && !actors[vars[V_EGO]].moving && !uiPaused(); }
static bool choosing() {
	Verb *v[16];
	return menuOpen() && collect(v, 16);
}
// Until the player can do something, or there's something to choose. Some people go on arguing until they're interrupted.
static void settle(bool talking = false) {
	enum { RUDE = 60, SILENCE = 100 };
	for (int t = 0, calm = 0, offered = 0, silent = 0; calm < CALM; t++) {
		if (t > PATIENCE) fail("he never got to do anything");
		silent = idle() ? silent + 1 : 0;
		if (talking && silent > SILENCE) fail("nobody is talking to him");
		if (reading() && calm > 3) press(K_A);
		frame(0);
		offered = choosing() ? offered + 1 : 0;
		bool choice = offered && (!skippable() || offered > RUDE);
		calm = choice || (!talking && (idle() || reading())) ? calm + 1 : 0;
	}
}
static bool say(const std::vector<string> &options, std::vector<string> *said = 0);
// Pirates can stop him on the map of the island. He tells them that he's on his way, and tries again.
enum { MAP = 85, PIRATES = 49 };
static void passPirates() {
	settle();
	while (room.num == PIRATES) {
		settle(true);
		if (!say({ "on my way" })) fail("the pirate doesn't let him go");
		for (int t = 0; t < 600 && room.num == PIRATES; t++) frame(0);
		settle();
	}
}
// Herman Toothrot turns up in a few places on Monkey Island whenever he feels like it.
static bool sendHermanAway() {
	if (!choosing() || !say({ "Leave me alone" })) return false;
	settle();
	return true;
}
static void ready() {
	passPirates();
	sendHermanAway();
	if (choosing()) fail("there's a conversation");
}

static bool has(int obj) { return getOwner(obj) == vars[V_EGO]; }
static int roomIndex(int obj) {
	for (int i = 1; i <= room.numObjs; i++) if (room.objs[i].id == obj) return i;
	return 0;
}

// Walks one tick with the D-pad on the way that the game itself would take. A copy of Guybrush goes ahead to show it.
static bool steer(int x, int y) {
	Actor &ego = actors[vars[V_EGO]], ghost = ego;
	ghost.moving = 0;
	actorStartWalk(ghost, x, y, -1);
	Point goal = nearestWalkable(ego, x, y, 0);
	if (abs(goal.x - ego.pos.x) <= 4 && abs(goal.y - ego.pos.y) <= 2) { frame(0); return false; }
	for (int i = 0; i < 3 && ghost.moving; i++) actorWalkTick(ghost);
	int dx = ghost.pos.x - ego.pos.x, dy = ghost.pos.y - ego.pos.y, held = 0;
	if (abs(dx) * 3 >= abs(dy) && dx) held |= dx > 0 ? K_RIGHT : K_LEFT;
	if (abs(dy) * 3 >= abs(dx) && dy) held |= dy > 0 ? K_DOWN : K_UP;
	frame(held);
	return true;
}
static void go(int x, int y) {
	int r = room.num;
	Actor &ego = actors[vars[V_EGO]];
	for (int t = 0, stuck = 0; stuck < 20; t++) {
		Point was = ego.pos;
		if (t > PATIENCE) fail("he never got to (%d,%d)", x, y);
		if (!steer(x, y) || room.num != r || !control()) return;
		stuck = was.x == ego.pos.x && was.y == ego.pos.y ? stuck + 1 : 0;
	}
}

static bool choose(int obj) {
	int at = roomIndex(obj);
	if (at && (!selectable(at) || !inView(room.objs[at]))) return false;
	for (int i = 0; i < 60 && uiSelected() != obj; i++) press(K_R);
	return uiSelected() == obj;
}
// With L and R if it's on the screen, or else he has to walk closer.
static void select(int obj) {
	for (int tries = 0; tries < 60; tries++) {
		int r = room.num;
		frame(0); frame(0);
		if (choose(obj)) { frame(0); frame(0); return; }
		int i = roomIndex(obj), x, y;
		if (i) { x = room.objs[i].walk.x; y = room.objs[i].walk.y; }
		else if (obj < NUM_ACTORS && actors[obj].room == room.num) { x = actors[obj].pos.x; y = actors[obj].pos.y; }
		else fail("%d isn't in this room", obj);
		Point was = actors[vars[V_EGO]].pos;
		for (int t = 0; t < 12; t++) steer(x, y);
		if (room.num != r) fail("he left the room on the way");
		if (was.x == actors[vars[V_EGO]].pos.x && was.y == actors[vars[V_EGO]].pos.y) break;
	}
	fail("%d %s can't be selected", obj, name(obj).c_str());
}
static int wayTaken; // the last thing he walked to
static void act(int verb, int obj) {
	wayTaken = verb == VERB_WALK ? obj : 0;
	select(obj);
	u8 offered[MAX_LIST + 1];
	int n = uiVerbs(offered), at = 0;
	while (at < n && offered[at] != verb) at++;
	if (at == n && verb == VERB_OPEN && getState(obj) == 1) return;
	if (at == n) {
		string all;
		for (int i = 0; i < n; i++) all += " " + verbText(offered[i]);
		fail("the buttons only offer:%s", all.c_str());
	}
	if (!at) { press(K_A); return; }
	press(K_B);
	if (n == 2) return;
	for (int i = 1; i < at; i++) press(K_DOWN);
	press(K_A);
}
static void travel(int place) {
	for (int tries = 0; tries < 30; tries++) {
		passPirates();
		if (room.num != MAP) return;
		if (!choose(place)) continue;
		frame(0); frame(0);
		press(K_A);
		for (int t = 0; t < 600 && room.num == MAP; t++) frame(0);
	}
	fail("he never got there");
}
static void light(int item) {
	press(K_SELECT);
	if (!bag) fail("the inventory doesn't open");
	int want = 0;
	while (want < numItems && items[want] != item) want++;
	if (want == numItems) fail("he doesn't have it");
	for (int i = 0; i < numItems && bagPos / COLUMNS != want / COLUMNS; i++) press(bagPos < want ? K_DOWN : K_UP);
	for (int i = 0; i < numItems && bagPos != want; i++) press(bagPos < want ? K_RIGHT : K_LEFT);
	if (bagPos != want) fail("the inventory doesn't get to it");
}
static void take(int item) {
	if (hand == item) return;
	light(item);
	press(K_A);
	if (hand != item) fail("it doesn't get to his hand");
}
static void actOnItem(int verb, int item) {
	if (verb == VERB_USE) {
		take(item);
		if (usedWith(item)) fail("it has to be used with something");
		selected = 0;
		press(K_A);
		return;
	}
	light(item);
	if (verb == VERB_LOOK) { press(K_R); return; }
	int at = 0;
	while (at < numExtra && extra[at] != verb) at++;
	if (at == numExtra) fail("the inventory doesn't offer that");
	press(K_L);
	if (numExtra < 2) return;
	while (extraPos != at) press(K_DOWN);
	press(K_A);
}
static void combine(int item, int with) {
	take(item);
	if (has(with)) { light(with); press(K_A); return; }
	select(with);
	press(K_A);
}

// ---- Conversations ----------------------------------------------------------
static std::vector<string> split(const string &s, const string &by) {
	std::vector<string> out;
	for (size_t from = 0, to; from <= s.size(); from = to + by.size()) {
		to = s.find(by, from);
		if (to == string::npos) to = s.size();
		out.push_back(s.substr(from, to - from));
	}
	return out;
}
static int menuLine(const string &words, const std::vector<string> *except) {
	Verb *v[16];
	for (int i = 0, n = collect(v, 16); i < n; i++) {
		char t[256];
		string option = text(expand(v[i]->text, t, sizeof t));
		if (except && std::find(except->begin(), except->end(), option) != except->end()) continue;
		if (words == "*" || strcasestr(option.c_str(), words.c_str())) return i;
	}
	return -1;
}
static void pick(int at, std::vector<string> *said = 0) {
	Verb *v[16];
	int n = collect(v, 16);
	char t[256];
	string chosen = text(expand(v[at]->text, t, sizeof t));
	for (int i = 0; i < n && menuPos != at; i++) press(K_DOWN);
	if (menuPos != at) fail("the list doesn't get to that line");
	if (verbose) printf("    > %s\n", chosen.c_str());
	if (said) said->push_back(chosen);
	press(K_A);
	for (int i = 0; i < CALM; i++) frame(0);
}
static bool say(const std::vector<string> &options, std::vector<string> *said) {
	for (auto &o : options) {
		int at = menuLine(o, said);
		if (at >= 0) { pick(at, said); return true; }
	}
	return false;
}

// ---- Sword fights -----------------------------------------------------------
enum { V_INSULT = 240, V_WON = 282, V_LINES = 167, CHOOSE_REPLY = 79, B_REPLIES = 222, REPLIES = 16, LAST_INSULT = 33 };
static int replyTo(int insult) { return insult == LAST_INSULT ? (int)REPLIES : insult > REPLIES ? insult - REPLIES : insult; }
static int repliesKnown() {
	int n = 0;
	for (int i = 1; i <= REPLIES; i++) n += getBit(B_REPLIES + i);
	return n;
}
static void fight() {
	for (int rounds = 0; rounds < 200; rounds++) {
		settle();
		if (!choosing()) return;
		// The list can be longer than what's shown. The ones on the screen are in V_LINES.
		int best = -1;
		Verb *v[16];
		auto scroll = [&](int key, int from, int arrow) {
			if (!offered(arrow)) return false;
			while (menuPos != from) press(key);
			press(key);
			for (int i = 0; i < 4; i++) frame(0);
			return true;
		};
		while (scroll(K_UP, 0, VERB_EARLIER));
		do {
			int n = collect(v, 16);
			for (int i = 0; i < n; i++) {
				int id = vars[V_LINES + i];
				if (isRunning(CHOOSE_REPLY) ? id == replyTo(vars[V_INSULT]) : id <= REPLIES && !getBit(B_REPLIES + id)) best = i;
			}
		} while (best < 0 && scroll(K_DOWN, collect(v, 16) - 1, VERB_LATER));
		if (best < 0) best = 0;
		pick(best);
	}
	fail("the fight never ends");
}

// Waits on the map until pirates come by, and fights them until he knows this many answers and he's won often enough for the Sword Master.
static void train(int replies) {
	enum { WINS = 3 };
	int fights = 0;
	for (; repliesKnown() < replies || vars[V_WON] < WINS; fights++) {
		if (fights > 100) fail("he isn't learning anything, with %d answers and %d fights won", repliesKnown(), (int)vars[V_WON]);
		for (int t = 0; room.num == MAP; t++) { if (t > PATIENCE) fail("there aren't any pirates"); frame(0); }
		settle();
		if (!choosing()) fail("nobody wants to fight");
		if (!say({ "Prepare to die" })) fail("he can't start the fight");
		fight();
		if (verbose) printf("    fight %d: %d answers, %d won\n", fights + 1, repliesKnown(), (int)vars[V_WON]);
		settle();
	}
	printf("    %d fights, %d of them won\n", fights, (int)vars[V_WON]);
}

// Opens the safe in the way that the storekeeper does it: some pulls, some pushes, and then both again.
static void openSafe() {
	enum { V_TURNS = 221, HANDLE = 390, PUSH = 5, PULL = 6 };
	for (int part = 0; part < 4; part++) for (int i = vars[V_TURNS + part]; i > 0; i--) { act(part & 1 ? PUSH : PULL, HANDLE); ready(); }
}

// ---- The script -------------------------------------------------------------
static int number(const string &s) {
	char *end;
	long n = strtol(s.c_str(), &end, 10);
	if (s.empty() || *end) fail("%s should be a number", s.c_str());
	return n;
}
static int thingNamed(const std::vector<string> &w, size_t from, size_t to) {
	if (from >= to) fail("there's something missing");
	int obj = number(w[from]);
	string words;
	for (size_t i = from + 1; i < to; i++) words += (words.empty() ? "" : " ") + w[i];
	if (!strcasestr(name(obj).c_str(), words.c_str())) fail("the name of %d is \"%s\"", obj, name(obj).c_str());
	return obj;
}
static bool isTrue(const std::vector<string> &w) {
	if (w.size() != 5) fail("this should be like: %s var 100 = 1", w[0].c_str());
	int n = number(w[2]), want = number(w[4]);
	int is = w[1] == "var" ? (int)vars[n] : w[1] == "bit" ? getBit(n) : w[1] == "state" ? getState(n) : w[1] == "owner" ? getOwner(n) : w[1] == "personroom" ? actors[n].room : w[1] == "personx" ? actors[n].pos.x : w[1] == "room" ? room.num : (fail("%s?", w[1].c_str()), 0);
	return w[3] == "=" ? is == want : w[3] == "!=" ? is != want : w[3] == "<" ? is < want : w[3] == ">" ? is > want : (fail("%s?", w[3].c_str()), false);
}
static void follow(int who, int to) {
	Actor &ego = actors[vars[V_EGO]], &guide = actors[who];
	int last = 0, tries = 0;
	for (int t = 0; room.num != to; t++) {
		if (t > PATIENCE) fail("he lost %d in room %d", who, room.num);
		if (room.num == PIRATES && !guide.room) passPirates();
		if (room.num != last) { last = room.num; tries = 0; }
		Point goal = lastSeen[who].room == room.num ? lastSeen[who].at : Point();
		if (!worldVerbs()) { frame(0); continue; }
		if (guide.room == room.num) { tries = 0; if (abs(goal.x - ego.pos.x) > 40) steer(goal.x, goal.y); else frame(0); continue; }
		if (goal.x && tries < 40 && steer(goal.x, goal.y)) { tries++; continue; }
		// He's gone through the closest way out to where he was last seen.
		int best = 0, least = 0x7FFFFFFF;
		for (int i = 1; i <= room.numObjs; i++) {
			RoomObj &o = room.objs[i];
			if (!selectable(i) || !objLeadsOut(o)) continue;
			int d = abs(o.walk.x - goal.x) + 2 * abs(o.walk.y - goal.y);
			if (d < least) { least = d; best = o.id; }
		}
		if (!goal.x || !best) { frame(0); continue; }
		select(best);
		press(K_A);
		for (int i = 0; i < 150 && room.num == last; i++) frame(0);
		tries = 0;
	}
}
// The way through the caves goes along the front or along the back. This is the closest place on the other one that he can
// get to from here, or his own position if there isn't any path to it, which is easy to see in the picture.
static Point otherSide(const Actor &ego, bool back) {
	enum { BACK_Y = 53, FRONT_Y = 110, SAME = 8, FAR = 60, LONGEST = 80 };
	int y = back ? BACK_Y : FRONT_Y, least = LONGEST;
	Point best = ego.pos;
	for (int x = ego.pos.x - FAR; x <= ego.pos.x + FAR; x += 4) {
		Actor ghost = ego;
		ghost.moving = 0;
		actorStartWalk(ghost, x, y, -1);
		int ticks = 0;
		while (ghost.moving && ticks < least) { actorWalkTick(ghost); ticks++; }
		if (ticks < least && abs(ghost.pos.y - y) <= SAME) { least = ticks; best = ghost.pos; }
	}
	return best;
}
// Goes where the navigator's head points until he's in that room. All it uses is what the player sees too:
// which way Guybrush is holding the head, and the paths and caves around him.
static void followHead(int to) {
	enum { V_POINTS = 274, BIT_HELD = 426, NAVIGATOR = 293, FRONT = 2, BACK = 3 };
	static const int keys[] = { K_LEFT, K_RIGHT, K_DOWN, K_UP };
	Actor &ego = actors[vars[V_EGO]];
	if (!getBit(BIT_HELD)) { actOnItem(VERB_USE, NAVIGATOR); ready(); }
	int stuck = 0, caves = 0, last = 0, turns = 0, same = 0;
	int attempt = 0, onward = 0; // the last direction that got him anywhere
	Point around = ego.pos; // where he's been since arrived
	int arrived = ticks;
	int side = K_RIGHT, wiggles = 0; // how many times it has pointed up and down in turn, which it does where a path starts with a step up or down
	for (int t = 0; room.num != to; t++) {
		if (t > PATIENCE) fail("the head hasn't found it");
		int points = vars[V_POINTS];
		if (!worldVerbs() || points > BACK) { frame(0); continue; }
		// The two halves of the room get new paths when he goes from one to the other, and they don't always fit together. If he's ended up
		// on a piece that doesn't lead anywhere, the head points at the wall. Going back gives him other ones.
		enum { NEARBY = 20, TOO_LONG = 400 };
		if (abs(ego.pos.x - around.x) > NEARBY || abs(ego.pos.y - around.y) > NEARBY) { around = ego.pos; arrived = ticks; }
		if (ticks - arrived > TOO_LONG) {
			int back = onward == K_LEFT ? K_RIGHT : K_LEFT;
			for (int i = 0; i < 40 && room.num != to; i++) frame(back);
			around = ego.pos;
			arrived = ticks;
			stuck = turns = wiggles = 0;
			continue;
		}
		if (points + last == 1) turns++; // left and right in turn: he's in front of a cave, or walking past a path that goes up or down
		same = points == last ? same + 1 : 0;
		if (points > 1 || same > 2) turns = 0;
		if (points < FRONT) wiggles = 0; else if (points + last == FRONT + BACK) wiggles++;
		last = points;
		if (wiggles > 4) {
			for (int i = 0; i < 10 && room.num != to; i++) frame(side);
			side = side == K_RIGHT ? K_LEFT : K_RIGHT; // for the next time
			wiggles = stuck = 0;
			continue;
		}
		if ((points == BACK || stuck > 10 || turns > 1) && wayOut()) {
			caves++;
			press(K_A);
			for (int i = 0; i < 100 && (i < 10 || ego.moving); i++) frame(0);
			stuck = turns = 0;
			continue;
		}
		Point was = ego.pos;
		// The path in that direction can start a few steps ahead. If he'd have to turn back for it, it's only a bend in the one that he's on.
		if (points >= FRONT && stuck > 2) {
			Point end = otherSide(ego, points == BACK);
			int ahead = onward == K_RIGHT ? end.x - ego.pos.x : onward == K_LEFT ? ego.pos.x - end.x : 0;
			if (ahead >= 0 || stuck > 10) for (int i = 0; i < 100 && steer(end.x, end.y); i++);
			if (was.x != ego.pos.x || was.y != ego.pos.y) { stuck = 0; continue; }
		}
		if (stuck > 3 && stuck < 20) {
			for (int i = 0; i < 6 && room.num != to; i++) frame(onward);
			if (was.x != ego.pos.x || was.y != ego.pos.y) { stuck = 0; continue; }
		}
		if (turns > 1) {
			bool front = ego.pos.y > 100, halfway = !front && ego.pos.y > 60;
			Point end = otherSide(ego, front || (halfway && attempt++ % 2));
			for (int i = 0; i < 100 && steer(end.x, end.y); i++);
			turns = 0;
			continue;
		}
		frame(stuck > 20 ? keys[points] | (stuck / 10 % 2 ? K_UP : K_DOWN) : keys[points]);
		stuck = was.x == ego.pos.x && was.y == ego.pos.y ? stuck + 1 : 0;
		if (!stuck) { onward = keys[points]; if (points < FRONT) side = onward; }
	}
	if (verbose) printf("    through %d caves\n", caves);
}
static void run(std::vector<string> w) {
	const string c = w[0];
	string rest = order.size() > c.size() ? order.substr(c.size() + 1) : "";
	if (c == "==") { printf("%s  %s\n", clockText().c_str(), rest.c_str()); return; }
	if (c == "wait") { for (int i = number(rest); i > 0; i--) frame(0); return; }
	if (c == "shot") { shot(rest); return; }
	if (c == "read") {
		auto shown = [&] { for (int i = 0; i < numSigns; i++) if (signs[i].text && strcasestr(signText(i).c_str(), rest.c_str())) return true; return false; };
		for (int t = 0; !shown(); t++) { if (t > PATIENCE) fail("that never appeared"); frame(0); }
		return;
	}
	if (c == "until") { for (int t = 0; !isTrue(w); t++) { if (t > PATIENCE) fail("it never happened"); frame(0); } return; }
	if (c == "own" || c == "lost") {
		int obj = thingNamed(w, 1, w.size());
		for (int t = 0; has(obj) != (c == "own"); t++) { if (t > 100) fail(c == "own" ? "he doesn't have it" : "he still has it"); frame(0); }
		return;
	}
	if (c == "skip") {
		for (int t = 0; !canSkip(); t++) { if (t > PATIENCE) fail("there's nothing to skip"); frame(0); }
		press(K_L | K_R);
		return;
	}
	if (c == "room") {
		auto there = [&] { for (size_t i = 1; i < w.size(); i += 2) if (room.num == number(w[i])) return true; return false; };
		for (int t = 0; !there(); t++) { if (t > 2 * PATIENCE) fail("he never got there"); if (reading()) press(K_A); frame(0); if (sendHermanAway() && wayTaken && !there()) act(VERB_WALK, wayTaken); }
		passPirates();
		if (!there()) fail("he's somewhere else already");
		return;
	}
	if (c == "say") { settle(true); if (!say(split(rest, " | "))) fail("nobody offers that line"); return; }
	if (c == "chat") {
		auto options = split(rest, " | ");
		std::vector<string> said;
		settle(true);
		while (choosing()) {
			if (!say(options, &said)) fail("there's nothing left to say");
			settle();
		}
		return;
	}
	if (c == "fight") { fight(); return; }
	ready();
	if (c == "safe") { openSafe(); return; }
	if (c == "train") { train(number(rest)); return; }
	if (c == "go") { go(number(w.at(1)), number(w.at(2))); return; }
	if (c == "cross") {
		const RoomObj &o = room.objs[roomIndex(number(w.at(1)))];
		int was = room.num, to = number(w.at(3)), x = o.x + o.w / 2, y = o.y + o.h / 2;
		for (int t = 0; room.num == was; t++) { if (t > PATIENCE) fail("he can't get across"); if (!steer(x, y)) frame(!o.y ? K_UP : o.y + o.h >= room.height ? K_DOWN : !o.x ? K_LEFT : K_RIGHT); }
		if (room.num != to) fail("he ended up in room %d", room.num);
		return;
	}
	if (c == "follow") { follow(number(w.at(1)), number(w.at(3))); return; }
	if (c == "head") { followHead(number(w.at(2))); return; }
	if (c == "enter") {
		int obj = thingNamed(w, 1, w.size());
		if (!getState(obj)) { act(VERB_OPEN, obj); ready(); }
		act(VERB_WALK, obj);
		for (int i = 0; i < CALM; i++) frame(0);
		return;
	}
	auto other = std::find(w.begin(), w.end(), "or");
	if (other != w.end()) {
		int at = roomIndex(number(w.at(1)));
		if (at && selectable(at)) w.erase(other, w.end()); else w.erase(w.begin(), other + 1);
	}
	int verb = 0;
	for (int i = 0; i < NUM_NAMES; i++) if (verbNames[i] && w[0] == verbNames[i]) verb = i;
	if (!verb) fail("there's no step called %s", c.c_str());
	size_t with = 0;
	for (size_t i = 3; i < w.size(); i++) if ((w[i] == "on" || w[i] == "with" || w[i] == "to" || w[i] == "in") && i + 1 < w.size() && isdigit(w[i + 1][0])) with = i;
	int obj = thingNamed(w, 1, with ? with : w.size());
	if (with) combine(obj, thingNamed(w, with + 1, w.size()));
	else if (has(obj)) actOnItem(verb, obj);
	else if (verb == VERB_WALK && room.num == MAP) { travel(obj); return; }
	else act(verb, obj);
	for (int i = 0; i < CALM; i++) frame(0);
}

// The variables, bits, objects and place that a step left behind, to compare with another run or another interpreter.
static void writeState() {
	Actor &ego = actors[vars[V_EGO]];
	fprintf(states, "%d %s\nroom %d at %d %d\nhas", line, order.c_str(), room.num, ego.pos.x, ego.pos.y);
	for (int i = 1, obj; (obj = carriedItem(i)); i++) fprintf(states, " %d", obj);
	fprintf(states, "\nbits");
	for (int i = 0; i < NUM_BITS; i++) if (getBit(i)) fprintf(states, " %d", i);
	fprintf(states, "\nvars");
	for (int i = 0; i < NUM_VARS; i++) if (vars[i]) fprintf(states, " %d=%d", i, (int)vars[i]);
	fprintf(states, "\nstates");
	for (int i = 1; i < pack.numObjects; i++) if (getState(i)) fprintf(states, " %d=%d", i, getState(i));
	fprintf(states, "\n");
}

int main(int argc, char **argv) {
	if (argc < 3) return 2;
	setvbuf(stdout, 0, _IOLBF, 0);
	int seed = 0;
	for (int i = 3; i < argc; i++) {
		const char *a = argv[i];
		if (!strcmp(a, "-v")) verbose = true;
		else if (!strcmp(a, "-q")) quietSteps = true;
		else if (!strcmp(a, "-m")) listMute = true;
		else if (!strcmp(a, "-h")) listHints = true;
		else if (!strcmp(a, "-c")) changing = true;
		else if (!strcmp(a, "-t")) dialogue = TEXT_ONLY;
		else if (!strncmp(a, "-s", 2)) seed = atoi(a + 2);
		else if (!strncmp(a, "-d", 2)) dir = a + 2;
		else if (!strncmp(a, "-l", 2)) loadPhrases(a + 2);
		else if (!strncmp(a, "-p", 2)) { if (!(pans = fopen(a + 2, "w"))) { perror(a + 2); return 1; } }
		else if (!strncmp(a, "-w", 2)) { if (!(states = fopen(a + 2, "w"))) { perror(a + 2); return 1; } }
		else return 2;
	}
	FILE *f = fopen(argv[1], "rb");
	if (!f) { perror(argv[1]); return 1; }
	fseek(f, 0, SEEK_END);
	long size = ftell(f);
	rewind(f);
	u8 *data = (u8 *)malloc(size);
	if (fread(data, 1, size, f) != (size_t)size) return 1;
	fclose(f);

	f = fopen(argv[2], "r");
	if (!f) { perror(argv[2]); return 1; }
	std::vector<string> steps;
	std::vector<int> match; // for each if and while, where its end is, and the other way around
	std::vector<size_t> open;
	char buf[1024];
	while (fgets(buf, sizeof buf, f)) {
		string s = buf;
		size_t end = s.find('#');
		if (end != string::npos) s.resize(end);
		while (!s.empty() && isspace((u8)s.back())) s.pop_back();
		s.erase(0, s.find_first_not_of(" \t"));
		steps.push_back(s);
		match.push_back(-1);
		if (!strncmp(s.c_str(), "if ", 3) || !strncmp(s.c_str(), "while ", 6)) open.push_back(steps.size() - 1);
		if (s == "end") {
			if (open.empty()) { printf("line %zu: there's nothing to end\n", steps.size()); return 1; }
			match[open.back()] = steps.size() - 1;
			match.back() = open.back();
			open.pop_back();
		}
	}
	fclose(f);
	if (!open.empty()) { printf("line %zu: there's no end for this\n", open.back() + 1); return 1; }

	engineInit(data);
	if (!english.empty()) {
		if (!hasLanguage(ITALIAN)) { printf("this pack is only in English\n"); return 1; }
		language = ITALIAN;
	}
	for (int i = 0; i < seed; i++) randomNr(1);
	engineStart(true, 0);
	for (size_t i = 0, count = 0; i < steps.size(); i++) {
		order = steps[i];
		line = i + 1;
		if (order.empty()) continue;
		if (++count > 20000) fail("this goes on forever");
		std::vector<string> w;
		for (auto &s : split(order, " ")) if (!s.empty()) w.push_back(s);
		if (!quietSteps && w[0] != "==") printf("  %4d %s\n", line, order.c_str());
		if (w[0] == "if" || w[0] == "while") { settle(); if (!isTrue(w)) i = match[i]; }
		else if (w[0] == "end") { if (!strncmp(steps[match[i]].c_str(), "while", 5)) i = match[i] - 1; }
		else run(w);
		if (states) writeState();
		static int lastHint = -1;
		int h = listHints && canAdvise() ? findHint() : lastHint;
		if (h != lastHint) printf("  %4d room %d, hint %d: %s\n", line, room.num, h + 1, h < 0 ? "none" : hintText(h, hintSteps(h) - 1));
		lastHint = h;
	}
	if (pans) {
		endPan();
		countPans("There and back, by room and reasons:", bounces);
		countPans("Small ones, by room and reason:", nudges);
	}
	printf("%s  The end of the script, after %d ticks\n", clockText().c_str(), ticks);
	if (listMute) printf("  %d of %d spoken lines didn't have a voice\n", mute, spoken);
	if (!quietSteps) describe();
	shot("end");
	return 0;
}
