/* Road traffic. */
#include <string.h>
#include "catalog.h"
#include "traffic.h"

#define BODY_HALF_WIDTH 0.9f
#define BODY_HALF_LENGTH 2.2f
#define TRAFFIC_MASS 1100.0f
#define ACCEL 2.2f
#define BRAKE 6.5f
#define SPAWN_MIN 110.0f
#define SPAWN_MAX 260.0f
#define LOOK_BASE 8.0f
#define SCENERY_EVERY 6

int traffic_target(int level)
{
	return level == F3DS_TRAFFIC_LOW ? 5 : level == F3DS_TRAFFIC_NORMAL ? 12 : 0;
}

const char *traffic_level_name(int level)
{
	return level == F3DS_TRAFFIC_LOW ? "Faible" : level == F3DS_TRAFFIC_NORMAL ? "Normal" : "Aucun";
}

void traffic_init(F3DSTraffic *t, const F3DSWorld *world, const F3DSRoadNet *net, uint32_t seed)
{
	memset(t, 0, sizeof(*t));
	t->world = world;
	t->net = net;
	t->seed = seed;
	t->rng = rng_make(seed ^ 0x7A11Cu);
	t->level = F3DS_TRAFFIC_NONE;
}

void traffic_clear(F3DSTraffic *t)
{
	for (int i = 0; i < TRAFFIC_MAX; ++i)
		t->car[i].active = false;
}

void traffic_set_level(F3DSTraffic *t, int level)
{
	t->level = level < 0 ? 0 : level >= F3DS_TRAFFIC_LEVELS ? F3DS_TRAFFIC_LEVELS - 1 : level;
	if (t->level == F3DS_TRAFFIC_NONE)
		traffic_clear(t);
}

int traffic_count(const F3DSTraffic *t)
{
	int n = 0;
	for (int i = 0; i < TRAFFIC_MAX; ++i)
		n += t->car[i].active;
	return n;
}

/* ------------------------------------------------------------- the roads -- */

static const F3DSRoadSample *sample_at(const F3DSTraffic *t, int road, int i)
{
	const F3DSRoad *r = &t->world->roads[road];
	return &t->world->samples[r->first + (i < 0 ? 0 : i >= r->count ? r->count - 1 : i)];
}

/* Centre line at a position u (in samples) of a road. */
static void centre(const F3DSTraffic *t, int road, float u, float *x, float *z)
{
	const F3DSRoad *r = &t->world->roads[road];
	u = clampf(u, 0.0f, (float)(r->count - 1));
	int i = (int)u;
	if (i > r->count - 2)
		i = r->count - 2;
	const float f = u - (float)i;
	const F3DSRoadSample *a = sample_at(t, road, i), *b = sample_at(t, road, i + 1);
	*x = lerpf(a->x, b->x, f);
	*z = lerpf(a->z, b->z, f);
}

static void heading(const F3DSTraffic *t, const F3DSTrafficCar *c, float *tx, float *tz)
{
	float ax, az, bx, bz;
	centre(t, c->road, c->u - 0.6f * c->dir, &ax, &az);
	centre(t, c->road, c->u + 0.6f * c->dir, &bx, &bz);
	float dx = bx - ax, dz = bz - az;
	const float len = hypotf(dx, dz);
	if (len < 1e-3f) {
		dx = 0.0f;
		dz = 1.0f;
	} else {
		dx /= len;
		dz /= len;
	}
	*tx = dx;
	*tz = dz;
}

static float segment_length(const F3DSTraffic *t, int road, int i)
{
	const F3DSRoadSample *a = sample_at(t, road, i), *b = sample_at(t, road, i + 1);
	return fmaxf(hypotf(b->x - a->x, b->z - a->z), 0.5f);
}

static float lane_for(const F3DSTraffic *t, const F3DSTrafficCar *c)
{
	const int i = (int)c->u;
	const F3DSRoadSample *s = sample_at(t, c->road, i);
	if (s->flags & F3DS_SAMPLE_JUNCTION)
		return 0.0f;
	return clampf(road_half_width(s->type) * 0.5f, 1.5f, 2.8f);
}

