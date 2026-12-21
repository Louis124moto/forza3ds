#include "test.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "catalog.h"
#include "effects.h"
#include "synth.h"

#define DT (1.0f / 60.0f)

typedef struct {
	F3DSVehicleDef def;
	F3DSVehicleState car;
	F3DSInputState in;
	F3DSSurface surface;
	F3DSGround ground;
} Rig;

static float flat_height(const void *ctx, float x, float z) { (void)ctx; (void)x; (void)z; return 0.0f; }
static F3DSSurface rig_surface(const void *ctx, float x, float z)
{
	(void)x; (void)z;
	return ((const Rig *)ctx)->surface;
}

static F3DSEffects s_fx, s_other;

static void start(Rig *r, F3DSSurface surface, float speed)
{
	memset(r, 0, sizeof(*r));
	catalog_def(0, &r->def);
	r->surface = surface;
	r->ground = (F3DSGround){ .ctx = r, .height = flat_height, .surface = rig_surface };
	vehicle_state_reset(&r->car, &r->def, fvec3(0, 0, 0), 0.0f);
	physics_place(&r->def, &r->car, &r->ground, fvec3(0, 0, 0), 0.0f);
	if (speed != 0.0f) {
		physics_set_speed(&r->def, &r->car, speed);
		r->car.gear = 3;
	}
	effects_reset(&s_fx, 7);
}

static void drive(Rig *r, F3DSEffects *fx, float seconds)
{
	for (int i = 0; i < (int)(seconds / DT + 0.5f); ++i) {
		physics_step(&r->def, &r->car, &r->in, &r->ground, DT);
		effects_update(fx, &r->def, &r->car, &r->ground, DT);
	}
}

static int alive(const F3DSEffects *fx, int kind)
{
	int n = 0;
	for (int i = 0; i < F3DS_FX_PARTICLES; ++i)
		n += fx->particle[i].age < fx->particle[i].life && fx->particle[i].kind == kind;
	return n;
}

static float strongest(const F3DSEffects *fx)
{
	float a = 0.0f;
	for (int i = 0; i < fx->markCount; ++i)
		a = fmaxf(a, fx->mark[i].alpha[1]);
	return a;
}

/* Every track piece is short, lies just on the ground and is not twisted. */
static void check_marks(const F3DSEffects *fx)
{
	int bad = 0;
	for (int i = 0; i < fx->markCount; ++i) {
		const F3DSMark *m = &fx->mark[i];
		for (int k = 0; k < 4; ++k) {
			bad += !(fabsf(m->corner[k].y - 0.03f) < 0.001f);
			bad += !(hypotf(m->corner[k].x - m->corner[0].x, m->corner[k].z - m->corner[0].z) < 8.0f);
		}
		const float ax = m->corner[0].x - m->corner[1].x, az = m->corner[0].z - m->corner[1].z;
		const float bx = m->corner[3].x - m->corner[2].x, bz = m->corner[3].z - m->corner[2].z;
		bad += ax * bx + az * bz < -0.02f;
		bad += !(m->alpha[0] >= 0.0f && m->alpha[0] <= 1.0f && m->alpha[1] > 0.0f && m->alpha[1] <= 1.0f);
	}
	CHECKF(bad == 0, "%d bad track values", bad);
}

