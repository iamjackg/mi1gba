// The save memory in the cartridge: 128 or 64 KB of flash, or 32 or 64 KB of SRAM or FRAM, which work the same way.
//
// It's only 8 bits wide, so everything goes a byte at a time. The functions that touch it are in the GBA's own memory, because it can't be
// read reliably by code that runs from the cartridge.
//
// SPDX-License-Identifier: GPL-3.0-or-later
#include <tonc.h>
#include "save.h"

// Emulators, flashing programs and some flash carts look for this text to find out which kind of memory a game wants.
alignas(4) static const char saveKind[] = "FLASH1M_V103";

static vu8 *const MEM = (vu8 *)MEM_SRAM;
enum { UNLOCK = 0x5555, UNLOCK2 = 0x2AAA, BANK_SIZE = 0x10000 };
enum { READ_ID = 0x90, READ_DATA = 0xF0, ERASE = 0x80, ERASE_SECTOR = 0x30, WRITE = 0xA0, SET_BANK = 0xB0 };
static int size; // 0 = none
static bool isFlash;
static int bank;

// Timer 3 counts 16384 times a second.
enum { MS = 17, WRITE_TIME = 20 * MS, ERASE_TIME = 3000 * MS };
static void startTimer() { REG_TM3CNT = 0; REG_TM3D = 0; REG_TM3CNT = TM_FREQ_1024 | TM_ENABLE; }
static void pause(int time) { startTimer(); while (REG_TM3D < time) {} }

IWRAM_CODE static __attribute__((noinline)) u8 read(u32 at) { return MEM[at]; }
IWRAM_CODE static __attribute__((noinline)) void store(u32 at, u8 v) { MEM[at] = v; }
IWRAM_CODE static __attribute__((noinline)) void command(u8 c) {
	MEM[UNLOCK] = 0xAA;
	MEM[UNLOCK2] = 0x55;
	MEM[UNLOCK] = c;
}
// While the chip is busy, it answers with something else.
IWRAM_CODE static __attribute__((noinline)) bool waitFor(u32 at, u8 v, u16 time) {
	while (REG_TM3D < time) if (MEM[at] == v && MEM[at] == v) return true;
	return MEM[at] == v;
}
IWRAM_CODE static __attribute__((noinline)) void readMany(u32 at, u8 *out, int n) { while (n--) *out++ = MEM[at++]; }

static void useBank(int b) {
	if (b == bank) return;
	command(SET_BANK);
	store(0, b);
	bank = b;
}
static bool stopCommand() { // after something went wrong
	command(READ_DATA);
	store(UNLOCK, READ_DATA);
	return false;
}
static int findFlash() {
	// 64 KB chips ignore this, and it makes emulators that aren't sure choose the large one.
	bank = -1;
	useBank(1);
	u8 before[2] = { read(0), read(1) };
	command(READ_ID);
	pause(20 * MS);
	int id = read(0) | read(1) << 8, data = before[0] | before[1] << 8;
	stopCommand();
	pause(20 * MS);
	if (id == data || (read(0) | read(1) << 8) != data) return 0;
	enum { MACRONIX_1M = 0x09C2, SANYO_1M = 0x1362, ATMEL = 0x3D1F };
	if (id == ATMEL) return 0; // it's written in a different way
	useBank(0);
	// Chips that we don't know can be larger, but it's safe to only use the first bank.
	return id == MACRONIX_1M || id == SANYO_1M ? 2 * BANK_SIZE : (int)BANK_SIZE;
}
static int findRam() {
	enum { HALF = 0x8000 };
	u8 was = read(0);
	bool works = true, repeats = true; // 32 KB show up twice
	for (int v = 0x55; v <= 0xAA; v += 0x55) {
		store(0, v);
		if (read(0) != v) works = false;
		if (read(HALF) != v) repeats = false;
	}
	store(0, was);
	return !works ? 0 : repeats ? (int)HALF : (int)BANK_SIZE;
}
static void find() {
	static bool done;
	if (done) return;
	done = true;
	__asm__ volatile("" :: "r"(saveKind)); // or the linker would leave it out
	// Emulators decide which kind of memory there is when it's first used, and this is how games with flash start.
	store(UNLOCK, 0xAA);
	// The commands for flash are normal writes to the other kinds, so what was there has to be put back.
	u8 first = read(0), second = read(UNLOCK2);
	store(0, READ_DATA); // or flash would take the next command for the rest of that one
	size = findFlash();
	isFlash = size;
	if (isFlash) return;
	store(0, first);
	store(UNLOCK2, second);
	size = findRam();
}

// Looking for flash overwrites the byte at UNLOCK, so in other kinds of memory, that one is stored at SAVE_FREE.
static u32 inRam(u32 at) { return at == UNLOCK ? (u32)SAVE_FREE : at; }

extern "C" {
int plat_saveSize() { find(); return size; }
void plat_saveRead(u32 at, void *out, int n) {
	u8 *to = (u8 *)out;
	if (!isFlash) { while (n--) *to++ = read(inRam(at++)); return; }
	while (n) {
		int part = BANK_SIZE - at % BANK_SIZE;
		if (part > n) part = n;
		if (size > BANK_SIZE) useBank(at / BANK_SIZE);
		readMany(at % BANK_SIZE, to, part);
		at += part; to += part; n -= part;
	}
}
bool plat_saveErase(u32 at) {
	if (isFlash) {
		if (size > BANK_SIZE) useBank(at / BANK_SIZE);
		command(ERASE);
		MEM[UNLOCK] = 0xAA;
		MEM[UNLOCK2] = 0x55;
		MEM[at % BANK_SIZE] = ERASE_SECTOR;
		startTimer();
		if (!waitFor(at % BANK_SIZE, 0xFF, ERASE_TIME)) return stopCommand();
	} else for (int i = 0; i < SAVE_SECTOR; i++) if (at + i != SAVE_FREE) store(inRam(at + i), 0xFF);
	u8 part[64];
	for (int i = 0; i < SAVE_SECTOR; i += sizeof part) {
		plat_saveRead(at + i, part, sizeof part);
		for (u32 j = 0; j < sizeof part; j++) if (part[j] != 0xFF && at + i + j != SAVE_FREE) return false;
	}
	return true;
}
bool plat_saveWrite(u32 at, const void *in, int n) {
	for (const u8 *p = (const u8 *)in; n--; p++, at++) {
		if (!isFlash) { store(inRam(at), *p); if (read(inRam(at)) != *p) return false; continue; }
		if (size > BANK_SIZE) useBank(at / BANK_SIZE);
		command(WRITE);
		store(at % BANK_SIZE, *p);
		startTimer();
		if (!waitFor(at % BANK_SIZE, *p, WRITE_TIME)) return stopCommand();
	}
	return true;
}
}
