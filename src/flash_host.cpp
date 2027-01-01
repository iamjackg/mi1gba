// The PC's stand-in for the cartridge's save memory. It's as strict as real flash memory: writing can only turn bits off.
//
// SPDX-License-Identifier: GPL-3.0-or-later
#include "flash_host.h"
#include <stdio.h>

static u8 memory[128 * 1024];
static bool ready;
int flashSize = sizeof memory, flashPower = -1;
long flashWrites;
static void start() { if (!ready) memset(memory, 0xFF, sizeof memory); ready = true; }

void flashLoad(const char *file) {
	start();
	FILE *f = fopen(file, "rb");
	if (!f) return;
	if (fread(memory, 1, sizeof memory, f) != sizeof memory) fprintf(stderr, "%s isn't 128 KB\n", file);
	fclose(f);
}
bool flashStore(const char *file) {
	start();
	FILE *f = fopen(file, "wb");
	if (!f) return false;
	bool ok = fwrite(memory, 1, sizeof memory, f) == sizeof memory;
	return !fclose(f) && ok;
}
static bool powered() {
	if (!flashPower) return false;
	if (flashPower > 0) flashPower--;
	return true;
}
extern "C" {
int plat_saveSize() { return flashSize; }
void plat_saveRead(u32 at, void *out, int n) {
	start();
	if (at + n > (u32)flashSize) plat_fatal("reading past the end of the save memory", at, n);
	memcpy(out, memory + at, n);
}
bool plat_saveErase(u32 at) {
	start();
	if (at % SAVE_SECTOR || at + SAVE_SECTOR > (u32)flashSize) plat_fatal("erasing something that isn't a sector", at, 0);
	if (!powered()) return false;
	memset(memory + at, 0xFF, SAVE_SECTOR);
	return true;
}
bool plat_saveWrite(u32 at, const void *in, int n) {
	start();
	if (at + n > (u32)flashSize) plat_fatal("writing past the end of the save memory", at, n);
	for (int i = 0; i < n; i++) {
		if (!powered()) return false;
		if (at + i == SAVE_FREE) plat_fatal("writing to the byte that has to be free", at, n);
		flashWrites++;
		memory[at + i] &= ((const u8 *)in)[i];
		if (memory[at + i] != ((const u8 *)in)[i]) return false;
	}
	return true;
}
}
