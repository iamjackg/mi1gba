// Room pictures, costumes, text and the palette.
//
// SPDX-License-Identifier: GPL-3.0-or-later
#include "save.h"

BIG alignas(4) u8 screen[SCREEN_W * SCREEN_H];
u8 *canvas = screen;
BIG static u8 rgb[256][3];
u16 palette[256];
bool paletteDirty;
int viewX, viewY;
bool viewCut;

enum { BG_SIZE = 150 * 1024, MASK_SIZE = 28 * 1024 };
BIG alignas(4) static u8 bgBuf[BG_SIZE];
BIG static u8 maskBuf[MASK_SIZE];

// Defined next to the state they use.
bool roomObjDrawn(int i);
int roomObjState(int i);
const u8 *costumeData(int n);
int actorPlane(const Actor &a);

// ---- Palette ----------------------------------------------------------------
static void apply(int i, int r, int g, int b) {
	palette[i] = (r >> 3) | (g >> 3) << 5 | (b >> 3) << 10;
	paletteDirty = true;
}
void setColor(int i, int r, int g, int b) {
	rgb[i][0] = r; rgb[i][1] = g; rgb[i][2] = b;
	apply(i, r & 255, g & 255, b & 255);
}
void setColorNow(int i, int r, int g, int b) { apply(i, r & 255, g & 255, b & 255); }
void darken(int r, int g, int b, int first, int last) {
	auto scale = [](int v, int s) { v = v * s / 255; return v > 255 ? 255 : v; };
	for (int i = first; i <= last && i < 256; i++) apply(i, scale(rgb[i][0], r), scale(rgb[i][1], g), scale(rgb[i][2], b));
}
void menuColors(bool on) {
	enum { TEXT_COLORS = 16 };
	static u16 before[TEXT_COLORS];
	if (on) {
		memcpy(before, palette, sizeof before);
		darken(255, 255, 255, 0, TEXT_COLORS - 1);
	} else memcpy(palette, before, sizeof before);
	paletteDirty = true;
}

struct Cycle { u16 step, count; u8 first, last; bool back; };
static Cycle cycles[16];
static int numCycles;
static void loadCycles() {
	numCycles = 0;
	const u8 *b = findBlock(room.base, TAG('C', 'Y', 'C', 'L'));
	if (!b) return;
	for (const u8 *p = b + 8; *p && numCycles < 16; p += 9) {
		int freq = p[3] << 8 | p[4];
		if (freq && p[7] < p[8]) cycles[numCycles++] = { (u16)(0x4000 / freq), 0, p[7], p[8], (p[6] & 2) != 0 };
	}
}
void cycleTick(int jiffies) {
	for (int n = 0; n < numCycles; n++) {
		Cycle &c = cycles[n];
		c.count += jiffies;
		if (c.count < c.step) continue;
		c.count = c.step ? c.count % c.step : 0;
		if (c.back) {
			u16 t = palette[c.first];
			for (int i = c.first; i < c.last; i++) palette[i] = palette[i + 1];
			palette[c.last] = t;
		} else {
			u16 t = palette[c.last];
			for (int i = c.last; i > c.first; i--) palette[i] = palette[i - 1];
			palette[c.first] = t;
		}
		paletteDirty = true;
	}
}

