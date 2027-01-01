// SPDX-License-Identifier: GPL-3.0-or-later
//   silktest KBPS FILE.s16 ...     compresses lines with libopus, and compares what src/silk.cpp makes of them with libopus's own decoder
#include <algorithm>
#include "silk.h"
int main(int argc, char **argv) {
	double worst = 1e9, sum = 0;
	int lines = 0;
	size_t bytes = 0, frames = 0;
	for (int f = 2; f < argc; f++) {
		Speech s = compress(samples(argv[f]), atof(argv[1]));
		double snr = likeOpus(s);
		frames += s.decoded.size() / gba::SILK_SAMPLES;
		if (argc < 14 || snr < 38) printf("%s: %.1f dB\n", argv[f], snr);
		worst = std::min(worst, snr); sum += snr; lines++; bytes += s.data.size();
	}
	printf("%d lines, %zu frames, %zu bytes. Noise compared to libopus: %.1f dB below on average, %.1f at worst\n", lines, frames, bytes, sum / lines, worst);
	return worst < 30;
}
