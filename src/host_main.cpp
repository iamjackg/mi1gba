// Runs the interpreter on a PC without a window, for testing.
//
//   scumm-host PACK OUT_DIR TICKS [-t] [-n] [-rROOM] [-iITEM ...] [-fFILE] [-l] [EVENT ...]
//
// -t prints the actors' and engine's state as it changes, -n skips the title
// and the arrival scene, and -r does too, but starts in another room.
// -i gives the player a thing, by its object number, and -f keeps the save memory in a file. -l plays in Italian. The sound goes to OUT_DIR/sound.raw (mono, signed 8-bit,
// 18157 Hz). Events are TICK:KEYS (held for that tick, e.g. 40:A or 40-60:RIGHT)
// or TICK:shot, which writes OUT_DIR/TICK.ppm.
#include "flash_host.h"
#include <stdio.h>
#include <stdlib.h>

extern "C" {
void plat_fatal(const char *m, int a, int b) { fprintf(stderr, "FATAL: %s (%d, %d)\n", m, a, b); exit(1); }
void plat_copy(void *d, const void *s, int n) { memcpy(d, s, n); }
void plat_clear(void *d, int n) { memset(d, 0, n); }
}

static void shot(const char *dir, int tick) {
	char name[256];
	snprintf(name, sizeof name, "%s/%05d.ppm", dir, tick);
	FILE *f = fopen(name, "wb");
	if (!f) { perror(name); exit(1); }
	fprintf(f, "P6 %d %d 255\n", SCREEN_W, SCREEN_H);
	for (int i = 0, down = shakeOffset(tick * 2) * SCREEN_W; i < SCREEN_W * SCREEN_H; i++) {
		u16 c = palette[i + down < SCREEN_W * SCREEN_H ? screen[i + down] : 0];
		u8 rgb[3] = { (u8)((c & 31) << 3), (u8)((c >> 5 & 31) << 3), (u8)((c >> 10 & 31) << 3) };
		fwrite(rgb, 1, 3, f);
	}
	fclose(f);
}

int main(int argc, char **argv) {
	if (argc < 4) return 2;
	FILE *f = fopen(argv[1], "rb");
	if (!f) { perror(argv[1]); return 1; }
	fseek(f, 0, SEEK_END);
	long size = ftell(f);
	rewind(f);
	u8 *data = (u8 *)malloc(size);
	if (fread(data, 1, size, f) != (size_t)size) return 1;
	fclose(f);
	bool trace = false, intro = true, italian = false;
	const char *saves = 0;
	int first = 4, start = LOOKOUT, items[40], numItems = 0;
	for (; first < argc && argv[first][0] == '-'; first++) {
		if (argv[first][1] == 't') { trace = true; continue; }
		if (argv[first][1] == 'i') { if (numItems < 40) items[numItems++] = atoi(argv[first] + 2); continue; }
		if (argv[first][1] == 'f') { saves = argv[first] + 2; continue; }
		if (argv[first][1] == 'l') { italian = true; continue; }
		intro = false;
		if (argv[first][1] == 'r') start = atoi(argv[first] + 2);
	}

	if (saves) flashLoad(saves);
	engineInit(data);
	if (italian && hasLanguage(ITALIAN)) language = ITALIAN;
	engineStart(intro, start);
	for (int i = 0; i < numItems; i++) giveItem(items[i]);
	int chosen = language;
	loadSettings();
	if (italian) language = chosen;
	char soundName[256];
	snprintf(soundName, sizeof soundName, "%s/sound.raw", argv[2]);
	FILE *sound = fopen(soundName, "wb");
	if (!sound) { perror(soundName); return 1; }
	int ticks = atoi(argv[3]), prev = 0;
	u32 now = 0;
	const char *keys[] = { "A", "B", "SELECT", "START", "RIGHT", "LEFT", "UP", "DOWN", "R", "L" };
	char last[256] = "";
	for (int t = 0; t < ticks; t++) {
		int held = 0;
		bool snap = false;
		for (int i = first; i < argc; i++) {
			int a, b;
			char *colon = strchr(argv[i], ':');
			if (!colon) continue;
			if (sscanf(argv[i], "%d-%d:", &a, &b) != 2) a = b = atoi(argv[i]);
			if (t < a || t > b) continue;
			if (!strcmp(colon + 1, "shot")) snap = true;
			for (int k = 0; k < 10; k++) if (!strcmp(colon + 1, keys[k])) held |= 1 << k;
		}
		uiFrame(held, now);
		if (!uiPaused()) { uiTick(held, held & ~prev); engineTick(); }
		prev = held;
		for (int i = engineFrameDelay(); i; i--) {
			s8 pcm[SOUND_FRAME];
			soundMix(pcm);
			fwrite(pcm, 1, sizeof pcm, sound);
			uiFrame(held, ++now);
		}
		drawScene();
		unpackAhead();
		if (snap) shot(argv[2], t);
		if (trace) {
			char now[256];
			Actor &e = actors[1];
			snprintf(now, sizeof now, "room %d cam %d view %d put %d/%d verbscript %d talk %d ego (%d,%d) box %d scale %d face %d mov %d frame %d sel %d",
				room.num, camX, viewX, cursorState, userPut, vars[V_VERB_SCRIPT], speech.shown ? vars[V_TALK_ACTOR] : 0,
				e.pos.x, e.pos.y, e.walkbox, e.scalex, e.facing, e.moving, e.frame, uiSelected());
			if (strcmp(now, last)) { printf("%5d %s\n", t, now); strcpy(last, now); }
		}
	}
	if (saves && !flashStore(saves)) { perror(saves); return 1; }
	return 0;
}
