/* Courses, race logic, opponents, records. */
#include "test.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "app.h"
#include "race.h"
#include "gps.h"
#include "region.h"
#include "props.h"

#define DT (1.0f / 60.0f)

static F3DSWorld s_world;
static F3DSRoadNet s_net;
static F3DSScenery s_scenery;
static F3DSCourseList s_list;
static F3DSRace s_race;
static F3DSRecords *s_records;

static void courses(void)
{
	CHECK(courses_build(&s_list, &s_world, &s_net) > 0);
	F3DSCourseList again;
	CHECK(courses_build(&again, &s_world, &s_net) == s_list.count);
	for (int i = 0; i < s_list.count; ++i) {
		const F3DSCourse *c = &s_list.course[i];
		CHECK(c->key == again.course[i].key && strcmp(c->name, again.course[i].name) == 0);
		CHECK(c->length >= 250.0f && c->length >= c->straight * 0.95f);
		CHECK(c->name[0] != '\0');
		for (int j = i + 1; j < s_list.count; ++j)
			CHECK(c->key != s_list.course[j].key);
		/* The route it describes holds together. */
		F3DSRoadSearch search;
		CHECK(roadsearch_init(&search, &s_net));
		F3DSRoute route;
		route_init(&route);
		CHECK(roadsearch_run(&search, &s_net, c->startSample, c->startT, NET_RACING));
		CHECK(roadsearch_route(&search, &s_net, c->endSample, c->endT, &route));
		CHECK(route_check(&route, 250.0f) == 0);
		CHECK(fabsf(route.length - c->length) < 1.0f);
		route_free(&route);
		roadsearch_free(&search);
	}
	/* Shortest first within a discipline; every course knows where it starts. */
	int perKind[COURSE_KINDS] = { 0 };
	for (int i = 0; i < s_list.count; ++i) {
		const F3DSCourse *c = &s_list.course[i];
		CHECK(c->kind >= 0 && c->kind < COURSE_KINDS);
		CHECK(c->startName[0] != '\0' && c->endName[0] != '\0');
		perKind[c->kind]++;
		if (i > 0 && s_list.course[i - 1].kind == c->kind)
			CHECK(c->length >= s_list.course[i - 1].length);
	}
	CHECK(perKind[COURSE_ROAD] > 0 && perKind[COURSE_ROAD] <= 6);
	for (int k = 0; k < COURSE_KINDS; ++k) {
		CHECK(courses_of_kind(&s_list, k) == perKind[k]);
		for (int n = 0; n < perKind[k]; ++n) {
			const int ci = course_nth_of_kind(&s_list, k, n);
			CHECK(ci >= 0 && s_list.course[ci].kind == k);
		}
		CHECK(course_nth_of_kind(&s_list, k, perKind[k]) == -1);
		CHECK(course_kind_name(k)[0] != '\0');
	}
}

