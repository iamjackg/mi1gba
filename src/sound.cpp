// Music, sound effects and spoken lines, mixed one video frame at a time. Music is either a
// recording or a list of notes for up to 12 voices, which play the samples of a
// soundfont. Effects are always recordings. Those are IMA ADPCM, each at its own
// sample rate, and start with the decoder's first value and step: see tools/adpcm.c.
// Spoken lines are ADPCM too, or SILK or ULC: see silk.cpp and ulc.cpp.
//
// There's a mode for headphones and one for the GBA's speaker, which can barely play
// anything below 700 Hz. The low notes would still use up most of the range of
// volumes, so the speaker mode filters them out and makes everything else louder. It also
// plays basses an octave higher, because they'd disappear, and makes 1000 Hz quieter, where
// the speaker resonates.
//
// SPDX-License-Identifier: GPL-3.0-or-later
#include "save.h"

enum { EFFECT = 1, LOOPS = 2, NOTES = 4, SPOKEN = 8, ULC = 16, SILK = 32, EFFECTS = 2 };
struct Clip {
	volatile int id; // 0 = off. Set last: soundMix can run in the middle of soundStart.
	const u8 *data;
	u32 pos, length; // in samples, or bytes for notes
	int flags;
	// For recordings. What's heard is between the last two samples that were decoded.
	u32 increment, between; // in 1/65536ths of a sample
	int before, value, stepIndex; // stepIndex: for ULC and SILK, how much of the block has been played
	int boost; // how much louder it is in the speaker mode, in 1/64ths
};
enum { SAME = 64 }; // a boost that doesn't change anything
static Clip music, effects[EFFECTS], line;
static int lastEffect;
static const s16 *block; // of the line, if it's SILK
static s16 ulcBlock[ULC_SAMPLES]; // if it's ULC
static volatile bool speaker = true;
static int volumes[VOLUMES] = { MAX_VOLUME, MAX_VOLUME, MAX_VOLUME };
static volatile bool silent; // while soundHold() and soundResume() move things around

// Notes are commands, with a voice in the low 4 bits of the first three kinds:
//   0x00 region, volume, increment (3 bytes)   start a note. The highest bit of the
//                                              increment is set for basses
//   0x10                                       release it
//   0x20                                       stop it at once
//   0x30 depth                                 set its vibrato
//   0x80 + n                                   wait n steps
//   0xFF                                       the end
// tools/notes.py writes them.
// When a note takes over a voice that's still playing, an extra one fades the old note out.
enum { VOICES = 12, EXTRA = 4, STEP = 76, STEPS = SOUND_FRAME / STEP, LFO_STEPS = 48, MAX_TAIL = 480 };

// How to play one sample. Positions and increments are in 1/65536ths of a sample.
// Samples go on for a while after their end, so a voice only has to check for it
// once per step.
struct Region {
	u32 offset, end, loop; // loop: how far to go back at the end, or 0 to stop
	u32 attack;            // added in each step until the level is at its highest
	u32 decay, sustain;    // fraction of the level that's left after a step, and where to stop
	u32 release, unused;
};
struct Voice {
	const Region *region; // null = off
	const s8 *data;
	u32 pos, increment;
	u32 level; // of the envelope, up to 1 << 31
	s32 gain;  // where the last step left it, in 1/65536ths, or -1 for a new note
	u8 volume, vibrato, stage, bass;
};
enum { ATTACK, DECAY, SUSTAIN, RELEASE, CUT };
static Voice voices[VOICES + EXTRA];
static int waiting, lfo, tail;

// In fast memory on the GBA, because they're not const.
static s16 steps[89] = {
	7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107, 118,
	130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963, 1060,
	1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358, 5894, 6484,
	7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767
};
static s8 moves[8] = { -1, -1, -1, -1, 2, 4, 6, 8 };

// What comes out for a mix of -512 to 511, where the hardware goes from -128 to 127.
// Loud peaks are rounded off, which sounds better than cutting them.
static s8 soft[1024];

void soundSetSpeaker(bool on) { speaker = on; }
bool soundOnSpeaker() { return speaker; }
void soundSetVolume(int kind, int volume) { volumes[kind] = volume; }
int soundVolume(int kind) { return volumes[kind]; }

static void barrier() { __asm__ volatile("" ::: "memory"); }

