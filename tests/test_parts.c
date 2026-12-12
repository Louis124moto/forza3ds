#include "test.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "catalog.h"
#include "engines.h"
#include "garage.h"
#include "parts.h"
#include "kit.h"
#include "career.h"
#include "workshop.h"

static void table(void)
{
	for (int slot = 0; slot < F3DS_SLOT_COUNT; ++slot) {
		const int n = parts_count(slot);
		CHECKF(n >= 2, "slot %d has %d parts", slot, n);
		for (int i = 0; i < n; ++i) {
			const F3DSPart *p = parts_part(slot, i);
			CHECK(p && p->name && p->name[0]);
			CHECK(p->slot == slot);
			for (int j = i + 1; j < n; ++j)
				CHECK(strcmp(p->name, parts_part(slot, j)->name) != 0);
		}
		CHECK(parts_part(slot, -3) == parts_part(slot, 0));
		CHECK(parts_part(slot, n + 9) == parts_part(slot, n - 1));
		CHECK(parts_clamp(slot, -1) == 0 && parts_clamp(slot, 999) == n - 1);
	}
	CHECK(parts_count(F3DS_SLOT_COUNT) == 0 && parts_part(-1, 0) == NULL);
}

static int part_of(int slot, int induction)
{
	for (int i = 0; i < parts_count(slot); ++i)
		if (parts_part(slot, i)->induction == induction)
			return i;
	return -1;
}

static void apply(void)
{
	F3DSVehicleDef d;
	catalog_def(0, &d);
	int16_t parts[F3DS_SLOT_COUNT];
	parts_from_def(&d, parts);
	F3DSVehicleDef e = d;
	parts_apply(&e, parts);
	CHECK(e.intakeLevel == d.intakeLevel && e.inductionType == d.inductionType);
	/* A part sets its field exactly: change and change back, no drift. */
	parts[F3DS_SLOT_INTAKE] = (int16_t)(parts_count(F3DS_SLOT_INTAKE) - 1);
	parts_apply(&e, parts);
	CHECK(e.intakeLevel == 5);
	parts[F3DS_SLOT_INTAKE] = 0;
	parts_apply(&e, parts);
	CHECK(e.intakeLevel == 0);
	/* Anti-lag only takes with a turbo that can keep spinning. */
	parts[F3DS_SLOT_INDUCTION] = (int16_t)part_of(F3DS_SLOT_INDUCTION, F3DS_INDUCTION_NONE);
	parts[F3DS_SLOT_ANTILAG] = 1;
	parts_apply(&e, parts);
	CHECK(e.antiLag == 0);
	parts[F3DS_SLOT_INDUCTION] = (int16_t)part_of(F3DS_SLOT_INDUCTION, F3DS_INDUCTION_TURBO);
	parts_apply(&e, parts);
	CHECK(e.inductionType == F3DS_INDUCTION_TURBO && e.antiLag == 1);
	/* A compressor has no turbine to keep spinning: no anti-lag either. */
	parts[F3DS_SLOT_INDUCTION] = (int16_t)part_of(F3DS_SLOT_INDUCTION, F3DS_INDUCTION_SUPERCHARGER);
	parts_apply(&e, parts);
	CHECK(e.antiLag == 0);
	/* The factory's own setup is found again from a definition. */
	F3DSVehicleDef factory;
	catalog_def(1, &factory); /* a turbo car */
	CHECK(factory.inductionType == F3DS_INDUCTION_TURBO);
	parts_from_def(&factory, parts);
	CHECK(parts_part(F3DS_SLOT_INDUCTION, parts[F3DS_SLOT_INDUCTION])->induction == F3DS_INDUCTION_TURBO);
	/* Nothing is forced on an electric car. */
	F3DSVehicleDef ev;
	catalog_def(10, &ev);
	CHECK(engine_is_electric(ev.engineType));
	parts_from_def(&ev, parts);
	parts_apply(&ev, parts);
	CHECK(ev.inductionType == F3DS_INDUCTION_NONE && ev.antiLag == 0);
}

static void saved(const char *dir)
{
	F3DSGarage g;
	garage_defaults(&g);
	g.selected = 0;
	g.part[0][F3DS_SLOT_EXHAUST] = (int16_t)(parts_count(F3DS_SLOT_EXHAUST) - 1);
	parts_apply(&g.def[0], g.part[0]);
	char path[512];
	snprintf(path, sizeof(path), "%s/parts.garage", dir);
	CHECK(garage_save(&g, path));
	F3DSGarage h;
	CHECK(garage_load(&h, path));
	CHECK(h.part[0][F3DS_SLOT_EXHAUST] == g.part[0][F3DS_SLOT_EXHAUST]);
	CHECK(h.def[0].exhaustLevel == g.def[0].exhaustLevel);
	/* Restoring a car brings its stock parts back. */
	garage_restore_car(&h, 0);
	CHECK(h.part[0][F3DS_SLOT_EXHAUST] == 0);
}

