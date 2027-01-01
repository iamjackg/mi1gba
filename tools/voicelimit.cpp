// Turns the volume of a spoken line down for a moment wherever it would be too loud for the GBA in the speaker mode:
//
//   voicelimit HEARD PEAK < IN.f32 > OUT.f32     (mono, 18157 Hz)
//
// HEARD is how loud the line should be on the speaker, in dB below full scale. Lines with loud peaks end up quieter than that,
// and how loud they are is printed to stderr. PEAK is the most that a sample can be after
// fitSpeaker() then, up to 127. src/sound.cpp rounds off whatever is too loud, and that sounds distorted.
//
// SPDX-License-Identifier: GPL-3.0-or-later
#include "speaker.h"
#include <algorithm>
#include <stdio.h>
#include <stdlib.h>
#include <vector>
typedef std::vector<double> Sound;

// The same as fitSpeaker() in src/sound.cpp.
static Sound fitSpeaker(const Sound &x) {
	Sound y;
	double a = 0, b = 0, c = 0, d = 0;
	for (double v : x) {
		a += (v - a) / 8; v -= a;
		b += (v - b) / 8; v -= b;
		c += d * 11 / 32;
		d += (v - c - d / 2) * 11 / 32;
		y.push_back(v - d / 4);
	}
	return y;
}
static double heard(const Sound &fitted) {
	static const Speaker fresh;
	Speaker s = fresh;
	double sum = 0;
	for (double v : fitted) { double h = s.play(v); sum += h * h; }
	return sqrt(sum / fitted.size());
}

int main(int argc, char **argv) {
	if (argc != 3) return 2;
	const double wanted = pow(10, atof(argv[1]) / 20), peak = atof(argv[2]) / 128;
	Sound in;
	for (float v; fread(&v, 4, 1, stdin);) in.push_back(v);
	const int n = in.size();
	if (!n) return 0;
	enum { AROUND = 182 }; // 10 ms on each side
	Sound window(2 * AROUND + 1), least(n), out(n);
	double all = 0;
	for (int i = 0; i <= 2 * AROUND; i++) all += window[i] = 0.5 - 0.5 * cos(2 * M_PI * (i + 1) / (2 * AROUND + 2));
	Sound fitted = fitSpeaker(in);
	const double volume = wanted / heard(fitted);
	for (int i = 0; i < n; i++) {
		double most = 0;
		for (int j = std::max(0, i - AROUND); j <= std::min(n - 1, i + AROUND); j++) most = std::max(most, fabs(fitted[j]) * volume);
		least[i] = most > peak ? peak / most : 1;
	}
	for (int i = 0; i < n; i++) {
		double sum = 0;
		for (int j = -AROUND; j <= AROUND; j++) sum += window[j + AROUND] * least[std::clamp(i + j, 0, n - 1)];
		out[i] = in[i] * volume * sum / all;
	}
	for (double v : out) { float f = v; fwrite(&f, 4, 1, stdout); }
	fprintf(stderr, "%.2f\n", 20 * log10(heard(fitSpeaker(out))));
}
