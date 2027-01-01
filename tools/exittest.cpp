// Tries the ways out of every room on a PC: exittest PACK
// With "near" after the pack, it tries everything else: exittest PACK near
// With "verbs", it lists what A and B do with each thing: exittest PACK verbs
// With "maze", it walks around the rooms that open and close their walkboxes: exittest PACK maze
//
// For each one, it starts the game in that room, puts the player a few steps away from the exit, and presses A
// up to three times: closed doors need two. It prints a line for each, with "ok" if he went somewhere else.
// The game is often in a state that can't happen when it's played, so not all of the others are bugs.
//
// "near" puts him where he'd stand to use each thing, and says "ok" if that selects it.
//
// "maze" walks between all of the open walkboxes of 12 random layouts of the maze in hell, and of the captain's
// cabin. It says "ok" if he never went through a closed one, and if he always got as far as he could: when he can
// go from A to B and from B to C, he should be able to go from A to C.
//
// SPDX-License-Identifier: GPL-3.0-or-later
#include "../src/scumm.h"
#include <stdio.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <unistd.h>

extern "C" {
void plat_fatal(const char *m, int a, int b) { printf("stopped: %s (%d, %d)\n", m, a, b); fflush(stdout); _exit(1); }
void plat_copy(void *d, const void *s, int n) { memcpy(d, s, n); }
void plat_clear(void *d, int n) { memset(d, 0, n); }
}

enum { SETTLE = 160, WAIT = 150, BOX_INVISIBLE = 0x80 };
static u32 now;
static void tick(int held) {
	static int before;
	uiFrame(held, now);
	uiTick(held, held & ~before);
	before = held;
	engineTick();
	for (int i = engineFrameDelay(); i; i--) uiFrame(held, ++now);
}
static void name(int obj, char *out, int size) { expand(objName(obj), out, size); }

static void tryExit(int start, int index) {
	engineStart(false, start);
	for (int i = 0; i < SETTLE; i++) tick(0);
	if (room.num != start || index > room.numObjs || !objLeadsOut(room.objs[index])) return;
	RoomObj o = room.objs[index];
	char t[64], other[64] = "";
	name(o.id, t, sizeof t);
	if (!t[0]) return;
	printf("room %d, %d %s: ", start, o.id, t);
	if (!objTouchable(index)) { printf("hidden\n"); return; }
	if (cursorState <= 0 || userPut <= 0) { printf("no control\n"); return; }
	Actor &ego = actors[vars[V_EGO]];
	int x = o.walk.x < 16 ? 16 : o.walk.x > room.width - 16 ? room.width - 16 : (int)o.walk.x;
	Point p = nearestWalkable(ego, x + (x < room.width / 2 ? 8 : -8), o.walk.y, 0);
	actorPut(ego, p.x, p.y, room.num);
	vars[V_CAMERA_X] = p.x;
	for (int i = 0; i < SETTLE; i++) tick(0);
	int got = uiSelected();
	if (!got) { printf("NO ARROW at (%d,%d)\n", ego.pos.x, ego.pos.y); return; }
	if (got != o.id) name(got, other, sizeof other);
	p = ego.pos;
	for (int press = 1; press <= 3; press++) {
		tick(K_A);
		tick(0);
		for (int i = 0; i < WAIT; i++) {
			tick(0);
			int dx = ego.pos.x - p.x, dy = ego.pos.y - p.y;
			if (room.num != start || (room.num && dx * dx + dy * dy > 100 * 100)) {
				printf("ok, to room %d after %d", room.num, press);
				if (other[0]) printf(" (the arrow was for %d %s)", got, other);
				printf("\n");
				return;
			}
		}
	}
	printf("STILL THERE at (%d,%d), selected %d %s\n", ego.pos.x, ego.pos.y, got, other);
}

static void tryThing(int start, int index) {
	engineStart(false, start);
	for (int i = 0; i < SETTLE; i++) tick(0);
	if (room.num != start || room.height > SCREEN_H - BAR_H || index > room.numObjs || objLeadsOut(room.objs[index])) return;
	RoomObj o = room.objs[index];
	char t[64], other[64] = "nothing";
	name(o.id, t, sizeof t);
	if (!t[strspn(t, " ")] || !o.w || !o.h || getOwner(o.id) != 15 || !objTouchable(index) || cursorState <= 0 || userPut <= 0) return;
	printf("room %d, %d %s: ", start, o.id, t);
	Actor &ego = actors[vars[V_EGO]];
	Point p = nearestWalkable(ego, o.walk.x, o.walk.y, 0);
	actorPut(ego, p.x, p.y, room.num);
	vars[V_CAMERA_X] = p.x;
	for (int i = 0; i < SETTLE; i++) tick(0);
	int got = uiSelected();
	if (got == o.id) { printf("ok\n"); return; }
	if (got) name(got, other, sizeof other);
	int dx = p.x - o.walk.x, dy = p.y - o.walk.y;
	printf("%s at (%d,%d)%s\n", other, ego.pos.x, ego.pos.y, dx * dx + dy * dy > 40 * 40 ? ", can't get there" : "");
}

