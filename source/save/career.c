#include "career.h"
#include "save_io.h"
#include "wreck.h"
#include "world.h"
#include "fuel.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

#define CAREER_MAGIC 0x41433346u /* "F3CA" */
#define CAREER_VERSION 6u
/* Version 1: sixteen cars and sixty-four finds. */
#define V1_CARS 16
#define V1_WRECKS 64

typedef struct {
	F3DSCareerData d;
	int32_t selected;
	uint8_t garage[CAREER_GARAGE_BYTES];
	F3DSEventData ev;
	uint32_t garageKnown[4];
} File;

/* Version 5: before persistent garage discovery. */
typedef struct {
	F3DSCareerData d;
	int32_t selected;
	uint8_t garage[CAREER_GARAGE_BYTES];
	F3DSEventData ev;
} FileV5;

/* Version 4: the same, before the events. */
typedef struct {
	F3DSCareerData d;
	int32_t selected;
	uint8_t garage[CAREER_GARAGE_BYTES];
} FileV4;

typedef struct {
	uint32_t seed, genVersion;
	int32_t islandKm;
	int32_t money;
	uint32_t ownedCars, paintOwned, rimOwned, turboOwned;
	uint32_t tireOwned[V1_CARS];
	int32_t partLevel[V1_CARS][CAREER_PARTS];
	float statMax[V1_CARS][CAREER_STATS];
	F3DSCareerDamage damage[V1_CARS];
	uint32_t wreck[V1_WRECKS];
	int32_t wreckCount;
	int32_t hasPos;
	float posX, posZ, yaw;
	int32_t races, wins;
} DataV1;

/* Version 3: engines to swap, no fuel. */
typedef struct {
	uint32_t seed, genVersion;
	int32_t islandKm;
	int32_t money;
	uint32_t ownedCars, paintOwned, rimOwned, turboOwned;
	uint32_t tireOwned[F3DS_CAR_COUNT];
	int32_t partLevel[F3DS_CAR_COUNT][CAREER_PARTS];
	float statMax[F3DS_CAR_COUNT][CAREER_STATS];
	F3DSCareerDamage damage[F3DS_CAR_COUNT];
	uint32_t wreck[CAREER_WRECKS_MAX];
	int32_t wreckCount;
	int32_t hasPos;
	float posX, posZ, yaw;
	int32_t races, wins;
	uint32_t engineOwned;
} DataV3;

typedef struct {
	DataV3 d;
	int32_t selected;
	uint8_t garage[CAREER_GARAGE_BYTES];
} FileV3;

static void full_tanks(File *f)
{
	for (int i = 0; i < F3DS_CAR_COUNT; ++i)
		f->d.fuel[i] = 1.0f;
}

static void from_v3(const FileV3 *o, File *f)
{
	memset(f, 0, sizeof(*f));
	memcpy(&f->d, &o->d, sizeof(o->d)); /* same leading layout */
	full_tanks(f);
	f->selected = o->selected;
	memcpy(f->garage, o->garage, sizeof(f->garage));
}

/* Version 2: thirty-two cars, no engines to swap. */
typedef struct {
	uint32_t seed, genVersion;
	int32_t islandKm;
	int32_t money;
	uint32_t ownedCars, paintOwned, rimOwned, turboOwned;
	uint32_t tireOwned[F3DS_CAR_COUNT];
	int32_t partLevel[F3DS_CAR_COUNT][CAREER_PARTS];
	float statMax[F3DS_CAR_COUNT][CAREER_STATS];
	F3DSCareerDamage damage[F3DS_CAR_COUNT];
	uint32_t wreck[CAREER_WRECKS_MAX];
	int32_t wreckCount;
	int32_t hasPos;
	float posX, posZ, yaw;
	int32_t races, wins;
} DataV2;

typedef struct {
	DataV2 d;
	int32_t selected;
	uint8_t garage[CAREER_GARAGE_BYTES];
} FileV2;

static void from_v2(const FileV2 *o, File *f)
{
	memset(f, 0, sizeof(*f));
	memcpy(&f->d, &o->d, sizeof(o->d)); /* same leading layout, engineOwned stays 0 */
	full_tanks(f);
	f->selected = o->selected;
	memcpy(f->garage, o->garage, sizeof(f->garage));
}