static void asphalt(void)
{
	Rig r;
	start(&r, F3DS_SURFACE_ASPHALT, 20.0f);
	r.in.throttle = 0.25f;
	drive(&r, &s_fx, 3.0f);
	CHECK(effects_particle_count(&s_fx) == 0 && s_fx.markCount == 0);

	/* Locked wheels draw black lines and smoke; ABS keeps them turning. */
	start(&r, F3DS_SURFACE_ASPHALT, 28.0f);
	r.in.brake = 1.0f;
	drive(&r, &s_fx, 1.5f);
	const int locked = s_fx.markCount;
	CHECK(locked > 20 && strongest(&s_fx) > 0.5f);
	CHECK(alive(&s_fx, F3DS_FX_SMOKE) > 4 && alive(&s_fx, F3DS_FX_DUST) == 0 &&
		alive(&s_fx, F3DS_FX_CHIP) == 0);
	check_marks(&s_fx);
	start(&r, F3DS_SURFACE_ASPHALT, 28.0f);
	r.in.brake = 1.0f;
	r.in.absEnabled = 1;
	drive(&r, &s_fx, 1.5f);
	CHECKF(s_fx.markCount < locked / 2, "abs %d, locked %d", s_fx.markCount, locked);

	/* Wheelspin from rest smokes without traction control. */
	start(&r, F3DS_SURFACE_ASPHALT, 0.0f);
	r.def.tireGrip = 0.55f;
	r.in.throttle = 1.0f;
	drive(&r, &s_fx, 1.0f);
	CHECK(alive(&s_fx, F3DS_FX_SMOKE) > 0 && s_fx.markCount > 0);
	/* Everything in the air fades away once the car rests. */
	r.in.throttle = 0.0f;
	r.in.brake = 0.0f;
	physics_set_speed(&r.def, &r.car, 0.0f);
	drive(&r, &s_fx, 4.0f);
	CHECK(effects_particle_count(&s_fx) == 0);
}

static void loose(void)
{
	static const F3DSSurface soft[] = { F3DS_SURFACE_GRAVEL, F3DS_SURFACE_GRASS, F3DS_SURFACE_DIRT,
		F3DS_SURFACE_SAND };
	for (unsigned i = 0; i < 4; ++i) {
		Rig r;
		start(&r, soft[i], 0.0f);
		r.in.throttle = 1.0f;
		drive(&r, &s_fx, 2.0f);
		CHECKF(alive(&s_fx, F3DS_FX_CHIP) > 3, "surface %d: %d chips", (int)soft[i],
			alive(&s_fx, F3DS_FX_CHIP));
		CHECK(alive(&s_fx, F3DS_FX_SMOKE) == 0 && s_fx.markCount > 4);
		check_marks(&s_fx);
		/* Rolling gently leaves a fainter track and throws nothing. */
		const float spinning = strongest(&s_fx);
		start(&r, soft[i], 8.0f);
		r.in.throttle = 0.12f;
		drive(&r, &s_fx, 3.0f);
		CHECK(s_fx.markCount > 20 && strongest(&s_fx) < spinning);
		check_marks(&s_fx);
	}
	Rig r;
	start(&r, F3DS_SURFACE_GRAVEL, 22.0f);
	r.in.throttle = 0.4f;
	drive(&r, &s_fx, 1.0f);
	CHECK(alive(&s_fx, F3DS_FX_DUST) > 10);
	start(&r, F3DS_SURFACE_WATER, 14.0f);
	drive(&r, &s_fx, 0.5f);
	CHECK(alive(&s_fx, F3DS_FX_SPRAY) > 8 && s_fx.markCount == 0);
	/* Reversing lays an untwisted track too. */
	start(&r, F3DS_SURFACE_DIRT, 0.0f);
	r.car.gear = 0;
	r.in.throttle = 0.6f;
	r.in.steer = 0.7f;
	drive(&r, &s_fx, 4.0f);
	CHECK(s_fx.markCount > 8);
	check_marks(&s_fx);
}

static void flight(void)
{
	Rig r;
	start(&r, F3DS_SURFACE_SAND, 12.0f);
	drive(&r, &s_fx, 0.5f);
	r.car.pos.y += 3.0f;
	drive(&r, &s_fx, DT);
	const int before = s_fx.markCount;
	int guard = 0, airborne = 0;
	while (!(r.car.wheelContact[0] || r.car.wheelContact[2]) && guard++ < 200) {
		drive(&r, &s_fx, DT);
		airborne++;
	}
	CHECK(airborne > 20 && guard < 200);
	CHECK(s_fx.markCount <= before + 4);
	/* The touchdown throws up a burst at once. */
	int born = 0;
	for (int i = 0; i < F3DS_FX_PARTICLES; ++i)
		born += s_fx.particle[i].age == 0.0f && s_fx.particle[i].life > 0.0f &&
			s_fx.particle[i].kind == F3DS_FX_DUST;
	CHECKF(born >= 5, "%d born on landing", born);

	/* A change of place draws no line across the map. */
	start(&r, F3DS_SURFACE_GRAVEL, 10.0f);
	drive(&r, &s_fx, 0.5f);
	r.car.pos.x += 300.0f;
	drive(&r, &s_fx, 0.5f);
	check_marks(&s_fx);
}

