// A decoder for speech in Opus packets: https://www.rfc-editor.org/rfc/rfc6716. It's only for what tools/pack.py makes: the SILK
// layer, which is the half of Opus for speech, in mono, wideband, and 60 ms per packet. It follows the reference decoder, whose
// authors and license are in silk_tables.h.
//
// SILK works like a voice. There's a source, which is mostly silence with a few pulses, and two filters: the first one
// repeats what was heard one period of the pitch ago, and the second one has the shape of the mouth. Each packet has three
// frames of 320 samples, and each frame has four parts of 80, with their own loudness and pitch.
//
// The reference decoder has the filters in that order, so it has to take the shape of the mouth away again from
// everything that might be repeated. Here, the mouth comes first. That gives the same result as long as the last 16 samples between the two filters
// are made again whenever one of them changes: see fillGap().
//
// SPDX-License-Identifier: GPL-3.0-or-later
#include "scumm.h"
#include "silk_tables.h"

enum { PART = 80, PARTS = 4, FRAME = SILK_SAMPLES, ORDER = 16, TAPS = 5, MIN_LAG = 32, MAX_LAG = 288, PAST = 320, GAP_BITS = 2 };
enum { QUIET, UNVOICED, VOICED };
enum { KNOWN = 4 }; // see addSource()
static const u8 uniform4[4] = { 192, 128, 64, 0 }, uniform8[8] = { 224, 192, 160, 128, 96, 64, 32, 0 };

static struct {
	const u8 *next;         // packet
	int frame, active;      // which one of the packet is next, and if there's a voice in each
	int gain, lastType, lastLag;
	s16 shape[ORDER];       // the frequencies of the last filter
	u8 steps[3];            // to soften its filters: the one for the first half of each frame, and 16 times the other one
	bool started;
} s;
// What was played last, and the frame after it.
alignas(4) static s16 played[PAST + FRAME];
// Between the filters, with GAP_BITS more bits than what's played.
static s32 gap[ORDER + PART];
static s32 *const spare = gap + ORDER; // only until the first part of a frame is made. There isn't much room on the stack

// ---- Memory -----------------------------------------------------------------
HOT static void copy(void *to, const void *from, int blocks) { // of 32 bytes
#ifdef __arm__
	__asm__ volatile("1: ldmia %1!, {r3-r10}\n stmia %0!, {r3-r10}\n subs %2, %2, #1\n bne 1b" : "+r"(to), "+r"(from), "+r"(blocks) : : "r3", "r4", "r5", "r6", "r7", "r8", "r9", "r10", "cc", "memory");
#else
	memmove(to, from, blocks * 32);
#endif
}

HOT static void clear(void *to, int blocks) {
	u32 *p = (u32 *)to;
	for (; blocks; blocks--, p += 8) p[0] = p[1] = p[2] = p[3] = p[4] = p[5] = p[6] = p[7] = 0;
}

// ---- Reading ----------------------------------------------------------------
// Opus has a range decoder: value is somewhere in range, and each symbol has a part of it, as wide as it's likely.
#define INLINE inline __attribute__((always_inline))
struct Reader {
	const u8 *in, *end;
	u32 range, value;
	int rest; // the last byte, which only had one bit used at first

	INLINE void refill() {
		while (range <= 1 << 23) {
			int byte = rest;
			rest = in < end ? *in++ : 0;
			range <<= 8;
			value = ((value << 8) + (255 & ~((byte << 8 | rest) >> 1))) & 0x7FFFFFFF;
		}
	}
	// chance is the one of getting true, in 1/256ths.
	INLINE bool other(u32 chance) {
		u32 low = (range >> 8) * chance;
		bool yes = value < low;
		if (yes) range = low; else { value -= low; range -= low; }
		refill();
		return yes;
	}
	// The table has the chance that it's more than 0, more than 1 and so on, down to 0.
	INLINE int pick(const u8 *table) {
		u32 part = range >> 8, low = range, high;
		const u8 *t = table;
		do { high = low; low = part * *t++; } while (value < low);
		value -= low;
		range = high - low;
		refill();
		return t - table - 1;
	}
	void open(const u8 *data, int size) {
		in = data;
		end = data + size;
		range = 128;
		rest = *in++;
		value = 127 - (rest >> 1);
		refill();
	}
};
static Reader reader;
HOT static int pick(const u8 *table) { return reader.pick(table); }

