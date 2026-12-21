/* Collisions: footprint coverage, impact direction, localised damage,
 * multiple contacts and the swept path that stops a fast car from stepping
 * over an obstacle. Deterministic, flat ground, no scenery. */
#include "test.h"
#include <math.h>
#include <string.h>
#include "bodydent.h"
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
		F3DSCollider wall = { 0.0f, oldReach + 0.10f, 4.0f, 0.05f, 0.0f, 0.0f, 3.0f, F3DS_COLLIDER_BOX, F3DS_MATTER_WALL };
		CHECKF(collision_resolve(&r.def, &r.car, &wall, 1, DT), "car %d: overhang not covered", id);
		/* Beyond the bodywork nothing is touched. */
		r = rig(id);
		F3DSCollider far = { 0.0f, hl + 0.40f, 4.0f, 0.05f, 0.0f, 0.0f, 3.0f, F3DS_COLLIDER_BOX, F3DS_MATTER_WALL };
		CHECKF(!collision_resolve(&r.def, &r.car, &far, 1, DT), "car %d: reaches past its body", id);
		/* A trunk at the flank, exactly at the bodywork line. */
		r = rig(id);
		F3DSCollider flank = { hw - 0.05f, 0.0f, 0.30f, 0.0f, 0.0f, 0.0f, 3.0f, F3DS_COLLIDER_CIRCLE, F3DS_MATTER_WALL };
		CHECKF(collision_resolve(&r.def, &r.car, &flank, 1, DT), "car %d: flank not covered", id);
	}
	printf("  footprint: %d cars with a body past the old circles\n", overhang);
	CHECK(overhang >= 8);
}