static void player_at(F3DSVehicleState *car, const F3DSRace *r, float dist);
static void drift_play(void);
static void regions_test(void)
{
	F3DSRegions r, again;
	CHECK(regions_build(&r, &s_world) >= 2);
	CHECK(regions_build(&again, &s_world) == r.count);
	CHECK(r.count <= REGION_MAX);
	/* Roadside: stone walls on the bends of mountain roads, steel elsewhere, nothing on the tarmac,
	 * and bend boards that come for both ways of driving. */
	{
		static F3DSSector sec;
		const F3DSRegions *saved = s_world.regions;
		s_world.regions = &r;
		int steel = 0, stone = 0, onRoad = 0, boards[2] = { 0, 0 }, wallsInAlps = 0, wallsElsewhere = 0;
		for (int sz = 0; sz < s_world.sectors; ++sz)
			for (int sx = 0; sx < s_world.sectors; ++sx) {
				props_build(&s_world, sx, sz, &sec);
				for (int i = 0; i < sec.railCount; ++i) {
					const F3DSRail *q = &sec.rails[i];
					const float mx = (q->ax + q->bx) * 0.5f, mz = (q->az + q->bz) * 0.5f;
					F3DSRoadHit hit;
					if (world_road_nearest(&s_world, mx, mz, 12.0f, &hit))
						onRoad += hit.distance < hit.half + 0.2f;
					const int at = region_at(&r, mx, mz);
					const bool alps = at >= 0 && r.region[at].kind == REGION_ALPS;
					if (q->kind == F3DS_RAIL_WALL) {
						++stone;
						wallsInAlps += alps;
						wallsElsewhere += !alps;
					} else {
						++steel;
					}
				}
				for (int i = 0; i < sec.propCount; ++i)
					if (sec.props[i].kind == F3DS_PROP_SIGN && sec.props[i].variant >= 4)
						boards[sec.props[i].variant - 4]++;
			}
		s_world.regions = saved;
		printf("  roadside with regions: %d steel rails, %d walls (%d in the Alps), boards %d+%d\n", steel, stone,
			wallsInAlps, boards[0], boards[1]);
		CHECKF(onRoad == 0, "%d rails on a road", onRoad);
		CHECK(steel > 20 && boards[0] > 10 && boards[1] > 10);
		CHECK(boards[0] * 2 > boards[1] && boards[1] * 2 > boards[0]);
		CHECKF(stone > 20 && wallsInAlps * 10 > stone * 7, "%d walls, %d in the Alps", stone, wallsInAlps);
		(void)wallsElsewhere;
	}
	bool kinds[REGION_KINDS] = { false };
	for (int i = 0; i < r.count; ++i) {
		CHECK(!strcmp(r.region[i].name, again.region[i].name) && r.region[i].kind == again.region[i].kind);
		CHECK(r.region[i].kind >= 0 && r.region[i].kind < REGION_KINDS && r.region[i].name[0] != '\0');
		CHECK(fabsf(r.region[i].x) < s_world.half && fabsf(r.region[i].z) < s_world.half);
		kinds[r.region[i].kind] = true;
		for (int j = 0; j < i; ++j)
			CHECK(strcmp(r.region[i].name, r.region[j].name) != 0);
		/* A region's own centre lies in it. */
		CHECK(region_at(&r, r.region[i].x, r.region[i].z) == i);
	}
	int distinct = 0;
	for (int k = 0; k < REGION_KINDS; ++k)
		distinct += kinds[k];
	CHECKF(distinct >= 2, "only %d kinds of region", distinct);
	/* Mixing: pure at a centre, half way on the border between two. */
	const F3DSRegionMix at = region_mix(&r, r.region[0].x, r.region[0].z);
	CHECK(at.a == 0 && at.t == 0.0f);
	float seen = 0.0f;
	for (float x = -s_world.half; x < s_world.half; x += 60.0f) {
		const F3DSRegionMix m = region_mix(&r, x, 0.0f);
		CHECK(m.a >= 0 && m.t >= 0.0f && m.t <= 0.5f);
		seen = fmaxf(seen, m.t);
	}
	CHECK(seen > 0.05f);
	for (int k = 0; k < REGION_KINDS; ++k)
		CHECK(region_kind_name(k)[0] != '\0');
	/* Looks: neutral without regions, distinct per kind, smooth across borders. */
	const F3DSRegionStyle none = region_style(NULL, 0.0f, 0.0f);
	CHECK(none.trees == 1.0f && none.visibility == 1.0f && none.foliage[0] == 1.0f && none.haze[2] == 0.0f);
	for (int a = 0; a < REGION_KINDS; ++a)
		for (int b = a + 1; b < REGION_KINDS; ++b) {
			const F3DSRegionStyle x = region_kind_style(a), y = region_kind_style(b);
			CHECK(fabsf(x.trees - y.trees) > 0.01f || fabsf(x.foliage[0] - y.foliage[0]) > 0.01f ||
				fabsf(x.foliage[2] - y.foliage[2]) > 0.01f);
		}
	float step = 0.0f;
	F3DSRegionStyle last = region_style(&r, -s_world.half, 0.0f);
	for (float x = -s_world.half + 40.0f; x < s_world.half; x += 40.0f) {
		const F3DSRegionStyle now = region_style(&r, x, 0.0f);
		step = fmaxf(step, fmaxf(fabsf(now.trees - last.trees), fabsf(now.foliage[2] - last.foliage[2])));
		CHECK(now.trees >= 0.4f && now.trees <= 1.4f && now.visibility > 0.7f && now.visibility < 1.2f);
		last = now;
	}
	CHECKF(step < 0.1f, "style jumps by %.3f between 40 m steps", step);
	/* The tree cover follows the region. */
	double with = 0.0, without = 0.0;
	for (float x = -s_world.half + 100.0f; x < s_world.half; x += 200.0f)
		for (float z = -s_world.half + 100.0f; z < s_world.half; z += 200.0f) {
			s_world.regions = NULL;
			without += props_canopy(&s_world, x, z);
			s_world.regions = &r;
			with += props_canopy(&s_world, x, z);
		}
	s_world.regions = NULL;
	CHECKF(with != without, "canopy %.2f vs %.2f", with, without);
}

static void drift_tests(void)
{
	CHECK(drift_score_from_record(drift_record_value(1234.0f)) == 1234);
	CHECK(drift_record_value(2000.0f) < drift_record_value(1000.0f));   /* lower is better */
	for (int k = 0; k < COURSE_KINDS; ++k) {
		const int ci = course_nth_of_kind(&s_list, k, 0);
		if (ci >= 0 && k == COURSE_DRIFT) {
			const F3DSCourse *c = &s_list.course[ci];
			F3DSRecords r;
			records_clear(&r);
			CHECK(records_offer(&r, c->key, drift_record_value(500.0f), 0, NULL, 0));
			CHECK(!records_offer(&r, c->key, drift_record_value(400.0f), 0, NULL, 0));
			CHECK(records_offer(&r, c->key, drift_record_value(900.0f), 0, NULL, 0));
		}
	}
}

