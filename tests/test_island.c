/* The island generator: determinism, road network, sites and buildings. */
#include <stdlib.h>
#include <string.h>
#include "test.h"
#include "props.h"

static int root(int *p, int i)
{
	while (p[i] != i) {
		p[i] = p[p[i]];
		i = p[i];
	}
	return i;
}

static const F3DSWorld *sortWorld;

static int by_x(const void *a, const void *b)
{
	const float d = sortWorld->samples[*(const int *)a].x - sortWorld->samples[*(const int *)b].x;
	return d < 0.0f ? -1 : d > 0.0f ? 1 : 0;
}

/* Every stretch of road is joined to every other one. */
static void connectivity(const F3DSWorld *w)
{
	static int p[WORLD_ROAD_SAMPLE_LIMIT], order[WORLD_ROAD_SAMPLE_LIMIT];
	for (int i = 0; i < w->sampleCount; ++i)
		p[i] = order[i] = i;
	for (int i = 0; i + 1 < w->sampleCount; ++i)
		if (!(w->samples[i].flags & F3DS_SAMPLE_LAST))
			p[root(p, i)] = root(p, i + 1);
	sortWorld = w;
	qsort(order, (size_t)w->sampleCount, sizeof(int), by_x);
	for (int a = 0; a < w->sampleCount; ++a)
		for (int b = a + 1; b < w->sampleCount; ++b) {
			const int i = order[a], j = order[b];
			const float dx = w->samples[j].x - w->samples[i].x;
			if (dx > 0.1f)
				break;
			/* Ends meeting at the same node. */
			if (fabsf(w->samples[i].z - w->samples[j].z) < 0.1f &&
			    fabsf(w->samples[i].y - w->samples[j].y) < 0.1f)
				p[root(p, i)] = root(p, j);
		}
	int joined = 0;
	for (int i = 0; i < w->sampleCount; ++i)
		joined += root(p, i) == root(p, 0);
	CHECKF(joined == w->sampleCount, "seed %u %d km: %d of %d", w->seed, w->km, joined, w->sampleCount);
}

typedef struct { float x[4], z[4]; } Quad;

/* The asphalt of a segment, as it is drawn. */
static Quad ribbon(const F3DSWorld *w, int s)
{
	Quad q;
	for (int e = 0; e < 2; ++e) {
		const F3DSRoadSample *p = &w->samples[s + e];
		const F3DSRoadSample *a = s + e > 0 && !(p[-1].flags & F3DS_SAMPLE_LAST) ? p - 1 : p;
		const F3DSRoadSample *b = s + e + 1 < w->sampleCount && !(p->flags & F3DS_SAMPLE_LAST) ? p + 1 : p;
		const float dx = b->x - a->x, dz = b->z - a->z, len = fmaxf(hypotf(dx, dz), 0.001f);
		const float half = road_half_width(p->type);
		const int l = e ? 2 : 0, r = e ? 3 : 1;
		q.x[l] = p->x - dz / len * half;
		q.z[l] = p->z + dx / len * half;
		q.x[r] = p->x + dz / len * half;
		q.z[r] = p->z - dx / len * half;
	}
	/* In order around the quadrilateral. */
	const float tx = q.x[2], tz = q.z[2];
	q.x[2] = q.x[3];
	q.z[2] = q.z[3];
	q.x[3] = tx;
	q.z[3] = tz;
	return q;
}

/* How deep two convex quadrilaterals reach into each other (0: apart). */
static float overlap(const Quad *a, const Quad *b)
{
	float depth = 1e9f;
	for (int k = 0; k < 8; ++k) {
		const Quad *o = k < 4 ? a : b;
		const int i = k & 3, j = (i + 1) & 3;
		float nx = o->z[i] - o->z[j], nz = o->x[j] - o->x[i];
		const float len = hypotf(nx, nz);
		if (len < 0.001f)
			continue;
		nx /= len;
		nz /= len;
		float lo[2] = { 1e9f, 1e9f }, hi[2] = { -1e9f, -1e9f };
		for (int v = 0; v < 4; ++v) {
			const float pa = a->x[v] * nx + a->z[v] * nz, pb = b->x[v] * nx + b->z[v] * nz;
			lo[0] = fminf(lo[0], pa);
			hi[0] = fmaxf(hi[0], pa);
			lo[1] = fminf(lo[1], pb);
			hi[1] = fmaxf(hi[1], pb);
		}
		depth = fminf(depth, fminf(hi[0] - lo[1], hi[1] - lo[0]));
		if (depth <= 0.0f)
			return 0.0f;
	}
	return depth;
}

static float segment_distance(const F3DSWorld *w, int s, float x, float z)
{
	const F3DSRoadSample *a = &w->samples[s], *b = a + 1;
	const float dx = b->x - a->x, dz = b->z - a->z, len2 = dx * dx + dz * dz;
	const float u = len2 > 0.0f ? clampf(((x - a->x) * dx + (z - a->z) * dz) / len2, 0.0f, 1.0f) : 0.0f;
	return hypotf(x - a->x - dx * u, z - a->z - dz * u);
}

/* No road lies on, crosses or sticks to another one: they only meet at flat
 * junctions. */
