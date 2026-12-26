/* Courses, grid, checkpoints, opponents, ranking, ghost and records. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "race.h"
#include "aero.h"
#include "kit.h"
#include "rng.h"
#include "save_io.h"

#define COURSE_ROAD_MAX 6   /* courses between places; the other disciplines come after */
#define BODY_HEIGHT 0.6f
#define GRID_ROW 7.0f
#define GRID_LATERAL 1.7f
#define CP_SPACING 650.0f
#define NEAR_EVERY 6
#define RECORDS_MAGIC 0x46335243u   /* "F3RC" */
#define RECORDS_VERSION 1u

const char *race_level_name(int level)
{
	return level == RACE_EASY ? "Facile" : level == RACE_HARD ? "Difficile" : "Moyen";
}

const char *race_mode_name(int mode)
{
	return mode == RACE_MODE_TRIAL ? "Contre-la-montre" : "Course";
}

const char *race_place_suffix(int place)
{
	return place == 1 ? "er" : "e";
}

/* ----------------------------------------------------------------- courses -- */

typedef struct { int sample; float t; bool ok; } SiteHit;

static bool route_between(F3DSRoadSearch *search, const F3DSRoadNet *net, int sa, float ta, int sb, float tb,
	F3DSRoute *route)
{
	if (!roadsearch_run(search, net, sa, ta, NET_RACING))
		return false;
	return roadsearch_route(search, net, sb, tb, route);
}

static uint32_t course_key(const F3DSWorld *w, int sa, int sb)
{
	return hash_seed(hash_seed(w->seed, (uint32_t)w->km * 7919u + w->version), (uint32_t)sa * 65599u + (uint32_t)sb);
}

static bool course_ok(const F3DSRoute *route, float straight, float minLength, bool strict)
{
	if (route->count < 40 || route->length < minLength || route_check(route, minLength) != 0)
		return false;
	return !strict || route->length <= 3.4f * straight + 200.0f;
}

static bool known(const F3DSCourseList *list, int a, int b)
{
	for (int i = 0; i < list->count; ++i)
		if ((list->course[i].startSite == a && list->course[i].endSite == b) ||
		    (list->course[i].startSite == b && list->course[i].endSite == a))
			return true;
	return false;
}

static void add_course(F3DSCourseList *list, const F3DSWorld *w, int a, int b, int sa, float ta, int sb, float tb,
	const F3DSRoute *route, float straight, const char *fallbackName)
{
	F3DSCourse *c = &list->course[list->count++];
	memset(c, 0, sizeof(*c));
	c->startSite = a;
	c->endSite = b;
	c->startSample = sa;
	c->startT = ta;
	c->endSample = sb;
	c->endT = tb;
	c->length = route->length;
	c->straight = straight;
	c->kind = COURSE_ROAD;
	if (route->count > 1) {
		c->startX = route->point[0].x;
		c->startZ = route->point[0].z;
		c->endX = route->point[route->count - 1].x;
		c->endZ = route->point[route->count - 1].z;
	}
	if (a >= 0)
		snprintf(c->startName, sizeof(c->startName), "%.23s", w->sites[a].name);
	if (b >= 0)
		snprintf(c->endName, sizeof(c->endName), "%.23s", w->sites[b].name);
	c->key = course_key(w, sa, sb);
	if (a >= 0 && b >= 0)
		snprintf(c->name, sizeof(c->name), "%s > %s", w->sites[a].name, w->sites[b].name);
	else
		snprintf(c->name, sizeof(c->name), "%s", fallbackName);
	if (a < 0 || b < 0) {
		/* Not between two places: named after the nearest ones. */
		int na = 0, nb = 0;
		float da = 1e30f, db = 1e30f;
		for (int i = 0; i < w->siteCount; ++i) {
			const float x = hypotf(w->sites[i].x - c->startX, w->sites[i].z - c->startZ);
			const float y = hypotf(w->sites[i].x - c->endX, w->sites[i].z - c->endZ);
			if (x < da) { da = x; na = i; }
			if (y < db) { db = y; nb = i; }
		}
		if (w->siteCount > 0) {
			snprintf(c->startName, sizeof(c->startName), "%.23s", w->sites[na].name);
			snprintf(c->endName, sizeof(c->endName), "%.23s", w->sites[nb].name);
		}
	}
}

const char *course_kind_name(int kind)
{
	return kind == COURSE_RALLY ? "Rallye" : kind == COURSE_MOUNTAIN ? "Montagne" : kind == COURSE_DRIFT ? "Drift" : "Route";
}

int courses_of_kind(const F3DSCourseList *list, int kind)
{
	int n = 0;
	for (int i = 0; i < list->count; ++i)
		n += list->course[i].kind == kind;
	return n;
}

int course_nth_of_kind(const F3DSCourseList *list, int kind, int n)
{
	for (int i = 0; i < list->count; ++i)
		if (list->course[i].kind == kind && n-- == 0)
			return i;
	return -1;
}

/* A node of the road graph as a place on the roads of the world. */
static void node_place(const F3DSRoadNet *net, int node, int *sample, float *t)
{
	const F3DSNetArm *arm = &net->node[node].arm[0];
	const F3DSRoad *road = &net->world->roads[arm->road];
	if (arm->end == 0) {
		*sample = road->first;
		*t = 0.0f;
	} else {
		*sample = road->first + road->count - 2;
		*t = 1.0f;
	}
}

/* Share of a route run on dirt, and how much it twists (radians per km). */
static float dirt_share(const F3DSRoute *r)
{
	float dirt = 0.0f;
	for (int i = 1; i < r->count; ++i)
		if (r->point[i].type == F3DS_ROAD_DIRT)
			dirt += r->point[i].dist - r->point[i - 1].dist;
	return r->length > 1.0f ? dirt / r->length : 0.0f;
}

static float twist(const F3DSRoute *r)
{
	float total = 0.0f, prev = 0.0f;
	bool have = false;
	for (float d = 0.0f; d + 14.0f < r->length; d += 14.0f) {
		float x, z, yaw;
		route_at(r, d + 7.0f, &x, &z, &yaw);
		if (have) {
			float diff = yaw - prev;
			while (diff > F3DS_PI) diff -= 2.0f * F3DS_PI;
			while (diff < -F3DS_PI) diff += 2.0f * F3DS_PI;
			total += fabsf(diff);
		}
		prev = yaw;
		have = true;
	}
	return r->length > 1.0f ? total / r->length * 1000.0f : 0.0f;
}

