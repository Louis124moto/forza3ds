#include "test.h"
#include "career.h"
#include "fuel.h"
#include <stddef.h>
#include "wreck.h"
#include "props.h"
#include "world.h"
#include "save_io.h"
#include "catalog.h"
#include <math.h>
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
	/* Enough for the first intake kit. */
	career_add_money(&cr, 5000);
	/* Free settings: suspension height, brake bias. */
	const int money = cr.d.money;
	CHECK(career_adjust(&cr, &gar, F3DS_PAGE_SUSPENSION, 0, 1, msg) && cr.d.money == money && !msg[0]);
	CHECK(career_adjust(&cr, &gar, F3DS_PAGE_TIRES, 3, 1, msg) && cr.d.money == money);
	/* An engine part costs its price, once. */
	CHECK(career_adjust(&cr, &gar, F3DS_PAGE_ENGINE, E_INTAKE, 1, msg));
	const int intakeCost = career_part_price(0, 1) + career_part_price(0, 2);
	CHECK(gar.def[car].intakeLevel == 2 && cr.d.money == money - intakeCost);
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
	if (gar.def[car].inductionType == F3DS_INDUCTION_NONE) {
		CHECK(career_adjust(&cr, &gar, F3DS_PAGE_ENGINE, E_TURBO, 1, msg));
		CHECK(gar.def[car].inductionType != F3DS_INDUCTION_NONE && cr.d.money < 20000 - career_turbo_price() + 1);
		const int paid = cr.d.money;
		/* Bought once: another induction kind costs nothing more. */
		CHECK(career_adjust(&cr, &gar, F3DS_PAGE_ENGINE, E_TURBO, 1, msg));
		CHECK(gar.def[car].inductionType != F3DS_INDUCTION_NONE);
		CHECK(career_adjust(&cr, &gar, F3DS_PAGE_ENGINE, E_TURBO, -1, msg));
		CHECK(cr.d.money == paid);
	}
	/* Restoring the stock setup keeps what was bought. */
	career_adjust(&cr, &gar, F3DS_PAGE_ENGINE, E_CAM, 1, msg);
	const int level = cr.d.partLevel[car][2];
	CHECK(level == 2);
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
	/* Each new wreck also holds an engine not owned before; none twice. */
	{
		fresh(0);
		int got[F3DS_CAR_COUNT + 2], n = 0;
		bool dup = false;
		for (uint32_t k = 0; k < (uint32_t)F3DS_CAR_COUNT + 2 && k < CAREER_WRECKS_MAX; ++k) {
			const F3DSWreckResult q = career_wreck_found(&cr, &gar, 5000u + k * 977u, 0);
			if (q.engine >= 0) {
				for (int i = 0; i < n; i++)
					dup |= got[i] == q.engine;
				got[n++] = q.engine;
				CHECK(career_owns_engine(&cr, q.engine));
			}
		}
		CHECK(n > 5 && !dup);
		/* Once every engine is owned a wreck holds none. */
		cr.d.engineOwned = 0xFFFFFFFFu;
		CHECK(career_wreck_found(&cr, &gar, 99999u, 0).engine == -1);
		fresh(0);
	}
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
	CHECK(g2.selected == gar.selected && g2.def[2].intakeLevel == 5 && g2.paint[2] == 7);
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