typedef struct {
	DataV1 d;
	int32_t selected;
	uint8_t garage[CAREER_GARAGE_BYTES];
} FileV1;

static void from_v1(const FileV1 *o, File *f)
{
	memset(f, 0, sizeof(*f));
	F3DSCareerData *d = &f->d;
	const DataV1 *v = &o->d;
	d->seed = v->seed; d->genVersion = v->genVersion; d->islandKm = v->islandKm; d->money = v->money;
	d->ownedCars = v->ownedCars; d->paintOwned = v->paintOwned; d->rimOwned = v->rimOwned;
	d->turboOwned = v->turboOwned;
	memcpy(d->tireOwned, v->tireOwned, sizeof(v->tireOwned));
	memcpy(d->partLevel, v->partLevel, sizeof(v->partLevel));
	memcpy(d->statMax, v->statMax, sizeof(v->statMax));
	memcpy(d->damage, v->damage, sizeof(v->damage));
	memcpy(d->wreck, v->wreck, sizeof(v->wreck));
	d->wreckCount = v->wreckCount; d->hasPos = v->hasPos; d->posX = v->posX; d->posZ = v->posZ;
	d->yaw = v->yaw; d->races = v->races; d->wins = v->wins;
	full_tanks(f);
	f->selected = o->selected;
	memcpy(f->garage, o->garage, sizeof(f->garage));
}

/* ---- prices ------------------------------------------------------------ */

static int round_to(float v, int step) { return (int)(v / (float)step + 0.5f) * step; }

int career_car_price(int car)
{
	F3DSVehicleDef d;
	catalog_def((unsigned)car < F3DS_CAR_COUNT ? car : 0, &d);
	const float kw = vehicle_peak_power_kw(&d);
	return round_to(1200.0f + kw * 25.0f + kw * kw * 0.035f + (d.inductionType != F3DS_INDUCTION_NONE ? 800.0f : 0.0f), 50);
}

void career_starters(int out[3])
{
	int idx[F3DS_CAR_COUNT];
	for (int i = 0; i < F3DS_CAR_COUNT; ++i)
		idx[i] = i;
	for (int i = 1; i < F3DS_CAR_COUNT; ++i) { /* insertion sort by price, then index */
		const int v = idx[i];
		int j = i - 1;
		while (j >= 0 && career_car_price(idx[j]) > career_car_price(v)) {
			idx[j + 1] = idx[j];
			--j;
		}
		idx[j + 1] = v;
	}
	for (int i = 0; i < 3; ++i)
		out[i] = idx[i];
}

static const int PART_BASE[CAREER_PARTS] = { 300, 350, 600, 450, 800 };
static const int TIRE_PRICE[F3DS_TIRE_COUNT] = { 0, 600, 1200, 2200, 900, 700 };

int career_part_price(int part, int level)
{
	if (part < 0 || part >= CAREER_PARTS || level < 1)
		return 0;
	const double lv = level;
	const double p = PART_BASE[part] * lv * (1.0 + lv / 5.0);
	return p > 1.0e8 ? 100000000 : (int)p;
}

int career_stat_price(int stat, float from, float to)
{
	static const float RATE[CAREER_STATS] = { 10.0f, 0.5f, 1200.0f, 4000.0f };
	if (stat < 0 || stat >= CAREER_STATS || !(to > from))
		return 0;
	const float v = (to - from) * RATE[stat];
	return v > 1.0e8f ? 100000000 : (int)(v + 0.5f);
}

/* An engine is priced from what it delivers; the stock engine of a car that is
 * owned never has to be bought. */
int career_engine_price(int engine)
{
	F3DSEngineInfo e;
	catalog_engine_info((unsigned)engine < F3DS_CAR_COUNT ? engine : 0, &e);
	return round_to(500.0f + e.peakKw * 12.0f + e.peakKw * e.peakKw * 0.02f + (e.boost > 0.0f ? 500.0f : 0.0f), 50);
}

int career_turbo_price(void) { return 2500; }
int career_tire_price(int type) { return (unsigned)type < F3DS_TIRE_COUNT ? TIRE_PRICE[type] : 0; }
int career_paint_price(void) { return 150; }
int career_rim_price(void) { return 120; }