static void check_junctions(const F3DSWorld *w)
{
	static int road[WORLD_ROAD_SAMPLE_LIMIT];
	for (int r = 0; r < w->roadCount; ++r)
		for (int i = 0; i < w->roads[r].count; ++i)
			road[w->roads[r].first + i] = r;
	int overlaps = 0;
	float worst = 0.0f, wx = 0.0f, wz = 0.0f;
	const int cells = w->roadCells * w->roadCells;
	for (int c = 0; c < cells; ++c)
		for (uint32_t i = w->cellStart[c]; i < w->cellStart[c + 1]; ++i) {
			const int s = w->cellItems[i];
			if (w->samples[s].flags & F3DS_SAMPLE_JUNCTION)
				continue;
			/* Each segment is tested once, from the cell of its start. */
			if ((int)((w->samples[s].x + w->half) / WORLD_ROAD_CELL) != c % w->roadCells ||
			    (int)((w->samples[s].z + w->half) / WORLD_ROAD_CELL) != c / w->roadCells)
				continue;
			const Quad a = ribbon(w, s);
			for (uint32_t j = w->cellStart[c]; j < w->cellStart[c + 1]; ++j) {
				const int o = w->cellItems[j];
				if (o == s || (w->samples[o].flags & F3DS_SAMPLE_JUNCTION) ||
				    (road[o] == road[s] && abs(o - s) <= 3))
					continue;
				const Quad b = ribbon(w, o);
				const float d = overlap(&a, &b);
				if (d > 0.1f) {
					overlaps++;
					if (d > worst) {
						worst = d;
						wx = w->samples[s].x;
						wz = w->samples[s].z;
					}
				}
			}
		}
	CHECKF(overlaps == 0, "seed %u %d km: %d overlaps, worst %.2f at %.0f %.0f", w->seed, w->km,
		overlaps, worst, wx, wz);

	int uneven = 0, loose = 0, close = 0, three = 0;
	CHECK(w->junctionCount > 0);
	CHECK(w->sectorJunctions[w->sectors * w->sectors] == w->junctionCount);
	for (int c = 0; c < w->sectors * w->sectors; ++c)
		for (int k = w->sectorJunctions[c]; k < w->sectorJunctions[c + 1]; ++k) {
			const F3DSJunction *j = &w->junctions[k];
			CHECK((int)((j->x + w->half) / WORLD_SECTOR) == c % w->sectors);
			CHECK((int)((j->z + w->half) / WORLD_SECTOR) == c / w->sectors);
			CHECKF(j->arms >= 2, "junction with %d arm", j->arms);
			three += j->arms >= 3;
			float widest = 0.0f;
			for (int a = 0; a < j->arms; ++a) {
				const int s = j->arm[a];
				const F3DSRoadSample *p = &w->samples[s];
				widest = fmaxf(widest, road_half_width(p->type));
				uneven += fabsf(p->y - j->y) > 0.05f;
				/* The arm stops a short way from the centre, and the piece
				 * inside the junction leads to it. */
				const float d = hypotf(p->x - j->x, p->z - j->z);
				loose += d < 3.0f || d > 12.0f;
				const int inner = s > 0 && (w->samples[s - 1].flags & F3DS_SAMPLE_JUNCTION) &&
					hypotf(w->samples[s - 1].x - j->x, w->samples[s - 1].z - j->z) < 0.1f ? s - 1 : s;
				loose += !(w->samples[inner].flags & F3DS_SAMPLE_JUNCTION);
			}
			/* No other road runs over the patch. */
			const int ci = (int)((j->x + w->half) / WORLD_ROAD_CELL);
			const int cj = (int)((j->z + w->half) / WORLD_ROAD_CELL);
			const int cell = cj * w->roadCells + ci;
			for (uint32_t i = w->cellStart[cell]; i < w->cellStart[cell + 1]; ++i) {
				const int s = w->cellItems[i];
				bool arm = false;
				for (int a = 0; a < j->arms; ++a)
					arm |= road[j->arm[a]] == road[s];
				if (!arm)
					close += segment_distance(w, s, j->x, j->z) <
						widest + road_half_width(w->samples[s].type);
			}
		}
	CHECKF(uneven == 0, "seed %u %d km: %d uneven arms", w->seed, w->km, uneven);
	CHECKF(loose == 0, "seed %u %d km: %d loose arms", w->seed, w->km, loose);
	CHECKF(close == 0, "seed %u %d km: %d roads over a junction", w->seed, w->km, close);
	CHECK(three > 3);
}

/* Tunnels: straight, under enough ground, entered and left by road, and two
 * different answers for those inside and those on the hill. */