/* Engines as parts: any engine in any car. */
static void test_engine_swap(const char *dir)
{
	/* Every pairing is a valid vehicle, and the engine decides the character. */
	int bad = 0;
	for (int c = 0; c < F3DS_CAR_COUNT; ++c)
		for (int e = 0; e < F3DS_CAR_COUNT; ++e) {
			F3DSVehicleDef d, stock, donor;
			catalog_def_engine(c, e, &d);
			catalog_def(c, &stock);
			catalog_def(e, &donor);
			if (!vehicle_def_valid(&d) || d.engineType != donor.engineType || d.maxRpm != donor.maxRpm ||
			    d.cylinders != donor.cylinders || d.wheelBase != stock.wheelBase)
				++bad;
			if (c == e && memcmp(&d, &stock, sizeof(d)) != 0)
				++bad;
		}
	CHECK(bad == 0);
	/* A heavy engine makes the car heavier and moves the weight. */
	int heavy = 0, light = 0;
	for (int e = 0; e < F3DS_CAR_COUNT; ++e) {
		F3DSEngineInfo i, j;
		catalog_engine_info(e, &i);
		catalog_engine_info(light, &j);
		if (i.mass < j.mass) light = e;
		catalog_engine_info(heavy, &j);
		if (i.mass > j.mass) heavy = e;
	}
	int target = 0;
	while (target == heavy || target == light)
		++target;
	F3DSVehicleDef a, b, st;
	catalog_def(target, &st);
	catalog_def_engine(target, light, &a);
	catalog_def_engine(target, heavy, &b);
	CHECK(b.mass > a.mass);
	CHECK(a.weightFront > 0.2f && a.weightFront < 0.8f && b.weightFront > 0.2f && b.weightFront < 0.8f);
	char lab[40];
	catalog_engine_label(3, lab, sizeof(lab));
	CHECK(lab[0] != '\0');

	/* Garage: mounting keeps the brakes and tyres, restoring brings the stock engine back. */
	static F3DSGarage g;
	garage_defaults(&g);
	CHECK(g.engine[4] == 4);
	g.def[4].brakeForce *= 1.25f;
	const float brake = g.def[4].brakeForce;
	garage_set_engine(&g, 4, 9);
	CHECK(g.engine[4] == 9 && g.def[4].brakeForce == brake);
	garage_restore_car(&g, 4);
	CHECK(g.engine[4] == 4);

	/* Career: an engine is bought once, then mounted at will; the stock engine of an owned car is free. */
	int s[3];
	career_starters(s);
	fresh(s[0]);
	const int other = s[0] == 7 ? 8 : 7;
	CHECK(career_owns_engine(&cr, s[0]) && !career_owns_engine(&cr, other));
	CHECK(!career_fit_engine(&cr, &gar, s[0], other));
	const int price = career_engine_price(other);
	CHECK(price >= 500 && price % 50 == 0);
	cr.d.money = price - 1;
	CHECK(career_buy_engine(&cr, other) == 2 && !career_owns_engine(&cr, other) && cr.d.money == price - 1);
	cr.d.money = price + 10;
	CHECK(career_buy_engine(&cr, other) == 0 && cr.d.money == 10 && career_owns_engine(&cr, other));
	CHECK(career_buy_engine(&cr, other) == 1 && career_buy_engine(&cr, s[0]) == 1);
	CHECK(career_fit_engine(&cr, &gar, s[0], other) && gar.engine[s[0]] == other);
	CHECK(career_fit_engine(&cr, &gar, s[0], s[0]) && gar.engine[s[0]] == s[0]);
	CHECK(career_fit_engine(&cr, &gar, s[0], other));
	CHECK(!career_fit_engine(&cr, &gar, s[0] == 0 ? 1 : 0, other)); /* a car not owned */
	CHECK(career_engine_price(-1) == career_engine_price(0) && career_owns_engine(&cr, -3) == false);
	/* The tune restarts from the fitted engine. */
	CHECK(cr.d.statMax[s[0]][1] == gar.def[s[0]].maxRpm);

	/* It all survives a save, in the garage block too. */
	char path[300];
	snprintf(path, sizeof(path), "%s/career_engine.bin", dir);
	CHECK(career_save(&cr, &gar, path));
	static F3DSCareer r;
	static F3DSGarage g2;
	CHECK(career_load(&r, &g2, path));
	CHECK(r.d.engineOwned == cr.d.engineOwned && g2.engine[s[0]] == other);
	CHECK(g2.def[s[0]].engineType == gar.def[s[0]].engineType && g2.def[s[0]].mass == gar.def[s[0]].mass);

	/* A version 2 save (no engines) opens, with every car on its own engine. */
	{
		const size_t head = offsetof(F3DSCareerData, engineOwned);
		static uint8_t buf[sizeof(F3DSCareerData) + 4 + CAREER_GARAGE_BYTES];
		memset(buf, 0, sizeof(buf));
		static F3DSCareer old;
		static F3DSGarage og;
		career_new(&old, &og, 99u, 6, s[0]);
		memcpy(buf, &old.d, head);
		const int32_t sel = og.selected;
		memcpy(buf + head, &sel, 4);
		CHECK(garage_blob_write(&og, buf + head + 4, CAREER_GARAGE_BYTES));
		snprintf(path, sizeof(path), "%s/career_v2.bin", dir);
		CHECK(save_write(path, 0x41433346u, 2u, buf, head + 4 + CAREER_GARAGE_BYTES, NULL));
		static F3DSCareer lo;
		static F3DSGarage lg;
		CHECK(career_exists(path) && career_load(&lo, &lg, path));
		CHECK(lo.d.seed == 99u && lo.d.engineOwned == 0 && lg.selected == og.selected);
		for (int i = 0; i < F3DS_CAR_COUNT; ++i)
			CHECK(lg.engine[i] == i && lo.d.fuel[i] == 1.0f);
		/* A version 3 save (engines, no fuel) opens with full tanks. */
		const size_t head3 = offsetof(F3DSCareerData, fuel);
		memcpy(buf, &old.d, head3);
		old.d.engineOwned = 0x55u;
		memcpy(buf, &old.d, head3);
		memcpy(buf + head3, &sel, 4);
		CHECK(garage_blob_write(&og, buf + head3 + 4, CAREER_GARAGE_BYTES));
		snprintf(path, sizeof(path), "%s/career_v3.bin", dir);
		CHECK(save_write(path, 0x41433346u, 3u, buf, head3 + 4 + CAREER_GARAGE_BYTES, NULL));
		CHECK(career_exists(path) && career_load(&lo, &lg, path));
		CHECK(lo.d.engineOwned == 0x55u && lo.d.fuel[3] == 1.0f && lg.selected == og.selected);
	}
}

