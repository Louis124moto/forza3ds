/* The car is an oriented box: front, rear, sides and corners of the bodywork
 * (its visual size, so the rendered body is what meets the obstacle), met by
 * upright circles and boxes, with an impulse response that includes yaw.
 * Contacts are resolved one after another, the car moving out of each, so a
 * wedge or a kerb touching two sides at once is settled in a second pass.
 *
 * What an obstacle is made of decides how it answers: a tree splinters and
 * holds, a rock throws the car back, concrete keeps its old bounce. A fast
 * blow is soaked up by the crushing of the bodywork instead of springing
 * back, and a scrape that grinds along a surface tears the bodywork and
 * shakes the car while it lasts.
 *
 * collision_resolve_swept also tests the path travelled since "from": a fast
 * car cannot step over a thin trunk between two simulation steps, and a real
 * closing speed stops the advance where the obstacle stands. */
#include "bodydent.h"
#include "damage.h"
#include "catalog.h"
#include "physics.h"

#define CRUSH_SPEED 30.0f       /* m/s at which the bodywork soaks up all rebound */
#define SWEEP_STEP 0.40f          /* m between two samples of the path */
#define SWEEP_MAX 32
#define SWEEP_STOP 0.75f          /* m/s of closing speed that stops the sweep */
#define DAMAGE_AT 5.0f            /* m/s below which an impact bends nothing */
#define SCRAPE_AT 5.0f            /* m/s of slide that wears the bodywork */
#define SCRAPE_DMG 1.5e-6f        /* corner damage per joule of friction */
#define SCRAPE_SHAKE 0.2f         /* impact felt per m/s of grinding slide */
#define CORNER_BLEND 0.75f        /* cosine of the lean at which the contact reaches the corner */
#define PAIR_SPIN 0.35f           /* share of the rigid-body spin two cars keep */
#define PAIR_SPIN_MAX 0.9f        /* rad/s one contact may add to a car's yaw rate */
#define PRESS_AT 6.0f             /* m/s of squeeze a rubbing contact may spend */

/* How each material answers a blow: restitution and friction. */
typedef struct { float e, mu; } Matter;
static const Matter MATTER[F3DS_MATTER_COUNT] = {
	[F3DS_MATTER_WALL]  = { 0.18f, 0.25f },
	[F3DS_MATTER_WOOD]  = { 0.06f, 0.45f },
	[F3DS_MATTER_STONE] = { 0.30f, 0.20f },
	[F3DS_MATTER_METAL] = { 0.12f, 0.35f },
};

static const Matter *matter_of(uint8_t material)
{
	return material < F3DS_MATTER_COUNT ? &MATTER[material] : &MATTER[F3DS_MATTER_WALL];
}

typedef struct {
	F3DSVehicleState *car;
	FVec3 com;            /* world */
	float invMass, invInertia;
	F3DSBasis basis;
	float offX, offZ;     /* centre of gravity away from pos, world */
	float cx, cz;         /* footprint centre, world */
	float ux, uz;         /* heading, ground unit vector */
	float lx, lz;         /* left, ground unit vector */
	float hw, hl;         /* footprint half width and half length */
	float tw, wb;         /* track and wheelbase, for the wheel positions */
	float centreY;        /* local height of the centre of gravity */
} Body;

typedef struct {
	float px, pz;         /* point of the car that meets the obstacle */
	float nx, nz;         /* unit normal out of the obstacle */
	float depth;          /* penetration, m */
	uint8_t material;     /* F3DSMatter of the obstacle */
} Contact;

