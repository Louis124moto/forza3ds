#include "effects.h"
#include "damage.h"
#include <string.h>

#define TRAIL_STEP 0.55f    /* m between two marks of a track */
#define TRAIL_BREAK 6.0f    /* a longer jump starts a new track */
#define TRAIL_LIFT 0.03f
#define TRAIL_FADE 48       /* the oldest marks fade out */

/* How each surface answers a tire. */
typedef struct {
	float dust, chips;      /* emission, 0 = none */
	float markRoll;         /* opacity of the track of a rolling tire */
	float markSlip;         /* added when sliding or spinning */
	F3DSColor cloud, chip, mark;
} Look;

static const Look LOOK[F3DS_SURFACE_COUNT] = {
	[F3DS_SURFACE_ASPHALT] = { 0.0f, 0.0f, 0.0f, 0.72f,
		{ 0.82f, 0.82f, 0.84f }, { 0.30f, 0.30f, 0.30f }, { 0.02f, 0.02f, 0.025f } },
	[F3DS_SURFACE_GRAVEL] = { 0.85f, 1.00f, 0.24f, 0.45f,
		{ 0.84f, 0.79f, 0.69f }, { 0.36f, 0.33f, 0.29f }, { 0.20f, 0.17f, 0.13f } },
	[F3DS_SURFACE_GRASS] = { 0.15f, 0.90f, 0.10f, 0.62f,
		{ 0.48f, 0.45f, 0.30f }, { 0.22f, 0.40f, 0.10f }, { 0.17f, 0.12f, 0.05f } },
	[F3DS_SURFACE_DIRT] = { 1.00f, 0.80f, 0.30f, 0.42f,
		{ 0.80f, 0.66f, 0.47f }, { 0.28f, 0.18f, 0.09f }, { 0.17f, 0.10f, 0.05f } },
	[F3DS_SURFACE_SAND] = { 1.20f, 0.55f, 0.28f, 0.38f,
		{ 0.93f, 0.84f, 0.61f }, { 0.68f, 0.55f, 0.34f }, { 0.44f, 0.34f, 0.19f } },
	[F3DS_SURFACE_WATER] = { 1.00f, 0.0f, 0.0f, 0.0f,
		{ 0.82f, 0.89f, 0.94f }, { 0.60f, 0.70f, 0.75f }, { 0.0f, 0.0f, 0.0f } },
};

void effects_reset(F3DSEffects *fx, uint32_t seed)
{
	memset(fx, 0, sizeof(*fx));
	fx->rng = rng_make(seed);
}

int effects_debris_count(const F3DSEffects *fx)
{
	int count = 0;
	for (int i = 0; i < F3DS_DEBRIS; ++i)
		count += fx->debris[i].age < fx->debris[i].life ? 1 : 0;
	return count;
}

int effects_particle_count(const F3DSEffects *fx)
{
	int count = 0;
	for (int i = 0; i < F3DS_FX_PARTICLES; ++i)
		count += fx->particle[i].age < fx->particle[i].life ? 1 : 0;
	return count;
}

static float floor_at(const F3DSGround *g, float x, float z)
{
	return g && g->height ? g->height(g->ctx, x, z) : 0.0f;
}

/* -------------------------------------------------------------- emission -- */

/* What is known about one wheel while it throws material. */
typedef struct {
	FVec3 point, forward, side;   /* contact point and wheel directions */
	FVec3 velocity;               /* of the car, horizontal */
	float speed, spin;            /* ground speed, tread speed minus it */
	float outward;                /* +1 left wheels, -1 right wheels */
	float intensity;              /* 0..1 sliding or spinning */
	float floor;
	const Look *look;
} Source;