/* Judges a route for a discipline: a score (> 0 to keep) among the candidates. */
static float judge(int kind, const F3DSRoute *r, float straight)
{
	if (!course_ok(r, straight, 250.0f, false))
		return 0.0f;
	const float dirt = dirt_share(r);
	switch (kind) {
	case COURSE_RALLY:
		return r->length >= 1200.0f && r->length <= 7000.0f && dirt >= 0.6f ? dirt + r->length / 20000.0f : 0.0f;
	case COURSE_MOUNTAIN: {
		const float gain = r->point[r->count - 1].y - r->point[0].y;
		return r->length >= 1500.0f && r->length <= 8000.0f && gain >= 45.0f && r->length >= 1.2f * straight &&
			dirt < 0.35f ? gain : 0.0f;
	}
	default: {
		const float bends = twist(r);
		return r->length >= 800.0f && r->length <= 3500.0f && dirt < 0.1f && bends >= 1.3f ? bends : 0.0f;
	}
	}
}

/* Looks for up to "want" courses of a discipline, each from a random place of the roads. */
static void kind_courses(F3DSCourseList *list, const F3DSWorld *w, const F3DSRoadNet *net, F3DSRoadSearch *search,
	F3DSRng *rng, int kind, int want)
{
	F3DSRoute route, bestRoute;
	route_init(&route);
	route_init(&bestRoute);
	int found = 0;
	for (int attempt = 0; attempt < 70 && found < want && list->count < COURSE_MAX && net->nodeCount > 2; ++attempt) {
		const int from = rng_int(rng, net->nodeCount);
		if (net->node[from].arms < 1)
			continue;
		int sa;
		float ta;
		node_place(net, from, &sa, &ta);
		if (!roadsearch_run(search, net, sa, ta, NET_RACING))
			continue;
		float bestScore = 0.0f;
		int bestSb = 0;
		float bestTb = 0.0f, bestStraight = 0.0f;
		for (int k = 0; k < 30; ++k) {
			const int to = rng_int(rng, net->nodeCount);
			if (to == from || net->node[to].arms < 1 || !isfinite(search->cost[to]))
				continue;
			int sb;
			float tb;
			node_place(net, to, &sb, &tb);
			const float straight = hypotf(net->node[to].x - net->node[from].x, net->node[to].z - net->node[from].z);
			if (straight < 500.0f || !roadsearch_route(search, net, sb, tb, &route))
				continue;
			const float score = judge(kind, &route, straight);
			if (score > bestScore) {
				bestScore = score;
				bestSb = sb;
				bestTb = tb;
				bestStraight = straight;
				route_free(&bestRoute);
				bestRoute = route;
				route_init(&route);
			}
		}
		if (bestScore <= 0.0f)
			continue;
		const uint32_t key = course_key(w, sa, bestSb) ^ ((uint32_t)kind * 0x9E3779B1u);
		bool dup = false;
		for (int i = 0; i < list->count; ++i)
			dup |= list->course[i].key == key;
		if (dup)
			continue;
		add_course(list, w, -1, -1, sa, ta, bestSb, bestTb, &bestRoute, bestStraight, "");
		F3DSCourse *c = &list->course[list->count - 1];
		c->kind = kind;
		c->key = key;
		const char *label = kind == COURSE_RALLY ? "Spéciale" : kind == COURSE_MOUNTAIN ? "Montée" : "Drift";
		snprintf(c->name, sizeof(c->name), "%s %.20s", label, kind == COURSE_MOUNTAIN ? c->endName : c->startName);
		++found;
	}
	route_free(&route);
	route_free(&bestRoute);
}

int courses_build(F3DSCourseList *list, const F3DSWorld *w, const F3DSRoadNet *net)
{
	memset(list, 0, sizeof(*list));
	F3DSRoadSearch search;
	if (!roadsearch_init(&search, net))
		return 0;
	F3DSRng rng = rng_make(w->seed ^ (uint32_t)w->km * 0x9E37u ^ 0xC0DEu);
	SiteHit hit[WORLD_SITE_MAX];
	int order[WORLD_SITE_MAX], uses[WORLD_SITE_MAX] = { 0 };
	const int sites = w->siteCount < WORLD_SITE_MAX ? w->siteCount : WORLD_SITE_MAX;
	for (int i = 0; i < sites; ++i) {
		F3DSRoadHit h;
		hit[i].ok = world_road_search(w, w->sites[i].roadX, w->sites[i].roadZ, &h);
		hit[i].sample = h.sample;
		hit[i].t = h.t;
		order[i] = i;
	}
	for (int i = sites - 1; i > 0; --i) {
		const int j = rng_int(&rng, i + 1), t = order[i];
		order[i] = order[j];
		order[j] = t;
	}
	F3DSRoute route;
	route_init(&route);
	/* Looser limits each time nothing was found. */
	for (int relax = 0; relax < 4 && list->count < COURSE_ROAD_MAX; ++relax) {
		const float minLength = fmaxf(250.0f, fmaxf(700.0f, 0.30f * w->size) * powf(0.6f, (float)relax));
		const float minStraight = minLength * 0.45f;
		for (int ia = 0; ia < sites && list->count < COURSE_ROAD_MAX; ++ia) {
			const int a = order[ia];
			if (!hit[a].ok || uses[a] >= 2 || !roadsearch_run(&search, net, hit[a].sample, hit[a].t, NET_RACING))
				continue;
			for (int ib = 0; ib < sites && list->count < COURSE_ROAD_MAX; ++ib) {
				const int b = order[(ib + ia) % sites];
				if (a == b || !hit[b].ok || uses[b] >= 2 || known(list, a, b))
					continue;
				const float straight = hypotf(w->sites[a].roadX - w->sites[b].roadX, w->sites[a].roadZ - w->sites[b].roadZ);
				if (straight < minStraight)
					continue;
				if (!isfinite(roadsearch_cost_to(&search, net, hit[b].sample, hit[b].t)))
					continue;
				if (!roadsearch_route(&search, net, hit[b].sample, hit[b].t, &route))
					continue;
				if (!course_ok(&route, straight, minLength, relax < 3))
					continue;
				add_course(list, w, a, b, hit[a].sample, hit[a].t, hit[b].sample, hit[b].t, &route, straight, "");
				++uses[a];
				++uses[b];
				break;   /* one course from each starting place per round */
			}
		}
	}
	/* Still none: any two places on the roads. */
	for (int attempt = 0; attempt < 80 && list->count == 0 && w->roadCount > 1; ++attempt) {
		const F3DSRoad *ra = &w->roads[rng_int(&rng, w->roadCount)], *rb = &w->roads[rng_int(&rng, w->roadCount)];
		if (ra->count < 2 || rb->count < 2)
			continue;
		const int sa = ra->first + ra->count / 2, sb = rb->first + rb->count / 2;
		if (sa == sb || !route_between(&search, net, sa, 0.0f, sb, 0.0f, &route))
			continue;
		const float straight = hypotf(w->samples[sa].x - w->samples[sb].x, w->samples[sa].z - w->samples[sb].z);
		if (course_ok(&route, straight, 250.0f, false))
			add_course(list, w, -1, -1, sa, 0.0f, sb, 0.0f, &route, straight, "Parcours de la route");
	}
	route_free(&route);
	/* One or two courses of each other discipline, when the island has the roads. */
	if (list->count > 0)
		for (int kind = COURSE_RALLY; kind < COURSE_KINDS; ++kind)
			kind_courses(list, w, net, &search, &rng, kind, 2);
	roadsearch_free(&search);
	/* Shortest first. */
	for (int i = 1; i < list->count; ++i) {
		const F3DSCourse c = list->course[i];
		int j = i;
		while (j > 0 && list->course[j - 1].length > c.length) {
			list->course[j] = list->course[j - 1];
			--j;
		}
		list->course[j] = c;
	}
	return list->count;
}