/* Speed the road allows here: its type and the bend ahead. */
static float road_speed(const F3DSTraffic *t, const F3DSTrafficCar *c)
{
	const F3DSRoadSample *s = sample_at(t, c->road, (int)c->u);
	float v = s->type == F3DS_ROAD_HIGHWAY ? 32.0f : s->type == F3DS_ROAD_MAIN ? 22.0f : s->type == F3DS_ROAD_SECONDARY ? 16.0f : 11.0f;
	v *= c->cruise;
	/* Bend: heading change over the next stretch. */
	float x0, z0, x1, z1, x2, z2;
	centre(t, c->road, c->u, &x0, &z0);
	centre(t, c->road, c->u + 1.5f * c->dir, &x1, &z1);
	centre(t, c->road, c->u + 4.0f * c->dir, &x2, &z2);
	const float ax = x1 - x0, az = z1 - z0, bx = x2 - x1, bz = z2 - z1;
	const float la = hypotf(ax, az), lb = hypotf(bx, bz);
	if (la > 0.5f && lb > 0.5f) {
		const float turn = acosf(clampf((ax * bx + az * bz) / (la * lb), -1.0f, 1.0f));
		const float radius = (la + lb) / fmaxf(turn, 0.02f);
		v = fminf(v, sqrtf(2.8f * radius));
	}
	return fmaxf(v, 3.0f);
}

/* Moves the cursor along the road and onto the next one at its end. */
static void advance(F3DSTraffic *t, F3DSTrafficCar *c, float distance)
{
	const F3DSWorld *w = t->world;
	while (distance > 0.0f) {
		const F3DSRoad *r = &w->roads[c->road];
		const int seg = (int)clampf(c->u - (c->dir < 0 && c->u == floorf(c->u) ? 1.0f : 0.0f), 0.0f,
			(float)(r->count - 2));
		const float len = segment_length(t, c->road, seg);
		const float toEnd = c->dir > 0 ? (float)(seg + 1) - c->u : c->u - (float)seg;
		const float need = toEnd * len;
		if (distance < need) {
			c->u += c->dir * distance / len;
			return;
		}
		distance -= need;
		c->u = c->dir > 0 ? (float)(seg + 1) : (float)seg;
		if ((c->dir > 0 && seg + 1 < r->count - 1) || (c->dir < 0 && seg > 0))
			continue;
		/* End of the road: choose the way on, not back unless it is a dead end. */
		const int end = c->dir > 0 ? 1 : 0;
		const F3DSNetNode *n = &t->net->node[t->net->roadNode[c->road][end]];
		int options[NET_ARM_MAX], count = 0;
		for (int a = 0; a < n->arms; ++a) {
			const int rd = n->arm[a].road;
			if (rd == c->road && n->arm[a].end == end)
				continue;
			if (!(NET_PAVED & (1u << w->roads[rd].type)) || w->roads[rd].count < 2)
				continue;
			options[count++] = a;
		}
		if (count == 0) {
			c->dir = -c->dir;           /* dead end: turn round */
			c->leave = true;
			c->speed = fminf(c->speed, 3.0f);
			continue;
		}
		const F3DSNetArm *arm = &n->arm[options[rng_int(&t->rng, count)]];
		c->road = arm->road;
		c->dir = arm->end == 0 ? 1 : -1;
		c->u = arm->end == 0 ? 0.0f : (float)(w->roads[arm->road].count - 1);
	}
}

/* ---------------------------------------------------------- obstacles ----- */

/* Distance to something in the lane ahead, and its speed along the lane. */
static void look_lane(const F3DSTrafficCar *c, float laneAt, float ox, float oz, float ovx, float ovz,
	float half, float limit, float *gap, float *lead)
{
	const float rx = ox - c->x, rz = oz - c->z;
	const float f = rx * c->tx + rz * c->tz;
	if (f <= 0.0f || f > limit + BODY_HALF_LENGTH + half)
		return;
	/* Left of the heading (tx, tz) is (tz, -tx). */
	const float side = rx * c->tz - rz * c->tx;
	/* "side" is relative to the car, which itself sits at c->lane: compare lanes. */
	if (fabsf(side - (laneAt - c->lane)) > BODY_HALF_WIDTH + 1.3f)
		return;
	const float g = f - BODY_HALF_LENGTH - half;
	if (g < *gap) {
		*gap = g;
		*lead = fmaxf(ovx * c->tx + ovz * c->tz, 0.0f);
	}
}

