#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "test.h"
#include "flora.h"

static void pictures(void)
{
	uint8_t *a = malloc((size_t)F3DS_FLORA_ATLAS_W * F3DS_FLORA_ATLAS_H * 4u);
	CHECK(a != NULL);
	if (!a)
		return;
	flora_paint(a);
	for (int cell = 0; cell < 8; ++cell) {
		int opaque = 0, edge = 0;
		for (int y = 0; y < 128; ++y)
			for (int x = 0; x < 128; ++x) {
				const uint8_t al = a[4 * ((size_t)(cell / 4 * 128 + y) * F3DS_FLORA_ATLAS_W + (size_t)(cell % 4 * 128 + x)) + 3];
				opaque += al != 0;
				edge += al != 0 && (x < 2 || x >= 126);
			}
		/* Every cell draws something; all but the plain one leave gaps and clear sides. */
		CHECKF(opaque > 1200, "cell %d: %d", cell, opaque);
		CHECK(cell == 7 ? opaque == 128 * 128 : opaque < 128 * 128 * 9 / 10 && edge == 0);
	}
	free(a);
}

static void models(F3DSFloraLib *lib)
{
	static F3DSVertex v[F3DS_FLORA_MAX_VERTICES];
	CHECK(flora_build(lib, v, F3DS_FLORA_MAX_VERTICES));
	CHECK(!flora_build(lib, v, 100));
	CHECK(flora_build(lib, v, F3DS_FLORA_MAX_VERTICES));
	uint32_t bad = 0;
	for (uint32_t i = 0; i < lib->count; ++i)
		bad += !isfinite(v[i].x) || !isfinite(v[i].y) || !isfinite(v[i].z) || fabsf(v[i].x) > 3.0f ||
			fabsf(v[i].z) > 3.0f || v[i].y < (i < lib->bird[0].start ? -0.3f : -0.7f) || v[i].y > 2.3f || v[i].u < 0 || v[i].u > 512 ||
			v[i].v < 0 || v[i].v > 512;
	CHECKF(bad == 0, "%u bad vertices of %u", bad, lib->count);
	for (int t = 0; t < F3DS_FLORA_TYPES; ++t) {
		CHECK(lib->patch[t][0].count % 6 == 0 && lib->patch[t][0].count > 0);
		/* Far patches cost a fraction of the near ones. */
		CHECK(lib->patch[t][1].count * 2u < lib->patch[t][0].count);
	}
}

void test_flora(const F3DSWorld *w)
{
	static F3DSFlora f;
	pictures();
	models(&f.lib);
	flora_reset(&f);
	/* Survey a wide stretch of the island. */
	uint32_t types[F3DS_FLORA_TYPES] = { 0 }, grown = 0, near = 0;
	const int reach = (int)(w->size * 0.45f / F3DS_FLORA_PATCH), step = reach / 120 + 1;
	for (int cz = -reach; cz <= reach; cz += step)
		for (int cx = -reach; cx <= reach; cx += step) {
			f.budget = 1;
			const F3DSFloraCell *c = flora_cell(&f, w, cx, cz);
			CHECK(c != NULL);
			if (!c || c->type == F3DS_FLORA_NONE)
				continue;
			++grown;
			++types[c->type];
			F3DSRoadHit hit;
			const float x = ((float)cx + 0.5f) * F3DS_FLORA_PATCH, z = ((float)cz + 0.5f) * F3DS_FLORA_PATCH;
			near += world_road_nearest(w, x, z, 16.0f, &hit) && hit.distance - hit.half < 1.99f;
			CHECK(fabsf(c->y - world_terrain_height(w, x, z)) < 1.5f);
		}
	printf("  flora: %u cells grown (meadow %u, flowers %u, forest %u, short %u)\n", grown,
		types[0], types[1] + types[2] + types[3], types[4], types[5]);
	CHECK(grown > 500 && near == 0 && types[F3DS_FLORA_MEADOW] > 0 && types[F3DS_FLORA_FOREST] > 0);
	/* Without budget nothing new is surveyed. */
	f.budget = 0;
	CHECK(flora_cell(&f, w, reach + 3, reach + 5) == NULL);
	/* Herds stand somewhere and run from the car. */
	int herds = 0;
	const int cells = (int)(w->size * 0.45f / F3DS_ANIMAL_CELL);
	for (int cz = -cells; cz <= cells && herds < 5; ++cz)
		for (int cx = -cells; cx <= cells && herds < 5; ++cx) {
			F3DSHerd *h = flora_herd(&f, w, cx, cz);
			if (!h->count)
				continue;
			++herds;
			const float x = h->animal[0].x - 6.0f, z = h->animal[0].z;
			flora_scare(h, w, x, z, 0.0f, 0.1f);
			CHECK(h->animal[0].panic == 0.0f);
			const float before = hypotf(h->animal[0].x - x, h->animal[0].z - z);
			for (int i = 0; i < 10; ++i)
				flora_scare(h, w, x, z, 20.0f, 0.1f);
			CHECK(h->animal[0].panic > 0.0f && hypotf(h->animal[0].x - x, h->animal[0].z - z) >= before);
		}
	CHECK(herds > 0);
}
