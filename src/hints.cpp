// The special edition's hints. They only look at the state of the original game, so they don't need anything from its scripts.
//
// SPDX-License-Identifier: GPL-3.0-or-later
#include "scumm.h"

namespace {
struct Hint { int room, length, steps; const u8 *condition; };
enum { ANYWHERE = 0xFFFF };
}
// They're the same ones, in the same order, in every language.
static Hint hintAt(int n) {
	const Translation *t = pack.translations[language];
	const u8 *all = t && t->hints ? pack.base + t->hints : pack.hints, *p = all + rd32(all + 4 + 4 * n);
	return { rd16(p), rd16(p + 2), rd16(p + 4), p + 6 };
}

// Formulas have the operator first, and then what it works on.
enum { AND, OR, NOT, HAS, HAS_WITH_CLASS, HAD, CLASS, STATE, RUNNING, LESS, MORE, EQUAL, ALWAYS, VAR, BIT, NUMBER };
// Class numbers with this bit ask if it's in the class, and the others if it isn't.
static bool classIs(int obj, int cls) { return hasClass(obj, cls) == !!(cls & 0x80); }
static int work(const u8 *&p) {
	auto next = [&] { p += 2; return rd16(p - 2); };
	int op = next(), a, b;
	switch (op) {
	// Both sides have to be read, even if the first one decides it.
	case AND: a = work(p); b = work(p); return a && b;
	case OR: a = work(p); b = work(p); return a || b;
	case LESS: a = work(p); b = work(p); return a < b;
	case MORE: a = work(p); b = work(p); return a > b;
	case EQUAL: a = work(p); b = work(p); return a == b;
	case NOT: return !work(p);
	case HAS: return getOwner(next()) == vars[V_EGO];
	case HAS_WITH_CLASS: a = next(); b = next(); return getOwner(a) == vars[V_EGO] && classIs(a, b);
	case HAD: return everHad(next());
	case CLASS: a = next(); b = next(); return classIs(a, b);
	case STATE: return getState(next()) != 0;
	case RUNNING: return isRunning(next());
	case ALWAYS: return 1;
	case VAR: return vars[next()];
	case BIT: return getBit(next());
	case NUMBER: return next();
	}
	plat_fatal("unknown condition in a hint", op, 0);
	return 0;
}

// They're in order of importance, so it's the first one that fits.
int findHint() {
	for (int i = 0, n = pack.hints ? rd32(pack.hints) : 0; i < n; i++) {
		Hint h = hintAt(i);
		// Some rooms are copies of another one with their own number, and hints can have either.
		if (h.room != ANYWHERE && h.room != room.num && h.room != vars[V_ROOM_RES]) continue;
		const u8 *p = h.condition;
		if (!h.length || work(p)) return i;
	}
	return -1;
}
int hintSteps(int hint) { return hintAt(hint).steps; }
const char *hintText(int hint, int step) {
	Hint h = hintAt(hint);
	const char *s = (const char *)h.condition + 2 * h.length;
	while (step--) s += strlen(s) + 1;
	return s;
}
