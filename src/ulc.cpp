// A decoder for ULC, by Ruben Nunez: https://github.com/Aikku93/ulc-codec. FormatSpecs.md there describes the
// format. This one is only for what tools/pack.py makes: mono, in blocks of 256 samples.
//
// Like MP3, it stores how much there is of each frequency. A block is one transform of 256 frequencies, or up to
// four smaller ones where there's a sudden sound, and each transform fades into the next one. High frequencies that
// are only noise are stored as how loud they are, and made up here.
//
// Samples and frequencies are 16-bit, but in 32 bits, because the sums go over that on the way.
//
// SPDX-License-Identifier: GPL-3.0-or-later
#include "scumm.h"

static constexpr int BLOCK = ULC_SAMPLES, HALF = BLOCK / 2, BITS = 14; // of the sines and cosines

struct Turn { s16 c, s; };
static constexpr double PI = 3.14159265358979323846;
static constexpr double sine(double x) { // up to PI
	double sum = 0, term = x;
	for (int n = 1; n < 30; n += 2) { sum += term; term *= -x * x / ((n + 1) * (n + 2)); }
	return sum;
}
static constexpr Turn turn(double angle) {
	auto fixed = [](double v) { v *= 1 << BITS; return (s16)(v < 0 ? v - .5 : v + .5); };
	return { fixed(sine(PI / 2 - angle)), fixed(sine(angle)) };
}
// The ones for transforms of n frequencies are after the first n / 2, and the ones for fading over n samples too.
struct Tables {
	Turn around[BLOCK] = {}, fade[BLOCK] = {}, circle[HALF / 2] = {};
	u8 reversed[HALF] = {};
};
static constexpr Tables makeTables() {
	Tables t;
	for (int half = 1; half <= HALF; half *= 2) for (int i = 0; i < half; i++) {
		t.around[half + i] = turn(PI * (4 * i + 1) / (8 * half));
		t.fade[half + i] = turn(PI * (2 * i + 1) / (8 * half));
	}
	for (int i = 0; i < HALF / 2; i++) t.circle[i] = turn(2 * PI * i / HALF);
	for (int i = 0; i < HALF; i++) for (int bit = 1; bit < HALF; bit *= 2) if (i & bit) t.reversed[i] |= HALF / 2 / bit;
	return t;
}
static constexpr Tables tables = makeTables();

static struct {
	const u8 *data;
	u32 at;   // in half bytes
	int last; // the size of the last transform
	u32 seed; // for noise
	s32 lap[HALF]; // what the next transform fades in over
} u;
static s32 freq[BLOCK], work[BLOCK];

void ulcReset(const u8 *data) {
	memset(&u, 0, sizeof u);
	u.data = data;
	u.seed = 1234567;
}

BIG static struct { decltype(u) state; s16 block[BLOCK]; } held;
void ulcHold(const s16 *block) {
	held.state = u;
	memcpy(held.block, block, sizeof held.block);
}
void ulcResume(s16 *block) {
	u = held.state;
	memcpy(block, held.block, sizeof held.block);
}

static inline u32 next() {
	u32 v = u.data[u.at >> 1] >> ((u.at & 1) << 2) & 15;
	u.at++;
	return v;
}
static inline s32 noise(s32 &seed, s32 v) {
	seed ^= seed << 13;
	seed ^= (u32)seed >> 17;
	seed ^= seed << 5;
	return seed < 0 ? -v : v;
}

// Reads the frequencies of one transform.
HOT static void readFrequencies(s32 *out, int left) {
	static const s8 squares[16] = { 0, 1, 4, 9, 16, 25, 36, 49, 0, -49, -36, -25, -16, -9, -4, -1 };
	s32 seed = u.seed;
	int quiet = 0; // how many bits quieter than the loudest
	u32 code = 15;
	while (true) {
		int run = 0;
		bool noisy = false;
		s32 level = 0;
		if (code == 15) {
			int before = quiet;
			quiet = next();
			if (quiet == 14) {
				u32 more = next();
				quiet += more;
				if (more == 15) run = left; // only zeros up to the end
			} else if (quiet == 15) {
				// Noise up to the end, which gets quieter and quieter.
				u32 v = next() + 1, fall = next() << 4;
				fall |= next();
				u32 keep = fall ? 0u - (fall * fall << 13) : ~0u, amount = v * v << 20 >> before;
				s32 sign = 1;
				do {
					sign = noise(seed, sign);
					*out++ = sign < 0 ? -(s32)(amount >> 14) : amount >> 14;
					amount = (uint64_t)amount * keep >> 32;
				} while (--left);
				break;
			}
		} else if (code == 0) run = next() + 1;
		else if (code == 1) { run = next() << 4; run += next() + 33; }
		else if (code == 8) {
			run = next() << 5;
			run |= next() << 1;
			u32 v = next();
			run += (v & 1) + 16;
			v = (v >> 1) + 1;
			level = v * v << 8 >> quiet;
			noisy = true;
		} else {
			*out++ = squares[code] * 1024 >> quiet;
			left--;
		}
		if (run > left) run = left;
		left -= run;
		if (noisy) for (; run; run--) *out++ = level = noise(seed, level);
		else for (; run; run--) *out++ = 0;
		if (!left) break;
		code = next();
	}
	u.seed = seed;
}

