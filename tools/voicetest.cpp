// Checks the voices in the arrival at the lookout, on a PC:
//
//   voicetest PACK
//
// The pack has to be one with voices. Lines are counted from the first one that Guybrush says there.
//
// SPDX-License-Identifier: GPL-3.0-or-later
#include "../src/flash_host.h"
#include <stdio.h>
#include <stdlib.h>
#include <string>
#include <sys/wait.h>
#include <unistd.h>

extern "C" {
void plat_fatal(const char *m, int a, int b) { printf("FATAL: %s (%d, %d)\n", m, a, b); exit(1); }
void plat_copy(void *d, const void *s, int n) { memcpy(d, s, n); }
void plat_clear(void *d, int n) { memset(d, 0, n); }
}

enum { SLOT = 2, HEARD = 30, QUIET = 3, LONG = 150, LISTEN = 30, SKIP = K_L | K_R }; // volumes go up to 128, and LONG is in 60ths of a second
static u32 now = 1000;
static std::string *recorded; // what comes out of the speaker, or null
static int before, failed;
// Returns how loud the loudest sample was.
static int play(int ticks, int held = 0) {
	int loudest = 0;
	while (ticks--) {
		uiFrame(held, now);
		if (!uiPaused()) { uiTick(held, held & ~before); engineTick(); }
		before = held;
		for (int i = engineFrameDelay(); i; i--) {
			s8 pcm[SOUND_FRAME];
			soundMix(pcm);
			if (recorded) recorded->append((const char *)pcm, sizeof pcm);
			for (int v : pcm) if (abs(v) > loudest) loudest = abs(v);
			uiFrame(held, ++now);
		}
		drawScene();
	}
	return loudest;
}
static void press(int key) { play(1, key); play(1); }
static void check(bool ok, const char *what) {
	printf("%s: %s\n", ok ? "ok" : "FAILED", what);
	failed += !ok;
}
static std::string shown() { return lineShown() ? speech.lines : ""; }
static void waitForLine(int count) {
	std::string last = shown();
	for (int ticks = 0; count && ticks < 1000; ticks++) {
		play(1);
		if (shown() == last) continue;
		last = shown();
		if (last != "") count--;
	}
	if (count) plat_fatal("nobody is talking", count, room.num);
}

int main(int argc, char **argv) {
	FILE *f = argc > 1 ? fopen(argv[1], "rb") : 0;
	if (!f) return 2;
	fseek(f, 0, SEEK_END);
	long size = ftell(f);
	rewind(f);
	u8 *data = (u8 *)malloc(size);
	if (fread(data, 1, size, f) != (size_t)size) return 1;
	fclose(f);
	soundSetSpeaker(false);
	engineInit(data);
	engineStart(true);
	soundSetVolume(MUSIC, 0);
	play(20);
	press(SKIP); // the credits

	waitForLine(2);
	std::string saved = shown();
	check(play(5) > HEARD, "lines have a voice");
	press(K_START);
	check(uiPaused() && play(20) < QUIET, "it stops while the menu is open");
	check(uiSave(SLOT), "saving in the middle of a line");
	press(K_START);
	check(play(3) > HEARD && shown() == saved, "it goes on when the menu closes");

	// The line goes on in a copy of this program too, where the menu never opens.
	do waitForLine(1); while (voiceLeft() < LONG);
	play(3);
	int ends[2];
	if (pipe(ends)) return 1;
	std::string sound, expected;
	auto listen = [&](int first) { recorded = &sound; play(1, first); play(LISTEN); recorded = 0; };
	pid_t copy = fork();
	if (!copy) {
		listen(0);
		FILE *out = fdopen(ends[1], "wb");
		bool ok = fwrite(sound.data(), 1, sound.size(), out) == sound.size() && !fclose(out);
		_exit(!ok);
	}
	close(ends[1]);
	char part[4096];
	for (ssize_t n; (n = read(ends[0], part, sizeof part)) > 0;) expected.append(part, n);
	close(ends[0]);
	int status;
	waitpid(copy, &status, 0);
	int left = voiceLeft();
	press(K_START);
	for (int i = 0; i < 3; i++) press(K_DOWN);
	check(play(5) > HEARD && voiceLeft() < LONG, "the volume of the voices has an example");
	press(K_UP);
	check(play(5) < QUIET, "the example stops on the next row");
	press(K_DOWN);
	play(5);
	listen(K_START);
	check(!status && sound == expected, "after the example, the line goes on from where it was");
	check(left > voiceLeft(), "and it isn't the example");

	waitForLine(2);
	play(3);
	std::string skipped = shown();
	press(K_B);
	check(shown() != skipped, "B skips a line");

	waitForLine(3);
	press(K_START);
	check(uiLoad(SLOT), "loading");
	check(play(4) < QUIET && shown() == saved, "the line that was saved is only on the screen");
	waitForLine(1);
	check(play(3) > HEARD, "the next one has a voice");

	waitForLine(1);
	check(play(3) > HEARD && !lineHidden(), "lines are heard and written at first");
	auto choose = [](int button) { press(K_START); for (int i = 0; i < 4; i++) press(K_DOWN); press(button); press(K_START); };
	choose(K_RIGHT);
	check(dialogue == VOICES_ONLY && play(3) > HEARD && lineHidden(), "choosing the voices hides the line that's being said");
	soundSetVolume(VOICES_VOLUME, 0);
	check(!lineHidden(), "lines are written if the voices can't be heard");
	soundSetVolume(VOICES_VOLUME, MAX_VOLUME);
	do waitForLine(1); while (voiceLeft() < LONG);
	std::string same = shown();
	check(play(3) > HEARD && lineHidden(), "the next line is only heard");
	choose(K_RIGHT);
	check(dialogue == TEXT_ONLY && play(3) < QUIET && lineShown() && !lineHidden(), "choosing the text stops the voice");
	choose(K_LEFT);
	check(dialogue == VOICES_ONLY && shown() == same && !lineHidden(), "a line that lost its voice stays on the screen");
	choose(K_RIGHT);
	waitForLine(1);
	check(play(3) < QUIET && lineShown() && !lineHidden(), "the next line is only written");
	choose(K_A);
	check(dialogue == BOTH, "A goes back to the first choice");

	waitForLine(1);
	play(1, SKIP);
	play(3);
	check(play(10) < QUIET && !lineShown(), "skipping the scene stops the voice");
	free(data);
	printf("%d failed\n", failed);
	return failed != 0;
}