static void test_fuel(const char *dir)
{
	int s[3];
	career_starters(s);
	fresh(s[0]);
	F3DSVehicleDef d = gar.def[s[0]];
	/* Tanks: sensible sizes, bigger for stronger cars. */
	float lo = 1e9f, hi = 0.0f;
	for (int car = 0; car < F3DS_CAR_COUNT; car++) {
		F3DSVehicleDef x;
		catalog_def(car, &x);
		const float t = fuel_tank_litres(&x);
		CHECK(t >= 40.0f && t <= 85.0f);
		lo = fminf(lo, t);
		hi = fmaxf(hi, t);
		/* More throttle burns more; idle burns a little; a stopped car does not blow up. */
		const float idle = fuel_rate(&x, x.idleRpm, 0.0f);
		const float cruise = fuel_rate(&x, x.maxRpm * 0.4f, 0.3f);
		const float full = fuel_rate(&x, x.maxRpm * 0.8f, 1.0f);
		CHECK(idle > 0.0f && cruise > idle && full > cruise);
		CHECK(fuel_rate(&x, 0.0f, 0.0f) >= 0.0f && fuel_rate(&x, -50.0f, 5.0f) >= 0.0f);
		/* A tank lasts between a quarter and a few hours of driving. */
		const float secs = t / cruise;
		CHECKF(secs > 900.0f && secs < 40000.0f, "car %d: %.0f s at cruise", car, secs);
		CHECKF(t / full > 240.0f, "car %d: %.0f s flat out", car, t / full);
	}
	CHECK(hi > lo + 10.0f);
	/* Burning and pumping. */
	CHECK(cr.d.fuel[s[0]] == 1.0f);
	const float tank = fuel_tank_litres(&d);
	float left = 1.0f;
	for (int i = 0; i < 600; i++)
		left = career_burn(&cr, s[0], &d, d.maxRpm * 0.7f, 0.9f, 1.0f);
	CHECK(left < 1.0f && left >= 0.0f && left == cr.d.fuel[s[0]]);
	const float hole = 1.0f - left;
	cr.d.money = 100000;
	int paid = 0;
	float t = 0.0f;
	while (cr.d.fuel[s[0]] < 1.0f && t < 60.0f) {
		paid += career_refuel(&cr, s[0], &d, 1.0f / 30.0f);
		t += 1.0f / 30.0f;
	}
	CHECK(cr.d.fuel[s[0]] == 1.0f && 100000 - cr.d.money == paid);
	CHECK(fabsf((float)paid - hole * tank * FUEL_PRICE) < 3.0f);
	CHECK(fabsf(t - hole * tank / FUEL_PUMP_RATE) < 0.2f);
	CHECK(career_refuel(&cr, s[0], &d, 1.0f) == 0); /* full */
	/* Without money nothing is poured, with a little only that much. */
	cr.d.fuel[s[0]] = 0.0f;
	cr.d.money = 0;
	CHECK(career_refuel(&cr, s[0], &d, 1.0f) == 0 && cr.d.fuel[s[0]] == 0.0f);
	cr.d.money = 20;
	for (int i = 0; i < 300; i++)
		career_refuel(&cr, s[0], &d, 1.0f / 30.0f);
	CHECK(cr.d.money >= 0 && cr.d.money <= 1 && cr.d.fuel[s[0]] > 0.05f && cr.d.fuel[s[0]] < 0.2f);
	/* The tow truck. */
	cr.d.fuel[s[0]] = 0.0f;
	cr.d.money = 1000;
	CHECK(career_tow(&cr, s[0]) == CAREER_TOW_FEE && cr.d.money == 1000 - CAREER_TOW_FEE && cr.d.fuel[s[0]] >= 0.2f);
	cr.d.money = 90;
	CHECK(career_tow(&cr, s[0]) == 90 && cr.d.money == 0);
	/* Another car has its own tank, and a new one comes full. */
	cr.d.fuel[s[0]] = 0.3f;
	const int other = s[0] == 7 ? 8 : 7;
	cr.d.money = 1000000;
	CHECK(career_buy_car(&cr, &gar, other) == 0 && cr.d.fuel[other] == 1.0f && cr.d.fuel[s[0]] == 0.3f);
	/* Saved and read back; an out-of-range level is refused. */
	char path[300];
	snprintf(path, sizeof(path), "%s/career_fuel.bin", dir);
	CHECK(career_save(&cr, &gar, path));
	static F3DSCareer r;
	static F3DSGarage g2;
	CHECK(career_load(&r, &g2, path) && r.d.fuel[s[0]] == 0.3f && r.d.fuel[other] == 1.0f && r.owed == 0.0f);
	cr.d.fuel[2] = 1.5f;
	CHECK(career_save(&cr, &gar, path) == false || career_load(&r, &g2, path) == false);
}