/* ----------------------------------------------------------------- records -- */

void records_clear(F3DSRecords *r)
{
	memset(r, 0, sizeof(*r));
}

const F3DSRecord *records_find(const F3DSRecords *r, uint32_t key)
{
	for (int i = 0; i < r->count; ++i)
		if (r->rec[i].key == key)
			return &r->rec[i];
	return NULL;
}

bool records_offer(F3DSRecords *r, uint32_t key, float time, int car, const float (*ghost)[3], int ghostCount)
{
	if (!(time > 0.0f) || !isfinite(time))
		return false;
	F3DSRecord *slot = NULL;
	for (int i = 0; i < r->count; ++i)
		if (r->rec[i].key == key)
			slot = &r->rec[i];
	if (slot && slot->best <= time)
		return false;
	if (!slot) {
		if (r->count < RECORD_MAX) {
			slot = &r->rec[r->count++];
		} else {
			/* The list is full: the newest course replaces the first one. */
			memmove(&r->rec[0], &r->rec[1], sizeof(F3DSRecord) * (RECORD_MAX - 1));
			slot = &r->rec[RECORD_MAX - 1];
		}
	}
	memset(slot, 0, sizeof(*slot));
	slot->key = key;
	slot->best = time;
	slot->car = car;
	slot->ghostCount = ghostCount > GHOST_MAX ? GHOST_MAX : ghostCount < 0 ? 0 : ghostCount;
	if (ghost && slot->ghostCount > 0)
		memcpy(slot->ghost, ghost, sizeof(float) * 3 * (size_t)slot->ghostCount);
	return true;
}

static bool records_valid(const void *payload)
{
	const F3DSRecords *r = payload;
	if (r->count < 0 || r->count > RECORD_MAX)
		return false;
	for (int i = 0; i < r->count; ++i) {
		const F3DSRecord *e = &r->rec[i];
		if (!(e->best > 0.0f) || !isfinite(e->best) || e->ghostCount < 0 || e->ghostCount > GHOST_MAX ||
		    e->car < 0 || e->car >= F3DS_CAR_COUNT)
			return false;
		for (int k = 0; k < e->ghostCount; ++k)
			if (!isfinite(e->ghost[k][0]) || !isfinite(e->ghost[k][1]) || !isfinite(e->ghost[k][2]))
				return false;
	}
	return true;
}

bool records_load(F3DSRecords *r, const char *path)
{
	F3DSRecords *tmp = malloc(sizeof(*tmp));
	if (!tmp)
		return false;
	const bool ok = save_read(path, RECORDS_MAGIC, RECORDS_VERSION, tmp, sizeof(*tmp), records_valid);
	if (ok)
		memcpy(r, tmp, sizeof(*r));
	free(tmp);
	return ok;
}

bool records_save(const F3DSRecords *r, const char *path)
{
	return save_write(path, RECORDS_MAGIC, RECORDS_VERSION, r, sizeof(*r), records_valid);
}

/* -------------------------------------------------------------- the route -- */

/* Nearest place of the route to (x, z) among the points first..last. */
static float track(const F3DSRoute *rt, int first, int last, float x, float z, int *index, float *progress)
{
	if (first < 0)
		first = 0;
	if (last > rt->count - 2)
		last = rt->count - 2;
	float best = INFINITY;
	for (int i = first; i <= last; ++i) {
		const F3DSRoutePoint *a = &rt->point[i], *b = a + 1;
		const float dx = b->x - a->x, dz = b->z - a->z;
		const float len2 = dx * dx + dz * dz;
		const float u = len2 > 1e-6f ? clampf(((x - a->x) * dx + (z - a->z) * dz) / len2, 0.0f, 1.0f) : 0.0f;
		const float d = hypotf(x - (a->x + dx * u), z - (a->z + dz * u));
		if (d < best) {
			best = d;
			*index = i;
			*progress = a->dist + (b->dist - a->dist) * u;
		}
	}
	return best;
}

/* Speed the bends of the route allow, and what the brakes can shed before them. */
static void speed_profile(const F3DSRoute *rt, const F3DSVehicleDef *d, int level, float *out)
{
	static const float lateral[RACE_LEVEL_COUNT] = { 0.50f, 0.66f, 0.80f };
	static const float braking[RACE_LEVEL_COUNT] = { 0.45f, 0.58f, 0.70f };
	const float mu = fminf(d->tireGrip, 1.6f);
	const int n = rt->count;
	for (int i = 0; i < n; ++i) {
		float k = 0.0f;
		for (int j = i - 2; j <= i + 2; ++j) {
			const int a = j - 2 < 0 ? 0 : j - 2, b = j + 2 >= n ? n - 1 : j + 2;
			const int m = j < 0 ? 0 : j >= n ? n - 1 : j;
			const float ax = rt->point[m].x - rt->point[a].x, az = rt->point[m].z - rt->point[a].z;
			const float bx = rt->point[b].x - rt->point[m].x, bz = rt->point[b].z - rt->point[m].z;
			const float la = hypotf(ax, az), lb = hypotf(bx, bz);
			if (la < 1.0f || lb < 1.0f)
				continue;
			const float turn = acosf(clampf((ax * bx + az * bz) / (la * lb), -1.0f, 1.0f));
			k = fmaxf(k, turn / (0.5f * (la + lb)));
		}
		float g = mu;
		const uint8_t type = rt->point[i].type;
		if (type == F3DS_ROAD_DIRT || type == F3DS_ROAD_HIDDEN)
			g *= (d->tireType == F3DS_TIRE_RALLY || d->tireType == F3DS_TIRE_OFFROAD) ? 0.85f : 0.66f;
		out[i] = fminf(sqrtf(lateral[level] * g * F3DS_GRAVITY / fmaxf(k, 1e-3f)), 95.0f);
	}
	const float brake = braking[level] * mu * F3DS_GRAVITY;
	out[n - 1] = fminf(out[n - 1], 28.0f);
	for (int i = n - 2; i >= 0; --i) {
		const float ds = rt->point[i + 1].dist - rt->point[i].dist;
		out[i] = fminf(out[i], sqrtf(out[i + 1] * out[i + 1] + 2.0f * brake * ds));
	}
}