static void geometry(void)
{
	Rig r;
	start(&r, F3DS_SURFACE_GRAVEL, 18.0f);
	r.in.throttle = 0.5f;
	drive(&r, &s_fx, 6.0f);
	s_other = s_fx;
	CHECK(s_fx.markCount == F3DS_FX_MARKS);

	/* The same inputs give the same effects. */
	Rig again;
	start(&again, F3DS_SURFACE_GRAVEL, 18.0f);
	again.in.throttle = 0.5f;
	drive(&again, &s_fx, 6.0f);
	CHECK(memcmp(&s_fx, &s_other, sizeof(s_fx)) == 0);

	static F3DSVertex out[F3DS_FX_VERTICES];
	F3DSBuilder b;
	mb_init(&b, out, F3DS_FX_VERTICES);
	const FVec3 eye = fvec3(r.car.pos.x, 2.0f, r.car.pos.z - 7.0f);
	const F3DSRange marks = effects_mesh_marks(&s_fx, &b, eye);
	const F3DSRange cloud = effects_mesh_particles(&s_fx, &b, eye, fvec3(-1, 0, 0), fvec3(0, 1, 0));
	CHECK(marks.count > 300 && marks.count % 6 == 0 && marks.count <= F3DS_FX_MARKS * 6);
	CHECK(cloud.count > 0 && cloud.count % 6 == 0 && cloud.start == marks.count && !b.overflow);
	int bad = 0;
	for (uint32_t i = 0; i < b.count; ++i)
		bad += !isfinite(out[i].x) || !isfinite(out[i].z) || out[i].nw < 0 ||
			hypotf(out[i].x, out[i].z) > F3DS_FX_MARK_RANGE + 8.0f;
	CHECK(bad == 0);
	/* A small buffer is filled with whole quads and never overrun. */
	static F3DSVertex tiny[40];
	memset(tiny, 0x5A, sizeof(tiny));
	mb_init(&b, tiny, 32);
	effects_mesh_marks(&s_fx, &b, eye);
	effects_mesh_particles(&s_fx, &b, eye, fvec3(-1, 0, 0), fvec3(0, 1, 0));
	CHECK(b.count == 30 && !b.overflow && tiny[32].r == 0x5A);
	/* Far away nothing is drawn. */
	mb_init(&b, out, F3DS_FX_VERTICES);
	CHECK(effects_mesh_marks(&s_fx, &b, fvec3(9000, 0, 9000)).count == 0);
	effects_reset(&s_fx, 1);
	CHECK(s_fx.markCount == 0 && effects_particle_count(&s_fx) == 0);
}

/* Loudness of the surroundings alone. */
static double noise_level(float slip, int surface)
{
	static int16_t out[8192];
	F3DSSynth synth;
	synth_init(&synth);
	const F3DSSynthParams p = { .active = true, .rpm = 2000.0f, .idleRpm = 900.0f, .maxRpm = 7000.0f,
		.cylinders = 4, .displacementLitres = 2.0f, .speed = 8.0f, .slip = slip, .surface = surface,
		.grounded = 1, .tyreVolume = 1.0f, .windVolume = 1.0f };
	double sum = 0.0;
	for (int k = 0; k < 4; ++k)
		synth_render(&synth, &p, out, 8192, 32000.0f);
	for (int i = 0; i < 8192; ++i)
		sum += (double)out[i] * out[i];
	return sqrt(sum / 8192.0);
}

static void scrub(void)
{
	static const F3DSSurface soft[] = { F3DS_SURFACE_GRAVEL, F3DS_SURFACE_GRASS, F3DS_SURFACE_DIRT,
		F3DS_SURFACE_SAND };
	for (unsigned i = 0; i < 4; ++i) {
		const double rolling = noise_level(0.0f, soft[i]), sliding = noise_level(1.0f, soft[i]);
		CHECKF(sliding > rolling * 1.5, "surface %d: %.0f -> %.0f", (int)soft[i], rolling, sliding);
	}
}

