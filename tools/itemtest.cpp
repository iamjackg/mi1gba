// Tries the inventory, the verbs and skipping lines on a PC, with the same buttons that the player has.
//
//   itemtest PACK                          runs all of the checks below
//   itemtest PACK ROOM ITEM,ITEM STEP ...  starts in a room with these things and does these steps
//   itemtest PACK -lFILE ...               the same in Italian, with the list of phrases that tools/phrases.py makes
//
// Steps are take:ITEM (A in the inventory), look:ITEM (R), more:ITEM (L), on:OBJECT (selects it with R, and
// presses A), other:OBJECT (the same with B, which does the other verb or opens the list), said:WORD (checks whether that was
// said since the last time), press:BUTTONS (A B S=Select T=Start r l u d, and + for L and R together), hold:BUTTON (for 20 ticks, or for as many as you put after it, like hold:r110), wait:TICKS, own:ITEM and
// lost:ITEM (check whether the player has it), room:ROOM (checks where he is), reach:ROOM (waits until he gets there on his own) and say:DIGITS (chooses these lines,
// one after the other, until the conversation ends). skip:LINES waits for that many lines and presses A and then
// B in each one, and checks that only B skips it. tap:BUTTONS (T B L +) is like press:, but doesn't wait for the game to settle.
// skippable: checks whether there's a cutscene to skip. scene: waits for a cutscene that can be skipped. paused:, delay:, music:,
// page:WORDS waits for a text with these words, like in the credits, and checks that it starts with them.
// signs:COUNT checks how many pieces of text there are in the picture, and restarting: whether the game would start again. reset:4 presses A, B, Select and Start together, and reset:3 leaves out Start.
// shot:FILE writes a picture of the screen, and choice: waits until there are lines to choose from.
// unseen:TICKS checks for how long Guybrush has been outside of the screen while the player controls him, and flights:COUNT how many times the
// bird behind the kitchen has come back from a flight.
// selected:OBJECT checks what's selected, and column:X how far from the left side of the room he is.
// hint:NUMBER checks which hint fits, with the numbers that playthrough -h uses, and step: which part of it is on the screen, from 1.
// badge: checks the badge of the first saved game, as a number (see src/save.h). sfx:, voices:, dialogue: (0 for both, 1 for voices and 2 for text), language: (0 for English and 1 for Italian) and speaker: check whether the game is waiting, and the settings of the pause menu. playing:SOUND and quiet:SOUND check the sound, and talking:1 or talking:0 whether there's a voice. What's said is printed.
//
// SPDX-License-Identifier: GPL-3.0-or-later
#include "../src/save.h"
#include "phrases.h"
#include <stdio.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <unistd.h>

extern "C" {
void plat_fatal(const char *m, int a, int b) { printf("  stopped: %s (%d, %d)\n", m, a, b); fflush(stdout); _exit(1); }
void plat_copy(void *d, const void *s, int n) { memcpy(d, s, n); }
void plat_clear(void *d, int n) { memset(d, 0, n); }
}

enum { SETTLE = 60, PATIENCE = 600, PAGES = 3000 };
static u32 now;
static int before;
static char heard[4096]; // everything that was said, for said:
static int unseen, flights; // for the steps with those names
static void frame(int held) {
	enum { V_FLIGHTS = 272, EDGES = 8 };
	static char said[256];
	uiFrame(held, now);
	if (!uiPaused()) { uiTick(held, held & ~before); engineTick(); }
	before = held;
	for (int i = engineFrameDelay(); i; i--) {
		s8 pcm[SOUND_FRAME];
		soundMix(pcm); // some scenes wait for a sound to end
		uiFrame(held, ++now);
	}
	drawScene();
	const Actor &ego = actors[vars[V_EGO]];
	int x = ego.pos.x - viewX;
	if (cursorState > 0 && userPut > 0 && ego.room == room.num && ego.visible && (x < EDGES || x > (int)SCREEN_W - (int)EDGES)) unseen++;
	if (vars[V_FLIGHTS] > flights) flights = vars[V_FLIGHTS];
	if (speech.shown && strcmp(said, speech.lines)) {
		strcpy(said, speech.lines);
		for (char *p = said; *p; p++) if (*p == '\n') *p = ' ';
		printf("  %s\n", said);
		std::string words = english.empty() ? said : translated(said);
		if (strlen(heard) + words.size() + 2 < sizeof heard) strcat(strcat(heard, words.c_str()), " ");
		strcpy(said, speech.lines);
	}
}
static void press(int key) { frame(key); frame(0); }
static bool control() { return cursorState > 0 && userPut > 0; }
// Whether the usual verbs are there, which they aren't in conversations.
static bool verbShown() {
	for (Verb &v : verbs) if (v.id == 7 && !v.saved && v.mode == 1) return control();
	return false;
}
static void settle() {
	for (int i = 0; i < SETTLE; i++) frame(0);
	for (int i = 0; i < PATIENCE && (!control() || speech.shown || sentenceBusy()); i++) frame(0);
}
static void fail(const char *step) { printf("  FAILED at %s\n", step); fflush(stdout); _exit(1); }

