#include "events.h"
#include "settings.h"
#include "catalog.h"
#include "kit.h"
#include <math.h>
#include <string.h>

/* ---- calendar ---------------------------------------------------------- */

int calendar_day(float clock)
{
	return clock <= 0.0f ? 0 : (int)(clock / F3DS_DAY_SECONDS);
}
int calendar_week(int day) { return day < 0 ? 0 : day / CALENDAR_WEEK_DAYS; }
int calendar_season(int day) { return day < 0 ? 0 : (day / CALENDAR_SEASON_DAYS) % SEASON_COUNT; }
int calendar_year(int day) { return day < 0 ? 0 : day / (CALENDAR_SEASON_DAYS * SEASON_COUNT); }

float calendar_season_progress(float clock)
{
	const float len = F3DS_DAY_SECONDS * CALENDAR_SEASON_DAYS;
	if (clock <= 0.0f)
		return 0.0f;
	const float t = fmodf(clock, len) / len;
	return clampf(t, 0.0f, 0.9999f);
}

const char *calendar_season_name(int season)
{
	static const char *const N[SEASON_COUNT] = { "Printemps", "Été", "Automne", "Hiver" };
	return N[(unsigned)season < SEASON_COUNT ? season : 0];
}

/* ---- hashing ----------------------------------------------------------- */

static uint32_t mix(uint32_t a, uint32_t b, uint32_t c)
{
	uint32_t h = a * 0x9E3779B1u ^ (b + 0x7F4A7C15u) * 0x85EBCA6Bu ^ (c + 0x165667B1u) * 0xC2B2AE35u;
	h ^= h >> 15;
	h *= 0x2C1B3C6Du;
	h ^= h >> 12;
	h *= 0x297A2D39u;
	h ^= h >> 15;
	return h;
}

static int round10(float v) { return (int)(floorf(v / 10.0f + 0.5f)) * 10; }

/* ---- period state ------------------------------------------------------ */

void events_init(F3DSEventData *e)
{
	memset(e, 0, sizeof(*e));
}

bool events_valid(const F3DSEventData *e)
{
	if (!isfinite(e->clock) || e->clock < 0.0f || e->clock > 1.0e9f || e->day < 0 || e->week < 0)
		return false;
	for (int i = 0; i < EVENT_SLOTS; ++i)
		if (!isfinite(e->progress[i]) || e->progress[i] < 0.0f)
			return false;
	if ((e->claimed >> EVENT_SLOTS) != 0 || (e->titles >> EVENT_CHAMPS) != 0)
		return false;
	for (int i = 0; i < EVENT_CHAMPS; ++i)
		if (e->round[i] < 0 || e->round[i] > EVENT_ROUNDS || e->points[i] < 0 || e->points[i] > 10 * EVENT_ROUNDS)
			return false;
	return e->specialDone == 0 || e->specialDone == 1;
}

void events_sync(F3DSEventData *e)
{
	const int day = calendar_day(e->clock), week = calendar_week(day);
	if (day != e->day) {
		for (int i = 0; i < EVENT_DAILY; ++i) {
			e->progress[i] = 0.0f;
			e->claimed &= ~(1u << i);
		}
		e->day = day;
	}
	if (week != e->week) {
		for (int i = EVENT_DAILY; i < EVENT_SLOTS; ++i) {
			e->progress[i] = 0.0f;
			e->claimed &= ~(1u << i);
		}
		e->specialDone = 0;
		e->week = week;
	}
}

void events_advance(F3DSEventData *e, float dt)
{
	if (dt > 0.0f)
		e->clock += dt;
	events_sync(e);
}

/* ---- challenges -------------------------------------------------------- */

const char *events_kind_name(int kind)
{
	static const char *const N[EV_KINDS] = { "Rouler", "Vitesse de pointe", "Gagner des courses", "Finir des courses",
		"Trouver des épaves" };
	return N[(unsigned)kind < EV_KINDS ? kind : 0];
}