static void body_init(Body *b, const F3DSVehicleDef *def, F3DSVehicleState *car)
{
	b->car = car;
	b->basis = quat_basis(car->orient);
	b->invMass = 1.0f / def->mass;
	b->invInertia = 1.0f / physics_inertia(def).y;
	/* The footprint is the body the player sees, never smaller than the
	 * wheelbase and track the old circles covered. */
	const F3DSCarVisual *v = catalog_visual(car->visualModelId);
	b->hw = fmaxf(def->trackWidth * 0.5f + 0.15f, v->halfWidth);
	b->hl = fmaxf(def->wheelBase * 0.5f + 0.75f, v->halfLength);
	b->tw = def->trackWidth;
	b->wb = def->wheelBase;

	float ux = b->basis.z.x, uz = b->basis.z.z;
	float len = sqrtf(ux * ux + uz * uz);
	if (len < 1e-3f) {                 /* nose straight up or down */
		ux = sinf(car->yaw);
		uz = cosf(car->yaw);
		len = 1.0f;
	}
	b->ux = ux / len;
	b->uz = uz / len;
	b->lx = b->uz;
	b->lz = -b->ux;

	b->cx = car->pos.x;
	b->cz = car->pos.z;
	const FVec3 ctr = physics_centre(def, car);
	b->centreY = ctr.y;
	const FVec3 off = basis_to_world(&b->basis, ctr);
	b->offX = off.x;
	b->offZ = off.z;
	b->com = fvec3_add(car->pos, off);
}

/* Raw body-frame coordinates of a world point, and the nearest point of the
 * footprint box to it. */
static void box_point(const Body *b, float px, float pz, float *qx, float *qz,
	float *u, float *v)
{
	const float dx = px - b->cx, dz = pz - b->cz;
	*u = dx * b->ux + dz * b->uz;
	*v = dx * b->lx + dz * b->lz;
	*qx = b->cx + clampf(*u, -b->hl, b->hl) * b->ux + clampf(*v, -b->hw, b->hw) * b->lx;
	*qz = b->cz + clampf(*u, -b->hl, b->hl) * b->uz + clampf(*v, -b->hw, b->hw) * b->lz;
	*u = clampf(*u, -b->hl, b->hl);
	*v = clampf(*v, -b->hw, b->hw);
}

/* The footprint leaves an intruder through its nearest face: the car moves
 * opposite to that face, so the obstacle ends up outside it. "extra" is the
 * size of the intruding circle still to clear. */
static void face_exit(Body *b, float u, float v, float extra, Contact *out)
{
	const float pu = b->hl - fabsf(u), pv = b->hw - fabsf(v);
	if (pu < pv) {
		const float s = u >= 0.0f ? 1.0f : -1.0f;
		out->nx = -s * b->ux;
		out->nz = -s * b->uz;
		out->px = b->cx + s * b->hl * b->ux + v * b->lx;
		out->pz = b->cz + s * b->hl * b->uz + v * b->lz;
		out->depth = pu + extra;
	} else {
		const float s = v >= 0.0f ? 1.0f : -1.0f;
		out->nx = -s * b->lx;
		out->nz = -s * b->lz;
		out->px = b->cx + u * b->ux + s * b->hw * b->lx;
		out->pz = b->cz + u * b->uz + s * b->hw * b->lz;
		out->depth = pv + extra;
	}
}