static void spawn(F3DSEffects *fx, const Source *src, F3DSParticleKind kind, float dt)
{
	F3DSParticle *p = &fx->particle[fx->nextParticle];
	fx->nextParticle = (fx->nextParticle + 1) % F3DS_FX_PARTICLES;
	F3DSRng *r = &fx->rng;
	memset(p, 0, sizeof(*p));
	p->kind = (uint8_t)kind;
	p->floor = src->floor;
	/* Spread along the distance covered since the previous update. */
	p->pos = fvec3_sub(src->point, fvec3_scale(src->velocity, rng_float(r) * dt));
	p->pos = fvec3_add(p->pos, fvec3_scale(src->side, rng_range(r, -0.15f, 0.15f)));
	p->colour = kind == F3DS_FX_CHIP ? src->look->chip : src->look->cloud;
	switch (kind) {
	case F3DS_FX_DUST:
		p->size = rng_range(r, 0.28f, 0.50f);
		p->grow = rng_range(r, 1.0f, 1.7f);
		p->life = rng_range(r, 0.7f, 1.3f);
		p->alpha = 0.45f + 0.25f * src->intensity;
		p->vel = fvec3_scale(src->velocity, 0.22f);
		p->vel.y = rng_range(r, 0.3f, 1.1f);
		break;
	case F3DS_FX_SMOKE:
		p->size = rng_range(r, 0.20f, 0.34f);
		p->grow = rng_range(r, 1.0f, 1.6f);
		p->life = rng_range(r, 0.8f, 1.4f);
		p->alpha = 0.18f + 0.34f * src->intensity;
		p->vel = fvec3_scale(src->velocity, 0.15f);
		p->vel.y = rng_range(r, 0.5f, 1.2f);
		break;
	case F3DS_FX_SPRAY:
		p->size = rng_range(r, 0.12f, 0.28f);
		p->grow = rng_range(r, 0.6f, 1.1f);
		p->life = rng_range(r, 0.45f, 0.85f);
		p->alpha = 0.65f;
		p->vel = fvec3_add(fvec3_scale(src->velocity, 0.35f),
			fvec3_scale(src->side, src->outward * rng_range(r, 1.0f, 3.5f)));
		p->vel.y = rng_range(r, 1.5f, 3.8f);
		break;
	case F3DS_FX_CHIP:
	default: {
		p->size = rng_range(r, 0.025f, 0.060f);
		p->life = rng_range(r, 0.6f, 1.1f);
		p->alpha = 1.0f;
		const float shade = rng_range(r, 0.75f, 1.25f);
		p->colour.r *= shade;
		p->colour.g *= shade;
		p->colour.b *= shade;
		/* Thrown against the way the tread moves over the ground. */
		const float throwSpeed = -copysignf(fminf(fabsf(src->spin), 14.0f), src->spin) * 0.45f;
		p->vel = fvec3_add(fvec3_scale(src->velocity, 0.45f), fvec3_scale(src->forward, throwSpeed));
		p->vel = fvec3_add(p->vel, fvec3_scale(src->side, rng_range(r, -1.4f, 1.4f)));
		p->vel.y = rng_range(r, 1.2f, 3.8f);
		break;
	}
	}
	p->pos.y = p->floor + p->size * 0.8f;
}

static void emit(F3DSEffects *fx, const Source *src, F3DSParticleKind kind, float *pending,
	float rate, float dt)
{
	*pending = fminf(*pending + rate * dt, 4.0f);
	while (*pending >= 1.0f) {
		spawn(fx, src, kind, dt);
		*pending -= 1.0f;
	}
}

/* ----------------------------------------------------------------- tracks -- */

static void lay(F3DSEffects *fx, int wheel, const Source *src, uint8_t surface, float alpha,
	const F3DSGround *ground)
{
	F3DSTrail *t = &fx->trail[wheel];
	if (alpha < 0.04f) {
		t->laid = false;
		return;
	}
	const float dx = src->point.x - t->centre.x, dz = src->point.z - t->centre.z;
	const float distance = sqrtf(dx * dx + dz * dz);
	const bool restart = !t->laid || t->surface != surface || distance > TRAIL_BREAK;
	if (!restart && distance < TRAIL_STEP)
		return;
	FVec3 along;
	if (!restart)
		along = fvec3(dx / distance, 0.0f, dz / distance);
	else if (src->speed > 1.0f)
		along = fvec3_scale(src->velocity, 1.0f / src->speed);
	else
		along = fvec3_normalize(fvec3(src->forward.x, 0.0f, src->forward.z));
	FVec3 across = fvec3(along.z, 0.0f, -along.x);
	/* Reversing must not twist the strip. */
	if (!restart && across.x * (t->left.x - t->right.x) + across.z * (t->left.z - t->right.z) < 0.0f)
		across = fvec3_scale(across, -1.0f);
	const float half = 0.12f + 0.05f * src->intensity;
	FVec3 left = fvec3_add(src->point, fvec3_scale(across, half));
	FVec3 right = fvec3_sub(src->point, fvec3_scale(across, half));
	left.y = floor_at(ground, left.x, left.z) + TRAIL_LIFT;
	right.y = floor_at(ground, right.x, right.z) + TRAIL_LIFT;
	if (!restart) {
		F3DSMark *m = &fx->mark[fx->nextMark];
		fx->nextMark = (fx->nextMark + 1) % F3DS_FX_MARKS;
		if (fx->markCount < F3DS_FX_MARKS)
			fx->markCount++;
		m->corner[0] = t->left;
		m->corner[1] = t->right;
		m->corner[2] = right;
		m->corner[3] = left;
		m->alpha[0] = t->alpha;
		m->alpha[1] = alpha;
		m->surface = surface;
	}
	t->centre = src->point;
	t->left = left;
	t->right = right;
	t->alpha = alpha;
	t->surface = surface;
	t->laid = true;
}

/* ----------------------------------------------------------------- update -- */

/* What a blow throws off: sparks from metal, splinters from wood, chips of
 * stone, dust off concrete, thrown out of the surface that was met and along
 * the way the car was travelling over it. One burst per frame at the
 * strongest contact, so a scrape that lasts keeps throwing. */