static void kits(const char *dir)
{
	for (int car = 0; car < F3DS_CAR_COUNT; ++car)
		for (int slot = 0; slot < KIT_COUNT; ++slot) {
			F3DSVehicleDef base;
			catalog_def(car, &base);
			CHECK(kit_part(slot, 0)->price == 0 && kit_count(slot) >= 2 && kit_count(slot) <= KIT_MAX_PARTS);
			F3DSVehicleDef d = base;
			int pi = vehicle_pi(&d);
			CHECK(pi >= 100 && pi <= 999);
			/* Every kit up the list raises the index, and its price rises. */
			for (int k = 1; k < kit_count(slot); ++k) {
				CHECK(kit_part(slot, k)->price > kit_part(slot, k - 1)->price || slot == KIT_SUSPENSION);
				if (slot == KIT_SUSPENSION && k == 3)
					continue;               /* the rally kit trades index for travel */
				CHECK(kit_change(&d, slot, k - 1, k));
				const int now = vehicle_pi(&d);
				CHECKF(now >= pi, "car %d slot %d kit %d: index %d -> %d", car, slot, k, pi, now);
				pi = now;
			}
			/* Back to stock: the same definition again, to rounding. */
			for (int k = kit_count(slot) - 1; k > 0; --k)
				if (!(slot == KIT_SUSPENSION && k == 3))
					CHECK(kit_change(&d, slot, k, k - 1));
			CHECK(fabsf(d.mass - base.mass) < base.mass * 1e-4f && fabsf(d.brakeForce - base.brakeForce) < base.brakeForce * 1e-4f);
			CHECK(fabsf(d.downforce - base.downforce) < 1e-3f && fabsf(d.springRate[0] - base.springRate[0]) < base.springRate[0] * 1e-4f);
		}
	/* What each kit does. */
	F3DSVehicleDef b, d;
	catalog_def(0, &b);
	d = b;
	CHECK(kit_change(&d, KIT_BRAKES, 0, 2) && d.brakeForce > b.brakeForce * 1.5f);
	d = b;
	CHECK(kit_change(&d, KIT_WEIGHT, 0, 3) && d.mass < b.mass * 0.86f);
	d = b;
	CHECK(kit_change(&d, KIT_AERO, 0, 3) && d.downforce > b.downforce + 1.0f && d.drag > b.drag);
	d = b;
	CHECK(kit_change(&d, KIT_TRANSMISSION, 0, 2) && d.shiftTime < b.shiftTime * 0.75f && d.diffRearLock >= b.diffRearLock);
	d = b;
	CHECK(kit_change(&d, KIT_SUSPENSION, 0, 2) && d.springRate[0] > b.springRate[0] * 1.6f && d.rideHeight[0] < b.rideHeight[0]);
	/* A faster, lighter car has a higher index than the stock one; classes rise with it. */
	CHECK(vehicle_pi(&d) > 0 && strlen(pi_class(100)) == 1 && pi_class(950)[0] == 'X' && pi_class(350)[0] == 'D');
	/* Money: the new kit paid, the old one resold at half price. */
	CHECK(kit_swap_cost(KIT_BRAKES, 0, 1) == 900);
	CHECK(kit_swap_cost(KIT_BRAKES, 1, 2) == 2600 - 450);
	CHECK(kit_swap_cost(KIT_BRAKES, 2, 0) == -1300);
	/* Packed in three bits each; out-of-range values are clamped. */
	int8_t in[KIT_COUNT] = { 3, 2, 1, 3, 3 }, out[KIT_COUNT];
	kit_unpack(kit_pack(in), out);
	CHECK(!memcmp(in, out, sizeof(in)));
	kit_unpack(0xFFFFFFFFu, out);
	for (int s = 0; s < KIT_COUNT; ++s)
		CHECK(out[s] == kit_count(s) - 1);
	/* Saved with the garage, kept after loading. */
	F3DSGarage g, h;
	garage_defaults(&g);
	g.selected = 1;
	for (int s = 0; s < KIT_COUNT; ++s) {
		CHECK(workshop_adjust(&g, F3DS_PAGE_KITS, s, 1) && g.kit[1][s] == 1);
	}
	CHECK(!workshop_adjust(&g, F3DS_PAGE_KITS, KIT_COUNT, 1));   /* the index line is not a setting */
	char text[64];
	workshop_item_text(&g, F3DS_PAGE_KITS, KIT_COUNT, text, sizeof(text));
	CHECK(strstr(text, "Indice") != NULL);
	char path[512];
	snprintf(path, sizeof(path), "%s/kits.garage", dir);
	CHECK(garage_save(&g, path) && garage_load(&h, path));
	for (int s = 0; s < KIT_COUNT; ++s)
		CHECK(h.kit[1][s] == 1 && h.kit[0][s] == 0);
	CHECK(fabsf(h.def[1].mass - g.def[1].mass) < 1e-3f && h.rim[1] == g.rim[1]);
	garage_restore_car(&h, 1);
	CHECK(h.kit[1][KIT_BRAKES] == 0);
	/* Progression: paying, refunding, being refused when poor. */
	F3DSCareer cr;
	F3DSGarage gar;
	career_new(&cr, &gar, 5u, 8, 0);
	const int car = gar.selected;
	char msg[48];
	cr.d.money = 100;
	CHECK(!career_adjust(&cr, &gar, F3DS_PAGE_KITS, KIT_BRAKES, 1, msg) && gar.kit[car][KIT_BRAKES] == 0 && cr.d.money == 100);
	CHECK(strstr(msg, "Trop cher") != NULL);
	cr.d.money = 10000;
	CHECK(career_adjust(&cr, &gar, F3DS_PAGE_KITS, KIT_BRAKES, 1, msg) && cr.d.money == 10000 - 900);
	CHECK(career_adjust(&cr, &gar, F3DS_PAGE_KITS, KIT_BRAKES, -1, msg) && cr.d.money == 10000 - 900 + 450 && strstr(msg, "Revendu") != NULL);
}

void test_parts(const char *dir)
{
	printf("parts\n");
	table();
	apply();
	saved(dir);
	kits(dir);
}