static void openPacket() {
	int size = *s.next++;
	for (u8 &n : s.steps) n = 0;
	if (size == 255) {
		size = s.next[0] | s.next[1] << 8;
		for (int i = 0; i < 3; i++) s.steps[i] = s.next[2 + i];
		s.next += 5;
	}
	reader.open(s.next, size);
	s.next += size;
	s.active = 0;
	for (int i = 0; i < 3; i++) s.active |= reader.other(128) << i;
	reader.other(128); // whether there's a copy of the last packet, in case it got lost
	s.frame = 0;
}

enum { GROUP = 16, GROUPS = FRAME / GROUP };
#ifdef __arm__
extern "C" {
u16 *silkPulses(Reader *r, s16 *pulses, const u8 *count, u16 *places, const u8 *tables) __attribute__((long_call));
void silkSigns(Reader *r, const u16 *places, const u16 *end, const u8 *chance, s16 *pulses) __attribute__((long_call));
}
#else
// How many pulses there are in each half of a group, and so on until there's only one sample. Lists the samples that aren't 0.
static u16 *silkPulses(Reader *r, s16 *pulses, const u8 *count, u16 *places, const u8 *tables) {
	auto split = [&](auto &split, s16 *p, int size, int all, const u8 *table) -> void {
		if (!all) return;
		if (size == 1) { *p = all; *places++ = p - pulses; return; }
		int first = r->pick(table + all * 16);
		split(split, p, size / 2, first, table + SPLIT_LEVEL);
		split(split, p + size / 2, size / 2, all - first, table + SPLIT_LEVEL);
	};
	for (int g = 0; g < GROUPS; g++) split(split, pulses + g * GROUP, GROUP, count[g], tables);
	return places;
}
static void silkSigns(Reader *r, const u16 *places, const u16 *end, const u8 *chance, s16 *pulses) {
	for (; places < end; places++) if (!r->other(chance[*places / GROUP])) pulses[*places] *= -1;
}
#endif
// How strong the pulses are, as whole numbers. It starts with how many there are in each group of 16.
static void readPulses(s16 *pulses, int type, int offset) {
	enum { MORE = 17 };
	u8 count[GROUPS], shifts[GROUPS], chance[GROUPS];
	BIG static u16 places[FRAME];
	const u8 *chances = signChances[type * 2 + offset], *table = counts[pick(rates[type >> 1])];
	bool shifted = false;
	for (int g = 0; g < GROUPS; g++) {
		int shift = 0, n = pick(table);
		while (n == MORE) { shifted = true; n = pick(counts[9] + (++shift == 10)); }
		count[g] = n;
		shifts[g] = shift;
		chance[g] = chances[n < 6 ? n : 6];
	}
	clear(pulses, FRAME * sizeof *pulses / 32);
	u16 *end = silkPulses(&reader, pulses, count, places, splits);
	if (!shifted) silkSigns(&reader, places, end, chance, pulses);
	else {
		// There are more bits for all of the pulses in some of the groups.
		static const u8 low[2] = { 120, 0 };
		for (int i = 0; i < FRAME; i++) for (int n = shifts[i / GROUP]; n; n--) pulses[i] = pulses[i] * 2 + pick(low);
		for (int i = 0; i < FRAME; i++) if (pulses[i]) { const u8 sign[2] = { chance[i / GROUP], 0 }; if (!pick(sign)) pulses[i] = -pulses[i]; }
	}
}

// ---- The filters ------------------------------------------------------------
static inline s32 clip(s32 v) { return v > 32767 ? 32767 : v < -32768 ? -32768 : v; }
static inline s32 mulShift(s32 a, s32 b, int shift) { return (s32)((((int64_t)a * b >> (shift - 1)) + 1) >> 1); }