/* Nearest thing in a lane ahead (the player and every traffic car but "self"). */
static float lane_gap(const F3DSTraffic *t, int self, const F3DSTrafficPlayer *p, float laneAt, float limit,
	float *lead)
{
	const F3DSTrafficCar *c = &t->car[self];
	float gap = INFINITY, l = 0.0f;
	look_lane(c, laneAt, p->x, p->z, p->vx, p->vz, p->halfLength, limit, &gap, &l);
	for (int j = 0; j < TRAFFIC_MAX; ++j) {
		const F3DSTrafficCar *o = &t->car[j];
		if (j != self && o->active)
			look_lane(c, laneAt, o->x, o->z, o->tx * o->speed, o->tz * o->speed, BODY_HALF_LENGTH, limit,
				&gap, &l);
	}
	if (lead)
		*lead = l;
	return gap;
}

/* Is something alongside or just behind the car in a lane (still to be passed)? */
static bool lane_beside(const F3DSTraffic *t, int self, const F3DSTrafficPlayer *p, float laneAt,
	float behind, float ahead)
{
	const F3DSTrafficCar *c = &t->car[self];
	for (int j = -1; j < TRAFFIC_MAX; ++j) {
		float ox, oz;
		if (j < 0) { ox = p->x; oz = p->z; }
		else if (j != self && t->car[j].active) { ox = t->car[j].x; oz = t->car[j].z; }
		else continue;
		const float rx = ox - c->x, rz = oz - c->z;
		const float f = rx * c->tx + rz * c->tz, side = rx * c->tz - rz * c->tx;
		if (f > -behind && f < ahead && fabsf(side - (laneAt - c->lane)) < BODY_HALF_WIDTH + 1.3f)
			return true;
	}
	return false;
}

/* Distance to the next junction ahead on this road, or INFINITY. */
static float junction_ahead(const F3DSTraffic *t, const F3DSTrafficCar *c, float limit)
{
	const F3DSRoad *r = &t->world->roads[c->road];
	float d = 0.0f;
	int i = (int)c->u;
	for (int k = 0; k < 40 && d < limit; ++k) {
		const int seg = c->dir > 0 ? i + k : i - k;
		if (seg < 0 || seg >= r->count)
			return d + 8.0f < limit ? d + 8.0f : INFINITY; /* the road ends: a junction or dead end */
		if (k > 0 && (sample_at(t, c->road, seg)->flags & F3DS_SAMPLE_JUNCTION))
			return d;
		d += segment_length(t, c->road, seg < r->count - 1 ? seg : r->count - 2);
	}
	return INFINITY;
}

static float scenery_gap(const F3DSTraffic *t, const F3DSTrafficCar *c, F3DSScenery *scenery, float limit)
{
	if (!scenery)
		return INFINITY;
	F3DSCollider found[24];
	const float px = c->x + c->tx * limit * 0.5f, pz = c->z + c->tz * limit * 0.5f;
	const int n = scenery_colliders(scenery, px, pz, limit * 0.5f + 2.0f, found, 24);
	float best = INFINITY;
	for (int i = 0; i < n; ++i) {
		const F3DSCollider *o = &found[i];
		if (o->y1 < c->y + 0.3f || o->y0 > c->y + 1.6f)
			continue;
		/* Probe along the lane. */
		for (float d = 2.5f; d <= limit; d += 2.5f) {
			const float x = c->x + c->tx * d, z = c->z + c->tz * d;
			bool inside;
			if (o->shape == F3DS_COLLIDER_CIRCLE) {
				inside = hypotf(x - o->x, z - o->z) < o->hx + 1.1f;
			} else {
				const float dx = x - o->x, dz = z - o->z;
				const float u = dx * cosf(o->yaw) - dz * sinf(o->yaw);
				const float v = dx * sinf(o->yaw) + dz * cosf(o->yaw);
				inside = fabsf(u) < o->hx + 1.1f && fabsf(v) < o->hz + 1.1f;
			}
			if (inside) {
				best = fminf(best, d - BODY_HALF_LENGTH);
				break;
			}
		}
	}
	(void)t;
	return best;
}

/* ------------------------------------------------------------- stepping --- */

static void place_pose(F3DSTraffic *t, F3DSTrafficCar *c)
{
	float cx, cz;
	centre(t, c->road, c->u, &cx, &cz);
	heading(t, c, &c->tx, &c->tz);
	c->x = cx + c->tz * c->lane + c->offX;
	c->z = cz - c->tx * c->lane + c->offZ;
	c->yaw = atan2f(c->tx, c->tz);
}