static void shot(const char *file) {
	FILE *f = fopen(file, "wb");
	if (!f) { perror(file); _exit(1); }
	fprintf(f, "P6 %d %d 255\n", SCREEN_W, SCREEN_H);
	for (u8 p : screen) {
		u16 c = palette[p];
		u8 color[3] = { (u8)((c & 31) << 3), (u8)((c >> 5 & 31) << 3), (u8)((c >> 10 & 31) << 3) };
		fwrite(color, 1, 3, f);
	}
	fclose(f);
}
static void inBag(const char *step, int item, int key) {
	press(K_SELECT);
	if (!uiPaused()) fail(step);
	int count = 0, want = -1;
	for (int obj; (obj = carriedItem(count + 1)); count++) if (obj == item) want = count;
	if (want < 0) fail(step);
	for (int i = 0; i < count; i++) press(K_LEFT);
	for (int i = 0; i < count; i++) press(K_UP);
	for (int i = 0; i < want / 5; i++) press(K_DOWN);
	for (int i = 0; i < want % 5; i++) press(K_RIGHT);
	press(key);
}
static void skipLines(const char *step, int lines) {
	for (int waited = 0; lines; waited++) {
		if (waited > 4 * PATIENCE) fail(step);
		if (!lineShown()) { frame(0); continue; }
		char line[256];
		strcpy(line, speech.lines);
		press(K_A);
		frame(0);
		if (!lineShown() || strcmp(line, speech.lines)) fail(step);
		press(K_B);
		if (lineShown() && !strcmp(line, speech.lines)) fail(step);
		lines--;
		waited = 0;
	}
}
static void run(char **steps, int n) {
	for (int i = 0; i < n; i++) {
		const char *s = steps[i], *colon = strchr(s, ':');
		if (!colon) fail(s);
		int arg = atoi(colon + 1);
		auto is = [&](const char *name) { return !strncmp(s, name, colon - s) && !name[colon - s]; };
		if (is("take")) inBag(s, arg, K_A);
		else if (is("look")) { inBag(s, arg, K_R); settle(); }
		else if (is("more")) { inBag(s, arg, K_L); if (!uiPaused()) settle(); }
		else if (is("signs")) { if (numSigns != arg) { printf("  %d signs\n", numSigns); fail(s); } }
		else if (is("unseen")) { if (unseen != arg) { printf("  not on the screen for %d ticks\n", unseen); fail(s); } }
		else if (is("flights")) { if (flights != arg) { printf("  %d flights\n", flights); fail(s); } }
		else if (is("restarting")) { if (restartWanted != !!arg) fail(s); }
		else if (is("reset")) press(K_A | K_B | K_SELECT | (arg == 4 ? K_START : 0));
		else if (is("shot")) shot(colon + 1);
		else if (is("choice")) {
			for (int t = 0; t < 10 * PATIENCE && !(control() && !verbShown()); t++) frame(0);
			if (!control() || verbShown()) fail(s);
			for (int t = 0; t < 10; t++) frame(0); // for the rest of the lines
		}
		else if (is("wait")) for (int t = 0; t < arg; t++) frame(0);
		else if (is("skip")) skipLines(s, arg);
		else if (is("own")) { if (getOwner(arg) != vars[V_EGO]) fail(s); }
		else if (is("lost")) { if (getOwner(arg) == vars[V_EGO]) fail(s); }
		else if (is("page")) {
			auto page = [] { return !speech.shown ? "" : english.empty() ? speech.lines : translated(speech.lines); };
			for (int t = 0; page().find(colon + 1) == std::string::npos; t++) { if (t > PAGES) fail(s); frame(0); }
			if (page().find(colon + 1)) fail(s);
		}
		else if (is("said")) { if (!strstr(heard, colon + 1)) fail(s); heard[0] = 0; }
		else if (is("on") || is("other")) {
			frame(0); frame(0);
			for (int t = 0; t < 40 && uiSelected() != arg; t++) press(K_R);
			if (uiSelected() != arg) fail(s);
			frame(0); frame(0);
			press(is("on") ? K_A : K_B);
			if (i + 1 == n || strncmp(steps[i + 1], "skip:", 5)) settle();
		} else if (is("press")) {
			const char *keys = "ABSTrludRL";
			for (const char *p = colon + 1; *p; p++) {
				if (*p == '+') press(K_L | K_R);
				else if (strchr(keys, *p)) press(1 << (strchr(keys, *p) - keys));
			}
			if (!uiPaused()) settle();
		} else if (is("hold")) {
			const char *keys = "ABSTrludRL";
			for (int t = 0, ticks = colon[2] ? atoi(colon + 2) : 20; t < ticks; t++) frame(1 << (strchr(keys, colon[1]) - keys));
			settle();
		} else if (is("scene")) {
			for (int t = 0; t < 4 * PATIENCE && (control() || !canAbortCutscene()); t++) frame(0);
			if (control() || !canAbortCutscene()) fail(s);
		} else if (is("tap")) { // like press, without waiting for him to be done
			for (const char *p = colon + 1; *p; p++) press(*p == '+' ? K_L | K_R : *p == 'T' ? K_START : *p == 'L' ? K_L : K_B);
		} else if (is("skippable")) { if (canAbortCutscene() != !!arg) fail(s); }
		else if (is("paused")) { if (uiPaused() != !!arg) fail(s); }
		else if (is("playing")) { if (!soundRunning(arg)) fail(s); }
		else if (is("quiet")) { if (soundRunning(arg)) fail(s); }
		else if (is("delay")) { if (vars[V_CHARINC] != arg) fail(s); }
		else if (is("music")) { if (soundVolume(MUSIC) != arg) fail(s); }
		else if (is("voices")) { if (soundVolume(VOICES_VOLUME) != arg) fail(s); }
		else if (is("language")) { if (language != arg) fail(s); }
		else if (is("dialogue")) { if (dialogue != arg) fail(s); }
		else if (is("talking")) { if ((voiceLeft() > 0) != arg) fail(s); }
		else if (is("sfx")) { if (soundVolume(EFFECTS_VOLUME) != arg) fail(s); }
		else if (is("speaker")) { if (soundOnSpeaker() != !!arg) fail(s); }
		else if (is("badge")) { SaveInfo info; if (!saveInfo(0, info) || info.badge != arg) fail(s); }
		else if (is("selected")) { if (uiSelected() != arg) { printf("  it's %d\n", uiSelected()); fail(s); } }
		else if (is("column")) { int x = actors[vars[V_EGO]].pos.x; if (x != arg) { printf("  he's at %d\n", x); fail(s); } }
		else if (is("hint")) { if (findHint() + 1 != arg) { printf("  it's %d\n", findHint() + 1); fail(s); } }
		else if (is("step")) { if (uiHintStep() != arg) fail(s); }
		else if (is("room")) { if (room.num != arg) fail(s); }
		else if (is("reach")) { for (int t = 0; t < 4 * PATIENCE && room.num != arg; t++) frame(0); if (room.num != arg) fail(s); }
		else if (is("say")) {
			for (const char *p = colon + 1; *p && !verbShown(); p++) {
				for (int u = 0; u < PATIENCE && !verbShown() && !(control() && !speech.shown); u++) frame(0);
				if (verbShown()) break;
				for (int u = '1'; u < *p; u++) press(K_DOWN);
				press(K_A);
				for (int u = 0; u < 10; u++) frame(0);
			}
			for (int u = 0; u < PATIENCE && !verbShown(); u++) frame(0);
		}
		else fail(s);
	}
}
enum { TITLE = 0 }; // instead of a room, to start from the beginning of the game
static int test(const char *name, int start, const char *items, char **steps, int n) {
	fflush(stdout);
	int pid = fork(), status;
	if (!pid) {
		alarm(60);
		printf("%s\n", name);
		engineStart(start == TITLE, start);
		for (const char *p = items; p && *p; p = strchr(p, ',') ? strchr(p, ',') + 1 : 0) giveItem(atoi(p));
		if (start != TITLE) settle();
		run(steps, n);
		printf("  ok\n");
		fflush(stdout);
		_exit(0);
	}
	waitpid(pid, &status, 0);
	return status != 0;
}