/* One contact of the footprint with an upright obstacle. */
static bool against(Body *b, const F3DSCollider *o, Contact *out)
{
	const float orad = o->shape == F3DS_COLLIDER_CIRCLE ? o->hx :
		sqrtf(o->hx * o->hx + o->hz * o->hz);
	const float reach = sqrtf(b->hw * b->hw + b->hl * b->hl);
	const float dx = o->x - b->cx, dz = o->z - b->cz;
	const float lim = reach + orad + 0.05f;
	if (dx * dx + dz * dz > lim * lim)
		return false;

	/* The chassis point nearest the obstacle: its world height decides
	 * whether the car flies over a low ramp wall or passes under a bridge. */
	float u, v, qx, qz;
	box_point(b, o->x, o->z, &qx, &qz, &u, &v);
	{
		const FVec3 wp = basis_to_world(&b->basis, fvec3(v, b->centreY, u));
		const float py = b->car->pos.y + wp.y;
		if (py - 0.35f > o->y1 || py + 0.7f < o->y0)
			return false;
	}

	if (o->shape == F3DS_COLLIDER_CIRCLE) {
		out->material = o->material;
		const float ex = o->x - qx, ez = o->z - qz;
		const float d2 = ex * ex + ez * ez;
		if (d2 > o->hx * o->hx)
			return false;
		if (d2 > 1e-8f) {
			const float d = sqrtf(d2);
			out->nx = (qx - o->x) / d;
			out->nz = (qz - o->z) / d;
			out->depth = o->hx - d;
			out->px = qx;
			out->pz = qz;
			return out->depth > 0.0f;
		}
		/* The trunk sits inside the bodywork: out through the nearest face. */
		face_exit(b, u, v, o->hx, out);
		return true;
	}

	/* Box against box: the four axes of the two rectangles decide. */
	const float c = cosf(o->yaw), s = sinf(o->yaw);
	const float ax0 = s, az0 = c;      /* along the obstacle */
	const float ax1 = c, az1 = -s;     /* across it */
	const float axes[4][2] = { { b->ux, b->uz }, { b->lx, b->lz }, { ax0, az0 }, { ax1, az1 } };
	float best = 1e9f, bnX = 0.0f, bnZ = 0.0f;
	for (int k = 0; k < 4; ++k) {
		const float nx = axes[k][0], nz = axes[k][1];
		const float ra = b->hl * fabsf(nx * b->ux + nz * b->uz) +
			b->hw * fabsf(nx * b->lx + nz * b->lz);
		const float rb = o->hz * fabsf(nx * ax0 + nz * az0) +
			o->hx * fabsf(nx * ax1 + nz * az1);
		const float along = dx * nx + dz * nz;
		const float sep = fabsf(along) - (ra + rb);
		if (sep > 0.0f)
			return false;
		if (-sep < best) {
			best = -sep;
			/* Out of the obstacle: from it towards the car. */
			const float sign = along > 0.0f ? -1.0f : 1.0f;
			bnX = sign * nx;
			bnZ = sign * nz;
		}
	}
	out->nx = bnX;
	out->nz = bnZ;
	out->depth = best;
	out->material = o->material;
	/* Where the faces are really in touch: on an oblique blow the corner
	 * meets first, so the wall pushes on an arm that turns the car away
	 * from it; square on, it is the middle of the face. The blend keeps
	 * the point from jumping as the angle goes through zero. */
	const float du = clampf((bnX * b->ux + bnZ * b->uz) / CORNER_BLEND, -1.0f, 1.0f);
	const float dl = clampf((bnX * b->lx + bnZ * b->lz) / CORNER_BLEND, -1.0f, 1.0f);
	out->px = b->cx - du * b->hl * b->ux - dl * b->hw * b->lx;
	out->pz = b->cz - du * b->hl * b->uz - dl * b->hw * b->lz;
	return true;
}

/* The corner nearest a blow bends: intensity and direction of the impact
 * decide which wheels take it, and with them the spring, damper and
 * alignment of that corner (the shared damage channel). Shared by the impact
 * itself and by the grinding of a scrape along a surface. */
static void hurt(F3DSVehicleState *car, float tw, float wb, float ax, float az, float total)
{
	if (total <= 0.0f)
		return;
	float w[4], sum = 0.0f;
	for (int i = 0; i < 4; ++i) {
		const float wx = (i & 1 ? -0.5f : 0.5f) * tw;
		const float wz = (i < 2 ? 0.5f : -0.5f) * wb;
		const float dx = ax - wx, dz = az - wz;
		w[i] = 1.0f / (dx * dx + dz * dz + 0.09f);
		sum += w[i];
	}
	for (int i = 0; i < 4; ++i)
		car->damage[i] = clampf(car->damage[i] + total * w[i] / sum, 0.0f, 1.0f);
}

/* One blow on the bodywork. The corner nearest the contact takes the
 * mechanical damage, and the panel bends by the very amount it just took, so
 * the dents the player sees are the mechanical state, not a parallel story:
 * repair the damage and the dents go with it. A knock too light to bend a
 * corner still leaves a cosmetic mark. */
static void bend(F3DSVehicleState *car, const Body *b, float ax, float az,
	float pushX, float pushZ, float speed)
{
	const float dmg = speed >= DAMAGE_AT ? fminf((speed - DAMAGE_AT) * 0.02f, 0.30f) : 0.0f;
	if (dmg > 0.0f) {
		hurt(car, b->tw, b->wb, ax, az, dmg);
		dent_add_patch(car, ax, az, pushX, pushZ, dmg * 1.5f + 0.02f,
			fminf(0.45f + 0.05f * speed, 1.4f));
	} else if (speed > 0.0f) {
		dent_add(car, ax, az, pushX, pushZ, speed);
	}
}