/* ------------------------------------------------------------ the drivers -- */

static void drive(const F3DSRoute *rt, F3DSRacer *a, F3DSRaceState state, float wet)
{
	F3DSInputState *in = &a->in;
	memset(in, 0, sizeof(*in));
	in->absEnabled = in->tcsEnabled = in->escEnabled = 1;
	const F3DSVehicleState *c = &a->car;
	if (state == RACE_COUNTDOWN) {
		in->handbrake = 1;
		return;
	}
	const float speed = fmaxf(c->speed, 0.0f);
	const float look = clampf(5.0f + speed * 0.42f, 6.0f, 30.0f);
	float tx, tz, yaw;
	route_at(rt, a->progress + look, &tx, &tz, &yaw);
	const float fx = sinf(c->yaw), fz = cosf(c->yaw);
	float side = a->lateral + a->lane;
	bool rampAhead = false;
	/* A jump ramp takes one side of the road: drivers keep to the other. */
	const F3DSWorld *world = a->ref.world;
	for (int i = 0; world && i < world->rampCount; ++i) {
		const F3DSRamp *ramp = &world->ramps[i];
		const float mx = ramp->x + sinf(ramp->yaw) * ramp->length * 0.5f - c->pos.x;
		const float mz = ramp->z + cosf(ramp->yaw) * ramp->length * 0.5f - c->pos.z;
		const float ahead = mx * fx + mz * fz;
		if (ahead < -6.0f || ahead > look + 50.0f || hypotf(mx, mz) > look + 56.0f)
			continue;
		float rx, rz, ryaw;
		route_at(rt, a->progress + fmaxf(ahead, 0.0f), &rx, &rz, &ryaw);
		const float px = ramp->x + sinf(ramp->yaw) * ramp->length * 0.5f - rx;
		const float pz = ramp->z + cosf(ramp->yaw) * ramp->length * 0.5f - rz;
		if (hypotf(px, pz) > 9.0f)
			continue;
		const float l = px * cosf(ryaw) - pz * sinf(ryaw);
		rampAhead = true;
		if (ahead > look + 14.0f)
			continue;   /* far: only slow down for now */
		const float keep = l >= 0.0f ? -2.0f : 2.0f;
		if ((side - keep) * (l >= 0.0f ? 1.0f : -1.0f) > 0.0f)
			side = keep;
	}
	tx += cosf(yaw) * side;
	tz -= sinf(yaw) * side;
	const float dx = tx - c->pos.x, dz = tz - c->pos.z;
	const float forward = dx * fx + dz * fz, left = dx * fz - dz * fx;
	const float dist = fmaxf(hypotf(dx, dz), 1.0f);
	const float alpha = atan2f(left, fmaxf(forward, 0.5f));
	const float wanted = atanf(2.0f * a->def.wheelBase * sinf(alpha) / dist);
	const float lock = fmaxf(physics_steering_lock(&a->def, speed), 0.02f);
	in->steer = clampf(-wanted / lock - 0.12f * c->yawRate / lock * 0.0f, -1.0f, 1.0f);

	/* Speed: the bend ahead, as far as the brakes need to see. */
	const int ahead = a->index + 1 + (int)(speed * 0.8f / 8.0f);   /* the brakes lag behind the profile */
	const int last = rt->count - 1;
	float target = a->limit[ahead > last ? last : ahead];
	target *= 1.0f - 0.22f * wet;
	if (a->mistake > 0.0f)
		target *= 1.0f + 0.14f * fminf(a->mistake, 1.0f);   /* too much speed into the bend */
	target = fminf(target, a->cap);
	if (rampAhead)
		target = fminf(target, 16.0f);   /* a ramp beside the line: no clipping it at full speed */
	if (a->finishTime >= 0.0f) {
		target = 0.0f;
		in->steer *= 0.3f;
	}
	const float err = target - speed;
	in->throttle = err > -0.5f ? clampf(0.3f + 0.4f * err, 0.0f, 1.0f) : 0.0f;
	in->brake = err < -1.0f ? clampf((-err - 1.0f) * 0.22f, 0.0f, 1.0f) : 0.0f;
	if (a->finishTime >= 0.0f)
		in->brake = fmaxf(in->brake, 0.5f);
}

static void settle(F3DSRacer *a, const F3DSWorld *w, const F3DSRoute *rt, float dist, float lateral)
{
	float x, z, yaw;
	route_at(rt, dist, &x, &z, &yaw);
	x += cosf(yaw) * lateral;
	z -= sinf(yaw) * lateral;
	a->ref.world = w;
	a->ref.y = rt->point[route_index_at(rt, dist)].y + 1.0f;
	F3DSGround g;
	groundref_make(&g, &a->ref, 0.0f);
	physics_place(&a->def, &a->car, &g, fvec3(x, 0.0f, z), yaw);
	a->car.visualModelId = a->carId;
	a->prevPos = a->car.pos;
	a->prevOrient = a->car.orient;
	a->ref.y = a->car.pos.y + BODY_HEIGHT;
	a->progress = dist;
	a->index = route_index_at(rt, dist);
	a->stuck = a->away = 0.0f;
}

/* ----------------------------------------------------------------- the race -- */

void race_init(F3DSRace *r)
{
	memset(r, 0, sizeof(*r));
	r->finishTime = -1.0f;
	route_init(&r->route);
}

void race_stop(F3DSRace *r)
{
	for (int i = 0; i < RACE_AI_MAX; ++i) {
		free(r->racer[i].limit);
		r->racer[i].limit = NULL;
	}
	route_free(&r->route);
	r->active = false;
	r->state = RACE_IDLE;
	r->racerCount = 0;
	r->best = NULL;
}

static float car_pace(int id)
{
	F3DSVehicleDef d;
	catalog_def(id, &d);
	return (float)vehicle_pi(&d);
}

static float s_playerPace = -1.0f;
void race_set_player_def(const F3DSVehicleDef *d)
{
	s_playerPace = d ? (float)vehicle_pi(d) : -1.0f;
}