// ---- Pictures ---------------------------------------------------------------
// Pictures are cut into strips 8 pixels wide, each compressed on its own.
static bool seeThrough(int code) { // whether the strip leaves out pixels of the transparent colour
	int kind = code / 10;
	return kind == 3 || kind == 4 || kind == 8 || kind == 12;
}
HOT static void decodeStrip(const u8 *src, u8 *dst, int pitch, int height, int trns) {
	int code = *src++;
	if (code == 1) {
		for (int y = 0; y < height; y++, dst += pitch) for (int x = 0; x < 8; x++) dst[x] = *src++;
		return;
	}
	int width = code % 10, kind = code / 10; // bits per colour, codec
	int skip = seeThrough(code) ? trns : -1;
	u32 bits = 0, colors = (1u << width) - 1;
	int have = 0, color = *src++;
	// A pixel takes 13 bits at most, so this is enough for one. It can read up to two bytes past the end.
	auto fill = [&] { if (have < 16) { bits |= (src[0] | src[1] << 8) << have; src += 2; have += 16; } };
	auto drop = [&](int n) { bits >>= n; have -= n; };
	bool down = kind == 1 || kind == 3;
	// Those go down each column in turn, and the others go along each row.
	int next = down ? pitch : 1, line = down ? height : 8, back = down ? 1 - pitch * height : pitch - 8;
	if (kind >= 1 && kind <= 4) {
		int inc = -1;
		for (int lines = down ? 8 : height; lines; lines--, dst += back)
			for (int n = line; n; n--, dst += next) {
				if (color != skip) *dst = color;
				fill();
				if (!(bits & 1)) { drop(1); continue; }
				if (!(bits & 2)) { color = bits >> 2 & colors; drop(2 + width); inc = -1; continue; }
				if (bits & 4) inc = -inc;
				drop(3);
				color = (color + inc) & 255;
			}
		return;
	}
	int repeat = 0;
	for (; height; height--, dst += back)
		for (int n = line; n; n--, dst++) {
			if (color != skip) *dst = color;
			if (repeat) { repeat--; continue; }
			fill();
			if (!(bits & 1)) { drop(1); continue; }
			if (!(bits & 2)) { color = bits >> 2 & colors; drop(2 + width); continue; }
			int d = (int)(bits >> 2 & 7) - 4;
			if (d) { color = (color + d) & 255; drop(5); }
			else { repeat = (int)(bits >> 5 & 255) - 1; drop(13); }
		}
}
// Run-length coded, 1 bit per pixel.
static void decodeMaskStrip(const u8 *src, u8 *dst, int pitch, int height, bool merge) {
	while (height > 0) {
		int n = *src++;
		bool run = n & 0x80;
		n &= 0x7F;
		if (!n) return;
		u8 v = run ? *src++ : 0;
		for (; n && height > 0; n--, height--, dst += pitch) {
			if (!run) v = *src++;
			*dst = merge ? *dst | v : v;
		}
	}
}
// The room is unpacked a strip at a time, when it's about to be shown, because a whole one
// takes the GBA half a second. These are the strips that still have to be.
enum { MAX_STRIPS = 256 };
BIG static bool stale[MAX_STRIPS];
static const u8 *background; // the room's own picture

