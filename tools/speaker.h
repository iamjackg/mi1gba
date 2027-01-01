// What a GBA's speaker does to the sound.
//
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <math.h>
#include <string.h>

// How loud the speaker of a real GBA is at each frequency, in dB: the average of what two
// microphones heard, with tools/sweep.py. Below 450 Hz there was only noise left.
// It's an aftermarket speaker, and Nintendo's own hasn't been measured. It may well
// resonate at another frequency.
static const float curve[][2] = {
	{ 50, -60 }, { 400, -43 }, { 500, -30.8 }, { 630, -16.9 }, { 800, -1.2 }, { 1000, 5.4 }, { 1250, -2.6 }, { 1600, 1.6 },
	{ 2000, -1 }, { 2500, -3.8 }, { 3150, .3 }, { 4000, 3.4 }, { 5000, 3.3 }, { 6300, -3.7 }, { 8000, -15.1 }, { 9100, -15 } };

// A filter with that response.
const int SIDE = 128, TAPS = 2 * SIDE + 1;
struct Speaker {
	float taps[TAPS], past[2 * TAPS] = {};
	int at = 0;
	Speaker() {
		const int POINTS = 1024;
		const double rate = 16777216 / 924.0;
		for (int n = -SIDE; n <= SIDE; n++) {
			double sum = 0;
			for (int i = 0; i < POINTS; i++) {
				double f = (i + 0.5) / POINTS * rate / 2, dB = curve[0][1];
				for (const float *a = curve[0]; a < curve[sizeof curve / sizeof *curve - 1]; a += 2)
					if (f >= a[0]) dB = a[1] + (a[3] - a[1]) * fmin(1, log(f / a[0]) / log(a[2] / a[0]));
				sum += pow(10, dB / 20) * cos(2 * M_PI * f / rate * n) / POINTS;
			}
			taps[n + SIDE] = sum * (0.5 + 0.5 * cos(M_PI * n / (SIDE + 1)));
		}
	}
	float play(float x) {
		past[at] = past[at + TAPS] = x; // twice, so that the last ones are always in one piece
		at = (at + 1) % TAPS;
		float y = 0;
		for (int i = 0; i < TAPS; i++) y += taps[i] * past[at + i];
		return y;
	}
};