bool race_start(F3DSRace *r, const F3DSWorld *w, const F3DSRoadNet *net, const F3DSCourse *course,
	int mode, int opponents, int level, int playerCar, const F3DSRecords *records, const F3DSGroundRef *ref,
	float wet)
{
	(void)ref;
	(void)wet;
	race_stop(r);
	race_init(r);
	r->world = w;
	r->course = *course;
	r->driftCombo = 1.0f;
	r->mode = mode == RACE_MODE_RACE && course->kind == COURSE_DRIFT ? RACE_MODE_TRIAL : mode; /* nobody to slide against */
	r->level = level < 0 ? 0 : level >= RACE_LEVEL_COUNT ? RACE_LEVEL_COUNT - 1 : level;
	r->playerCar = playerCar;

	F3DSRoadSearch search;
	if (!roadsearch_init(&search, net))
		return false;
	const bool built = roadsearch_run(&search, net, course->startSample, course->startT, NET_RACING) &&
		roadsearch_route(&search, net, course->endSample, course->endT, &r->route);
	roadsearch_free(&search);
	if (!built || r->route.count < 40) {
		race_stop(r);
		return false;
	}

	/* Drift is a solo trial (r->mode), even when asked for as a race. */
	const int count = r->mode == RACE_MODE_RACE ? (opponents < 0 ? 0 : opponents > RACE_AI_MAX ? RACE_AI_MAX : opponents) : 0;
	const int slots = count + 1, rows = (slots + 1) / 2;
	r->startLine = 12.0f + GRID_ROW * (float)rows;
	if (r->startLine > r->route.length * 0.3f)
		r->startLine = r->route.length * 0.3f;
	/* Checkpoints, the last one being the finish. */
	const float total = r->route.length - r->startLine;
	int n = (int)(total / CP_SPACING);
	n = n < 3 ? 3 : n > RACE_CP_MAX ? RACE_CP_MAX : n;   /* never a single gate: no shortcut to the end */
	for (int k = 1; k <= n; ++k)
		r->cpDist[k - 1] = r->startLine + total * (float)k / (float)n;
	r->cpDist[n - 1] = r->route.length - 3.0f;
	r->cpCount = n;

	/* Opponents: cars of a pace close to the player's. */
	F3DSRng rng = rng_make(course->key ^ 0xBEEFu);
	int chosen[RACE_AI_MAX];
	{
		const float mine = s_playerPace > 0.0f ? s_playerPace : car_pace(playerCar);
		int pool[F3DS_CAR_COUNT], poolCount = 0;
		for (int i = 0; i < F3DS_CAR_COUNT; ++i)
			pool[poolCount++] = i;
		for (int i = 0; i < poolCount; ++i)
			for (int j = i + 1; j < poolCount; ++j)
				if (fabsf(car_pace(pool[j]) - mine) < fabsf(car_pace(pool[i]) - mine)) {
					const int t = pool[i];
					pool[i] = pool[j];
					pool[j] = t;
				}
		/* The eight closest, shuffled. */
		const int close = poolCount < 8 ? poolCount : 8;
		for (int i = close - 1; i > 0; --i) {
			const int j = rng_int(&rng, i + 1), t = pool[i];
			pool[i] = pool[j];
			pool[j] = t;
		}
		for (int i = 0; i < RACE_AI_MAX; ++i)
			chosen[i] = pool[i % close];
	}

	r->racerCount = count;
	for (int i = 0; i < count; ++i) {
		F3DSRacer *a = &r->racer[i];
		memset(a, 0, sizeof(*a));
		a->carId = chosen[i];
		{
			/* Rivals dress their cars too: some finish, kit and vinyl, never above the bought tiers. */
			const int base = rng_int(&rng, F3DS_PAINT_COUNT), finish = rng_int(&rng, 3), kit = rng_int(&rng, 3);
			const int vinyl = rng_int(&rng, 2) ? rng_int(&rng, F3DS_VINYL_COUNT) : 0, vcol = rng_int(&rng, F3DS_VINYL_COLORS);
			a->paint = paint_pack(base, finish, kit, vinyl, vcol);
		}
		catalog_def(a->carId, &a->def);
		/* On a route that is mostly dirt the driver fits rally tyres, as a player could. */
		if (dirt_share(&r->route) >= 0.5f)
			a->def.tireType = F3DS_TIRE_RALLY;
		a->limit = malloc(sizeof(float) * (size_t)r->route.count);
		if (!a->limit) {
			race_stop(r);
			return false;
		}
		speed_profile(&r->route, &a->def, r->level, a->limit);
		a->finishTime = -1.0f;
		a->lateral = ((i % 2) == 0 ? 1.0f : -1.0f) * GRID_LATERAL;
		a->lane = a->laneAim = 0.0f;
		a->cap = INFINITY;
		a->mistake = 0.0f;
		a->mistakeIn = (level == RACE_EASY ? 10.0f : level == RACE_MEDIUM ? 25.0f : 50.0f) * (0.6f + 0.3f * (float)i);
		a->mood = 0;
		settle(a, w, &r->route, r->startLine - 6.0f - GRID_ROW * (float)(i / 2), a->lateral);
	}
	r->playerIndex = count;
	r->playerProgress = r->startLine - 6.0f - GRID_ROW * (float)(count / 2);
	r->finishTime = -1.0f;
	r->place = count + 1;
	r->cpNext = 0;

	r->bestBefore = -1.0f;
	r->best = NULL;
	if (records) {
		const F3DSRecord *rec = records_find(records, course->key);
		if (rec) {
			memcpy(&r->bestCopy, rec, sizeof(r->bestCopy));
			r->best = &r->bestCopy;
			r->bestBefore = rec->best;
		}
	}
	r->state = RACE_COUNTDOWN;
	r->countdown = COUNTDOWN_SECONDS;
	r->active = true;
	return true;
}

static void grid_slot(const F3DSRace *r, float *x, float *z, float *yaw, float dist)
{
	float px, pz;
	route_at(&r->route, dist, &px, &pz, yaw);
	const int slot = r->racerCount;
	const float lateral = ((slot % 2) == 0 ? 1.0f : -1.0f) * GRID_LATERAL;
	*x = px + cosf(*yaw) * lateral;
	*z = pz - sinf(*yaw) * lateral;
}

void race_player_start(const F3DSRace *r, float *x, float *z, float *yaw)
{
	grid_slot(r, x, z, yaw, r->startLine - 6.0f - GRID_ROW * (float)(r->racerCount / 2));
}

void race_player_reset(const F3DSRace *r, float *x, float *z, float *yaw)
{
	const float dist = clampf(r->playerProgress - 6.0f, 0.0f, r->route.length - 10.0f);
	float px, pz;
	route_at(&r->route, dist, &px, &pz, yaw);
	*x = px;
	*z = pz;
}

void race_player_input(const F3DSRace *r, F3DSInputState *in)
{
	if (r->active && r->state == RACE_COUNTDOWN) {
		/* Held by the handbrake: the brake pedal of an automatic car at a
		 * standstill would select reverse. */
		in->throttle = 0.0f;
		in->brake = 0.0f;
		in->handbrake = 1;
		in->steer = 0.0f;
	}
}

float race_remaining(const F3DSRace *r)
{
	return fmaxf(r->route.length - 3.0f - r->playerProgress, 0.0f);
}

/* Two cars meet: they share one impulse, each turning about its own centre
 * of mass, and the one that was hit takes its dent where it was touched. */