void events_challenge(uint32_t seed, const F3DSEventData *e, int slot, F3DSChallenge *out)
{
	memset(out, 0, sizeof(*out));
	if ((unsigned)slot >= EVENT_SLOTS)
		return;
	const bool weekly = slot >= EVENT_DAILY;
	const int period = weekly ? e->week : e->day;
	const uint32_t h = mix(seed, (uint32_t)period * 8u + (uint32_t)slot, weekly ? 77u : 31u);
	/* A day offers a drive, a top speed and a race; a week, wins and a long
	 * drive (finds on odd weeks). */
	static const int DAILY[EVENT_DAILY] = { EV_DISTANCE, EV_TOPSPEED, EV_FINISH };
	int kind = weekly ? (slot == EVENT_DAILY ? EV_WINS : ((e->week & 1) ? EV_WRECKS : EV_DISTANCE)) : DAILY[slot];
	out->kind = kind;
	const int pick = (int)(h >> 8) & 0xFFFF;
	switch (kind) {
	case EV_DISTANCE:
		out->target = weekly ? (float)(40 + 10 * (pick % 6)) : (float)(8 + 2 * (pick % 7));
		out->reward = round10(out->target * (weekly ? 24.0f : 28.0f));
		break;
	case EV_TOPSPEED:
		out->target = (float)(140 + 20 * (pick % 6));
		out->reward = round10(out->target * 2.4f);
		break;
	case EV_WINS:
		out->target = (float)(2 + pick % 3);
		out->reward = round10(out->target * 520.0f);
		break;
	case EV_FINISH:
		out->target = (float)(1 + pick % 3);
		out->reward = round10(out->target * 160.0f);
		break;
	default: /* EV_WRECKS */
		out->target = (float)(1 + pick % 2);
		out->reward = round10(out->target * 800.0f);
		break;
	}
}

bool events_done(const F3DSEventData *e, uint32_t seed, int slot)
{
	F3DSChallenge c;
	events_challenge(seed, e, slot, &c);
	return (unsigned)slot < EVENT_SLOTS && c.target > 0.0f && e->progress[slot] >= c.target - 1e-4f;
}

bool events_claimed(const F3DSEventData *e, int slot)
{
	return (unsigned)slot < EVENT_SLOTS && (e->claimed >> slot & 1u) != 0;
}

int events_claim(F3DSEventData *e, uint32_t seed, int slot)
{
	if ((unsigned)slot >= EVENT_SLOTS || events_claimed(e, slot) || !events_done(e, seed, slot))
		return 0;
	F3DSChallenge c;
	events_challenge(seed, e, slot, &c);
	e->claimed |= 1u << slot;
	return c.reward;
}

/* The slots of a kind: the progress of every slot of that kind grows together. */
static void note(F3DSEventData *e, int kind, float amount, bool isMax)
{
	for (int slot = 0; slot < EVENT_SLOTS; ++slot) {
		/* The kind of a slot depends on the seed only through the target, not the kind. */
		F3DSChallenge c;
		events_challenge(0u, e, slot, &c);
		if (c.kind != kind)
			continue;
		if (isMax)
			e->progress[slot] = fmaxf(e->progress[slot], amount);
		else
			e->progress[slot] += amount;
	}
}

void events_note_distance(F3DSEventData *e, float metres)
{
	if (metres > 0.0f && isfinite(metres))
		note(e, EV_DISTANCE, metres / 1000.0f, false);
}

void events_note_speed(F3DSEventData *e, float kmh)
{
	if (isfinite(kmh))
		note(e, EV_TOPSPEED, kmh, true);
}

void events_note_race(F3DSEventData *e, int place, int racers)
{
	(void)racers;
	note(e, EV_FINISH, 1.0f, false);
	if (place == 1)
		note(e, EV_WINS, 1.0f, false);
}

void events_note_wreck(F3DSEventData *e)
{
	note(e, EV_WRECKS, 1.0f, false);
}

/* ---- championships ----------------------------------------------------- */

const F3DSChampInfo *events_champ(int tier)
{
	static const F3DSChampInfo T[EVENT_CHAMPS] = {
		{ "Coupe Bronze", RACE_EASY, 3, 24, 2500 },
		{ "Coupe Argent", RACE_MEDIUM, 4, 28, 6000 },
		{ "Coupe Or", RACE_HARD, 5, 32, 15000 },
	};
	return &T[(unsigned)tier < EVENT_CHAMPS ? tier : 0];
}

int events_race_points(int place)
{
	static const int P[6] = { 10, 7, 5, 3, 2, 1 };
	return place < 1 ? 0 : place > 6 ? 0 : P[place - 1];
}

/* A course fit for a ranked race: not a drift (scored in points). */
static int fit_course(const F3DSCourseList *l, int kind, uint32_t h)
{
	int n = kind >= 0 ? courses_of_kind(l, kind) : 0;
	if (n > 0)
		return course_nth_of_kind(l, kind, (int)(h % (uint32_t)n));
	int count = 0;
	for (int i = 0; i < l->count; ++i)
		count += l->course[i].kind != COURSE_DRIFT;
	if (count == 0)
		return -1;
	int at = (int)(h % (uint32_t)count);
	for (int i = 0; i < l->count; ++i)
		if (l->course[i].kind != COURSE_DRIFT && at-- == 0)
			return i;
	return -1;
}

