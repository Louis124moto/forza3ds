#include "gps.h"
#include <math.h>
#include <string.h>

bool gps_init(F3DSGps *g, const F3DSRoadNet *net)
{
	memset(g, 0, sizeof(*g));
	route_init(&g->route);
	g->ready = roadsearch_init(&g->search, net);
	return g->ready;
}

void gps_free(F3DSGps *g)
{
	if (g->ready)
		roadsearch_free(&g->search);
	route_free(&g->route);
	memset(g, 0, sizeof(*g));
}

void gps_clear(F3DSGps *g)
{
	g->active = false;
	g->route.count = 0;
	g->route.length = 0.0f;
	g->remaining = g->toTurn = g->progress = 0.0f;
	g->turn = GPS_STRAIGHT;
	g->lost = false;
	g->offTime = 0.0f;
}

/* Road sample and position along it nearest to a point, if one is close. */
static bool snap(const F3DSWorld *w, float x, float z, float reach, F3DSRoadHit *hit)
{
	if (world_road_nearest(w, x, z, reach, hit) && hit->distance <= reach)
		return true;
	return world_road_search(w, x, z, hit) && hit->distance <= reach;
}

static bool build(F3DSGps *g, const F3DSRoadNet *net, const F3DSRoadHit *from)
{
	if (!roadsearch_run(&g->search, net, from->sample, from->t, NET_PAVED | (1u << F3DS_ROAD_DIRT)))
		return false;
	F3DSRoute fresh;
	route_init(&fresh);
	if (!roadsearch_route(&g->search, net, g->endSample, g->endT, &fresh) || fresh.count < 2) {
		route_free(&fresh);
		return false;
	}
	route_free(&g->route);
	g->route = fresh;
	g->cursor = 0;
	g->progress = 0.0f;
	g->remaining = fresh.length;
	g->offTime = 0.0f;
	g->lost = false;
	return true;
}

int gps_set_destination(F3DSGps *g, const F3DSRoadNet *net, float x, float z, float carX, float carZ)
{
	if (!g->ready)
		return GPS_NO_MEMORY;
	const F3DSWorld *w = net->world;
	F3DSRoadHit dest, start;
	if (!snap(w, x, z, GPS_SNAP, &dest))
		return GPS_NO_ROAD;
	if (!snap(w, carX, carZ, GPS_SNAP, &start))
		return GPS_NO_START;
	const int oldEnd = g->endSample;
	const float oldT = g->endT, oldX = g->destX, oldZ = g->destZ;
	g->endSample = dest.sample;
	g->endT = dest.t;
	g->destX = dest.x;
	g->destZ = dest.z;
	if (!build(g, net, &start)) {
		g->endSample = oldEnd;
		g->endT = oldT;
		g->destX = oldX;
		g->destZ = oldZ;
		return GPS_UNREACHABLE;
	}
	g->active = true;
	g->reroutes = 0;
	g->retry = 0.0f;
	g->toTurn = g->remaining;
	g->turn = GPS_STRAIGHT;
	return GPS_OK;
}

static float yaw_at(const F3DSRoute *r, float dist)
{
	float x, z, yaw;
	route_at(r, dist, &x, &z, &yaw);
	return yaw;
}

bool gps_point_ahead(const F3DSGps *g, float ahead, float *x, float *z)
{
	if (!g->active || g->route.count < 2)
		return false;
	float yaw;
	route_at(&g->route, clampf(g->progress + ahead, 0.0f, g->route.length), x, z, &yaw);
	return true;
}

void gps_update(F3DSGps *g, const F3DSRoadNet *net, float carX, float carZ, float dt)
{
	if (!g->active || g->route.count < 2)
		return;
	if (g->retry > 0.0f)
		g->retry -= dt;
	/* The nearest point of the route around the last one. */
	const F3DSRoute *r = &g->route;
	int lo = g->cursor - 20 < 0 ? 0 : g->cursor - 20, hi = g->cursor + 80 >= r->count ? r->count - 1 : g->cursor + 80;
	if (g->lost) {
		lo = 0;
		hi = r->count - 1;
	}
	int best = lo;
	float bd = INFINITY;
	for (int i = lo; i <= hi; ++i) {
		const float dx = r->point[i].x - carX, dz = r->point[i].z - carZ;
		const float d = dx * dx + dz * dz;
		if (d < bd) {
			bd = d;
			best = i;
		}
	}
	float away = sqrtf(bd);
	if (away > GPS_OFF_ROUTE && !g->lost) {
		/* Jumped far along the route (or off the window): look at all of it. */
		for (int i = 0; i < r->count; ++i) {
			const float dx = r->point[i].x - carX, dz = r->point[i].z - carZ;
			const float d = dx * dx + dz * dz;
			if (d < bd) {
				bd = d;
				best = i;
			}
		}
		away = sqrtf(bd);
	}
	if (away <= GPS_OFF_ROUTE) {
		g->cursor = best;
		g->progress = r->point[best].dist;
		g->offTime = 0.0f;
		g->lost = false;
	} else {
		g->offTime += dt;
		if (g->offTime > 2.0f && g->retry <= 0.0f) {
			F3DSRoadHit here;
			g->retry = 1.5f;
			if (snap(net->world, carX, carZ, GPS_SNAP, &here) && build(g, net, &here))
				++g->reroutes;
			else
				g->lost = true;
		}
	}
	g->remaining = fmaxf(r->length - g->progress, 0.0f);
	if (g->remaining < GPS_ARRIVE && away <= GPS_OFF_ROUTE * 2.0f) {
		g->turn = GPS_ARRIVED;
		g->toTurn = g->remaining;
		return;
	}
	/* The next turn: the first place within sight where the heading changes. */
	g->turn = GPS_STRAIGHT;
	g->toTurn = g->remaining;
	for (float d = 15.0f; d < GPS_LOOKAHEAD && g->progress + d + 30.0f < r->length; d += 10.0f) {
		const float y0 = yaw_at(r, g->progress + d), y1 = yaw_at(r, g->progress + d + 30.0f);
		float diff = y1 - y0;
		while (diff > F3DS_PI) diff -= 2.0f * F3DS_PI;
		while (diff < -F3DS_PI) diff += 2.0f * F3DS_PI;
		if (fabsf(diff) > 0.6f) {
			const FVec3 left = yaw_left(y0), f1 = yaw_forward(y1);
			g->turn = f1.x * left.x + f1.z * left.z > 0.0f ? GPS_LEFT : GPS_RIGHT;
			g->toTurn = d;
			break;
		}
	}
}