// Reads how far apart the frequencies of the filter are from the closest one in the tables.
static void readShape(s16 *shape, int type) {
	int first = pick(shapeFirst[type >> 1]);
	s8 steps[ORDER];
	u8 follow[ORDER];
	for (int i = 0; i < ORDER; i++) {
		int select = shapeSelect[first][i >> 1] >> (i & 1) * 4;
		follow[i] = shapeFollow[i + (select & 1) * (ORDER - 1)];
		int n = pick(shapeRest[select >> 1 & 7]);
		if (n == 0) n -= pick(shapeFar); else if (n == 8) n += pick(shapeFar);
		steps[i] = n - 4;
	}
	for (int i = ORDER - 1, v = 0; i >= 0; i--) {
		int step = steps[i] * 1024;
		if (step > 0) step -= 102; else if (step < 0) step += 102;
		v = (s16)((v * follow[i] >> 8) + (step * SHAPE_STEP >> 16));
		u32 size = v < 0 ? -v : v, scale = shapeScale[first][i];
		int far = (size * (scale >> 16) + (size * (scale & 0xFFFF) >> 16)) >> 12; // the product, >> 28
		int at = (shapeCentre[first][i] << 7) + (v < 0 ? -far : far);
		shape[i] = at < 0 ? 0 : at > 32767 ? 32767 : at;
	}
	// They have to be in order, and at least this far apart.
	for (int tries = 0; tries < 20; tries++) {
		int worst = 0, least = shape[0] - shapeApart[0];
		for (int i = 1; i <= ORDER; i++) {
			int d = (i < ORDER ? shape[i] : 1 << 15) - shape[i - 1] - shapeApart[i];
			if (d < least) { least = d; worst = i; }
		}
		if (least >= 0) return;
		if (worst == 0) shape[0] = shapeApart[0];
		else if (worst == ORDER) shape[ORDER - 1] = (1 << 15) - shapeApart[ORDER];
		else {
			int half = shapeApart[worst] >> 1, low = half, high = (1 << 15) - half;
			for (int i = 0; i < worst; i++) low += shapeApart[i];
			for (int i = ORDER; i > worst; i--) high -= shapeApart[i];
			int middle = (shape[worst - 1] + shape[worst] + 1) >> 1;
			middle = middle < low ? low : middle > high ? high : middle;
			shape[worst - 1] = middle - half;
			shape[worst] = shape[worst - 1] + shapeApart[worst];
		}
	}
	for (int i = 1; i < ORDER; i++) for (int j = i; j && shape[j - 1] > shape[j]; j--) { s16 v = shape[j]; shape[j] = shape[j - 1]; shape[j - 1] = v; }
	if (shape[0] < shapeApart[0]) shape[0] = shapeApart[0];
	for (int i = 1; i < ORDER; i++) if (shape[i] < shape[i - 1] + shapeApart[i]) shape[i] = shape[i - 1] + shapeApart[i];
	if (shape[ORDER - 1] > (1 << 15) - shapeApart[ORDER]) shape[ORDER - 1] = (1 << 15) - shapeApart[ORDER];
	for (int i = ORDER - 2; i >= 0; i--) if (shape[i] > shape[i + 1] - shapeApart[i + 1]) shape[i] = shape[i + 1] - shapeApart[i + 1];
}

