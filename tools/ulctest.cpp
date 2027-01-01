// Decodes a ULC file with src/ulc.cpp, for comparing it with another decoder:
//
//   ulctest FILE.ulc > sound.raw     (mono, signed 16-bit)
//
// SPDX-License-Identifier: GPL-3.0-or-later
#include "../src/scumm.h"
#include <stdio.h>
#include <stdlib.h>

int main(int argc, char **argv) {
	FILE *f = argc > 1 ? fopen(argv[1], "rb") : 0;
	if (!f) return 2;
	fseek(f, 0, SEEK_END);
	long size = ftell(f);
	rewind(f);
	u8 *data = (u8 *)malloc(size);
	if (size < 24 || fread(data, 1, size, f) != (size_t)size) return 1;
	fclose(f);
	u32 blocks, start;
	memcpy(&blocks, data + 8, 4);
	memcpy(&start, data + 20, 4);
	if (data[4] != 0 || data[5] != 1 || data[16] != 1) { fprintf(stderr, "it isn't mono with blocks of 256 samples\n"); return 1; }
	ulcReset(data + start);
	while (blocks--) {
		s16 out[ULC_SAMPLES];
		ulcDecode(out);
		fwrite(out, sizeof out, 1, stdout);
	}
	free(data);
}
