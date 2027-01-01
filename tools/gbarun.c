// Runs a ROM without a window, for testing.
//
//   gbarun ROM OUT_DIR FRAMES [save=FILE] [watch=ADDRESS,...] [EVENT ...]
//
// The save memory is kept in FILE, which can be up to 128 KB. Without it, it's empty and it's forgotten at the end.
// Events are FRAME:KEYS (e.g. 400:A, held for 8 frames, or 400-500:RIGHT) and
// FRAME:shot, which writes OUT_DIR/FRAME.ppm. The sound goes to OUT_DIR/sound.raw
// (stereo, signed 16-bit). Prints how many new pictures the game showed per second.
// FROM-TO:profile writes where the processor was every 1000 cycles of those frames to
// OUT_DIR/profile.txt, for tools/profile.sh.
// watch prints the 16-bit numbers at up to 8 addresses each time that there's a new picture, with the frame that it's from.
// arm-none-eabi-nm lists the addresses of the variables in the ROM's .elf file.
#include <mgba/core/core.h>
#include <mgba/core/config.h>
#include <mgba/core/log.h>
#include <mgba/core/timing.h>
#include <mgba/internal/arm/arm.h>
#include <mgba-util/audio-buffer.h>
#include <mgba-util/vfs.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void logLine(struct mLogger *l, int cat, enum mLogLevel level, const char *fmt, va_list args) {
	(void)l; (void)cat;
	if (level & (mLOG_FATAL | mLOG_ERROR | mLOG_GAME_ERROR)) { vprintf(fmt, args); putchar('\n'); }
}

int main(int argc, char **argv) {
	if (argc < 4) return 2;
	struct mLogger logger = { .log = logLine };
	mLogSetDefaultLogger(&logger);
	struct mCore *core = mCoreFind(argv[1]);
	if (!core) { fprintf(stderr, "not a ROM\n"); return 1; }
	core->init(core);
	mCoreInitConfig(core, NULL);
	static mColor pixels[256 * 256];
	core->setVideoBuffer(core, pixels, 256);
	mCoreLoadFile(core, argv[1]);
	if (argc > 4 && !strncmp(argv[4], "save=", 5)) {
		struct VFile *vf = VFileOpen(argv[4] + 5, O_CREAT | O_RDWR);
		if (!vf || !core->loadSave(core, vf)) { fprintf(stderr, "can't use %s\n", argv[4] + 5); return 1; }
	}
	core->reset(core);
	char name[512];
	snprintf(name, sizeof name, "%s/sound.raw", argv[2]);
	FILE *sound = fopen(name, "wb");
	const char *names[] = { "A", "B", "SELECT", "START", "RIGHT", "LEFT", "UP", "DOWN", "R", "L" };
	FILE *profile = NULL;
	uint32_t watched[8];
	int numWatched = 0;
	int16_t seen[8] = { 0 };
	for (int i = 4; i < argc; i++) {
		if (strncmp(argv[i], "watch=", 6)) continue;
		for (char *p = argv[i] + 5; p && numWatched < 8; p = strchr(p + 1, ',')) watched[numWatched++] = strtoul(p + 1, NULL, 16);
	}
	int frames = atoi(argv[3]), flips = 0, page = 0;
	for (int f = 0; f < frames; f++) {
		int keys = 0, shot = 0;
		for (int i = 4; i < argc; i++) {
			int a, b;
			char *colon = strchr(argv[i], ':');
			if (!colon) continue;
			if (sscanf(argv[i], "%d-%d:", &a, &b) != 2) { a = atoi(argv[i]); b = a + 7; }
			if (!strcmp(colon + 1, "shot")) { if (f == a) shot = 1; continue; }
			if (f >= a && f <= b) for (int k = 0; k < 10; k++) if (!strcmp(colon + 1, names[k])) keys |= 1 << k;
		}
		core->setKeys(core, keys);
		int sampling = 0;
		for (int i = 4; i < argc; i++) {
			int a, b;
			if (sscanf(argv[i], "%d-%d:", &a, &b) == 2 && strstr(argv[i], ":profile") && f >= a && f <= b) sampling = 1;
		}
		if (sampling) {
			if (!profile) { snprintf(name, sizeof name, "%s/profile.txt", argv[2]); profile = fopen(name, "w"); }
			static int64_t next;
			for (uint32_t frame = core->frameCounter(core); core->frameCounter(core) == frame;) {
				core->step(core);
				int64_t t = mTimingGlobalTime(core->timing);
				if (!next) next = t;
				for (; next <= t; next += 1000) fprintf(profile, "%08x\n", ((struct ARMCore *)core->cpu)->gprs[15]);
			}
		} else core->runFrame(core);
		int now = core->busRead16(core, 0x04000000) >> 4 & 1;
		flips += now != page;
		if (now != page && numWatched) {
			printf("picture %d:", f);
			for (int i = 0; i < numWatched; i++) printf(" %d", seen[i]);
			putchar('\n');
		}
		// From before it was shown, because the ROM starts on the next one right after that.
		for (int i = 0; i < numWatched; i++) seen[i] = core->busRead16(core, watched[i]);
		page = now;
		if (f % 300 == 299) { printf("frame %d: %.1f pictures/s\n", f + 1, flips / 5.0); flips = 0; }
		struct mAudioBuffer *ab = core->getAudioBuffer(core);
		int16_t s[4096];
		size_t n;
		while ((n = mAudioBufferRead(ab, s, 2048))) fwrite(s, 4, n, sound);
		if (shot) {
			snprintf(name, sizeof name, "%s/%05d.ppm", argv[2], f);
			FILE *o = fopen(name, "wb");
			fprintf(o, "P6 240 160 255\n");
			for (int y = 0; y < 160; y++) for (int x = 0; x < 240; x++) fwrite(&pixels[y * 256 + x], 1, 3, o);
			fclose(o);
		}
	}
	printf("sound rate %u\n", core->audioSampleRate(core));
	fclose(sound);
	core->unloadROM(core);
	return 0;
}