void test_career(const char *dir)
{
	test_engine_swap(dir);
	test_prices();
	test_new_and_buy();
	test_adjust();
	test_turbo_and_restore();
	test_damage();
	test_rewards();
	test_wrecks();
	test_fuel(dir);
	test_save(dir);
}

/* Garages: one beside the road of each town and village, on free flat ground. */
static void test_garages(void)
{
	static const uint32_t seeds[4] = { 31337u, 7u, 2027u, 99u };
	static F3DSWorld w;
	static F3DSSector sec;
	for (int si = 0; si < 4; ++si) {
		CHECK(world_generate(&w, seeds[si], seeds[si], 4, NULL, NULL));
		w.wrecks = 1;
		const int n = world_find_garages(&w);
		int towns = 0;
		for (int i = 0; i < w.siteCount; ++i)
			towns += w.sites[i].kind == F3DS_SITE_CITY || w.sites[i].kind == F3DS_SITE_VILLAGE;
		CHECKF(n >= 1 && n <= WORLD_SITE_MAX, "seed %u: %d garages", seeds[si], n);
		CHECKF(n * 2 >= towns, "seed %u: %d garages for %d towns", seeds[si], n, towns);
		for (int i = 0; i < n; ++i) {
			const F3DSGarageSpot *g = &w.garage[i];
			CHECK(world_water_level(&w, g->x, g->z) == WORLD_DRY && world_water_level(&w, g->doorX, g->doorZ) == WORLD_DRY);
			CHECK(fabsf(world_terrain_height(&w, g->doorX, g->doorZ) - g->y) < 1.3f);
			/* The forecourt is on the road side of the building, a short way from the road. */
			F3DSRoadHit hit;
			CHECK(world_road_nearest(&w, g->doorX, g->doorZ, 30.0f, &hit) && hit.distance - hit.half < 9.0f);
			CHECK(hypotf(g->doorX - g->x, g->doorZ - g->z) > GARAGE_HZ);
			/* Nothing else stands where it does. */
			for (int b = 0; b < w.buildingCount; ++b) {
				const F3DSBuilding *bd = &w.buildings[b];
				if (bd->kind == F3DS_BUILD_TORII || fabsf(bd->x - g->x) > 60.0f || fabsf(bd->z - g->z) > 60.0f)
					continue;
				CHECK(hypotf(bd->x - g->x, bd->z - g->z) > GARAGE_HX + 2.0f);
			}
			/* It is among the props of its sector, as an obstacle, and no plant grows in it. */
			const int sx = (int)floorf((g->x + w.half) / WORLD_SECTOR), sz = (int)floorf((g->z + w.half) / WORLD_SECTOR);
			props_build(&w, sx, sz, &sec);
			int found = 0;
			for (int k = 0; k < sec.propCount; ++k)
				if (sec.props[k].kind == F3DS_PROP_GARAGE && sec.props[k].variant == i) {
					++found;
					F3DSCollider c;
					CHECK(props_collider(&sec.props[k], &c) && c.shape == F3DS_COLLIDER_BOX && c.hx == GARAGE_HX);
				}
			CHECK(found == 1);
			int plants = 0;
			const int gi = (int)floorf((g->x + w.half) / PLANT_STEP), gj = (int)floorf((g->z + w.half) / PLANT_STEP);
			for (int dj = -3; dj <= 3; ++dj)
				for (int di = -3; di <= 3; ++di) {
					F3DSProp p;
					if (props_plant(&w, gi + di, gj + dj, &p) && world_garage_covers(&w, p.x, p.z, 0.0f))
						++plants;
				}
			CHECK(plants == 0);
		}
		/* Petrol stations: beside the garages, clear of them, level and dry, and the same each time. */
		const int ns = world_find_stations(&w);
		CHECKF(ns >= 1 && ns <= n, "seed %u: %d stations for %d garages", seeds[si], ns, n);
		for (int i = 0; i < ns; ++i) {
			const F3DSGarageSpot *t = &w.station[i];
			CHECK(world_water_level(&w, t->x, t->z) == WORLD_DRY && world_water_level(&w, t->doorX, t->doorZ) == WORLD_DRY);
			CHECK(fabsf(world_terrain_height(&w, t->doorX, t->doorZ) - t->y) < 1.3f);
			F3DSRoadHit hit;
			CHECK(world_road_nearest(&w, t->doorX, t->doorZ, 30.0f, &hit) && hit.distance - hit.half < 9.0f);
			for (int g = 0; g < n; ++g)
				CHECK(hypotf(t->x - w.garage[g].x, t->z - w.garage[g].z) >= 34.0f &&
				      hypotf(t->doorX - w.garage[g].doorX, t->doorZ - w.garage[g].doorZ) >= 34.0f);
			CHECK(world_garage_covers(&w, t->x, t->z, 0.0f));
			const int sx = (int)floorf((t->x + w.half) / WORLD_SECTOR), sz = (int)floorf((t->z + w.half) / WORLD_SECTOR);
			props_build(&w, sx, sz, &sec);
			int found = 0;
			for (int k = 0; k < sec.propCount; ++k)
				if (sec.props[k].kind == F3DS_PROP_STATION && sec.props[k].variant == i) {
					++found;
					F3DSCollider c;
					CHECK(props_collider(&sec.props[k], &c) && c.shape == F3DS_COLLIDER_BOX && c.hx == STATION_HX);
				}
			CHECK(found == 1);
		}
		static F3DSGarageSpot stationsFirst[WORLD_SITE_MAX];
		memcpy(stationsFirst, w.station, sizeof(stationsFirst[0]) * (size_t)ns);
		CHECK(world_find_stations(&w) == ns && !memcmp(stationsFirst, w.station, sizeof(stationsFirst[0]) * (size_t)ns));
		/* Without a career there are none; the same island gives the same places. */
		static F3DSGarageSpot first[WORLD_SITE_MAX];
		memcpy(first, w.garage, sizeof(first[0]) * (size_t)n);
		CHECK(world_find_garages(&w) == n && !memcmp(first, w.garage, sizeof(first[0]) * (size_t)n));
		w.wrecks = 0;
		w.garageCount = 0;
		for (int sz = 0; sz < w.sectors; ++sz)
			for (int sx = 0; sx < w.sectors; ++sx) {
				props_build(&w, sx, sz, &sec);
				for (int k = 0; k < sec.propCount; ++k)
					CHECK(sec.props[k].kind != F3DS_PROP_GARAGE && sec.props[k].kind != F3DS_PROP_STATION);
			}
		world_free(&w);
	}
}

/* Abandoned cars: spread over the island, fitting the biome. */
void test_wreck_placement(void)
{
	test_garages();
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
	CHECKF(found > sectors / 10 && found < sectors / 2, "%d wrecks in %d sectors", found, sectors);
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
