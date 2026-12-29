#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "test.h"
#include "hdstream.h"
#include "trees.h"

#define CHECK_NEAR(a, b, e) CHECKF(fabsf((a) - (b)) <= (e), "%g != %g", (double)(a), (double)(b))

static void hd(void)
{
	F3DSHdStream s;
	uint32_t at = 0, n = 0, total = 0;
	hd_init(&s);
	CHECK(!hd_next(&s, -1, &at, &n));
	bool done = false;
	while (!done && hd_next(&s, 2, &at, &n)) {
		CHECK(at == total && n > 0 && n <= F3DS_HD_CHUNK);
		/* Ground and facades go to different textures. */
		CHECK(!(at < F3DS_HD_GROUND_BYTES && at + n > F3DS_HD_GROUND_BYTES));
		total += n;
		done = hd_advance(&s, n);
	}
	CHECK(done && s.shown == 2 && total == F3DS_HD_GROUND_BYTES + F3DS_HD_WALLS_BYTES);
	CHECK(!hd_next(&s, 2, &at, &n));
	/* Another region starts over; turning back drops it. */
	CHECK(hd_next(&s, 0, &at, &n) && at == 0);
	hd_advance(&s, n);
	CHECK(hd_next(&s, 4, &at, &n) && at == 0);
	CHECK(!hd_next(&s, 2, &at, &n) && s.loading == -1 && s.shown == 2);
	CHECK(hd_next(&s, 1, &at, &n));
	hd_fail(&s);
	CHECK(!hd_next(&s, 1, &at, &n) && hd_next(&s, 3, &at, &n));
}

static void library(void)
{
	FILE *f = fopen("romfs/trees.f3a", "rb");
	CHECK(f != NULL);
	if (!f)
		return;
	fseek(f, 0, SEEK_END);
	const long size = ftell(f);
	fseek(f, 0, SEEK_SET);
	uint8_t *data = malloc((size_t)size);
	CHECK(data && fread(data, 1, (size_t)size, f) == (size_t)size);
	fclose(f);
	F3DSTreeLib lib;
	CHECK(trees_parse(&lib, data, (size_t)size));
	CHECK(!trees_parse(&lib, data, (size_t)size - 1));
	CHECK(trees_parse(&lib, data, (size_t)size));
	uint32_t bad = 0;
	for (int k = 0; k < F3DS_TREE_KINDS; ++k) {
		/* The simplified model is a fraction of the detailed one. */
		CHECK(lib.model[k][1].count * 2u < lib.model[k][0].count);
		for (int level = 0; level < 2; ++level)
			for (uint32_t i = 0; i < lib.model[k][level].count; ++i) {
				const F3DSVertex *v = &lib.vertices[lib.model[k][level].start + i];
				bad += !isfinite(v->x) || !isfinite(v->y) || !isfinite(v->z) || fabsf(v->x) > 1.0f ||
					fabsf(v->z) > 1.0f || v->y < -0.3f || v->y > 1.3f || v->u < 0 || v->u > 512 ||
					v->v < 0 || v->v > 512;
			}
	}
	CHECKF(bad == 0, "%u vertices outside a tree", bad);
	data[0] = 'X';
	CHECK(!trees_parse(&lib, data, (size_t)size));
	free(data);
}

static void records(void)
{
	const F3DSVertex r = trees_record(1.0f, 2.0f, 3.0f, 7.4f, 9.6f, 4.0f, F3DS_TREE_BARE, 0.9f, 1.1f, 0.5f);
	float w, h, yaw, tint[3];
	int kind;
	trees_unpack(&r, &w, &h, &yaw, &kind, tint);
	CHECK_NEAR(w, 7.4f, 0.002f);
	CHECK_NEAR(h, 9.6f, 0.002f);
	CHECK_NEAR(yaw, 4.0f, 0.03f);
	CHECK(kind == F3DS_TREE_BARE);
	CHECK_NEAR(tint[1], 1.1f, 0.01f);
	CHECK_NEAR(trees_dissolve(1.0f), 1.0f, 1e-6f);
	CHECK(trees_dissolve(0.0f) * 255.0f < 116.0f && trees_dissolve(0.5f) > trees_dissolve(0.1f));
	F3DSVertex q[6];
	trees_picture(q, 0, 0, 0, 4.0f, 8.0f, 7, 1, 0, 0, 1, 0, tint, 2.0f);
	for (int i = 0; i < 6; ++i)
		CHECK(q[i].y >= 0.0f && q[i].y <= 8.2f && fabsf(q[i].x) <= 2.3f && q[i].u >= 256 && q[i].u <= 512 &&
			q[i].nw == 127);
}

void test_trees(void)
{
	printf("trees\n");
	hd();
	library();
	records();
}