// What was playing when the pause menu opened.
struct Held { Clip music, effects[EFFECTS], line; Voice voices[VOICES + EXTRA]; int waiting, lfo, tail; };
BIG static Held kept;
void soundHold() {
	silent = true;
	barrier();
	kept.music = music;
	kept.waiting = waiting; kept.lfo = lfo; kept.tail = tail;
	memcpy(kept.voices, voices, sizeof voices);
	music.id = 0;
	for (int i = 0; i < EFFECTS; i++) { kept.effects[i] = effects[i]; effects[i].id = 0; }
	kept.line = line;
	if (HAS_SILK && line.id && line.flags & SILK) silkHold();
	if (HAS_ULC && line.id && line.flags & ULC) ulcHold(ulcBlock);
	line.id = 0;
	barrier();
	silent = false;
}
void soundResume() {
	voiceExample(false);
	silent = true;
	barrier();
	music = kept.music;
	waiting = kept.waiting; lfo = kept.lfo; tail = kept.tail;
	memcpy(voices, kept.voices, sizeof voices);
	for (int i = 0; i < EFFECTS; i++) effects[i] = kept.effects[i];
	line = kept.line;
	if (HAS_SILK && line.id && line.flags & SILK) silkResume();
	if (HAS_ULC && line.id && line.flags & ULC) ulcResume(ulcBlock);
	barrier();
	silent = false;
}

void soundInit() {
	enum { KNEE = 96, ROOM = 127 - KNEE };
	for (int i = 0; i < 512; i++) {
		int over = i - KNEE, v = over <= 0 ? i : KNEE + ROOM * over / (over + ROOM);
		soft[512 + i] = v;
		soft[511 - i] = -v;
	}
	enum { UNDER_VOICES = 6 }; // 12 dB less than the loudest
	if (hasVoices()) volumes[MUSIC] = UNDER_VOICES;
}
bool hasVoices() { return pack.numClips && pack.clips[(pack.numClips - 1) * CLIP_WORDS + 3] & SPOKEN; } // they're after everything else

static const u32 *findClip(int id) { // they're in order
	int from = 0, to = pack.numClips;
	while (from < to) {
		int middle = (from + to) >> 1;
		const u32 *c = pack.clips + CLIP_WORDS * middle;
		if ((int)c[0] == id) return c;
		if ((int)c[0] < id) from = middle + 1; else to = middle;
	}
	return 0;
}
static void setClip(Clip &v, const u32 *c) {
	v.data = pack.base + c[1];
	v.length = c[2];
	v.flags = c[3] & 0xFF;
	v.increment = c[3] >> 8;
	v.boost = c[4];
	v.pos = v.between = 0;
	if (v.flags & NOTES) return;
	v.before = v.value = rds16(v.data);
	v.stepIndex = v.data[2];
}
static void startLine(const u32 *c) {
	line.id = 0;
	barrier();
	setClip(line, c);
	if (HAS_SILK && line.flags & SILK) {
		line.stepIndex = SILK_SAMPLES + (u16)line.before; // skips the encoder's delay
		silkReset(line.data + 4);
	}
	if (HAS_ULC && line.flags & ULC) {
		line.before = line.value = 0;
		line.stepIndex = ULC_SAMPLES;
		ulcReset(line.data + 4);
	}
	barrier();
	line.id = c[0];
}
void voiceStop() { line.id = 0; }
bool voiceSpeaking() { return line.id && !(line.flags & EFFECT); }
int voiceLeft() {
	if (!line.id) return 0;
	int pause = line.data[3];
	return (uint64_t)(line.length - line.pos) * 0x10000 / line.increment / SOUND_FRAME + 1 + pause;
}
enum { LINE = 1 << 30, PARTS = 8, SPEAKERS = 4, NUMBERED = 1 << 29, NUMBERS = 1 << 16, TEXTS = 8191 }; // tools/pack.py makes the same numbers
static int startVoice(int id) {
	const u32 *c = findClip(id);
	if (!c) return 0;
	startLine(c);
	return voiceLeft();
}
int voiceStart(const u8 *text, int part, int speaker, int number) {
	uintptr_t at = (uintptr_t)text - (uintptr_t)pack.base;
	if (!text || part >= PARTS || at >= NUMBERED / (PARTS * SPEAKERS)) return 0;
	if (number >= 0 && !part) return number < NUMBERS ? startVoice(LINE | NUMBERED | at % TEXTS * NUMBERS | number) : 0;
	int id = LINE | at * PARTS * SPEAKERS | part, length = startVoice(id | speaker * PARTS);
	return length || !speaker ? length : startVoice(id);
}
int voiceStart(u32 number) { return startVoice(LINE | number); }
void voiceExample(bool on) {
	enum { SHORT = 60, LONG = 150 }; // in 60ths of a second
	if (!on) line.id = 0;
	else if (!line.id) {
		for (const u32 *c = pack.clips, *end = c + CLIP_WORDS * pack.numClips; c < end; c += CLIP_WORDS) {
			if (!(c[3] & SPOKEN) || c[3] & EFFECT) continue;
			startLine(c);
			int length = voiceLeft();
			if (length >= SHORT && length <= LONG) return;
			line.id = 0;
		}
	}
}
bool soundStart(int id) {
	const u32 *c = findClip(id);
	if (!c) return false;
	if (c[3] & SPOKEN) { startLine(c); return false; }
	bool isMusic = !(c[3] & EFFECT);
	if (isMusic && music.id == id && !tail) return false; // carries on
	Clip *v = &music;
	if (!isMusic) {
		v = 0;
		for (Clip &e : effects) if (e.id == id) v = &e;
		for (Clip &e : effects) if (!v && !e.id) v = &e;
		if (!v) v = &effects[lastEffect ^ 1];
		lastEffect = v - effects;
	}
	v->id = 0;
	barrier();
	setClip(*v, c);
	if (isMusic) {
		waiting = lfo = tail = 0;
		for (Voice &n : voices) n.region = 0;
	}
	barrier();
	if (v->length) v->id = id; // empty music only stops what was playing
	return isMusic;
}
void soundStop(int id) {
	if (id < 0 || music.id == id) music.id = 0;
	for (Clip &e : effects) if (id < 0 || e.id == id) e.id = 0;
}
int soundRunning(int id) {
	if (music.id == id) return 1;
	for (Clip &e : effects) if (e.id == id) return 1;
	return line.id == id;
}

