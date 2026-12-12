/* Driving on a generated island: relief, roads, water, ramps and obstacles. */
#include "test.h"
#include <math.h>
#include <string.h>
#include "app.h"

#define DT (1.0f / 60.0f)
#define NEAR_MAX 48

static F3DSApp s_app;       /* only its world and scenery are used */
static F3DSGround s_ground;

static float heading_of(float dx, float dz) { return atan2f(dx, dz); }

static void reset(F3DSVehicleDef *d, F3DSVehicleState *car, int id, float x, float z, float yaw)
{
	catalog_def(id, d);
	memset(car, 0, sizeof(*car));
	car->visualModelId = id;
	physics_place(d, car, &s_ground, fvec3(x, 0.0f, z), yaw);
}

/* One step exactly as the game does it. */
static void drive_step(const F3DSVehicleDef *d, F3DSVehicleState *car, const F3DSInputState *in)
{
	F3DSCollider near[NEAR_MAX];
	const int n = scenery_colliders(&s_app.scenery, car->pos.x, car->pos.z, 14.0f, near, NEAR_MAX);
	const F3DSVehicleState from = *car;
	physics_step(d, car, in, &s_ground, DT);
	collision_resolve_swept(d, car, near, n, from.pos, DT);
}

static bool near_ramp(float x, float z, float reach)
{
	const F3DSWorld *w = &s_app.world;
	for (int i = 0; i < w->rampCount; ++i)
		if (hypotf(x - w->ramps[i].x, z - w->ramps[i].z) < reach)
			return true;
	return false;
}

static void start(void)
{
	const F3DSWorld *w = &s_app.world;
	F3DSVehicleDef d;
	F3DSVehicleState car;
	for (int id = 0; id < F3DS_CAR_COUNT; ++id) {
		reset(&d, &car, id, w->spawnX, w->spawnZ, w->spawnYaw);
		F3DSInputState idle;
		memset(&idle, 0, sizeof(idle));
		for (int i = 0; i < 180; ++i)
			drive_step(&d, &car, &idle);
		CHECKF(hypotf(car.pos.x - w->spawnX, car.pos.z - w->spawnZ) < 1.0f, "seed %u car %d moved %f",
			w->seed, id, hypotf(car.pos.x - w->spawnX, car.pos.z - w->spawnZ));
		CHECK(fabsf(car.pos.y - world_height(w, car.pos.x, car.pos.z)) < 0.2f);
		CHECK(!car.airborne && car.impact == 0.0f && car.submerged == 0.0f);
		CHECK(car.surface == F3DS_SURFACE_ASPHALT);
	}
}

/* A simple driver follows a road centre line: steering sign, relief, road
 * clearance and the gearbox all have to work together. */
static void follow(int roadIndex, int id, float cruise)
{
	const F3DSWorld *w = &s_app.world;
	const F3DSRoad *road = &w->roads[roadIndex];
	const F3DSRoadSample *p = &w->samples[road->first];
	const int count = road->count < 140 ? road->count : 140;
	F3DSVehicleDef d;
	F3DSVehicleState car;
	reset(&d, &car, id, p[2].x, p[2].z, heading_of(p[3].x - p[2].x, p[3].z - p[2].z));
	F3DSInputState in;
	memset(&in, 0, sizeof(in));
	in.absEnabled = in.tcsEnabled = 1;
	int k = 2, hits = 0, frame = 0;
	float worst = 0.0f;
	for (; frame < 60 * 200 && k < count - 5; ++frame) {
		/* Closest sample ahead and the distance to the centre line. */
		float best = 1e9f;
		int now = k;
		for (int j = k; j < k + 4 && j < count - 1; ++j) {
			const float dx = p[j + 1].x - p[j].x, dz = p[j + 1].z - p[j].z;
			const float len2 = fmaxf(dx * dx + dz * dz, 1e-3f);
			const float t = clampf(((car.pos.x - p[j].x) * dx + (car.pos.z - p[j].z) * dz) / len2, 0.0f, 1.0f);
			const float off = hypotf(car.pos.x - p[j].x - t * dx, car.pos.z - p[j].z - t * dz);
			if (off < best) {
				best = off;
				now = j;
			}
		}
		k = now;
		worst = fmaxf(worst, best);
		if (best > 15.0f)
			break;
		const int ahead = 1 + (int)(fabsf(car.speed) * 0.06f);
		const F3DSRoadSample *aim = &p[k + 1 + ahead < count ? k + 1 + ahead : count - 1];
		const float want = heading_of(aim->x - car.pos.x, aim->z - car.pos.z);
		const float err = wrap_angle(want - car.yaw); /* positive = to the left */
		in.steer = clampf(-err * 2.4f, -1.0f, 1.0f);
		float bend = 0.0f;
		for (int j = k; j < k + 4 && j + 2 < count; ++j)
			bend += fabsf(wrap_angle(heading_of(p[j + 2].x - p[j + 1].x, p[j + 2].z - p[j + 1].z) -
				heading_of(p[j + 1].x - p[j].x, p[j + 1].z - p[j].z)));
		const float target = fmaxf(cruise / (1.0f + bend * 1.2f + fabsf(err)), 5.0f);
		in.throttle = car.speed < target ? 0.75f : 0.0f;
		in.brake = car.speed > target + 3.0f ? 0.5f : 0.0f;
		const bool flying = car.airborne;
		drive_step(&d, &car, &in);
		hits += !flying && car.impact > 3.0f && !near_ramp(car.pos.x, car.pos.z, 60.0f);
	}
	printf("  seed %u road %d car %d: %d/%d samples in %.0f s, max offset %.1f m, %d hard contacts\n",
		w->seed, roadIndex, id, k, count, frame * DT, worst, hits);
	CHECKF(k >= count - 5, "road %d: car reached %d of %d", roadIndex, k, count);
	CHECKF(worst < road_half_width(p->type) + 1.0f && hits == 0, "road %d offset %f hits %d",
		roadIndex, worst, hits);
}