static void tyres_by_surface(void)
{
	for (int k = 0; k < COURSE_KINDS; ++k) {
		const int ci = course_nth_of_kind(&s_list, k, 0);
		if (ci < 0)
			continue;
		F3DSGroundRef ref = { &s_world, 1e9f };
		CHECK(race_start(&s_race, &s_world, &s_net, &s_list.course[ci], RACE_MODE_RACE, 2, RACE_MEDIUM, 0, s_records, &ref, 0.0f));
		for (int i = 0; i < s_race.racerCount; ++i) {
			F3DSVehicleDef stock;
			catalog_def(s_race.racer[i].carId, &stock);
			if (k == COURSE_RALLY)
				CHECK(s_race.racer[i].def.tireType == F3DS_TIRE_RALLY);
			else
				CHECK(s_race.racer[i].def.tireType == stock.tireType);
			/* Rivals are dressed: a valid packed look, never above kit level 2. */
			CHECK(paint_valid(s_race.racer[i].paint) && paint_bodykit(s_race.racer[i].paint) <= 2);
		}
	}
}

static void drift_play(void)
{
	const int ci = course_nth_of_kind(&s_list, COURSE_DRIFT, 0);
	if (ci < 0)
		return;
	const F3DSCourse *c = &s_list.course[ci];
	F3DSVehicleDef def;
	catalog_def(0, &def);
	F3DSVehicleState car;
	memset(&car, 0, sizeof(car));
	records_clear(s_records);
	F3DSGroundRef ref = { &s_world, 1e9f };
	CHECK(race_start(&s_race, &s_world, &s_net, c, RACE_MODE_RACE, 3, RACE_MEDIUM, 0, s_records, &ref, 0.0f));
	CHECK(s_race.mode == RACE_MODE_TRIAL && s_race.driftScore == 0.0f);
	CHECK(s_race.racerCount == 0);                      /* nobody to slide against */
	player_at(&car, &s_race, s_race.startLine - 6.0f);
	for (int i = 0; i < (int)(COUNTDOWN_SECONDS / DT) + 2; ++i)
		race_update(&s_race, &s_scenery, &def, &car, s_records, 0.0f, DT);
	CHECK(s_race.state == RACE_RUNNING);
	/* Driving straight earns nothing; sliding does, and the chain grows. */
	car.speed = 20.0f;
	car.lateralSpeed = 0.0f;
	for (int i = 0; i < 60; ++i)
		race_update(&s_race, &s_scenery, &def, &car, s_records, 0.0f, DT);
	CHECK(s_race.driftScore == 0.0f && !s_race.drifting);
	car.lateralSpeed = 8.0f;
	for (int i = 0; i < 60; ++i)
		race_update(&s_race, &s_scenery, &def, &car, s_records, 0.0f, DT);
	const float one = s_race.driftScore;
	CHECK(s_race.drifting && one > 0.0f && s_race.driftCombo > 1.0f);
	for (int i = 0; i < 60; ++i)
		race_update(&s_race, &s_scenery, &def, &car, s_records, 0.0f, DT);
	CHECK(s_race.driftScore - one > one);                /* the chain makes the second second worth more */
	car.impact = 10.0f;                                  /* a knock loses the chain */
	race_update(&s_race, &s_scenery, &def, &car, s_records, 0.0f, DT);
	CHECK(s_race.driftChain < 0.1f);
	car.impact = 0.0f;
	car.lateralSpeed = 0.0f;
	for (int i = 0; i < 90; ++i)
		race_update(&s_race, &s_scenery, &def, &car, s_records, 0.0f, DT);
	CHECK(s_race.driftCombo == 1.0f && !s_race.drifting);
}

