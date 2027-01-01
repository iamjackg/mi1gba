// Actors: walkboxes, walking, facing and costume animation state.
//
// SPDX-License-Identifier: GPL-3.0-or-later
#include "save.h"

BIG Actor actors[NUM_ACTORS];

enum { M_NEW_LEG = 1, M_IN_LEG = 2, M_TURN = 4, M_LAST_LEG = 8 };
enum { BOX_XFLIP = 0x08, BOX_YFLIP = 0x10, BOX_PLAYER_ONLY = 0x20, BOX_INVISIBLE = 0x80 };

static inline int iabs(int v) { return v < 0 ? -v : v; }
static inline bool same(Point a, Point b) { return a.x == b.x && a.y == b.y; }

// ---- Walkboxes --------------------------------------------------------------
static u64 joined[64]; // which boxes touch each one, as bits
static bool rerouted;  // a script asked for new routes, so they come from joined instead of the room's own matrix
void loadBoxes() {
	rerouted = false;
	const u8 *b = findBlock(room.base, TAG('B', 'O', 'X', 'D'));
	room.numBoxes = b ? rd16(b + 8) : 0;
	if (room.numBoxes > 64) plat_fatal("too many walkboxes", room.num, room.numBoxes);
	room.boxes = b + 10;
	for (int i = 0; i < room.numBoxes; i++) {
		room.boxFlags[i] = room.boxes[i * 20 + 17];
		room.boxScale[i] = rd16(room.boxes + i * 20 + 18);
	}
	b = findBlock(room.base, TAG('B', 'O', 'X', 'M'));
	room.boxMatrix = b ? b + 8 : 0;
	b = findBlock(room.base, TAG('S', 'C', 'A', 'L'));
	for (int i = 0; i < 4; i++) {
		const u8 *p = b + 8 + i * 8;
		if (b) room.scale[i] = { (s16)rds16(p + 2), (s16)rds16(p + 6), (s16)rds16(p), (s16)rds16(p + 4) };
		else room.scale[i] = { 0, 0, 0, 0 };
	}
}
static Quad boxQuad(int n) {
	Quad q;
	const u8 *p = room.boxes + n * 20;
	for (int i = 0; i < 4; i++) q.p[i] = { (s16)rds16(p + i * 4), (s16)rds16(p + i * 4 + 2) };
	return q;
}
static int boxMask(int n) { return n < room.numBoxes ? room.boxes[n * 20 + 16] : 0; }
int actorPlane(const Actor &a) {
	int z = a.forceClip;
	if (!z) z = hasClass(a.num, CLASS_NEVERCLIP) ? 0 : hasClass(a.num, CLASS_ALWAYSCLIP) ? 1 : boxMask(a.walkbox);
	return z < room.numMasks ? z : room.numMasks;
}

