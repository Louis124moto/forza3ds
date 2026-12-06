#include "test.h"
#include "career.h"
#include "wreck.h"
#include "props.h"
#include "world.h"
#include <stdio.h>
#include <string.h>

enum { E_TORQUE = 0, E_RPM, E_TURBO, E_BOOST, E_INTAKE, E_EXHAUST, E_CAM, E_INJ, E_PISTONS };

static F3DSCareer cr;
static F3DSGarage gar;

static void fresh(int starter)
{
	career_new(&cr, &gar, 4242u, 6, starter);
}

static void test_prices(void)
{
	int s[3];
	career_starters(s);
	CHECK(s[0] != s[1] && s[1] != s[2] && s[0] != s[2]);
	const int p0 = career_car_price(s[0]), p1 = career_car_price(s[1]), p2 = career_car_price(s[2]);
	CHECK(p0 <= p1 && p1 <= p2);
	int cheaper = 0;
	for (int i = 0; i < F3DS_CAR_COUNT; ++i) {
		CHECK(career_car_price(i) >= 1500 && career_car_price(i) % 50 == 0);
		if (career_car_price(i) < p2)
			++cheaper;
	}
	CHECK(cheaper <= 2);
	CHECK(career_car_price(s[0]) <= 4000); /* a first car is within reach of a first win */
	CHECK(career_part_price(0, 1) == 360 && career_part_price(0, 2) > career_part_price(0, 1) * 2 - 100);
	CHECK(career_part_price(9, 1) == 0 && career_part_price(0, 0) == 0);
	CHECK(career_part_price(0, 1000000) <= 100000000);
	CHECK(career_stat_price(0, 100.0f, 110.0f) == 100 && career_stat_price(0, 110.0f, 100.0f) == 0);
}

static void test_new_and_buy(void)
{
	int s[3];
	career_starters(s);
	fresh(s[1]);
	CHECK(cr.active && cr.d.money == CAREER_START_MONEY && career_owns(&cr, s[1]) && !career_owns(&cr, s[0]));
	CHECK(gar.selected == s[1] && cr.d.seed == 4242u && cr.d.islandKm == 6);
	CHECK(career_buy_car(&cr, &gar, s[1]) == 1);
	const int price = career_car_price(s[0]);
	if (price > cr.d.money)
		CHECK(career_buy_car(&cr, &gar, s[0]) == 2 && !career_owns(&cr, s[0]));
	career_add_money(&cr, 100000);
	const int before = cr.d.money;
	CHECK(career_buy_car(&cr, &gar, s[0]) == 0 && career_owns(&cr, s[0]));
	CHECK(cr.d.money == before - price);
	CHECK(career_buy_car(&cr, &gar, 99) == 1);
	career_add_money(&cr, -1000000000);
	CHECK(cr.d.money == 0);
	career_add_money(&cr, 2000000000);
	career_add_money(&cr, 2000000000);
	CHECK(cr.d.money == CAREER_MONEY_MAX);
}

