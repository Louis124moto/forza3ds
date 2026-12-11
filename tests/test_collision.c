/* Collisions: footprint coverage, impact direction, localised damage,
 * multiple contacts and the swept path that stops a fast car from stepping
 * over an obstacle. Deterministic, flat ground, no scenery. */
#include "test.h"
#include <math.h>
#include <string.h>
#include "catalog.h"
#include "physics.h"

#define DT (1.0f / 60.0f)

typedef struct {
	F3DSVehicleDef def;
	F3DSVehicleState car;
	F3DSInputState in;
} Rig;

static Rig rig(int id)
{
	Rig r;
	memset(&r, 0, sizeof(r));
	catalog_def(id, &r.def);
	r.car.visualModelId = id;
	/* Facing +Z, on flat ground at the origin. */
	physics_place(&r.def, &r.car, NULL, fvec3(0.0f, 0.0f, 0.0f), 0.0f);
	return r;
}

/* Footprint of a car as the collision module defines it: the bodywork the
 * player sees, never smaller than the wheelbase and track. */
static void footprint_size(const Rig *r, float *hw, float *hl)
{
	const F3DSCarVisual *v = catalog_visual(r->car.visualModelId);
	*hw = fmaxf(r->def.trackWidth * 0.5f + 0.15f, v->halfWidth);
	*hl = fmaxf(r->def.wheelBase * 0.5f + 0.75f, v->halfLength);
}

/* Penetration of the footprint into a box collider, m: 0 when clear.
 * Written from the geometry alone, to check the module against it. */
static float box_penetration(const Rig *r, const F3DSCollider *o)
{
	float hw, hl;
	footprint_size(r, &hw, &hl);
	const float ux = sinf(r->car.yaw), uz = cosf(r->car.yaw);
	const float lx = uz, lz = -ux;
	const float cx = r->car.pos.x, cz = r->car.pos.z;
	const float c = cosf(o->yaw), s = sinf(o->yaw);
	const float ax0 = s, az0 = c, ax1 = c, az1 = -s;
	const float dx = o->x - cx, dz = o->z - cz;
	const float axes[4][2] = { { ux, uz }, { lx, lz }, { ax0, az0 }, { ax1, az1 } };
	float deepest = 1e9f;
	for (int k = 0; k < 4; ++k) {
		const float nx = axes[k][0], nz = axes[k][1];
		const float ra = hl * fabsf(nx * ux + nz * uz) + hw * fabsf(nx * lx + nz * lz);
		const float rb = o->hz * fabsf(nx * ax0 + nz * az0) + o->hx * fabsf(nx * ax1 + nz * az1);
		const float sep = fabsf(dx * nx + dz * nz) - (ra + rb);
		if (sep > 0.0f)
			return 0.0f;
		deepest = fminf(deepest, -sep);
	}
	return deepest;
}

static float front_damage(const Rig *r)
{
	return r->car.damage[0] + r->car.damage[1];
}

static float rear_damage(const Rig *r)
{
	return r->car.damage[2] + r->car.damage[3];
}

static bool finite_car(const F3DSVehicleState *s)
{
	const float v[] = { s->pos.x, s->pos.y, s->pos.z, s->vx, s->vy, s->vz, s->yaw, s->yawRate,
		s->omega.x, s->omega.y, s->omega.z };
	for (unsigned i = 0; i < sizeof(v) / sizeof(v[0]); ++i)
		if (!isfinite(v[i]))
			return false;
	return true;
}

/* The old footprint was three circles reaching wheelBase / 2 + 0.75 along
 * the centreline: every body whose nose or tail overhangs that must still be
 * met, and nothing may be met beyond the bodywork. */