/* n: unit normal pointing out of the obstacle, depth: penetration, dt: the
 * frame the penetration happened over. "other", when given, is the car that
 * was hit rather than the ground: it shares the impulse, turning about its
 * own centre of mass, and is given at rest in the frame this runs in.
 * Returns the speed at which the two met, 0 when nothing was driven home. */
static float respond(Body *b, float px, float pz, float nx, float nz, float depth,
	uint8_t material, float dt, const Body *other, F3DSHit *strongest)
{
	F3DSVehicleState *car = b->car;
	car->pos.x += nx * depth;
	car->pos.z += nz * depth;
	b->cx += nx * depth;
	b->cz += nz * depth;
	b->com.x += nx * depth;
	b->com.z += nz * depth;

	const float ax = px + nx * depth - b->com.x;
	const float az = pz + nz * depth - b->com.z;
	float vn = (car->vx + car->yawRate * az) * nx + (car->vz - car->yawRate * ax) * nz;
	const float rn = az * nx - ax * nz;
	const Matter *m = matter_of(material);
	float denom = b->invMass + rn * rn * b->invInertia;
	/* The arm of the blow on the car that was hit, and what it costs to
	 * move: two bodies share one impulse, so the effective mass of the
	 * contact is both of theirs added. */
	float rn2 = 0.0f, denom2 = 0.0f, ox = 0.0f, oz = 0.0f;
	if (other) {
		ox = px + nx * depth - other->com.x;
		oz = pz + nz * depth - other->com.z;
		rn2 = oz * nx - ox * nz;
		denom2 = other->invMass + rn2 * rn2 * other->invInertia;
		denom += denom2;
		/* The other car moves too — by the second contact of a pass it
		 * already carries the first one's impulse — so the blow closes at
		 * the speed the two approach each other, not at this car's own. */
		vn -= (other->car->vx + other->car->yawRate * oz) * nx +
			(other->car->vz - other->car->yawRate * ox) * nz;
	}
	float j = 0.0f;      /* the impulse of a blow that closed */
	float press = 0.0f;  /* the squeeze of a contact that is only rubbing */
	if (vn < 0.0f) {
		/* The bodywork crushes: the faster the blow, the less is left to
		 * spring back, and at CRUSH_SPEED nothing at all. */
		const float e = m->e * clampf(1.0f + vn / CRUSH_SPEED, 0.0f, 1.0f);
		j = -(1.0f + e) * vn / denom;
		car->vx += j * nx * b->invMass;
		car->vz += j * nz * b->invMass;
		/* The couple about the centre of mass, at its full rigid-body value. */
	} else if (depth > 0.0f && dt > 0.0f) {
		/* Not closing, but still squeezed into the surface for this frame:
		 * the bodies rub without pushing, and the rub is what the depth
		 * bought over the frame. */
		press = fminf(depth / dt, PRESS_AT) / denom;
	}
	float turn = j * rn * b->invInertia;

	const float tx = -nz, tz = nx;
	const float yaw = car->yawRate + turn;
	float vt = (car->vx + yaw * az) * tx + (car->vz - yaw * ax) * tz;
	if (other) {
		/* Rubbing is between the two surfaces: the other car's slide comes
		 * off this car's own before the friction can bite. */
		vt -= (other->car->vx + other->car->yawRate * oz) * tx +
			(other->car->vz - other->car->yawRate * ox) * tz;
	}
	const float rt = az * tx - ax * tz;
	float denomT = b->invMass + rt * rt * b->invInertia;
	float rt2 = 0.0f;
	if (other) {
		rt2 = oz * tx - ox * tz;
		denomT += other->invMass + rt2 * rt2 * other->invInertia;
	}
	const float bound = m->mu * fmaxf(j, press);
	const float jt = bound > 0.0f ? clampf(-vt / denomT, -bound, bound) : 0.0f;
	car->vx += jt * tx * b->invMass;
	car->vz += jt * tz * b->invMass;
	turn += jt * rt * b->invInertia;
	/* Between two cars the tyres and the driver's correction take most of
	 * the spin a rigid body would get: a touch must not send either car
	 * round in an instant. */
	if (other)
		turn = clampf(turn * PAIR_SPIN, -PAIR_SPIN_MAX, PAIR_SPIN_MAX);

	/* The car that was hit gives the other half of the same blow: the
	 * opposite impulse, and with it the couple that spins it. */
	if (other) {
		F3DSVehicleState *struck = other->car;
		struck->vx -= (j * nx + jt * tx) * other->invMass;
		struck->vz -= (j * nz + jt * tz) * other->invMass;
		const float turn2 = clampf(-(j * rn2 + jt * rt2) * other->invInertia * PAIR_SPIN,
			-PAIR_SPIN_MAX, PAIR_SPIN_MAX);
		struck->yawRate += turn2;
		struck->omega = fvec3_add(struck->omega,
			basis_to_body(&other->basis, fvec3(0.0f, turn2, 0.0f)));
	}

	/* A turn about the world vertical, expressed in the body frame. */
	car->omega = fvec3_add(car->omega, basis_to_body(&b->basis, fvec3(0.0f, turn, 0.0f)));
	car->yawRate += turn;
	const float closing = -vn;
	car->impact = fmaxf(car->impact, closing);

	/* The bodywork crumples where the obstacle was met. */
	const FVec3 at = basis_to_body(&b->basis, fvec3(px + nx * depth - car->pos.x, 0.0f,
		pz + nz * depth - car->pos.z));
	const FVec3 push = basis_to_body(&b->basis, fvec3(nx, 0.0f, nz));
	bend(car, b, at.x, at.z, push.x, push.z, other ? closing * F3DS_PAIR_HARSHNESS : closing);

	/* Grinding along the surface tears the bodywork too, in proportion to
	 * the friction that rubs it, and shakes the car while it lasts. */
	const float slide = fabsf(vt);
	const float work = fabsf(jt) * slide;
	if (slide > SCRAPE_AT && work > 0.0f) {
		const float worn = fminf(work * SCRAPE_DMG, 0.05f);
		hurt(car, b->tw, b->wb, at.x, at.z, worn);
		/* The wear shows: a long rub leaves a patch at least as visible
		 * as the corner damage it just added. */
		dent_add_patch(car, at.x, at.z, push.x, push.z, worn * 1.8f, 0.7f);
		car->impact = fmaxf(car->impact, fminf(slide * SCRAPE_SHAKE, 6.0f));
	}

	/* What and where this blow was: for the caller, which may have to give
	 * the other car its share, and for the sparks at the contact. */
	const F3DSHit h = { closing, slide, j, px + nx * depth, car->pos.y + b->centreY,
		pz + nz * depth, nx, nz, material };
	if (h.speed + h.slide > strongest->speed + strongest->slide)
		*strongest = h;
	if (h.speed + h.slide > car->hit.speed + car->hit.slide)
		car->hit = h;
	return closing;
}

