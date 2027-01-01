// SPDX-License-Identifier: GPL-3.0-or-later
// Prints the tables of SILK's wideband mode, from Opus's sources, for src/silk_tables.h. The license at the top of that file isn't printed.
// After `make silkpack`, with ~/gits/opus as O:
//   gcc -O1 -DHAVE_CONFIG_H -Ibuild/opus -I$O/include -I$O/src -I$O/celt -I$O/silk tools/silktables.c build/opus/libopus.a -lm -o build/silktables
#include <stdio.h>
#include "config.h"
#include "main.h"
#include "pitch_est_defines.h"
static void list(const char *type, const char *name, const void *p, int size, int sign, int n, int row) {
	printf("static const %s %s[%d]", type, name, n / row);
	if (row > 1) printf("[%d]", row);
	printf(" = {");
	for (int i = 0; i < n; i++) {
		int v = size == 1 ? sign ? ((const int8_t *)p)[i] : ((const uint8_t *)p)[i] : ((const int16_t *)p)[i];
		if (row > 1 && i % row == 0) printf("%s\n\t{ ", i ? " }," : "");
		else if (row == 1 && i % 24 == 0) printf("\n\t");
		else printf(" ");
		printf("%d%s", v, row > 1 && i % row == row - 1 ? "" : ",");
	}
	printf("%s\n};\n", row > 1 ? " }" : "");
}
#define U8(name, p, n, row) list("u8", name, p, 1, 0, n, row)
#define S8(name, p, n, row) list("s8", name, p, 1, 1, n, row)
#define S16(name, p, n, row) list("s16", name, p, 2, 1, n, row)
int main(void) {
	const silk_NLSF_CB_struct *c = &silk_NLSF_CB_WB;
	U8("typeActive", silk_type_offset_VAD_iCDF, 4, 1);
	U8("typeQuiet", silk_type_offset_no_VAD_iCDF, 2, 1);
	U8("gainFirst", silk_gain_iCDF, 24, 8);
	U8("gainChange", silk_delta_gain_iCDF, 41, 1);
	U8("shapeFirst", c->CB1_iCDF, 64, 32);
	U8("shapeRest", c->ec_iCDF, 72, 9);
	U8("shapeSelect", c->ec_sel, 256, 8);
	U8("shapeFollow", c->pred_Q8, 30, 1);
	U8("shapeCentre", c->CB1_NLSF_Q8, 512, 16);
	printf("// 1 << 42, divided by the weights that Opus has, and rounded up. It gives the same results as dividing by them.\nstatic const u32 shapeScale[32][16] = {");
	for (int i = 0; i < 512; i++) printf("%s%u,%s", i % 16 ? " " : "\n\t{ ", (unsigned)(((1ll << 42) + c->CB1_Wght_Q9[i] - 1) / c->CB1_Wght_Q9[i]), i % 16 == 15 ? " }," : "");
	printf("\n};\n");
	S16("shapeApart", c->deltaMin_Q15, 17, 1);
	printf("enum { SHAPE_STEP = %d };\n", c->quantStepSize_Q16);
	U8("shapeFar", silk_NLSF_EXT_iCDF, 7, 1);
	U8("blends", silk_NLSF_interpolation_factor_iCDF, 5, 1);
	S16("cosines", silk_LSFCosTab_FIX_Q12, 129, 1);
	U8("lagFirst", silk_pitch_lag_iCDF, 32, 1);
	U8("lagChange", silk_pitch_delta_iCDF, 21, 1);
	U8("contours", silk_pitch_contour_iCDF, 34, 1);
	S8("contourLags", silk_CB_lags_stage3, 136, 34);
	U8("periods", silk_LTP_per_index_iCDF, 3, 1);
	U8("taps0", silk_LTP_gain_iCDF_ptrs[0], 8, 1);
	U8("taps1", silk_LTP_gain_iCDF_ptrs[1], 16, 1);
	U8("taps2", silk_LTP_gain_iCDF_ptrs[2], 32, 1);
	S8("tapValues0", silk_LTP_vq_ptrs_Q7[0], 40, 5);
	S8("tapValues1", silk_LTP_vq_ptrs_Q7[1], 80, 5);
	S8("tapValues2", silk_LTP_vq_ptrs_Q7[2], 160, 5);
	U8("rates", silk_rate_levels_iCDF, 18, 9);
	U8("counts", silk_pulses_per_block_iCDF, 180, 18);
	// 16 entries for each count, with the ones for halves of 16, 8, 4 and 2 pulses one after the other.
	const opus_uint8 *levels[4] = { silk_shell_code_table3, silk_shell_code_table2, silk_shell_code_table1, silk_shell_code_table0 };
	static unsigned char splits[4 * 17 * 16 + 1];
	for (int l = 0; l < 4; l++) for (int n = 1; n <= 16; n++)
		for (int i = 0; i <= n; i++) splits[(l * 17 + n) * 16 + i] = levels[l][silk_shell_code_table_offsets[n] + i];
	printf("// How many pulses of a group are in its first half, for each level, and for each count in the whole group.\nenum { SPLIT_LEVEL = 17 * 16 };\n");
	U8("splits", splits, 4 * 17 * 16 + 1, 1);
	U8("signChances", silk_sign_iCDF, 42, 7);
	S16("offsets", silk_Quantization_Offsets_Q10, 4, 2);
}