// Goes through everything that R selects in a room, from where the game puts him.
static void listVerbs(int start) {
	engineStart(false, start);
	for (int i = 0; i < SETTLE; i++) tick(0);
	if (room.num != start || room.height > SCREEN_H - BAR_H || cursorState <= 0 || userPut <= 0) return;
	bool seen[1024] = {};
	for (int x = 160; x < room.width + 160; x += 160) {
		for (int i = 0; i < 2 * room.numObjs; i++) {
			vars[V_CAMERA_X] = camX = x < room.width - 160 ? x : room.width > 320 ? room.width - 160 : 160;
			tick(K_R);
			tick(0);
			tick(0);
			int obj = uiSelected();
			if (!obj || seen[obj]) continue;
			seen[obj] = true;
			char t[64];
			u8 ids[10];
			name(obj, t, sizeof t);
			int n = uiVerbs(ids);
			printf("room %d, %d %s:", start, obj, t);
			for (int j = 0; j < n; j++) {
				t[0] = 0;
				for (Verb &v : verbs) if (v.id == ids[j] && !v.saved && v.text) expand(v.text, t, sizeof t);
				printf("%s %s", j == 1 ? " |" : j ? "," : "", t);
			}
			printf("\n");
		}
	}
}

static void walkBoxes(int start, int layout) {
	for (int i = 0; i < layout; i++) randomNr(10);
	engineStart(false, start);
	for (int i = 0; i < 60; i++) engineTick();
	if (room.num != start) return;
	Point middle[64];
	int open[64], n = 0, arrived = 0, closed = 0, endless = 0, missed = 0;
	static bool got[64][64];
	Actor &e = actors[vars[V_EGO]];
	for (int i = 1; i < room.numBoxes; i++) {
		int x = 0, y = 0;
		for (int k = 0; k < 4; k++) { x += rds16(room.boxes + i * 20 + k * 4); y += rds16(room.boxes + i * 20 + k * 4 + 2); }
		middle[i] = { (s16)(x / 4), (s16)(y / 4) };
		if (!(room.boxFlags[i] & BOX_INVISIBLE) && inBox(i, middle[i].x, middle[i].y)) open[n++] = i;
	}
	for (int a = 0; a < n; a++) for (int b = 0; b < n; b++) {
		int from = open[a], to = open[b], t = 0;
		if (from == to) { got[a][b] = true; continue; }
		actorPut(e, middle[from].x, middle[from].y, room.num);
		if (e.walkbox != from) continue;
		actorStartWalk(e, middle[to].x, middle[to].y, -1);
		bool through = false;
		for (; t < 800 && e.moving; t++) {
			actorWalkTick(e);
			if (e.walkbox < room.numBoxes && room.boxFlags[e.walkbox] & BOX_INVISIBLE) through = true;
		}
		got[a][b] = inBox(to, e.pos.x, e.pos.y);
		arrived += got[a][b];
		closed += through;
		endless += t == 800;
	}
	for (int a = 0; a < n; a++) for (int b = 0; b < n; b++) for (int c = 0; c < n; c++)
		if (got[a][b] && got[b][c] && !got[a][c]) { missed++; break; }
	printf("room %d, layout %d: %d of %d walks arrived, %d went through closed boxes, %d never ended, %d gave up%s\n", start, layout,
		arrived, n * (n - 1), closed, endless, missed, n > 1 && !closed && !endless && !missed ? ", ok" : "");
}

int main(int argc, char **argv) {
	if (argc < 2) return 2;
	bool near = argc > 2 && !strcmp(argv[2], "near"), list = argc > 2 && !strcmp(argv[2], "verbs");
	FILE *f = fopen(argv[1], "rb");
	if (!f) { perror(argv[1]); return 1; }
	fseek(f, 0, SEEK_END);
	long size = ftell(f);
	rewind(f);
	u8 *data = (u8 *)malloc(size);
	if (fread(data, 1, size, f) != (size_t)size) return 1;
	fclose(f);
	engineInit(data);
	int jobs = sysconf(_SC_NPROCESSORS_ONLN), running = 0;
	setvbuf(stdout, 0, _IOFBF, 1 << 16);
	if (argc > 2 && !strcmp(argv[2], "maze")) {
		for (int i = 0; i < 13; i++) if (!fork()) { alarm(60); i ? walkBoxes(39, i) : walkBoxes(7, 0); fflush(stdout); _exit(0); }
		while (wait(0) > 0) {}
		return 0;
	}
	for (int r = 1; r < pack.numRooms; r++) {
		if (!pack.rooms[r]) continue;
		int objects = 0;
		const u8 *base = pack.base + pack.rooms[r];
		while (findBlock(base, TAG('O', 'B', 'C', 'D'), objects)) objects++;
		for (int i = 1; i <= (list ? 1 : objects); i++) {
			if (running >= jobs) { wait(0); running--; }
			if (!fork()) { alarm(20); list ? listVerbs(r) : near ? tryThing(r, i) : tryExit(r, i); fflush(stdout); _exit(0); }
			running++;
		}
	}
	while (wait(0) > 0) {}
	return 0;
}