static void check_tunnels(const F3DSWorld *w)
{
	CHECKF(w->tunnelCount >= 1 && w->tunnelCount <= 1 + w->km / 4, "seed %u %d km: %d tunnels",
		w->seed, w->km, w->tunnelCount);
	int flagged = 0, covered = 0;
	for (int s = 0; s < w->sampleCount; ++s)
		flagged += (w->samples[s].flags & F3DS_SAMPLE_TUNNEL) != 0;
	for (int i = 0; i < w->tunnelCount; ++i) {
		const F3DSTunnel *t = &w->tunnels[i];
		const F3DSPortal *a = &t->portal[0], *b = &t->portal[1];
		covered += t->last - t->first;
		CHECKF(t->length >= 40.0f && t->length < 700.0f, "length %f", t->length);
		CHECK(fabsf(a->fx + b->fx) < 1e-3f && fabsf(a->fz + b->fz) < 1e-3f);
		CHECK(fabsf(a->y - b->y) < 0.08f * t->length);
		/* A road leads to each mouth. */
		CHECK(t->first > 0 && !(w->samples[t->first - 1].flags &
			(F3DS_SAMPLE_LAST | F3DS_SAMPLE_TUNNEL)));
		CHECK(!(w->samples[t->last].flags & (F3DS_SAMPLE_LAST | F3DS_SAMPLE_TUNNEL)));
		for (int s = t->first; s <= t->last; ++s) {
			const F3DSRoadSample *p = &w->samples[s];
			const float dx = p->x - a->x, dz = p->z - a->z;
			CHECK(fabsf(dz * a->fx - dx * a->fz) < 0.6f);
			if (s < t->last)
				CHECK((p->flags & F3DS_SAMPLE_TUNNEL) &&
					!(p->flags & (F3DS_SAMPLE_BRIDGE | F3DS_SAMPLE_LAST)));
		}
		CHECK(a->top >= a->y + TUNNEL_CEILING + 0.5f && b->top >= b->y + TUNNEL_CEILING + 0.5f);
		float lowest = 1e9f;
		for (float s = PORTAL_REACH; s <= t->length - PORTAL_REACH; s += 1.5f) {
			const float y = lerpf(a->y, b->y, s / t->length);
			for (float l = -a->half - PORTAL_MARGIN; l <= a->half + PORTAL_MARGIN; l += 1.0f)
				lowest = fminf(lowest, world_terrain_height(w, a->x + a->fx * s - a->fz * l,
					a->z + a->fz * s + a->fx * l) - y);
		}
		CHECKF(lowest > TUNNEL_CEILING + 0.3f, "seed %u %d km: %f m of ground", w->seed, w->km,
			lowest);
		for (float s = 1.0f; s < t->length - 1.0f; s += 3.7f) {
			const float x = a->x + a->fx * s, z = a->z + a->fz * s;
			const float y = lerpf(a->y, b->y, s / t->length);
			float along = -1.0f, across = 9.0f;
			CHECK(world_tunnel_at(w, x, z, y + 0.6f, &along, &across) == i &&
				fabsf(along - s) < 0.1f && fabsf(across) < 0.1f);
			CHECKF(fabsf(world_height_at(w, x, z, y + 0.6f) - y) < 0.15f, "floor %f %f",
				world_height_at(w, x, z, y + 0.6f), y);
			CHECK(world_surface_at(w, x, z, y + 0.6f) == F3DS_SURFACE_ASPHALT);
			F3DSRoadHit hit;
			CHECK(world_road_nearest_at(w, x, z, 3.0f, y + 0.6f, &hit) && hit.distance < 0.7f);
			CHECK(world_deck_lift_at(w, x, z, y + 0.6f) > 0.08f);
			/* On the hill: the ground, and no road from below. */
			CHECK(world_tunnel_at(w, x, z, y + 20.0f, NULL, NULL) < 0);
			if (s > PORTAL_REACH && s < t->length - PORTAL_REACH) {
				const float top = world_terrain_height(w, x, z);
				CHECK(world_tunnel_at(w, x, z, top + 0.5f, NULL, NULL) < 0);
				CHECK(world_height(w, x, z) == top);
				CHECK(!world_road_nearest(w, x, z, 3.0f, &hit));
				CHECK(world_visual_height(w, x, z) == top);
			}
		}
		for (int k = 0; k < w->rampCount; ++k)
			CHECK(world_portal_at(w, w->ramps[k].x, w->ramps[k].z, 8.0f, NULL, NULL) < 0);
	}
	CHECK(flagged == covered);
}


/* Driving along a wheel track beside the middle of a road: no steps, as there were
 * on the inside of bends where two segments overlapped. */
static void check_wheel_tracks(const F3DSWorld *w)
{
	int bad = 0, total = 0;
	for (int s = 0; s + 1 < w->sampleCount; s += 3) {
		const F3DSRoadSample *a = &w->samples[s], *b = a + 1;
		if ((a->flags & (F3DS_SAMPLE_LAST | F3DS_SAMPLE_TUNNEL | F3DS_SAMPLE_BRIDGE | F3DS_SAMPLE_JUNCTION)))
			continue;
		const float dx = b->x - a->x, dz = b->z - a->z, len = hypotf(dx, dz);
		if (len < 1.0f)
			continue;
		/* Jump ramps stand beside the track on purpose. */
		bool nearRamp = false;
		for (int k = 0; k < w->rampCount && !nearRamp; ++k)
			nearRamp = hypotf(w->ramps[k].x - a->x, w->ramps[k].z - a->z) < 40.0f;
		if (nearRamp)
			continue;
		for (int side = -1; side <= 1; side += 2) {
			const float ox = -dz / len * 1.8f * (float)side, oz = dx / len * 1.8f * (float)side;
			float prev = world_height(w, a->x + ox, a->z + oz);
			for (float t = 0.5f; t <= len; t += 0.5f) {
				const float h = world_height(w, a->x + dx * t / len + ox, a->z + dz * t / len + oz);
				const float slope = fabsf(b->y - a->y) / len * 0.5f;
				++total;
				bad += fabsf(h - prev) > slope + 0.05f;
				prev = h;
			}
		}
	}
	CHECKF(bad * 2000 <= total, "seed %u %d km: %d of %d steps in the wheel tracks", w->seed, w->km, bad, total);
}

