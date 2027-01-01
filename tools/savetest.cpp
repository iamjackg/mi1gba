// Checks saving and loading on a PC.
//
//   savetest PACK [RUNS]
//
// Each run plays with random buttons for a while, starting in a different place, and saves. Then it goes on in two ways, with the same buttons: one
// carries on as if nothing had happened, and the other one starts the game again, plays something else, and loads. At the end, both
// have to be the same, down to the last byte. After that come the ways in which writing to the memory can go wrong.
//
// SPDX-License-Identifier: GPL-3.0-or-later
#include "../src/flash_host.h"
#include <initializer_list>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

extern "C" {
void plat_fatal(const char *m, int a, int b) { printf("stopped: %s (%d, %d) in room %d\n", m, a, b, room.num); fflush(stdout); _exit(2); }
void plat_copy(void *d, const void *s, int n) { memcpy(d, s, n); }
void plat_clear(void *d, int n) { memset(d, 0, n); }
}

static u8 *data;
static u32 now = 1000, dice;
static int before;
static int roll(int n) { dice = dice * 1103515245 + 12345; return (dice >> 16) % n; }
static void frame(int held) {
	uiFrame(held, now);
	if (!uiPaused()) { uiTick(held, held & ~before); engineTick(); }
	before = held;
	for (int i = engineFrameDelay(); i; i--) {
		s8 pcm[SOUND_FRAME];
		soundMix(pcm);
		uiFrame(held, ++now);
	}
	drawScene();
	unpackAhead();
}
static void play(int ticks) {
	static const int keys[] = { K_A, K_A, K_A, K_R, K_L, K_UP, K_DOWN, K_LEFT, K_RIGHT, K_B, K_SELECT, K_L | K_R };
	for (int t = 0; t < ticks;) {
		for (int n = 1 + roll(5); n--; t++) frame(0);
		int key = keys[roll(12)];
		for (int n = 1 + roll(8); n--; t++) frame(key);
	}
	frame(0);
}
static void begin(int start) {
	engineInit(data);
	engineStart(!start, start);
}
static void fail(const char *what) { printf("FAILED: %s, in room %d\n", what, room.num); fflush(stdout); _exit(1); }
static void openPause() { frame(K_START); frame(0); if (!uiPaused()) fail("the menu didn't open"); }
static void resume() { frame(K_START); frame(0); }

// Runs something in a copy of this process, and returns what it exits with.
template <typename F> static int apart(F f) {
	fflush(stdout);
	int pid = fork(), status;
	if (!pid) { alarm(120); f(); fflush(stdout); _exit(0); }
	waitpid(pid, &status, 0);
	return WIFEXITED(status) ? WEXITSTATUS(status) : 99;
}
static void readFile(const char *name, u8 *out) {
	FILE *f = fopen(name, "rb");
	if (!f || fread(out, 1, 128 * 1024, f) != 128 * 1024) { perror(name); exit(1); }
	fclose(f);
}
enum { SLOT = 2, STATE = 32 + 96 + sizeof(Picture), FIRST = SAVE_SECTOR, BLOCK = 3 * SAVE_SECTOR }; // STATE: after the header, the badges and the picture
struct Shared { int largest, failed; }; // between the processes
static Shared *shared;
static bool roundTrip(int run) {
	static const int rooms[] = { 0, 38, 33, 28, 41, 52, 57, 29, 30, 31, 48, 21, 1, 69, 39, 7, 53, 35, 58, 70 };
	int start = rooms[run % 20], ticks = 50 + run * 37 % 700;
	char files[3][64];
	const char *names[] = { "saved", "on", "loaded" };
	for (int i = 0; i < 3; i++) snprintf(files[i], sizeof files[i], "build/savetest-%d-%s.sav", run, names[i]);
	auto finish = [&](const char *file) {
		dice = run * 7 + 1;
		play(400);
		for (int i = 0; i < flashSize; i += SAVE_SECTOR) plat_saveErase(i); // so both write to the same block
		openPause();
		if (!uiSave(SLOT)) fail("couldn't save at the end");
		if (!flashStore(file)) fail("couldn't write the file");
	};
	int result = apart([&] {
		begin(start);
		dice = run + 1;
		play(ticks);
		openPause();
		if (!uiSave(SLOT)) fail("couldn't save");
		flashStore(files[0]);
		resume();
		finish(files[1]);
	});
	if (result) { printf("run %d, from room %d: exit %d before loading\n", run, start, result); return false; }
	result = apart([&] {
		begin(rooms[(run * 3 + 5) % 20]);
		dice = run + 1000;
		play(200);
		flashLoad(files[0]);
		openPause();
		if (!uiLoad(SLOT)) fail("couldn't load");
		if (uiPaused()) fail("the menu is still open");
		frame(0); frame(0); // like resume()
		finish(files[2]);
	});
	static u8 a[128 * 1024], b[128 * 1024];
	if (result) { printf("run %d, from room %d: exit %d after loading\n", run, start, result); return false; }
	readFile(files[1], a);
	readFile(files[2], b);
	int length = rd32(a + FIRST + 12);
	for (int l = shared->largest; length > l && !__atomic_compare_exchange_n(&shared->largest, &l, length, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);) {}
	for (int i = 0; i < length + STATE; i++) if (a[FIRST + i] != b[FIRST + i]) {
		static u8 x[2][64 * 1024];
		memset(x, 0, sizeof x);
		int n = 0;
		for (int k = 0; k < 2; k++) {
			const u8 *from = (k ? b : a) + FIRST;
			n = 0;
			for (const u8 *p = from + STATE, *end = p + rd32(from + 12); p < end; p++) if (*p) x[k][n++] = *p; else n += *++p;
		}
		printf("run %d, from room %d after %d ticks: different at", run, start, ticks);
		for (int j = 0, shown = 0; j < n && shown < 12; j++) if (x[0][j] != x[1][j]) { printf(" %d (%d, %d)", j, x[0][j], x[1][j]); shown++; }
		printf(" of %d\n", n);
		return false;
	}
	for (auto &f : files) unlink(f);
	return true;
}

