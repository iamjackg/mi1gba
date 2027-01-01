// The GBA side: video, sound, buttons and timing.
//
// SPDX-License-Identifier: GPL-3.0-or-later
#include <initializer_list>
#include <stdio.h>
#include <tonc.h>
#include "save.h"

extern "C" const u8 game_data[];

static volatile u32 frames;
static int bright; // 0 = black, 16 = full
static volatile bool flip;     // there's a new picture to show at the next vblank
alignas(4) static u16 colors[256]; // for that picture, because the game can already be changing the palette for the one after it
static bool newColors;
static volatile int blend = 16; // how dark to make it

// ---- Sound ------------------------------------------------------------------
// Two buffers of one video frame each are played in turn, by DMA1 at the rate of
// Timer 0. The rate is an exact number of samples per frame, so the two stay in step.
enum { TIMER_RATE = 65536 - 280896 / SOUND_FRAME };
alignas(4) static s8 pcm[2][SOUND_FRAME];

static int playing = 1;
IWRAM_CODE static void swapSound() {
	playing ^= 1;
	if (!playing) { // back to the first buffer
		REG_DMA1CNT = 0;
		REG_DMA1SAD = (u32)pcm[0];
		REG_DMA1CNT = DMA_ENABLE | DMA_AT_FIFO | DMA_32 | DMA_REPEAT | DMA_DST_FIXED;
	}
}
static void playerInit() {
	REG_SNDSTAT = SSTAT_ENABLE;
	// The sound chip picks up our samples 65536 times a second. It's half of that unless it's
	// changed, and then they last longer or shorter than they should, which adds noise.
	REG_SNDBIAS = (REG_SNDBIAS & 0x3FFF) | 1 << 14;
	REG_SNDDSCNT = SDS_A100 | SDS_AR | SDS_AL | SDS_ATMR0 | SDS_ARESET;
	REG_DMA1SAD = (u32)pcm[0];
	REG_DMA1DAD = (u32)&REG_FIFO_A;
	REG_TM0D = TIMER_RATE;
	// DMA fetches 16 samples every 12 lines, counted from here. Starting at line 70
	// puts the vblank halfway between two fetches, so swapSound can be up to 6
	// lines late.
	while (REG_VCOUNT != 70) {}
	REG_DMA1CNT = DMA_ENABLE | DMA_AT_FIFO | DMA_32 | DMA_REPEAT | DMA_DST_FIXED;
	REG_TM0CNT = TM_ENABLE;
}

// Copies pixels from an odd address, which DMA can't do, to one that's a multiple of 4. bytes has to be a multiple of 16.
template <int SHIFT> HOT static void copyShifted(u32 *dst, const u32 *src, int bytes) {
	u32 rest = *src++;
	__asm__ volatile(
		"1: ldmia %[src]!, {r4-r7}\n"
		"mov %[rest], %[rest], lsr %[shift]\n"
		"orr r3, %[rest], r4, lsl %[other]\n"
		"mov r4, r4, lsr %[shift]\n"
		"orr r4, r4, r5, lsl %[other]\n"
		"mov r5, r5, lsr %[shift]\n"
		"orr r5, r5, r6, lsl %[other]\n"
		"mov r6, r6, lsr %[shift]\n"
		"orr r6, r6, r7, lsl %[other]\n"
		"mov %[rest], r7\n"
		"stmia %[dst]!, {r3-r6}\n"
		"subs %[bytes], %[bytes], #16\n"
		"bgt 1b\n"
		: [src] "+r"(src), [dst] "+r"(dst), [rest] "+r"(rest), [bytes] "+r"(bytes)
		: [shift] "I"(SHIFT), [other] "I"(32 - SHIFT) : "r3", "r4", "r5", "r6", "r7", "cc", "memory");
}

extern "C" {
void plat_copy(void *dst, const void *src, int bytes) {
	if ((u32)src & 1) {
		const u32 *from = (const u32 *)((u32)src & ~3);
		if ((u32)src & 2) copyShifted<24>((u32 *)dst, from, bytes); else copyShifted<8>((u32 *)dst, from, bytes);
		return;
	}
	// The sound DMA has priority over this one, so copies don't interrupt it.
	// If it was asked for 0 of something, it would copy as much as it can.
	if (bytes < 2) return;
	if (((u32)src | (u32)dst | bytes) & 3) DMA_TRANSFER(dst, src, bytes / 2, 3, DMA_CPY16);
	else DMA_TRANSFER(dst, src, bytes / 4, 3, DMA_CPY32);
}

void plat_clear(void *dst, int bytes) {
	enum { PIECE = 8 * SCREEN_W }; // the sound can't wait for more
	for (u8 *at = (u8 *)dst; bytes > 0; at += PIECE, bytes -= PIECE) dma3_fill(at, 0, bytes < PIECE ? bytes : (int)PIECE);
}

void plat_fatal(const char *msg, int a, int b) {
	REG_SNDSTAT = 0;
	REG_BLDCNT = 0;
	REG_DISPCNT = DCNT_MODE3 | DCNT_BG2;
	tte_init_bmp_default(3);
	tte_init_con();
	m3_fill(RGB15(8, 0, 0));
	tte_printf("#{P:8,16}This is as far as it goes.#{P:8,40}%s#{P:8,56}(%d, %d)  room %d", msg, a, b, room.num);
	while (1) VBlankIntrWait();
}
}

