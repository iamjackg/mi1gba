// SPDX-License-Identifier: GPL-3.0-or-later
//   silkpack KBPS < IN.s16 > OUT       compresses speech for silk.cpp. OUT starts with how many samples to skip, in 16 bits.
// Fails if silk.cpp doesn't play it like libopus does.
#include "silk.h"
int main(int argc, char **argv) {
	if (argc != 2) return 1;
	Speech s = compress(samples(0), atof(argv[1]));
	const double ALIKE = 30;
	double alike = likeOpus(s);
	fprintf(stderr, "%.1f\n", alike);
	if (alike < ALIKE) return 7;
	uint16_t skip = s.delay;
	fwrite(&skip, 2, 1, stdout);
	return fwrite(s.data.data(), 1, s.data.size(), stdout) != s.data.size();
}