static void check_island(const F3DSWorld *w)
{
	check_wheel_tracks(w);
	/* What grows with the island: past 12 km, content grows more slowly than the area. */
	const int e = w->km <= 12 ? w->km : 12 + (w->km - 12) / 3;
	check_tunnels(w);
	CHECK(w->size == w->km * WORLD_KM && w->half == w->size * 0.5f);
	CHECKF(w->roadLength > 350.0f * e * e, "%d km: %f", w->km, w->roadLength);
	CHECKF(w->peakHeight > 150.0f && w->peakHeight < 1000.0f, "%d km: %f", w->km, w->peakHeight);
	CHECK(w->sampleCount <= w->sampleMax && w->sampleMax <= WORLD_ROAD_SAMPLE_LIMIT);
	CHECK(w->roadCount <= WORLD_ROAD_MAX && w->junctionCount > 0);
	CHECKF(w->routeFailures == 0, "seed %u %d km: %d route failures", w->seed, w->km, w->routeFailures);
	CHECKF(w->lakeCount > 0 && w->riverCells > 10 * e, "%d km: %d %d", w->km, w->lakeCount, w->riverCells);
	CHECKF(w->buildingCount > 50 * e && w->buildingCount <= w->buildingMax, "%d km: %d of %d", w->km,
		w->buildingCount, w->buildingMax);
	CHECKF(world_memory(w) < 9u * 1024u * 1024u, "%zu", world_memory(w));

	int kinds[F3DS_SITE_KIND_COUNT] = { 0 };
	for (int i = 0; i < w->siteCount; ++i) {
		const F3DSSite *s = &w->sites[i];
		kinds[s->kind]++;
		F3DSRoadHit hit;
		CHECKF(world_road_nearest(w, s->roadX, s->roadZ, 6.0f, &hit) && hit.distance < 0.5f, "%s", s->name);
		CHECKF(hypotf(s->roadX - s->x, s->roadZ - s->z) < (s->kind == F3DS_SITE_LAKE ? 260.0f * (float)w->stride : 130.0f), "%s %f", s->name,
			hypotf(s->roadX - s->x, s->roadZ - s->z));
		CHECK(s->name[0] != '\0');
	}
	/* Small islands have no room for the industrial area. */
	CHECKF(kinds[F3DS_SITE_CITY] >= 1 && kinds[F3DS_SITE_CITY] <= 1 + (w->km > 12 ? 1 + (w->km - 12) / 8 : 0) &&
		(w->km <= 12 ? kinds[F3DS_SITE_CITY] == 1 : kinds[F3DS_SITE_CITY] >= 2) &&
		kinds[F3DS_SITE_INDUSTRY] == (w->km >= 4), "%d km: %d cities", w->km, kinds[F3DS_SITE_CITY]);
	/* Corniches: some of the high secondary roads run above the sea. */
	int corniche = 0;
	for (int i = 0; i < w->sampleCount; ++i) {
		const F3DSRoadSample *p = &w->samples[i];
		if (p->type != F3DS_ROAD_SECONDARY || p->y < 5.0f)
			continue;
		for (int k = 0; k < 8; ++k) {
			const float x = p->x + 110.0f * cosf((float)k * 0.785f), z = p->z + 110.0f * sinf((float)k * 0.785f);
			if (world_water_level(w, x, z) != WORLD_DRY && world_terrain_height(w, x, z) < 1.0f) {
				++corniche;
				break;
			}
		}
	}
	CHECKF(w->km < 6 || corniche >= 20, "%d km: %d corniche samples", w->km, corniche);
	/* Motorways join the big cities, and only on large islands. */
	int motorway = 0;
	for (int i = 0; i < w->sampleCount; ++i)
		if (w->samples[i].type == F3DS_ROAD_HIGHWAY && !(w->samples[i].flags & F3DS_SAMPLE_LAST))
			++motorway;
	CHECKF(w->km <= 12 ? motorway == 0 : motorway >= 300, "%d km: %d motorway samples", w->km, motorway);
	CHECK(road_half_width(F3DS_ROAD_HIGHWAY) > road_half_width(F3DS_ROAD_MAIN));
	CHECKF(kinds[F3DS_SITE_VILLAGE] >= (w->km > 12 ? 7 + (w->km - 12) * 3 / 2 : w->km <= 5 ? w->km - 1 : w->km == 6 ? 5 : w->km - 3) &&
		kinds[F3DS_SITE_VIEWPOINT] == 1, "%d km: %d villages", w->km, kinds[F3DS_SITE_VILLAGE]);
	CHECK(kinds[F3DS_SITE_LIGHTHOUSE] == 1 && kinds[F3DS_SITE_HARBOUR] == 1);

	/* Many different environments. */
	int biomes[F3DS_BIOME_COUNT] = { 0 };
	for (int c = 0; c < w->bn * w->bn; ++c)
		biomes[w->biome[c]]++;
	for (int b = 0; b < F3DS_BIOME_COUNT; ++b)
		if ((b != F3DS_BIOME_INDUSTRY || w->km >= 4) &&
		    (w->km > WORLD_STRIDE_KM || (b != F3DS_BIOME_DESERT && b != F3DS_BIOME_TAIGA && b != F3DS_BIOME_VOLCANIC)))
			CHECKF(biomes[b] > 10, "seed %u %d km biome %s: %d", w->seed, w->km,
				world_biome_name((F3DSBiome)b), biomes[b]);
	/* The sea all around. */
	for (float t = -w->half; t <= w->half; t += 64.0f) {
		CHECK(world_terrain_height(w, t, -w->half) < 0.0f);
		CHECK(world_terrain_height(w, w->half, t) < 0.0f);
	}

	/* Roads: bounded grade, no step, ground below, never under water. */
	int sunk = 0, wet = 0, segments = 0;
	float worstStep = 0.0f, worstGrade = 0.0f;
	for (int s = 0; s + 1 < w->sampleCount; ++s) {
		const F3DSRoadSample *a = &w->samples[s], *b = a + 1;
		if (a->flags & F3DS_SAMPLE_LAST)
			continue;
		++segments;
		const float len = hypotf(b->x - a->x, b->z - a->z);
		if (len > 1.0f)
			worstGrade = fmaxf(worstGrade, fabsf(b->y - a->y) / len);
		/* As someone driving there: inside a tunnel where there is one. */
		float previous = world_height_at(w, a->x, a->z, a->y + 0.5f);
		const int n = (int)(len * 2.0f) + 1;
		for (int k = 1; k <= n; ++k) {
			const float u = (float)k / n;
			const float y = world_height_at(w, lerpf(a->x, b->x, u), lerpf(a->z, b->z, u),
				lerpf(a->y, b->y, u) + 0.5f);
			worstStep = fmaxf(worstStep, fabsf(y - previous));
			previous = y;
		}
		if (!(a->flags & (F3DS_SAMPLE_BRIDGE | F3DS_SAMPLE_TUNNEL)) &&
		    world_portal_at(w, a->x, a->z, 0.0f, NULL, NULL) < 0) {
			sunk += world_terrain_height(w, a->x, a->z) > a->y + 0.02f;
			const float level = world_water_level(w, a->x, a->z);
			wet += level != WORLD_DRY && level > a->y + 0.05f;
		}
	}
	CHECKF(worstGrade < 0.36f, "seed %u grade %f", w->seed, worstGrade);
	CHECKF(worstStep < 0.5f, "seed %u step %f", w->seed, worstStep);
	CHECKF(sunk * 200 < segments, "seed %u sunk %d/%d", w->seed, sunk, segments);
	CHECKF(wet == 0, "seed %u wet %d", w->seed, wet);

	/* Buildings: sorted by sector, on land, off the road. */
	CHECK(w->sectorBuildings[w->sectors * w->sectors] == w->buildingCount);
	for (int c = 0; c < w->sectors * w->sectors; ++c)
		for (int i = w->sectorBuildings[c]; i < w->sectorBuildings[c + 1]; ++i) {
			const F3DSBuilding *o = &w->buildings[i];
			CHECK((int)((o->x + w->half) / WORLD_SECTOR) == c % w->sectors);
			CHECK((int)((o->z + w->half) / WORLD_SECTOR) == c / w->sectors);
			if (o->kind == F3DS_BUILD_TORII || o->kind == F3DS_BUILD_PIER)
				continue;
			CHECK(o->y > 0.0f);
			F3DSRoadHit hit;
			if (world_road_nearest(w, o->x, o->z, 25.0f, &hit))
				CHECKF(hit.distance > hit.half + fminf(o->hx, o->hz), "kind %d at %f %f: %f",
					o->kind, o->x, o->z, hit.distance);
		}

	/* The start is on a road, dry and on asphalt. */
	F3DSRoadHit hit;
	CHECK(world_road_nearest(w, w->spawnX, w->spawnZ, 2.0f, &hit));
	CHECK(world_surface(w, w->spawnX, w->spawnZ) == F3DS_SURFACE_ASPHALT);
	CHECK(world_surface(w, w->half - 10.0f, 0.0f) == F3DS_SURFACE_WATER);
	CHECK(world_water_level(w, w->half - 10.0f, 0.0f) == 0.0f);
}