static Point nearestOnEdge(Point a, Point b, int x, int y) {
	int dx = b.x - a.x, dy = b.y - a.y, len = dx * dx + dy * dy;
	if (!len) return a;
	int dot = (x - a.x) * dx + (y - a.y) * dy;
	if (dot <= 0) return a;
	if (dot >= len) return b;
	enum { SMALL = 1024 }; // then it fits in 32 bits, which is a lot faster
	auto part = [&](int d) {
		if (iabs(dx) < SMALL && iabs(dy) < SMALL) return (dot * d + (d >= 0 ? len / 2 : -(len / 2))) / len;
		long long n = (long long)dot * d * 2;
		return (int)((n >= 0 ? n + len : n - len) / (2 * len));
	};
	return { (s16)(a.x + part(dx)), (s16)(a.y + part(dy)) };
}
static int nearestOnBox(const Quad &q, int x, int y, Point &out) {
	int best = 0x7FFFFFFF;
	for (int i = 0; i < 4; i++) {
		Point p = nearestOnEdge(q.p[i], q.p[(i + 1) & 3], x, y);
		int d = (p.x - x) * (p.x - x) + (p.y - y) * (p.y - y);
		if (d < best) { best = d; out = p; }
	}
	return best;
}
bool inBox(int n, int x, int y) {
	if (n < 0 || n >= room.numBoxes) return false;
	Quad q = boxQuad(n);
	int x0 = q.p[0].x, x1 = x0, y0 = q.p[0].y, y1 = y0;
	for (int i = 1; i < 4; i++) {
		if (q.p[i].x < x0) x0 = q.p[i].x;
		if (q.p[i].x > x1) x1 = q.p[i].x;
		if (q.p[i].y < y0) y0 = q.p[i].y;
		if (q.p[i].y > y1) y1 = q.p[i].y;
	}
	if (x < x0 || x > x1 || y < y0 || y > y1) return false;
	// Boxes squashed into a line are walkable within two pixels of it.
	if ((same(q.p[0], q.p[1]) && same(q.p[2], q.p[3])) || (same(q.p[0], q.p[3]) && same(q.p[1], q.p[2]))) {
		Point p = nearestOnEdge(q.p[0], q.p[2], x, y);
		if ((p.x - x) * (p.x - x) + (p.y - y) * (p.y - y) <= 4) return true;
	}
	for (int i = 0; i < 4; i++) {
		Point a = q.p[i], b = q.p[(i + 1) & 3];
		if ((b.y - a.y) * (x - a.x) > (y - a.y) * (b.x - a.x)) return false;
	}
	return true;
}
// The squared distance to the rectangle around a box, which can't be more than the one to the box.
static int atLeast(const Quad &q, int x, int y) {
	int x0 = q.p[0].x, x1 = x0, y0 = q.p[0].y, y1 = y0;
	for (int i = 1; i < 4; i++) {
		if (q.p[i].x < x0) x0 = q.p[i].x;
		if (q.p[i].x > x1) x1 = q.p[i].x;
		if (q.p[i].y < y0) y0 = q.p[i].y;
		if (q.p[i].y > y1) y1 = q.p[i].y;
	}
	int dx = x < x0 ? x0 - x : x > x1 ? x - x1 : 0, dy = y < y0 ? y0 - y : y > y1 ? y - y1 : 0;
	return dx * dx + dy * dy;
}
Point nearestWalkable(Actor &a, int x, int y, int *box) {
	Point best = { (s16)x, (s16)y };
	int bestBox = NO_BOX, bestDist = 0x7FFFFFFF;
	if (!a.ignoreBoxes) {
		// Box 0 is where actors go when they're nowhere.
		auto closed = [&](int i) { return (room.boxFlags[i] & BOX_INVISIBLE) && !((room.boxFlags[i] & BOX_PLAYER_ONLY) && a.num != vars[V_EGO]); };
		for (int i = room.numBoxes - 1; i >= 1 && bestBox == NO_BOX; i--) if (!closed(i) && inBox(i, x, y)) bestBox = i;
		if (bestBox == NO_BOX) for (int i = room.numBoxes - 1; i >= 1; i--) {
			if (closed(i)) continue;
			Quad q = boxQuad(i);
			if (atLeast(q, x, y) >= bestDist) continue;
			Point p = best;
			int d = nearestOnBox(q, x, y, p);
			if (d < bestDist) { bestDist = d; best = p; bestBox = i; }
		}
	}
	if (box) *box = bestBox;
	return best;
}
static bool isLine(const Quad &q) {
	return (same(q.p[0], q.p[1]) && same(q.p[2], q.p[3])) || (same(q.p[0], q.p[3]) && same(q.p[1], q.p[2]));
}
static bool onLine(const Quad &q, Point p) {
	enum { NEAR = 4 }; // squared pixels
	Point on = nearestOnEdge(q.p[0], q.p[2], p.x, p.y);
	return (on.x - p.x) * (on.x - p.x) + (on.y - p.y) * (on.y - p.y) <= NEAR;
}
// How well going from one point to another follows a direction: 1 if it's up to about 80 degrees
// away, -1 if that's true for the opposite one, and 0 if it's sideways or the points are the same.
// If it's 1 and better than the best one so far, better is set and that's updated.
struct Best { int dot = 0, len = 1; };
static int follows(Point from, Point to, int dx, int dy, Best &best, bool &better) {
	int x = to.x - from.x, y = to.y - from.y, len = x * x + y * y, dot = x * dx + y * dy;
	better = false;
	if (len <= 4 || dot * dot * 32 < len * (dx * dx + dy * dy)) return 0;
	if (dot < 0) return -1;
	better = (long long)dot * dot * best.len > (long long)best.dot * best.dot * len;
	if (better) best = { dot, len };
	return 1;
}
// For rooms where the paths are lines: the end of a line to walk to from here, going as
// much as possible in the direction (dx, dy). If none goes that way, it can also be one that's
// sideways and leads to a line that does. Returns false if the actor isn't on a line, or if
// there's nowhere to go and there's open space here too.
bool pathStep(const Actor &a, int dx, int dy, Point &out) {
	bool found = false, open = false, better;
	Best best;
	out = a.pos;
	for (int i = 1; i < room.numBoxes; i++) {
		if (room.boxFlags[i] & BOX_INVISIBLE) continue;
		Quad q = boxQuad(i);
		if (!isLine(q)) { if (inBox(i, a.pos.x, a.pos.y)) open = true; continue; }
		if (!onLine(q, a.pos)) continue;
		found = true;
		for (int j = 0; j < 4; j += 2) {
			follows(a.pos, q.p[j], dx, dy, best, better);
			if (better) out = q.p[j];
		}
	}
	if (best.dot || !found || open) return best.dot || (found && !open);
	for (int i = 1; i < room.numBoxes; i++) {
		if (room.boxFlags[i] & BOX_INVISIBLE) continue;
		Quad q = boxQuad(i);
		if (!isLine(q) || !onLine(q, a.pos)) continue;
		for (int j = 0; j < 4; j += 2) {
			Point end = q.p[j];
			Best none;
			if (follows(a.pos, end, dx, dy, none, better)) continue;
			for (int k = 1; k < room.numBoxes; k++) {
				if (room.boxFlags[k] & BOX_INVISIBLE) continue;
				Quad next = boxQuad(k);
				if (!isLine(next) || !onLine(next, end) || onLine(next, a.pos)) continue;
				for (int m = 0; m < 4; m += 2) {
					follows(end, next.p[m], dx, dy, best, better);
					if (better) out = end;
				}
			}
		}
	}
	return true;
}
static int storedNextBox(int from, int to) {
	const u8 *p = room.boxMatrix;
	if (!p) return -1;
	for (int i = 0; i < from; i++) { while (*p != 0xFF) p += 3; p++; }
	int next = -1;
	for (; *p != 0xFF; p += 3) if (p[0] <= to && to <= p[1]) next = (s8)p[2];
	return next;
}
static int nextBox(int from, int to) {
	if (from == to) return to;
	if (to == NO_BOX) return -1;
	if (from == NO_BOX) return to;
	int stored = storedNextBox(from, to);
	if (!rerouted) return stored;
	// Spreads out from the destination, until it gets to boxes that touch this one. They're all equally close,
	// so the room's own choice is the best one if it's still there. The others can look like a detour.
	u64 ring = 1ull << to, done = ring;
	while (ring) {
		if (u64 found = ring & joined[from]) return stored >= 0 && found >> stored & 1 ? stored : __builtin_ctzll(found);
		u64 next = 0;
		for (int i = 0; i < room.numBoxes; i++) if (ring >> i & 1) next |= joined[i];
		ring = next & ~done;
		done |= ring;
	}
	return -1;
}