IWRAM_CODE static void onVBlank() {
	frames = frames + 1;
	swapSound();
	// Before the mixing, which can take longer than the vblank lasts.
	REG_BLDY = BLDY_BUILD(blend);
	REG_BG2Y = uiPaused() ? 0 : shakeOffset(frames) << 8;
	if (flip) {
		// Not with DMA3: this can interrupt the game right when it's about to copy a row of the picture with it, and that row would be wrong.
		if (newColors) { dma_cpy(pal_bg_mem, colors, sizeof colors / 4, 2, DMA_CPY32); newColors = false; }
		REG_DISPCNT ^= DCNT_PAGE;
		flip = false;
	}
	soundMix(pcm[playing ^ 1]);
}

// If the vblank comes right after looking at flip, this doesn't wait for another one, which VBlankIntrWait() would.
static void waitForFlip() { while (flip) IntrWait(0, IRQ_VBLANK); }

// Before calling this, the last one has to be on the screen already.
static void flipSoon() {
	if (paletteDirty) { memcpy(colors, palette, sizeof colors); paletteDirty = false; newColors = true; }
	flip = true;
}

static u8 *hiddenPage() { return (u8 *)MEM_VRAM + (REG_DISPCNT & DCNT_PAGE ? 0 : 0xA000); }

// Doesn't wait until the picture is on the screen, so that the next tick can start earlier.
static void present() {
	waitForFlip();
	// The page being drawn is the one that isn't on show.
	u16 *page = (u16 *)hiddenPage();
	// In pieces of 8 lines, because interrupts wait for DMA and the sound can't wait long.
	if (canvas == screen) for (int y = 0; y < SCREEN_H; y += 8) dma3_cpy(page + y * SCREEN_W / 2, screen + y * SCREEN_W, 8 * SCREEN_W);
	blend = 16 - bright;
	flipSoon();
}

// ---- Changing rooms ---------------------------------------------------------
// These draw straight on the page that's on show, in squares of 8 pixels. from is where the picture is, or null for black.
static void drawSquare(int x, int y, int w, int h, const u8 *from) {
	u32 *out = (u32 *)(MEM_VRAM + (REG_DISPCNT & DCNT_PAGE ? 0xA000 : 0) + y * SCREEN_W + x);
	const u32 *in = (const u32 *)(from + y * SCREEN_W + x);
	for (; h--; out += SCREEN_W / 4, in += SCREEN_W / 4)
		for (int i = 0; i < w / 4; i++) out[i] = from ? in[i] : 0;
}
// From the edges of the screen to the middle.
static void iris(const u8 *from) {
	enum { STEP = 8, FRAMES = 2 };
	for (int d = 0; d < SCREEN_H / 2; d += STEP) {
		int w = SCREEN_W - 2 * d, h = SCREEN_H - 2 * d;
		drawSquare(d, d, w, STEP, from);
		drawSquare(d, d + h - STEP, w, STEP, from);
		drawSquare(d, d, STEP, h, from);
		drawSquare(d + w - STEP, d, STEP, h, from);
		for (int i = 0; i < FRAMES; i++) VBlankIntrWait();
	}
}
// In pieces of 8x4 pixels, in a random order.
static void dissolve(const u8 *from) {
	enum { W = 8, H = 4, COLUMNS = SCREEN_W / W, COUNT = COLUMNS * (SCREEN_H / H), FRAMES = 14 };
	// This goes through every number from 1 to 2047 once.
	u32 n = 1;
	for (int i = 0; i < 2047; i++) {
		if (n <= COUNT) drawSquare((n - 1) % COLUMNS * W, (n - 1) / COLUMNS * H, W, H, from);
		n = n >> 1 ^ (n & 1 ? 0x500 : 0);
		if (i % (2047 / FRAMES) == 0) VBlankIntrWait();
	}
}
// Shows what's in screen[] for the first time.
static void wipeIn(int kind) {
	waitForFlip();
	u16 *page = (u16 *)(MEM_VRAM + (REG_DISPCNT & DCNT_PAGE ? 0 : 0xA000));
	for (int y = 0; y < SCREEN_H; y += 8) dma3_fill(page + y * SCREEN_W / 2, 0, 8 * SCREEN_W);
	blend = 0;
	flipSoon(); // also for the new colours
	waitForFlip();
	if (kind == WIPE_IRIS) iris(screen); else dissolve(screen);
}