static void nose_coverage(void)
{
	int overhang = 0;
	for (int id = 0; id < F3DS_CAR_COUNT; ++id) {
		Rig r = rig(id);
		float hw, hl;
		footprint_size(&r, &hw, &hl);
		const float oldReach = r.def.wheelBase * 0.5f + 0.75f;
		if (hl < oldReach + 0.15f)
			continue;   /* this body fitted inside the old circles */
		++overhang;
		/* A wall in the overhang: past the old circles, inside the bodywork. */
		F3DSCollider wall = { 0.0f, oldReach + 0.10f, 4.0f, 0.05f, 0.0f, 0.0f, 3.0f, F3DS_COLLIDER_BOX };
		CHECKF(collision_resolve(&r.def, &r.car, &wall, 1), "car %d: overhang not covered", id);
		/* Beyond the bodywork nothing is touched. */
		r = rig(id);
		F3DSCollider far = { 0.0f, hl + 0.40f, 4.0f, 0.05f, 0.0f, 0.0f, 3.0f, F3DS_COLLIDER_BOX };
		CHECKF(!collision_resolve(&r.def, &r.car, &far, 1), "car %d: reaches past its body", id);
		/* A trunk at the flank, exactly at the bodywork line. */
		r = rig(id);
		F3DSCollider flank = { hw - 0.05f, 0.0f, 0.30f, 0.0f, 0.0f, 0.0f, 3.0f, F3DS_COLLIDER_CIRCLE };
		CHECKF(collision_resolve(&r.def, &r.car, &flank, 1), "car %d: flank not covered", id);
	}
	printf("  footprint: %d cars with a body past the old circles\n", overhang);
	CHECK(overhang >= 8);
}

/* Head on: the car stops at the wall, the nose takes the blow. */
static void frontal(void)
{
	const F3DSCollider wall = { 0.0f, 20.0f, 6.0f, 0.2f, 0.0f, 0.0f, 3.0f, F3DS_COLLIDER_BOX };
	Rig r = rig(0);
	float hw, hl;
	footprint_size(&r, &hw, &hl);
	physics_set_speed(&r.def, &r.car, 25.0f);
	r.car.gear = 3;
	r.in.throttle = 1.0f;
	float impact = 0.0f;
	float deepest = 0.0f;
	int steps = 0;
	for (; steps < 60 * 8; ++steps) {
		const FVec3 from = r.car.pos;
		physics_step(&r.def, &r.car, &r.in, NULL, DT);
		collision_resolve_swept(&r.def, &r.car, &wall, 1, from);
		impact = fmaxf(impact, r.car.impact);
		deepest = fmaxf(deepest, box_penetration(&r, &wall));
		CHECK(finite_car(&r.car));
	}
	const float face = wall.z - wall.hz;
	printf("  frontal: impact %.1f m/s, deepest %.3f m, nose %.2f, tail %.2f, %d steps\n",
		impact, deepest, front_damage(&r), rear_damage(&r), steps);
	CHECKF(impact > 8.0f, "impact %f", impact);
	CHECKF(deepest < 0.05f, "wall reached %f m inside", deepest);
	CHECKF(front_damage(&r) > rear_damage(&r) + 0.05f, "nose %f tail %f",
		front_damage(&r), rear_damage(&r));
	CHECK(front_damage(&r) > 0.1f);
	/* Stopped in front of the wall, not standing in it. */
	CHECK(r.car.pos.z + hl < face + 0.05f);
	CHECK(r.car.speed < 15.0f);
}

/* Reversing into the same wall: the tail takes the blow instead. Coasting,
 * no pedal, so the gearbox stays out of the way. */
static void rearward(void)
{
	const F3DSCollider wall = { 0.0f, -20.0f, 6.0f, 0.2f, 0.0f, 0.0f, 3.0f, F3DS_COLLIDER_BOX };
	Rig r = rig(0);
	float hw, hl;
	footprint_size(&r, &hw, &hl);
	physics_set_speed(&r.def, &r.car, -18.0f);
	float impact = 0.0f;
	for (int i = 0; i < 60 * 8; ++i) {
		const FVec3 from = r.car.pos;
		physics_step(&r.def, &r.car, &r.in, NULL, DT);
		collision_resolve_swept(&r.def, &r.car, &wall, 1, from);
		impact = fmaxf(impact, r.car.impact);
		CHECK(finite_car(&r.car));
	}
	printf("  rearward: impact %.1f m/s, nose %.2f, tail %.2f\n",
		impact, front_damage(&r), rear_damage(&r));
	CHECK(impact > 6.0f);
	CHECKF(rear_damage(&r) > front_damage(&r) + 0.05f, "nose %f tail %f",
		front_damage(&r), rear_damage(&r));
	/* The tail stops at the wall face, not past it. */
	CHECKF(r.car.pos.z - hl > -20.0f - 0.2f - 0.05f, "tail at %f", r.car.pos.z - hl);
}

