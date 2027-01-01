// SPDX-License-Identifier: GPL-3.0-or-later
// Compresses speech with the SILK half of Opus, for silk.cpp. Include it once, instead of compiling silk.cpp too.
#pragma once
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vector>
extern "C" {
#include "config.h"
#include "opus.h"
#include "opus_private.h"
#include "main.h"
}
namespace gba {
#include "../src/silk.cpp"
}

inline std::vector<int16_t> samples(const char *path) {
	std::vector<int16_t> v;
	FILE *f = path ? fopen(path, "rb") : stdin;
	int16_t one;
	while (f && fread(&one, 2, 1, f) == 1) v.push_back(one);
	if (f && path) fclose(f);
	return v;
}

// Finds which filters the reference decoder softens, by comparing its filters with ours. True if there are any.
struct Filters {
	silk_decoder_state state = {};
	bool started = false;
	Filters() {
		silk_init_decoder(&state);
		state.nb_subfr = 4;
		silk_decoder_set_fs(&state, 16, 16000);
	}
	static int steps(const opus_int16 *shape) {
		opus_int16 theirs[16];
		int32_t ours[16];
		silk_NLSF2A(theirs, shape, 16, 0);
		for (int n = 0; n < 16; n++) {
			gba::makeFilter(ours, shape, n);
			bool same = true;
			for (int k = 0; k < 16; k++) if (ours[15 - k] != theirs[k]) same = false;
			if (same) return n;
		}
		fprintf(stderr, "a filter is different\n");
		exit(5);
	}
	bool check(const uint8_t *data, int size, uint8_t *out) {
		ec_dec range;
		ec_dec_init(&range, (uint8_t *)data, size);
		for (int i = 0; i < 3; i++) state.VAD_flags[i] = ec_dec_bit_logp(&range, 1);
		if (ec_dec_bit_logp(&range, 1)) exit(6);
		for (int i = 0; i < 3; i++) {
			opus_int16 pulses[320], shape[16], between[16];
			silk_decode_indices(&state, &range, i, 0, i ? CODE_CONDITIONALLY : CODE_INDEPENDENTLY);
			silk_decode_pulses(&range, pulses, state.indices.signalType, state.indices.quantOffsetType, 320);
			silk_NLSF_decode(shape, state.indices.NLSFIndices, state.psNLSF_CB);
			out[i] = steps(shape) << 4;
			int blend = state.indices.NLSFInterpCoef_Q2;
			if (blend < 4 && started) {
				for (int k = 0; k < 16; k++) between[k] = state.prevNLSF_Q15[k] + (blend * (shape[k] - state.prevNLSF_Q15[k]) >> 2);
				out[i] |= steps(between);
			}
			memcpy(state.prevNLSF_Q15, shape, sizeof shape);
			started = true;
		}
		return out[0] | out[1] | out[2];
	}
};

// Packets of 60 ms, each after its size in a byte. After a 255, there's the size in two bytes and what Filters found in three.
// The packets are ordinary Opus, without their first byte because it's always the same. The encoder is told that the samples are at 16 kHz.
struct Speech {
	std::vector<uint8_t> data;
	std::vector<int16_t> decoded; // by libopus
	int delay;                    // how many samples to skip at the start
};
inline Speech compress(const std::vector<int16_t> &in, double kbps) {
	enum { TOC = 11 << 3, SAMPLES = 960 };
	Speech s;
	Filters filters;
	int error;
	OpusEncoder *enc = opus_encoder_create(16000, 1, OPUS_APPLICATION_RESTRICTED_SILK, &error);
	if (error || opus_encoder_ctl(enc, OPUS_SET_BITRATE((int)(kbps * 1000))) || opus_encoder_ctl(enc, OPUS_SET_BANDWIDTH(OPUS_BANDWIDTH_WIDEBAND))
		|| opus_encoder_ctl(enc, OPUS_SET_COMPLEXITY(10)) || opus_encoder_ctl(enc, OPUS_SET_VBR(1)) || opus_encoder_ctl(enc, OPUS_SET_VBR_CONSTRAINT(0))
		|| opus_encoder_ctl(enc, OPUS_SET_SIGNAL(OPUS_SIGNAL_VOICE)) || opus_encoder_ctl(enc, OPUS_SET_EXPERT_FRAME_DURATION(OPUS_FRAMESIZE_60_MS))
		|| opus_encoder_ctl(enc, OPUS_GET_LOOKAHEAD(&s.delay))) exit(2);
	OpusDecoder *dec = opus_decoder_create(16000, 1, &error);
	for (size_t at = 0; at < in.size() + s.delay; at += SAMPLES) {
		int16_t pcm[SAMPLES] = {}, back[SAMPLES];
		for (size_t i = 0; i < SAMPLES && at + i < in.size(); i++) pcm[i] = in[at + i];
		uint8_t packet[1500], steps[3];
		int size = opus_encode(enc, pcm, SAMPLES, packet, sizeof packet);
		if (size < 2 || packet[0] != TOC) { fprintf(stderr, "unexpected packet: %d bytes, %02x\n", size, packet[0]); exit(3); }
		if (opus_decode(dec, packet, size, back, SAMPLES, 0) != SAMPLES) exit(4);
		s.decoded.insert(s.decoded.end(), back, back + SAMPLES);
		size--;
		if (filters.check(packet + 1, size, steps) || size >= 255) s.data.insert(s.data.end(), { 255, (uint8_t)size, (uint8_t)(size >> 8), steps[0], steps[1], steps[2] });
		else s.data.push_back(size);
		s.data.insert(s.data.end(), packet + 1, packet + 1 + size);
	}
	opus_encoder_destroy(enc);
	opus_decoder_destroy(dec);
	return s;
}
// How much quieter the difference between our decoder and libopus's is than the speech, in dB.
inline double likeOpus(const Speech &s) {
	enum { LATER = 13 }; // libopus waits for this many samples more
	std::vector<int16_t> ours;
	gba::silkReset(s.data.data());
	for (size_t n = 0; n < s.decoded.size(); n += gba::SILK_SAMPLES) { const int16_t *p = gba::silkDecode(); ours.insert(ours.end(), p, p + gba::SILK_SAMPLES); }
	double noise = 1, signal = 1;
	for (size_t n = 0; n + LATER < ours.size(); n++) { double e = s.decoded[n + LATER] - ours[n]; noise += e * e; signal += (double)ours[n] * ours[n]; }
	return 10 * log10(signal / noise);
}