HOT static void readNotes() {
	const u8 *p = music.data + music.pos;
	while (!waiting) {
		int c = *p++;
		if (c == 0xFF) {
			for (Voice &v : voices) v.stage = RELEASE;
			if (music.flags & LOOPS) { p = music.data; waiting = 1; }
			else { tail = 1; return; }
		} else if (c & 0x80) waiting = c & 0x7F;
		else {
			Voice &v = voices[c & 15];
			switch (c >> 4) {
			case 0:
				if (v.region) for (int i = VOICES; i < VOICES + EXTRA; i++) {
					if (voices[i].region) continue;
					voices[i] = v;
					voices[i].stage = CUT;
					break;
				}
				v.gain = -1;
				v.region = pack.regions + p[0];
				v.data = (const s8 *)pack.base + v.region->offset;
				v.volume = p[1];
				v.increment = p[2] | p[3] << 8 | (p[4] & 0x7F) << 16;
				v.bass = p[4] >> 7;
				v.pos = v.level = 0;
				v.vibrato = 0;
				v.stage = ATTACK;
				p += 5;
				break;
			case 1: v.stage = RELEASE; break;
			case 2: v.stage = CUT; break;
			case 3: v.vibrato = *p++; break;
			}
		}
	}
	music.pos = p - music.data;
}

static inline u32 scale(u32 level, u32 by) { return (uint64_t)level * by >> 32; }

HOT static void playNotes(s32 *mix, int boost, bool boosted) {
	for (int step = 0; step < STEPS; step++, mix += STEP) {
		if (tail) { if (++tail > MAX_TAIL) { music.id = 0; return; } }
		else {
			if (!waiting) readNotes();
			waiting--;
		}
		if (++lfo == LFO_STEPS) lfo = 0;
		int wave = lfo < LFO_STEPS / 2 ? lfo - LFO_STEPS / 4 : LFO_STEPS * 3 / 4 - lfo;
		bool any = false;
		for (Voice &v : voices) {
			const Region *r = v.region;
			if (!r) continue;
			any = true;
			u32 level = v.level;
			switch (v.stage) {
			case ATTACK: level += r->attack; if (level >= 0x7FFFFFFF - r->attack) v.stage = DECAY; break;
			case DECAY: level = scale(level, r->decay); if (level <= r->sustain) { level = r->sustain; v.stage = SUSTAIN; } break;
			case RELEASE: level = scale(level, r->release); break;
			case CUT: level = 0; break;
			}
			v.level = level;
			s32 gain = (level >> 16) * v.volume;
			bool last = gain < 2 << 15 && v.stage != ATTACK;
			// The volume glides from one step to the next, because jumps can be heard as clicks.
			s32 target = last ? 0 : (gain >> 6) * boost << 1, now = v.gain;
			if (now < 0) now = v.stage == ATTACK ? 0 : target; // most samples start with a sharp attack of their own
			s32 change = (target - now) / (STEP / 4);
			v.gain = target;
			u32 pos = v.pos, increment = v.increment;
			if (v.bass && boosted) increment *= 2;
			if (v.vibrato) increment += (s32)(increment >> 4) * (wave * v.vibrato) >> 12;
			const s8 *data = v.data;
			s32 *m = mix;
			for (int n = STEP / 4; n; n--) {
				gain = now >> 16;
				now += change;
				s32 a = m[0], b = m[1], c = m[2], d = m[3];
				a += data[pos >> 16] * gain; pos += increment;
				b += data[pos >> 16] * gain; pos += increment;
				c += data[pos >> 16] * gain; pos += increment;
				d += data[pos >> 16] * gain; pos += increment;
				m[0] = a; m[1] = b; m[2] = c; m[3] = d;
				m += 4;
			}
			if (pos >= r->end) {
				if (r->loop) pos -= r->loop;
				else v.region = 0;
			}
			if (last) v.region = 0;
			v.pos = pos;
		}
		if (tail && !any) { music.id = 0; return; }
	}
}

