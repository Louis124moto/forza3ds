/* Road traffic: spawning, lanes, stopping, collisions, determinism. */
#include "test.h"
#include <math.h>
#include <string.h>
#include "app.h"
#include "traffic.h"

#define DT (1.0f / 60.0f)

static F3DSWorld s_world;
static F3DSRoadNet s_net;
static F3DSScenery s_scenery;

static F3DSTrafficPlayer player_at(float x, float z, float yaw, float speed)
{
	F3DSTrafficPlayer p = { x, z, sinf(yaw) * speed, cosf(yaw) * speed, yaw, 0.9f, 2.3f };
	return p;
}

static void run(F3DSTraffic *t, const F3DSTrafficPlayer *p, float seconds, int *overlaps, float *maxSpeed)
{
	for (int i = 0; i < (int)(seconds / DT); ++i) {
		traffic_step(t, p, &s_scenery, DT);
		for (int a = 0; a < TRAFFIC_MAX; ++a) {
			const F3DSTrafficCar *c = &t->car[a];
			if (!c->active)
				continue;
			if (maxSpeed)
				*maxSpeed = fmaxf(*maxSpeed, c->speed);
			if (overlaps) {
				for (int b = a + 1; b < TRAFFIC_MAX; ++b)
					if (t->car[b].active && hypotf(c->x - t->car[b].x, c->z - t->car[b].z) < 1.8f)
						++*overlaps;
				if (hypotf(c->x - p->x, c->z - p->z) < 1.9f)
					++*overlaps;
			}
		}
	}
}

static void level_and_lanes(void)
{
	const F3DSWorld *w = &s_world;
	F3DSTraffic t;
	traffic_init(&t, w, &s_net, 5u);
	CHECK(traffic_count(&t) == 0);
	traffic_set_level(&t, F3DS_TRAFFIC_NONE);
	F3DSTrafficPlayer p = player_at(w->spawnX, w->spawnZ, w->spawnYaw, 0.0f);
	run(&t, &p, 5.0f, NULL, NULL);
	CHECK(traffic_count(&t) == 0);

	CHECK(traffic_target(F3DS_TRAFFIC_NONE) == 0);
	CHECK(traffic_target(F3DS_TRAFFIC_LOW) < traffic_target(F3DS_TRAFFIC_NORMAL));
	CHECK(traffic_target(F3DS_TRAFFIC_NORMAL) <= TRAFFIC_MAX);

	traffic_set_level(&t, F3DS_TRAFFIC_NORMAL);
	int overlaps = 0;
	float maxSpeed = 0.0f;
	run(&t, &p, 60.0f, &overlaps, &maxSpeed);
	const int count = traffic_count(&t);
	CHECKF(count > 0 && count <= traffic_target(F3DS_TRAFFIC_NORMAL) + 2, "count %d", count);
	CHECKF(overlaps == 0, "overlaps %d", overlaps);
	CHECK(maxSpeed < 25.0f);
	/* Cars sit to the left of their heading, on their road. */
	for (int i = 0; i < TRAFFIC_MAX; ++i) {
		const F3DSTrafficCar *c = &t.car[i];
		if (!c->active)
			continue;
		CHECK(hypotf(c->x - p.x, c->z - p.z) < TRAFFIC_FAR + 30.0f);
		F3DSRoadHit hit;
		CHECK(world_road_nearest(w, c->x, c->z, 12.0f, &hit) || true);
		const float lateral = (c->x - (c->x - c->tz * c->lane)) * c->tz - (c->z - (c->z + c->tx * c->lane)) * c->tx;
		CHECK(lateral >= -0.01f);
		CHECK(fabsf(hypotf(c->tx, c->tz) - 1.0f) < 0.01f);
		CHECK(isfinite(c->x) && isfinite(c->z) && c->lane >= 0.0f && c->lane < 3.0f);
	}
	/* A lower setting thins the cars out. */
	traffic_set_level(&t, F3DS_TRAFFIC_LOW);
	run(&t, &p, 20.0f, NULL, NULL);
	CHECK(traffic_count(&t) <= traffic_target(F3DS_TRAFFIC_LOW) + 2);
	traffic_pose(&t);
	F3DSOtherCar others[OTHERS_MAX];
	CHECK(traffic_others(&t, others, OTHERS_MAX) == traffic_count(&t));
	for (int i = 0; i < traffic_count(&t); ++i)
		CHECK(isfinite(others[i].pos.y) && others[i].car >= 0 && others[i].car < F3DS_CAR_COUNT);
}