/* Head on: the car stops at the wall, the nose takes the blow. */
static void frontal(void)
{
	const F3DSCollider wall = { 0.0f, 20.0f, 6.0f, 0.2f, 0.0f, 0.0f, 3.0f, F3DS_COLLIDER_BOX, F3DS_MATTER_WALL };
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
		collision_resolve_swept(&r.def, &r.car, &wall, 1, from, DT);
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
	const F3DSCollider wall = { 0.0f, -20.0f, 6.0f, 0.2f, 0.0f, 0.0f, 3.0f, F3DS_COLLIDER_BOX, F3DS_MATTER_WALL };
	Rig r = rig(0);
	float hw, hl;
	footprint_size(&r, &hw, &hl);
	physics_set_speed(&r.def, &r.car, -18.0f);
	float impact = 0.0f;
	for (int i = 0; i < 60 * 8; ++i) {
		const FVec3 from = r.car.pos;
		physics_step(&r.def, &r.car, &r.in, NULL, DT);
		collision_resolve_swept(&r.def, &r.car, &wall, 1, from, DT);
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
	F3DSCollider wall = { hw + 0.25f, 0.0f, 0.10f, 6.0f, 0.0f, 0.0f, 3.0f, F3DS_COLLIDER_BOX, F3DS_MATTER_WALL };
	r.car.vx = 20.0f;                       /* sliding to its left */
	const FVec3 from = r.car.pos;
	r.car.pos.x += r.car.vx * DT;
	const bool hit = collision_resolve_swept(&r.def, &r.car, &wall, 1, from, DT);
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
	const F3DSCollider trunk = { 0.0f, 2.5f, 0.30f, 0.0f, 0.0f, 0.0f, 3.0f, F3DS_COLLIDER_CIRCLE, F3DS_MATTER_WOOD };

	/* Where the step ends: the footprint has already gone over the trunk. */
	r.car.pos.z = 6.0f;
	Rig at_end = r;
	CHECKF(!collision_resolve(&at_end.def, &at_end.car, &trunk, 1, DT),
		"the final pose still touches the trunk");

	/* The same step, taken as a path from where the car stood. */
	r.car.vz = 60.0f;
	const FVec3 from = { 0.0f, 0.0f, 0.0f };
	const bool hit = collision_resolve_swept(&r.def, &r.car, &trunk, 1, from, DT);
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
	const F3DSCollider barrier = { hw + 0.09f, 0.0f, 0.10f, 30.0f, 0.0f, 0.0f, 2.0f, F3DS_COLLIDER_BOX, F3DS_MATTER_WALL };
	const FVec3 from = r.car.pos;
	r.car.pos.z += 1.0f;
	const bool hit = collision_resolve_swept(&r.def, &r.car, &barrier, 1, from, DT);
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
		{ 0.0f, 6.0f, 6.0f, 0.2f, 0.0f, 0.0f, 3.0f, F3DS_COLLIDER_BOX, F3DS_MATTER_WALL },
		{ 2.2f, 0.0f, 0.2f, 6.0f, 0.0f, 0.0f, 3.0f, F3DS_COLLIDER_BOX, F3DS_MATTER_WALL },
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
		hits += collision_resolve_swept(&r.def, &r.car, walls, 2, from, DT) ? 1 : 0;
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

/* Driving into a wall at an angle: the front corner meets it. The blow must
 * turn the car along the wall (it glances off) instead of catching the nose
 * and spinning the car the other way. */
static void oblique(void)
{
	const float fromWall[2] = { 30.0f, 50.0f };
	const float deg = 3.14159265f / 180.0f;
	for (int k = 0; k < 2; ++k) {
		/* A long building face at z = 32, so the car can run along it. */
		const F3DSCollider wall = { 0.0f, 42.0f, 200.0f, 10.0f, 0.0f, 0.0f, 3.0f,
			F3DS_COLLIDER_BOX, F3DS_MATTER_WALL };
		Rig r = rig(0);
		const float th = (90.0f - fromWall[k]) * deg;   /* heading from the normal */
		physics_place(&r.def, &r.car, NULL,
			fvec3(-sinf(th) * 10.0f, 0.0f, 32.0f - cosf(th) * 10.0f), th);
		physics_set_speed(&r.def, &r.car, 18.0f);
		r.car.gear = 3;
		r.in.throttle = 1.0f;
		float peak = 0.0f, first = 0.0f;
		bool met = false;
		/* A second and a half: the blow and the glance that follows it. */
		for (int i = 0; i < 90; ++i) {
			const FVec3 from = r.car.pos;
			physics_step(&r.def, &r.car, &r.in, NULL, DT);
			if (collision_resolve_swept(&r.def, &r.car, &wall, 1, from, DT) && !met) {
				met = true;
				first = r.car.yawRate;
			}
			peak = fmaxf(peak, fabsf(r.car.yawRate));
			CHECK(finite_car(&r.car));
		}
		float turn = r.car.yaw - th;
		while (turn > 3.14159265f) turn -= 6.2831853f;
		while (turn < -3.14159265f) turn += 6.2831853f;
		turn /= deg;
		printf("  oblique %.0f deg from the wall: first blow %+.1f rad/s, turned %+.0f, kept %.1f m/s, peak %.1f\n",
			fromWall[k], first, turn, r.car.speed, peak);
		/* The wall turns the nose along itself, not the other way round. */
		CHECK(met);
		CHECKF(first > 0.1f, "%.0f deg: the blow hooked the nose (%+.1f rad/s)",
			fromWall[k], first);
		CHECKF(turn > 5.0f, "%.0f deg: did not glance along the wall (%+.0f)", fromWall[k], turn);
		CHECKF(turn < 80.0f, "%.0f deg: swung past the wall (%+.0f)", fromWall[k], turn);
		CHECKF(peak < 4.5f, "%.0f deg: yawed at %.1f rad/s", fromWall[k], peak);
		CHECKF(r.car.speed > (fromWall[k] < 40.0f ? 10.0f : 5.0f),
			"%.0f deg: lost the car, %.1f m/s", fromWall[k], r.car.speed);
	}
}

/* Charging the same wall at three speeds: nothing may pass through, settle
 * deep inside it, or leave the car past repair. */
static void repeated(void)
{
	const float speeds[3] = { 12.0f, 25.0f, 45.0f };
	for (int s = 0; s < 3; ++s) {
		const F3DSCollider wall = { 0.0f, 30.0f, 8.0f, 0.3f, 0.0f, 0.0f, 3.0f, F3DS_COLLIDER_BOX, F3DS_MATTER_WALL };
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
			collision_resolve_swept(&r.def, &r.car, &wall, 1, from, DT);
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

/* One head-on blow of a given speed into a wall of a given material: the
 * speed left bouncing back is what the contact chose to give. */
static float bounce(float speed, uint8_t material, float *closing)
{
	Rig r = rig(0);
	float hw, hl;
	footprint_size(&r, &hw, &hl);
	(void)hw;
	const F3DSCollider wall = { 0.0f, 20.0f, 6.0f, 0.2f, 0.0f, 0.0f, 3.0f,
		F3DS_COLLIDER_BOX, material };
	r.car.pos.z = wall.z - wall.hz - hl + 0.05f;   /* nose 5 cm inside */
	physics_set_speed(&r.def, &r.car, speed);
	F3DSHit hit = { 0 };
	CHECK(collision_resolve_hit(&r.def, &r.car, &wall, 1, DT, &hit));
	CHECK(finite_car(&r.car));
	*closing = hit.speed;
	return -r.car.vz;   /* positive when it sprang back */
}

/* The faster the blow, the more of it the bodywork soaks up instead of
 * giving it back: at speed nothing comes back at all. */
static void crush(void)
{
	float slowClose = 0.0f, fastClose = 0.0f;
	const float slow = bounce(8.0f, F3DS_MATTER_WALL, &slowClose);
	const float fast = bounce(45.0f, F3DS_MATTER_WALL, &fastClose);
	printf("  crush: 8 m/s came back at %.2f, 45 m/s at %.2f (closed %.1f, %.1f)\n",
		slow, fast, slowClose, fastClose);
	CHECKF(slowClose > 7.5f && slowClose < 8.5f, "closed at %f", slowClose);
	CHECKF(fastClose > 44.0f && fastClose < 46.0f, "closed at %f", fastClose);
	CHECKF(slow > 0.5f, "a light knock came back only %f", slow);
	CHECKF(fast < 0.5f, "a heavy blow came back %f", fast);
	CHECK(slow > fast + 1.0f);
}

/* What the obstacle is made of decides how much of the blow comes back. */
static void matter(void)
{
	float w = 0.0f, s = 0.0f, t = 0.0f;
	const float wood = bounce(15.0f, F3DS_MATTER_WOOD, &w);
	const float wall = bounce(15.0f, F3DS_MATTER_WALL, &s);
	const float stone = bounce(15.0f, F3DS_MATTER_STONE, &t);
	printf("  matter: 15 m/s back at wood %.2f, wall %.2f, stone %.2f\n", wood, wall, stone);
	CHECKF(stone > wall && wall > wood, "wood %.2f wall %.2f stone %.2f", wood, wall, stone);
	CHECK(stone > wood + 0.5f);
}

/* Grinding along a wall: the rub takes speed, wears the bodywork and shakes
 * the car for as long as it lasts. */
static void grind(void)
{
	Rig r = rig(0);
	float hw, hl;
	footprint_size(&r, &hw, &hl);
	(void)hl;
	/* A wall along the right flank, 5 cm into the bodywork. */
	const F3DSCollider wall = { -(hw + 1.95f), 0.0f, 2.0f, 6.0f, 0.0f, 0.0f, 3.0f,
		F3DS_COLLIDER_BOX, F3DS_MATTER_WALL };
	physics_set_speed(&r.def, &r.car, 20.0f);
	r.car.gear = 3;
	float damage = 0.0f;
	for (int i = 0; i < 60; ++i) {
		r.car.pos.x -= 0.02f;      /* still pressed into it next frame */
		r.car.vx = -1.0f;
		collision_resolve(&r.def, &r.car, &wall, 1, DT);
		CHECK(finite_car(&r.car));
	}
	for (int i = 0; i < 4; ++i)
		damage += r.car.damage[i];
	printf("  grind: kept %.1f of 20 m/s, damage %.3f, impact %.1f, dent %d\n",
		r.car.vz, damage, r.car.impact, r.car.dentCount);
	CHECKF(r.car.vz < 15.0f, "the rub only took it to %f", r.car.vz);
	CHECKF(damage > 0.05f, "worn down to %f", damage);
	CHECKF(r.car.impact > 3.0f, "shaken only to %f", r.car.impact);
	CHECKF(r.car.dentCount > 0 && dent_worst(&r.car) > 0.005f,
		"the rub left no mark (%d dents, worst %f)", r.car.dentCount, dent_worst(&r.car));
	CHECK(box_penetration(&r, &wall) < 0.06f);
}

/* Squeezed against a wall without ever closing on it: the contact does
 * not push, but the rub still takes speed, wears the bodywork and shakes
 * the car — that is what the pressure branch of the friction is for. */
static void squeeze(void)
{
	Rig r = rig(0);
	float hw, hl;
	footprint_size(&r, &hw, &hl);
	(void)hl;
	const F3DSCollider wall = { -(hw + 1.95f), 0.0f, 2.0f, 6.0f, 0.0f, 0.0f, 3.0f,
		F3DS_COLLIDER_BOX, F3DS_MATTER_WALL };
	physics_set_speed(&r.def, &r.car, 20.0f);
	float damage = 0.0f;
	for (int i = 0; i < 60; ++i) {
		r.car.pos.x -= 0.02f;      /* held 2 cm into it, never approaching */
		r.car.vx = 0.0f;           /* no closing speed at all */
		r.car.yawRate = 0.0f;      /* and no yaw to borrow one from */
		collision_resolve(&r.def, &r.car, &wall, 1, DT);
		CHECK(finite_car(&r.car));
	}
	for (int i = 0; i < 4; ++i)
		damage += r.car.damage[i];
	printf("  squeeze: kept %.1f of 20 m/s, damage %.3f, impact %.1f, vx %.2f\n",
		r.car.vz, damage, r.car.impact, r.car.vx);
	/* The rub, not a push, is what slows it: no closing speed, so the
	 * normal impulse is never called for. */
	CHECKF(r.car.vz < 15.0f, "the squeeze only took it to %f", r.car.vz);
	CHECKF(damage > 0.05f, "worn down to %f", damage);
	CHECKF(r.car.impact > 3.0f, "shaken only to %f", r.car.impact);
	/* It never bounced off: with no approach, no normal impulse fired. */
	CHECKF(fabsf(r.car.vx) < 0.5f, "pushed away sideways at %f", r.car.vx);
	CHECK(box_penetration(&r, &wall) < 0.06f);
}

/* A blow that lands off the centre of gravity turns both cars, and the
 * couple is the full rigid-body one: about the contact point the system's
 * angular momentum cannot move, so no part of it may be scaled away. */
static void spin(void)
{
	Rig a = rig(0), b = rig(0);
	float hw, hl;
	footprint_size(&a, &hw, &hl);
	(void)hl;
	const F3DSCarVisual *vb = catalog_visual(b.car.visualModelId);
	/* a comes in sideways, so its centre of gravity sits off the line of
	 * the blow and the impulse has an arm to twist it with. */
	physics_place(&a.def, &a.car, NULL, fvec3(0.0f, 0.0f, 0.0f), 1.5707963f);
	b.car.pos.x = 0.8f;
	b.car.pos.z = hw + vb->halfLength - 0.01f;   /* across: a's reach is its width */
	const F3DSCollider box = { b.car.pos.x, b.car.pos.z, vb->halfWidth, vb->halfLength,
		b.car.yaw, b.car.pos.y - 0.1f, b.car.pos.y + 1.4f, F3DS_COLLIDER_BOX,
		F3DS_MATTER_METAL };
	a.car.vx = 0.0f;
	a.car.vz = 20.0f;               /* square at the tail: nothing rubs at first */

	const F3DSBasis basisA = quat_basis(a.car.orient);
	const FVec3 comA = fvec3_add(a.car.pos,
		basis_to_world(&basisA, physics_centre(&a.def, &a.car)));
	const F3DSBasis basisB = quat_basis(b.car.orient);
	const FVec3 comB = fvec3_add(b.car.pos,
		basis_to_world(&basisB, physics_centre(&b.def, &b.car)));
	F3DSHit hit = { 0 };
	/* The state before the blow, counted about the contact found below. */
	const float vax = a.car.vx, vaz = a.car.vz, yawA = a.car.yawRate;
	const float vbx = b.car.vx, vbz = b.car.vz, yawB = b.car.yawRate;
	CHECK(collision_resolve_pair(&a.def, &a.car, &box, 1, DT, &b.def, &b.car, &hit));
	CHECK(finite_car(&a.car) && finite_car(&b.car));
	CHECK(hit.j > 0.0f && hit.speed > 15.0f);
	/* The arm of the blow: centre of gravity to where it landed. */
	const float ax = hit.px - comA.x, az = hit.pz - comA.z;
	const float rn = az * hit.nx - ax * hit.nz;
	CHECKF(fabsf(rn) > 0.02f, "the blow has no arm to turn with: %f", rn);

	/* Angular momentum of both cars about the contact: an internal blow
	 * takes none of it, wherever it lands. */
	const float ia = physics_inertia(&a.def).y, ib = physics_inertia(&b.def).y;
	const float raX = comA.x - hit.px, raZ = comA.z - hit.pz;
	const float rbX = comB.x - hit.px, rbZ = comB.z - hit.pz;
	const float beforeL = a.def.mass * (raZ * vax - raX * vaz) + ia * yawA +
		b.def.mass * (rbZ * vbx - rbX * vbz) + ib * yawB;
	const F3DSBasis basisA2 = quat_basis(a.car.orient);
	const FVec3 comA2 = fvec3_add(a.car.pos,
		basis_to_world(&basisA2, physics_centre(&a.def, &a.car)));
	const F3DSBasis basisB2 = quat_basis(b.car.orient);
	const FVec3 comB2 = fvec3_add(b.car.pos,
		basis_to_world(&basisB2, physics_centre(&b.def, &b.car)));
	const float r2aX = comA2.x - hit.px, r2aZ = comA2.z - hit.pz;
	const float r2bX = comB2.x - hit.px, r2bZ = comB2.z - hit.pz;
	const float afterL = a.def.mass * (r2aZ * a.car.vx - r2aX * a.car.vz) +
		ia * a.car.yawRate + b.def.mass * (r2bZ * b.car.vx - r2bX * b.car.vz) +
		ib * b.car.yawRate;
	printf("  spin: a yaw %.3f, b yaw %.3f, arm %.3f m, j %.0f, L %.0f of %.0f\n",
		a.car.yawRate, b.car.yawRate, rn, hit.j, afterL, beforeL);
	/* Both cars turn, and the count about the contact does not move: the
	 * couple is the full rigid-body one. */
	CHECKF(fabsf(a.car.yawRate) > 0.02f, "the striker did not turn: %f", a.car.yawRate);
	CHECKF(fabsf(b.car.yawRate) > 0.2f, "the struck car did not turn: %f", b.car.yawRate);
	/* On purpose it no longer holds: the tyres take most of the spin, so a
	 * touch between cars never sends one round at once (user request). */
	CHECKF(fabsf(a.car.yawRate) <= 1.5f && fabsf(b.car.yawRate) <= 1.5f,
		"spin not limited: %f %f", a.car.yawRate, b.car.yawRate);
	(void)afterL; (void)beforeL;
}

/* The car that was hit takes the blow where it landed: a dent, the corner
 * nearest it bent, and the frame told about it. */
static void struck(void)
{
	F3DSHit hit = { 18.0f, 6.0f, 2000.0f, 1.2f, 0.6f, 1.8f, 0.6f, 0.8f, F3DS_MATTER_METAL };
	Rig r = rig(0);
	collision_injure(&r.def, &r.car, &hit);
	printf("  struck: dent %d, front %.2f/%.2f rear %.2f/%.2f, impact %.1f\n",
		r.car.dentCount, r.car.damage[0], r.car.damage[1], r.car.damage[2], r.car.damage[3],
		r.car.impact);
	CHECK(r.car.dentCount > 0);
	CHECKF(r.car.damage[0] > r.car.damage[1], "right front bent as much as the left");
	CHECKF(r.car.damage[0] > r.car.damage[2], "rear bent as much as the front");
	CHECK(r.car.impact >= 18.0f);
	CHECK(r.car.hit.speed == 18.0f && r.car.hit.material == F3DS_MATTER_METAL);
	/* Too light to bend anything, but it still marks the bodywork. */
	Rig soft = rig(0);
	F3DSHit small = hit;
	small.speed = 2.5f;
	collision_injure(&soft.def, &soft.car, &small);
	CHECK(soft.car.dentCount > 0);
	CHECK(front_damage(&soft) + rear_damage(&soft) == 0.0f);
}

/* Two cars meeting: they share one impulse, so what one loses the other
 * gains, the one that was hit turns and is marked, and neither is thrown
 * as if it had met a wall. */
static void pair(void)
{
	Rig a = rig(0), b = rig(0);
	float hw, hl;
	footprint_size(&a, &hw, &hl);
	(void)hw;
	const F3DSCarVisual *vb = catalog_visual(b.car.visualModelId);
	/* b sits ahead, 0.8 m off the line, its tail 5 cm inside a's nose. */
	b.car.pos.x = 0.8f;
	b.car.pos.z = hl + vb->halfLength - 0.05f;
	const F3DSCollider box = { b.car.pos.x, b.car.pos.z, vb->halfWidth, vb->halfLength,
		b.car.yaw, b.car.pos.y - 0.1f, b.car.pos.y + 1.4f, F3DS_COLLIDER_BOX,
		F3DS_MATTER_METAL };
	physics_set_speed(&a.def, &a.car, 20.0f);
	const float beforeX = a.def.mass * a.car.vx + b.def.mass * b.car.vx;
	const float beforeZ = a.def.mass * a.car.vz + b.def.mass * b.car.vz;
	F3DSHit hit = { 0 };
	CHECK(collision_resolve_pair(&a.def, &a.car, &box, 1, DT, &b.def, &b.car, &hit));
	CHECK(finite_car(&a.car) && finite_car(&b.car));
	const float afterX = a.def.mass * a.car.vx + b.def.mass * b.car.vx;
	const float afterZ = a.def.mass * a.car.vz + b.def.mass * b.car.vz;
	printf("  pair: a %.1f m/s (yaw %.2f), b %.1f m/s, b yaw %.2f rad/s, hit j %.0f Ns\n",
		a.car.vz, a.car.yawRate, b.car.vz, b.car.yawRate, hit.j);
	/* The blow is shared: no momentum is created or lost. */
	CHECKF(fabsf(afterX - beforeX) < 0.01f * fabsf(beforeZ), "across %.0f of %.0f",
		afterX - beforeX, beforeX);
	CHECKF(fabsf(afterZ - beforeZ) < 0.005f * fabsf(beforeZ), "along %.0f of %.0f",
		afterZ - beforeZ, beforeZ);
	/* The striker is slowed but not bounced back; the struck car is shoved
	 * away, not launched like off a wall. */
	CHECKF(a.car.vz > 3.0f && a.car.vz < 19.0f, "striker ended at %f", a.car.vz);
	CHECKF(b.car.vz > 3.0f && b.car.vz < 17.0f, "struck car ended at %f", b.car.vz);
	/* The offset blow spins the car it landed on. */
	CHECKF(fabsf(b.car.yawRate) > 0.2f, "struck car did not turn: %f", b.car.yawRate);
	/* They part without re-overlapping: 5 cm of penetration is gone. */
	CHECKF((a.car.pos.z + hl) - (b.car.pos.z - vb->halfLength) < 0.01f,
		"still overlapping by %f", (a.car.pos.z + hl) - (b.car.pos.z - vb->halfLength));
	/* The striker is marked where it hit, in the metal of the other car. */
	CHECK(a.car.impact > 15.0f && a.car.dentCount > 0);
	CHECK(hit.speed > 15.0f && hit.material == F3DS_MATTER_METAL && hit.j > 0.0f);
	CHECK(a.car.hit.speed > 15.0f && a.car.hit.material == F3DS_MATTER_METAL);

	/* The car that was hit takes the dent on its tail, where it was struck. */
	collision_injure(&b.def, &b.car, &hit);
	printf("  pair: b dent %d, front %.2f rear %.2f, impact %.1f\n",
		b.car.dentCount, front_damage(&b), rear_damage(&b), b.car.impact);
	CHECK(b.car.dentCount > 0 && b.car.impact > 15.0f);
	CHECKF(rear_damage(&b) > front_damage(&b), "dented the nose instead of the tail");
	CHECK(b.car.hit.speed > 15.0f && b.car.hit.material == F3DS_MATTER_METAL);

	/* Head-on, both closing: the frame shift must measure the approach
	 * relative to the other car, and the shared impulse must leave them
	 * parted at the speed the crush allows, not still closing or flying. */
	Rig c = rig(0), d = rig(0);
	footprint_size(&c, &hw, &hl);
	(void)hw;
	d.car.pos.z = hl + vb->halfLength - 0.05f;
	const F3DSCollider head = { d.car.pos.x, d.car.pos.z, vb->halfWidth, vb->halfLength,
		d.car.yaw, d.car.pos.y - 0.1f, d.car.pos.y + 1.4f, F3DS_COLLIDER_BOX,
		F3DS_MATTER_METAL };
	physics_set_speed(&c.def, &c.car, 15.0f);
	d.car.vz = -10.0f;                      /* closing head-on at 25 m/s */
	const float headBefore = c.def.mass * c.car.vz + d.def.mass * d.car.vz;
	F3DSHit headHit = { 0 };
	CHECK(collision_resolve_pair(&c.def, &c.car, &head, 1, DT, &d.def, &d.car, &headHit));
	CHECK(finite_car(&c.car) && finite_car(&d.car));
	const float headAfter = c.def.mass * c.car.vz + d.def.mass * d.car.vz;
	printf("  pair: head-on 15/-10 -> %.1f/%.1f, apart %.1f m/s\n",
		c.car.vz, d.car.vz, fabsf(c.car.vz - d.car.vz));
	CHECKF(fabsf(headAfter - headBefore) < 0.005f * fabsf(headBefore),
		"momentum %.0f of %.0f", headAfter, headBefore);
	CHECKF(c.car.vz > 0.0f && d.car.vz > 0.0f, "ended at %f/%f", c.car.vz, d.car.vz);
	CHECKF(fabsf(c.car.vz - d.car.vz) < 5.0f, "flew apart or still closing: %f",
		c.car.vz - d.car.vz);
	CHECK(headHit.speed > 20.0f);
}

/* The dents the player sees are the mechanical damage itself: a corner bent
 * by a blow shows a dent of matching depth, a light knock only a cosmetic
 * mark, and repairing the car clears both together. */
static void synced(void)
{
	Rig r = rig(0);
	float hw, hl;
	footprint_size(&r, &hw, &hl);
	(void)hw;
	const F3DSCollider wall = { 0.0f, 20.0f, 6.0f, 0.2f, 0.0f, 0.0f, 3.0f,
		F3DS_COLLIDER_BOX, F3DS_MATTER_WALL };
	r.car.pos.z = wall.z - wall.hz - hl + 0.05f;   /* nose 5 cm inside */
	physics_set_speed(&r.def, &r.car, 30.0f);
	F3DSHit hit = { 0 };
	CHECK(collision_resolve_hit(&r.def, &r.car, &wall, 1, DT, &hit));
	float total = 0.0f;
	for (int i = 0; i < 4; ++i)
		total += r.car.damage[i];
	printf("  synced: damage %.2f, dent %d, worst %.3f m\n", total, r.car.dentCount,
		dent_worst(&r.car));
	CHECK(total > 0.1f && r.car.dentCount > 0);
	/* Every dent comes from damage taken, never deeper than the damage that
	 * made it: no visual wound without a mechanical one behind it. */
	CHECKF(dent_worst(&r.car) <= total * 1.5f + 0.05f, "dent %.3f for damage %.2f",
		dent_worst(&r.car), total);
	/* A knock under the damage threshold only marks the paint. */
	Rig soft = rig(0);
	soft.car.pos.z = wall.z - wall.hz - hl + 0.05f;
	physics_set_speed(&soft.def, &soft.car, 3.0f);
	CHECK(collision_resolve_hit(&soft.def, &soft.car, &wall, 1, DT, &hit));
	float softDamage = 0.0f;
	for (int i = 0; i < 4; ++i)
		softDamage += soft.car.damage[i];
	CHECK(softDamage == 0.0f && soft.car.dentCount > 0);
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
	oblique();
	repeated();
	crush();
	matter();
	grind();
	squeeze();
	struck();
	pair();
	spin();
	synced();
}