static void impact_burst(F3DSEffects *fx, const F3DSVehicleState *car,
	const F3DSGround *ground, const F3DSHit *hit)
{
	const float force = hit->speed + 0.4f * hit->slide;
	if (force < 3.0f)
		return;
	const float intensity = clampf(force / 22.0f, 0.0f, 1.0f);
	F3DSRng *r = &fx->rng;

	/* The way the car was travelling along the surface it met. */
	float sx = -hit->nz, sz = hit->nx;
	if (car->vx * sx + car->vz * sz < 0.0f) {
		sx = -sx;
		sz = -sz;
	}

	F3DSParticleKind kind = F3DS_FX_CHIP;
	F3DSColor colour = { 0.55f, 0.55f, 0.55f };
	float sizeLo = 0.030f, sizeHi = 0.060f, lifeLo = 0.40f, lifeHi = 0.90f;
	float kick = 5.0f;
	switch (hit->material) {
	case F3DS_MATTER_METAL:   /* paint burns off in sparks */
		colour = (F3DSColor){ 1.00f, 0.82f, 0.30f };
		sizeLo = 0.020f; sizeHi = 0.045f;
		lifeLo = 0.25f; lifeHi = 0.55f;
		kick = 8.0f;
		break;
	case F3DS_MATTER_WOOD:
		colour = (F3DSColor){ 0.62f, 0.45f, 0.26f };
		kick = 4.0f;
		break;
	case F3DS_MATTER_STONE:
		colour = (F3DSColor){ 0.66f, 0.65f, 0.62f };
		kick = 6.0f;
		break;
	default:                    /* concrete: a light blow dusts, a hard one chips */
		kind = intensity > 0.45f ? F3DS_FX_CHIP : F3DS_FX_DUST;
		colour = kind == F3DS_FX_DUST ?
			(F3DSColor){ 0.78f, 0.77f, 0.75f } : (F3DSColor){ 0.52f, 0.52f, 0.53f };
		if (kind == F3DS_FX_DUST) {
			sizeLo = 0.24f; sizeHi = 0.46f;
			lifeLo = 0.50f; lifeHi = 1.10f;
		}
		kick = 3.5f;
		break;
	}
	const bool cloud = kind == F3DS_FX_DUST;
	const float floor = floor_at(ground, hit->px, hit->pz);
	const int count = 3 + (int)(intensity * (cloud ? 7.0f : 9.0f));
	for (int k = 0; k < count; ++k) {
		F3DSParticle *p = &fx->particle[fx->nextParticle];
		fx->nextParticle = (fx->nextParticle + 1) % F3DS_FX_PARTICLES;
		memset(p, 0, sizeof(*p));
		p->kind = (uint8_t)kind;
		p->colour = colour;
		const float shade = rng_range(r, 0.80f, 1.20f);
		p->colour.r *= shade;
		p->colour.g *= shade;
		p->colour.b *= shade;
		p->pos = fvec3(hit->px + rng_range(r, -0.12f, 0.12f),
			hit->py + rng_range(r, -0.06f, 0.16f), hit->pz + rng_range(r, -0.12f, 0.12f));
		const float out = rng_range(r, 0.35f, 1.0f) * (kick * (0.4f + intensity));
		const float along = rng_range(r, -1.0f, 1.0f) * (1.0f + 3.0f * intensity);
		p->vel = fvec3(hit->nx * out + sx * along,
			rng_range(r, 0.7f, 1.0f) * (1.4f + 3.5f * intensity),
			hit->nz * out + sz * along);
		p->size = rng_range(r, sizeLo, sizeHi);
		p->grow = cloud ? rng_range(r, 0.5f, 1.1f) : 0.0f;
		p->life = rng_range(r, lifeLo, lifeHi);
		p->alpha = cloud ? 0.30f + 0.30f * intensity : 1.0f;
		p->floor = floor;
	}
}

/* A hard blow tears bits off the bodywork: bumper pieces, a mirror, a lamp lens. */
static void debris_spawn(F3DSEffects *fx, const F3DSVehicleState *car, const F3DSGround *ground, const F3DSHit *hit)
{
	const float force = hit->speed + 0.3f * hit->slide;
	if (force < 9.0f)
		return;
	F3DSRng *r = &fx->rng;
	const int count = 1 + (force > 14.0f) + (force > 20.0f) + (force > 28.0f);
	/* What the car was doing becomes the pieces' own speed, partly. */
	static const F3DSColor look[4] = { { 0.07f, 0.07f, 0.08f }, { 0.45f, 0.46f, 0.50f },
		{ 0.62f, 0.64f, 0.68f }, { 0.80f, 0.12f, 0.10f } };
	static const float size[4][3] = { { 0.20f, 0.04f, 0.07f }, { 0.12f, 0.05f, 0.09f },
		{ 0.06f, 0.05f, 0.05f }, { 0.07f, 0.03f, 0.05f } };
	for (int k = 0; k < count; ++k) {
		F3DSDebris *d = &fx->debris[fx->nextDebris];
		fx->nextDebris = (fx->nextDebris + 1) % F3DS_DEBRIS;
		memset(d, 0, sizeof(*d));
		const int kind = (int)(rng_float(r) * 3.999f);
		d->hx = size[kind][0] * rng_range(r, 0.8f, 1.5f);
		d->hy = size[kind][1] * rng_range(r, 0.8f, 1.5f);
		d->hz = size[kind][2] * rng_range(r, 0.8f, 1.5f);
		d->colour = look[kind];
		d->pos = fvec3(hit->px + rng_range(r, -0.2f, 0.2f), hit->py + rng_range(r, 0.0f, 0.2f),
			hit->pz + rng_range(r, -0.2f, 0.2f));
		const float out = rng_range(r, 2.0f, 4.5f) * (0.5f + force / 30.0f);
		d->vel = fvec3(hit->nx * out + car->vx * 0.6f + rng_range(r, -1.5f, 1.5f),
			rng_range(r, 2.0f, 4.5f), hit->nz * out + car->vz * 0.6f + rng_range(r, -1.5f, 1.5f));
		d->yaw = rng_range(r, 0.0f, 6.28f);
		d->pitch = rng_range(r, 0.0f, 6.28f);
		d->roll = rng_range(r, 0.0f, 6.28f);
		d->wYaw = rng_range(r, -9.0f, 9.0f);
		d->wPitch = rng_range(r, -9.0f, 9.0f);
		d->wRoll = rng_range(r, -9.0f, 9.0f);
		d->life = 24.0f;
		d->floor = floor_at(ground, d->pos.x, d->pos.z);
	}
}