/* ---- life -------------------------------------------------------------- */

void career_add_money(F3DSCareer *c, int amount)
{
	int64_t m = (int64_t)c->d.money + amount;
	c->d.money = m < 0 ? 0 : m > CAREER_MONEY_MAX ? CAREER_MONEY_MAX : (int32_t)m;
}

static void own(F3DSCareer *c, F3DSGarage *g, int car)
{
	c->d.ownedCars |= 1u << car;
	c->d.paintOwned |= 1u << catalog_visual(car)->defaultPaint;
	c->d.rimOwned |= 1u;
	garage_restore_car(g, car); /* restored: stock mechanics and paint */
	const F3DSVehicleDef *d = &g->def[car];
	c->d.tireOwned[car] |= 1u << d->tireType;
	c->d.partLevel[car][0] = d->intakeLevel;
	c->d.partLevel[car][1] = d->exhaustLevel;
	c->d.partLevel[car][2] = d->camshaftLevel;
	c->d.partLevel[car][3] = d->injectorLevel;
	c->d.partLevel[car][4] = d->pistonLevel;
	if (d->inductionType != F3DS_INDUCTION_NONE)
		c->d.turboOwned |= 1u << car;
	c->d.statMax[car][0] = d->torqueBase;
	c->d.statMax[car][1] = d->maxRpm;
	c->d.statMax[car][2] = d->turboBoostBar;
	c->d.statMax[car][3] = d->tireGrip;
	memset(&c->d.damage[car], 0, sizeof(c->d.damage[car]));
	c->d.fuel[car] = 1.0f;
}

void career_new(F3DSCareer *c, F3DSGarage *g, uint32_t seed, int km, int starter)
{
	memset(c, 0, sizeof(*c));
	garage_defaults(g);
	c->active = true;
	c->d.seed = seed;
	c->d.genVersion = WORLD_GEN_VERSION;
	c->d.islandKm = km;
	c->d.money = CAREER_START_MONEY;
	if ((unsigned)starter >= F3DS_CAR_COUNT)
		starter = 0;
	own(c, g, starter);
	g->selected = starter;
}

bool career_owns(const F3DSCareer *c, int car)
{
	return (unsigned)car < F3DS_CAR_COUNT && (c->d.ownedCars >> car & 1u);
}

/* A prize car: owned from now on, restored, for no price. */
void career_grant_car(F3DSCareer *c, F3DSGarage *g, int car)
{
	if ((unsigned)car < F3DS_CAR_COUNT && !career_owns(c, car))
		own(c, g, car);
}

int career_buy_car(F3DSCareer *c, F3DSGarage *g, int car)
{
	if ((unsigned)car >= F3DS_CAR_COUNT || career_owns(c, car))
		return 1;
	const int price = career_car_price(car);
	if (c->d.money < price)
		return 2;
	career_add_money(c, -price);
	own(c, g, car);
	return 0;
}

bool career_owns_engine(const F3DSCareer *c, int engine)
{
	if ((unsigned)engine >= F3DS_CAR_COUNT)
		return false;
	return (c->d.engineOwned >> engine & 1u) || career_owns(c, engine);
}

int career_buy_engine(F3DSCareer *c, int engine)
{
	if ((unsigned)engine >= F3DS_CAR_COUNT || career_owns_engine(c, engine))
		return 1;
	const int price = career_engine_price(engine);
	if (c->d.money < price)
		return 2;
	career_add_money(c, -price);
	c->d.engineOwned |= 1u << engine;
	return 0;
}

bool career_fit_engine(F3DSCareer *c, F3DSGarage *g, int car, int engine)
{
	if (!career_owns(c, car) || !career_owns_engine(c, engine))
		return false;
	garage_set_engine(g, car, engine);
	const F3DSVehicleDef *d = &g->def[car];
	/* The tune belongs to the engine: what was paid for the old one does not
	 * follow, the new one starts from its own stock values. */
	c->d.partLevel[car][0] = d->intakeLevel;
	c->d.partLevel[car][1] = d->exhaustLevel;
	c->d.partLevel[car][2] = d->camshaftLevel;
	c->d.partLevel[car][3] = d->injectorLevel;
	c->d.partLevel[car][4] = d->pistonLevel;
	c->d.statMax[car][0] = d->torqueBase;
	c->d.statMax[car][1] = d->maxRpm;
	c->d.statMax[car][2] = d->turboBoostBar;
	if (d->inductionType != F3DS_INDUCTION_NONE)
		c->d.turboOwned |= 1u << car;
	else
		c->d.turboOwned &= ~(1u << car);
	return true;
}

