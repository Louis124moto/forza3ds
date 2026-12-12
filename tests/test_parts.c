#include "test.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "catalog.h"
#include "engines.h"
#include "garage.h"
#include "parts.h"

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

void test_parts(const char *dir)
{
	printf("parts\n");
	table();
	apply();
	saved(dir);
}