static void collide(const F3DSVehicleDef *da, F3DSVehicleState *a, const F3DSVehicleDef *db,
	F3DSVehicleState *b, int idB, float dt)
{
	if (fabsf(a->pos.x - b->pos.x) > 6.0f || fabsf(a->pos.z - b->pos.z) > 6.0f)
		return;
	const F3DSCarVisual *vb = catalog_visual(idB);
	const F3DSCollider box = { b->pos.x, b->pos.z, vb->halfWidth, vb->halfLength, b->yaw, b->pos.y - 0.1f,
		b->pos.y + 1.4f, F3DS_COLLIDER_BOX, F3DS_MATTER_METAL };
	F3DSHit hit = { 0 };
	if (collision_resolve_pair(da, a, &box, 1, dt, db, b, &hit))
		collision_injure(db, b, &hit);
}

static void rank(F3DSRace *r)
{
	int place = 1;
	for (int i = 0; i < r->racerCount; ++i) {
		const F3DSRacer *a = &r->racer[i];
		bool ahead;
		if (r->finishTime >= 0.0f)
			ahead = a->finishTime >= 0.0f && a->finishTime < r->finishTime;
		else
			ahead = a->finishTime >= 0.0f || a->progress > r->playerProgress;
		place += ahead;
	}
	r->place = place;
}

/* Points for sliding: speed times the angle of the slide, multiplied by a chain
 * that grows while the slide lasts and is lost after a pause or a hard knock. */
static void drift_step(F3DSRace *r, const F3DSVehicleState *car, float dt)
{
	const float speed = fabsf(car->speed);
	const float angle = atan2f(fabsf(car->lateralSpeed), fmaxf(speed, 2.0f));
	const bool active = !car->airborne && speed > 7.0f && angle > 0.17f && angle < 1.4f;
	if (car->impact > 3.0f) {
		r->driftCombo = 1.0f;
		r->driftChain = 0.0f;
	}
	if (active) {
		r->driftChain += dt;
		r->driftCombo = 1.0f + fminf(r->driftChain * 0.4f, 4.0f);
		r->driftScore += speed * angle * 8.0f * r->driftCombo * dt;
		r->driftLast = 0.0f;
	} else {
		r->driftLast += dt;
		if (r->driftLast > 1.0f) {
			r->driftCombo = 1.0f;
			r->driftChain = 0.0f;
		}
	}
	r->drifting = active;
}


/* ------------------------------------------------------ among other cars -- */

typedef struct {
	float progress, lateral, speed;
} F3DSOpp;

static float lateral_of(const F3DSRoute *rt, float progress, float x, float z)
{
	float rx, rz, yaw;
	route_at(rt, progress, &rx, &rz, &yaw);
	return (x - rx) * cosf(yaw) - (z - rz) * sinf(yaw);
}

static uint32_t hash2(uint32_t a, uint32_t b)
{
	uint32_t h = a * 0x9E3779B1u ^ (b + 0x7F4A7C15u) * 0x85EBCA6Bu;
	h ^= h >> 15;
	h *= 0x2C1B3C6Du;
	h ^= h >> 13;
	return h;
}

/* What one driver does about the others: pass a slower car by the side with
 * room, hold the inside against one closing from behind, brake before a
 * crash it can see coming, and sometimes carry too much speed into a bend.
 * It only moves its line and caps its speed: the car obeys the same physics. */
float race_draft(const F3DSRace *r, const F3DSVehicleState *player, const F3DSVehicleState *self, int skip)
{
	float best = 0.0f;
	if (!r->active)
		return 0.0f;
	for (int i = 0; i < r->racerCount; ++i) {
		const F3DSVehicleState *o = &r->racer[i].car;
		if (i != skip)
			best = fmaxf(best, aero_draft(self->pos, self->yaw, self->speed, o->pos, o->yaw, o->speed));
	}
	if (skip >= 0)
		best = fmaxf(best, aero_draft(self->pos, self->yaw, self->speed, player->pos, player->yaw, player->speed));
	return best;
}

static void plan(F3DSRace *r, int i, const F3DSVehicleState *player, float dt)
{
	F3DSRacer *a = &r->racer[i];
	static const float eager[RACE_LEVEL_COUNT] = { 0.0f, 0.6f, 1.0f };
	const float level = eager[r->level];
	F3DSOpp opp[RACE_AI_MAX + 1];
	int n = 0;
	for (int j = 0; j < r->racerCount; ++j) {
		if (j == i)
			continue;
		const F3DSRacer *b = &r->racer[j];
		opp[n].progress = b->progress;
		opp[n].lateral = lateral_of(&r->route, b->progress, b->car.pos.x, b->car.pos.z);
		opp[n++].speed = b->car.speed;
	}
	opp[n].progress = r->playerProgress;
	opp[n].lateral = lateral_of(&r->route, r->playerProgress, player->pos.x, player->pos.z);
	opp[n++].speed = player->speed;

	const float mine = lateral_of(&r->route, a->progress, a->car.pos.x, a->car.pos.z);
	const float speed = fmaxf(a->car.speed, 0.0f);
	float aim = 0.0f, cap = INFINITY;
	int mood = 0;
	/* Off the road: rejoin it gently before anything else. */
	if (fabsf(mine - a->lateral) > 7.0f && a->finishTime < 0.0f) {
		aim = -(mine - a->lateral) * 0.5f;
		cap = fminf(cap, 14.0f);
		mood = 3;
	}
	for (int j = 0; j < n && mood != 3; ++j) {
		const float gap = opp[j].progress - a->progress;   /* > 0: it is ahead */
		const float side = opp[j].lateral - mine;
		if (gap > 0.0f && gap < 8.0f + speed * 1.4f && fabsf(side) < 3.4f) {
			/* A car ahead on my line. */
			const float closing = speed - opp[j].speed;
			if (level > 0.0f && closing > -1.0f) {
				const float room = opp[j].lateral > 0.0f ? -1.0f : 1.0f;   /* pass on the roomier side */
				aim = room * 3.2f * level - a->lateral;
				mood = 1;
			}
			/* It is still close and no gap opens yet: do not drive into it. */
			if (gap < 4.0f + speed * 0.5f && fabsf(side) < 2.2f)
				cap = fminf(cap, fmaxf(opp[j].speed - 0.5f * (4.0f + speed * 0.5f - gap), 2.0f));
			else if (closing > 0.0f && fabsf(side) < 2.2f && gap < closing * 1.6f + 3.0f)
				cap = fminf(cap, opp[j].speed + 1.0f);   /* time to collision under 1.6 s */
		} else if (gap < 0.0f && gap > -(10.0f + speed * 0.9f) && level > 0.5f && a->mood != 1 && fabsf(side) < 5.0f
			&& opp[j].speed > speed - 1.5f) {
			/* One closing from behind: take its line, within the road. */
			aim = clampf(side, -2.6f, 2.6f) * 0.8f - a->lateral;
			mood = 2;
		}
	}
	/* Moves of the line are smooth: about 1.6 m/s sideways. */
	a->laneAim = aim;
	a->lane += clampf(a->laneAim - a->lane, -1.6f * dt, 1.6f * dt);
	a->cap = cap;
	a->mood = mood;
	/* A mistake now and then: harder levels are cleaner. */
	if (a->mistake > 0.0f) {
		a->mistake -= dt;
	} else if (r->state == RACE_RUNNING) {
		a->mistakeIn -= dt;
		if (a->mistakeIn <= 0.0f) {
			static const float every[RACE_LEVEL_COUNT] = { 14.0f, 30.0f, 60.0f };
			const uint32_t h = hash2((uint32_t)i + 1u, r->tick);
			a->mistake = 1.2f;
			a->mistakeIn = every[r->level] * (0.5f + (float)(h & 1023u) / 1023.0f);
		}
	}
}