/* Every collider, twice: the first pass moves the car out of one obstacle and
 * may push it into the next. Returns the strongest closing speed, and keeps
 * the strongest contact of the whole pass. */
static bool resolve_at(Body *b, const F3DSCollider *colliders, int count, float dt,
	const Body *other, float *closing, F3DSHit *strongest)
{
	bool hit = false;
	*closing = 0.0f;
	if (!colliders || count <= 0)
		return false;
	for (int pass = 0; pass < 2; ++pass) {
		for (int i = 0; i < count; ++i) {
			Contact ct;
			if (!against(b, &colliders[i], &ct))
				continue;
			const float vn = respond(b, ct.px, ct.pz, ct.nx, ct.nz, ct.depth,
				ct.material, dt, other, strongest);
			hit = true;
			*closing = fmaxf(*closing, vn);
		}
	}
	return hit;
}

/* The whole pass, with the car that was hit beside it when there is one. */
static bool swept_body(const F3DSVehicleDef *def, F3DSVehicleState *car,
	const F3DSCollider *colliders, int count, FVec3 from, float dt, const Body *other,
	F3DSHit *out)
{
	if (!colliders || count <= 0)
		return false;
	Body b;
	body_init(&b, def, car);

	const float tx = car->pos.x, ty = car->pos.y, tz = car->pos.z;
	const float dx = tx - from.x, dz = tz - from.z;
	const float dist = sqrtf(dx * dx + dz * dz);
	int samples = 1;
	if (dist > 0.05f) {
		samples = (int)ceilf(dist / fmaxf(fminf(b.hw, b.hl) * 0.5f, SWEEP_STEP * 0.5f));
		if (samples > SWEEP_MAX)
			samples = SWEEP_MAX;
	}

	bool hit = false;
	F3DSHit strongest = { 0 };
	for (int i = 1; i <= samples; ++i) {
		const float t = (float)i / (float)samples;
		if (i < samples) {
			/* Mid-path: stand where this sample is. */
			car->pos.x = from.x + dx * t;
			car->pos.z = from.z + dz * t;
			car->pos.y = from.y + (ty - from.y) * t;
			b.cx = car->pos.x;
			b.cz = car->pos.z;
			b.com.x = car->pos.x + b.offX;
			b.com.z = car->pos.z + b.offZ;
		} else {
			car->pos.x = tx;
			car->pos.z = tz;
			car->pos.y = ty;
			b.cx = tx;
			b.cz = tz;
			b.com.x = tx + b.offX;
			b.com.z = tz + b.offZ;
		}
		float closing;
		hit |= resolve_at(&b, colliders, count, dt, other, &closing, &strongest);
		/* Something met head on: the car stays where it stood, the rest of
		 * the step belongs to the next frame. Grazing along a kerb closes
		 * at almost no speed and keeps its way. */
		if (i < samples && closing > SWEEP_STOP)
			break;
	}
	if (out)
		*out = hit ? strongest : (F3DSHit){ 0 };
	return hit;
}