static void gps_tests(void)
{
	F3DSGps g;
	CHECK(gps_init(&g, &s_net));
	CHECK(!g.active);
	gps_update(&g, &s_net, 0.0f, 0.0f, 0.1f); /* idle: nothing happens */
	CHECK(!g.active && g.turn == GPS_STRAIGHT);
	int turns = 0, straights = 0;
	for (int i = 0; i < s_list.count && i < 12; ++i) {
		const F3DSCourse *c = &s_list.course[i];
		float sx, sz, ex, ez, yaw;
		/* The start and end of the course, taken from its own route. */
		F3DSRoadSearch search;
		F3DSRoute route;
		CHECK(roadsearch_init(&search, &s_net));
		route_init(&route);
		CHECK(roadsearch_run(&search, &s_net, c->startSample, c->startT, NET_RACING));
		CHECK(roadsearch_route(&search, &s_net, c->endSample, c->endT, &route));
		route_at(&route, 0.0f, &sx, &sz, &yaw);
		route_at(&route, route.length, &ex, &ez, &yaw);
		CHECK(gps_set_destination(&g, &s_net, ex, ez, sx, sz) == GPS_OK && g.active);
		CHECK(fabsf(g.route.length - c->length) < c->length * 0.03f + 5.0f);
		CHECK(hypotf(g.destX - ex, g.destZ - ez) < 6.0f);
		CHECK(g.remaining > 0.9f * g.route.length);
		/* The car drives it, point by point: progress rises, what is left falls. */
		float lastProgress = -1.0f, lastLeft = 1e9f;
		bool arrived = false;
		for (float d = 0.0f; d < g.route.length - 1.0f && !arrived; d += 6.0f) {
			float x, z, y;
			route_at(&g.route, d, &x, &z, &y);
			gps_update(&g, &s_net, x, z, 0.1f);
			CHECK(g.progress >= lastProgress - 0.01f && g.remaining <= lastLeft + 0.01f);
			CHECK(fabsf(g.progress + g.remaining - g.route.length) < 0.01f);
			CHECK(g.toTurn >= 0.0f && g.toTurn <= g.remaining + 0.01f);
			lastProgress = g.progress;
			lastLeft = g.remaining;
			if (g.turn == GPS_ARRIVED) {
				arrived = true;
				break;
			}
			if (g.turn == GPS_STRAIGHT) {
				++straights;
				continue;
			}
			++turns;
			/* The side of a reported turn agrees with the shape of the route ahead. */
			float px, pz, qx, qz, rx, rz, yy;
			const float at = g.progress + g.toTurn;
			route_at(&g.route, fmaxf(at - 20.0f, 0.0f), &px, &pz, &yy);
			route_at(&g.route, at, &qx, &qz, &yy);
			route_at(&g.route, fminf(at + 30.0f, g.route.length), &rx, &rz, &yy);
			const float cross = (qx - px) * (rz - qz) - (qz - pz) * (rx - qx);
			/* Only clear bends: an S in the window can read either way. */
			if (fabsf(cross) > 450.0f)
				CHECKF((g.turn == GPS_LEFT) == (cross < 0.0f), "turn %d cross %.0f toTurn %.0f prog %.0f", g.turn, cross, g.toTurn, g.progress);
		}
		CHECK(arrived);
		route_free(&route);
		roadsearch_free(&search);
	}
	CHECK(turns > 5 && straights > 5);
	/* Cancelling and refusing. */
	const F3DSCourse *c0 = &s_list.course[0];
	float sx, sz, ex, ez;
	{
		F3DSRoadSearch search;
		F3DSRoute route;
		float yaw;
		CHECK(roadsearch_init(&search, &s_net));
		route_init(&route);
		CHECK(roadsearch_run(&search, &s_net, c0->startSample, c0->startT, NET_RACING));
		CHECK(roadsearch_route(&search, &s_net, c0->endSample, c0->endT, &route));
		route_at(&route, 0.0f, &sx, &sz, &yaw);
		route_at(&route, route.length, &ex, &ez, &yaw);
		route_free(&route);
		roadsearch_free(&search);
	}
	CHECK(gps_set_destination(&g, &s_net, ex, ez, sx, sz) == GPS_OK);
	const int keep = g.route.count;
	const float keepX = g.destX;
	/* Somewhere with no road within reach: refused, and the old route stays. */
	const float far = s_world.half * 0.995f;
	const float corners[4][2] = { { far, far }, { -far, far }, { far, -far }, { -far, -far } };
	int refused = 0;
	for (int k = 0; k < 4; ++k) {
		F3DSRoadHit hit;
		if (world_road_search(&s_world, corners[k][0], corners[k][1], &hit) && hit.distance <= GPS_SNAP)
			continue;
		CHECK(gps_set_destination(&g, &s_net, corners[k][0], corners[k][1], sx, sz) == GPS_NO_ROAD);
		CHECK(gps_set_destination(&g, &s_net, ex, ez, corners[k][0], corners[k][1]) == GPS_NO_START);
		CHECK(g.active && g.route.count == keep && g.destX == keepX);
		++refused;
	}
	CHECKF(refused > 0, "no corner of the island is away from the roads");
	/* Leaving the route: after a couple of seconds a new one starts from where the car is. */
	{
		float x, z, y;
		route_at(&g.route, g.route.length * 0.5f, &x, &z, &y);
		gps_update(&g, &s_net, x, z, 0.1f);
		CHECK(g.progress > g.route.length * 0.4f && !g.lost);
		/* A different road altogether, far from the route. */
		float ox = sx, oz = sz;
		F3DSRoadHit hit;
		bool found = false;
		for (int k = 0; k < s_world.roadCount && !found; ++k) {
			const F3DSRoad *rd = &s_world.roads[k];
			const F3DSRoadSample *pt = &s_world.samples[rd->first + rd->count / 2];
			float best = 1e9f;
			for (int i = 0; i < g.route.count; i += 4)
				best = fminf(best, hypotf(g.route.point[i].x - pt->x, g.route.point[i].z - pt->z));
			if (best > 3.0f * GPS_OFF_ROUTE && world_road_nearest(&s_world, pt->x, pt->z, 20.0f, &hit)) {
				ox = pt->x;
				oz = pt->z;
				found = true;
			}
		}
		CHECK(found);
		const int before = g.reroutes;
		for (int i = 0; i < 60; ++i)
			gps_update(&g, &s_net, ox, oz, 0.1f);
		CHECK(g.reroutes > before || g.lost);
		if (!g.lost) {
			CHECK(g.progress < 80.0f && g.offTime == 0.0f);
			CHECK(hypotf(g.route.point[0].x - ox, g.route.point[0].z - oz) < 40.0f);
			CHECK(hypotf(g.destX - ex, g.destZ - ez) < 6.0f);
		}
	}
	gps_clear(&g);
	CHECK(!g.active && g.route.count == 0);
	gps_free(&g);
}

static F3DSRacer *racer(int i) { return &s_race.racer[i]; }

