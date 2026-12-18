#include "test.h"
#include <math.h>
#include <string.h>
#include "catalog.h"
#include "cluster.h"

void test_cluster(void)
{
	static uint16_t guard[CANVAS_PIXELS + 1024];
	static uint8_t font[256 * 8];
	memset(font, 0xFF, sizeof font);
	int used[F3DS_CLUSTER_COUNT] = { 0 };
	for (int car = 0; car < F3DS_CAR_COUNT; ++car) {
		F3DSVehicleDef d;
		catalog_def(car, &d);
		const F3DSClusterStyle st = cluster_style(&d);
		CHECK((unsigned)st < F3DS_CLUSTER_COUNT);
		used[st]++;
		for (int pass = 0; pass < 3; ++pass) {
			F3DSVehicleState s;
			memset(&s, 0, sizeof s);
			s.speed = pass == 0 ? 0.0f : pass == 1 ? 40.0f : -300.0f;
			s.rpm = pass == 0 ? 0.0f : pass == 1 ? d.maxRpm * 0.7f : d.maxRpm * 3.0f;
			s.gear = pass == 2 ? 0 : 2 + pass;
			s.boost = pass * 3.0f;
			s.throttle = pass == 1 ? 0.8f : 1.0f;
			s.engineLoad = 2.0f;
			s.slip[0] = 0.4f; s.slip[1] = 1.5f;
			s.revLimited = pass == 2;
			for (int i = 0; i < CANVAS_PIXELS + 1024; ++i) guard[i] = 0xBEEF;
			F3DSCanvas c = { guard + 512, font, 0 };
			cluster_draw(&c, st, cluster_accent((float[3]){ 0.9f, 0.1f, 0.1f }), &d, &s);
			int damaged = 0, painted = 0;
			for (int i = 0; i < 512; ++i)
				damaged += guard[i] != 0xBEEF || guard[CANVAS_PIXELS + 512 + i] != 0xBEEF;
			for (int i = 0; i < CANVAS_PIXELS; ++i) painted += guard[512 + i] != 0xBEEF;
			CHECK(damaged == 0 && painted > 300);
		}
	}
	int kinds = 0;
	for (int i = 0; i < F3DS_CLUSTER_COUNT; ++i) kinds += used[i] > 0;
	CHECK(kinds >= 5);
	/* Electric cars get the electric dials, diesel the utility ones. */
	F3DSVehicleDef e;
	catalog_def(0, &e);
	e.engineType = 9;
	CHECK(cluster_style(&e) == F3DS_CLUSTER_EV);
	e.engineType = 10;
	CHECK(cluster_style(&e) == F3DS_CLUSTER_TRUCK);
	/* A black paint still gives a visible accent; names exist. */
	const float black[3] = { 0, 0, 0 }, navy[3] = { 0.02f, 0.03f, 0.1f };
	CHECK(cluster_accent(black) != 0 && cluster_accent(navy) != 0);
	CHECK(cluster_accent(navy) != cluster_accent(black));
	for (int i = 0; i < F3DS_CLUSTER_COUNT; ++i) CHECK(strlen(cluster_style_name(i)) > 3);
	CHECK(strlen(cluster_style_name(99)) > 3);
}