static void debris_advance(F3DSEffects *fx, const F3DSGround *ground, float dt)
{
	for (int i = 0; i < F3DS_DEBRIS; ++i) {
		F3DSDebris *d = &fx->debris[i];
		if (d->age >= d->life)
			continue;
		d->age += dt;
		if (d->rest)
			continue;
		d->vel.y -= F3DS_GRAVITY * dt;
		d->pos = fvec3_add(d->pos, fvec3_scale(d->vel, dt));
		d->yaw += d->wYaw * dt;
		d->pitch += d->wPitch * dt;
		d->roll += d->wRoll * dt;
		d->floor = floor_at(ground, d->pos.x, d->pos.z);
		const float rest = d->floor + fmaxf(d->hy, fmaxf(d->hx * 0.0f, 0.03f));
		if (d->pos.y < rest) {
			d->pos.y = rest;
			if (d->vel.y < 0.0f)
				d->vel.y = -d->vel.y * 0.32f;
			d->vel.x *= 0.72f;
			d->vel.z *= 0.72f;
			d->wYaw *= 0.6f;
			d->wPitch *= 0.6f;
			d->wRoll *= 0.6f;
			if (fabsf(d->vel.y) < 0.6f && fabsf(d->vel.x) + fabsf(d->vel.z) < 0.5f) {
				/* Lies flat. */
				d->rest = true;
				d->pitch = 0.0f;
				d->roll = 0.0f;
				d->vel = fvec3(0.0f, 0.0f, 0.0f);
			}
		}
	}
}

static void advance(F3DSParticle *p, float dt)
{
	if (p->age >= p->life)
		return;
	p->age += dt;
	static const float drag[] = { 2.2f, 1.6f, 0.3f, 0.8f }; /* by kind */
	const float keep = clampf(1.0f - drag[p->kind & 3] * dt, 0.0f, 1.0f);
	p->vel.x *= keep;
	p->vel.z *= keep;
	if (p->kind == F3DS_FX_CHIP || p->kind == F3DS_FX_SPRAY) {
		p->vel.y -= (p->kind == F3DS_FX_CHIP ? 1.0f : 0.8f) * F3DS_GRAVITY * dt;
	} else {
		p->vel.y = p->vel.y * keep + (p->kind == F3DS_FX_SMOKE ? 0.9f : 0.15f) * dt;
	}
	p->pos = fvec3_add(p->pos, fvec3_scale(p->vel, dt));
	p->size += p->grow * dt;
	if ((p->kind == F3DS_FX_CHIP || p->kind == F3DS_FX_SPRAY) && p->vel.y < 0.0f && p->pos.y < p->floor)
		p->age = p->life; /* fallen back */
	else if (p->pos.y < p->floor + p->size * 0.6f)
		p->pos.y = p->floor + p->size * 0.6f; /* mostly above the ground */
}

