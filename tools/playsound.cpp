// Plays one sound of a pack on the PC with the GBA's own mixer, for listening to it:
//
//   playsound PACK SOUND SECONDS [speaker] > sound.raw     (mono, signed 8-bit, 18157 Hz)
//
// It's in the mode for headphones, unless the last argument is there.
#include "../src/scumm.h"
#include <stdio.h>
#include <stdlib.h>

extern "C" {
void plat_fatal(const char *m, int a, int b) { fprintf(stderr, "FATAL: %s (%d, %d)\n", m, a, b); exit(1); }
void plat_copy(void *d, const void *s, int n) { memcpy(d, s, n); }
void plat_clear(void *d, int n) { memset(d, 0, n); }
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
	engineInit(data);
	int id = atoi(argv[2]);
	soundSetSpeaker(argc > 4);
	soundStart(id);
	if (!soundRunning(id)) { fprintf(stderr, "no sound %d\n", id); return 1; }
	for (int frames = atof(argv[3]) * 60; frames && soundRunning(id); frames--) {
		s8 pcm[SOUND_FRAME];
		soundMix(pcm);
		fwrite(pcm, 1, sizeof pcm, stdout);
	}
	free(data);
}