/* Decor: reproducible, bounded, off the road, and driven by the details seed. */
static bool is_tree(int kind)
{
	return kind == F3DS_PROP_PINE || kind == F3DS_PROP_CEDAR || kind == F3DS_PROP_OAK ||
		kind == F3DS_PROP_MAPLE || kind == F3DS_PROP_BAMBOO || kind == F3DS_PROP_SAKURA;
}

/* Whether a tree or a bush grows within "reach" of a point. */
static bool wooded(const F3DSWorld *w, float x, float z, float reach)
{
	const int gi = (int)((x + w->half) / PLANT_STEP), gj = (int)((z + w->half) / PLANT_STEP);
	const int n = (int)(reach / PLANT_STEP) + 1;
	for (int j = gj - n; j <= gj + n; ++j)
		for (int i = gi - n; i <= gi + n; ++i) {
			F3DSProp p;
			if (props_plant(w, i, j, &p) && p.kind != F3DS_PROP_ROCK &&
			    hypotf(p.x - x, p.z - z) <= reach)
				return true;
		}
	return false;
}

/* Forests are closed woods, with edges and clearings. */
static void check_forests(const F3DSWorld *w)
{
	int deep = 0, covered = 0, clearings = 0, forest = 0, open = 0, openWooded = 0, outside = 0;
	for (float z = -w->half + 40.0f; z < w->half - 40.0f; z += 23.0f)
		for (float x = -w->half + 40.0f; x < w->half - 40.0f; x += 23.0f) {
			const F3DSBiome b = world_biome(w, x, z);
			const float canopy = props_canopy(w, x, z);
			outside += !(canopy >= 0.0f && canopy <= 1.0f);
			if (b == F3DS_BIOME_FOREST) {
				++forest;
				clearings += canopy < 0.05f;
			} else if (b == F3DS_BIOME_CITY || b == F3DS_BIOME_BEACH) {
				++open;
				openWooded += canopy > 0.5f;
			}
			bool inside = b == F3DS_BIOME_FOREST || b == F3DS_BIOME_BAMBOO;
			for (int k = 0; k < 8 && inside; ++k)
				inside = world_biome(w, x + (k % 3 - 1) * 40.0f, z + ((k / 3) % 3 - 1) * 40.0f) == b;
			F3DSRoadHit hit;
			if (!inside || canopy < 0.99f || world_road_nearest(w, x, z, 20.0f, &hit) ||
			    world_water_level(w, x, z) != WORLD_DRY ||
			    fabsf(world_terrain_height(w, x + 8.0f, z) - world_terrain_height(w, x - 8.0f, z)) > 6.0f ||
			    fabsf(world_terrain_height(w, x, z + 8.0f) - world_terrain_height(w, x, z - 8.0f)) > 6.0f)
				continue;
			++deep;
			covered += wooded(w, x, z, 10.0f);
		}
	printf("  forest: %d / %d deep points under trees, %d%% of the woods are clearings\n", covered, deep,
		forest ? 100 * clearings / forest : 0);
	CHECK(deep > 200);
	CHECKF(covered * 100 >= deep * 97, "%d of %d", covered, deep);
	CHECKF(clearings * 100 > forest && clearings * 100 < forest * 30, "%d of %d", clearings, forest);
	CHECKF(open > 20 && openWooded * 20 < open, "%d of %d", openWooded, open);
	CHECK(outside == 0);
}