/* Cost of going from one setup to another, and the ownership it creates. */
static int64_t purchase(const F3DSCareer *c, int car, const F3DSGarage *before, const F3DSGarage *after,
	F3DSCareerData *grant)
{
	const F3DSVehicleDef *b = &before->def[car], *a = &after->def[car];
	const int now[CAREER_PARTS] = { a->intakeLevel, a->exhaustLevel, a->camshaftLevel, a->injectorLevel,
		a->pistonLevel };
	int64_t cost = 0;
	(void)b;
	for (int p = 0; p < CAREER_PARTS; ++p)
		for (int l = c->d.partLevel[car][p] + 1; l <= now[p]; ++l) {
			cost += career_part_price(p, l);
			if (cost > CAREER_MONEY_MAX * 2LL)
				break;
		}
	for (int p = 0; p < CAREER_PARTS; ++p)
		if (now[p] > grant->partLevel[car][p])
			grant->partLevel[car][p] = now[p];
	const float stat[CAREER_STATS] = { a->torqueBase, a->maxRpm, a->turboBoostBar, a->tireGrip };
	for (int k = 0; k < CAREER_STATS; ++k) {
		cost += career_stat_price(k, c->d.statMax[car][k], stat[k]);
		if (stat[k] > grant->statMax[car][k])
			grant->statMax[car][k] = stat[k];
	}
	if (a->inductionType != F3DS_INDUCTION_NONE && !(c->d.turboOwned >> car & 1u)) {
		cost += career_turbo_price();
		grant->turboOwned |= 1u << car;
	}
	if (!(c->d.tireOwned[car] >> a->tireType & 1u)) {
		cost += career_tire_price(a->tireType);
		grant->tireOwned[car] |= 1u << a->tireType;
	}
	/* Chassis kits: the new one paid, the one it replaces resold at half price. */
	for (int k = 0; k < KIT_COUNT; ++k)
		if (before->kit[car][k] != after->kit[car][k])
			cost += kit_swap_cost(k, before->kit[car][k], after->kit[car][k]);
	const int paint = paint_base(after->paint[car]), rim = after->rim[car];
	cost += look_swap_cost(before->paint[car], after->paint[car]);
	if (!(c->d.paintOwned >> paint & 1u)) {
		cost += career_paint_price();
		grant->paintOwned |= 1u << paint;
	}
	if (!(c->d.rimOwned >> rim & 1u)) {
		cost += career_rim_price();
		grant->rimOwned |= 1u << rim;
	}
	return cost;
}

bool career_adjust(F3DSCareer *c, F3DSGarage *g, F3DSWorkshopPage page, int item, int dir, char msg[48])
{
	msg[0] = '\0';
	const int car = g->selected;
	if (!career_owns(c, car))
		return false;
	static F3DSGarage before; /* too large for the 3DS main thread stack */
	before = *g;
	if (!workshop_adjust(g, page, item, dir))
		return false;
	F3DSCareerData grant = c->d;
	const int64_t cost = purchase(c, car, &before, g, &grant);
	if (cost > c->d.money) {
		*g = before;
		snprintf(msg, 48, "Trop cher : %d (il manque %d)", (int)cost, (int)(cost - c->d.money));
		return false;
	}
	if (cost != 0) {
		c->d.ownedCars = grant.ownedCars;
		memcpy(c->d.partLevel, grant.partLevel, sizeof(c->d.partLevel));
		memcpy(c->d.statMax, grant.statMax, sizeof(c->d.statMax));
		c->d.turboOwned = grant.turboOwned;
		memcpy(c->d.tireOwned, grant.tireOwned, sizeof(c->d.tireOwned));
		c->d.paintOwned = grant.paintOwned;
		c->d.rimOwned = grant.rimOwned;
		career_add_money(c, -(int)cost);
		if (cost > 0)
			snprintf(msg, 48, "Acheté : -%d", (int)cost);
		else
			snprintf(msg, 48, "Revendu : +%d", (int)-cost);
	}
	return true;
}

