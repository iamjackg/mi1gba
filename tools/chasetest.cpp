// Follows the shopkeeper from the High Street to the Sword Master's house on a PC, with the same buttons that the player has, and checks
// that he's in the picture for as long as the original's 320 pixels show him.
//
//   chasetest PACK [DIR]   writes a picture of every room to DIR when he's just about to leave it
//
// SPDX-License-Identifier: GPL-3.0-or-later
#include "../src/scumm.cpp" // for runScript()
#include "../src/save.h"
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

extern "C" {
void plat_fatal(const char *m, int a, int b) { printf("stopped: %s (%d, %d)\n", m, a, b); fflush(stdout); _exit(1); }
void plat_copy(void *d, const void *s, int n) { memcpy(d, s, n); }
void plat_clear(void *d, int n) { memset(d, 0, n); }
}

enum { KEEPER = 11, FOLLOW = 67, HIGH_STREET = 34, MAP = 85, FOREST = 200, HOUSE = 61, PATIENCE = 2500 };
// The exits of the rooms on the way.
static const struct { int room, exit; } ways[] = {
	{ 34, 433 }, { 35, 450 }, { 33, 426 }, { 38, 487 }, { 85, 911 }, { 218, 685 }, { 215, 685 }, { 203, 687 }, { 202, 687 }, { 205, 688 }, { 217, 685 }, { 209, 687 },
};
static u32 now;
static int before;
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
}
static void shot(const char *dir, int num) {
	char name[256];
	snprintf(name, sizeof name, "%s/%03d.ppm", dir, num);
	FILE *f = fopen(name, "wb");
	if (!f) { perror(name); exit(1); }
	fprintf(f, "P6 %d %d 255\n", SCREEN_W, SCREEN_H);
	for (u8 p : screen) {
		u16 c = palette[p];
		u8 color[3] = { (u8)((c & 31) << 3), (u8)((c >> 5 & 31) << 3), (u8)((c >> 10 & 31) << 3) };
		fwrite(color, 1, 3, f);
	}
	fclose(f);
}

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
	engineStart(false, HIGH_STREET);
	for (int i = 0; i < 60; i++) frame(0);
	s32 args[NUM_LOCALS] = { HIGH_STREET };
	runScript(FOLLOW, false, false, args);

	int last = 0, ticks = 0, shown = 0, seen = 0, missed = 0, gone = 0, waiting = 0, stuck = 0, tries = 0, goalX = 0, goalY = 0;
	bool known = false;
	Point was = {};
	const Actor &ego = actors[vars[V_EGO]], &keeper = actors[KEEPER];
	for (int t = 0; t < PATIENCE; t++) {
		if (room.num != last) {
			if (last) printf("room %3d: %3d of %3d ticks\n", last, seen, shown);
			last = room.num;
			if (last == HOUSE) break;
			ticks = shown = seen = gone = waiting = stuck = tries = 0;
			known = false;
		}
		bool here = keeper.room == room.num, control = cursorState > 0 && userPut > 0;
		if (here) { goalX = keeper.dest.x; goalY = keeper.dest.y; known = true; gone = 0; }
		else gone++;
		// Walk to where he went, and then use the exit.
		int x = goalX - ego.pos.x, y = goalY - ego.pos.y, held = 0;
		if (known && abs(x) > 10) held |= x > 0 ? K_RIGHT : K_LEFT;
		if (known && abs(y) > 4) held |= y > 0 ? K_DOWN : K_UP;
		if (waiting) { waiting--; held = 0; }
		stuck = held && was.x == ego.pos.x && was.y == ego.pos.y ? stuck + 1 : 0;
		was = ego.pos;
		int exit = 0;
		for (auto &w : ways) if (w.room == room.num) exit = w.exit;
		bool there = !held || stuck > 5 || tries || (gone > 60 && (room.num == MAP || room.num > FOREST));
		if (!waiting && control && !here && there) {
			if (uiSelected() == exit) { waiting = 100; tries = 0; frame(K_A); }
			else frame(++tries & 1 ? K_R : 0);
		} else frame(control ? held : 0);

		if (room.num != last || keeper.room != room.num || !ticks++) continue; // the first picture is still from before he's placed
		if (keeper.pos.x <= camX - 160 || keeper.pos.x >= camX + 160) continue;
		shown++;
		if (keeper.pos.x >= viewX && keeper.pos.x < viewX + SCREEN_W) seen++;
		else missed++;
		if (argc > 2) shot(argv[2], room.num);
	}
	bool arrived = room.num == HOUSE;
	if (!arrived) printf("he only got to room %d\n", room.num);
	printf("%d ticks when he should have been in the picture\n", missed);
	return missed || !arrived;
}