static bool spawn(F3DSTraffic *t, const F3DSTrafficPlayer *p)
{
	const F3DSWorld *w = t->world;
	int slot = -1;
	for (int i = 0; i < TRAFFIC_MAX && slot < 0; ++i)
		if (!t->car[i].active)
			slot = i;
	if (slot < 0)
		return false;
	const float angle = rng_range(&t->rng, 0.0f, 2.0f * F3DS_PI);
	const float dist = rng_range(&t->rng, SPAWN_MIN, SPAWN_MAX);
	const float x = clampf(p->x + sinf(angle) * dist, -w->half + 20.0f, w->half - 20.0f);
	const float z = clampf(p->z + cosf(angle) * dist, -w->half + 20.0f, w->half - 20.0f);
	F3DSRoadHit hit;
	if (!world_road_nearest(w, x, z, 40.0f, &hit))
		return false;
	const int road = roadnet_road_of_sample(t->net, hit.sample);
	if (road < 0 || !(NET_PAVED & (1u << w->roads[road].type)))
		return false;
	if (w->samples[hit.sample].flags & (F3DS_SAMPLE_JUNCTION | F3DS_SAMPLE_TUNNEL))
		return false;
	F3DSTrafficCar c;
	memset(&c, 0, sizeof(c));
	c.active = true;
	c.road = road;
	c.dir = rng_int(&t->rng, 2) ? 1 : -1;
	c.u = (float)(hit.sample - w->roads[road].first) + hit.t;
	c.cruise = rng_range(&t->rng, 0.72f, 0.98f);
	c.accel = rng_range(&t->rng, 1.5f, 2.6f);
	c.comfort = rng_range(&t->rng, 2.2f, 3.4f);
	c.gapTime = rng_range(&t->rng, 1.2f, 2.1f);
	c.patience = rng_range(&t->rng, 0.55f, 0.82f);
	c.car = rng_int(&t->rng, F3DS_CAR_COUNT);
	c.paint = rng_int(&t->rng, F3DS_PAINT_COUNT);
	c.lane = c.laneAim = lane_for(t, &c);
	place_pose(t, &c);
	if (hypotf(c.x - p->x, c.z - p->z) < TRAFFIC_NEAR)
		return false;
	for (int i = 0; i < TRAFFIC_MAX; ++i)
		if (t->car[i].active && hypotf(t->car[i].x - c.x, t->car[i].z - c.z) < 14.0f)
			return false;
	c.speed = road_speed(t, &c) * 0.8f;
	t->car[slot] = c;
	return true;
}