static const char *const LANGUAGE_CHECK = "change the language in the pause menu"; // only for packs with more than one
static const struct { const char *name; int room; const char *items, *steps[12]; } checks[] = {
	{ "look at the chicken", 38, "377", { "look:377", "own:377" } },
	{ "use the breath mints on their own", 38, "395", { "take:395", "press:A", "own:395" } },
	{ "take the chicken and put it back", 38, "377", { "take:377", "press:B", "look:377" } },
	{ "close the inventory with B, and still have the fish in his hand", 57, "568", { "take:568", "press:SB", "on:655", "lost:568" } },
	{ "open the cereal, and get the key", 38, "164", { "more:164", "own:157" } },
	{ "fill a mug with grog, and pour it into another one with four buttons", 41, "362,363", { "take:362", "on:569", "wait:80", "press:SASA", "wait:20", "lost:362", "own:363" } },
	{ "push the wimpy little idol in the inventory, from its list", 38, "761", { "more:761", "press:A", "said:garbage" } },
	{ "give the fish to the troll", 57, "568", { "take:568", "on:655", "lost:568" } },
	{ "give the breath mints to the prisoner", 31, "395", { "take:395", "on:405", "own:395" } },
	{ "use the chicken on the cable", 48, "377", { "take:377", "on:601", "own:377" } },
	{ "give the pot to the Fettucini Brothers, who are only actors", 52, "567", { "on:621", "say:112111", "room:51", "take:567", "on:3", "lost:567" } },
	{ "give the breath mints to Herman, who's only an actor", 1, "314,395", { "hold:r", "wait:300", "say:141141", "take:395", "on:7", "lost:395" } },
	{ "give a banana to the monkey, who's only an actor", 21, "265", { "take:265", "on:2", "lost:265" } },
	{ "skip the lines of a pirate who isn't an actor", 28, "", { "on:330", "skip:2" } },
	{ "skip the cook's lines while he's in the kitchen", 28, "", { "hold:r", "hold:r", "hold:r", "on:316", "skip:2" } },
	{ "walk to the sun, which is the only other verb", 15, "", { "other:179", "said:Walk", "on:179", "said:blind" } },
	{ "pick up the chickens, which have one answer for everything", 29, "", { "other:369", "said:salmonella" } },
	{ "look at the cable, which has an answer for that", 48, "", { "other:603", "said:weight" } },
	{ "push the wimpy little idol, which is the third verb", 69, "", { "other:761", "press:ddA", "said:garbage" } },
	{ "close the list of the safe without choosing", 30, "", { "other:389", "press:dB", "hold:l", "on:389" } },
	{ "change everything in the pause menu", 38, "", { "press:TlldllldlldldrrldA", "delay:5", "music:3", "sfx:8", "voices:9", "dialogue:1", "speaker:0", "paused:1", "press:B", "paused:0" } },
	{ LANGUAGE_CHECK, 38, "", { "press:Tuul", "language:0", "press:r", "language:1", "press:r", "language:1", "press:A", "language:0", "press:rB", "language:1", "press:TuulB", "language:0" } },
	{ "hear a voice on its row of the pause menu", 38, "", { "press:Tdd", "talking:0", "press:d", "talking:1", "press:d", "talking:0", "press:u", "talking:1", "press:T", "talking:0" } },
	{ "stop at the ends of the pause menu", 38, "", { "press:Trrrrrrrrrrrrdrrrrrdllllllllllllur", "delay:0", "music:10", "sfx:0", "press:T", "paused:0" } },
	{ "show our own page of the credits on its own", TITLE, "", { "page:CD-ROM Conversion", "page:Game Boy Advance", "page:Background Art", "page:Original Music" } },
	{ "pause the title screen, and skip it with L and R", TITLE, "", { "scene:", "tap:T", "paused:1", "tap:T", "paused:0", "tap:L", "skippable:1", "tap:+", "skippable:0", "wait:300", "room:38" } },
	{ "watch the whole arrival, get to the dock through Part One, and read the poster", TITLE, "", { "scene:", "tap:+", "reach:38", "reach:96", "reach:33", "wait:120", "on:429", "said:one candidate" } },
	{ "stop the campfire in the pause menu, and play a song on the music row", 38, "", { "playing:98", "press:T", "quiet:98", "quiet:101", "press:d", "playing:101", "press:d", "quiet:101", "press:T", "playing:98", "quiet:101" } },
	{ "save, give the fish away, and get it back by loading", 57, "568", { "press:TuAAA", "paused:0", "take:568", "on:655", "lost:568", "press:TurAA", "paused:0", "own:568" } },
	{ "replace a saved game, but only after saying yes", 57, "568", { "press:TuAAA", "take:568", "on:655", "press:TuABT", "press:TuAABT", "press:TurAA", "own:568", "take:568", "on:655", "press:TuAAAA", "press:TurAA", "lost:568" } },
	{ "add a badge after saving, change it on the load screen, and keep it after saving again", 38, "", { "press:TuAAR", "press:rRA", "badge:18", "press:A", "paused:0", "press:TurARdB", "badge:18", "press:RdLA", "badge:10", "press:BluAAA", "badge:10" } },
	{ "go back to the pause menu after saving, or to the game", 38, "", { "press:TuAAB", "paused:1", "press:B", "paused:0", "press:TuAAA", "paused:1", "press:A", "paused:0" } },
	{ "take the badge off", 38, "", { "press:TuAARA", "badge:1", "press:RlA", "badge:0", "press:A", "paused:0" } },
	{ "read the recipe, and close it with A and with B", 38, "85", { "look:85", "room:84", "signs:16", "press:A", "room:38", "signs:0", "look:85", "press:B", "room:38" } },
	{ "read the dance steps", 38, "442", { "look:442", "wait:3", "room:63", "signs:10", "press:A", "room:38", "signs:0" } },
	{ "put the poodles to sleep, and make the notice go away by walking", 36, "566,689", { "on:466", "hold:l", "on:431", "room:36", "take:689", "take:566", "wait:40", "take:566", "on:467", "signs:8", "hold:l", "signs:0" } },
	{ "scroll through the insults, and lose to the Sword Master", 113, "", { "hold:r", "hold:r", "hold:r", "on:744", "choice:", "press:A", "wait:40", "choice:", "press:dddddddduuuuuuuuA", "said:TIP", "say:11111111", "room:61" } },
	{ "wake up upside down in the circus", 52, "567", { "on:621", "say:112111", "take:567", "wait:3", "on:3", "choice:", "press:dA", "wait:20", "said:helmet?" } },
	{ "read the controls page, and go back or close the menu from there", 38, "", { "press:TurA", "paused:1", "press:B", "paused:1", "press:AA", "paused:1", "press:AT", "paused:0" } },
	{ "go through the steps of a hint, and find it at the same one later", 33, "", { "hint:5", "press:TS", "step:1", "press:l", "step:1", "press:rrr", "step:3", "press:lS", "paused:1", "press:TTS", "step:2" } },
	{ "close a hint with B, and with Start", 33, "", { "press:TS", "step:1", "press:B", "step:0", "paused:1", "press:ST", "step:0", "paused:0" } },
	{ "get another hint after giving the fish away, and the old one back by loading", 57, "568", { "press:TuAAA", "hint:52", "take:568", "on:655", "hint:206", "press:TurAA", "hint:52" } },
	{ "have no hints on the title screen", TITLE, "", { "scene:", "tap:T", "press:S", "step:0", "paused:1" } },
	{ "restart with A, B, Select and Start, but not with only three of them", 38, "", { "reset:3", "restarting:0", "reset:4", "restarting:1" } },
	{ "restart from the pause menu, but only after saying yes", 38, "", { "press:TurrAB", "restarting:0", "paused:1", "press:AA", "restarting:1", "paused:0" } },
	{ "walk through the curtain and back, without losing sight of him", 28, "", { "hold:r80", "hold:l100", "hold:r15", "unseen:0" } },
	{ "do the same in the fortune teller's house", 29, "", { "hold:r60", "hold:l60", "unseen:0" } },
	{ "ask the lookout a question that's divided into two lines", 38, "", { "on:489", "say:111111111", "said:obviously blind" } },
	{ "keep walking onto the plank, which makes the bird fly for longer each time", 41, "", { "hold:r", "on:564", "hold:r115", "flights:4" } },
	{ "walk away from the end of the dock, where the camera is held back", 83, "", { "on:905", "room:33", "hold:l200", "on:426", "room:38" } },
	{ "stop at the front door of the SCUMM Bar, and look down at the pirate next to it", 28, "", { "hold:l150", "column:68", "selected:315", "hold:d10", "selected:342", "hold:l5", "selected:315" } },
	{ "stop at the kitchen door from the SCUMM Bar", 28, "", { "hold:r300", "column:593", "selected:316" } },
	{ "stop at the door in the kitchen, and fill a mug at the barrel next to it", 41, "362", { "hold:r", "hold:l100", "column:51", "selected:570", "hold:d", "selected:569", "take:362", "selected:569", "press:A", "said:mug" } },
	{ "walk up to the chickens in the voodoo shop", 29, "", { "hold:l150", "hold:d30", "hold:l40", "selected:368" } },
	{ "walk through the archway in the town, and away from it on the other side", 34, "", { "hold:l300", "column:413", "on:436", "hold:l60", "on:431", "room:36" } },
	{ "walk from the beach to the next part of the map of Monkey Island, and back", 20, "", { "on:261", "room:2", "hold:u30", "hold:l30", "hold:u40", "hold:l60", "hold:u60", "room:3", "hold:d60", "room:2" } },
	{ "take the tools while the ghost guard is snoring", 71, "", { "wait:60", "other:788", "own:788" } },
	{ "open the pause menu from the inventory, and keep the fish", 57, "568", { "take:568", "press:ST", "paused:1", "press:B", "paused:0", "on:655", "lost:568" } },
};