/* A player that sticks to the route, teleported along it. */
static void player_at(F3DSVehicleState *car, const F3DSRace *r, float dist)
{
	float x, z, yaw;
	route_at(&r->route, dist, &x, &z, &yaw);
	car->pos = fvec3(x, r->route.point[route_index_at(&r->route, dist)].y, z);
	car->yaw = yaw;
	car->vx = sinf(yaw) * 30.0f;
	car->vz = cosf(yaw) * 30.0f;
	car->orient = quat_yaw(yaw);
}

static void logic(const F3DSCourse *course)
{
	F3DSVehicleDef def;
	catalog_def(0, &def);
	F3DSVehicleState car;
	memset(&car, 0, sizeof(car));
	records_clear(s_records);
	F3DSGroundRef ref = { &s_world, 1e9f };
	CHECK(race_start(&s_race, &s_world, &s_net, course, RACE_MODE_TRIAL, 3, RACE_MEDIUM, 0, s_records, &ref, 0.0f));
	CHECK(s_race.active && s_race.state == RACE_COUNTDOWN && s_race.racerCount == 0);
	CHECK(s_race.cpCount >= 1 && s_race.cpDist[s_race.cpCount - 1] > s_race.route.length - 5.0f);
	for (int i = 1; i < s_race.cpCount; ++i)
		CHECK(s_race.cpDist[i] > s_race.cpDist[i - 1]);
	float sx, sz, sy;
	race_player_start(&s_race, &sx, &sz, &sy);
	player_at(&car, &s_race, s_race.startLine - 6.0f);
	F3DSInputState in;
	memset(&in, 0, sizeof(in));
	in.throttle = 1.0f;
	race_player_input(&s_race, &in);
	CHECK(in.throttle == 0.0f && in.brake == 0.0f && in.handbrake == 1);   /* held before the start */

	/* Countdown then running. */
	for (int i = 0; i < (int)(COUNTDOWN_SECONDS / DT) + 2; ++i)
		race_update(&s_race, &s_scenery, &def, &car, s_records, 0.0f, DT);
	CHECK(s_race.state == RACE_RUNNING);
	in.throttle = 1.0f;
	in.brake = 0.0f;
	race_player_input(&s_race, &in);
	CHECK(in.throttle == 1.0f);

	/* Cutting straight to the end does not count. */
	player_at(&car, &s_race, s_race.route.length - 2.0f);
	for (int i = 0; i < 40; ++i)
		race_update(&s_race, &s_scenery, &def, &car, s_records, 0.0f, DT);
	CHECK(s_race.state == RACE_RUNNING && s_race.cpNext == 0);

	/* Driving the whole route in order. */
	float dist = s_race.startLine;
	int lastCp = 0;
	while (s_race.state == RACE_RUNNING && dist < s_race.route.length + 50.0f) {
		dist += 30.0f * DT;
		player_at(&car, &s_race, fminf(dist, s_race.route.length));
		race_update(&s_race, &s_scenery, &def, &car, s_records, 0.0f, DT);
		CHECK(s_race.cpNext >= lastCp);
		lastCp = s_race.cpNext;
	}
	CHECK(s_race.state == RACE_FINISHED);
	CHECK(s_race.cpNext == s_race.cpCount);
	CHECK(s_race.finishTime > 0.0f);
	CHECK(s_race.newRecord);
	CHECK(s_race.ghostCount > 4 && s_race.ghostCount < GHOST_MAX);
	const F3DSRecord *rec = records_find(s_records, course->key);
	CHECK(rec && fabsf(rec->best - s_race.finishTime) < 1e-3f && rec->ghostCount == s_race.ghostCount);

	/* A slower second run keeps the record; a faster one replaces it. */
	CHECK(!records_offer(s_records, course->key, rec->best + 5.0f, 1, NULL, 0));
	CHECK(records_offer(s_records, course->key, rec->best - 1.0f, 2, NULL, 0));
	CHECK(records_find(s_records, course->key)->car == 2);

	/* The ghost of the saved run shows up in the next time trial. */
	CHECK(race_start(&s_race, &s_world, &s_net, course, RACE_MODE_TRIAL, 0, RACE_MEDIUM, 0, s_records, &ref, 0.0f));
	CHECK(s_race.best != NULL && s_race.bestBefore > 0.0f);
	F3DSOtherCar others[OTHERS_MAX];
	CHECK(race_others(&s_race, others, OTHERS_MAX, 0.0f) == 0 || others[0].ghost);
	race_stop(&s_race);
}

/* Opponents drive the course on their own. */

/* A slow car in the way: the driver pulls out to pass it, does not hit it,
 * and a driver on the easy level slips up now and then. */