void traffic_step(F3DSTraffic *t, const F3DSTrafficPlayer *p, F3DSScenery *scenery, float dt)
{
	if (!t->world || !t->net || t->level == F3DS_TRAFFIC_NONE)
		return;
	++t->tick;
	/* Make and remove cars. */
	t->spawnTimer -= dt;
	if (t->spawnTimer <= 0.0f) {
		t->spawnTimer = 0.2f;
		if (traffic_count(t) < traffic_target(t->level))
			spawn(t, p);
	}
	for (int i = 0; i < TRAFFIC_MAX; ++i) {
		F3DSTrafficCar *c = &t->car[i];
		if (!c->active)
			continue;
		if (hypotf(c->x - p->x, c->z - p->z) > TRAFFIC_FAR || traffic_count(t) > traffic_target(t->level) + 2 ||
		    c->stuck > 40.0f ||
		    (c->leave && hypotf(c->x - p->x, c->z - p->z) > 70.0f)) {
			c->active = false;
			continue;
		}
		/* What is in the way. */
		const float limit = LOOK_BASE + c->speed * 2.2f;
		float lead = 0.0f;
		float gap = lane_gap(t, i, p, c->lane, limit, &lead);
		if ((t->tick + i) % SCENERY_EVERY == 0)
			c->blockGap = scenery_gap(t, c, scenery, limit);
		if (c->blockGap < gap) {
			gap = c->blockGap;
			lead = 0.0f;
		}
		const float home = lane_for(t, c);
		const float roadLane = clampf(road_half_width(sample_at(t, c->road, (int)c->u)->type) * 0.5f, 1.5f, 2.8f);
		float allowed = road_speed(t, c);
		float v0 = allowed;
		/* Slow down for a junction or the end of the road. */
		const float jd = junction_ahead(t, c, 60.0f);
		if (isfinite(jd))
			v0 = fminf(v0, 4.5f + sqrtf(2.0f * 2.5f * fmaxf(jd - 4.0f, 0.0f)));
		/* Overtaking: a slow car ahead, a clear road and no junction or sharp bend. */
		const bool openRoad = !(sample_at(t, c->road, (int)c->u)->flags & F3DS_SAMPLE_TUNNEL) && !(jd < 24.0f) && allowed > 6.0f;
		if (c->passing == 0) {
			if (openRoad && c->stun <= 0.0f && isfinite(gap) && gap < 22.0f && c->speed > 1.5f &&
			    lead < c->patience * v0 && lead > 1.0f && c->blockGap > 150.0f) {
				const float need = 70.0f + 2.0f * (v0 + lead);
				float o;
				if (!isfinite(lane_gap(t, i, p, -roadLane, need, &o)) && !lane_beside(t, i, p, -roadLane, 14.0f, 10.0f)) {
					c->passing = 1;
					c->passTime = 0.0f;
				}
			}
		} else {
			c->passTime += dt;
			float o;
			const bool oncoming = isfinite(lane_gap(t, i, p, -roadLane, 38.0f + 1.5f * c->speed, &o));
			const bool alongside = lane_beside(t, i, p, roadLane, 9.0f, 14.0f);
			if (!openRoad || c->passTime > 14.0f || (oncoming && c->passTime < 2.0f) ||
			    (!alongside && c->passTime > 1.2f) || (oncoming && !alongside)) {
				c->passing = 0;
			} else if (oncoming && alongside) {
				/* Too late to go back in: floor it. */
				v0 = fminf(allowed * 1.3f, 30.0f);
			}
			if (c->passing) {
				v0 = fmaxf(v0, fminf(allowed * 1.25f, 26.0f));
				/* In the other lane the car in its own lane no longer holds it back. */
				if (fabsf(c->lane + roadLane) < 1.4f) {
					gap = lane_gap(t, i, p, c->lane, limit, &lead);
					if (c->blockGap < gap) { gap = c->blockGap; lead = 0.0f; }
				}
			}
		}
		/* Dodge a car coming at us that strays towards our side. */
		float dodge = 0.0f;
		if (c->passing == 0) {
			float ol;
			const float og = lane_gap(t, i, p, c->lane - 2.4f, 45.0f, &ol);
			float nx = 0.0f;
			if (isfinite(og)) {
				/* Only a car heading our way matters: "ol" is its speed along our heading, so
				 * an oncoming one reads zero; check against the player's velocity. */
				nx = (p->vx * c->tx + p->vz * c->tz) < -2.0f ? 1.0f : 0.0f;
			}
			dodge = nx * clampf(0.9f - og * 0.012f, 0.0f, 0.8f);
		}
		c->evade += clampf(dodge - c->evade, -1.0f * dt, 1.6f * dt);
		/* Intelligent driver model: allowed road term minus the gap term. */
		const float a = c->accel, b = c->comfort;
		const float v = c->speed;
		float acc = a * (1.0f - powf(v / fmaxf(v0, 1.0f), 4.0f));
		if (isfinite(gap)) {
			const float sStar = 2.0f + fmaxf(0.0f, v * c->gapTime + v * (v - lead) / (2.0f * sqrtf(a * b)));
			const float r = sStar / fmaxf(gap, 0.3f);
			acc -= a * r * r;
		}
		if (c->stun > 0.0f) {
			c->stun -= dt;
			acc = -BRAKE;
		}
		acc = clampf(acc, -8.5f, a);
		c->accelNow = acc;
		c->speed = fmaxf(v + acc * dt, 0.0f);
		if (c->stun > 0.0f && c->speed < 0.3f)
			c->speed = 0.0f;
		c->braking = acc < -1.4f || c->speed < 0.3f;
		c->stuck = c->speed < 0.3f ? c->stuck + dt : 0.0f;
		advance(t, c, c->speed * dt);
		c->wheelRot = fmodf(c->wheelRot + c->speed * dt / 0.31f, 2.0f * F3DS_PI);
		/* Lane keeping, and the shove of a collision fading away. */
		c->laneAim = c->passing ? -roadLane : clampf(home + c->evade, -4.0f, home + 0.9f);
		c->lane += clampf(c->laneAim - c->lane, -1.5f * dt, 1.5f * dt);
		c->offX += c->shoveX * dt;
		c->offZ += c->shoveZ * dt;
		const float fade = 1.0f - fminf(dt * 1.5f, 1.0f);
		c->shoveX *= fade;
		c->shoveZ *= fade;
		c->offX *= 1.0f - fminf(dt * 0.4f, 1.0f);
		c->offZ *= 1.0f - fminf(dt * 0.4f, 1.0f);
		place_pose(t, c);
	}
}