void race_update(F3DSRace *r, F3DSScenery *scenery, const F3DSVehicleDef *playerDef, F3DSVehicleState *player,
	F3DSRecords *records, float wet, float dt)
{
	if (!r->active || r->state == RACE_IDLE)
		return;
	++r->tick;
	if (r->state == RACE_COUNTDOWN) {
		r->countdown -= dt;
		if (r->countdown <= 0.0f) {
			r->state = RACE_RUNNING;
			r->time = 0.0f;
			r->ghostClock = 0.0f;
			r->ghostCount = 0;
		}
	} else {
		r->time += dt;
	}
	if (r->state == RACE_FINISHED)
		r->finishedFor += dt;
	if (r->splitShown > 0.0f)
		r->splitShown -= dt;

	/* Opponents. */
	for (int i = 0; i < r->racerCount; ++i) {
		F3DSRacer *a = &r->racer[i];
		a->prevPos = a->car.pos;
		a->prevOrient = a->car.orient;
		/* Obstacles only where the player is near enough for the sector cache to be warm. */
		if (scenery && (r->tick + (uint32_t)i) % NEAR_EVERY == 0) {
			if (hypotf(a->car.pos.x - player->pos.x, a->car.pos.z - player->pos.z) < 90.0f)
				a->nearCount = scenery_colliders(scenery, a->car.pos.x, a->car.pos.z, 14.0f, a->near, RACE_NEAR);
			else
				a->nearCount = 0;
		}
		plan(r, i, player, dt);
		drive(&r->route, a, r->state, wet);
		a->ref.y = a->car.pos.y + BODY_HEIGHT;
		F3DSGround g;
		groundref_make(&g, &a->ref, wet);
		a->car.draft = race_draft(r, player, &a->car, i);
		physics_step(&a->def, &a->car, &a->in, &g, dt);
		collision_resolve_swept(&a->def, &a->car, a->near, a->nearCount, a->prevPos, dt);
		a->ref.y = a->car.pos.y + BODY_HEIGHT;

		/* Where it is on the route. */
		float progress = a->progress;
		int index = a->index;
		const float away = track(&r->route, a->index - 6, a->index + 30, a->car.pos.x, a->car.pos.z, &index, &progress);
		if (away < 45.0f) {
			a->index = index;
			a->progress = fmaxf(a->progress, progress);
			if (progress < a->progress - 15.0f)
				a->progress = progress;   /* turned round */
			a->away = 0.0f;
		} else {
			a->away += dt;
		}
		if (a->finishTime < 0.0f && a->progress >= r->route.length - 8.0f && r->state == RACE_RUNNING)
			a->finishTime = r->time;
		/* Stuck, upside down or lost: back onto the road. */
		const float upY = quat_basis(a->car.orient).y.y;
		a->stuck = (a->car.speed < 1.5f && r->state == RACE_RUNNING && a->finishTime < 0.0f) ? a->stuck + dt : 0.0f;
		if ((a->stuck > 3.5f || a->away > 4.0f || upY < 0.25f || a->car.submerged > 1.0f) && a->finishTime < 0.0f) {
			settle(a, r->world, &r->route, clampf(a->progress - 4.0f, 0.0f, r->route.length - 10.0f), a->lateral * 0.5f);
		}
	}
	/* Cars touching each other. */
	for (int i = 0; i < r->racerCount; ++i) {
		for (int j = i + 1; j < r->racerCount; ++j)
			collide(&r->racer[i].def, &r->racer[i].car, &r->racer[j].def, &r->racer[j].car,
			r->racer[j].carId, dt);
		collide(&r->racer[i].def, &r->racer[i].car, playerDef, player, r->playerCar, dt);
	}

	/* The player. */
	float progress = r->playerProgress;
	int idx = route_index_at(&r->route, r->playerProgress);
	float away = track(&r->route, idx - 6, idx + 30, player->pos.x, player->pos.z, &idx, &progress);
	if (away >= 45.0f && (r->tick % 30u) == 0u) {
		/* Far from where it was: look along the whole route. */
		away = track(&r->route, 0, r->route.count - 2, player->pos.x, player->pos.z, &idx, &progress);
		if (away > 35.0f)
			away = INFINITY;
	}
	if (away < 45.0f) {
		r->playerAway = 0.0f;
		if (r->state == RACE_RUNNING && r->finishTime < 0.0f) {
			float gate = r->cpDist[r->cpNext];
			if (progress >= gate) {
				float gx, gz, gyaw;
				route_at(&r->route, gate, &gx, &gz, &gyaw);
				if (hypotf(player->pos.x - gx, player->pos.z - gz) < 40.0f) {
					r->lastSplit = r->time;
					r->splitShown = 3.0f;
					++r->cpNext;
					if (r->cpNext >= r->cpCount) {
						r->cpNext = r->cpCount;
						r->finishTime = r->time;
						r->state = RACE_FINISHED;
						r->finishedFor = 0.0f;
						progress = r->route.length;
						if (r->ghostCount < GHOST_MAX) {
							r->ghost[r->ghostCount][0] = player->pos.x;
							r->ghost[r->ghostCount][1] = player->pos.y;
							r->ghost[r->ghostCount][2] = player->pos.z;
							++r->ghostCount;
						}
						if (records)
							r->newRecord = records_offer(records, r->course.key,
								r->course.kind == COURSE_DRIFT ? drift_record_value(r->driftScore) : r->finishTime, r->playerCar,
								(const float (*)[3])r->ghost, r->ghostCount);
					}
				} else {
					progress = gate - 0.5f;   /* no passing a gate by cutting round it */
				}
			}
		}
		r->playerProgress = r->finishTime < 0.0f ? progress : r->route.length;
	} else {
		r->playerAway += dt;
	}

	if (r->course.kind == COURSE_DRIFT && r->state == RACE_RUNNING && r->finishTime < 0.0f)
		drift_step(r, player, dt);

	/* The ghost of this run. */
	if (r->state == RACE_RUNNING) {
		r->ghostClock += dt;
		while (r->ghostClock >= GHOST_STEP && r->ghostCount < GHOST_MAX) {
			r->ghostClock -= GHOST_STEP;
			r->ghost[r->ghostCount][0] = player->pos.x;
			r->ghost[r->ghostCount][1] = player->pos.y;
			r->ghost[r->ghostCount][2] = player->pos.z;
			++r->ghostCount;
		}
		if (r->ghostCount >= GHOST_MAX)
			r->ghostClock = 0.0f;
	}
	rank(r);
}