static void behaviour(const F3DSCourse *course)
{
	F3DSVehicleDef def;
	catalog_def(1, &def);
	F3DSVehicleState car;
	memset(&car, 0, sizeof(car));
	F3DSGroundRef ref = { &s_world, 1e9f };
	CHECK(race_start(&s_race, &s_world, &s_net, course, RACE_MODE_RACE, 1, RACE_HARD, 1, NULL, &ref, 0.0f));
	for (int i = 0; i < (int)(COUNTDOWN_SECONDS / DT) + 2; ++i) {
		player_at(&car, &s_race, s_race.startLine + 40.0f);
		race_update(&s_race, &s_scenery, &def, &car, NULL, 0.0f, DT);
	}
	CHECK(s_race.state == RACE_RUNNING);
	float dist = racer(0)->progress + 30.0f;
	float nearest = 1e9f, widest = 0.0f;
	bool pulled = false, passed = false;
	for (int i = 0; i < (int)(30.0f / DT) && !passed && s_race.state == RACE_RUNNING; ++i) {
		dist += 6.0f * DT;
		player_at(&car, &s_race, dist);
		car.speed = 6.0f;
		race_update(&s_race, &s_scenery, &def, &car, NULL, 0.0f, DT);
		nearest = fminf(nearest, hypotf(racer(0)->car.pos.x - car.pos.x, racer(0)->car.pos.z - car.pos.z));
		pulled |= racer(0)->mood == 1;
		widest = fmaxf(widest, fabsf(racer(0)->lane));
		passed = racer(0)->progress > s_race.playerProgress + 5.0f;
	}
	CHECKF(pulled && widest > 1.0f, "no pull-out (widest %.2f)", widest);
	CHECKF(nearest > 1.8f, "touched the car ahead (%.2f m)", nearest);
	CHECK(passed);
	/* The easy level makes mistakes, which only last a moment. */
	CHECK(race_start(&s_race, &s_world, &s_net, course, RACE_MODE_RACE, 1, RACE_EASY, 1, NULL, &ref, 0.0f));
	bool slipped = false;
	for (int i = 0; i < (int)(40.0f / DT); ++i) {
		player_at(&car, &s_race, s_race.startLine - 6.0f);
		race_update(&s_race, &s_scenery, &def, &car, NULL, 0.0f, DT);
		if (s_race.state == RACE_RUNNING && racer(0)->mistake > 0.0f)
			slipped = true;
		CHECK(racer(0)->mistake <= 1.21f);
	}
	CHECK(slipped);
}

static float opponents(const F3DSCourse *course, int level, int count, float *worstAway)
{
	F3DSVehicleDef def;
	catalog_def(1, &def);
	F3DSVehicleState car;
	memset(&car, 0, sizeof(car));
	F3DSGroundRef ref = { &s_world, 1e9f };
	CHECK(race_start(&s_race, &s_world, &s_net, course, RACE_MODE_RACE, count, level, 1, NULL, &ref, 0.0f));
	CHECK(s_race.racerCount == count);
	/* Park the player at its grid slot. */
	float x, z, yaw;
	race_player_start(&s_race, &x, &z, &yaw);
	F3DSGround ground;
	groundref_make(&ground, &ref, 0.0f);
	physics_place(&def, &car, &ground, fvec3(x, 0.0f, z), yaw);
	for (int i = 0; i < count; ++i)
		CHECK(racer(i)->limit != NULL && racer(i)->carId >= 0);
	/* The grid: cars apart, on the road, facing along it. */
	for (int i = 0; i < count; ++i) {
		for (int j = i + 1; j < count; ++j)
			CHECK(hypotf(racer(i)->car.pos.x - racer(j)->car.pos.x, racer(i)->car.pos.z - racer(j)->car.pos.z) > 3.0f);
		CHECK(hypotf(racer(i)->car.pos.x - x, racer(i)->car.pos.z - z) > 3.0f);
	}
	float finishAt[RACE_AI_MAX];
	for (int i = 0; i < RACE_AI_MAX; ++i)
		finishAt[i] = -1.0f;
	const float limit = s_race.route.length / 7.0f + 60.0f;
	*worstAway = 0.0f;
	int steps = 0;
	bool allDone = false;
	while (!allDone && steps < (int)(limit / DT)) {
		race_update(&s_race, &s_scenery, &def, &car, NULL, 0.0f, DT);
		++steps;
		allDone = true;
		for (int i = 0; i < count; ++i) {
			F3DSRoadHit h;
			if (s_race.state == RACE_RUNNING && racer(i)->finishTime < 0.0f &&
			    world_tunnel_at(&s_world, racer(i)->car.pos.x, racer(i)->car.pos.z, racer(i)->car.pos.y, NULL, NULL) < 0 &&
			    world_road_nearest(&s_world, racer(i)->car.pos.x, racer(i)->car.pos.z, 60.0f, &h))
				*worstAway = fmaxf(*worstAway, h.distance);
			if (racer(i)->finishTime >= 0.0f && finishAt[i] < 0.0f)
				finishAt[i] = racer(i)->finishTime;
			if (racer(i)->finishTime < 0.0f)
				allDone = false;
			CHECK(isfinite(racer(i)->car.pos.x) && isfinite(racer(i)->car.speed));
		}
	}
	float mean = 0.0f;
	int done = 0;
	for (int i = 0; i < count; ++i)
		if (finishAt[i] > 0.0f) {
			mean += s_race.route.length / finishAt[i];
			++done;
		}
	CHECKF(done == count, "course %s level %d: %d of %d finished", course->name, level, done, count);
	/* Ranking: the player stood still, so it comes last. */
	CHECK(s_race.place == count + 1);
	F3DSOtherCar others[OTHERS_MAX];
	CHECK(race_others(&s_race, others, OTHERS_MAX, 0.5f) == count);
	race_stop(&s_race);
	return done ? mean / (float)done : 0.0f;
}