// One side of a box, if it's vertical, or if it's horizontal. at is the coordinate that all of it has in common.
struct Side { int at, from, to; };
static bool side(const Quad &q, int i, bool vertical, Side &s) {
	Point a = q.p[i], b = q.p[(i + 1) & 3];
	s = vertical ? Side{ a.x, a.y, b.y } : Side{ a.y, a.x, b.x };
	if (vertical ? a.x != b.x : a.y != b.y) return false;
	if (s.from > s.to) { int t = s.from; s.from = s.to; s.to = t; }
	return true;
}
static bool touch(const Side &a, const Side &b) {
	if (a.at != b.at || a.from > b.to || b.from > a.to) return false;
	return !((a.to == b.from || b.to == a.from) && a.from != a.to && b.from != b.to); // only corners
}
static bool boxesTouch(int n, int m) {
	Quad p = boxQuad(n), q = boxQuad(m);
	Side a, b;
	for (int vertical = 0; vertical < 2; vertical++)
		for (int i = 0; i < 4; i++) {
			if (!side(p, i, vertical, a)) continue;
			for (int j = 0; j < 4; j++) if (side(q, j, vertical, b) && touch(a, b)) return true;
		}
	return false;
}
// Finds the routes between boxes again, without the ones that are closed now. Setting a box's flags doesn't
// change any routes until this is called, like in the original.
void rebuildRoutes() {
	auto closed = [](int i) { return room.boxFlags[i] & BOX_INVISIBLE; };
	memset(joined, 0, sizeof joined);
	for (int i = 0; i < room.numBoxes; i++) {
		if (closed(i)) continue;
		for (int j = 0; j < i; j++) {
			if (closed(j) || !boxesTouch(i, j)) continue;
			joined[i] |= 1ull << j;
			joined[j] |= 1ull << i;
		}
	}
	rerouted = true;
}