/* Collisions see the very plants that are drawn, and the setting thins them. */
static void check_plants(F3DSWorld *w)
{
	static F3DSSector full, thin;
	static F3DSScenery scenery;
	int sectors = 0, missing = 0, solid = 0, trees = 0;
	scenery_reset(&scenery, w, false);
	for (int sz = 1; sz < w->sectors && sectors < 4; sz += 3)
		for (int sx = 1; sx < w->sectors && sectors < 4; sx += 2) {
			props_build(w, sx, sz, &full);
			int here = 0;
			for (int i = 0; i < full.propCount; ++i)
				here += is_tree(full.props[i].kind);
			if (here < 500)
				continue;
			++sectors;
			trees += here;
			for (int i = 0; i < full.propCount; i += 7) {
				const F3DSProp *p = &full.props[i];
				F3DSCollider c, near[64];
				if (!(p->flags & F3DS_PROP_PLANT) || !props_collider(p, &c))
					continue;
				++solid;
				const int n = scenery_colliders(&scenery, p->x + 2.0f, p->z - 3.0f, 8.0f, near, 64);
				bool found = false;
				for (int k = 0; k < n && !found; ++k)
					found = near[k].x == c.x && near[k].z == c.z && near[k].hx == c.hx;
				missing += !found;
			}
			w->vegetation = 25;
			props_build(w, sx, sz, &thin);
			w->vegetation = 100;
			int left = 0, strangers = 0, rocks = 0, rocksLeft = 0;
			for (int i = 0; i < full.propCount; ++i)
				rocks += full.props[i].kind == F3DS_PROP_ROCK;
			for (int i = 0; i < thin.propCount; ++i) {
				const F3DSProp *p = &thin.props[i];
				rocksLeft += p->kind == F3DS_PROP_ROCK;
				if (!is_tree(p->kind))
					continue;
				++left;
				bool found = false;
				for (int k = 0; k < full.propCount && !found; ++k)
					found = full.props[k].x == p->x && full.props[k].z == p->z &&
						full.props[k].kind == p->kind;
				strangers += !found;
			}
			CHECKF(left * 100 > here * 15 && left * 100 < here * 35, "%d of %d", left, here);
			CHECKF(strangers == 0, "%d new trees", strangers);
			CHECK(rocks == rocksLeft);
		}
	printf("  woods: %d trees in %d sectors, %d colliders compared\n", trees, sectors, solid);
	CHECK(sectors > 0 && solid > 20);
	CHECKF(missing == 0, "%d trunks without collision", missing);
}