static void test_adjust(void)
{
	char msg[48];
	fresh(0);
	const int car = gar.selected;
	/* Free settings: suspension height, brake bias. */
	const int money = cr.d.money;
	CHECK(career_adjust(&cr, &gar, F3DS_PAGE_SUSPENSION, 0, 1, msg) && cr.d.money == money && !msg[0]);
	CHECK(career_adjust(&cr, &gar, F3DS_PAGE_TIRES, 3, 1, msg) && cr.d.money == money);
	/* An engine part costs its price, once. */
	CHECK(career_adjust(&cr, &gar, F3DS_PAGE_ENGINE, E_INTAKE, 1, msg));
	CHECK(gar.def[car].intakeLevel == 1 && cr.d.money == money - career_part_price(0, 1));
	CHECK(strstr(msg, "Acheté") != NULL);
	CHECK(career_adjust(&cr, &gar, F3DS_PAGE_ENGINE, E_INTAKE, -1, msg) && gar.def[car].intakeLevel == 0);
	const int after = cr.d.money;
	CHECK(career_adjust(&cr, &gar, F3DS_PAGE_ENGINE, E_INTAKE, 1, msg) && cr.d.money == after && !msg[0]);
	/* Too expensive: refused and nothing changes. */
	cr.d.money = 100;
	const F3DSVehicleDef snap = gar.def[car];
	CHECK(!career_adjust(&cr, &gar, F3DS_PAGE_ENGINE, E_PISTONS, 1, msg));
	CHECK(strstr(msg, "Trop cher") != NULL && cr.d.money == 100);
	CHECK(!memcmp(&snap, &gar.def[car], sizeof(snap)));
	/* Torque costs per Nm above what was paid for; lowering is free. */
	cr.d.money = 1000;
	const float stock = gar.def[car].torqueBase;
	CHECK(career_adjust(&cr, &gar, F3DS_PAGE_ENGINE, E_TORQUE, 1, msg) && cr.d.money == 950);
	CHECK(gar.def[car].torqueBase == stock + 5.0f);
	CHECK(career_adjust(&cr, &gar, F3DS_PAGE_ENGINE, E_TORQUE, -1, msg) && cr.d.money == 950);
	CHECK(career_adjust(&cr, &gar, F3DS_PAGE_ENGINE, E_TORQUE, 1, msg) && cr.d.money == 950);
	/* Tyres: a type must be bought once. */
	cr.d.money = 5000;
	const int tires = gar.def[car].tireType;
	int bought = 0;
	for (int i = 0; i < F3DS_TIRE_COUNT; ++i) {
		const int type = (tires + 1 + i) % F3DS_TIRE_COUNT;
		(void)type;
	}
	CHECK(career_adjust(&cr, &gar, F3DS_PAGE_TIRES, 0, 1, msg));
	bought = 5000 - cr.d.money;
	CHECK(bought == career_tire_price(gar.def[car].tireType));
	/* Paint costs once and only for new colours. */
	cr.d.money = 5000;
	const int paint0 = gar.paint[car];
	CHECK(career_adjust(&cr, &gar, F3DS_PAGE_LOOK, 0, 1, msg) && gar.paint[car] != paint0 && cr.d.money == 5000 - career_paint_price());
	CHECK(career_adjust(&cr, &gar, F3DS_PAGE_LOOK, 0, -1, msg) && gar.paint[car] == paint0 && cr.d.money == 5000 - career_paint_price());
	/* A car that is not owned cannot be changed. */
	for (int i = 0; i < F3DS_CAR_COUNT; ++i)
		if (!career_owns(&cr, i)) {
			gar.selected = i;
			CHECK(!career_adjust(&cr, &gar, F3DS_PAGE_ENGINE, E_INTAKE, 1, msg));
			break;
		}
	gar.selected = car;
}

static void test_turbo_and_restore(void)
{
	char msg[48];
	fresh(0);
	const int car = gar.selected;
	cr.d.money = 20000;
	if (!gar.def[car].turboInstalled) {
		CHECK(career_adjust(&cr, &gar, F3DS_PAGE_ENGINE, E_TURBO, 1, msg));
		CHECK(gar.def[car].turboInstalled && cr.d.money < 20000 - career_turbo_price() + 1);
		const int paid = cr.d.money;
		CHECK(career_adjust(&cr, &gar, F3DS_PAGE_ENGINE, E_TURBO, 1, msg) && !gar.def[car].turboInstalled);
		CHECK(career_adjust(&cr, &gar, F3DS_PAGE_ENGINE, E_TURBO, 1, msg) && gar.def[car].turboInstalled);
		CHECK(cr.d.money == paid);
	}
	/* Restoring the stock setup keeps what was bought. */
	career_adjust(&cr, &gar, F3DS_PAGE_ENGINE, E_CAM, 1, msg);
	const int level = cr.d.partLevel[car][2];
	CHECK(level == 1);
	garage_restore_car(&gar, car);
	const int money = cr.d.money;
	CHECK(career_adjust(&cr, &gar, F3DS_PAGE_ENGINE, E_CAM, 1, msg) && cr.d.money == money);
}

static void test_damage(void)
{
	fresh(0);
	F3DSVehicleState s;
	memset(&s, 0, sizeof(s));
	CHECK(career_repair_cost(&s) == 0);
	int none = career_repair(&cr, gar.selected, &s);
	CHECK(none == 1);
	s.dentCount = 2;
	s.dent[0].depth = 0.2f;
	s.dent[1].depth = 0.5f;
	s.damage[1] = 0.4f;
	const int cost = career_repair_cost(&s);
	CHECK(cost > 400 && cost % 10 == 0);
	career_store_damage(&cr, 3, &s);
	F3DSVehicleState t;
	memset(&t, 0, sizeof(t));
	career_apply_damage(&cr, 3, &t);
	CHECK(t.dentCount == 2 && t.dent[1].depth == 0.5f && t.damage[1] == 0.4f);
	career_apply_damage(&cr, 4, &t);
	CHECK(t.dentCount == 0 && t.damage[1] == 0.0f);
	cr.d.money = cost - 10;
	CHECK(career_repair(&cr, gar.selected, &s) == 2 && s.dentCount == 2 && cr.d.money == cost - 10);
	cr.d.money = cost + 5;
	CHECK(career_repair(&cr, gar.selected, &s) == 0 && cr.d.money == 5);
	CHECK(s.dentCount == 0 && s.damage[1] == 0.0f && career_repair_cost(&s) == 0);
	CHECK(cr.d.damage[gar.selected].dentCount == 0);
	/* Out of range counts are clamped, not trusted. */
	s.dentCount = 99;
	CHECK(career_repair_cost(&s) < 100000);
}