/* ---- damage ------------------------------------------------------------ */

int career_repair_cost(const F3DSVehicleState *s)
{
	float cost = 0.0f;
	const int dents = s->dentCount < 0 ? 0 : s->dentCount > F3DS_DENTS ? F3DS_DENTS : s->dentCount;
	for (int i = 0; i < dents; ++i)
		cost += 120.0f + 900.0f * clampf(s->dent[i].depth, 0.0f, 0.6f);
	for (int i = 0; i < 4; ++i)
		cost += 500.0f * clampf(s->damage[i], 0.0f, 1.0f);
	return round_to(cost, 10);
}

void career_store_damage(F3DSCareer *c, int car, const F3DSVehicleState *s)
{
	if ((unsigned)car >= F3DS_CAR_COUNT)
		return;
	F3DSCareerDamage *d = &c->d.damage[car];
	memset(d, 0, sizeof(*d));
	d->dentCount = s->dentCount < 0 ? 0 : s->dentCount > F3DS_DENTS ? F3DS_DENTS : s->dentCount;
	memcpy(d->dent, s->dent, sizeof(d->dent));
	memcpy(d->corner, s->damage, sizeof(d->corner));
}

void career_apply_damage(const F3DSCareer *c, int car, F3DSVehicleState *s)
{
	if ((unsigned)car >= F3DS_CAR_COUNT)
		return;
	const F3DSCareerDamage *d = &c->d.damage[car];
	s->dentCount = d->dentCount;
	memcpy(s->dent, d->dent, sizeof(s->dent));
	memcpy(s->damage, d->corner, sizeof(s->damage));
}

int career_repair(F3DSCareer *c, int car, F3DSVehicleState *s)
{
	const int cost = career_repair_cost(s);
	if (cost <= 0 && s->dentCount == 0)
		return 1;
	if (cost > c->d.money)
		return 2;
	career_add_money(c, -cost);
	s->dentCount = 0;
	memset(s->dent, 0, sizeof(s->dent));
	memset(s->damage, 0, sizeof(s->damage));
	career_store_damage(c, car, s);
	return 0;
}

/* ---- winnings ---------------------------------------------------------- */

int career_race_reward(int mode, int place, int racers, int level, float lengthM, bool newRecord, bool firstRun)
{
	static const float PLACE[6] = { 1.0f, 0.6f, 0.4f, 0.25f, 0.15f, 0.10f };
	static const float LEVEL[3] = { 0.7f, 1.0f, 1.4f };
	const float base = 200.0f + 220.0f * clampf(lengthM, 0.0f, 40000.0f) / 1000.0f;
	float v;
	if (mode == 0) { /* race */
		const int p = place < 1 ? 0 : place > 6 ? 5 : place - 1;
		const int n = racers < 1 ? 1 : racers > 5 ? 5 : racers;
		v = base * PLACE[p] * LEVEL[level < 0 ? 0 : level > 2 ? 2 : level] * (0.6f + 0.08f * (float)n);
	} else {         /* time trial: a modest sum, more for a better time */
		v = base * 0.35f * (firstRun ? 1.0f : 0.3f);
		if (newRecord)
			v += base * 0.35f;
	}
	return round_to(v, 10);
}

/* ---- abandoned cars ---------------------------------------------------- */

bool career_wreck_known(const F3DSCareer *c, uint32_t key)
{
	for (int i = 0; i < c->d.wreckCount; ++i)
		if (c->d.wreck[i] == key)
			return true;
	return false;
}