// Turns size frequencies into waves (a DCT-IV), with a Fourier transform of half the size.
HOT static void transform(s32 *x, int size) {
	const int half = size / 2;
	const Turn *around = tables.around + half;
	int shift = 0;
	while (half << shift < HALF) shift++;
	s32 *z = work;
	for (int i = 0; i < half; i++) {
		s32 re = x[2 * i], im = x[size - 1 - 2 * i], c = around[i].c, s = around[i].s;
		s32 *to = z + 2 * (tables.reversed[i] >> shift);
		to[0] = (re * c + im * s) >> BITS;
		to[1] = (im * c - re * s) >> BITS;
	}
	for (s32 *p = z, *end = z + size; p < end; p += 8) {
		s32 ar = p[0] + p[2], ai = p[1] + p[3], br = p[0] - p[2], bi = p[1] - p[3];
		s32 cr = p[4] + p[6], ci = p[5] + p[7], dr = p[4] - p[6], di = p[5] - p[7];
		p[0] = ar + cr; p[1] = ai + ci; p[4] = ar - cr; p[5] = ai - ci;
		p[2] = br + di; p[3] = bi - dr; p[6] = br - di; p[7] = bi + dr;
	}
	for (int span = 4; span < half; span *= 2) {
		int skip = HALF / 2 / span;
		for (int i = 0; i < span; i++) {
			s32 c = tables.circle[i * skip].c, s = tables.circle[i * skip].s;
			for (s32 *a = z + 2 * i, *end = z + size; a < end; a += 4 * span) {
				s32 *b = a + 2 * span;
				s32 re = b[0], im = b[1];
				s32 r = (re * c + im * s) >> BITS, j = (im * c - re * s) >> BITS;
				re = a[0]; im = a[1];
				a[0] = re + r; a[1] = im + j;
				b[0] = re - r; b[1] = im - j;
			}
		}
	}
	for (int i = 0; i < half; i++) {
		s32 re = z[2 * i], im = z[2 * i + 1], c = around[i].c, s = around[i].s;
		x[2 * i] = (re * c + im * s) >> BITS;
		x[size - 1 - 2 * i] = (re * s - im * c) >> BITS;
	}
}

// Fades what's left of the last transform into this one, over the samples in the middle. The result goes to work.
HOT static void fadeIn(const s32 *x, int size, int over) {
	const int half = size / 2, start = half - over / 2;
	const s32 *in = x + half, *old = u.lap + half;
	s32 *first = work, *last = work + size;
	for (int i = start; i; i--) { *first++ = *--old; *--last = *in++; }
	const Turn *t = tables.fade + over / 2;
	for (int i = over / 2; i > 0; i--, t++) {
		s32 a = *--old, b = *in++, c = t->c, s = t->s;
		*first++ = (a * c - b * s) >> BITS;
		*--last = (a * s + b * c) >> BITS;
	}
	memcpy(u.lap, x, half * sizeof *x);
}

static inline s16 limit(s32 v) { return v > 32767 ? 32767 : v < -32768 ? -32768 : v; }

HOT void ulcDecode(s16 *out) {
	// The sizes of the transforms, as how many times to halve 256. +8 for the one with the sudden sound.
	static const u16 patterns[16] = { 0x8, 0x8, 0x19, 0x91, 0x12A, 0x1A2, 0x2A1, 0xA21, 0x123B, 0x12B3, 0x13B2, 0x1B32, 0x23B1, 0x2B31, 0x3B21, 0xB321 };
	int control = next();
	u32 pattern = patterns[control & 8 ? next() : 0];
	for (; pattern; pattern >>= 4) {
		int size = BLOCK >> (pattern & 7), over = size;
		readFrequencies(freq, size);
		transform(freq, size);
		if (pattern & 8) over >>= control & 7;
		if (over > u.last) over = u.last;
		u.last = size;
		fadeIn(freq, size, over);
		// After a small transform, the end of lap has samples that are already finished, but come before these.
		int waiting = (BLOCK - size) / 2, n = waiting < size ? waiting : size;
		const s32 *from = u.lap + HALF, *in = work;
		s32 *to = u.lap + HALF;
		for (int i = n; i; i--) *out++ = limit(*--from);
		for (int i = size - n; i; i--) *out++ = limit(*in++);
		for (int i = waiting - n; i > 0; i--) *--to = *--from;
		for (int i = n; i; i--) *--to = *in++;
	}
	u.at = (u.at + 1) & ~1;
}
