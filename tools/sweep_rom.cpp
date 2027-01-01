// A ROM for measuring the GBA's speaker: plays a tone that slides from low to high, first
// quiet and then loud, over and over. tools/sweep.py makes the sound and analyses a recording.
//
// SPDX-License-Identifier: GPL-3.0-or-later
#include <tonc.h>

extern "C" const u8 sweep_data[], sweep_end[];

static void stop() {
	REG_DMA1CNT = 0;
	REG_TM0CNT = 0;
	REG_SNDDSCNT = SDS_ARESET;
}
static void play() {
	stop();
	REG_SNDSTAT = SSTAT_ENABLE;
	REG_SNDDSCNT = SDS_A100 | SDS_AR | SDS_AL | SDS_ATMR0 | SDS_ARESET;
	REG_SNDBIAS = (REG_SNDBIAS & 0x3FFF) | 1 << 14; // 65536 Hz, like the game
	REG_DMA1SAD = (u32)sweep_data;
	REG_DMA1DAD = (u32)&REG_FIFO_A;
	REG_DMA1CNT = DMA_ENABLE | DMA_AT_FIFO | DMA_32 | DMA_REPEAT | DMA_DST_FIXED;
	REG_TM0D = 65536 - 512; // 32768 Hz, exactly two of the sound chip's own samples
	REG_TM0CNT = TM_ENABLE;
}

int main() {
	irq_init(0);
	irq_add(II_VBLANK, 0);
	REG_DISPCNT = DCNT_MODE3 | DCNT_BG2;
	tte_init_bmp_default(3);
	tte_init_con();
	tte_write("#{P:8,12}SPEAKER TEST"
		"#{P:8,36}Unplug the headphones and turn the"
		"#{P:8,48}volume up to about three quarters."
		"#{P:8,68}Start the recording on the PC, put"
		"#{P:8,80}the speaker close to its microphone"
		"#{P:8,92}and press A. It repeats until you"
		"#{P:8,104}press A again.");
	// It ends in silence, so it doesn't matter exactly when it starts over.
	const int length = (sweep_end - sweep_data) / 549 - 4; // in frames
	bool on = false;
	int frame = 0;
	while (1) {
		VBlankIntrWait();
		key_poll();
		if (key_hit(KEY_A)) {
			on = !on;
			if (!on) stop();
			frame = 0;
			tte_erase_rect(8, 130, 232, 142);
			tte_write(on ? "#{P:8,130}Playing" : "#{P:8,130}Stopped");
		}
		if (on && frame++ % length == 0) play();
	}
}
