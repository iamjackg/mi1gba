// Measures how loud each sound of a pack is, for pack.py. Prints a line for each one:
//
//   SOUND FLAGS LEVEL ON_SPEAKER BUSY
//
// LEVEL is the average in the mode for headphones, in dB below full scale. ON_SPEAKER is
// what's left of the mode for the speaker, without any boost, when a GBA's speaker plays it.
// BUSY is the volume, from 0 to 128, that 6% of its samples go over.
// Long sounds are only played for a minute. With "levels PACK 2 8", it only does an eighth of them, starting from the third one, so
// that several can run at once.
#include "../src/scumm.h"
#include "speaker.h"
#include <stdio.h>
#include <stdlib.h>

extern "C" {
void plat_fatal(const char *m, int a, int b) { fprintf(stderr, "FATAL: %s (%d, %d)\n", m, a, b); exit(1); }
void plat_copy(void *d, const void *s, int n) { memcpy(d, s, n); }
void plat_clear(void *d, int n) { memset(d, 0, n); }
}

// See above.
static double level(int id, bool onSpeaker, int *busy) {
	soundStop(-1);
	soundSetSpeaker(onSpeaker);
	soundStart(id);
	static const Speaker fresh;
	Speaker s = fresh;
	double sum = 0;
	int samples = 0, count[129] = {};
	for (int frames = 60 * 60; frames && soundRunning(id); frames--) {
		s8 pcm[SOUND_FRAME];
		soundMix(pcm);
		for (int v : pcm) {
			double heard = onSpeaker ? s.play(v) : v;
			sum += heard * heard;
			samples++;
			count[abs(v)]++;
		}
	}
	*busy = 128;
	for (int over = count[128]; *busy > 1 && over < samples * 0.06; over += count[*busy]) --*busy;
	return sum ? 10 * log10(sum / samples / (128 * 128)) : -99;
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
	soundSetVolume(MUSIC, MAX_VOLUME);
	int first = argc > 3 ? atoi(argv[2]) : 0, every = argc > 3 ? atoi(argv[3]) : 1;
	for (int i = first; i < pack.numClips; i += every) {
		const u32 *c = pack.clips + CLIP_WORDS * i;
		if (!c[2]) continue;
		int busy;
		double plain = level(c[0], false, &busy), heard = level(c[0], true, &busy);
		printf("%d %d %.2f %.2f %d\n", c[0], c[3] & 0xFF, plain, heard, busy);
	}
	free(data);
}