// Draws the strips of a picture that are inside one strip of the room, or if strip is -1,
// in all of those that aren't stale.
static void drawPicture(const u8 *image, int x, int y, int w, int h, bool isObject, int strip) {
	const u8 *smap = findBlock(image, TAG('S', 'M', 'A', 'P')), *zp[4];
	if (!smap) return;
	for (int z = 1; z <= room.numMasks; z++) zp[z] = findBlock(image, TAG('Z', 'P', '0', '0' + z));
	int pitch = room.width >> 3, sx = x >> 3, first = sx < 0 ? 0 : sx, last = sx + (w >> 3);
	if (last > pitch) last = pitch;
	if (strip >= 0) {
		if (strip < first || strip >= last) return;
		first = strip;
		last = strip + 1;
	}
	if (y + h > room.height) h = room.height - y;
	for (int s = first; s < last; s++) {
		if (strip < 0 && stale[s]) continue;
		const u8 *src = smap + rd32(smap + 8 + (s - sx) * 4);
		decodeStrip(src, room.bg + y * room.width + s * 8, room.width, h, isObject ? room.trns : -1);
		bool merge = isObject && seeThrough(*src);
		for (int z = 1; z <= room.numMasks; z++) {
			if (!zp[z]) continue;
			int off = rd16(zp[z] + 8 + (s - sx) * 2);
			u8 *dst = room.mask[z] + y * pitch + s;
			if (off) decodeMaskStrip(zp[z] + off, dst, pitch, h, merge);
			else if (!merge) for (int i = 0; i < h; i++) dst[i * pitch] = 0;
		}
	}
}
static void drawObjectImage(int i, int strip) {
	const RoomObj &o = room.objs[i];
	const char *hex = "0123456789ABCDEF";
	int s = roomObjState(i);
	drawPicture(findBlock(o.image, TAG('I', 'M', hex[s >> 4], hex[s & 15])), o.x, o.y, o.w, o.h, true, strip);
}
static void unpackStrip(int s) {
	stale[s] = false;
	drawPicture(background, 0, 0, room.width, room.height, false, s);
	for (int i = room.numObjs; i >= 1; i--) {
		const RoomObj &o = room.objs[i];
		if (o.image && s >= o.x >> 3 && s < (o.x + o.w) >> 3 && roomObjDrawn(i)) drawObjectImage(i, s);
	}
}
bool unpackAhead() {
	if (!room.num) return false;
	int left = viewX >> 3, right = (viewX + SCREEN_W - 1) >> 3, strips = room.width >> 3;
	for (int d = 1; left - d >= 0 || right + d < strips; d++) {
		if (right + d < strips && stale[right + d]) { unpackStrip(right + d); return true; }
		if (left - d >= 0 && stale[left - d]) { unpackStrip(left - d); return true; }
	}
	return false;
}
void redrawArea(int x, int w) {
	for (int s = x < 0 ? 0 : x >> 3; s < (x + w + 7) >> 3 && s < room.width >> 3; s++) stale[s] = true;
}
void drawItem(int icon, int x, int y) {
	enum { ITEM_ROOM = 99 };
	const u8 *base = pack.base + pack.rooms[ITEM_ROOM];
	for (const u8 *p = base + 8, *end = base + be32(base + 4); p < end; p += be32(p + 4)) {
		if (be32(p) != TAG('O', 'B', 'I', 'M')) continue;
		const u8 *h = findBlock(p, TAG('I', 'M', 'H', 'D')) + 8;
		if (rd16(h) != icon) continue;
		const u8 *smap = findBlock(findBlock(p, TAG('I', 'M', '0', '1')), TAG('S', 'M', 'A', 'P'));
		if (!smap || rd16(h + 12) != ITEM_W || rd16(h + 14) != ITEM_H) return;
		for (int s = 0; s < ITEM_W / 8; s++)
			decodeStrip(smap + rd32(smap + 8 + s * 4), screen + y * SCREEN_W + x + s * 8, SCREEN_W, ITEM_H, -1);
		if (canvas == screen) return;
		// It can't be unpacked straight to video memory, but screen isn't being used for anything else.
		for (int j = y; j < y + ITEM_H; j++) for (int i = x; i < x + ITEM_W; i++) putPixel(canvas + j * SCREEN_W + i, screen[j * SCREEN_W + i]);
		return;
	}
}
void redrawObject(int i) {
	if (room.objs[i].image && roomObjDrawn(i)) drawObjectImage(i, -1);
	else redrawArea(room.objs[i].x, room.objs[i].w);
}
// ---- The names of the parts of the game -------------------------------------
// They're pictures of dark blue text, and two of them are wider than the GBA's screen. Here they get lighter colours, and they're moved to the
// middle of the room and made narrower if they don't fit. The colours go from the lightest one to black, so they can be blended by their numbers.
// The Italian ones go from light to dark from left to right, and use lighter colours for it than the English ones have.
enum { BLACK = 47, LIGHTEST = 23, LIGHTEST_ITALIAN = 16 };
bool partName() { return room.num >= FIRST_PART && room.num <= LAST_PART; }
static void fitPartName() {
	enum { WIDEST = 232, ONE = 256 };
	static const struct Shade { u8 shade, r, g, b; } ramp[] = { { 0, 0, 0, 0 }, { 6, 8, 20, 72 }, { 15, 60, 118, 236 }, { 17, 68, 128, 242 }, { BLACK - LIGHTEST, 216, 240, 255 } },
		italian[] = { { 0, 0, 0, 0 }, { 8, 52, 100, 214 }, { 20, 96, 156, 246 }, { BLACK - LIGHTEST_ITALIAN, 216, 240, 255 } };
	int left = room.width, right = 0, top = room.height, bottom = 0, lightest = LIGHTEST;
	for (int s = 0; s < room.width >> 3; s++) unpackStrip(s);
	for (int y = 0; y < room.height; y++)
		for (int x = 0; x < room.width; x++) {
			int color = room.bg[y * room.width + x];
			if (!color) continue;
			if (color < LIGHTEST) lightest = LIGHTEST_ITALIAN;
			if (x < left) left = x;
			if (x >= right) right = x + 1;
			if (y < top) top = y;
			bottom = y + 1;
		}
	if (right <= left) return;
	const Shade *a = lightest == LIGHTEST ? ramp : italian;
	for (int shade = 0; shade <= BLACK - lightest; shade++) {
		if (shade > a[1].shade) a++;
		auto mix = [&](int from, int to) { return from + (to - from) * (shade - a->shade) / (a[1].shade - a->shade); };
		setColor(BLACK - shade, mix(a->r, a[1].r), mix(a->g, a[1].g), mix(a->b, a[1].b));
	}
	int w = right - left, to = w < WIDEST ? w : (int)WIDEST, step = w * ONE / to, down = (room.height - top - bottom) / 2;
	auto shadeOf = [](int color) { return color ? BLACK + 1 - color : 0; };
	BIG static u8 name[MAX_STRIPS * 8]; // one row of it
	auto move = [&](int y) {
		u8 *row = room.bg + y * room.width;
		for (int i = 0; i < to; i++) { // the average of what's under each pixel
			int at = i * step, end = at + step, sum = 0;
			while (at < end) {
				int next = (at | (ONE - 1)) + 1;
				if (next > end) next = end;
				if (left + (at >> 8) < right) sum += shadeOf(row[left + (at >> 8)]) * (next - at);
				at = next;
			}
			int shade = (sum + step / 2) / step;
			name[i] = shade ? BLACK + 1 - shade : 0;
		}
		memset(row, 0, room.width);
		plat_clear(room.bg + (y + down) * room.width, room.width);
		memcpy(room.bg + (y + down) * room.width + (room.width - to) / 2, name, to);
	};
	if (down > 0) for (int y = bottom - 1; y >= top; y--) move(y); // so that it isn't written over what's still to be moved
	else for (int y = top; y < bottom; y++) move(y);
}
void loadRoomGfx() {
	const u8 *b = findBlock(room.base, TAG('C', 'L', 'U', 'T'));
	for (int i = 0; b && i < 256; i++) setColor(i, b[8 + i * 3], b[9 + i * 3], b[10 + i * 3]);
	loadCycles();
	b = findBlock(room.base, TAG('T', 'R', 'N', 'S'));
	room.trns = b ? b[8] : 255;
	background = findBlock(findBlock(room.base, TAG('R', 'M', 'I', 'M')), TAG('I', 'M', '0', '0'));
	if (const Translation *t = pack.translations[language]; t && partName() && t->parts[room.num - FIRST_PART]) background = pack.base + t->parts[room.num - FIRST_PART];
	room.numMasks = 0;
	while (room.numMasks < 3 && findBlock(background, TAG('Z', 'P', '0', '1' + room.numMasks))) room.numMasks++;
	int plane = (room.width >> 3) * room.height;
	if (room.width * room.height > BG_SIZE || room.width >> 3 > MAX_STRIPS) plat_fatal("room too big", room.num, room.width);
	if (plane * room.numMasks > MASK_SIZE) room.numMasks = MASK_SIZE / plane;
	room.bg = bgBuf;
	for (int z = 1; z <= room.numMasks; z++) room.mask[z] = maskBuf + (z - 1) * plane;
	memset(maskBuf, 0, plane * room.numMasks);
	redrawArea(0, room.width);
	if (partName()) fitPartName();
}