static void roads(void)
{
	const F3DSWorld *w = &s_app.world;
	int driven = 0;
	for (int r = 0; r < w->roadCount && driven < 6; ++r) {
		const int type = w->samples[w->roads[r].first].type;
		if (w->roads[r].count < 60 || (type != F3DS_ROAD_MAIN && type != F3DS_ROAD_SECONDARY))
			continue;
		follow(r, driven % F3DS_CAR_COUNT, 18.0f);
		++driven;
	}
	CHECK(driven >= 4);
}

static void walls(void)
{
	const F3DSWorld *w = &s_app.world;
	int tried = 0, stopped = 0, through = 0;
	for (int i = 0; i < w->buildingCount && tried < 60; i += 7) {
		const F3DSBuilding *b = &w->buildings[i];
		if (b->kind != F3DS_BUILD_HOUSE && b->kind != F3DS_BUILD_BLOCK && b->kind != F3DS_BUILD_WAREHOUSE)
			continue;
		/* Straight at the middle of the front face. */
		const float s = sinf(b->yaw), c = cosf(b->yaw), from = b->hz + 7.0f;
		F3DSVehicleDef d;
		F3DSVehicleState car;
		reset(&d, &car, 0, b->x - s * from, b->z - c * from, b->yaw);
		if (fabsf(car.pos.y - b->y) > 1.5f)
			continue;
		++tried;
		physics_set_speed(&d, &car, tried % 2 ? 30.0f : 12.0f);
		car.gear = 2;
		F3DSInputState in;
		memset(&in, 0, sizeof(in));
		in.throttle = 1.0f;
		float impact = 0.0f, closest = 1e9f;
		for (int k = 0; k < 90; ++k) {
			drive_step(&d, &car, &in);
			impact = fmaxf(impact, car.impact);
			const float dx = car.pos.x - b->x, dz = car.pos.z - b->z;
			const float u = fabsf(dx * c - dz * s), v = fabsf(dx * s + dz * c);
			closest = fminf(closest, fmaxf(u - b->hx, v - b->hz));
		}
		CHECK(isfinite(car.pos.x) && isfinite(car.yawRate));
		stopped += impact > 2.0f;
		through += closest < 0.0f;
	}
	printf("  walls: %d of %d charges stopped, %d went inside\n", stopped, tried, through);
	CHECK(tried >= 30);
	CHECKF(through == 0, "%d cars inside a building", through);
	CHECK(stopped >= tried * 9 / 10);
}