static void setBox(Actor &a, int box) {
	a.walkbox = box;
	if (a.ignoreBoxes || box >= room.numBoxes) return;
	int s = room.boxScale[box];
	if (s & 0x8000) {
		auto &r = room.scale[s & 3];
		int y = a.pos.y < 0 ? 0 : a.pos.y;
		s = r.y1 == r.y2 ? 255 : (r.s2 - r.s1) * (y - r.y1) / (r.y2 - r.y1) + r.s1;
		s = s < 1 ? 1 : s > 255 ? 255 : s;
	}
	a.scalex = a.scaley = s;
}

// ---- Costume animation ------------------------------------------------------
const u8 *costumeData(int n) { // offsets in a costume count from here
	return n > 0 && n < pack.numCostumes && pack.costumes[n] ? pack.base + pack.costumes[n] + 2 : 0;
}
static const u8 *costumeTables(const u8 *c) { return c + 8 + ((c[7] & 0x7F) == 0x59 ? 32 : 16); }

static void clearLimbs(Actor &a) {
	a.limbStopped = 0;
	for (int i = 0; i < 16; i++) { a.limbPos[i] = a.limbFrame[i] = 0xFFFF; a.limbStart[i] = a.limbEnd[i] = 0; }
}
static void decodeAnim(Actor &a, int frame, u16 use) {
	const u8 *c = costumeData(a.costume);
	if (!c) return;
	int anim = dirToOld(a.facing) + frame * 4;
	if (anim > c[6]) return;
	const u8 *t = costumeTables(c), *cmds = c + rd16(t);
	int off = rd16(t + 34 + anim * 2);
	if (!off) return;
	const u8 *r = c + off;
	u16 mask = rd16(r);
	r += 2;
	for (int i = 0; mask; i++, mask <<= 1, use <<= 1) {
		if (!(mask & 0x8000)) continue;
		int j = rd16(r);
		r += 2;
		if (!(use & 0x8000)) { if (j != 0xFFFF) r++; continue; }
		if (j == 0xFFFF) { a.limbPos[i] = 0xFFFF; a.limbStart[i] = 0; a.limbFrame[i] = frame; continue; }
		u8 extra = *r++;
		if (cmds[j] == 0x7A) a.limbStopped &= ~(1 << i);
		else if (cmds[j] == 0x79) a.limbStopped |= 1 << i;
		else {
			a.limbStart[i] = j;
			a.limbPos[i] = j | (extra & 0x80 ? 0x8000 : 0); // top bit: stop on the last picture
			a.limbEnd[i] = j + (extra & 0x7F);
			a.limbFrame[i] = frame;
		}
	}
}
static void advanceLimb(Actor &a, const u8 *cmds, int n) {
	int once = a.limbPos[n] & 0x8000, i = a.limbPos[n] & 0x7FFF, end = a.limbEnd[n];
	for (int guard = 0; guard < 128; guard++) {
		if (once) { if (i != end) i++; }
		else if (i++ >= end) i = a.limbStart[n];
		u8 cmd = cmds[i];
		if (cmd == 0x7C) a.animCounter++;
		if ((cmd == 0x7C || cmd == 0x78) && a.limbStart[n] != end) continue;
		break;
	}
	a.limbPos[n] = i | once;
}
void actorAnimTick(Actor &a) {
	const u8 *c = costumeData(a.costume);
	if (!c || ++a.animProgress < a.animSpeed) return;
	a.animProgress = 0;
	const u8 *cmds = c + rd16(costumeTables(c));
	for (int i = 0; i < 16; i++) if (a.limbPos[i] != 0xFFFF) advanceLimb(a, cmds, i);
}
void actorStartAnim(Actor &a, int f) {
	if (f >= 0x38 && f <= 0x3C) {
		const u8 redirect[] = { a.initFrame, a.walkFrame, a.standFrame, a.talkFrame, a.talkEndFrame };
		f = redirect[f - 0x38];
	}
	if (a.room != room.num || !a.costume) return;
	a.animProgress = a.animCounter = 0;
	if (f == a.initFrame) clearLimbs(a);
	decodeAnim(a, f, 0xFFFF);
	a.frame = f;
}