// ---- Costumes ---------------------------------------------------------------
struct Cel {
	const u8 *src;
	int w, h, shift;
	const u8 *colors;
	const s16 *cols, *rows; // screen position of each source column and row, -1 to skip it
	int top, first, last;   // without vertical scaling: row i is at top + i, and first <= i < last can be seen
	const u8 *mask;
	int maskPitch;
};
// Pictures are run-length coded down each column in turn. A run can go on into
// the next column.
HOT static void drawScaledCel(const Cel &c) {
	const u8 *src = c.src;
	int x = 0, y = 0, low = (1 << c.shift) - 1, vx = viewX, vy = viewY;
	while (x < c.w) {
		int b = *src++, n = b & low, color = b >> c.shift;
		if (!n) n = *src++;
		while (n) {
			int run = c.h - y;
			if (run > n) run = n;
			int sx = c.cols[x];
			if (color && sx >= 0) {
				u8 pixel = c.colors[color];
				int rx = sx + vx, bit = 0x80 >> (rx & 7);
				const u8 *m = c.mask ? c.mask + (rx >> 3) : 0;
				for (int i = y; i < y + run; i++) {
					int sy = c.rows[i];
					if (sy >= 0 && !(m && m[(sy + vy) * c.maskPitch] & bit)) putPixel(canvas + sy * SCREEN_W + sx, pixel);
				}
			}
			n -= run;
			y += run;
			if (y == c.h) { y = 0; if (++x == c.w) return; }
		}
	}
}
HOT static void drawCel(const Cel &c) {
	static const u8 open = 0; // a mask that lets everything through
	const u8 *src = c.src, *colors = c.colors;
	int n = 0, pixel = 0, h = c.h, shift = c.shift, low = (1 << shift) - 1, pitch = c.mask ? c.maskPitch : 0;
	for (int x = 0; x < c.w; x++) {
		int sx = c.cols[x], first = sx < 0 ? h : c.first, last = c.last, rx = sx + viewX, bit = 0x80 >> (rx & 7);
		// Two pixels at a time, for video memory. Only one of them changes.
		u16 *d = (u16 *)(canvas + (c.top + first) * SCREEN_W + (sx & ~1));
		int keep = sx & 1 ? 0xFF : 0xFF00, side = sx & 1 ? 8 : 0;
		const u8 *m = c.mask ? c.mask + (rx >> 3) + (c.top + first + viewY) * pitch : &open;
		for (int y = 0; y < h;) {
			if (!n) {
				int b = *src++;
				n = b & low;
				b >>= shift;
				pixel = b ? colors[b] : -1;
				if (!n) n = *src++;
			}
			int end = y + n;
			if (end > h) end = h;
			n -= end - y;
			int i = y > first ? y : first, to = end < last ? end : last;
			y = end;
			// d and m are for row i, because everything before it has been passed.
			int run = to - i;
			if (run <= 0) continue;
			if (pixel < 0) { d += run * (SCREEN_W / 2); m += run * pitch; continue; }
			int set = pixel << side;
			if (!pitch) do { *d = (*d & keep) | set; d += SCREEN_W / 2; } while (--run);
			else do {
				if (!(*m & bit)) *d = (*d & keep) | set;
				d += SCREEN_W / 2;
				m += pitch;
			} while (--run);
		}
	}
}
// Whether nothing in this part of the mask is set, in bytes and rows.
HOT static bool maskEmpty(const u8 *m, int pitch, int w, int h) {
	for (; h > 0; h--, m += pitch) for (int i = 0; i < w; i++) if (m[i]) return false;
	return true;
}
static void drawActor(Actor &a) {
	const u8 *c = costumeData(a.costume);
	a.left = a.top = 0x7FFF;
	a.right = a.bottom = -1;
	if (!c) return;
	int n = (c[7] & 0x7F) == 0x59 ? 32 : 16;
	u8 colors[32];
	for (int i = 0; i < n; i++) colors[i] = a.pal[i] == 0xFF ? c[8 + i] : a.pal[i];
	const u8 *t = c + 8 + n, *cmds = c + rd16(t);
	bool flip = dirToOld(a.facing) == 0 && !(c[7] & 0x80);
	Point at = actorShown(a);
	int plane = actorPlane(a), moveX = 0, moveY = 0, baseY = at.y - a.elevation;
	static s16 cols[320], rows[200];
	auto scale = [](int v, int s) { return s == 255 ? v : (v * (s + 1)) >> 8; };
	for (int limb = 0; limb < 16; limb++) {
		if (a.limbPos[limb] == 0xFFFF || a.limbStopped >> limb & 1) continue;
		int code = cmds[a.limbPos[limb] & 0x7FFF] & 0x7F;
		if (code >= 0x78) continue;
		const u8 *pics = c + rd16(t + 2 + limb * 2), *p = c + rd16(pics + code * 2);
		Cel cel;
		cel.w = rd16(p); cel.h = rd16(p + 2);
		int rx = moveX + rds16(p + 4), ry = moveY + rds16(p + 6);
		moveX += rds16(p + 8); moveY -= rds16(p + 10);
		if (cel.w < 1 || cel.w > 320 || cel.h < 1 || cel.h > 200) continue;
		int last = 0x7FFF, w = 0, left = SCREEN_W, right = -1, top = SCREEN_H, bottom = -1; // what's on the screen
		for (int i = 0; i < cel.w; i++) {
			int x = at.x + scale(flip ? -(rx + i) : rx + i, a.scalex);
			bool seen = x != last && x >= 0 && x < room.width;
			last = x;
			cols[i] = seen && x >= viewX && x < viewX + SCREEN_W ? x - viewX : -1;
			if (cols[i] >= 0) { w = i + 1; if (cols[i] < left) left = cols[i]; if (cols[i] > right) right = cols[i]; }
			if (seen) { if (x < a.left) a.left = x; if (x + 1 > a.right) a.right = x + 1; }
		}
		last = 0x7FFF;
		cel.top = baseY + ry - viewY;
		if (a.scaley == 255) { // the rows are all next to each other
			int from = baseY + ry, to = from + cel.h - 1;
			if (from < 0) from = 0;
			if (to >= room.height) to = room.height - 1;
			if (from <= to) {
				if (from < a.top) a.top = from;
				if (to > a.bottom) a.bottom = to;
				top = from < viewY ? 0 : from - viewY;
				bottom = to - viewY < SCREEN_H ? to - viewY : SCREEN_H - 1;
				if (top > bottom) bottom = -1;
			}
		} else for (int i = 0; i < cel.h; i++) {
			int y = baseY + scale(ry + i, a.scaley);
			bool seen = y != last && y >= 0 && y < room.height;
			last = y;
			rows[i] = seen && y >= viewY && y < viewY + SCREEN_H ? y - viewY : -1;
			if (rows[i] >= 0) { if (rows[i] < top) top = rows[i]; if (rows[i] > bottom) bottom = rows[i]; }
			if (seen) { if (y < a.top) a.top = y; if (y > a.bottom) a.bottom = y; }
		}
		if (!w || bottom < 0) continue;
		cel.w = w; // the columns after that can't be seen
		cel.first = cel.top < 0 ? -cel.top : 0;
		int end = room.height - viewY < SCREEN_H ? room.height - viewY : (int)SCREEN_H;
		cel.last = end - cel.top < cel.h ? end - cel.top : cel.h;
		if (baseY + ry + cel.first < 0) cel.first = -(baseY + ry);
		cel.src = p + 12;
		cel.shift = n == 32 ? 3 : 4;
		cel.colors = colors;
		cel.cols = cols; cel.rows = rows;
		cel.mask = plane ? room.mask[plane] : 0;
		cel.maskPitch = room.width >> 3;
		int from = (left + viewX) >> 3;
		if (cel.mask && maskEmpty(cel.mask + (top + viewY) * cel.maskPitch + from, cel.maskPitch, ((right + viewX) >> 3) - from + 1, bottom - top + 1)) cel.mask = 0;
		if (a.scaley != 255) drawScaledCel(cel); else drawCel(cel);
	}
}