static void restart() {
	REG_IME = 0;
	REG_DMA1CNT = 0;
	REG_TM0CNT = 0;
	REG_SNDSTAT = 0;
	REG_BLDY = 16; // black
	// Until the buttons have been released for a moment, or main() would see B and skip the title.
	for (int lines = 0; lines < 5 * SCREEN_LINES; lines++) {
		if (~REG_KEYINPUT & KEY_MASK) lines = 0;
		for (u32 line = REG_VCOUNT; REG_VCOUNT == line;) {}
	}
	SoftReset();
}

// Slides a window in over the picture: the inventory from the bottom, and lists of verbs from the sides. It goes a bit too
// far and then comes back. All of it is in screen[] already, because drawing it takes too long to do it again for each step.
static constexpr int BAG_STEPS = 18, LIST_STEPS = 11; // one for each picture, 60 a second
// How much is left to go after each step, in 1024ths of the window's size. Negative ones are past the end.
template <int STEPS> struct Slide { s16 left[STEPS]; };
template <int STEPS> static constexpr Slide<STEPS> ease(double back) { // how far it goes past the end
	Slide<STEPS> s = {};
	for (int i = 0; i < STEPS; i++) {
		double t = (i + 1.0) / STEPS - 1, left = -((back + 1) * t * t * t + back * t * t) * 1024;
		s.left[i] = (int)(left < 0 ? left - 0.5 : left + 0.5);
	}
	return s;
}
static constexpr Slide<BAG_STEPS> bagSlide = ease<BAG_STEPS>(1.1); // about 6 pixels
static constexpr Slide<LIST_STEPS> listSlide = ease<LIST_STEPS>(1.8); // also about 6, because it's smaller
static int offset(int left, int size) { return (left * size + 512) >> 10; }
static void slideBag(int step, const Window &w) {
	static int tops[2]; // where the window starts on each page
	int page = REG_DISPCNT & DCNT_PAGE ? 0 : 1, down = offset(bagSlide.left[step], w.h), top = w.y + down;
	if (step < 2) tops[page] = SCREEN_H;
	u8 *out = (u8 *)MEM_VRAM + page * 0xA000 + w.x;
	// On the way back down, what was there shows again. The window has never been drawn over that part of screen[].
	for (int y = tops[page]; y < top; y++) plat_copy(out + y * SCREEN_W, screen + y * SCREEN_W + w.x, w.w);
	for (int y = top; y < SCREEN_H; y++) {
		if (y - down < SCREEN_H) plat_copy(out + y * SCREEN_W, screen + (y - down) * SCREEN_W + w.x, w.w);
		else dma3_fill(out + y * SCREEN_W, 0, w.w);
	}
	tops[page] = top;
}
static void slideFromLeft(int step, const Window &w) {
	static int rights[2]; // where it ends on each page
	int page = REG_DISPCNT & DCNT_PAGE ? 0 : 1, hidden = offset(listSlide.left[step], w.w) & ~1, right = w.w - hidden;
	if (step < 2) rights[page] = 0;
	for (int y = w.y; y < w.y + w.h; y++) {
		u8 *out = (u8 *)MEM_VRAM + page * 0xA000 + y * SCREEN_W;
		const u8 *in = screen + y * SCREEN_W;
		if (rights[page] > right) plat_copy(out + right, in + right, rights[page] - right);
		int gap = hidden < 0 ? -hidden : 0;
		plat_copy(out + gap, in + hidden + gap, right - gap);
		for (int i = 0; i < gap; i += 2) *(vu16 *)(out + i) = in[0] * 0x101;
	}
	rights[page] = right;
}
// Returns false after the last step.
static bool slideStep(int step) {
	Window w;
	if (!uiWindow(w)) return false;
	waitForFlip();
	if (w.side == Window::BOTTOM) slideBag(step, w);
	else slideFromLeft(step, w);
	flipSoon();
	waitForFlip();
	return step + 1 < (w.side == Window::BOTTOM ? BAG_STEPS : LIST_STEPS);
}