static void check(bool ok, const char *what) { if (!ok) fail(what); }
static void slots() {
	begin(38);
	play(50);
	openPause();
	SaveInfo info;
	check(saveSlots() == 9, "9 slots in 128 KB");
	check(!saveInfo(0, info) && !uiLoad(0), "an empty slot");
	for (int i = 0; i < 9; i++) check(uiSave(i), "saving in all of the slots");
	for (int round = 0; round < 30; round++) check(uiSave(4), "saving in the same slot again");
	for (int i = 0; i < 9; i++) check(saveInfo(i, info) && info.fit == FITS && info.room == 38, "all of the slots are still there");
	check(!uiSave(9) && !uiSave(-1), "slots that don't exist");
	// The power goes out after every possible number of bytes. The slot has to have either the old game or the new one.
	saveInfo(4, info);
	u32 old = info.sequence;
	int needed;
	auto measure = [&] { // how much power a save takes: one for each byte and each sector
		long from = flashWrites;
		check(uiSave(4), "saving again");
		needed = flashWrites - from + (int)BLOCK / (int)SAVE_SECTOR;
		saveInfo(4, info);
	};
	measure();
	check(info.sequence > old, "a newer game");
	for (int power = 0; power < needed; power += power < needed - 60 ? 97 : 1) {
		old = info.sequence;
		flashPower = power;
		check(!uiSave(4), "saving without power");
		flashPower = -1;
		check(saveInfo(4, info) && info.sequence == old && info.fit == FITS, "the old game after losing power");
		if (power % 5 == 0) { check(uiLoad(4), "loading the old game after losing power"); frame(0); openPause(); measure(); }
	}
	check(uiSave(4), "saving after losing power");
	// Damaged saves can't be loaded, and leave the game as it was.
	saveInfo(4, info);
	for (int i = 0; i < 10; i++) {
		u8 zero = 0, magic[8];
		u32 at = FIRST + i * BLOCK;
		plat_saveRead(at, magic, 8);
		if (rd32(magic + 4) == info.sequence) plat_saveWrite(at + STATE + 700, &zero, 1), plat_saveWrite(at + STATE + 701, &zero, 1), plat_saveWrite(at + STATE + 702, &zero, 1);
	}
	check(!uiLoad(4) && uiPaused(), "loading a damaged game");
	resume();
	check(!uiPaused(), "going on after that");
	for (int size : { 0, 32, 64 }) {
		flashSize = size * 1024;
		check(saveSlots() == (size == 64 ? 4 : size ? 1 : 0), "slots in smaller memories");
	}
	flashSize = 32 * 1024;
	for (int i = 0; i < flashSize; i += SAVE_SECTOR) plat_saveErase(i);
	openPause();
	check(uiSave(0) && uiSave(0) && uiLoad(0), "saving in 32 KB");
}
// Saved games from other versions can't be loaded either, and the menu says why.
static void versions() {
	begin(38);
	play(50);
	openPause();
	enum { GAME = 8, VERSION = 24, CHECK = 28 }; // where they are in the header
	static const struct { int at; SaveFit fit; const char *what; } others[] = {
		{ GAME, OTHER_SCRIPTS, "a game from other scripts" }, { VERSION, NEWER_FORMAT, "a game from a newer version" } };
	for (auto &o : others) {
		for (int i = 0; i < flashSize; i += SAVE_SECTOR) plat_saveErase(i);
		check(uiSave(0), "saving before changing the header");
		u8 sector[SAVE_SECTOR];
		plat_saveRead(FIRST, sector, sizeof sector);
		sector[o.at]++;
		u32 sum = 0;
		for (int i = 0; i < CHECK; i++) {
			sum ^= sector[i];
			for (int bit = 0; bit < 8; bit++) sum = sum >> 1 ^ (sum & 1 ? 0xEDB88320 : 0);
		}
		memcpy(sector + CHECK, &sum, sizeof sum);
		plat_saveErase(FIRST);
		plat_saveWrite(FIRST, sector, SAVE_FREE);
		SaveInfo info;
		check(saveInfo(0, info) && info.fit == o.fit, o.what);
		check(!uiLoad(0) && uiPaused(), o.what);
	}
}
static void badges() {
	begin(38);
	play(50);
	openPause();
	SaveInfo info;
	check(!setBadge(3, 5), "a badge without a game");
	check(uiSave(3) && uiSave(5) && saveInfo(3, info) && !info.badge, "no badge yet");
	int n = 0;
	for (; setBadge(3, n % 90 + 1); n++) check(saveInfo(3, info) && info.badge == n % 90 + 1, "changing the badge");
	check(n == 96, "changing it 96 times");
	check(setBadge(3, info.badge), "the same badge doesn't need space");
	check(uiSave(3) && saveInfo(3, info) && info.badge == (n - 1) % 90 + 1, "keeping the badge after saving again");
	check(setBadge(3, 0) && saveInfo(3, info) && !info.badge && uiSave(3) && saveInfo(3, info) && !info.badge, "taking it off");
	check(saveInfo(5, info) && !info.badge, "the other game doesn't have one");
	check(setBadge(3, 7) && uiLoad(3), "loading a game with a badge");
}
static void settings() {
	begin(38);
	frame(0);
	int usual = soundVolume(MUSIC);
	loadSettings();
	check(vars[V_CHARINC] == 3 && soundVolume(MUSIC) == usual, "no settings yet");
	for (int i = 0; i < 1200; i++) { // more than fit in a sector
		vars[V_CHARINC] = i % 10;
		soundSetVolume(MUSIC, i % 11);
		soundSetVolume(VOICES_VOLUME, i % 7);
		soundSetSpeaker(i & 1);
		dialogue = i % DIALOGUES;
		language = hasLanguage(i / 3 % LANGUAGES) ? i / 3 % LANGUAGES : 0;
		int chosen = language;
		saveSettings();
		long from = flashWrites;
		saveSettings();
		check(flashWrites == from, "not writing settings that haven't changed");
		vars[V_CHARINC] = 1;
		soundSetVolume(MUSIC, 1);
		soundSetVolume(VOICES_VOLUME, 10);
		soundSetSpeaker(true);
		dialogue = BOTH;
		language = 0;
		loadSettings();
		check(vars[V_CHARINC] == i % 10 && soundVolume(MUSIC) == i % 11 && soundVolume(VOICES_VOLUME) == i % 7 && soundOnSpeaker() == (i & 1) && dialogue == i % DIALOGUES && language == chosen, "settings");
	}
}