static void drawSigns();
// The two pages with instructions are 200 pixels tall. These rows of them are left out, from what's black, the paper, and the empty
// lines in the text, so that the rest fits on the screen.
static constexpr struct Cut { u8 room, y, count; } cuts[] = {
	{ 63, 0, 9 }, { 63, 20, 8 }, { 63, 43, 2 }, { 63, 48, 2 }, { 63, 75, 2 }, { 63, 80, 2 }, { 63, 107, 2 }, { 63, 112, 2 }, { 63, 189, 11 },
	{ 84, 0, 9 }, { 84, 18, 5 }, { 84, 34, 5 }, { 84, 58, 5 }, { 84, 154, 6 }, { 84, 190, 10 },
};
bool squeezed() {
	for (const Cut &c : cuts) if (c.room == room.num) return true;
	return false;
}
static int rowsCut(int y) { // above this one
	int n = 0;
	for (const Cut &c : cuts) if (c.room == room.num && c.y < y) n += y - c.y < c.count ? y - c.y : (int)c.count;
	return n;
}
void drawRoom() {
	if (!room.num) clearRows(0, SCREEN_H);
	else {
		for (int s = viewX >> 3; s <= (viewX + SCREEN_W - 1) >> 3 && s < room.width >> 3; s++) if (stale[s]) unpackStrip(s);
		int h = room.height < SCREEN_H ? room.height : SCREEN_H, w = room.width < SCREEN_W ? room.width : SCREEN_W;
		if (squeezed()) {
			for (int y = 0; y < room.height; y++) {
				int to = y - rowsCut(y);
				if (to < h) plat_copy(canvas + to * SCREEN_W, room.bg + y * room.width + viewX, w);
			}
		} else for (int y = 0; y < h; y++) plat_copy(canvas + y * SCREEN_W, room.bg + (y + viewY) * room.width + viewX, w);
		clearRows(h, SCREEN_H);
		Actor *order[NUM_ACTORS];
		int n = 0;
		for (int i = 1; i < NUM_ACTORS; i++) {
			if (actors[i].room != room.num || !actors[i].visible) continue;
			int j = n++;
			for (; j && order[j - 1]->pos.y > actors[i].pos.y; j--) order[j] = order[j - 1];
			order[j] = &actors[i];
		}
		for (int i = 0; i < n; i++) drawActor(*order[i]);
	}
	drawSigns();
}
void drawScene() {
	if (uiRedraw()) return;
	drawRoom();
	uiDraw();
}
// Makes everything four times smaller, and then finds the colours that suit it best: all of the pixels start in one group, and the group
// with the most different ones is divided in two until there are enough.
void takePicture(Picture &p) {
	enum { SCALE = 4, TOP = 10, COUNT = PICTURE_W * PICTURE_H };
	struct Pixel { u16 color, at; };
	Pixel *pixels = (Pixel *)screen; // always behind the part of the screen that's still going to be read
	static_assert(sizeof(Pixel) * COUNT <= sizeof screen && PICTURE_H * SCALE + TOP <= (int)SCREEN_H);
	for (int y = 0, n = 0; y < PICTURE_H; y++)
		for (int x = 0; x < PICTURE_W; x++, n++) {
			int r = 0, g = 0, b = 0;
			for (int i = 0; i < SCALE; i++) {
				const u8 *from = screen + (TOP + y * SCALE + i) * SCREEN_W + x * SCALE;
				for (int j = 0; j < SCALE; j++) { int c = palette[from[j]]; r += c & 31; g += c >> 5 & 31; b += c >> 10 & 31; }
			}
			pixels[n] = { (u16)(r / 16 | g / 16 << 5 | b / 16 << 10), (u16)n };
		}
	struct Group { s16 from, to; u8 shift, middle; int spread; } groups[PICTURE_COLORS];
	auto measure = [&](Group &g) {
		g.spread = 0;
		for (int shift = 0; shift <= 10; shift += 5) {
			int low = 31, high = 0;
			for (int i = g.from; i < g.to; i++) { int v = pixels[i].color >> shift & 31; if (v < low) low = v; if (v > high) high = v; }
			int spread = (high - low) * (high - low) * (g.to - g.from);
			if (high > low && spread > g.spread) { g.spread = spread; g.shift = shift; g.middle = (low + high) / 2; }
		}
	};
	int n = 1;
	groups[0] = { 0, COUNT, 0, 0, 0 };
	measure(groups[0]);
	while (n < PICTURE_COLORS) {
		Group *widest = groups;
		for (int i = 1; i < n; i++) if (groups[i].spread > widest->spread) widest = &groups[i];
		if (!widest->spread) break; // each group only has one colour
		int i = widest->from, j = widest->to;
		while (i < j) {
			if ((pixels[i].color >> widest->shift & 31) <= widest->middle) { i++; continue; }
			Pixel t = pixels[--j]; pixels[j] = pixels[i]; pixels[i] = t;
		}
		groups[n] = { (s16)i, widest->to, 0, 0, 0 };
		widest->to = i;
		measure(*widest);
		measure(groups[n++]);
	}
	memset(p.colors, 0, sizeof p.colors);
	for (int k = 0; k < n; k++) {
		int r = 0, g = 0, b = 0, count = groups[k].to - groups[k].from;
		for (int i = groups[k].from; i < groups[k].to; i++) {
			int c = pixels[i].color;
			r += c & 31; g += c >> 5 & 31; b += c >> 10 & 31;
			p.pixels[pixels[i].at] = k;
		}
		p.colors[k] = r / count | g / count << 5 | b / count << 10;
	}
}