// ---- Facing -----------------------------------------------------------------
void actorSetDirection(Actor &a, int dir) {
	dir = (dir + 360) % 360;
	if (a.facing == dir) return;
	int old = dirToOld(a.facing);
	a.facing = dir;
	if (!a.costume || a.room != room.num || old == dirToOld(dir)) return;
	for (int i = 0; i < 16; i++) if (a.limbFrame[i] != 0xFFFF) decodeAnim(a, a.limbFrame[i], 0x8000 >> i);
}
// The direction to show for the one wanted: boxes can force one, and turning
// round goes through a quarter turn.
static int nextFacing(Actor &a, bool walking) {
	int dir = a.targetFacing;
	if (!a.ignoreBoxes && a.walkbox < room.numBoxes) {
		int flags = room.boxFlags[a.walkbox];
		bool right = a.dxf > 0, down = a.dyf > 0;
		if ((flags & BOX_XFLIP) || hasClass(a.num, CLASS_XFLIP)) { dir = 360 - dir; right = !right; }
		if ((flags & BOX_YFLIP) || hasClass(a.num, CLASS_YFLIP)) { dir = 180 - dir; down = !down; }
		switch (flags & 7) {
		case 1: return (walking ? right : dir == 90) ? 90 : 270;
		case 2: return (walking ? !down : dir == 0) ? 0 : 180;
		case 3: return 270;
		case 4: return 90;
		case 5: return 0;
		case 6: return 180;
		}
	}
	int want = dirToOld((dir + 360) % 360), have = dirToOld(a.facing);
	if ((want ^ have) == 1) want = want < 2 ? 2 : randomNr(1); // opposite ways
	return dirFromOld(want);
}
void actorTurn(Actor &a, int dir) {
	if (dir == -1) return;
	a.targetFacing = dir;
	a.moving = M_TURN;
}
void actorFace(Actor &a, int obj) {
	int x, y;
	if (a.room == room.num && objectXY(obj, x, y)) actorTurn(a, x > a.pos.x ? 90 : 270);
}
void actorAnimate(Actor &a, int anim) {
	int dir = dirFromOld(anim & 3);
	switch (anim >> 2) {
	case 63: actorStartAnim(a, a.standFrame); a.moving = 0; break;
	case 62: a.moving &= ~M_TURN; actorSetDirection(a, dir); break;
	case 61: actorTurn(a, dir); break;
	default: actorStartAnim(a, anim);
	}
}

