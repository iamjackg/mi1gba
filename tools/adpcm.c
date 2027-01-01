// Encodes signed 16-bit mono samples from stdin as IMA ADPCM on stdout: 4 bits a
// sample, low half of each byte first. Before them come the value and the step index
// that decoders start from: a signed 16-bit number, a byte and a 0. The first value is
// the first sample itself, so sounds that don't start from silence don't click.
//
// Steps only grow by so much with each sample, so the closest code for one sample can be
// a bad choice for the next ones, like right before a loud crackle. This follows a sequence
// of codes for each of the 89 steps, the best one that gets there, and picks one at the end.
#include <stdio.h>
#include <stdlib.h>

static const short steps[89] = {
	7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107, 118,
	130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963, 1060,
	1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358, 5894, 6484,
	7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767
};
static const signed char moves[8] = { -1, -1, -1, -1, 2, 4, 6, 8 };
enum { STEPS = 89, CHUNK = 1 << 16 }; // samples are encoded in chunks, to use less memory

struct Path { double error; int value; }; // the error is negative if there isn't a path

int main(void) {
	static short pcm[CHUNK];
	static unsigned short from[CHUNK][STEPS]; // previous step << 4 | code
	static unsigned char codes[CHUNK + 1];
	struct Path paths[STEPS], next[STEPS];
	size_t count;
	for (int first = 1; (count = fread(pcm, sizeof *pcm, CHUNK, stdin)); first = 0) {
		if (first) for (int i = 0; i < STEPS; i++) paths[i] = (struct Path){ 0, pcm[0] };
		for (size_t n = 0; n < count; n++) {
			for (int i = 0; i < STEPS; i++) next[i].error = -1;
			for (int i = 0; i < STEPS; i++) {
				if (paths[i].error < 0) continue;
				int step = steps[i];
				for (int code = 0; code < 16; code++) {
					int change = step >> 3;
					if (code & 4) change += step;
					if (code & 2) change += step >> 1;
					if (code & 1) change += step >> 2;
					int value = paths[i].value + (code & 8 ? -change : change), to = i + moves[code & 7];
					if (value > 32767) value = 32767; else if (value < -32768) value = -32768;
					if (to < 0) to = 0; else if (to >= STEPS) to = STEPS - 1;
					double d = pcm[n] - value, error = paths[i].error + d * d;
					if (next[to].error >= 0 && error >= next[to].error) continue;
					next[to] = (struct Path){ error, value };
					from[n][to] = i << 4 | code;
				}
			}
			for (int i = 0; i < STEPS; i++) paths[i] = next[i];
		}
		int best = -1;
		for (int i = 0; i < STEPS; i++)
			if (paths[i].error >= 0 && (best < 0 || paths[i].error < paths[best].error)) best = i;
		int step = best;
		for (size_t n = count; n--; step = from[n][step] >> 4) codes[n] = from[n][step] & 15;
		codes[count] = 0;
		if (first) {
			putchar(pcm[0] & 255);
			putchar(pcm[0] >> 8 & 255);
			putchar(step);
			putchar(0);
		}
		for (size_t n = 0; n < count; n += 2) putchar(codes[n] | codes[n + 1] << 4);
		// The next chunk carries on from here.
		for (int i = 0; i < STEPS; i++) if (i != best) paths[i].error = -1;
		paths[best].error = 0;
	}
	return 0;
}