F3DSWreckResult career_wreck_found(F3DSCareer *c, F3DSGarage *g, uint32_t key, int car)
{
	F3DSWreckResult r = { false, false, 0, -1 };
	if (career_wreck_known(c, key) || c->d.wreckCount >= CAREER_WRECKS_MAX)
		return r;
	c->d.wreck[c->d.wreckCount++] = key;
	r.isNew = true;
	if (!career_owns(c, car)) {
		own(c, g, car);
		r.gotCar = true;
	} else {
		r.money = round_to((float)career_car_price(car) * 0.08f, 10);
		career_add_money(c, r.money);
	}
	/* Under the bonnet: an engine from another car, chosen by the place of the
	 * wreck, the first one not owned yet from there on. */
	for (int i = 0; i < F3DS_CAR_COUNT; i++) {
		const int e = (int)((key * 2654435761u >> 7) + (uint32_t)i) % F3DS_CAR_COUNT;
		if (!career_owns_engine(c, e)) {
			c->d.engineOwned |= 1u << e;
			r.engine = e;
			break;
		}
	}
	return r;
}

/* ---- the save ---------------------------------------------------------- */

static bool valid(const void *p)
{
	const File *f = p;
	const F3DSCareerData *d = &f->d;
	if (d->genVersion == 0 || d->islandKm < WORLD_KM_MIN || d->islandKm > WORLD_KM_SAVED_MAX ||
	    d->money < 0 || d->money > CAREER_MONEY_MAX || d->wreckCount < 0 || d->wreckCount > CAREER_WRECKS_MAX ||
	    d->ownedCars == 0 || (F3DS_CAR_COUNT < 32 && (d->ownedCars >> F3DS_CAR_COUNT) != 0) || d->races < 0 || d->wins < 0 || (F3DS_CAR_COUNT < 32 && (d->engineOwned >> F3DS_CAR_COUNT) != 0) ||
	    f->selected < 0 || f->selected >= F3DS_CAR_COUNT || !(d->ownedCars >> f->selected & 1u))
		return false;
	for (int i = 0; i < F3DS_CAR_COUNT; ++i) {
		for (int p = 0; p < CAREER_PARTS; ++p)
			if (d->partLevel[i][p] < 0)
				return false;
		for (int k = 0; k < CAREER_STATS; ++k)
			if (!isfinite(d->statMax[i][k]) || d->statMax[i][k] < 0.0f)
				return false;
		if (!isfinite(d->fuel[i]) || d->fuel[i] < 0.0f || d->fuel[i] > 1.0f)
			return false;
		if (d->damage[i].dentCount < 0 || d->damage[i].dentCount > F3DS_DENTS ||
		    d->tireOwned[i] >> F3DS_TIRE_COUNT != 0)
			return false;
	}
	if (d->paintOwned >> F3DS_PAINT_COUNT != 0 || d->rimOwned >> F3DS_RIM_COUNT != 0)
		return false;
	if (d->hasPos && (!isfinite(d->posX) || !isfinite(d->posZ) || !isfinite(d->yaw)))
		return false;
	static F3DSGarage tmp;
	if (!events_valid(&f->ev))
		return false;
	return garage_blob_read(&tmp, f->garage, sizeof(f->garage));
}

bool career_save(const F3DSCareer *c, const F3DSGarage *g, const char *path)
{
	if (garage_blob_size() > CAREER_GARAGE_BYTES)
		return false;
	static File f;
	memset(&f, 0, sizeof(f));
	f.d = c->d;
	f.ev = c->ev;
	memcpy(f.garageKnown, c->garageKnown, sizeof(f.garageKnown));
	f.selected = g->selected;
	if (!garage_blob_write(g, f.garage, sizeof(f.garage)))
		return false;
	return save_write(path, CAREER_MAGIC, CAREER_VERSION, &f, sizeof(f), valid);
}

/* An old save, brought to the present layout; the garage block is the old one. */
static bool read_v1(File *f, const char *path)
{
	static FileV1 o;
	if (!save_read(path, CAREER_MAGIC, 1u, &o, sizeof(o), NULL))
		return false;
	from_v1(&o, f);
	/* Its garage holds sixteen records: widen it to the present block. */
	static F3DSGarage g;
	if (!garage_blob_read_v3(&g, o.garage, sizeof(o.garage)))
		return false;
	return garage_blob_write(&g, f->garage, sizeof(f->garage)) && valid(f);
}