// Makes the peaks of a filter wider.
static void soften(s32 *a, s32 by) {
	s32 less = by - 65536;
	for (int i = 0; i < ORDER; i++) {
		a[i] = (int64_t)a[i] * by >> 16;
		by += (by * less + 32768) >> 16;
	}
}
// Half of the frequencies make a polynomial, with its roots at them.
HOT static void polynomial(s32 *out, const s32 *roots) {
	out[0] = 1 << 16;
	out[1] = -roots[0];
	for (int k = 1; k < ORDER / 2; k++) {
		s32 root = roots[2 * k];
		out[k + 1] = 2 * out[k - 1] - mulShift(root, out[k], 16);
		for (int n = k; n > 1; n--) out[n] += out[n - 2] - mulShift(root, out[n - 1], 16);
		out[1] -= root;
	}
}
// Some would get louder and louder on their own, so they have to be softened. It takes a while to find out which ones, so
// tools/silkpack.cpp does that, and stores how many steps they need.
static void makeFilter(s32 *filter, const s16 *shape, int steps) {
	// The order that loses the least precision.
	static const u8 order[ORDER] = { 0, 15, 8, 7, 4, 11, 12, 3, 2, 13, 10, 5, 6, 9, 14, 1 };
	s32 *a = spare, *roots = a + ORDER, *p = roots + ORDER, *q = p + ORDER / 2 + 1;
	for (int i = 0; i < ORDER; i++) {
		int at = shape[i] >> 8, c = cosines[at];
		roots[order[i]] = (c * 256 + (cosines[at + 1] - c) * (shape[i] & 255) + 8) >> 4;
	}
	polynomial(p, roots);
	polynomial(q, roots + 1);
	for (int k = 0; k < ORDER / 2; k++) {
		s32 even = p[k + 1] + p[k], odd = q[k + 1] - q[k];
		a[k] = -odd - even;
		a[ORDER - 1 - k] = odd - even;
	}
	int tries = 0;
	for (; tries < 10; tries++) {
		s32 most = 0, at = 0;
		for (int k = 0; k < ORDER; k++) { s32 v = a[k] < 0 ? -a[k] : a[k]; if (v > most) { most = v; at = k; } }
		most = (most + 16) >> 5;
		if (most <= 32767) break;
		if (most > 163838) most = 163838;
		soften(a, 65470 - ((most - 32767) << 14) / (most * (at + 1) >> 2));
	}
	for (int k = 0; k < ORDER; k++) {
		s32 v = (a[k] + 16) >> 5;
		if (tries == 10) { v = clip(v); a[k] = v << 5; }
		filter[ORDER - 1 - k] = v;
	}
	if (!steps) return;
	for (int i = 0; i < steps; i++) soften(a, 65536 - (2 << i));
	for (int k = 0; k < ORDER; k++) filter[ORDER - 1 - k] = (a[k] + 16) >> 5;
}

// The source: pulses with a loudness. Their signs are mixed up by random numbers, which hides what's lost by rounding.
#ifdef __arm__
extern "C" uint64_t silkSource(s32 *out, const s16 *pulses, u32 seed, const s32 *values) __attribute__((long_call));
#else
// Also tells if there were pulses that aren't in values.
static uint64_t silkSource(s32 *out, const s16 *pulses, u32 seed, const s32 *values) {
	uint64_t others = 0;
	for (int i = PART; i; i--) {
		int n = *pulses++;
		seed = seed * 196314165 + 907633515;
		s32 v = n >= -KNOWN && n <= KNOWN ? values[KNOWN + n] : 0;
		if (n < -KNOWN || n > KNOWN) others = 1;
		*out++ = (s32)seed < 0 ? -v : v;
		seed += n;
	}
	return seed | others << 32;
}
#endif
HOT static s32 pulse(int n, s32 loudness, int offset) {
	int v = n * 1024 + offset;
	if (n > 0) v -= 80; else if (n < 0) v += 80;
	return (int64_t)v * loudness >> (26 - GAP_BITS);
}
static u32 addSource(s32 *out, const s16 *pulses, u32 seed, s32 loudness, int offset) {
	s32 values[2 * KNOWN + 1];
	for (int n = -KNOWN; n <= KNOWN; n++) values[KNOWN + n] = pulse(n, loudness, offset);
	uint64_t after = silkSource(out, pulses, seed, values);
	if (!(after >> 32)) return after;
	for (int i = 0; i < PART; i++) {
		int n = pulses[i];
		seed = seed * 196314165 + 907633515;
		if (n < -KNOWN || n > KNOWN) { s32 v = pulse(n, loudness, offset); out[i] = (s32)seed < 0 ? -v : v; }
		seed += n;
	}
	return after;
}
#ifdef __arm__
extern "C" {
void silkMouth(s32 *at, const s32 *filter, int groups) __attribute__((long_call)); // of 4 samples
void silkRepeat(s16 *out, const s32 *in, const s16 *from, const s32 *taps, int fives) __attribute__((long_call));
void silkFillGap(s32 *to, const s16 *played, const s16 *from, const s32 *taps) __attribute__((long_call));
}
#endif
// The mouth. at has the source, and becomes what's between the filters. The filter is back to front.
static void mouth(s32 *at, const s32 *filter, int n) {
#ifdef __arm__
	if (n >> 2) silkMouth(at, filter, n >> 2);
	at += n & ~3;
	n &= 3;
#endif
	for (; n; n--, at++) {
		u32 sum = (u32)*at << 12; // parts of it can wrap around, but not all of it together
		for (int k = 0; k < ORDER; k++) sum += (u32)at[k - ORDER] * filter[k];
		*at = (s32)sum >> 12;
	}
}
enum { TAP_BITS = 12, REPEAT_SHIFT = TAP_BITS - (int)GAP_BITS };
static inline s32 repeated(const s16 *from, const s32 *taps) {
	return taps[0] * from[0] + taps[1] * from[-1] + taps[2] * from[-2] + taps[3] * from[-3] + taps[4] * from[-4];
}
// The pitch: adds what was played a period ago, which from points to.
static void repeat(s16 *out, const s32 *in, const s16 *from, const s32 *taps, int n) {
#ifdef __arm__
	int fives = n * 205 >> 10; // n / 5
	if (fives) silkRepeat(out, in, from, taps, fives);
	fives *= 5;
	out += fives; in += fives; from += fives; n -= fives;
#endif
	for (; n; n--) *out++ = clip((*in++ * (1 << REPEAT_SHIFT) + repeated(from++, taps) + (1 << (TAP_BITS - 1))) >> TAP_BITS);
}
HOT static void play(s16 *out, const s32 *in, int n) { for (; n; n--) *out++ = clip((*in++ + (1 << (GAP_BITS - 1))) >> GAP_BITS); }
// What would have been between the filters just before out, if they had always been like this.
static void fillGap(s32 *to, const s16 *out, const s16 *from, const s32 *taps) {
#ifdef __arm__
	silkFillGap(to - ORDER, out - ORDER, from - ORDER, taps);
#else
	for (int k = -ORDER; k < 0; k++) to[k] = out[k] * (1 << GAP_BITS) - (repeated(from + k, taps) >> REPEAT_SHIFT);
#endif
}