int main(int argc, char **argv) {
	if (argc < 2) return 2;
	FILE *f = fopen(argv[1], "rb");
	if (!f) { perror(argv[1]); return 1; }
	fseek(f, 0, SEEK_END);
	long size = ftell(f);
	rewind(f);
	u8 *data = (u8 *)malloc(size);
	if (fread(data, 1, size, f) != (size_t)size) return 1;
	fclose(f);
	engineInit(data);
	if (argc > 2 && !strncmp(argv[2], "-l", 2)) { // the list of phrases, to play in Italian
		loadPhrases(argv[2] + 2);
		if (!hasLanguage(ITALIAN)) { printf("this pack is only in English\n"); return 1; }
		language = ITALIAN;
		argv[2] = argv[1];
		argc--, argv++;
	}
	if (argc > 4) return test("steps", atoi(argv[2]), argv[3], argv + 4, argc - 4);
	int failed = 0;
	for (auto &c : checks) {
		if (!strcmp(c.name, LANGUAGE_CHECK) && !hasLanguage(ITALIAN)) continue;
		int n = 0;
		while (n < 12 && c.steps[n]) n++;
		failed += test(c.name, c.room, c.items, (char **)c.steps, n);
	}
	printf("%d failed\n", failed);
	return failed != 0;
}