/* Into the left flank: the left wheels bend, the right ones stay straight. */
static void sideways(void)
{
	Rig r = rig(0);
	float hw, hl;
	footprint_size(&r, &hw, &hl);
	/* The wall stands across the way the car is pushed; its inner face is at
	 * hw + 0.15, and one frame of the slide carries the flank into it. */
	F3DSCollider wall = { hw + 0.25f, 0.0f, 0.10f, 6.0f, 0.0f, 0.0f, 3.0f, F3DS_COLLIDER_BOX };
	r.car.vx = 20.0f;                       /* sliding to its left */
	const FVec3 from = r.car.pos;
	r.car.pos.x += r.car.vx * DT;
	const bool hit = collision_resolve_swept(&r.def, &r.car, &wall, 1, from);
	const float left = r.car.damage[0] + r.car.damage[2];
	const float right = r.car.damage[1] + r.car.damage[3];
	printf("  sideways: hit %d, left %.2f, right %.2f, deepest %.3f m\n",
		hit, left, right, box_penetration(&r, &wall));
	CHECK(hit);
	CHECKF(left > right + 0.05f, "left %f right %f", left, right);
	CHECK(left > 0.1f);
	CHECKF(box_penetration(&r, &wall) < 0.05f, "%f m inside the wall",
		box_penetration(&r, &wall));
	CHECK(finite_car(&r.car));
}

/* A thin trunk on the way, and a step long enough to land past it: the pose
 * alone would miss it, the path must not. */
static void swept_path(void)
{
	Rig r = rig(0);
	float hw, hl;
	footprint_size(&r, &hw, &hl);
	const F3DSCollider trunk = { 0.0f, 2.5f, 0.30f, 0.0f, 0.0f, 0.0f, 3.0f, F3DS_COLLIDER_CIRCLE };

	/* Where the step ends: the footprint has already gone over the trunk. */
	r.car.pos.z = 6.0f;
	Rig at_end = r;
	CHECKF(!collision_resolve(&at_end.def, &at_end.car, &trunk, 1),
		"the final pose still touches the trunk");

	/* The same step, taken as a path from where the car stood. */
	r.car.vz = 60.0f;
	const FVec3 from = { 0.0f, 0.0f, 0.0f };
	const bool hit = collision_resolve_swept(&r.def, &r.car, &trunk, 1, from);
	printf("  swept: hit %d, stopped at z %.2f of a 6.00 m step (body ends %.2f)\n",
		hit, r.car.pos.z, r.car.pos.z + hl);
	CHECK(hit);
	CHECKF(r.car.pos.z < 1.0f, "ran on to z %f", r.car.pos.z);
	CHECKF(r.car.pos.z + hl < 2.5f - 0.30f + 0.05f, "ended inside the trunk");
	CHECK(finite_car(&r.car));
}

/* Along a barrier already touching the flank: the sweep must not freeze the
 * car, there is no speed being carried into it. */
static void grazing(void)
{
	Rig r = rig(0);
	float hw, hl;
	footprint_size(&r, &hw, &hl);
	/* Inner face a hair inside the flank, so they touch along the whole run. */
	const F3DSCollider barrier = { hw + 0.09f, 0.0f, 0.10f, 30.0f, 0.0f, 0.0f, 2.0f, F3DS_COLLIDER_BOX };
	const FVec3 from = r.car.pos;
	r.car.pos.z += 1.0f;
	const bool hit = collision_resolve_swept(&r.def, &r.car, &barrier, 1, from);
	printf("  grazing: hit %d, advanced to z %.2f, deepest %.3f m\n",
		hit, r.car.pos.z, box_penetration(&r, &barrier));
	CHECK(hit);
	CHECKF(r.car.pos.z > 0.9f, "frozen at z %f", r.car.pos.z);
	CHECKF(box_penetration(&r, &barrier) < 0.02f, "still %f m inside", box_penetration(&r, &barrier));
}