static void ramps(void)
{
	const F3DSWorld *w = &s_app.world;
	int flew = 0;
	CHECK(w->rampCount >= 4);
	for (int i = 0; i < w->rampCount; ++i) {
		const F3DSRamp *r = &w->ramps[i];
		const float s = sinf(r->yaw), c = cosf(r->yaw);
		F3DSVehicleDef d;
		F3DSVehicleState car;
		reset(&d, &car, 0, r->x - s * 5.0f, r->z - c * 5.0f, r->yaw);
		physics_set_speed(&d, &car, 22.0f);
		car.gear = 3;
		F3DSInputState in;
		memset(&in, 0, sizeof(in));
		in.throttle = 0.6f;
		float top = -1e9f, air = 0.0f;
		for (int k = 0; k < 150; ++k) {
			drive_step(&d, &car, &in);
			top = fmaxf(top, car.pos.y - r->y);
			air = fmaxf(air, car.airTime);
		}
		flew += top > r->height * 0.8f && air > 0.2f; if (!(top > r->height * 0.8f && air > 0.2f)) printf("ramp %d top %f air %f end %f %f from %f %f speed %f y %f ry %f\n", i, top, air, car.pos.x, car.pos.z, r->x, r->z, car.speed, car.pos.y, r->y);
		CHECK(isfinite(car.pos.y) && top < r->height + 4.0f);

		/* Hitting the high side is a wall, not a teleport on top. */
		const float mx = r->x + s * r->length * 0.8f, mz = r->z + c * r->length * 0.8f;
		/* From the road side, towards the nearest edge of the road. */
		F3DSRoadHit hit;
		if (!world_road_search(w, mx, mz, &hit))
			continue;
		float nx = hit.x - mx, nz = hit.z - mz;
		const float len = fmaxf(hypotf(nx, nz), 1e-3f);
		nx /= len;
		nz /= len;
		reset(&d, &car, 0, mx + nx * (r->width * 0.5f + 2.4f), mz + nz * (r->width * 0.5f + 2.4f),
			heading_of(-nx, -nz));
		const float base = car.pos.y;
		physics_set_speed(&d, &car, 5.0f);
		memset(&in, 0, sizeof(in));
		float high = 0.0f;
		for (int k = 0; k < 40; ++k) {
			drive_step(&d, &car, &in);
			high = fmaxf(high, car.pos.y - base);
		}
		CHECKF(high < 0.6f, "ramp %d: side climb %f", i, high);
	}
	printf("  ramps: %d of %d launch the car\n", flew, w->rampCount);
	CHECK(flew == w->rampCount);
}

/* Reckless random driving from every place: never through the ground. */
static void wander(void)
{
	const F3DSWorld *w = &s_app.world;
	unsigned seed = 99u;
	int bad = 0, wet = 0;
	for (int site = 0; site < w->siteCount; ++site) {
		const F3DSSite *p = &w->sites[site];
		F3DSVehicleDef d;
		F3DSVehicleState car;
		reset(&d, &car, site % F3DS_CAR_COUNT, p->roadX, p->roadZ, p->roadYaw);
		F3DSInputState in;
		memset(&in, 0, sizeof(in));
		for (int i = 0; i < 60 * 40; ++i) {
			if (i % 50 == 0) {
				seed = seed * 1664525u + 1013904223u;
				in.throttle = (seed >> 8) % 4 ? 1.0f : 0.0f;
				in.brake = (seed >> 11) % 6 == 0;
				in.handbrake = (seed >> 14) % 9 == 0;
				in.steer = (float)((int)((seed >> 18) % 9) - 4) / 8.0f;
			}
			drive_step(&d, &car, &in);
			if (!isfinite(car.pos.x) || !isfinite(car.pos.y) || !isfinite(car.speed) ||
			    car.pos.y < world_terrain_height(w, car.pos.x, car.pos.z) - 1.0f) {
				++bad;
				break;
			}
			if (car.submerged > 2.0f) {
				++wet;
				break;
			}
		}
	}
	printf("  wandering: %d places, %d ended in water\n", w->siteCount, wet);
	CHECKF(bad == 0, "%d cars fell through the ground", bad);
}

static void water(void)
{
	const F3DSWorld *w = &s_app.world;
	F3DSVehicleDef d;
	F3DSVehicleState car;
	const float x = w->half - 200.0f, z = 0.0f;
	CHECK(world_water_level(w, x, z) == 0.0f && world_surface(w, x, z) == F3DS_SURFACE_WATER);
	reset(&d, &car, 0, x, z, 0.0f);
	F3DSInputState in;
	memset(&in, 0, sizeof(in));
	in.throttle = 1.0f;
	for (int i = 0; i < 300; ++i)
		drive_step(&d, &car, &in);
	CHECKF(car.submerged > 2.0f, "submerged %f, y %f", car.submerged, car.pos.y);
	CHECK(fabsf(car.speed) < 5.0f);
}

void test_world(void)
{
	static const uint32_t seeds[] = { 2027u, 5u, 77u };
	for (int i = 0; i < 3; ++i) {
		CHECK(world_generate(&s_app.world, seeds[i], seeds[i], WORLD_KM_DEFAULT, NULL, NULL));
		if (!s_app.world.height)
			return;
		s_app.worldReady = true;
		s_app.ground.world = &s_app.world;
		s_app.ground.y = 1e9f; /* open sky: ignore the vaults */
		scenery_reset(&s_app.scenery, &s_app.world, false);
		app_ground(&s_app, &s_ground);
		start();
		roads();
		ramps();
		if (i == 0) {
			walls();
			wander();
			water();
		}
		app_free(&s_app);
	}
}