// ---- Placing ----------------------------------------------------------------
void actorReset(Actor &a, bool full) {
	if (full) { clearLimbs(a); a.costume = a.room = 0; a.pos = { 0, 0 }; a.facing = 180; a.visible = false; memset(a.pal, 0xFF, 32); }
	a.elevation = 0;
	a.width = 24;
	a.talkColor = 15;
	a.scalex = a.scaley = 255;
	a.targetFacing = a.facing;
	a.moving = 0;
	a.speedx = 8; a.speedy = 2;
	a.animSpeed = 0;
	a.ignoreBoxes = false;
	a.forceClip = 0;
	a.initFrame = 1; a.walkFrame = 2; a.standFrame = 3; a.talkFrame = 4; a.talkEndFrame = 5;
}
static void settle(Actor &a) {
	int box;
	a.pos = nearestWalkable(a, a.pos.x, a.pos.y, &box);
	a.destBox = box;
	setBox(a, box);
	a.dest.x = -1;
	a.moving = 0;
	if (box < room.numBoxes && (room.boxFlags[box] & 7)) actorTurn(a, a.facing);
}
void actorShow(Actor &a) {
	if (!room.num || a.visible) return;
	settle(a);
	if (a.needInit) { a.needInit = false; actorStartAnim(a, a.initFrame); }
	a.moving = 0;
	a.visible = true;
}
void actorHide(Actor &a) {
	if (!a.visible) return;
	if (a.moving) { a.moving = 0; actorStartAnim(a, a.standFrame); }
	a.visible = false;
}
void actorPut(Actor &a, int x, int y, int inRoom) {
	a.pos = { (s16)x, (s16)y };
	a.room = inRoom;
	if (inRoom != room.num) { actorHide(a); return; }
	if (!a.visible) { actorShow(a); return; }
	if (a.moving) { a.moving = 0; actorStartAnim(a, a.standFrame); }
	settle(a);
}
void actorSetCostume(Actor &a, int costume) {
	a.needInit = true;
	if (a.visible) {
		clearLimbs(a);
		a.costume = costume;
		if (costume) { actorStartAnim(a, a.initFrame); a.needInit = false; }
	} else a.costume = costume;
	memset(a.pal, 0xFF, 32);
}
int actorFromPos(int x, int y) {
	for (int i = 1; i < NUM_ACTORS; i++) {
		Actor &a = actors[i];
		if (a.visible && a.room == room.num && !hasClass(i, CLASS_UNTOUCHABLE) && x >= a.left && x < a.right && y >= a.top && y <= a.bottom) return i;
	}
	return 0;
}