int race_others(const F3DSRace *r, F3DSOtherCar *out, int max, float alpha)
{
	int n = 0;
	if (!r->active)
		return 0;
	for (int i = 0; i < r->racerCount && n < max; ++i) {
		const F3DSRacer *a = &r->racer[i];
		F3DSOtherCar *o = &out[n++];
		memset(o, 0, sizeof(*o));
		o->pos = fvec3_add(a->prevPos, fvec3_scale(fvec3_sub(a->car.pos, a->prevPos), alpha));
		const FQuat p = a->prevOrient, q = a->car.orient;
		const float sign = p.w * q.w + p.x * q.x + p.y * q.y + p.z * q.z < 0.0f ? -1.0f : 1.0f;
		const FQuat mix = { lerpf(p.w, q.w * sign, alpha), lerpf(p.x, q.x * sign, alpha),
			lerpf(p.y, q.y * sign, alpha), lerpf(p.z, q.z * sign, alpha) };
		o->orient = quat_normalize(mix);
		o->steer = a->car.steerAngle;
		o->wheelRot = a->car.wheelRot[0];
		o->car = a->carId;
		o->paint = a->paint;
		o->braking = a->in.brake > 0.1f;
	}
	/* The ghost of the best run, in a time trial. */
	if (r->mode == RACE_MODE_TRIAL && r->best && r->best->ghostCount >= 2 && n < max &&
	    r->state != RACE_FINISHED) {
		const F3DSRecord *g = r->best;
		const float clock = r->state == RACE_COUNTDOWN ? 0.0f : r->time + alpha * 0.0f;
		const float f = clock / GHOST_STEP;
		int k = (int)f;
		if (k < g->ghostCount - 1) {
			const float u = f - (float)k;
			F3DSOtherCar *o = &out[n++];
			memset(o, 0, sizeof(*o));
			const float *a = g->ghost[k], *b = g->ghost[k + 1];
			o->pos = fvec3(lerpf(a[0], b[0], u), lerpf(a[1], b[1], u), lerpf(a[2], b[2], u));
			/* Heading and slope from the next stretch of the run. */
			int k2 = k + 1 < g->ghostCount - 1 ? k + 1 : k;
			float dx = g->ghost[k2 + 1][0] - g->ghost[k2][0], dz = g->ghost[k2 + 1][2] - g->ghost[k2][2];
			while (hypotf(dx, dz) < 0.05f && k2 > 0) {
				--k2;
				dx = g->ghost[k2 + 1][0] - g->ghost[k2][0];
				dz = g->ghost[k2 + 1][2] - g->ghost[k2][2];
			}
			const float yaw = atan2f(dx, dz);
			const F3DSBasis basis = basis_from_up(yaw, fvec3(0.0f, 1.0f, 0.0f));
			o->orient = basis_quat(&basis);
			o->car = g->car;
			o->paint = 0;
			o->wheelRot = fmodf(clock * 25.0f, 2.0f * F3DS_PI);
			o->ghost = true;
		}
	}
	return n;
}

int race_standings(const F3DSRace *r, F3DSStanding out[RACE_AI_MAX + 1])
{
	int n = 0;
	const float clock = fmaxf(r->time, 1.0f);
	for (int i = 0; i < r->racerCount; ++i) {
		const F3DSRacer *a = &r->racer[i];
		F3DSStanding *s = &out[n++];
		s->car = a->carId;
		s->player = false;
		s->finished = a->finishTime >= 0.0f;
		const float pace = fmaxf(a->progress / clock, 5.0f);
		s->time = s->finished ? a->finishTime : r->time + (r->route.length - a->progress) / pace;
	}
	F3DSStanding *me = &out[n++];
	me->car = r->playerCar;
	me->player = true;
	me->finished = r->finishTime >= 0.0f;
	me->time = me->finished ? r->finishTime :
		r->time + race_remaining(r) / fmaxf(r->playerProgress / clock, 5.0f);
	for (int i = 1; i < n; ++i) {
		const F3DSStanding s = out[i];
		int j = i;
		while (j > 0 && ((out[j - 1].finished ? 0 : 1) > (s.finished ? 0 : 1) ||
		       ((out[j - 1].finished == s.finished) && out[j - 1].time > s.time))) {
			out[j] = out[j - 1];
			--j;
		}
		out[j] = s;
	}
	return n;
}

int course_ranking(const F3DSCourse *course, float playerBest, F3DSRankEntry out[RANK_MAX], int *rank)
{
	static const char *const names[RANK_RIVALS] = { "Aoki", "Mori", "Kuroda", "Tanabe", "Ishii" };
	/* Average speeds of the five, slowest to fastest, m/s. */
	static const float speed[RANK_RIVALS] = { 15.5f, 18.0f, 20.5f, 23.0f, 25.5f };
	/* Dirt and climbs are slower. */
	const float slow = course->kind == COURSE_RALLY ? 0.72f : course->kind == COURSE_MOUNTAIN ? 0.8f : 1.0f;
	F3DSRankEntry all[RANK_MAX];
	int n = 0;
	const float length = course->length > 1.0f ? course->length : 1.0f;
	for (int i = 0; i < RANK_RIVALS; ++i) {
		/* A little spread from one course to the next, always the same. */
		const float wobble = 1.0f + 0.04f * (float)((int)((course->key >> (i * 4)) & 15u) - 8) / 8.0f;
		memset(&all[n], 0, sizeof(all[n]));
		snprintf(all[n].name, sizeof(all[n].name), "%s", names[i]);
		all[n].time = length / (speed[i] * slow * wobble);
		++n;
	}
	if (playerBest > 0.0f && isfinite(playerBest)) {
		memset(&all[n], 0, sizeof(all[n]));
		snprintf(all[n].name, sizeof(all[n].name), "Vous");
		all[n].time = playerBest;
		all[n].player = true;
		++n;
	}
	for (int i = 1; i < n; ++i) { /* insertion sort, stable */
		const F3DSRankEntry v = all[i];
		int j = i - 1;
		while (j >= 0 && all[j].time > v.time) {
			all[j + 1] = all[j];
			--j;
		}
		all[j + 1] = v;
	}
	*rank = 0;
	for (int i = 0; i < n; ++i) {
		out[i] = all[i];
		if (all[i].player)
			*rank = i + 1;
	}
	return n;
}
