/* Car footprint = three circles along the chassis, tested against upright
 * circles and boxes, with an impulse response that includes yaw. */
#include "bodydent.h"
#include "physics.h"

#define RESTITUTION 0.18f
#define WALL_FRICTION 0.25f

typedef struct {
	F3DSVehicleState *car;
	FVec3 com;          /* world */
	float invMass, invInertia;
	F3DSBasis basis;
} Body;

/* n: unit normal pointing out of the obstacle, depth: penetration. */
static void respond(Body *b, float cx, float cz, float radius, float nx, float nz, float depth)
{
	F3DSVehicleState *car = b->car;
	car->pos.x += nx * depth;
	car->pos.z += nz * depth;
	b->com.x += nx * depth;
	b->com.z += nz * depth;

	const float ax = cx + nx * depth - nx * radius - b->com.x;
	const float az = cz + nz * depth - nz * radius - b->com.z;
	const float vn = (car->vx + car->yawRate * az) * nx + (car->vz - car->yawRate * ax) * nz;
	if (vn >= 0.0f)
		return;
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
	const FVec3 at = basis_to_body(&b->basis, fvec3(cx + nx * (depth - radius) - car->pos.x, 0.0f,
		cz + nz * (depth - radius) - car->pos.z));
	const FVec3 push = basis_to_body(&b->basis, fvec3(nx, 0.0f, nz));
	dent_add(car, at.x, at.z, push.x, push.z, -vn);
}

static bool against(Body *b, float cx, float cz, float radius, const F3DSCollider *o)
{
	const float dx = cx - o->x, dz = cz - o->z;
	if (o->shape == F3DS_COLLIDER_CIRCLE) {
		const float limit = radius + o->hx;
		const float d2 = dx * dx + dz * dz;
		if (d2 >= limit * limit)
			return false;
		const float d = sqrtf(d2);
		const float nx = d > 1e-4f ? dx / d : 1.0f, nz = d > 1e-4f ? dz / d : 0.0f;
		respond(b, cx, cz, radius, nx, nz, limit - d);
		return true;
	}
	const float c = cosf(o->yaw), s = sinf(o->yaw);
	const float u = dx * c - dz * s, v = dx * s + dz * c; /* across, along */
	float lu, lv, depth;
	if (fabsf(u) < o->hx && fabsf(v) < o->hz) {
		/* Centre inside the box: leave by the nearest face. */
		const float pu = o->hx - fabsf(u), pv = o->hz - fabsf(v);
		lu = pu < pv ? (u >= 0.0f ? 1.0f : -1.0f) : 0.0f;
		lv = pu < pv ? 0.0f : (v >= 0.0f ? 1.0f : -1.0f);
		depth = fminf(pu, pv) + radius;
	} else {
		lu = u - clampf(u, -o->hx, o->hx);
		lv = v - clampf(v, -o->hz, o->hz);
		const float d = sqrtf(lu * lu + lv * lv);
		if (d >= radius || d < 1e-6f)
			return false;
		lu /= d;
		lv /= d;
		depth = radius - d;
	}
	respond(b, cx, cz, radius, lu * c + lv * s, -lu * s + lv * c, depth);
	return true;
}

bool collision_resolve(const F3DSVehicleDef *def, F3DSVehicleState *car,
	const F3DSCollider *colliders, int count)
{
	bool hit = false;
	if (!colliders || count <= 0)
		return false;
	const float radius = def->trackWidth * 0.5f + 0.15f;
	const float reach = fmaxf(def->wheelBase * 0.5f + 0.75f - radius, 0.0f);
	const FVec3 centre = physics_centre(def, car);
	Body b = { car, { 0, 0, 0 }, 1.0f / def->mass, 1.0f / physics_inertia(def).y,
		quat_basis(car->orient) };
	b.com = fvec3_add(car->pos, basis_to_world(&b.basis, centre));

	for (int c = -1; c <= 1; ++c) {
		for (int i = 0; i < count; ++i) {
			const F3DSCollider *o = &colliders[i];
			/* Recomputed after every response: the car has just moved. */
			const FVec3 p = fvec3_add(car->pos, basis_to_world(&b.basis,
				fvec3(0.0f, centre.y, reach * c)));
			/* Flying above or passing under the obstacle. */
			if (p.y - 0.35f > o->y1 || p.y + 0.7f < o->y0)
				continue;
			if (fabsf(p.x - o->x) > o->hx + o->hz + 4.0f || fabsf(p.z - o->z) > o->hx + o->hz + 4.0f)
				continue;
			hit |= against(&b, p.x, p.z, radius, o);
		}
	}
	return hit;
}