// ---- Walking ----------------------------------------------------------------
void actorStartWalk(Actor &a, int x, int y, int dir) {
	int box;
	Point p = nearestWalkable(a, x, y, &box);
	if (a.room != room.num) { a.pos = p; if (dir != -1) a.facing = dir; return; }
	if (a.ignoreBoxes) a.walkbox = NO_BOX;
	else if (a.moving && a.destDir == dir && same(a.dest, p)) return;
	if (same(a.pos, p)) { if (dir != a.facing) actorTurn(a, dir); return; }
	a.dest = p;
	a.destBox = box;
	a.destDir = dir;
	a.curBox = a.walkbox;
	a.moving = (a.moving & M_IN_LEG) | M_NEW_LEG;
}
static bool walkStep(Actor &a) {
	int facing = nextFacing(a, true);
	if ((a.walkFrame != a.frame && !(a.moving & M_IN_LEG)) || a.facing != facing) {
		actorSetDirection(a, facing);
		actorStartAnim(a, a.walkFrame);
	}
	a.moving |= M_IN_LEG;
	if (a.walkbox != a.curBox && inBox(a.curBox, a.pos.x, a.pos.y)) setBox(a, a.curBox);
	int distX = iabs(a.next.x - a.cur.x), distY = iabs(a.next.y - a.cur.y);
	if (iabs(a.pos.x - a.cur.x) >= distX && iabs(a.pos.y - a.cur.y) >= distY) { a.moving &= ~M_IN_LEG; return false; }
	s32 t = a.pos.x * 65536 + a.xfrac + (a.dxf >> 8) * a.scalex;
	a.xfrac = t; a.pos.x = t >> 16;
	t = a.pos.y * 65536 + a.yfrac + (a.dyf >> 8) * a.scaley;
	a.yfrac = t; a.pos.y = t >> 16;
	if (iabs(a.pos.x - a.cur.x) > distX) a.pos.x = a.next.x;
	if (iabs(a.pos.y - a.cur.y) > distY) a.pos.y = a.next.y;
	if (same(a.pos, a.next)) { a.moving &= ~M_IN_LEG; return false; }
	return true;
}
static bool startLeg(Actor &a, Point next) {
	if (same(a.pos, next)) return false;
	int dx = next.x - a.pos.x, dy = next.y - a.pos.y;
	s32 fy = dy ? (dy < 0 ? -a.speedy : a.speedy) * 65536 : 0;
	s32 fx = dy ? (s32)((long long)fy * dx / dy) : 0;
	if (!dy || iabs(fx / 65536) > a.speedx) {
		fx = (dx < 0 ? -a.speedx : a.speedx) * 65536;
		fy = dx ? (s32)((long long)fx * dy / dx) : 0;
	}
	// The D-pad starts a new walk on every tick. Dropping the fractions then would
	// slow it down by up to a pixel per tick, but only to the right and down.
	if (!(a.moving & M_IN_LEG)) a.xfrac = a.yfrac = 0;
	a.cur = a.pos;
	a.next = next;
	a.dxf = fx; a.dyf = fy;
	a.targetFacing = iabs(dy) * 3 > iabs(dx) ? (fy > 0 ? 180 : 0) : (fx > 0 ? 90 : 270);
	return walkStep(a);
}
// Finds where to cross from one box into the next. Returns false when the
// straight line to the destination already goes through the shared edge.
static bool doorway(Actor &a, int from, int to, int last, Point &out) {
	Quad p = boxQuad(from), q = boxQuad(to);
	for (int i = 0; i < 4; i++) {
		for (int j = 0; j < 4; j++) {
			for (int vertical = 1; vertical >= 0; vertical--) {
				auto on = [&](Point v) { return vertical ? v.x : v.y; };    // the coordinate the edge is fixed at
				auto along = [&](Point v) { return vertical ? v.y : v.x; };
				Side s, t;
				if (!side(p, i, vertical, s) || !side(q, j, vertical, t) || !touch(s, t)) continue;
				int pos = along(a.pos), across = on(a.dest) - on(a.pos);
				if (to == last && across) pos += (along(a.dest) - along(a.pos)) * (s.at - on(a.pos)) / across;
				int v = pos;
				if (v < t.from) v = t.from;
				if (v > t.to) v = t.to;
				if (v < s.from) v = s.from;
				if (v > s.to) v = s.to;
				if (v == pos && to == last) return false;
				out = vertical ? Point{ (s16)s.at, (s16)v } : Point{ (s16)v, (s16)s.at };
				return true;
			}
		}
	}
	out = a.pos; // no shared edge
	return true;
}
static void walk(Actor &a) {
	if (!a.moving) return;
	if (!(a.moving & M_NEW_LEG)) {
		if ((a.moving & M_IN_LEG) && walkStep(a)) return;
		if (a.moving & M_LAST_LEG) {
			a.moving = 0;
			setBox(a, a.destBox);
			actorStartAnim(a, a.standFrame);
			if (a.targetFacing != a.destDir) actorTurn(a, a.destDir);
			return;
		}
		if (a.moving & M_TURN) {
			int dir = nextFacing(a, false);
			if (a.facing != dir) actorSetDirection(a, dir); else a.moving = 0;
			return;
		}
		setBox(a, a.curBox);
		a.moving &= M_IN_LEG;
	}
	a.moving &= ~M_NEW_LEG;
	for (int guard = 0; guard < 64; guard++) {
		if (a.walkbox == NO_BOX) { setBox(a, a.destBox); a.curBox = a.destBox; break; }
		if (a.walkbox == a.destBox) break;
		int next = nextBox(a.walkbox, a.destBox);
		if (next < 0) { a.destBox = a.walkbox; a.moving |= M_LAST_LEG; return; }
		a.curBox = next;
		Point p;
		if (!doorway(a, a.walkbox, next, a.destBox, p)) break;
		if (startLeg(a, p)) return;
		setBox(a, a.curBox);
	}
	a.moving |= M_LAST_LEG;
	startLeg(a, a.dest);
}
void actorWalkTick(Actor &a) {
	walk(a);
	setBox(a, a.walkbox); // the scale follows the position
}