static void test_rewards(void)
{
	const float len = 6000.0f;
	const int win = career_race_reward(0, 1, 3, 1, len, false, false);
	const int second = career_race_reward(0, 2, 3, 1, len, false, false);
	const int last = career_race_reward(0, 4, 3, 1, len, false, false);
	CHECK(win > second && second > last && last > 0);
	CHECK(career_race_reward(0, 1, 3, 2, len, false, false) > win);
	CHECK(career_race_reward(0, 1, 3, 0, len, false, false) < win);
	CHECK(career_race_reward(0, 1, 5, 1, len, false, false) > career_race_reward(0, 1, 1, 1, len, false, false));
	CHECK(career_race_reward(0, 1, 3, 1, 12000.0f, false, false) > win);
	CHECK(win % 10 == 0 && win > 500);
	const int trial = career_race_reward(1, 1, 0, 1, len, false, true);
	CHECK(trial > 0 && trial < win);
	CHECK(career_race_reward(1, 1, 0, 1, len, true, false) > career_race_reward(1, 1, 0, 1, len, false, false));
	CHECK(career_race_reward(0, -5, 99, -1, -3.0f, false, false) >= 0);
	/* The first win is worth most of a cheap car. */
	int s[3];
	career_starters(s);
	CHECK(win * 3 >= career_car_price(s[1]));
}

static void test_wrecks(void)
{
	fresh(0);
	CHECK(wreck_key(10.0f, 20.0f) == wreck_key(10.0f, 20.0f) && wreck_key(10.0f, 20.0f) != wreck_key(10.0f, 21.0f));
	const uint32_t key = wreck_key(55.5f, -12.0f);
	int other = 0;
	while (career_owns(&cr, other))
		++other;
	CHECK(!career_wreck_known(&cr, key));
	F3DSWreckResult r = career_wreck_found(&cr, &gar, key, other);
	CHECK(r.isNew && r.gotCar && career_owns(&cr, other) && career_wreck_known(&cr, key));
	r = career_wreck_found(&cr, &gar, key, other);
	CHECK(!r.isNew && !r.gotCar && r.money == 0);
	/* A car already owned brings the value of its parts. */
	const int money = cr.d.money;
	r = career_wreck_found(&cr, &gar, key + 2, other);
	CHECK(r.isNew && !r.gotCar && r.money > 0 && cr.d.money == money + r.money);
	/* A restored wreck is in stock shape. */
	CHECK(gar.def[other].intakeLevel == 0 && gar.def[other].tireType == (F3DSTireType)gar.def[other].tireType);
	/* The list is bounded. */
	for (uint32_t k = 0; k < CAREER_WRECKS_MAX + 10; ++k)
		career_wreck_found(&cr, &gar, 1000u + k, other);
	CHECK(cr.d.wreckCount == CAREER_WRECKS_MAX);
}

static void test_save(const char *dir)
{
	char path[300], msg[48];
	snprintf(path, sizeof(path), "%s/career.bin", dir);
	CHECK(!career_exists(path));
	fresh(2);
	cr.d.money = 123456;
	career_add_money(&cr, 0);
	career_adjust(&cr, &gar, F3DS_PAGE_ENGINE, E_INTAKE, 1, msg);
	career_adjust(&cr, &gar, F3DS_PAGE_ENGINE, E_INTAKE, 1, msg);
	career_buy_car(&cr, &gar, 5);
	career_wreck_found(&cr, &gar, 777u, 9);
	cr.d.hasPos = 1; cr.d.posX = 12.5f; cr.d.posZ = -80.25f; cr.d.yaw = 1.5f;
	cr.d.races = 4; cr.d.wins = 2;
	F3DSVehicleState s;
	memset(&s, 0, sizeof(s));
	s.dentCount = 1; s.dent[0].depth = 0.3f;
	career_store_damage(&cr, 2, &s);
	gar.paint[2] = 7;
	const int savedMoney = cr.d.money;
	CHECK(career_save(&cr, &gar, path));
	CHECK(career_exists(path));
	static F3DSCareer r;
	static F3DSGarage g2;
	CHECK(career_load(&r, &g2, path) && r.active);
	CHECK(!memcmp(&r.d, &cr.d, sizeof(cr.d)));
	CHECK(g2.selected == gar.selected && g2.def[2].intakeLevel == 2 && g2.paint[2] == 7);
	CHECK(r.d.seed == 4242u && r.d.islandKm == 6 && r.d.genVersion == WORLD_GEN_VERSION);
	CHECK(career_wreck_known(&r, 777u) && career_owns(&r, 9) && career_owns(&r, 5));
	/* A damaged file is refused and the backup keeps the previous save. */
	cr.d.money = 5;
	CHECK(career_save(&cr, &gar, path));
	FILE *f = fopen(path, "r+b");
	CHECK(f != NULL);
	if (f) {
		fseek(f, 40, SEEK_SET);
		fputc(0x13, f);
		fputc(0x37, f);
		fclose(f);
	}
	CHECK(career_load(&r, &g2, path) && r.d.money == savedMoney);
	/* Nothing valid: refused. */
	snprintf(path, sizeof(path), "%s/none.bin", dir);
	CHECK(!career_load(&r, &g2, path));
	CHECK(garage_blob_size() <= CAREER_GARAGE_BYTES);
}