static void ranking(void)
{
	F3DSCourse c;
	memset(&c, 0, sizeof(c));
	c.length = 3000.0f;
	c.key = 0x1234abcdu;
	F3DSRankEntry f[RANK_MAX], g[RANK_MAX];
	int rank = -1;
	/* No time: five drivers, none of them the player, fastest first, always the same. */
	int n = course_ranking(&c, -1.0f, f, &rank);
	CHECK(n == RANK_RIVALS && rank == 0);
	for (int i = 0; i < n; i++)
		CHECK(!f[i].player && f[i].time > 60.0f && f[i].time < 400.0f && (i == 0 || f[i].time >= f[i - 1].time));
	int rank2;
	CHECK(course_ranking(&c, 0.0f, g, &rank2) == n && !memcmp(f, g, sizeof(f[0]) * (size_t)n));
	/* The player slots in by time: first, last and in between. */
	n = course_ranking(&c, f[0].time - 1.0f, g, &rank);
	CHECK(n == RANK_MAX && rank == 1 && g[0].player && !strcmp(g[0].name, "Vous"));
	n = course_ranking(&c, f[RANK_RIVALS - 1].time + 50.0f, g, &rank);
	CHECK(n == RANK_MAX && rank == RANK_MAX && g[RANK_MAX - 1].player);
	n = course_ranking(&c, (f[1].time + f[2].time) * 0.5f, g, &rank);
	CHECK(rank == 3 && g[2].player);
	for (int i = 1; i < n; i++)
		CHECK(g[i].time >= g[i - 1].time);
	/* A longer course takes longer, and another key shifts the times a little. */
	c.length = 6000.0f;
	course_ranking(&c, -1.0f, g, &rank);
	CHECK(g[0].time > f[0].time * 1.8f);
	c.length = 3000.0f;
	c.key = 0x9999u;
	course_ranking(&c, -1.0f, g, &rank);
	CHECK(fabsf(g[2].time - f[2].time) < f[2].time * 0.09f);
	/* Strange input does not break it. */
	CHECK(course_ranking(&c, NAN, g, &rank) == RANK_RIVALS && rank == 0);
	c.length = 0.0f;
	CHECK(course_ranking(&c, 10.0f, g, &rank) == RANK_MAX && rank == RANK_MAX);
}

/* A car that is hit turns and is marked where the blow landed: the player,
 * caught by an opponent that comes in at an angle. */
static bool bump(const F3DSCourse *course)
{
	F3DSVehicleDef def;
	catalog_def(1, &def);
	F3DSVehicleState car;
	memset(&car, 0, sizeof(car));
	F3DSGroundRef ref = { &s_world, 1e9f };
	CHECK(race_start(&s_race, &s_world, &s_net, course, RACE_MODE_RACE, 3, RACE_MEDIUM, 1, NULL,
		&ref, 0.0f));
	float x, z, yaw;
	race_player_start(&s_race, &x, &z, &yaw);
	F3DSGround ground;
	groundref_make(&ground, &ref, 0.0f);
	physics_place(&def, &car, &ground, fvec3(x, 0.0f, z), yaw);
	for (int i = 0; i < (int)(COUNTDOWN_SECONDS / DT) + 2 && s_race.state != RACE_RUNNING; ++i)
		race_update(&s_race, &s_scenery, &def, &car, NULL, 0.0f, DT);
	CHECK(s_race.state == RACE_RUNNING);

	/* The blow is set up in the frame of the first opponent, whichever way it
	 * heads, as if it were heading towards -z. */
	const float turn = wrap_angle(racer(0)->car.yaw - F3DS_PI);
	const float cs = cosf(turn), sn = sinf(turn);
#define TO_WORLD_X(x, z) ((x) * cs + (z) * sn)
#define TO_WORLD_Z(x, z) (-(x) * sn + (z) * cs)
#define TO_FOE_X(x, z) ((x) * cs - (z) * sn)
#define TO_FOE_Z(x, z) ((x) * sn + (z) * cs)
	/* Caught at the rear left of the first opponent, closing on it. */
	const FVec3 foe = racer(0)->car.pos;
	const float massB = racer(0)->def.mass;
	const float foeX = TO_FOE_X(racer(0)->car.vx, racer(0)->car.vz);
	const float foeZ = TO_FOE_Z(racer(0)->car.vx, racer(0)->car.vz);
	car.pos.y = foe.y;
	/* The bodies overlap by 0.4 m end to end and 0.9 m side to side, whatever
	 * their size: the shallowest way out is along the car, at its rear left. */
	const F3DSCarVisual *va = catalog_visual(1), *vb = catalog_visual(racer(0)->carId);
	const float offX = va->halfWidth + vb->halfWidth - 0.9f, offZ = va->halfLength + vb->halfLength - 0.4f;
	car.pos.x = foe.x + TO_WORLD_X(offX, offZ);
	car.pos.z = foe.z + TO_WORLD_Z(offX, offZ);
	car.vx = TO_WORLD_X(-6.0f, -9.0f);
	car.vz = TO_WORLD_Z(-6.0f, -9.0f);
	car.yawRate = 0.0f;
	car.impact = 0.0f;
	race_update(&s_race, &s_scenery, &def, &car, NULL, 0.0f, DT);

	float damage = 0.0f;
	for (int i = 0; i < 4; ++i)
		damage += car.damage[i];
	const float pvx = TO_FOE_X(car.vx, car.vz), pvz = TO_FOE_Z(car.vx, car.vz);
	const float fvx = TO_FOE_X(racer(0)->car.vx, racer(0)->car.vz);
	const float fvz = TO_FOE_Z(racer(0)->car.vx, racer(0)->car.vz);
	printf("  bump: yaw %.2f rad/s, player vx %.1f vz %.1f, impact %.1f, dent %d, damage %.3f\n",
		car.yawRate, pvx, pvz, car.impact, car.dentCount, damage);
	/* What one car loses the other gains: the blow is shared, not absorbed
	 * by whichever of the two the module happened to resolve. */
	const float along = def.mass * pvz + massB * fvz;
	const float before = def.mass * -9.0f + massB * foeZ;
	const float across = def.mass * pvx + massB * fvx;
	const float acrossBefore = def.mass * -6.0f + massB * foeX;
	printf("  bump: momentum along %.0f of %.0f, across %.0f of %.0f, foe vz %.1f\n",
		along, before, across, acrossBefore, fvz);
	CHECKF(fabsf(along - before) < 0.02f * fabsf(before), "along %.0f of %.0f", along, before);
	/* Sideways, the tyres of the two cars take part: some of it goes into the road. */
	CHECKF(fabsf(across - acrossBefore) < 0.18f * fabsf(acrossBefore), "across %.0f of %.0f",
		across, acrossBefore);
	CHECKF(fvz < -1.0f, "the other car barely moved: %f", fvz);
	CHECKF(fabsf(car.yawRate) > 0.05f, "the blow did not turn it: %f", car.yawRate);
	CHECKF(pvz > -7.0f, "still travelling at %f", pvz);
	CHECKF(car.impact > 5.0f, "impact %f", car.impact);
	CHECK(car.dentCount > 0 && damage > 0.0f);
	CHECK(car.hit.speed > 5.0f && car.hit.j > 0.0f);
	race_stop(&s_race);
	return true;
}