/* Into a corner: the front and the flank meet in the same step and both must
 * be settled, without ending up inside either wall. */
static void corner(void)
{
	const F3DSCollider walls[2] = {
		{ 0.0f, 6.0f, 6.0f, 0.2f, 0.0f, 0.0f, 3.0f, F3DS_COLLIDER_BOX },
		{ 2.2f, 0.0f, 0.2f, 6.0f, 0.0f, 0.0f, 3.0f, F3DS_COLLIDER_BOX },
	};
	Rig r = rig(0);
	float hw, hl;
	footprint_size(&r, &hw, &hl);
	physics_set_speed(&r.def, &r.car, 20.0f);
	r.car.gear = 3;
	r.in.throttle = 1.0f;
	r.car.vx = 6.0f;                       /* angled into the corner */
	int hits = 0;
	float worst = 0.0f;
	for (int i = 0; i < 60 * 6; ++i) {
		const FVec3 from = r.car.pos;
		physics_step(&r.def, &r.car, &r.in, NULL, DT);
		hits += collision_resolve_swept(&r.def, &r.car, walls, 2, from) ? 1 : 0;
		worst = fmaxf(worst, box_penetration(&r, &walls[0]));
		worst = fmaxf(worst, box_penetration(&r, &walls[1]));
		CHECK(finite_car(&r.car));
	}
	printf("  corner: %d contacts, deepest %.3f m, end %.1f, %.1f\n",
		hits, worst, r.car.pos.x, r.car.pos.z);
	CHECK(hits > 0);
	CHECKF(worst < 0.06f, "ended %f m inside a wall", worst);
	CHECK(r.car.pos.z < 6.0f && r.car.pos.x < 2.2f);
}

/* Charging the same wall at three speeds: nothing may pass through, settle
 * deep inside it, or leave the car past repair. */
static void repeated(void)
{
	const float speeds[3] = { 12.0f, 25.0f, 45.0f };
	for (int s = 0; s < 3; ++s) {
		const F3DSCollider wall = { 0.0f, 30.0f, 8.0f, 0.3f, 0.0f, 0.0f, 3.0f, F3DS_COLLIDER_BOX };
		Rig r = rig(0);
		float hw, hl;
		footprint_size(&r, &hw, &hl);
		physics_set_speed(&r.def, &r.car, speeds[s]);
		r.car.gear = 3;
		r.in.throttle = 1.0f;
		float deepest = 0.0f;
		for (int i = 0; i < 60 * 12; ++i) {
			const FVec3 from = r.car.pos;
			physics_step(&r.def, &r.car, &r.in, NULL, DT);
			collision_resolve_swept(&r.def, &r.car, &wall, 1, from);
			deepest = fmaxf(deepest, box_penetration(&r, &wall));
			CHECK(finite_car(&r.car));
		}
		float total = 0.0f;
		for (int i = 0; i < 4; ++i)
			total += r.car.damage[i];
		printf("  repeated %2.0f m/s: deepest %.3f m, end speed %.1f, damage %.2f, dent %d\n",
			speeds[s], deepest, r.car.speed, total, r.car.dentCount);
		CHECKF(deepest < 0.06f, "%f m/s: %f m inside", speeds[s], deepest);
		/* Held against the wall, not hammering through it. */
		CHECKF(r.car.speed < 15.0f, "%f m/s: still at %f", speeds[s], r.car.speed);
		CHECKF(r.car.pos.z + hl < 30.0f - 0.3f + 0.05f, "%f m/s: nose at %f",
			speeds[s], r.car.pos.z + hl);
		CHECK(total <= 4.0f);
	}
}

void test_collision(void)
{
	printf("collision\n");
	nose_coverage();
	frontal();
	rearward();
	sideways();
	swept_path();
	grazing();
	corner();
	repeated();
}
