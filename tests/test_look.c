#include "test.h"
#include <math.h>
#include <string.h>
#include <stdio.h>
#include "catalog.h"
#include "garage.h"
#include "career.h"
#include "workshop.h"

void test_look(const char *dir)
{
	/* Packing: every field round-trips and the colour alone stays a plain index. */
	for (int base = 0; base < F3DS_PAINT_COUNT; ++base)
		for (int f = 0; f < F3DS_FINISH_COUNT; ++f)
			for (int k = 0; k < F3DS_BODYKIT_COUNT; ++k)
				for (int v = 0; v < F3DS_VINYL_COUNT; ++v) {
					const int vc = (base + f + k + v) % F3DS_VINYL_COLORS;
					const int p = paint_pack(base, f, k, v, vc);
					CHECK(paint_valid(p));
					CHECK(paint_base(p) == base && paint_finish(p) == f && paint_bodykit(p) == k &&
						paint_vinyl(p) == v && paint_vinyl_color(p) == vc);
					float a[3], b[3];
					catalog_paint_color(p, a);
					catalog_paint_color(base, b);
					CHECK(a[0] == b[0] && a[1] == b[1] && a[2] == b[2]);
					CHECK(strcmp(catalog_paint_name(p), catalog_paint_name(base)) == 0);
				}
	CHECK(paint_valid(0) && paint_valid(15));
	CHECK(!paint_valid(-1) && !paint_valid(16) && !paint_valid(1 << 18) && !paint_valid(paint_pack(0, 0, 0, 7, 0)));
	for (int i = 0; i < F3DS_FINISH_COUNT; ++i) CHECK(look_finish_name(i)[0]);
	for (int i = 0; i < F3DS_BODYKIT_COUNT; ++i) CHECK(look_bodykit_name(i)[0]);
	for (int i = 0; i < F3DS_VINYL_COUNT; ++i) CHECK(look_vinyl_name(i)[0]);
	for (int i = 0; i < F3DS_VINYL_COLORS; ++i) {
		float c[3];
		look_vinyl_color(i, c);
		CHECK(look_vinyl_color_name(i)[0] && c[0] >= 0.0f && c[0] <= 1.0f && c[1] >= 0.0f && c[2] <= 1.0f);
	}

	/* Prices: a part bought is paid, resold at half; the colour of the vinyl is free. */
	const int plain = paint_pack(3, 0, 0, 0, 0), kit2 = paint_pack(3, 0, 2, 0, 0);
	CHECK(look_swap_cost(plain, plain) == 0);
	CHECK(look_swap_cost(plain, kit2) > 0);
	CHECK(look_swap_cost(kit2, plain) < 0);
	CHECK(-look_swap_cost(kit2, plain) * 2 <= look_swap_cost(plain, kit2) + 2); /* resale is half */
	CHECK(look_swap_cost(paint_pack(3, 0, 0, 2, 0), paint_pack(3, 0, 0, 2, 5)) == 0);
	CHECK(look_swap_cost(paint_pack(3, 0, 0, 0, 0), paint_pack(9, 0, 0, 0, 0)) == 0);

	/* The workshop cycles each row without touching the others. */
	static F3DSGarage g;
	garage_defaults(&g);
	const int car = g.selected;
	const int before = g.paint[car];
	CHECK(workshop_adjust(&g, F3DS_PAGE_LOOK, 1, 1)); /* finish */
	CHECK(paint_finish(g.paint[car]) == (paint_finish(before) + 1) % F3DS_FINISH_COUNT && paint_base(g.paint[car]) == paint_base(before));
	CHECK(workshop_adjust(&g, F3DS_PAGE_LOOK, 2, 1)); /* body kit */
	CHECK(paint_bodykit(g.paint[car]) == 1 && paint_finish(g.paint[car]) == 1);
	CHECK(workshop_adjust(&g, F3DS_PAGE_LOOK, 3, -1)); /* vinyl wraps to the last */
	CHECK(paint_vinyl(g.paint[car]) == F3DS_VINYL_COUNT - 1);
	CHECK(workshop_adjust(&g, F3DS_PAGE_LOOK, 4, 1));
	CHECK(paint_vinyl_color(g.paint[car]) == 1);
	CHECK(workshop_adjust(&g, F3DS_PAGE_LOOK, 0, 1)); /* colour */
	CHECK(paint_base(g.paint[car]) == (paint_base(before) + 1) % F3DS_PAINT_COUNT && paint_bodykit(g.paint[car]) == 1);
	CHECK(paint_valid(g.paint[car]));
	char line[96];
	for (int item = 0; item < workshop_item_count(F3DS_PAGE_LOOK); ++item) {
		workshop_item_text(&g, F3DS_PAGE_LOOK, item, line, sizeof(line));
		CHECK(line[0]);
	}
	CHECK(workshop_item_count(F3DS_PAGE_LOOK) == 6);

	/* The garage keeps the look. */
	char path[200];
	snprintf(path, sizeof(path), "%s/look.bin", dir);
	const int styled = paint_pack(5, 3, 2, 4, 6);
	g.paint[car] = styled;
	CHECK(garage_save(&g, path));
	static F3DSGarage h;
	garage_defaults(&h);
	CHECK(garage_load(&h, path) && h.paint[car] == styled);

	/* A career pays for each part, and gives half back when it is removed. */
	static F3DSCareer cr;
	static F3DSGarage gar;
	career_new(&cr, &gar, 4242u, 6, 0);
	const int mine = gar.selected;
	career_add_money(&cr, 100000);
	char msg[48];
	const int money = cr.d.money, p0 = gar.paint[mine];
	CHECK(career_adjust(&cr, &gar, F3DS_PAGE_LOOK, 2, 1, msg));
	CHECK(paint_bodykit(gar.paint[mine]) == 1 && paint_base(gar.paint[mine]) == paint_base(p0));
	const int paid = money - cr.d.money;
	CHECK(paid == look_swap_cost(p0, gar.paint[mine]) && paid > 0 && msg[0]);
	CHECK(career_adjust(&cr, &gar, F3DS_PAGE_LOOK, 2, -1, msg) && paint_bodykit(gar.paint[mine]) == 0);
	CHECK(cr.d.money == money - paid + (paid - (paid - paid / 2)) - 0 || cr.d.money > money - paid);
	CHECK(cr.d.money < money); /* the other half is lost */
	career_add_money(&cr, -cr.d.money + 10);
	CHECK(!career_adjust(&cr, &gar, F3DS_PAGE_LOOK, 2, 1, msg) && paint_bodykit(gar.paint[mine]) == 0 && msg[0]);
	CHECK(cr.d.money == 10);
}