void traffic_pose(F3DSTraffic *t)
{
	for (int i = 0; i < TRAFFIC_MAX; ++i) {
		F3DSTrafficCar *c = &t->car[i];
		if (!c->active)
			continue;
		const float ref = sample_at(t, c->road, (int)c->u)->y + 1.0f;
		const float fx = c->x + c->tx * 1.3f, fz = c->z + c->tz * 1.3f;
		const float rx = c->x - c->tx * 1.3f, rz = c->z - c->tz * 1.3f;
		const float lx = c->x + c->tz * 0.8f, lz = c->z - c->tx * 0.8f;
		const float rrx = c->x - c->tz * 0.8f, rrz = c->z + c->tx * 0.8f;
		const float hf = world_height_at(t->world, fx, fz, ref), hr = world_height_at(t->world, rx, rz, ref);
		const float hl = world_height_at(t->world, lx, lz, ref), hrr = world_height_at(t->world, rrx, rrz, ref);
		c->y = 0.25f * (hf + hr + hl + hrr) + 0.0f;
		const float forward = (hf - hr) / 2.6f, left = (hl - hrr) / 1.6f;
		const FVec3 up = fvec3_normalize(fvec3(-c->tx * forward - c->tz * left, 1.0f,
			-c->tz * forward + c->tx * left));
		const F3DSBasis b = basis_from_up(c->yaw, up);
		c->orient = basis_quat(&b);
	}
}

bool traffic_collide(F3DSTraffic *t, const F3DSVehicleDef *def, F3DSVehicleState *car,
	float dt)
{
	bool any = false;
	for (int i = 0; i < TRAFFIC_MAX; ++i) {
		F3DSTrafficCar *c = &t->car[i];
		if (!c->active || fabsf(c->x - car->pos.x) > 7.0f || fabsf(c->z - car->pos.z) > 7.0f)
			continue;
		F3DSCollider box = { c->x, c->z, BODY_HALF_WIDTH, BODY_HALF_LENGTH, c->yaw, c->y - 0.1f,
			c->y + 1.5f, F3DS_COLLIDER_BOX, F3DS_MATTER_METAL };
		/* The other car moves: meet it at the speed relative to it. */
		const float cvx = c->tx * c->speed, cvz = c->tz * c->speed;
		const float vx = car->vx, vz = car->vz;
		car->vx -= cvx;
		car->vz -= cvz;
		const float rx = car->vx, rz = car->vz;
		if (collision_resolve(def, car, &box, 1, dt)) {
			/* Whatever the player lost, the other car gained. */
			const float dvx = car->vx - rx, dvz = car->vz - rz;
			const float ratio = def->mass / TRAFFIC_MASS;
			const float along = -(dvx * c->tx + dvz * c->tz) * ratio;
			c->speed = clampf(c->speed + along, 0.0f, 40.0f);
			c->shoveX -= dvx * ratio * 0.5f;
			c->shoveZ -= dvz * ratio * 0.5f;
			c->stun = 3.0f;
			any = true;
		}
		car->vx += cvx;
		car->vz += cvz;
		(void)vx;
		(void)vz;
	}
	return any;
}

int traffic_others(const F3DSTraffic *t, F3DSOtherCar *out, int max)
{
	int n = 0;
	for (int i = 0; i < TRAFFIC_MAX && n < max; ++i) {
		const F3DSTrafficCar *c = &t->car[i];
		if (!c->active)
			continue;
		F3DSOtherCar *o = &out[n++];
		memset(o, 0, sizeof(*o));
		o->pos = fvec3(c->x, c->y, c->z);
		o->orient = c->orient;
		o->wheelRot = c->wheelRot;
		o->car = c->car;
		o->paint = c->paint;
		o->rim = 0;
		o->braking = c->braking;
	}
	return n;
}