void effects_update(F3DSEffects *fx, const F3DSVehicleDef *def, const F3DSVehicleState *car,
	const F3DSGround *ground, float dt)
{
	if (dt <= 0.0f)
		return;
	dt = fminf(dt, 0.1f);
	for (int i = 0; i < F3DS_FX_PARTICLES; ++i)
		advance(&fx->particle[i], dt);
	debris_advance(fx, ground, dt);

	const F3DSBasis b = quat_basis(car->orient);
	const FVec3 velocity = fvec3(car->vx, 0.0f, car->vz);
	const float speed = sqrtf(car->vx * car->vx + car->vz * car->vz);
	for (int i = 0; i < F3DS_WHEELS; ++i) {
		const float before = fx->air[i];
		fx->air[i] = car->wheelAir[i];
		if (!car->wheelContact[i]) {
			fx->trail[i].laid = false;
			continue;
		}
		const uint8_t surface = car->wheelSurface[i] < F3DS_SURFACE_COUNT ? car->wheelSurface[i] : 0;
		const bool front = i < 2;
		const float steer = front ? car->steerAngle + vehicle_toe(car, i) : vehicle_toe(car, i);
		Source src = { .look = &LOOK[surface], .velocity = velocity, .speed = speed };
		src.forward = fvec3_add(fvec3_scale(b.z, cosf(steer)), fvec3_scale(b.x, sinf(steer)));
		src.side = fvec3_sub(fvec3_scale(b.x, cosf(steer)), fvec3_scale(b.z, sinf(steer)));
		src.outward = (i & 1) ? -1.0f : 1.0f;
		src.floor = floor_at(ground, car->contact[i].x, car->contact[i].z);
		src.point = fvec3(car->contact[i].x, src.floor, car->contact[i].z);
		src.spin = car->wheelOmega[i] * def->wheelRadius - fvec3_dot(velocity, src.forward);
		const float spinning = clampf((fabsf(src.spin) - 1.5f) / 8.0f, 0.0f, 1.0f);
		src.intensity = fmaxf(spinning, clampf(car->slipAmount[i], 0.0f, 1.0f));
		const bool moving = speed > 0.8f || fabsf(src.spin) > 2.0f;
		const float axle = front ? 0.45f : 1.0f; /* the rear wheels show most */
		const float fast = clampf((speed - 4.0f) / 20.0f, 0.0f, 1.0f);
		const Look *look = src.look;

		if (surface == F3DS_SURFACE_ASPHALT) {
			const float smoke = clampf((src.intensity - 0.35f) / 0.5f, 0.0f, 1.0f);
			if (moving && (fabsf(src.spin) > 3.0f || speed > 5.0f))
				emit(fx, &src, F3DS_FX_SMOKE, &fx->pending[i][0], 24.0f * smoke * axle, dt);
		} else if (surface == F3DS_SURFACE_WATER) {
			const float rate = 26.0f * clampf((speed - 1.5f) / 10.0f, 0.0f, 1.0f) + 16.0f * spinning;
			emit(fx, &src, F3DS_FX_SPRAY, &fx->pending[i][0], rate * axle, dt);
		} else {
			const float cloud = look->dust * (11.0f * fast + (moving ? 22.0f * src.intensity : 0.0f));
			emit(fx, &src, F3DS_FX_DUST, &fx->pending[i][0], cloud * axle, dt);
			const float thrown = moving && src.intensity > 0.12f ? 22.0f * src.intensity : 0.0f;
			emit(fx, &src, F3DS_FX_CHIP, &fx->pending[i][1], look->chips * (thrown + 3.0f * fast) * axle,
				dt);
		}

		/* A wheel coming down throws up whatever it lands on. */
		if (before > 0.25f && car->wheelAir[i] <= 0.0f) {
			const F3DSParticleKind kind = surface == F3DS_SURFACE_ASPHALT ? F3DS_FX_SMOKE :
				surface == F3DS_SURFACE_WATER ? F3DS_FX_SPRAY : F3DS_FX_DUST;
			const int burst = surface == F3DS_SURFACE_ASPHALT ? (speed > 8.0f ? 2 : 0) : 5;
			src.intensity = clampf(before, 0.0f, 1.0f);
			for (int k = 0; k < burst; ++k)
				spawn(fx, &src, kind, dt);
		}

		float opacity = 0.0f;
		if (surface == F3DS_SURFACE_ASPHALT) {
			if (speed > 1.5f || fabsf(src.spin) > 4.0f)
				opacity = look->markSlip * clampf((src.intensity - 0.3f) / 0.5f, 0.0f, 1.0f);
		} else if (moving && surface != F3DS_SURFACE_WATER) {
			const float worn = surface == F3DS_SURFACE_GRASS ?
				fmaxf(src.intensity, car->dig[i]) : src.intensity;
			opacity = look->markRoll + look->markSlip * worn;
		}
		lay(fx, i, &src, surface, clampf(opacity, 0.0f, 0.85f), ground);
	}

	/* A crushed nose smokes: dark at first, whiter as it gets worse. */
	const float smoke = damage_smoke_rate(car);
	if (smoke > 0.0f && def) {
		Source hood = { .look = &LOOK[F3DS_SURFACE_ASPHALT], .velocity = velocity, .speed = speed };
		hood.forward = b.z;
		hood.side = b.x;
		hood.floor = floor_at(ground, car->pos.x, car->pos.z);
		hood.point = fvec3_add(car->pos, fvec3_add(fvec3_scale(b.z, def->wheelBase * 0.35f),
			fvec3_scale(b.y, 0.55f)));
		hood.intensity = 0.8f;
		emit(fx, &hood, F3DS_FX_SMOKE, &fx->engineSmoke, smoke, dt);
	}

	/* What the blow of the frame threw off, if there was one. */
	if (car->hit.speed + car->hit.slide > 0.0f) {
		impact_burst(fx, car, ground, &car->hit);
		debris_spawn(fx, car, ground, &car->hit);
	}
}

/* --------------------------------------------------------------- geometry -- */