static void check_props(F3DSWorld *w)
{
	static F3DSSector a, b;
	static F3DSScenery scenery;
	int total = 0, most = 0, rails = 0, mostRails = 0, kinds[F3DS_PROP_COUNT] = { 0 }, blocked = 0;
	int walls = 0, chevrons[2] = { 0, 0 }, railsOnRoad = 0;
	for (int sz = 0; sz < w->sectors; ++sz)
		for (int sx = 0; sx < w->sectors; ++sx) {
			props_build(w, sx, sz, &a);
			total += a.propCount;
			rails += a.railCount;
			if (a.propCount > most) most = a.propCount;
			if (a.railCount > mostRails) mostRails = a.railCount;
			for (int i = 0; i < a.railCount; ++i) {
				const F3DSRail *q = &a.rails[i];
				walls += q->kind == F3DS_RAIL_WALL;
				F3DSRoadHit rh;
				if (world_road_nearest(w, (q->ax + q->bx) * 0.5f, (q->az + q->bz) * 0.5f, 12.0f, &rh))
					railsOnRoad += rh.distance < rh.half + 0.2f;
			}
			for (int i = 0; i < a.propCount; ++i) {
				const F3DSProp *p = &a.props[i];
				kinds[p->kind]++;
				if (p->kind == F3DS_PROP_SIGN && p->variant >= 4)
					chevrons[p->variant - 4]++;
				F3DSCollider c;
				F3DSRoadHit hit;
				if (props_collider(p, &c) && world_road_nearest(w, p->x, p->z, 12.0f, &hit))
					blocked += hit.distance < hit.half + (c.shape == F3DS_COLLIDER_BOX ? c.hx : c.hx) * 0.8f;
			}
		}
	printf("  decor: %d props (max %d per sector), %d rails (max %d), %d walls, %d+%d chevrons\n", total, most, rails, mostRails, walls, chevrons[0], chevrons[1]);
	CHECK(total > 20000);
	CHECKF(most < PROPS_MAX, "%d", most);
	CHECKF(mostRails < PROPS_RAIL_MAX, "%d", mostRails);
	CHECK(rails > 200);
	for (int k = 0; k < F3DS_PROP_COUNT; ++k)
		if (k != F3DS_PROP_GARAGE && k != F3DS_PROP_STATION && k != F3DS_PROP_CACTUS) /* career island: test_garages; cactus: big island, test_climates */
			CHECKF(kinds[k] > 0, "prop kind %d", k);
	CHECKF(blocked == 0, "%d obstacles on a road", blocked);
	CHECKF(railsOnRoad == 0, "%d rails on a road", railsOnRoad);
	/* Walls and rails share the list; bend boards come for both ways of driving. */
	CHECKF(walls < rails, "%d walls of %d", walls, rails);
	CHECKF(chevrons[0] > 10 && chevrons[1] > 10, "chevrons %d %d", chevrons[0], chevrons[1]);

	/* A town sector: same seeds, same decor; other details, other decor and
	 * the same structure. */
	const int sx = (int)((w->sites[0].x + w->half) / WORLD_SECTOR);
	const int sz = (int)((w->sites[0].z + w->half) / WORLD_SECTOR);
	memset(&a, 0, sizeof(a));
	memset(&b, 0, sizeof(b));
	props_build(w, sx, sz, &a);
	props_build(w, sx, sz, &b);
	CHECK(a.propCount > 0 && memcmp(&a, &b, sizeof(a)) == 0);
	const uint32_t sum = world_checksum(w);
	w->detail++;
	props_build(w, sx, sz, &b);
	CHECK(memcmp(&a, &b, sizeof(a)) != 0);
	CHECK(world_checksum(w) == sum);
	w->detail--;

	/* The cache serves the same sector without rebuilding it. */
	scenery_reset(&scenery, w, false);
	F3DSCollider out[64];
	const int n = scenery_colliders(&scenery, w->sites[0].x, w->sites[0].z, 40.0f, out, 64);
	CHECK(n > 0 && n <= 64);
	const uint32_t builds = scenery.builds;
	CHECK(scenery_colliders(&scenery, w->sites[0].x, w->sites[0].z, 40.0f, out, 64) == n);
	CHECK(scenery.builds == builds);
	for (int i = 0; i < 20; ++i)
		scenery_sector(&scenery, i, 16);
	CHECK(scenery.builds >= builds + 20);
	CHECK(scenery_colliders(&scenery, 1e6f, 1e6f, 10.0f, out, 64) == 0);

	/* Steep rock faces are walls: a collider stands at the foot of a cliff cell. */
	int cliffs = 0, walled = 0;
	for (int qz = 0; qz < w->sectors * 2 && cliffs < 12; ++qz)
		for (int qx = 0; qx < w->sectors * 2 && cliffs < 12; ++qx)
			for (int cj = 0; cj < 10 && cliffs < 12; ++cj)
				for (int ci = 0; ci < 10 && cliffs < 12; ++ci) {
					const float xa = (float)qx * 128.0f - w->half + (float)ci * CLIFF_STEP;
					const float za = (float)qz * 128.0f - w->half + (float)cj * CLIFF_STEP;
					F3DSCliffCell cell;
					if (!props_cliff_cell(w, xa, za, &cell))
						continue;
					++cliffs;
					const float cx = xa + CLIFF_STEP * 0.5f, cz = za + CLIFF_STEP * 0.5f;
					const int m = scenery_colliders(&scenery, cx, cz, 8.0f, out, 64);
					for (int k = 0; k < m; ++k)
						if (out[k].shape == F3DS_COLLIDER_BOX && out[k].hx > CLIFF_STEP * 0.5f &&
						    hypotf(out[k].x - cx, out[k].z - cz) < CLIFF_STEP) {
							++walled;
							break;
						}
				}
	CHECK(cliffs == 0 || walled == cliffs);
	printf("  cliff cells found: %d, walled: %d\n", cliffs, walled);
	/* The start is clear: no wall or trunk within reach of the car. The query
	 * is generous, so measure to each footprint. */
	const int around = scenery_colliders(&scenery, w->spawnX, w->spawnZ, 2.5f, out, 64);
	for (int i = 0; i < around; ++i) {
		const F3DSCollider *o = &out[i];
		const float dx = w->spawnX - o->x, dz = w->spawnZ - o->z;
		const float c = cosf(o->yaw), s = sinf(o->yaw);
		const float u = dx * c - dz * s, v = dx * s + dz * c;
		const float gap = o->shape == F3DS_COLLIDER_CIRCLE ? hypotf(dx, dz) - o->hx :
			hypotf(fmaxf(fabsf(u) - o->hx, 0.0f), fmaxf(fabsf(v) - o->hz, 0.0f));
		CHECKF(gap > 2.5f, "collider %d at %f m", i, gap);
	}
	check_forests(w);
	check_plants(w);
}