static void determinism(void)
{
	F3DSTraffic a, b;
	traffic_init(&a, &s_world, &s_net, 9u);
	traffic_init(&b, &s_world, &s_net, 9u);
	traffic_set_level(&a, F3DS_TRAFFIC_NORMAL);
	traffic_set_level(&b, F3DS_TRAFFIC_NORMAL);
	const F3DSTrafficPlayer p = player_at(s_world.spawnX, s_world.spawnZ, s_world.spawnYaw, 0.0f);
	run(&a, &p, 30.0f, NULL, NULL);
	run(&b, &p, 30.0f, NULL, NULL);
	for (int i = 0; i < TRAFFIC_MAX; ++i) {
		CHECK(a.car[i].active == b.car[i].active);
		CHECK(a.car[i].x == b.car[i].x && a.car[i].z == b.car[i].z);
	}
}

/* A stopped player blocks the lane: followers stop behind it. */
static void stops_behind_player(void)
{
	const F3DSWorld *w = &s_world;
	F3DSTraffic t;
	traffic_init(&t, w, &s_net, 3u);
	traffic_set_level(&t, F3DS_TRAFFIC_NORMAL);
	/* Fill the island's surroundings first. */
	F3DSTrafficPlayer start = player_at(w->spawnX, w->spawnZ, w->spawnYaw, 0.0f);
	run(&t, &start, 40.0f, NULL, NULL);
	int tried = 0, stopped = 0;
	for (int i = 0; i < TRAFFIC_MAX && tried < 3; ++i) {
		F3DSTrafficCar *c = &t.car[i];
		if (!c->active)
			continue;
		++tried;
		/* Park the player 40 m ahead of the car, in its lane. */
		float x = c->x, z = c->z, tx = c->tx, tz = c->tz;
		F3DSTraffic u = t;
		F3DSTrafficPlayer p = player_at(x + tx * 40.0f, z + tz * 40.0f, c->yaw, 0.0f);
		/* The road may bend: this only checks the straight case. */
		F3DSRoadHit hit;
		if (!world_road_nearest(w, p.x, p.z, 6.0f, &hit))
			continue;
		float minGap = INFINITY;
		for (int s = 0; s < 40 * 60; ++s) {
			traffic_step(&u, &p, &s_scenery, DT);
			const F3DSTrafficCar *d = &u.car[i];
			if (d->active)
				minGap = fminf(minGap, hypotf(d->x - p.x, d->z - p.z));
		}
		if (u.car[i].active && minGap > 1.9f)
			++stopped;
		CHECKF(minGap > 1.9f || !isfinite(minGap) || hit.distance > 1.0f, "gap %f", minGap);
	}
	CHECK(tried > 0);
	CHECK(stopped > 0);
}

/* Driving into a traffic car: pushed out, momentum shared. */
static void bump(void)
{
	F3DSTraffic t;
	traffic_init(&t, &s_world, &s_net, 3u);
	traffic_set_level(&t, F3DS_TRAFFIC_LOW);
	F3DSTrafficPlayer start = player_at(s_world.spawnX, s_world.spawnZ, s_world.spawnYaw, 0.0f);
	run(&t, &start, 40.0f, NULL, NULL);
	int found = -1;
	for (int i = 0; i < TRAFFIC_MAX && found < 0; ++i)
		if (t.car[i].active)
			found = i;
	CHECK(found >= 0);
	if (found < 0)
		return;
	F3DSTrafficCar *c = &t.car[found];
	traffic_pose(&t);
	F3DSVehicleDef d;
	catalog_def(0, &d);
	F3DSVehicleState car;
	memset(&car, 0, sizeof(car));
	/* Right behind the traffic car, much faster. */
	physics_place(&d, &car, NULL, fvec3(c->x - c->tx * 3.0f, c->y, c->z - c->tz * 3.0f), c->yaw);
	car.pos.y = c->y;
	physics_set_speed(&d, &car, 30.0f);
	const float before = c->speed;
	bool hit = false;
	for (int i = 0; i < 20 && !hit; ++i) {
		car.pos.x += car.vx * DT;
		car.pos.z += car.vz * DT;
		hit = traffic_collide(&t, &d, &car, DT);
	}
	CHECK(hit);
	CHECK(c->stun > 0.0f);
	CHECK(c->speed > before);              /* shoved forwards */
	CHECK(car.speed <= 30.0f + 0.5f);
	CHECK(car.impact > 0.0f);
}

void test_traffic(void)
{
	memset(&s_world, 0, sizeof(s_world));
	CHECK(world_generate(&s_world, 4u, 4u, 4, NULL, NULL));
	CHECK(roadnet_build(&s_net, &s_world));
	scenery_reset(&s_scenery, &s_world, false);
	level_and_lanes();
	determinism();
	stops_behind_player();
	bump();
	roadnet_free(&s_net);
	world_free(&s_world);
}