bool collision_resolve_swept(const F3DSVehicleDef *def, F3DSVehicleState *car,
	const F3DSCollider *colliders, int count, FVec3 from, float dt)
{
	return swept_body(def, car, colliders, count, from, dt, NULL, NULL);
}

/* The same against a car instead of the ground: the two share one impulse
 * and each turns about its own centre of mass, so neither is thrown as if it
 * had met a wall. Everything is worked out where the second car stands
 * still, and both are given back the frame they were taken out of. */
bool collision_resolve_pair(const F3DSVehicleDef *def, F3DSVehicleState *car,
	const F3DSCollider *colliders, int count, float dt,
	const F3DSVehicleDef *otherDef, F3DSVehicleState *other, F3DSHit *out)
{
	const float shiftX = other->vx, shiftZ = other->vz, shiftYaw = other->yawRate;
	car->vx -= shiftX;
	car->vz -= shiftZ;
	car->yawRate -= shiftYaw;
	other->vx = other->vz = other->yawRate = 0.0f;

	Body ob;
	body_init(&ob, otherDef, other);
	const bool hit = swept_body(def, car, colliders, count, car->pos, dt, &ob, out);

	car->vx += shiftX;
	car->vz += shiftZ;
	car->yawRate += shiftYaw;
	other->vx += shiftX;
	other->vz += shiftZ;
	other->yawRate += shiftYaw;
	return hit;
}

bool collision_resolve_hit(const F3DSVehicleDef *def, F3DSVehicleState *car,
	const F3DSCollider *colliders, int count, float dt, F3DSHit *out)
{
	return swept_body(def, car, colliders, count, car->pos, dt, NULL, out);
}

bool collision_resolve(const F3DSVehicleDef *def, F3DSVehicleState *car,
	const F3DSCollider *colliders, int count, float dt)
{
	return collision_resolve_swept(def, car, colliders, count, car->pos, dt);
}

/* The car that was hit takes its share where it was touched: the bodywork
 * crumples and the corner nearest the blow bends, exactly as the car that
 * drove into it would. No impulse here, only what the blow leaves behind. */
void collision_injure(const F3DSVehicleDef *def, F3DSVehicleState *car, const F3DSHit *hit)
{
	if (!car || !hit || hit->speed <= 0.0f)
		return;
	Body b;
	body_init(&b, def, car);
	const FVec3 at = basis_to_body(&b.basis,
		fvec3(hit->px - car->pos.x, 0.0f, hit->pz - car->pos.z));
	const FVec3 push = basis_to_body(&b.basis, fvec3(hit->nx, 0.0f, hit->nz));
	bend(car, &b, at.x, at.z, push.x, push.z, hit->speed * F3DS_PAIR_HARSHNESS);
	car->impact = fmaxf(car->impact, hit->speed);
	/* The strongest contact of the frame is what the sparks read. */
	if (hit->speed + hit->slide > car->hit.speed + car->hit.slide)
		car->hit = *hit;
}