int main(int argc, char **argv) {
	if (argc < 2) return 2;
	FILE *f = fopen(argv[1], "rb");
	if (!f) { perror(argv[1]); return 1; }
	fseek(f, 0, SEEK_END);
	long size = ftell(f);
	rewind(f);
	data = (u8 *)malloc(size);
	if (fread(data, 1, size, f) != (size_t)size) return 1;
	fclose(f);
	shared = (Shared *)mmap(0, sizeof(Shared), PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
	int runs = argc > 2 ? atoi(argv[2]) : 100, jobs = sysconf(_SC_NPROCESSORS_ONLN) / 2;
	if (jobs < 1) jobs = 1;
	setvbuf(stdout, 0, _IOLBF, 0);
	for (int j = 0; j < jobs + 4; j++) {
		if (fork()) continue;
		int failed = 0;
		if (j == jobs) failed = apart(slots) != 0;
		else if (j == jobs + 1) failed = apart(settings) != 0;
		else if (j == jobs + 2) failed = apart(versions) != 0;
		else if (j > jobs) failed = apart(badges) != 0;
		else for (int i = j; i < runs; i += jobs) failed += !roundTrip(i);
		__atomic_add_fetch(&shared->failed, failed, __ATOMIC_SEQ_CST);
		_exit(0);
	}
	while (wait(0) > 0) {}
	printf("%d failed. The largest save has %d of %d bytes\n", shared->failed, shared->largest + STATE, BLOCK);
	return shared->failed != 0;
}