/* The climates of a big island: cacti in the desert, pines in the taiga, rocks on the volcano. */
static void test_climates(void)
{
	static F3DSWorld w;
	static F3DSSector sector;
	CHECK(world_generate(&w, 3u, 3u, 24, NULL, NULL));
	int cacti = 0, taigaPines = 0, lavaRocks = 0, other = 0, checked[3] = { 0, 0, 0 };
	for (int sz = 0; sz < w.sectors; ++sz)
		for (int sx = 0; sx < w.sectors; ++sx) {
			const float cx = ((float)sx + 0.5f) * WORLD_SECTOR - w.half, cz = ((float)sz + 0.5f) * WORLD_SECTOR - w.half;
			const F3DSBiome b = world_biome(&w, cx, cz);
			const int which = b == F3DS_BIOME_DESERT ? 0 : b == F3DS_BIOME_TAIGA ? 1 : b == F3DS_BIOME_VOLCANIC ? 2 : -1;
			if (which < 0 || checked[which] >= 12)
				continue;
			++checked[which];
			props_build(&w, sx, sz, &sector);
			for (int i = 0; i < sector.propCount; ++i) {
				const F3DSProp *p = &sector.props[i];
				const F3DSBiome here = world_biome(&w, p->x, p->z);
				if (here == F3DS_BIOME_DESERT && p->kind == F3DS_PROP_CACTUS)
					++cacti;
				else if (here == F3DS_BIOME_TAIGA && p->kind == F3DS_PROP_PINE)
					++taigaPines;
				else if (here == F3DS_BIOME_VOLCANIC && p->kind == F3DS_PROP_ROCK)
					++lavaRocks;
				else if (p->kind == F3DS_PROP_CACTUS && here != F3DS_BIOME_DESERT)
					++other;
			}
		}
	CHECKF(checked[0] > 0 && checked[1] > 0 && checked[2] > 0, "sectors %d %d %d", checked[0], checked[1], checked[2]);
	CHECKF(cacti > 20 && taigaPines > 200 && lavaRocks > 20, "cacti %d pines %d rocks %d", cacti, taigaPines, lavaRocks);
	CHECKF(other * 10 <= cacti, "%d cacti outside the desert", other); /* the edge of a biome wanders */
	/* Sand in the desert, rock on the volcano, nothing smooth about either. */
	for (int c = 0; c < w.bn * w.bn; c += 97) {
		const float x = (float)(c % w.bn) * w.biomeCell - w.half, z = (float)(c / w.bn) * w.biomeCell - w.half;
		if (w.biome[c] == F3DS_BIOME_DESERT)
			CHECK(world_surface(&w, x, z) == F3DS_SURFACE_SAND || world_road_nearest(&w, x, z, 6.0f, &(F3DSRoadHit){0}) ||
				world_water_level(&w, x, z) != WORLD_DRY);
	}
	world_free(&w);
}

void test_island(void)
{
	static F3DSWorld w, other;
	static const uint32_t seeds[] = { 1u, 8u, 13u, 2026u };
	uint32_t previous = 0;
	for (int i = 0; i < 4; ++i) {
		CHECK(world_generate(&w, seeds[i], 1u, WORLD_KM_DEFAULT, NULL, NULL));
		if (!w.height)
			return;
		check_island(&w);
		connectivity(&w);
		check_junctions(&w);
		const uint32_t sum = world_checksum(&w);
		CHECK(sum != previous);
		previous = sum;
		if (i < 2)
			check_props(&w);
		if (i == 0) {
			/* Same seed, same island; details do not touch the structure. */
			CHECK(world_generate(&other, seeds[i], 99u, WORLD_KM_DEFAULT, NULL, NULL));
			CHECK(world_checksum(&other) == sum);
			CHECK(other.detail == 99u && other.version == WORLD_GEN_VERSION);
			world_free(&other);
			CHECK(other.height == NULL && world_memory(&other) == 0);
		}
		world_free(&w);
	}
	/* Every size of island. */
	static const int sizes[] = { 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 16, 24, 40 };
	for (size_t si = 0; si < sizeof(sizes) / sizeof(sizes[0]); ++si) {
		const int km = sizes[si];
		for (uint32_t seed = 3u; seed <= (km == WORLD_KM_DEFAULT || km > 12 ? 3u : 5u); seed += 2u) {
			CHECK(world_generate(&w, seed, seed, km, NULL, NULL));
			if (!w.height)
				return;
			CHECK(w.km == km && w.sectors == 4 * km);
			check_island(&w);
			connectivity(&w);
			check_junctions(&w);
			if (km == WORLD_KM_MIN || km == WORLD_KM_MAX) {
				static F3DSSector sector;
				int most = 0;
				for (int sz = 0; sz < w.sectors; ++sz)
					for (int sx = 0; sx < w.sectors; ++sx) {
						props_build(&w, sx, sz, &sector);
						if (sector.propCount > most)
							most = sector.propCount;
					}
				CHECKF(most > 0 && most < PROPS_MAX, "%d km: %d", km, most);
			}
			world_free(&w);
		}
	}
	test_climates();
	/* A size out of range is brought back in it. */
	CHECK(world_generate(&w, 5u, 5u, 99, NULL, NULL) && w.km == WORLD_KM_MAX);
	world_free(&w);
}
