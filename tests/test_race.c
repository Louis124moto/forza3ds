/* Courses, race logic, opponents, records. */
#include "test.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "app.h"
#include "race.h"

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
	/* Shortest first. */
	for (int i = 1; i < s_list.count; ++i)
		CHECK(s_list.course[i].length >= s_list.course[i - 1].length);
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
static void bump(const F3DSCourse *course)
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

	/* Caught at the rear left of the first opponent, closing on it. */
	const FVec3 foe = racer(0)->car.pos;
	const float foeX = racer(0)->car.vx, foeZ = racer(0)->car.vz;
	const float massB = racer(0)->def.mass;
	car.pos.x = foe.x + 1.2f;
	car.pos.z = foe.z + 1.6f;
	car.vx = -6.0f;
	car.vz = -9.0f;
	car.yawRate = 0.0f;
	car.impact = 0.0f;
	race_update(&s_race, &s_scenery, &def, &car, NULL, 0.0f, DT);

	float damage = 0.0f;
	for (int i = 0; i < 4; ++i)
		damage += car.damage[i];
	printf("  bump: yaw %.2f rad/s, player vx %.1f vz %.1f, impact %.1f, dent %d, damage %.3f\n",
		car.yawRate, car.vx, car.vz, car.impact, car.dentCount, damage);
	/* What one car loses the other gains: the blow is shared, not absorbed
	 * by whichever of the two the module happened to resolve. */
	const float along = def.mass * car.vz + massB * racer(0)->car.vz;
	const float before = def.mass * -9.0f + massB * foeZ;
	const float across = def.mass * car.vx + massB * racer(0)->car.vx;
	const float acrossBefore = def.mass * -6.0f + massB * foeX;
	printf("  bump: momentum along %.0f of %.0f, across %.0f of %.0f, foe vz %.1f\n",
		along, before, across, acrossBefore, racer(0)->car.vz);
	CHECKF(fabsf(along - before) < 0.02f * fabsf(before), "along %.0f of %.0f", along, before);
	CHECKF(fabsf(across - acrossBefore) < 0.10f * fabsf(acrossBefore), "across %.0f of %.0f",
		across, acrossBefore);
	CHECKF(racer(0)->car.vz < -1.0f, "the other car barely moved: %f", racer(0)->car.vz);
	CHECKF(fabsf(car.yawRate) > 0.05f, "the blow did not turn it: %f", car.yawRate);
	CHECKF(car.vz > -7.0f, "still travelling at %f", car.vz);
	CHECKF(car.impact > 5.0f, "impact %f", car.impact);
	CHECK(car.dentCount > 0 && damage > 0.0f);
	CHECK(car.hit.speed > 5.0f && car.hit.j > 0.0f);
	race_stop(&s_race);
}

void test_race(void)
{
	ranking();
	s_records = calloc(1, sizeof(*s_records));
	memset(&s_world, 0, sizeof(s_world));
	CHECK(world_generate(&s_world, 4u, 4u, 4, NULL, NULL));
	CHECK(roadnet_build(&s_net, &s_world));
	scenery_reset(&s_scenery, &s_world, false);
	courses();
	if (s_list.count > 0) {
		logic(&s_list.course[0]);
		float away;
		const F3DSCourse *c = &s_list.course[s_list.count > 1 ? 1 : 0];
		const float easy = opponents(c, RACE_EASY, 3, &away);
		CHECKF(away < 14.0f, "easy opponents %.1f m off the road", away);
		const float hard = opponents(c, RACE_HARD, 3, &away);
		CHECKF(away < 14.0f, "hard opponents %.1f m off the road", away);
		printf("race: easy %.1f m/s, hard %.1f m/s on %s (%.0f m)\n", easy, hard, c->name, c->length);
		CHECK(easy > 8.0f);
		CHECK(hard > easy * 1.1f);
		bump(c);
	}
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