F3DSRange effects_mesh_marks(const F3DSEffects *fx, F3DSBuilder *b, FVec3 eye)
{
	const uint32_t start = b->count;
	static const int order[6] = { 0, 1, 2, 0, 2, 3 };
	static const float across[4] = { 0.96f, 0.04f, 0.04f, 0.96f };
	const FVec3 up = fvec3(0.0f, 1.0f, 0.0f);
	/* Oldest first, so that newer tracks cover older ones. */
	for (int age = fx->markCount - 1; age >= 0; --age) {
		const F3DSMark *m = &fx->mark[(fx->nextMark - 1 - age + 2 * F3DS_FX_MARKS) % F3DS_FX_MARKS];
		const float dx = m->corner[0].x - eye.x, dz = m->corner[0].z - eye.z;
		if (dx * dx + dz * dz > F3DS_FX_MARK_RANGE * F3DS_FX_MARK_RANGE || b->count + 6 > b->capacity)
			continue;
		const float fade = clampf((float)(F3DS_FX_MARKS - age) / TRAIL_FADE, 0.0f, 1.0f);
		for (int k = 0; k < 6; ++k) {
			const int c = order[k];
			b->factor = m->alpha[c >= 2] * fade;
			mb_vertex(b, fvec3_sub(m->corner[c], eye), up, 0.25f, across[c],
				LOOK[m->surface].mark);
		}
	}
	b->factor = 1.0f;
	return mb_since(b, start);
}

/* The box of a piece of debris, turned by its angles. */
static void debris_box(F3DSBuilder *b, const F3DSDebris *d, FVec3 eye, float shrink)
{
	const float cy = cosf(d->yaw), sy = sinf(d->yaw), cp = cosf(d->pitch), sp = sinf(d->pitch),
		cr = cosf(d->roll), sr = sinf(d->roll);
	/* R = Ry * Rx * Rz applied to a local point. */
	const FVec3 ax = fvec3(cy * cr + sy * sp * sr, cp * sr, -sy * cr + cy * sp * sr);
	const FVec3 ay = fvec3(-cy * sr + sy * sp * cr, cp * cr, sy * sr + cy * sp * cr);
	const FVec3 az = fvec3(sy * cp, -sp, cy * cp);
	const FVec3 c = fvec3_sub(d->pos, eye);
	FVec3 v[8];
	for (int i = 0; i < 8; ++i) {
		const float sx = (i & 1) ? d->hx : -d->hx, syy = (i & 2) ? d->hy : -d->hy, sz = (i & 4) ? d->hz : -d->hz;
		v[i] = fvec3_add(c, fvec3_add(fvec3_scale(ax, sx * shrink), fvec3_add(fvec3_scale(ay, syy * shrink),
			fvec3_scale(az, sz * shrink))));
	}
	static const int face[6][4] = { { 0, 1, 3, 2 }, { 4, 6, 7, 5 }, { 0, 2, 6, 4 }, { 1, 5, 7, 3 },
		{ 0, 4, 5, 1 }, { 2, 3, 7, 6 } };
	const FVec3 normal[6] = { fvec3_scale(az, -1.0f), az, fvec3_scale(ax, -1.0f), ax, fvec3_scale(ay, -1.0f), ay };
	for (int f = 0; f < 6; ++f) {
		const FVec3 out = normal[f];
		const float lit = 0.75f + 0.25f * clampf(out.y, -1.0f, 1.0f);
		const F3DSColor col = { d->colour.r * lit, d->colour.g * lit, d->colour.b * lit };
		mb_quad_uv(b, v[face[f][0]], v[face[f][1]], v[face[f][2]], v[face[f][3]], 0.25f, 0.5f, 0.25f, 0.5f, out, col);
	}
}

F3DSRange effects_mesh_particles(const F3DSEffects *fx, F3DSBuilder *b, FVec3 eye, FVec3 right,
	FVec3 up)
{
	const uint32_t start = b->count;
	b->factor = 1.0f;
	for (int i = 0; i < F3DS_DEBRIS; ++i) {
		const F3DSDebris *d = &fx->debris[i];
		if (d->age >= d->life || b->count + 36 > b->capacity)
			continue;
		const FVec3 c = fvec3_sub(d->pos, eye);
		if (fvec3_dot(c, c) > F3DS_FX_PARTICLE_RANGE * F3DS_FX_PARTICLE_RANGE)
			continue;
		/* They shrink away in the last seconds. */
		debris_box(b, d, eye, clampf((d->life - d->age) / 3.0f, 0.0f, 1.0f));
	}
	for (int i = 0; i < F3DS_FX_PARTICLES; ++i) {
		const F3DSParticle *p = &fx->particle[i];
		if (p->age >= p->life || b->count + 6 > b->capacity)
			continue;
		const FVec3 c = fvec3_sub(p->pos, eye);
		const float distance = fvec3_len(c);
		if (distance > F3DS_FX_PARTICLE_RANGE)
			continue;
		const float t = p->age / p->life;
		const bool chip = p->kind == F3DS_FX_CHIP;
		float alpha = p->alpha * (chip ? 1.0f - t * t * t * t : 1.0f - t) *
			clampf(0.3f + p->age / 0.08f, 0.0f, 1.0f);
		/* A cloud against the lens would hide the road. */
		alpha *= clampf((distance - 1.2f) / 3.0f, 0.0f, 1.0f);
		if (alpha < 0.02f)
			continue;
		b->factor = alpha;
		const FVec3 r = fvec3_scale(right, p->size), u = fvec3_scale(up, p->size);
		const FVec3 p0 = fvec3_sub(fvec3_sub(c, r), u), p1 = fvec3_sub(fvec3_add(c, r), u);
		const FVec3 p2 = fvec3_add(fvec3_add(c, r), u), p3 = fvec3_add(fvec3_sub(c, r), u);
		const FVec3 facing = fvec3_scale(c, -1.0f);
		if (chip) /* solid: the middle of the disc everywhere */
			mb_quad_uv(b, p0, p1, p2, p3, 0.25f, 0.5f, 0.25f, 0.5f, facing, p->colour);
		else
			mb_quad_uv(b, p0, p1, p2, p3, 0.0f, 0.0f, 0.5f, 1.0f, facing, p->colour);
	}
	b->factor = 1.0f;
	return mb_since(b, start);
}

