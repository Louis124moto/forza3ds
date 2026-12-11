/* The car is an oriented box: front, rear, sides and corners of the bodywork
 * (its visual size, so the rendered body is what meets the obstacle), met by
 * upright circles and boxes, with an impulse response that includes yaw.
 * Contacts are resolved one after another, the car moving out of each, so a
 * wedge or a kerb touching two sides at once is settled in a second pass.
 *
 * collision_resolve_swept also tests the path travelled since "from": a fast
 * car cannot step over a thin trunk between two simulation steps, and a real
 * closing speed stops the advance where the obstacle stands. */
#include "bodydent.h"
#include "catalog.h"
#include "physics.h"

#define RESTITUTION 0.18f
#define WALL_FRICTION 0.25f
#define SWEEP_STEP 0.40f          /* m between two samples of the path */
#define SWEEP_MAX 32
#define SWEEP_STOP 0.75f          /* m/s of closing speed that stops the sweep */
#define DAMAGE_AT 5.0f            /* m/s below which an impact bends nothing */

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
	const float sup = b->hl * fabsf(bnX * b->ux + bnZ * b->uz) +
		b->hw * fabsf(bnX * b->lx + bnZ * b->lz);
	out->nx = bnX;
	out->nz = bnZ;
	out->depth = best;
	out->px = b->cx - bnX * sup;
	out->pz = b->cz - bnZ * sup;
	return true;
}

/* The corner nearest the blow bends: intensity and direction of the impact
 * decide which wheels take it, and with them the spring, damper and
 * alignment of that corner (the shared damage channel). */
static void corner_damage(Body *b, float ax, float az, float speed)
{
	if (speed < DAMAGE_AT)
		return;
	const float total = fminf((speed - DAMAGE_AT) * 0.02f, 0.30f);
	float w[4], sum = 0.0f;
	for (int i = 0; i < 4; ++i) {
		const float wx = (i & 1 ? -0.5f : 0.5f) * b->tw;
		const float wz = (i < 2 ? 0.5f : -0.5f) * b->wb;
		const float dx = ax - wx, dz = az - wz;
		w[i] = 1.0f / (dx * dx + dz * dz + 0.09f);
		sum += w[i];
	}
	for (int i = 0; i < 4; ++i)
		b->car->damage[i] = clampf(b->car->damage[i] + total * w[i] / sum, 0.0f, 1.0f);
}

/* n: unit normal pointing out of the obstacle, depth: penetration.
 * Returns the speed at which the two met, 0 when nothing was driven home. */
static float respond(Body *b, float px, float pz, float nx, float nz, float depth)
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
	const float vn = (car->vx + car->yawRate * az) * nx + (car->vz - car->yawRate * ax) * nz;
	if (vn >= 0.0f)
		return 0.0f;
	const float rn = az * nx - ax * nz;
	const float j = -(1.0f + RESTITUTION) * vn / (b->invMass + rn * rn * b->invInertia);
	car->vx += j * nx * b->invMass;
	car->vz += j * nz * b->invMass;
	float turn = j * rn * b->invInertia * 0.6f;

	const float tx = -nz, tz = nx;
	const float yaw = car->yawRate + turn;
	const float vt = (car->vx + yaw * az) * tx + (car->vz - yaw * ax) * tz;
	const float rt = az * tx - ax * tz;
	const float jt = clampf(-vt / (b->invMass + rt * rt * b->invInertia),
		-WALL_FRICTION * j, WALL_FRICTION * j);
	car->vx += jt * tx * b->invMass;
	car->vz += jt * tz * b->invMass;
	turn += jt * rt * b->invInertia * 0.6f;

	/* A turn about the world vertical, expressed in the body frame. */
	car->omega = fvec3_add(car->omega, basis_to_body(&b->basis, fvec3(0.0f, turn, 0.0f)));
	car->yawRate += turn;
	car->impact = fmaxf(car->impact, -vn);

	/* The bodywork crumples where the obstacle was met. */
	const FVec3 at = basis_to_body(&b->basis, fvec3(px + nx * depth - car->pos.x, 0.0f,
		pz + nz * depth - car->pos.z));
	const FVec3 push = basis_to_body(&b->basis, fvec3(nx, 0.0f, nz));
	dent_add(car, at.x, at.z, push.x, push.z, -vn);
	corner_damage(b, at.x, at.z, -vn);
	return -vn;
}

/* Every collider, twice: the first pass moves the car out of one obstacle and
 * may push it into the next. Returns the strongest closing speed. */
static bool resolve_at(Body *b, const F3DSCollider *colliders, int count, float *closing)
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
			const float vn = respond(b, ct.px, ct.pz, ct.nx, ct.nz, ct.depth);
			hit = true;
			*closing = fmaxf(*closing, vn);
		}
	}
	return hit;
}

bool collision_resolve_swept(const F3DSVehicleDef *def, F3DSVehicleState *car,
	const F3DSCollider *colliders, int count, FVec3 from)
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
		hit |= resolve_at(&b, colliders, count, &closing);
		/* Something met head on: the car stays where it stood, the rest of
		 * the step belongs to the next frame. Grazing along a kerb closes
		 * at almost no speed and keeps its way. */
		if (i < samples && closing > SWEEP_STOP)
			break;
	}
	return hit;
}

bool collision_resolve(const F3DSVehicleDef *def, F3DSVehicleState *car,
	const F3DSCollider *colliders, int count)
{
	return collision_resolve_swept(def, car, colliders, count, car->pos);
}