HOT static void playRecording(Clip &c, s32 *mix, int boost) {
	const u8 *data = c.data + 4;
	u32 pos = c.pos, length = c.length, increment = c.increment, between = c.between;
	int before = c.before, v = c.value, index = c.stepIndex;
	for (int n = 0; n < SOUND_FRAME; n++) {
		mix[n] += (before + ((v - before) * (int)(between >> 1) >> 15)) * boost >> 6;
		between += increment;
		if (between < 0x10000) continue;
		between -= 0x10000;
		before = v;
		if (pos >= length) {
			if (!(c.flags & LOOPS)) { c.id = 0; break; }
			pos = 0;
			v = rds16(c.data);
			index = c.data[2];
		}
		int code = data[pos >> 1] >> ((pos & 1) << 2) & 15;
		int step = steps[index], change = step >> 3;
		if (code & 4) change += step;
		if (code & 2) change += step >> 1;
		if (code & 1) change += step >> 2;
		v += code & 8 ? -change : change;
		if (v > 32767) v = 32767; else if (v < -32768) v = -32768;
		index += moves[code & 7];
		if (index < 0) index = 0; else if (index > 88) index = 88;
		pos++;
	}
	c.pos = pos;
	c.between = between;
	c.before = before;
	c.value = v;
	c.stepIndex = index;
}

// Straight lines between the samples also leave a mirror image of the highest notes above them. tools/pack.py makes those
// notes louder to make up for what the lines take away, and with that, the image is about as loud as what was there in the
// recording. It only works because it's mostly the noise of consonants.
HOT static void playUlc(Clip &c, s32 *mix, int boost) {
	u32 pos = c.pos, length = c.length, increment = c.increment, between = c.between;
	int before = c.before, v = c.value, at = c.stepIndex;
	for (int n = 0; n < SOUND_FRAME; n++) {
		mix[n] += (before + ((v - before) * (int)(between >> 1) >> 15)) * boost >> 6;
		between += increment;
		if (between < 0x10000) continue;
		between -= 0x10000;
		before = v;
		if (pos >= length) { c.id = 0; break; }
		if (at == ULC_SAMPLES) { ulcDecode(ulcBlock); at = 0; }
		v = ulcBlock[at++];
		pos++;
	}
	c.pos = pos;
	c.between = between;
	c.before = before;
	c.value = v;
	c.stepIndex = at;
}

// These have the same rate as the mix, so there's nothing between the samples.
HOT static void playSilk(Clip &c, s32 *mix, int boost) {
	int at = c.stepIndex;
	for (int left = SOUND_FRAME; left;) {
		while (at >= SILK_SAMPLES) { block = silkDecode(); at -= SILK_SAMPLES; }
		int n = SILK_SAMPLES - at, rest = c.length - c.pos;
		if (n > left) n = left;
		if (n > rest) n = rest;
		if (!n) { c.id = 0; break; }
		const s16 *from = block + at;
		for (int i = n; i; i--) *mix++ += *from++ * boost >> 6;
		at += n;
		left -= n;
		c.pos += n;
	}
	c.stepIndex = at;
}