static uint32_t drop_hash(uint32_t i, uint32_t k)
{
	uint32_t h = (i + 1u) * 0x9e3779b1u ^ (k + 0x7f4a7c15u) * 0x85ebca6bu;
	h ^= h >> 15;
	h *= 0xc2b2ae35u;
	h ^= h >> 13;
	return h;
}

/* Position of x relative to the eye, wrapped into a box of 2*half around it. */
static float wrap(float world, float eye, float half)
{
	const float size = 2.0f * half;
	const float d = world - eye + half;
	return d - floorf(d / size) * size - half;
}

F3DSRange effects_mesh_rain(F3DSBuilder *b, FVec3 eye, FVec3 right, float time, float intensity)
{
	const uint32_t start = b->count;
	const float box = 9.0f, fall = 6.5f, speed = 11.0f;
	const int shown = (int)(clampf(intensity, 0.0f, 1.0f) * F3DS_RAIN_DROPS);
	const F3DSColor colour = { 0.80f, 0.86f, 0.94f };
	for (int i = 0; i < shown && b->count + 6 <= b->capacity; ++i) {
		const float ux = (float)(drop_hash(i, 1u) & 0xffffu) / 65535.0f;
		const float uz = (float)(drop_hash(i, 2u) & 0xffffu) / 65535.0f;
		const float uy = (float)(drop_hash(i, 3u) & 0xffffu) / 65535.0f;
		const float x = wrap(ux * 2.0f * box * 7.0f, eye.x, box);
		const float z = wrap(uz * 2.0f * box * 7.0f, eye.z, box);
		const float d = uy * fall + time * speed;
		const float y = 4.5f - (d - floorf(d / fall) * fall);
		const FVec3 c = fvec3(x, y, z);
		const float distance = fvec3_len(c);
		if (distance < 1.0f)
			continue;
		const FVec3 side = fvec3_scale(right, 0.020f + 0.0030f * distance);
		const FVec3 along = fvec3(0.0f, 0.30f + 0.02f * distance, 0.0f);
		b->factor = clampf(0.8f - distance / 20.0f, 0.25f, 0.8f);
		mb_quad_uv(b, fvec3_sub(fvec3_sub(c, side), along), fvec3_sub(fvec3_add(c, side), along),
			fvec3_add(fvec3_add(c, side), along), fvec3_add(fvec3_sub(c, side), along),
			0.25f, 0.5f, 0.25f, 0.5f, fvec3_scale(c, -1.0f), colour);
	}
	b->factor = 1.0f;
	return mb_since(b, start);
}

F3DSRange effects_mesh_vignette(F3DSBuilder *b, FVec3 forward, FVec3 right, FVec3 up, float tanHalf, float aspect,
	float strength)
{
	const uint32_t start = b->count;
	const F3DSColor black = { 0.0f, 0.0f, 0.0f };
	const float depth = 0.5f, halfH = tanHalf * depth, halfW = halfH * aspect;
	const float k = clampf(strength, 0.0f, 1.0f);
	/* Blobs on a rounded rectangle just outside the picture's edge; the corners
	 * get more of them, so they are darker than the middle of the sides. */
	for (int i = 0; i < F3DS_VIGNETTE_BLOBS && b->count + 6 <= b->capacity; ++i) {
		const float a = 6.2831853f * (float)i / F3DS_VIGNETTE_BLOBS;
		const float ca = cosf(a), sa = sinf(a);
		/* Superellipse: points near the rectangle's border. */
		const float px = copysignf(powf(fabsf(ca), 0.55f), ca) * halfW * 1.02f;
		const float py = copysignf(powf(fabsf(sa), 0.55f), sa) * halfH * 1.04f;
		const float corner = fabsf(ca * sa) * 2.0f; /* 0 on the axes, 1 on the diagonals */
		const float r = halfH * (0.55f + 0.30f * corner);
		const FVec3 c = fvec3_add(fvec3_scale(forward, depth), fvec3_add(fvec3_scale(right, px), fvec3_scale(up, py)));
		const FVec3 x = fvec3_scale(right, r), y = fvec3_scale(up, r);
		b->factor = clampf(k * (0.30f + 0.22f * corner), 0.0f, 0.6f);
		mb_quad_uv(b, fvec3_sub(fvec3_sub(c, x), y), fvec3_sub(fvec3_add(c, x), y),
			fvec3_add(fvec3_add(c, x), y), fvec3_add(fvec3_sub(c, x), y),
			0.0f, 0.0f, 0.5f, 1.0f, fvec3_scale(c, -1.0f), black);
	}
	b->factor = 1.0f;
	return mb_since(b, start);
}