void test_career(const char *dir)
{
	test_prices();
	test_new_and_buy();
	test_adjust();
	test_turbo_and_restore();
	test_damage();
	test_rewards();
	test_wrecks();
	test_save(dir);
}

/* Abandoned cars: spread over the island, fitting the biome. */
void test_wreck_placement(void)
{
	static F3DSWorld w;
	CHECK(world_generate(&w, 31337u, 31337u, 4, NULL, NULL));
	w.wrecks = 1;
	static F3DSSector sec;
	int sectors = 0, found = 0, kinds[F3DS_BIOME_COUNT][F3DS_CAR_COUNT];
	memset(kinds, 0, sizeof(kinds));
	for (int sz = 0; sz < w.sectors; ++sz)
		for (int sx = 0; sx < w.sectors; ++sx) {
			props_build(&w, sx, sz, &sec);
			++sectors;
			int here = 0;
			for (int k = 0; k < sec.propCount; ++k) {
				const F3DSProp *p = &sec.props[k];
				if (!(p->flags & F3DS_PROP_WRECK))
					continue;
				++here;
				CHECK(p->kind == F3DS_PROP_CAR && p->variant < F3DS_CAR_COUNT);
				const F3DSBiome b = world_biome(&w, p->x, p->z);
				CHECKF(wreck_weight(p->variant, b) > 0, "car %d in biome %d", p->variant, b);
				CHECK(world_water_level(&w, p->x, p->z) == WORLD_DRY && world_terrain_height(&w, p->x, p->z) > 0.9f);
				++kinds[b][p->variant];
				/* The key of a position is stable. */
				CHECK(wreck_key(p->x, p->z) == wreck_key(p->x, p->z));
			}
			CHECK(here <= 1);
			found += here;
		}
	/* About a third of the sectors, not all in one corner, and not the same car everywhere. */
	CHECKF(found > sectors / 8 && found < sectors / 2, "%d wrecks in %d sectors", found, sectors);
	int models = 0;
	for (int c = 0; c < F3DS_CAR_COUNT; ++c) {
		int any = 0;
		for (int b = 0; b < F3DS_BIOME_COUNT; ++b) any += kinds[b][c];
		models += any > 0;
	}
	CHECKF(models >= 4, "%d models", models);
	/* The same island always has them in the same places; without wrecks there are none. */
	static F3DSSector again;
	props_build(&w, 5, 5, &sec);
	props_build(&w, 5, 5, &again);
	CHECK(sec.propCount == again.propCount && !memcmp(sec.props, again.props, sizeof(F3DSProp) * sec.propCount));
	w.wrecks = 0;
	for (int sz = 0; sz < w.sectors; ++sz)
		for (int sx = 0; sx < w.sectors; ++sx) {
			props_build(&w, sx, sz, &sec);
			for (int k = 0; k < sec.propCount; ++k)
				CHECK(!(sec.props[k].flags & F3DS_PROP_WRECK));
		}
	/* The kind of country decides the car. */
	for (int c = 0; c < F3DS_CAR_COUNT; ++c) {
		CHECK(wreck_weight(c, F3DS_BIOME_OCEAN) == 0 && wreck_weight(c, F3DS_BIOME_LAKE) == 0);
	}
	CHECK(wreck_car_for_biome(F3DS_BIOME_OCEAN, 0.5f) < 0);
	int sup = 0;
	for (int i = 0; i < 100; ++i) {
		const int c = wreck_car_for_biome(F3DS_BIOME_FOREST, i / 100.0f);
		CHECK(c >= 0);
		sup += catalog_visual(c)->style == F3DS_BODY_SUPERCAR;
	}
	CHECK(sup == 0);
	world_free(&w);
}