// ---- Frames -----------------------------------------------------------------
static s32 loudnessOf(int gain) {
	int v = (gain * 1907825 >> 16) + 2090, part = v & 127, bend = part + (part * (128 - part) * -174 >> 16);
	s32 whole = 1 << (v >> 7);
	return v < 2048 ? whole + (whole * bend >> 7) : whole + (whole >> 7) * bend;
}

void silkReset(const u8 *data) {
	s = {};
	s.next = data;
	s.frame = 3;
	s.gain = 10;
	for (s16 &v : played) v = 0;
	for (s32 &v : gap) v = 0;
}

// The rest of a packet is still in the reader, and the next frame repeats parts of the last ones.
BIG static struct { decltype(s) state; Reader reader; s16 played[PAST + FRAME]; s32 gap[ORDER + PART]; } held;
void silkHold() {
	held.state = s;
	held.reader = reader;
	memcpy(held.played, played, sizeof played);
	memcpy(held.gap, gap, sizeof gap);
}
void silkResume() {
	s = held.state;
	reader = held.reader;
	memcpy(played, held.played, sizeof played);
	memcpy(gap, held.gap, sizeof gap);
}

const s16 *silkDecode() {
	s16 *out = played + PAST;
	copy(played, played + FRAME, PAST * sizeof *played / 32);
	if (s.frame == 3) openPacket();
	bool first = !s.frame;
	int type, offset;
	if (s.active >> s.frame & 1) type = pick(typeActive) + 2; else type = pick(typeQuiet);
	offset = type & 1;
	type >>= 1;

	s32 loudness[PARTS];
	for (int k = 0; k < PARTS; k++) {
		if (!k && first) {
			int gain = pick(gainFirst[type]) << 3, least = s.gain - 16;
			gain += pick(uniform8);
			s.gain = gain > least ? gain : least;
		} else {
			int change = pick(gainChange) - 4, steep = 8 + s.gain;
			s.gain += change > steep ? 2 * change - steep : change;
		}
		if (s.gain < 0) s.gain = 0; else if (s.gain > 63) s.gain = 63;
		loudness[k] = loudnessOf(s.gain);
	}

	// The first half of the frame can have a filter between the last one and this one.
	s16 shape[ORDER];
	readShape(shape, type);
	int blend = pick(blends);
	if (!s.started) blend = 4;
	s.started = true;
	s32 filters[2][ORDER];
	int steps = s.steps[s.frame];
	makeFilter(filters[1], shape, steps >> 4);
	if (blend < 4) {
		s16 between[ORDER];
		for (int i = 0; i < ORDER; i++) between[i] = s.shape[i] + (blend * (shape[i] - s.shape[i]) >> 2);
		makeFilter(filters[0], between, steps & 15);
	}
	for (int i = 0; i < ORDER; i++) s.shape[i] = shape[i];

	int lags[PARTS], tapsOf[PARTS], period = 0, less = 1 << 14;
	if (type == VOICED) {
		int change = first || s.lastType != VOICED ? 0 : pick(lagChange), lag;
		if (change) lag = s.lastLag + change - 9;
		else { lag = pick(lagFirst) * 8; lag += pick(uniform8); }
		s.lastLag = lag;
		int contour = pick(contours);
		for (int k = 0; k < PARTS; k++) {
			int v = MIN_LAG + lag + contourLags[k][contour];
			lags[k] = v < MIN_LAG ? MIN_LAG : v > MAX_LAG ? MAX_LAG : v;
		}
		period = pick(periods);
		for (int &n : tapsOf) n = pick(period == 0 ? taps0 : period == 1 ? taps1 : taps2);
		// What's repeated from before the frame is a bit quieter. The first one in a packet says how much.
		static const u8 thirds[3] = { 128, 64, 0 };
		static const s16 quieter[3] = { 15565, 12288, 8192 };
		less = quieter[first ? pick(thirds) : 0];
	}
	u32 seed = pick(uniform4);
	bool wasVoiced = s.lastType == VOICED;
	s.lastType = type;
	s.frame++;

	// The pulses are in the same place as the samples that they turn into.
	readPulses(out, type, offset);
	for (int k = 0; k < PARTS; k++, out += PART) {
		s32 *in = gap + ORDER;
		if (k || !wasVoiced) copy(gap, gap + PART, ORDER * sizeof *gap / 32);
		const s32 *filter = filters[blend == 4 || k > 1];
		seed = addSource(in, out, seed, loudness[k], offsets[type >> 1][offset]);
		if (type != VOICED) {
			if (!k && wasVoiced) for (int i = -ORDER; i < 0; i++) in[i] = out[i] * (1 << GAP_BITS);
			mouth(in, filter, PART);
			play(out, in, PART);
			continue;
		}
		const s8 *t = period == 0 ? tapValues0[tapsOf[k]] : period == 1 ? tapValues1[tapsOf[k]] : tapValues2[tapsOf[k]];
		s32 full[TAPS], quiet[TAPS];
		for (int i = 0; i < TAPS; i++) { full[i] = t[i] << (TAP_BITS - 7); quiet[i] = (full[i] * less + (1 << 13)) >> 14; }
		int lag = lags[k], at = k * PART, n = 0;
		if (blend == 4 || k < 2) { // the reference decoder forgets about it when it changes the filter
			// Up to here, everything that's repeated is from before the frame.
			int only = lag - 2 - at;
			if (only > PART) only = PART;
			if (only > 0) {
				fillGap(in, out, out - lag + 2, quiet);
				mouth(in, filter, only);
				repeat(out, in, out - lag + 2, quiet, only);
				n = only;
			}
			// And then there are up to four samples where only some of it is.
			for (; n < PART && at + n < lag + 2; n++) {
				s32 some[TAPS];
				for (int i = 0; i < TAPS; i++) some[i] = at + n - lag + 2 - i < 0 ? quiet[i] : full[i];
				fillGap(in + n, out + n, out + n - lag + 2, some);
				mouth(in + n, filter, 1);
				repeat(out + n, in + n, out + n - lag + 2, some, 1);
			}
		}
		if (n < PART) {
			fillGap(in + n, out + n, out + n - lag + 2, full);
			mouth(in + n, filter, PART - n);
			repeat(out + n, in + n, out + n - lag + 2, full, PART - n);
		}
	}
	return played + PAST;
}