F3DSRange effects_mesh_speedlines(F3DSBuilder *b, FVec3 eye, FVec3 forward, FVec3 right, FVec3 up,
	float tanHalf, float time, float intensity)
{
	(void)eye;
	const uint32_t start = b->count;
	const float k = clampf(intensity, 0.0f, 1.0f);
	const int shown = (int)(k * F3DS_SPEED_LINES);
	const F3DSColor colour = { 1.0f, 1.0f, 1.0f };
	for (int i = 0; i < shown && b->count + 6 <= b->capacity; ++i) {
		const float ua = (float)(drop_hash(i, 11u) & 0xffffu) / 65535.0f;
		const float ur = (float)(drop_hash(i, 12u) & 0xffffu) / 65535.0f;
		const float uz = (float)(drop_hash(i, 13u) & 0xffffu) / 65535.0f;
		const float angle = ua * 6.2831853f;
		/* The streak rushes towards the eye and starts again far ahead. */
		const float depth = 12.0f - 10.0f * fmodf(uz + time * (1.6f + 1.4f * ur), 1.0f);
		const float ring = tanHalf * depth * (0.78f + 0.40f * ur);
		const FVec3 radial = fvec3_add(fvec3_scale(right, cosf(angle) * 1.5f), fvec3_scale(up, sinf(angle)));
		const FVec3 centre = fvec3_add(fvec3_scale(forward, depth), fvec3_scale(radial, ring));
		const FVec3 tangent = fvec3_normalize(fvec3_add(fvec3_scale(right, -sinf(angle)), fvec3_scale(up, cosf(angle) * 0.67f)));
		const FVec3 side = fvec3_scale(tangent, 0.012f * depth + 0.01f);
		const FVec3 along = fvec3_scale(forward, 0.7f + 2.2f * k);
		b->factor = clampf(0.30f * k * (1.0f - depth / 14.0f), 0.02f, 0.22f);
		mb_quad_uv(b, fvec3_sub(fvec3_sub(centre, side), along), fvec3_sub(fvec3_add(centre, side), along),
			fvec3_add(fvec3_add(centre, side), along), fvec3_add(fvec3_sub(centre, side), along),
			0.25f, 0.5f, 0.25f, 0.5f, fvec3_scale(centre, -1.0f), colour);
	}
	b->factor = 1.0f;
	return mb_since(b, start);
}

F3DSRange effects_mesh_snow(F3DSBuilder *b, FVec3 eye, FVec3 right, float time, float intensity)
{
	const uint32_t start = b->count;
	const float box = 9.0f, fall = 6.5f, speed = 1.6f;
	const int shown = (int)(clampf(intensity, 0.0f, 1.0f) * F3DS_RAIN_DROPS * 0.8f);
	const F3DSColor colour = { 0.95f, 0.97f, 1.0f };
	for (int i = 0; i < shown && b->count + 6 <= b->capacity; ++i) {
		const float ux = (float)(drop_hash(i, 1u) & 0xffffu) / 65535.0f;
		const float uz = (float)(drop_hash(i, 2u) & 0xffffu) / 65535.0f;
		const float uy = (float)(drop_hash(i, 3u) & 0xffffu) / 65535.0f;
		const float phase = uy * 6.283f;
		const float x = wrap(ux * 2.0f * box * 7.0f + 0.35f * sinf(time * 0.9f + phase), eye.x, box);
		const float z = wrap(uz * 2.0f * box * 7.0f + 0.35f * cosf(time * 0.7f + phase), eye.z, box);
		const float d = uy * fall + time * speed;
		const float y = 4.5f - (d - floorf(d / fall) * fall);
		const FVec3 c = fvec3(x, y, z);
		const float distance = fvec3_len(c);
		if (distance < 1.0f)
			continue;
		const FVec3 side = fvec3_scale(right, 0.030f + 0.0045f * distance);
		const FVec3 along = fvec3(0.0f, 0.030f + 0.0045f * distance, 0.0f);
		b->factor = clampf(0.9f - distance / 20.0f, 0.3f, 0.9f);
		mb_quad_uv(b, fvec3_sub(fvec3_sub(c, side), along), fvec3_sub(fvec3_add(c, side), along),
			fvec3_add(fvec3_add(c, side), along), fvec3_add(fvec3_sub(c, side), along),
			0.25f, 0.5f, 0.25f, 0.5f, fvec3_scale(c, -1.0f), colour);
	}
	b->factor = 1.0f;
	return mb_since(b, start);
}