// Two filters in a row. Each one follows the low frequencies with a running average, and
// takes it away. Together they make 440 Hz 6 dB quieter, and 100 Hz 25 dB.
// The third one is a state variable filter, which finds what's around 1000 Hz. Half of
// that is taken away, or 6 dB.
HOT static void fitSpeaker(s32 *mix) {
	static s32 low, lower, below, around;
	s32 a = low, b = lower, c = below, d = around;
	for (int n = 0; n < SOUND_FRAME; n++) {
		s32 v = mix[n];
		a += (v - a) >> 3;
		v -= a;
		b += (v - b) >> 3;
		v -= b;
		c += d * 11 >> 5; // 11/32 = 2 sin(pi 1000 / 18157)
		d += (v - c - (d >> 1)) * 11 >> 5;
		mix[n] = v - (d >> 2);
	}
	low = a;
	lower = b;
	below = c;
	around = d;
}

// In 1/64ths. Each step is 3 dB.
static int loudness(int boost, int volume) {
	static const u8 steps[MAX_VOLUME + 1] = { 0, 3, 4, 6, 8, 11, 16, 23, 32, 45, 64 };
	return boost * steps[volume] >> 6;
}

HOT void soundMix(s8 *out) {
	static s32 mix[SOUND_FRAME];
	bool boosted = speaker;
	for (int n = 0; n < SOUND_FRAME; n += 4) mix[n] = mix[n + 1] = mix[n + 2] = mix[n + 3] = 0;
	if (music.id && !silent) {
		int boost = loudness(boosted ? music.boost : (int)SAME, volumes[MUSIC]);
		if (music.flags & NOTES) playNotes(mix, boost, boosted);
		else playRecording(music, mix, boost);
	}
	for (Clip &e : effects) if (e.id && !silent) playRecording(e, mix, loudness(boosted ? e.boost : (int)SAME, volumes[EFFECTS_VOLUME]));
	if (line.id && !silent) { // it can be a sound effect too, from the Ultimate Talkie Edition
		int boost = loudness(boosted ? line.boost : (int)SAME, volumes[line.flags & EFFECT ? EFFECTS_VOLUME : VOICES_VOLUME]);
		if (HAS_SILK && line.flags & SILK) playSilk(line, mix, boost);
		else if (HAS_ULC && line.flags & ULC) playUlc(line, mix, boost);
		else playRecording(line, mix, boost);
	}
	if (boosted) fitSpeaker(mix);
	for (int n = 0; n < SOUND_FRAME; n++) {
		int v = (mix[n] + 128) >> 8;
		out[n] = soft[512 + (v > 511 ? 511 : v < -512 ? -512 : v)];
	}
}

// ---- Saved games ------------------------------------------------------------
// If the ROM has been built with other sounds since then, the positions in them don't mean anything anymore, and what was
// playing starts from the beginning.
static void syncClip(Sync &s, Clip &c, bool same) {
	int id = c.id;
	s.values(id);
	if (!id) { if (s.loading) c.id = 0; return; }
	Clip was = c;
	s.values(was.pos, was.between, was.before, was.value, was.stepIndex);
	if (!s.loading) return;
	const u32 *from = findClip(id);
	c.id = 0;
	if (!from) return;
	setClip(c, from);
	if (same) { c.pos = was.pos; c.between = was.between; c.before = was.before; c.value = was.value; c.stepIndex = was.stepIndex; }
	c.id = id;
}
void syncSound(Sync &s) {
	u32 table = 0;
	for (int i = 0; i < CLIP_WORDS * pack.numClips; i++) table = (table ^ pack.clips[i]) * 0x01000193;
	u32 then = table;
	s.values(then);
	bool same = then == table;
	// If somebody was talking, the rest of that part is only on the screen.
	if (s.loading) kept.line.id = 0;
	syncClip(s, kept.music, same);
	for (Clip &c : kept.effects) syncClip(s, c, same);
	s.values(kept.waiting, kept.lfo, kept.tail, lastEffect);
	for (Voice &v : kept.voices) {
		int region = v.region ? v.region - pack.regions : -1;
		s.values(region);
		if (region < 0) { v.region = 0; continue; }
		s.values(v.pos, v.increment, v.level, v.gain, v.volume, v.vibrato, v.stage, v.bass);
		if (!s.loading) continue;
		v.region = same ? pack.regions + region : 0;
		if (same) v.data = (const s8 *)pack.base + v.region->offset;
	}
	if (!same) kept.waiting = kept.tail = 0;
	int unused[2] = {};
	if (s.version >= 4) s.values(unused[0], unused[1]);
}