BIG static Point walkedFrom[NUM_ACTORS], shown[NUM_ACTORS];
Point actorFrom(const Actor &a) { return walkedFrom[a.num]; }
Point actorShown(const Actor &a) { return shown[a.num]; }
void actorsBeforeWalk() { for (Actor &a : actors) walkedFrom[a.num] = a.pos; }
void actorsStop() { for (Actor &a : actors) walkedFrom[a.num] = shown[a.num] = a.pos; }
bool actorsGlide(int part, int middle) {
	enum { JUMP = 24, WIDEST = 48 }; // more than anybody walks in a tick, and about how far their pictures go to each side
	bool moved = false;
	for (Actor &a : actors) {
		if (a.room != room.num || !a.visible) continue;
		Point from = walkedFrom[a.num], to = a.pos;
		int dx = to.x - from.x, dy = to.y - from.y;
		if (iabs(dx) <= JUMP && iabs(dy) <= JUMP) to = { (s16)(from.x + glide(dx, part)), (s16)(from.y + (part >= WHOLE_TICK ? dy : dy * part >> 8)) };
		if (a.num == vars[V_EGO] && iabs(to.x - middle) <= 1) to.x = middle;
		if (!same(to, shown[a.num]) && iabs(to.x - viewX - SCREEN_W / 2) < SCREEN_W / 2 + WIDEST) moved = true;
		shown[a.num] = to;
	}
	return moved;
}

// ---- Saved games ------------------------------------------------------------
void syncActors(Sync &s) {
	for (Actor &a : actors) {
		s.values(a.room, a.costume, a.visible, a.needInit, a.ignoreBoxes, a.pos, a.elevation, a.scalex, a.scaley, a.width, a.talkColor,
			a.forceClip, a.facing, a.targetFacing, a.moving, a.walkbox, a.speedx, a.speedy, a.initFrame, a.walkFrame, a.standFrame,
			a.talkFrame, a.talkEndFrame, a.frame, a.animSpeed, a.animProgress, a.animCounter, a.pal, a.dest, a.cur, a.next, a.destBox,
			a.curBox, a.destDir, a.dxf, a.dyf, a.xfrac, a.yfrac, a.limbPos, a.limbStart, a.limbEnd, a.limbFrame, a.limbStopped,
			a.left, a.top, a.right, a.bottom);
		s.pointer(a.name);
	}
}
void syncRoutes(Sync &s) {
	s.values(rerouted);
	if (rerouted) s.values(joined); // from the boxes that were open when the script asked for it
}