void test_race(void)
{
	/* The app sets the pace of the player's car for the whole process: start from none. */
	race_set_player_def(NULL);
	ranking();
	s_records = calloc(1, sizeof(*s_records));
	memset(&s_world, 0, sizeof(s_world));
	CHECK(world_generate(&s_world, 4u, 4u, 4, NULL, NULL));
	CHECK(roadnet_build(&s_net, &s_world));
	scenery_reset(&s_scenery, &s_world, false);
	courses();
	drift_tests();
	regions_test();
	gps_tests();
	if (s_list.count > 0) {
		/* The shortest course may be a drift one: the timed logic needs a plain race. */
		const int plain = course_nth_of_kind(&s_list, COURSE_ROAD, 0);
		logic(&s_list.course[plain >= 0 ? plain : 0]);
		float away;
		const int second = course_nth_of_kind(&s_list, COURSE_ROAD, 1);
		const F3DSCourse *c = &s_list.course[second >= 0 ? second : 0];
		const float easy = opponents(c, RACE_EASY, 3, &away);
		CHECKF(away < 14.0f, "easy opponents %.1f m off the road", away);
		const float hard = opponents(c, RACE_HARD, 3, &away);
		CHECKF(away < 30.0f, "hard opponents %.1f m off the road", away);
		printf("race: easy %.1f m/s, hard %.1f m/s on %s (%.0f m)\n", easy, hard, c->name, c->length);
		CHECK(easy > 8.0f);
		CHECK(hard > easy * 1.04f);   /* rivals are chosen by performance index: a slow field narrows the gap */
		bool bumped = false;
		for (int k = 0; !bumped && k < s_list.count; ++k)
			if (s_list.course[k].kind == COURSE_ROAD)
				bumped = bump(&s_list.course[k]);
		CHECK(bumped);
		behaviour(c);
	}
	drift_play();
	tyres_by_surface();
	/* Records on disk. */
	F3DSRecords *a = calloc(1, sizeof(*a)), *b = calloc(1, sizeof(*b));
	float ghost[3][3] = { { 1, 2, 3 }, { 4, 5, 6 }, { 7, 8, 9 } };
	CHECK(records_offer(a, 77u, 123.4f, 3, (const float (*)[3])ghost, 3));
	char path[512];
	snprintf(path, sizeof path, "%s/f3ds_records_test.bin", f3ds_test_tmp());
	CHECK(records_save(a, path) && records_load(b, path));
	CHECK(b->count == 1 && b->rec[0].key == 77u && b->rec[0].ghostCount == 3 && b->rec[0].ghost[2][1] == 8.0f);
	for (uint32_t k = 0; k < 10; ++k)
		records_offer(a, 100u + k, 50.0f + (float)k, 0, NULL, 0);
	CHECK(a->count == RECORD_MAX);
	free(a);
	free(b);
	free(s_records);
	roadnet_free(&s_net);
	world_free(&s_world);
}