static bool read_v5(File *f, const char *path)
{
	static FileV5 o;
	if (!save_read(path, CAREER_MAGIC, 5u, &o, sizeof(o), NULL))
		return false;
	memset(f, 0, sizeof(*f));
	f->d = o.d;
	f->selected = o.selected;
	memcpy(f->garage, o.garage, sizeof(f->garage));
	f->ev = o.ev;
	return valid(f);
}

static bool read_v4(File *f, const char *path)
{
	static FileV4 o;
	if (!save_read(path, CAREER_MAGIC, 4u, &o, sizeof(o), NULL))
		return false;
	memset(f, 0, sizeof(*f));
	f->d = o.d;
	f->selected = o.selected;
	memcpy(f->garage, o.garage, sizeof(f->garage));
	events_init(&f->ev);
	return valid(f);
}

static bool read_v3(File *f, const char *path)
{
	static FileV3 o;
	if (!save_read(path, CAREER_MAGIC, 3u, &o, sizeof(o), NULL))
		return false;
	from_v3(&o, f);
	return valid(f);
}

static bool read_v2(File *f, const char *path)
{
	static FileV2 o;
	if (!save_read(path, CAREER_MAGIC, 2u, &o, sizeof(o), NULL))
		return false;
	from_v2(&o, f);
	return valid(f);
}

bool career_load(F3DSCareer *c, F3DSGarage *g, const char *path)
{
	static File f;
	if (!save_read(path, CAREER_MAGIC, CAREER_VERSION, &f, sizeof(f), valid) && !read_v5(&f, path) && !read_v4(&f, path) && !read_v3(&f, path) &&
	    !read_v2(&f, path) && !read_v1(&f, path))
		return false;
	static F3DSGarage tmp;
	if (!garage_blob_read(&tmp, f.garage, sizeof(f.garage)))
		return false;
	memset(c, 0, sizeof(*c));
	c->d = f.d;
	c->ev = f.ev;
	memcpy(c->garageKnown, f.garageKnown, sizeof(c->garageKnown));
	c->active = true;
	*g = tmp;
	return true;
}

bool career_exists(const char *path)
{
	static File f;
	return save_read(path, CAREER_MAGIC, CAREER_VERSION, &f, sizeof(f), valid) || read_v5(&f, path) || read_v4(&f, path) || read_v3(&f, path) || read_v2(&f, path) ||
	       read_v1(&f, path);
}

float career_burn(F3DSCareer *c, int car, const F3DSVehicleDef *d, float rpm, float load, float dt)
{
	if ((unsigned)car >= F3DS_CAR_COUNT)
		return 0.0f;
	const float tank = fuel_tank_litres(d);
	float *f = &c->d.fuel[car];
	*f = clampf(*f - fuel_rate(d, rpm, load) * dt / tank, 0.0f, 1.0f);
	return *f;
}

int career_refuel(F3DSCareer *c, int car, const F3DSVehicleDef *d, float dt)
{
	if ((unsigned)car >= F3DS_CAR_COUNT || c->d.fuel[car] >= 1.0f || c->d.money <= 0)
		return 0;
	const float tank = fuel_tank_litres(d);
	float litres = FUEL_PUMP_RATE * dt;
	litres = fminf(litres, (1.0f - c->d.fuel[car]) * tank);
	/* Never pour what cannot be paid. */
	const float afford = ((float)c->d.money - c->owed) / FUEL_PRICE;
	if (afford <= 0.0f)
		return 0;
	litres = fminf(litres, afford);
	c->d.fuel[car] = fminf(c->d.fuel[car] + litres / tank, 1.0f);
	c->owed += litres * FUEL_PRICE;
	const int whole = (int)c->owed;
	if (whole > 0) {
		c->owed -= (float)whole;
		c->d.money -= whole;
	}
	return whole;
}

int career_tow(F3DSCareer *c, int car)
{
	if ((unsigned)car >= F3DS_CAR_COUNT)
		return 0;
	const int fee = c->d.money < CAREER_TOW_FEE ? (c->d.money > 0 ? c->d.money : 0) : CAREER_TOW_FEE;
	c->d.money -= fee;
	if (c->d.fuel[car] < 0.2f)
		c->d.fuel[car] = 0.2f;
	return fee;
}