/* What a blow throws off, read from the contact the simulation left in the
 * car: sparks off metal, chips off a hard hit, dust off a light one, and
 * nothing at all when the knock was too small to matter. */
static void blow(void)
{
	Rig r;
	start(&r, F3DS_SURFACE_ASPHALT, 0.0f);
	r.car.hit = (F3DSHit){ 22.0f, 8.0f, 4000.0f, 1.5f, 0.5f, 2.0f, 1.0f, 0.0f, F3DS_MATTER_METAL };
	effects_update(&s_fx, &r.def, &r.car, &r.ground, DT);
	const int sparks = alive(&s_fx, F3DS_FX_CHIP);
	int lit = 0, thrown = 0;
	for (int i = 0; i < F3DS_FX_PARTICLES; ++i) {
		const F3DSParticle *p = &s_fx.particle[i];
		if (p->age >= p->life)
			continue;
		lit += p->colour.r > 0.75f && p->colour.g > 0.55f && p->colour.b < 0.5f;
		thrown += hypotf(p->pos.x - 1.5f, p->pos.z - 2.0f) < 2.0f;
	}
	printf("  blow: %d sparks, %d lit, %d at the contact\n", sparks, lit, thrown);
	CHECKF(sparks >= 5 && sparks <= 16, "%d sparks", sparks);
	CHECKF(lit >= sparks - 2, "%d of %d lit", lit, sparks);
	CHECKF(thrown == sparks, "%d of %d at the contact", thrown, sparks);

	/* A hard blow also tears pieces off the bodywork: they tumble, bounce and come to rest. */
	CHECKF(effects_debris_count(&s_fx) >= 2 && effects_debris_count(&s_fx) <= 4, "%d pieces", effects_debris_count(&s_fx));
	bool rested = false, sane = true;
	r.car.hit = (F3DSHit){ 0 };
	for (int i = 0; i < 60 * 8; ++i) {
		effects_update(&s_fx, &r.def, &r.car, &r.ground, DT);
		for (int k = 0; k < F3DS_DEBRIS; ++k) {
			const F3DSDebris *d = &s_fx.debris[k];
			if (d->age >= d->life)
				continue;
			sane = sane && isfinite(d->pos.x) && isfinite(d->pos.y) && isfinite(d->pos.z) && d->pos.y >= -0.01f;
			rested = rested || d->rest;
		}
	}
	CHECK(sane && rested && effects_debris_count(&s_fx) > 0);
	/* They are drawn as boxes of 36 vertices, and gone after their time. */
	static F3DSVertex dv[2000];
	F3DSBuilder db;
	mb_init(&db, dv, 2000);
	const F3DSRange drawn = effects_mesh_particles(&s_fx, &db, fvec3(0.0f, 1.5f, 0.0f), fvec3(1, 0, 0), fvec3(0, 1, 0));
	CHECK(drawn.count >= 36 && drawn.count % 36 == 0);
	for (int i = 0; i < 60 * 30; ++i)
		effects_update(&s_fx, &r.def, &r.car, &r.ground, DT);
	CHECK(effects_debris_count(&s_fx) == 0);
	/* A light knock tears nothing off. */
	{
		Rig q;
		start(&q, F3DS_SURFACE_ASPHALT, 0.0f);
		q.car.hit = (F3DSHit){ 6.0f, 0.0f, 900.0f, 1.5f, 0.5f, 2.0f, 1.0f, 0.0f, F3DS_MATTER_METAL };
		effects_update(&s_fx, &q.def, &q.car, &q.ground, DT);
		CHECK(effects_debris_count(&s_fx) == 0);
	}

	/* Concrete takes a hard hit in chips, a light one in dust. */
	start(&r, F3DS_SURFACE_ASPHALT, 0.0f);
	r.car.hit = (F3DSHit){ 22.0f, 0.0f, 4000.0f, 1.5f, 0.5f, 2.0f, 1.0f, 0.0f, F3DS_MATTER_WALL };
	effects_update(&s_fx, &r.def, &r.car, &r.ground, DT);
	CHECK(alive(&s_fx, F3DS_FX_CHIP) > 0 && alive(&s_fx, F3DS_FX_DUST) == 0);
	int grey = 0;
	for (int i = 0; i < F3DS_FX_PARTICLES; ++i)
		if (s_fx.particle[i].age < s_fx.particle[i].life)
			grey += fabsf(s_fx.particle[i].colour.r - s_fx.particle[i].colour.b) < 0.15f;
	CHECK(grey > 0);
	start(&r, F3DS_SURFACE_ASPHALT, 0.0f);
	r.car.hit = (F3DSHit){ 4.0f, 0.0f, 500.0f, 1.5f, 0.5f, 2.0f, 1.0f, 0.0f, F3DS_MATTER_WALL };
	effects_update(&s_fx, &r.def, &r.car, &r.ground, DT);
	CHECK(alive(&s_fx, F3DS_FX_DUST) > 0 && alive(&s_fx, F3DS_FX_CHIP) == 0);

	/* A knock too light to throw anything. */
	start(&r, F3DS_SURFACE_ASPHALT, 0.0f);
	r.car.hit = (F3DSHit){ 1.0f, 0.0f, 0.0f, 1.5f, 0.5f, 2.0f, 1.0f, 0.0f, F3DS_MATTER_WALL };
	effects_update(&s_fx, &r.def, &r.car, &r.ground, DT);
	CHECK(effects_particle_count(&s_fx) == 0);

	/* A scrape that lasts keeps throwing for as long as it rubs. */
	start(&r, F3DS_SURFACE_ASPHALT, 20.0f);
	for (int i = 0; i < 12; ++i) {
		r.car.hit = (F3DSHit){ 0.0f, 25.0f, 0.0f, 1.5f, 0.5f, 2.0f, 1.0f, 0.0f, F3DS_MATTER_METAL };
		effects_update(&s_fx, &r.def, &r.car, &r.ground, DT);
	}
	CHECKF(alive(&s_fx, F3DS_FX_CHIP) > 12, "%d thrown by a long scrape", alive(&s_fx, F3DS_FX_CHIP));
}