// ---- Text -------------------------------------------------------------------
static const u8 *fontData(int n) {
	if (n < 1 || n >= pack.numCharsets || !pack.charsets[n]) n = 2;
	return pack.base + pack.charsets[n] + 29;
}
// What each font's pixel values above 1 are drawn in. Scripts can change it.
BIG static u8 fontColors[8][16];
void resetFontColors() {
	for (int i = 1; i < pack.numCharsets && i < 8; i++)
		for (int v = 1; pack.charsets[i] && v < 16; v++) fontColors[i][v] = fontData(i)[v - 16];
}
void setFontColors(int charset, const s32 *colors) {
	if (charset > 0 && charset < 8) for (int v = 0; v < 16; v++) fontColors[charset][v] = colors[v];
}
static const u8 *glyph(const u8 *font, u8 c) {
	if (c >= rd16(font + 2)) return 0;
	u32 off = rd32(font + 4 + c * 4);
	return off ? font + off : 0;
}
int fontHeight(int charset) { return fontData(charset)[1]; }
static int advance(const u8 *font, u8 c) { const u8 *g = glyph(font, c); return g ? g[0] + (s8)g[2] : 0; }
int textWidth(const char *s, int charset) {
	const u8 *font = fontData(charset);
	int w = 0, best = 0;
	for (; *s; s++) {
		if (*s == '\n') w = 0; else w += advance(font, *s);
		if (w > best) best = w;
	}
	return best;
}
int wrapText(char *s, int charset, int maxWidth) {
	const u8 *font = fontData(charset);
	int lines = 1, w = 0;
	char *space = 0;
	for (char *p = s; *p; p++) {
		if (*p == '\n') { lines++; w = 0; space = 0; continue; }
		if (*p == ' ') space = p;
		w += advance(font, *p);
		if (w > maxWidth && space) {
			*space = '\n';
			p = space;
			space = 0;
			w = 0;
			lines++;
		}
	}
	return lines;
}
HOT void drawText(int x, int y, const char *s, int charset, int color, bool center) {
	const u8 *font = fontData(charset);
	int bpp = font[0], left = x;
	auto start = [&](const char *line) {
		if (!center) { x = left; return; }
		int w = 0;
		for (; *line && *line != '\n'; line++) w += advance(font, *line);
		x = left - w / 2;
	};
	start(s);
	for (; *s; s++) {
		if (*s == '\n') { y += font[1]; start(s + 1); continue; }
		const u8 *g = glyph(font, *s);
		if (!g) continue;
		int w = g[0], h = g[1], gx = x + (s8)g[2], gy = y + (s8)g[3];
		const u8 *p = g + 4;
		int bits = 0, have = 0;
		for (int j = 0; j < h; j++) {
			for (int i = 0; i < w; i++) {
				if (!have) { bits = *p++; have = 8; }
				int v = bits >> (8 - bpp) & ((1 << bpp) - 1);
				bits = bits << bpp & 0xFF;
				have -= bpp;
				if (!v || gx + i < 0 || gx + i >= SCREEN_W || gy + j < 0 || gy + j >= SCREEN_H) continue;
				// Value 1 is the text's own colour.
				putPixel(canvas + (gy + j) * SCREEN_W + gx + i, v == 1 ? color : fontColors[charset & 7][v]);
			}
		}
		x += w + (s8)g[2];
	}
}
void clearRows(int from, int to) { if (from < to) plat_clear(canvas + from * SCREEN_W, (to - from) * SCREEN_W); }
void fillRect(int x, int y, int w, int h, int color) {
	for (int j = y < 0 ? 0 : y; j < y + h && j < SCREEN_H; j++) {
		u8 *at = canvas + j * SCREEN_W + x;
		int n = w;
		if (n > 0 && (uintptr_t)at & 1) { putPixel(at++, color); n--; }
		for (; n > 1; n -= 2, at += 2) *(u16 *)at = color * 0x101;
		if (n > 0) putPixel(at, color);
	}
}
// The last line of the credits tells the player to switch off the computer.
static void nameTheConsole(char *t, int size) {
	const char *old = "computer", *now = "Game Boy Advance";
	char *at = strstr(t, old);
	int longer = strlen(now) - strlen(old);
	if (!at || (int)strlen(t) + longer >= size) return;
	memmove(at + strlen(now), at + strlen(old), strlen(at + strlen(old)) + 1);
	memcpy(at, now, strlen(now));
}
// The text of a sign as it's shown. Returns how many lines it has.
static int signText(const Sign &s, char *t, int size, int width) {
	expand(s.text, t, size);
	for (int n = strlen(t); n && t[n - 1] == ' ';) t[--n] = 0; // the original does this too, before centring it
	if (room.num) return 1;
	nameTheConsole(t, size);
	if (textWidth(t, s.charset) <= width) return 1;
	// None of them needs more than two lines. Divide it near the middle, and between people's names if it's a list.
	bool names = strchr(t, ',');
	char *best = 0;
	int least = 0;
	for (char *p = t; *p; p++) {
		if (*p != ' ' || p == t || (names && p[-1] != ',')) continue;
		*p = '\n';
		int w = textWidth(t, s.charset); // of the longest line
		*p = ' ';
		if (!best || w < least) { best = p; least = w; }
	}
	if (!best) return 1;
	*best = '\n';
	return 2;
}
// The credits, which are laid out for a 320x200 screen. Lines that are too wide are divided, and the gaps between the lines get
// smaller if they don't all fit.
static void drawCredits() {
	static constexpr int MARGIN = 2, WIDTH = SCREEN_W - 2 * MARGIN, HEIGHT = SCREEN_H - 2 * MARGIN, TOP = (200 - SCREEN_H) / 2;
	char t[256];
	int text = 0, gaps = 0, end = 0;
	for (int i = 0; i < numSigns; i++) {
		const Sign &s = signs[i];
		int h = fontHeight(s.charset);
		text += signText(s, t, sizeof t, WIDTH) * h;
		if (i && s.y > end) gaps += s.y - end;
		end = s.y + h;
	}
	int space = HEIGHT - text < gaps ? HEIGHT - text : gaps, y = signs[0].y - TOP;
	if (space < 0) space = 0;
	if (y + text + space > MARGIN + HEIGHT) y = MARGIN + HEIGHT - text - space;
	if (y < MARGIN) y = MARGIN;
	for (int i = 0; i < numSigns; i++) {
		const Sign &s = signs[i];
		int h = fontHeight(s.charset);
		if (i && s.y > end) y += (s.y - end) * space / gaps;
		end = s.y + h;
		int lines = signText(s, t, sizeof t, WIDTH);
		drawText(s.center ? s.x - (320 - SCREEN_W) / 2 : MARGIN, y, t, s.charset, s.color, s.center);
		y += lines * h;
	}
}
static void drawSigns() {
	if (!room.num) { if (numSigns) drawCredits(); return; }
	for (int i = 0; i < numSigns; i++) {
		const Sign &s = signs[i];
		int x = s.x - viewX, y = s.y - viewY - rowsCut(s.y);
		if (!s.text) {
			int right = x + s.w < SCREEN_W ? x + s.w : (int)SCREEN_W, bottom = y + s.h;
			if (x < 0) x = 0;
			if (y < 0) y = 0;
			if (right > x && bottom > y) fillRect(x, y, right - x, bottom - y, s.color);
			continue;
		}
		char t[256];
		signText(s, t, sizeof t, 0);
		drawText(x, y, t, s.charset, s.color, s.center);
	}
}

// ---- Saved games ------------------------------------------------------------
void syncPicture(Sync &s) {
	const u8 *b = room.num ? findBlock(room.base, TAG('C', 'L', 'U', 'T')) : 0;
	if (b) s.changes(rgb, b + 8, sizeof rgb); else s.values(rgb);
	for (int i = 0; i < 256; i++) {
		u16 plain = (rgb[i][0] >> 3) | (rgb[i][1] >> 3) << 5 | (rgb[i][2] >> 3) << 10; // the same unless it's been darkened or moved
		s.changes(&palette[i], &plain, 2);
	}
	s.values(fontColors);
	for (Cycle &c : cycles) s.values(c.count); // the rest comes from the room
	paletteDirty = true;
}