int main() {
	REG_WAITCNT = WS_STANDARD;
	irq_init(0);
	REG_DISPCNT = DCNT_MODE4 | DCNT_BG2;
	REG_BLDCNT = BLD_BUILD(BLD_BG2 | BLD_BACKDROP, 0, 3);
	REG_BLDY = 16;

	engineInit(game_data);
	playerInit();
	// Not any earlier: swapSound restarts the sound DMA, which only works after playerInit
	// has set where it writes to. The DMA would also ignore playerInit if it was already on.
	irq_add(II_VBLANK, onVBlank);
	key_poll();
#ifdef ITEMS
	enum { DOCK = 33, START_X = 215, START_Y = 132 }; // next to the poster. The room puts him behind a building
	engineStart(false, DOCK);
	actorPut(actors[vars[V_EGO]], START_X, START_Y, DOCK);
	actorSetDirection(actors[vars[V_EGO]], 90);
	uiAimView(true);
	for (int item : { ITEMS }) giveItem(item);
#elif defined START
	engineStart(false, START);
	uiAimView(true);
#else
	engineStart(!key_is_down(KEY_B)); // B goes straight to the lookout with control
#endif

	loadSettings();

	int pressed = 0, shownX = -1, shownY = -1, wipe = WIPE_CUT;
	roomChange.pending = false;
	u32 due = frames;
	int step = 0;
	bool sliding = false;
	// How much of the time until the next tick has passed.
	auto part = [&] {
		int time = engineFrameDelay(), left = due - frames;
		return left <= 0 ? (int)WHOLE_TICK : left >= time ? 0 : (time - left) * WHOLE_TICK / time;
	};
	while (1) {
		u32 began = frames;
		key_poll();
		pressed |= key_hit(KEY_FULL);
		bool changed = uiFrame(key_curr_state(), frames);
		if (uiOpening()) {
			uiMoveView(WHOLE_TICK, frames); // the game stops while it slides in
			drawScene();
			present();
			present(); // on both pages
			drawScene();
			step = 0;
			sliding = true;
			continue;
		}
		if (sliding) {
			if (!changed) { // or a button was pressed, so skip the rest
				sliding = slideStep(step++);
				if (!sliding) present(); // the bar at the bottom is wider than the inventory
				due = frames;
				pressed = 0;
				continue;
			}
			sliding = false;
		}
		if (uiPaused()) {
			due = frames;
			pressed = 0;
			if (uiMoveView(WHOLE_TICK, frames)) changed = true;
			if (viewCut) { viewCut = false; bright = 0; }
		}
		else if ((s32)(frames - due) >= 0) {
			// When the Fettucini Brothers run, the game wants a picture every frame, which is about three times faster than
			// they can be drawn. This leaves some out, so that they get there on time.
			enum { SHORT = 3, AT_ONCE = 4 };
			for (int i = 0; i < AT_ONCE; i++) {
				due += engineFrameDelay();
				if ((s32)(frames - due) > 30) due = frames; // fell behind while loading a room
				uiTick(key_curr_state(), pressed);
				pressed = 0;
				engineTick();
				if (engineFrameDelay() >= SHORT || (s32)(frames - due) < 0 || roomChange.pending || viewCut) break;
			}
			changed = true;
			if (viewCut) { viewCut = false; bright = 0; }
			if (roomChange.pending) {
				roomChange.pending = false;
				waitForFlip();
				if (roomChange.out == WIPE_IRIS) iris(0);
				wipe = room.num ? roomChange.in : (int)WIPE_NONE;
				bright = wipe == WIPE_NONE ? 0 : 16;
				uiAimView(true);
			}
			uiMoveView(part(), frames);
		} else if (uiMoveView(part(), frames)) changed = true;
		if (restartWanted) restart();
		if (bright < 16 && (room.num || speech.shown || numSigns)) bright += 2; // some messages are shown between rooms
		if (changed || viewX != shownX || viewY != shownY) {
			shownX = viewX;
			shownY = viewY;
			// Windows are drawn on top of the last picture, and wipes show this one little by little, so those need all of it in screen[].
			// So does a picture that's started before the last one is on the screen, because there isn't a free page yet.
			if (!flip && !uiPaused() && !uiOpening() && wipe != WIPE_IRIS && wipe != WIPE_DISSOLVE) canvas = hiddenPage();
			drawScene();
			if (wipe == WIPE_IRIS || wipe == WIPE_DISSOLVE) { wipeIn(wipe); due = frames; }
			present();
			canvas = screen;
			wipe = WIPE_CUT;
		} else {
			waitForFlip();
			blend = 16 - bright;
			if (frames == began) unpackAhead();
			// Only until the time changes. Another whole frame would leave a gap between two pictures.
			while (frames == began) IntrWait(0, IRQ_VBLANK);
		}
	}
}