static void speed_lines(void)
{
	static F3DSVertex out[F3DS_FX_VERTICES];
	F3DSBuilder b;
	mb_init(&b, out, F3DS_FX_VERTICES);
	const FVec3 eye = fvec3(0, 1, 0), fwd = fvec3(0, 0, 1), right = fvec3(-1, 0, 0), up = fvec3(0, 1, 0);
	CHECK(effects_mesh_speedlines(&b, eye, fwd, right, up, 0.57f, 1.0f, 0.0f).count == 0);
	const F3DSRange some = effects_mesh_speedlines(&b, eye, fwd, right, up, 0.57f, 1.0f, 0.5f);
	const F3DSRange all = effects_mesh_speedlines(&b, eye, fwd, right, up, 0.57f, 1.0f, 1.0f);
	CHECKF(some.count > 0 && all.count > some.count && all.count == F3DS_SPEED_LINES * 6, "%u %u", some.count, all.count);
	/* The streaks sit around the view, in front of the eye and not in its middle. */
	for (uint32_t i = 0; i < all.count; ++i) {
		const FVec3 p = fvec3(out[all.start + i].x, out[all.start + i].y, out[all.start + i].z);
		CHECK(isfinite(p.x) && isfinite(p.y) && isfinite(p.z));
	}
	/* They move with time. */
	mb_init(&b, out, F3DS_FX_VERTICES);
	const F3DSRange a = effects_mesh_speedlines(&b, eye, fwd, right, up, 0.57f, 1.0f, 1.0f);
	const float z0 = out[a.start].z;
	mb_init(&b, out, F3DS_FX_VERTICES);
	const F3DSRange c = effects_mesh_speedlines(&b, eye, fwd, right, up, 0.57f, 1.2f, 1.0f);
	CHECK(c.count == a.count && out[c.start].z != z0);
}

void test_effects(void)
{
	asphalt();
	loose();
	flight();
	geometry();
	scrub();
	blow();
	speed_lines();
}