int events_champ_course(uint32_t seed, int tier, int round, const F3DSCourseList *courses)
{
	if ((unsigned)tier >= EVENT_CHAMPS || round < 0 || round >= EVENT_ROUNDS || !courses || courses->count <= 0)
		return -1;
	static const int KINDS[EVENT_CHAMPS][EVENT_ROUNDS] = {
		{ COURSE_ROAD, COURSE_ROAD, COURSE_MOUNTAIN, COURSE_ROAD },
		{ COURSE_ROAD, COURSE_MOUNTAIN, COURSE_RALLY, COURSE_ROAD },
		{ COURSE_MOUNTAIN, COURSE_RALLY, COURSE_ROAD, COURSE_RALLY },
	};
	return fit_course(courses, KINDS[tier][round], mix(seed, (uint32_t)tier, (uint32_t)round + 500u));
}

int events_champ_finish(F3DSEventData *e, int tier, int place)
{
	if ((unsigned)tier >= EVENT_CHAMPS || e->round[tier] >= EVENT_ROUNDS)
		return 0;
	e->points[tier] += events_race_points(place);
	e->round[tier]++;
	if (e->round[tier] < EVENT_ROUNDS)
		return 1;
	if (e->points[tier] >= events_champ(tier)->need) {
		if (e->titles >> tier & 1u)
			return 4; /* won before: no prize twice */
		e->titles |= 1u << tier;
		return 2;
	}
	return 3;
}

void events_champ_restart(F3DSEventData *e, int tier)
{
	if ((unsigned)tier < EVENT_CHAMPS) {
		e->round[tier] = 0;
		e->points[tier] = 0;
	}
}

/* The cars of a price range, in an order drawn from the seed. */
static int draw_car(uint32_t seed, uint32_t salt, int piLo, int piHi, uint32_t owned)
{
	int best = -1;
	uint32_t bestKey = 0;
	for (int c = 0; c < F3DS_CAR_COUNT; ++c) {
		if (owned >> c & 1u)
			continue;
		F3DSVehicleDef d;
		catalog_def(c, &d);
		const int pi = vehicle_pi(&d);
		if (pi < piLo || pi > piHi)
			continue;
		const uint32_t key = mix(seed, salt, (uint32_t)c);
		if (best < 0 || key < bestKey) {
			best = c;
			bestKey = key;
		}
	}
	return best;
}

int events_prize_car(uint32_t seed, int tier, uint32_t ownedCars)
{
	static const int LO[EVENT_CHAMPS] = { 0, 440, 520 }, HI[EVENT_CHAMPS] = { 0, 519, 9999 };
	if ((unsigned)tier >= EVENT_CHAMPS || tier == 0)
		return -1; /* the bronze cup gives an engine */
	return draw_car(seed, 900u + (uint32_t)tier, LO[tier], HI[tier], ownedCars);
}

int events_prize_engine(uint32_t seed, uint32_t ownedEngines)
{
	return draw_car(seed, 700u, 0, 9999, ownedEngines);
}

/* ---- the special race -------------------------------------------------- */

float events_special_hour(int kind)
{
	static const float H[4] = { 13.0f, 18.5f, 23.0f, 6.0f };
	return H[(unsigned)kind < 4 ? kind : 0];
}

const char *events_special_hour_name(int kind)
{
	static const char *const N[4] = { "de jour", "au crépuscule", "de nuit", "à l'aube" };
	return N[(unsigned)kind < 4 ? kind : 0];
}

void events_special(uint32_t seed, int week, const F3DSCourseList *courses, F3DSSpecial *out)
{
	memset(out, 0, sizeof(*out));
	const uint32_t h = mix(seed, (uint32_t)week, 4242u);
	static const int PI_MAX[4] = { 420, 470, 520, 600 };
	out->course = fit_course(courses, -1, h >> 4);
	out->hour = (int)(h >> 12) & 3;
	out->rain = (int)(h >> 16) % 3 == 0;
	out->piMax = PI_MAX[(h >> 20) & 3];
	out->level = 1 + (int)(h >> 24 & 1);
	out->opponents = 3 + (int)(h >> 26 & 1);
	out->reward = round10(2200.0f + 700.0f * (float)out->level + (out->rain ? 600.0f : 0.0f) +
		(out->hour == 2 ? 500.0f : 0.0f) + (float)(600 - out->piMax) * 4.0f);
}

int events_special_finish(F3DSEventData *e, const F3DSSpecial *s, int place, int carPi)
{
	if (e->specialDone || place != 1 || carPi > s->piMax)
		return 0;
	e->specialDone = 1;
	return s->reward;
}
