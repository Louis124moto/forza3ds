/* Per-sector scenery. Only the details seed varies here: the relief, roads and
 * buildings are never affected. */
#include <string.h>
#include "catalog.h"
#include "noise.h"
#include "props.h"
#include "region.h"
#include "wreck.h"
#include "rng.h"

#define SALT_PROPS 0x5CE7E417u
#define SALT_PLANTS 0x71EE5EEDu
#define SALT_WRECKS 0x3A9C57B1u
/* Share of the sectors that hold an abandoned car (Progression mode). */
#define WRECK_CHANCE 0.30f
/* How far the outline of a biome wanders, so that woods have ragged edges. */
#define EDGE_WARP 18.0f
#define EDGE_PROBE 14.0f

static bool add(F3DSSector *s, int kind, float x, float y, float z, float yaw, float scale, int variant)
{
	if (s->propCount >= PROPS_MAX)
		return false;
	F3DSProp *p = &s->props[s->propCount++];
	p->kind = (uint8_t)kind;
	p->variant = (uint8_t)variant;
	p->flags = 0;
	p->x = x;
	p->y = y;
	p->z = z;
	p->yaw = yaw;
	p->scale = scale;
	return true;
}

/* Distance from (x, z) to the closest asphalt or dirt edge, looked for within
 * "reach" of the centre line; large when there is none. */
static float road_clearance(const F3DSWorld *w, float x, float z, float reach)
{
	F3DSRoadHit hit;
	return world_road_nearest(w, x, z, reach, &hit) ? hit.distance - hit.half : 100.0f;
}

/* Whether a disc overlaps a building. */
static bool near_building(const F3DSWorld *w, float x, float z, float radius, const F3DSBuilding *ignore)
{
	/* Buildings belong to the sector of their centre and are at most this
	 * large around it. */
	const float reach = radius + 32.0f;
	const int i0 = (int)floorf((x - reach + w->half) / WORLD_SECTOR);
	const int i1 = (int)floorf((x + reach + w->half) / WORLD_SECTOR);
	const int j0 = (int)floorf((z - reach + w->half) / WORLD_SECTOR);
	const int j1 = (int)floorf((z + reach + w->half) / WORLD_SECTOR);
	for (int j = j0; j <= j1; ++j)
		for (int i = i0; i <= i1; ++i) {
			if (i < 0 || j < 0 || i >= w->sectors || j >= w->sectors)
				continue;
			const int c = j * w->sectors + i;
			for (int k = w->sectorBuildings[c]; k < w->sectorBuildings[c + 1]; ++k) {
				const F3DSBuilding *b = &w->buildings[k];
				if (b == ignore || b->kind == F3DS_BUILD_TORII)
					continue;
				const float dx = x - b->x, dz = z - b->z;
				const float far = radius + b->hx + b->hz;
				if (fabsf(dx) > far || fabsf(dz) > far)
					continue;
				const float co = cosf(b->yaw), si = sinf(b->yaw);
				const float u = fmaxf(fabsf(dx * co - dz * si) - b->hx, 0.0f);
				const float v = fmaxf(fabsf(dx * si + dz * co) - b->hz, 0.0f);
				if (u * u + v * v < radius * radius)
					return true;
			}
		}
	return false;
}

/* --------------------------------------------------------------- plants -- */

static bool settled(F3DSBiome b)
{
	return b == F3DS_BIOME_CITY || b == F3DS_BIOME_VILLAGE || b == F3DS_BIOME_INDUSTRY;
}

static bool woodland(F3DSBiome b) { return b == F3DS_BIOME_FOREST || b == F3DS_BIOME_BAMBOO; }

/* The biome as plants see it: its outline wanders, but never into a town. */
static F3DSBiome plant_biome(const F3DSWorld *w, float x, float z)
{
	const F3DSBiome here = world_biome(w, x, z);
	if (settled(here) || here == F3DS_BIOME_OCEAN)
		return here;
	const float wx = x + EDGE_WARP * noise2(w->seed ^ 0xED6E1u, x / 37.0f, z / 37.0f);
	const float wz = z + EDGE_WARP * noise2(w->seed ^ 0xED6E2u, x / 37.0f, z / 37.0f);
	const F3DSBiome there = world_biome(w, wx, wz);
	return settled(there) || there == F3DS_BIOME_OCEAN ? here : there;
}

static float ramp01(float v, float from, float to) { return clampf((v - from) / (to - from), 0.0f, 1.0f); }

/* Tree cover of a spot whose plant biome is known. Woods have clearings; open
 * country has groves. */
static float cover_of(const F3DSWorld *w, F3DSBiome biome, float x, float z)
{
	switch (biome) {
	case F3DS_BIOME_FOREST:
		return 1.0f - ramp01(noise2(w->seed ^ 0xC1EA4u, x / 83.0f, z / 83.0f), 0.34f, 0.46f);
	case F3DS_BIOME_BAMBOO:
		return 1.0f - ramp01(noise2(w->seed ^ 0xC1EA4u, x / 61.0f, z / 61.0f), 0.44f, 0.52f);
	case F3DS_BIOME_TAIGA:
		return 1.0f - ramp01(noise2(w->seed ^ 0xC1EA5u, x / 97.0f, z / 97.0f), 0.30f, 0.44f);
	case F3DS_BIOME_PLAIN:
		return ramp01(noise2(w->seed ^ 0x960BEu, x / 67.0f, z / 67.0f), 0.28f, 0.40f);
	case F3DS_BIOME_COAST:
	case F3DS_BIOME_HIGHLAND:
		return ramp01(noise2(w->seed ^ 0x960BEu, x / 74.0f, z / 74.0f), 0.16f, 0.32f);
	case F3DS_BIOME_SNOW:
		return 0.7f * ramp01(noise2(w->seed ^ 0x960BEu, x / 58.0f, z / 58.0f), 0.30f, 0.44f);
	default:
		return 0.0f;
	}
}

float props_canopy(const F3DSWorld *w, float x, float z)
{
	if (!w->height)
		return 0.0f;
	const float cover = cover_of(w, plant_biome(w, x, z), x, z) * region_style(w->regions, x, z).trees;
	return fminf(cover, 1.0f) * (0.25f + 0.75f * (float)w->vegetation / 100.0f);
}

typedef struct { uint8_t kind, share; } Mix;
#define MIXES 4

static int choose(const Mix *mix, float pick)
{
	float total = 0.0f;
	for (int k = 0; k < MIXES; ++k) {
		total += mix[k].share;
		if (pick < total)
			return mix[k].kind;
	}
	return mix[0].kind;
}

/* Field boundaries match the patchwork drawn on farmland. */
static bool on_hedge(const F3DSWorld *w, float x, float z)
{
	const int li = (int)lrintf(x / 48.0f), lj = (int)lrintf(z / 40.0f);
	if (fabsf(x - li * 48.0f) < 3.4f &&
	    (hash_2d(w->seed ^ 0x4ED6Eu, li, (int)floorf(z / 40.0f)) % 100u) < 42u)
		return true;
	return fabsf(z - lj * 40.0f) < 3.4f &&
		(hash_2d(w->seed ^ 0x4ED6Fu, (int)floorf(x / 48.0f), lj) % 100u) < 42u;
}

/* Trees of one species stand together. */
static int forest_tree(const F3DSWorld *w, float x, float z, float pick, float other)
{
	static const uint8_t any[4] = { F3DS_PROP_CEDAR, F3DS_PROP_PINE, F3DS_PROP_OAK, F3DS_PROP_MAPLE };
	if (pick >= 80.0f)
		return any[(int)(other * 3.999f)];
	if (noise2(w->seed ^ 0x3A91Eu, x / 71.0f, z / 71.0f) > 0.40f)
		return F3DS_PROP_MAPLE;
	const float stand = noise2(w->seed ^ 0x57A2Du, x / 127.0f, z / 127.0f);
	return stand < -0.14f ? F3DS_PROP_CEDAR : stand > 0.14f ? F3DS_PROP_OAK : F3DS_PROP_PINE;
}

/* Whether the cell grows something, at a position already drawn. */
static bool grow(const F3DSWorld *w, float x, float z, F3DSRng *r, F3DSProp *out)
{
	/* Draw every value so that the choices stay independent of each other. */
	const float chance = rng_float(r), pick = rng_float(r) * 100.0f, other = rng_float(r);
	float scale = rng_range(r, 0.75f, 1.35f);
	const float yaw = rng_range(r, 0.0f, 2.0f * F3DS_PI), thin = rng_float(r) * 100.0f;
	const F3DSBiome biome = plant_biome(w, x, z);
	/* Nothing roots in the masonry of a tunnel mouth. */
	if (biome == F3DS_BIOME_OCEAN || world_portal_at(w, x, z, 2.5f, NULL, NULL) >= 0 ||
	    (w->garageCount > 0 && world_garage_covers(w, x, z, 3.0f)))
		return false;
	const float cover = fminf(cover_of(w, biome, x, z) * region_style(w->regions, x, z).trees, 1.0f);
	float density = 0.0f;
	bool dense = false;
	int kind = -1;
	switch (biome) {
	case F3DS_BIOME_FOREST:
	case F3DS_BIOME_BAMBOO: {
		/* The border of a wood is thinner and bushier than its heart. */
		int inside = 0;
		for (int k = 0; k < 4; ++k)
			inside += woodland(plant_biome(w, x + (k == 0) * EDGE_PROBE - (k == 1) * EDGE_PROBE,
				z + (k == 2) * EDGE_PROBE - (k == 3) * EDGE_PROBE));
		const bool heart = inside == 4 && cover >= 0.99f;
		density = 0.03f + cover * (heart ? 0.80f : 0.30f + 0.08f * inside);
		const float bushes = heart ? 0.05f : cover < 0.5f ? 0.75f : 0.30f;
		if (other * 31.0f - floorf(other * 31.0f) < bushes)
			kind = F3DS_PROP_BUSH;
		else if (biome == F3DS_BIOME_BAMBOO)
			kind = F3DS_PROP_BAMBOO;
		else
			kind = forest_tree(w, x, z, pick, other);
		dense = heart;
		break;
	}
	case F3DS_BIOME_PLAIN: {
		static const Mix grove[MIXES] = { { F3DS_PROP_OAK, 58 }, { F3DS_PROP_SAKURA, 12 },
			{ F3DS_PROP_PINE, 14 }, { F3DS_PROP_BUSH, 16 } };
		static const Mix open[MIXES] = { { F3DS_PROP_BUSH, 55 }, { F3DS_PROP_OAK, 22 },
			{ F3DS_PROP_SAKURA, 10 }, { F3DS_PROP_ROCK, 13 } };
		density = cover > 0.0f ? 0.14f + 0.58f * cover : 0.014f;
		kind = choose(cover > 0.0f ? grove : open, pick);
		dense = cover >= 0.99f;
		break;
	}
	case F3DS_BIOME_FARM: {
		static const Mix hedge[MIXES] = { { F3DS_PROP_BUSH, 72 }, { F3DS_PROP_OAK, 28 } };
		static const Mix field[MIXES] = { { F3DS_PROP_HAY, 72 }, { F3DS_PROP_BUSH, 28 } };
		const bool line = on_hedge(w, x, z);
		density = line ? 0.85f : 0.017f;
		kind = choose(line ? hedge : field, pick);
		if (line && kind == F3DS_PROP_BUSH)
			scale += 0.45f;
		break;
	}
	case F3DS_BIOME_COAST: {
		static const Mix grove[MIXES] = { { F3DS_PROP_PINE, 78 }, { F3DS_PROP_BUSH, 14 }, { F3DS_PROP_ROCK, 8 } };
		static const Mix open[MIXES] = { { F3DS_PROP_PINE, 30 }, { F3DS_PROP_ROCK, 32 }, { F3DS_PROP_BUSH, 38 } };
		density = cover > 0.0f ? 0.12f + 0.52f * cover : 0.032f;
		kind = choose(cover > 0.0f ? grove : open, pick);
		dense = cover >= 0.99f;
		break;
	}
	case F3DS_BIOME_HIGHLAND: {
		static const Mix grove[MIXES] = { { F3DS_PROP_PINE, 88 }, { F3DS_PROP_BUSH, 8 }, { F3DS_PROP_ROCK, 4 } };
		static const Mix open[MIXES] = { { F3DS_PROP_ROCK, 50 }, { F3DS_PROP_PINE, 22 }, { F3DS_PROP_BUSH, 28 } };
		density = cover > 0.0f ? 0.12f + 0.55f * cover : 0.030f;
		kind = choose(cover > 0.0f ? grove : open, pick);
		dense = cover >= 0.99f;
		break;
	}
	case F3DS_BIOME_TAIGA: {
		static const Mix grove[MIXES] = { { F3DS_PROP_PINE, 88 }, { F3DS_PROP_BUSH, 8 }, { F3DS_PROP_ROCK, 4 } };
		static const Mix open[MIXES] = { { F3DS_PROP_BUSH, 55 }, { F3DS_PROP_ROCK, 25 }, { F3DS_PROP_PINE, 20 } };
		density = cover > 0.0f ? 0.10f + 0.70f * cover : 0.020f;
		kind = choose(cover > 0.0f ? grove : open, pick);
		dense = cover >= 0.99f;
		break;
	}
	case F3DS_BIOME_SNOW: {
		static const Mix grove[MIXES] = { { F3DS_PROP_PINE, 92 }, { F3DS_PROP_ROCK, 8 } };
		static const Mix open[MIXES] = { { F3DS_PROP_ROCK, 72 }, { F3DS_PROP_PINE, 28 } };
		density = cover > 0.0f ? 0.08f + 0.55f * cover : 0.014f;
		kind = choose(cover > 0.0f ? grove : open, pick);
		break;
	}
	default: {
		static const Mix open[F3DS_BIOME_COUNT][MIXES] = {
			[F3DS_BIOME_BEACH] = { { F3DS_PROP_PALM, 80 }, { F3DS_PROP_ROCK, 20 } },
			[F3DS_BIOME_ROCK] = { { F3DS_PROP_ROCK, 85 }, { F3DS_PROP_PINE, 15 } },
			[F3DS_BIOME_LAKE] = { { F3DS_PROP_BUSH, 60 }, { F3DS_PROP_ROCK, 40 } },
			[F3DS_BIOME_RIVER] = { { F3DS_PROP_BUSH, 55 }, { F3DS_PROP_ROCK, 45 } },
			[F3DS_BIOME_VILLAGE] = { { F3DS_PROP_SAKURA, 55 }, { F3DS_PROP_BUSH, 45 } },
			[F3DS_BIOME_CITY] = { { F3DS_PROP_SAKURA, 50 }, { F3DS_PROP_BUSH, 50 } },
			[F3DS_BIOME_INDUSTRY] = { { F3DS_PROP_BUSH, 60 }, { F3DS_PROP_ROCK, 40 } },
			[F3DS_BIOME_DESERT] = { { F3DS_PROP_CACTUS, 30 }, { F3DS_PROP_BUSH, 25 }, { F3DS_PROP_ROCK, 45 } },
			[F3DS_BIOME_VOLCANIC] = { { F3DS_PROP_ROCK, 100 } },
		};
		static const float spread[F3DS_BIOME_COUNT] = {
			[F3DS_BIOME_BEACH] = 0.018f, [F3DS_BIOME_ROCK] = 0.040f, [F3DS_BIOME_LAKE] = 0.020f,
			[F3DS_BIOME_RIVER] = 0.024f, [F3DS_BIOME_VILLAGE] = 0.060f, [F3DS_BIOME_CITY] = 0.012f,
			[F3DS_BIOME_INDUSTRY] = 0.008f, [F3DS_BIOME_DESERT] = 0.016f, [F3DS_BIOME_VOLCANIC] = 0.045f,
		};
		density = spread[biome];
		if (density > 0.0f)
			kind = choose(open[biome], pick);
		break;
	}
	}
	if (kind < 0 || chance >= density)
		return false;
	const bool rock = kind == F3DS_PROP_ROCK;
	/* The vegetation setting removes plants; the remaining ones spread out. */
	if (!rock && thin >= (float)w->vegetation)
		return false;
	if (dense)
		scale *= 1.0f + 0.35f * (float)(100 - w->vegetation) / 100.0f;

	const float y = world_terrain_height(w, x, z);
	if (y < 0.5f)
		return false;
	const float water = world_water_level(w, x, z);
	if (water != WORLD_DRY && water > y - 0.1f)
		return false;
	const float slope = fabsf(world_terrain_height(w, x + 3.0f, z) - y) + fabsf(world_terrain_height(w, x, z + 3.0f) - y);
	if (!rock && slope > 4.2f) {
		/* Nothing roots on a cliff, but boulders pile up at its foot. */
		if (slope < 6.0f || other * 7.0f - floorf(other * 7.0f) > 0.45f)
			return false;
		kind = F3DS_PROP_ROCK;
		scale *= 1.3f + 0.9f * other;
	}
	/* Towards the tree line the trees thin out and stay small. */
	const float altitude = w->peakHeight > 1.0f ? y / w->peakHeight : 0.0f;
	if (kind != F3DS_PROP_ROCK && kind != F3DS_PROP_BUSH && altitude > 0.5f) {
		const float climb = clampf((altitude - 0.5f) / 0.35f, 0.0f, 1.0f);
		if (pick * 13.0f - floorf(pick * 13.0f) < climb * 0.7f)
			return false;
		scale *= 1.0f - 0.38f * climb;
	}
	const bool small = kind == F3DS_PROP_BUSH;
	if (road_clearance(w, x, z, 14.0f) < (small ? 2.5f : 4.5f) ||
	    near_building(w, x, z, settled(biome) || small ? 2.5f : 4.0f, NULL))
		return false;
	/* Nothing grows on a ramp, its run-up or its landing. */
	for (int i = 0; i < w->rampCount; ++i) {
		const F3DSRamp *q = &w->ramps[i];
		const float dx = x - q->x, dz = z - q->z;
		if (fabsf(dx) > 90.0f || fabsf(dz) > 90.0f)
			continue;
		const float s = sinf(q->yaw), c = cosf(q->yaw);
		const float along = dx * s + dz * c, across = dx * c - dz * s;
		if (along > -20.0f && along < q->length + 45.0f && fabsf(across) < q->width * 0.5f + 5.0f)
			return false;
	}
	/* High up, only snow pines are left. */
	const bool high = biome == F3DS_BIOME_SNOW || y > 0.72f * w->peakHeight;
	if (high && (kind == F3DS_PROP_CEDAR || kind == F3DS_PROP_OAK || kind == F3DS_PROP_MAPLE))
		kind = F3DS_PROP_PINE;
	*out = (F3DSProp){ x, y, z, yaw, scale, (uint8_t)kind,
		(uint8_t)(biome == F3DS_BIOME_SNOW ? 1 : (int)pick & 1),
		(uint16_t)(F3DS_PROP_PLANT | (dense ? F3DS_PROP_DENSE : 0)) };
	/* Only snow pines come in a white variant. */
	if (kind == F3DS_PROP_PINE && biome != F3DS_BIOME_SNOW)
		out->variant = biome == F3DS_BIOME_TAIGA && other > 0.72f ? 1 : 0;
	return true;
}

/* Position and random numbers of a grid cell. */
static F3DSRng plant_spot(const F3DSWorld *w, int gi, int gj, float *x, float *z)
{
	const uint32_t seed = hash_seed(hash_seed(w->seed, SALT_PLANTS), w->detail);
	F3DSRng r = rng_make(hash_2d(seed, gi, gj));
	*x = (gi + rng_range(&r, 0.08f, 0.92f)) * PLANT_STEP - w->half;
	*z = (gj + rng_range(&r, 0.08f, 0.92f)) * PLANT_STEP - w->half;
	return r;
}

bool props_plant(const F3DSWorld *w, int gi, int gj, F3DSProp *out)
{
	const int cells = w->sectors * PLANT_CELLS;
	if (!w->height || gi < 0 || gj < 0 || gi >= cells || gj >= cells)
		return false;
	float x, z;
	F3DSRng r = plant_spot(w, gi, gj, &x, &z);
	return grow(w, x, z, &r, out);
}

/* ------------------------------------------------------- made by people -- */

/* The bend of the road at a sample: radius (m) and whether it turns left (the
 * heading grows towards the left). False on a straight or at the end of a road. */
static int region_kind(const F3DSWorld *w, float x, float z)
{
	if (!w->regions || w->regions->count <= 0)
		return -1;
	const F3DSRegionMix m = region_mix(w->regions, x, z);
	return m.a >= 0 && m.a < w->regions->count ? w->regions->region[m.a].kind : -1;
}

static bool bend_at(const F3DSWorld *w, int n, float *radius, bool *left)
{
	int p = n, q = n;
	float arc = 0.0f;
	for (int k = 0; k < 3 && arc < 12.0f; ++k) {
		if (p > 0 && !(w->samples[p - 1].flags & F3DS_SAMPLE_LAST)) {
			arc += hypotf(w->samples[p].x - w->samples[p - 1].x, w->samples[p].z - w->samples[p - 1].z);
			--p;
		}
		if (q + 1 < w->sampleCount && !(w->samples[q].flags & F3DS_SAMPLE_LAST)) {
			arc += hypotf(w->samples[q + 1].x - w->samples[q].x, w->samples[q + 1].z - w->samples[q].z);
			++q;
		}
	}
	if (p == n || q == n || arc < 6.0f)
		return false;
	const F3DSRoadSample *a = &w->samples[p], *m = &w->samples[n], *b = &w->samples[q];
	float turn = atan2f(b->x - m->x, b->z - m->z) - atan2f(m->x - a->x, m->z - a->z);
	while (turn > F3DS_PI) turn -= 2.0f * F3DS_PI;
	while (turn < -F3DS_PI) turn += 2.0f * F3DS_PI;
	if (fabsf(turn) < 0.02f)
		return false;
	*radius = arc * 0.5f / fabsf(turn);
	*left = turn > 0.0f;
	return true;
}

/* Lamps, poles and guard rails along the road segments that start here. */
static void roadside(const F3DSWorld *w, F3DSSector *s)
{
	const int perSector = (int)(WORLD_SECTOR / WORLD_ROAD_CELL);
	for (int cj = s->sz * perSector; cj < (s->sz + 1) * perSector; ++cj)
		for (int ci = s->sx * perSector; ci < (s->sx + 1) * perSector; ++ci) {
			const int c = cj * w->roadCells + ci;
			for (uint32_t k = w->cellStart[c]; k < w->cellStart[c + 1]; ++k) {
				const int n = w->cellItems[k];
				const F3DSRoadSample *a = &w->samples[n], *b = a + 1;
				/* A segment is listed in several cells: use its start. */
				/* Junctions stay free of roadside furniture. */
				if ((int)((a->x + w->half) / WORLD_ROAD_CELL) != ci ||
				    (int)((a->z + w->half) / WORLD_ROAD_CELL) != cj ||
				    (a->flags & (F3DS_SAMPLE_JUNCTION | F3DS_SAMPLE_TUNNEL)) ||
				    world_portal_at(w, a->x, a->z, 2.0f, NULL, NULL) >= 0)
					continue;
				const float dx = b->x - a->x, dz = b->z - a->z;
				const float len = hypotf(dx, dz);
				if (len < 0.5f)
					continue;
				const float nx = -dz / len, nz = dx / len;
				const float half = road_half_width(a->type);
				const bool bridge = a->flags & b->flags & F3DS_SAMPLE_BRIDGE;
				const bool paved = a->type <= F3DS_ROAD_STREET || a->type == F3DS_ROAD_HIGHWAY;
				const bool town = settled(world_biome(w, a->x, a->z));

				float radius = 1000.0f;
				bool left = false;
				const bool bent = !bridge && bend_at(w, n, &radius, &left);
				for (int side = -1; side <= 1; side += 2) {
					const float off = (half + 0.55f) * side;
					const float mx = (a->x + b->x) * 0.5f + nx * off, mz = (a->z + b->z) * 0.5f + nz * off;
					const float drop = (a->y + b->y) * 0.5f - world_terrain_height(w,
						mx + nx * side * 17.0f, mz + nz * side * 17.0f);
					/* The outside of a bend (the normal points to the right of the way). */
					const bool outer = bent && (left ? side > 0 : side < 0);
					const float edgeX = mx + nx * side * 3.0f, edgeZ = mz + nz * side * 3.0f;
					const float sea = world_water_level(w, edgeX, edgeZ);
					const bool wet = sea != WORLD_DRY && sea > world_terrain_height(w, edgeX, edgeZ) - 0.3f;
					const float drop3 = (a->y + b->y) * 0.5f - world_terrain_height(w, edgeX + nx * side * 4.0f, edgeZ + nz * side * 4.0f);
					const bool alps = region_kind(w, mx, mz) == REGION_ALPS;
					const bool fence = bridge || (paved && !town && drop > 3.2f) ||
						(paved && !town && !alps && outer && radius < 70.0f && drop3 > 1.4f) ||
						(paved && !town && wet);
					/* Low stone walls: villages, and the outside of the bends of mountain roads. */
					const bool wall = !bridge && paved && ((town && (drop3 > 0.9f || wet)) ||
						(alps && !town && outer && radius < 70.0f));
					if ((fence || wall) && road_clearance(w, mx, mz, 14.0f) > 0.35f && s->railCount < PROPS_RAIL_MAX) {
						F3DSRail *rail = &s->rails[s->railCount++];
						rail->ax = a->x + nx * off;
						rail->az = a->z + nz * off;
						rail->ay = a->y;
						rail->bx = b->x + nx * off;
						rail->bz = b->z + nz * off;
						rail->by = b->y;
						rail->kind = fence ? F3DS_RAIL_STEEL : F3DS_RAIL_WALL;
					}
					/* Boards with a chevron on the outside of a tight bend: one side for each way
					 * of driving, facing the driver, the arrow showing the way round. */
					if (bent && radius < 48.0f && n % 3 == 0 && a->type <= F3DS_ROAD_MAIN + 1 && !town) {
						const float bx = a->x + nx * (half + 1.7f) * side, bz = a->z + nz * (half + 1.7f) * side;
						const float by = world_terrain_height(w, bx, bz);
						if (road_clearance(w, bx, bz, 14.0f) > 0.8f && !near_building(w, bx, bz, 0.4f, NULL) &&
						    by > 0.5f && (world_water_level(w, bx, bz) == WORLD_DRY || world_water_level(w, bx, bz) < by))
							add(s, F3DS_PROP_SIGN, bx, by, bz, outer ? atan2f(dx, dz) : atan2f(-dx, -dz), 1.0f,
								outer == left ? 4 : 5);
					}
				}
				if (bridge || !paved)
					continue;
				const bool lamp = town && n % 4 == 0;
				const bool pole = !town && a->type == F3DS_ROAD_MAIN && n % 6 == 0 &&
					world_biome(w, a->x, a->z) != F3DS_BIOME_ROCK;
				const bool sign = !lamp && !pole && ((town && n % 12 == 6) || (!town && n % 11 == 5));
				if (!lamp && !pole && !sign)
					continue;
				const float side = lamp && (n / 4) % 2 ? -1.0f : 1.0f;
				const float off = (half + (lamp ? 1.1f : sign ? 2.3f : 3.2f)) * side;
				const float x = a->x + nx * off, z = a->z + nz * off;
				if (road_clearance(w, x, z, 14.0f) < 0.8f || near_building(w, x, z, 0.4f, NULL))
					continue;
				const float y = world_terrain_height(w, x, z);
				const float water = world_water_level(w, x, z);
				if (y < 0.5f || (water != WORLD_DRY && water > y))
					continue;
				add(s, lamp ? F3DS_PROP_LAMP : sign ? F3DS_PROP_SIGN : F3DS_PROP_POLE, x, y, z,
					lamp ? atan2f(-nx * side, -nz * side) : atan2f(dx, dz), 1.0f,
					sign ? (uint8_t)(hash_2d(13u, (int)a->x, (int)a->z) & 3u) : 0);
			}
		}
}

/* Parked cars beside buildings and boats by the piers. */
static void around_buildings(const F3DSWorld *w, F3DSSector *s, F3DSRng *r)
{
	const int c = s->sz * w->sectors + s->sx;
	for (int k = w->sectorBuildings[c]; k < w->sectorBuildings[c + 1]; ++k) {
		const F3DSBuilding *b = &w->buildings[k];
		const float chance = rng_float(r);
		const float side = rng_float(r) < 0.5f ? -1.0f : 1.0f;
		const int model = rng_int(r, F3DS_CAR_COUNT), paint = rng_int(r, F3DS_PAINT_COUNT);
		const float co = cosf(b->yaw), si = sinf(b->yaw);
		if (b->kind == F3DS_BUILD_PIER) {
			for (int n = 0; n < 2; ++n) {
				const float u = (b->hx + 2.2f) * (n ? -1.0f : 1.0f), v = rng_range(r, -0.2f, 0.7f) * b->hz;
				const float x = b->x + u * co + v * si, z = b->z - u * si + v * co;
				if (world_terrain_height(w, x, z) < -0.6f)
					add(s, F3DS_PROP_BOAT, x, 0.0f, z, b->yaw, rng_range(r, 0.8f, 1.3f), paint);
			}
			continue;
		}
		/* A vending machine against the wall of a house or a shop, in a town. */
		if ((b->kind == F3DS_BUILD_SHOP || b->kind == F3DS_BUILD_HOUSE) && rng_float(r) < 0.45f) {
			const float vu = rng_range(r, -0.6f, 0.6f) * b->hx, vv = (b->hz + 0.5f) * side;
			const float vx = b->x + vu * co + vv * si, vz = b->z - vu * si + vv * co;
			const float vy = world_terrain_height(w, vx, vz);
			if (vy > 1.0f && fabsf(vy - b->y) < 1.2f && road_clearance(w, vx, vz, 14.0f) > 1.0f &&
			    !near_building(w, vx, vz, 0.3f, b) && world_water_level(w, vx, vz) == WORLD_DRY)
				add(s, F3DS_PROP_VENDING, vx, vy, vz, side > 0.0f ? b->yaw : b->yaw + F3DS_PI, 1.0f,
					(uint8_t)(hash_2d(17u, (int)vx, (int)vz) & 3u));
		}
		if (chance > 0.34f || (b->kind != F3DS_BUILD_HOUSE && b->kind != F3DS_BUILD_SHOP &&
		    b->kind != F3DS_BUILD_BLOCK && b->kind != F3DS_BUILD_WAREHOUSE))
			continue;
		const float u = (b->hx + 1.7f) * side;
		const float x = b->x + u * co, z = b->z - u * si;
		const float y = world_terrain_height(w, x, z);
		/* Room for the whole car: off the road and away from walls. */
		bool free = y > 1.0f && fabsf(y - b->y) < 1.5f;
		for (int e = -1; e <= 1 && free; ++e) {
			const float px = x + e * 1.6f * si, pz = z + e * 1.6f * co;
			free = road_clearance(w, px, pz, 14.0f) > 1.4f && !near_building(w, px, pz, 1.1f, b) &&
				world_water_level(w, px, pz) == WORLD_DRY;
		}
		if (free)
			add(s, F3DS_PROP_CAR, x, y, z, b->yaw, 1.0f, model);
	}
}

/* What each body style is likely to be found in: 0 never, 4 very often. Columns:
 * coast, plain and farm, forest, mountain, village, city, industry. */
enum { WG_COAST = 0, WG_PLAIN, WG_FOREST, WG_MOUNTAIN, WG_VILLAGE, WG_CITY, WG_INDUSTRY, WG_COUNT };
static const uint8_t s_affinity[F3DS_BODY_STYLE_COUNT][WG_COUNT] = {
	/* coast plain forest mountain village city industry */
	{ 3, 1, 0, 1, 1, 3, 0 }, /* coupe */
	{ 2, 2, 3, 4, 2, 2, 1 }, /* hatch */
	{ 1, 2, 0, 0, 0, 2, 3 }, /* muscle */
	{ 1, 3, 1, 0, 4, 2, 0 }, /* kei */
	{ 1, 0, 0, 1, 0, 3, 0 }, /* supercar */
	{ 4, 1, 0, 0, 1, 2, 0 }, /* roadster */
	{ 1, 2, 4, 4, 1, 1, 2 }, /* suv */
	{ 1, 4, 3, 3, 2, 0, 4 }, /* pickup */
	{ 1, 4, 1, 0, 2, 4, 1 }, /* sedan */
	{ 1, 4, 2, 1, 2, 2, 1 }, /* wagon */
	{ 2, 1, 0, 2, 0, 4, 0 }, /* gt */
	{ 4, 1, 4, 3, 0, 0, 1 }, /* buggy */
	{ 1, 3, 1, 0, 2, 2, 4 }, /* van */
	{ 3, 2, 1, 0, 4, 1, 1 }, /* classic */
};

static int wreck_group(F3DSBiome b)
{
	switch (b) {
	case F3DS_BIOME_BEACH: case F3DS_BIOME_COAST: return WG_COAST;
	case F3DS_BIOME_PLAIN: case F3DS_BIOME_FARM: return WG_PLAIN;
	case F3DS_BIOME_FOREST: case F3DS_BIOME_BAMBOO: return WG_FOREST;
	case F3DS_BIOME_HIGHLAND: case F3DS_BIOME_ROCK: case F3DS_BIOME_SNOW: return WG_MOUNTAIN;
	case F3DS_BIOME_DESERT: return WG_PLAIN;
	case F3DS_BIOME_TAIGA: return WG_FOREST;
	case F3DS_BIOME_VOLCANIC: return WG_MOUNTAIN;
	case F3DS_BIOME_VILLAGE: return WG_VILLAGE;
	case F3DS_BIOME_CITY: return WG_CITY;
	case F3DS_BIOME_INDUSTRY: return WG_INDUSTRY;
	default: return -1;
	}
}

int wreck_weight(int car, F3DSBiome biome)
{
	const int g = wreck_group(biome);
	const int style = catalog_visual(car)->style;
	if (g < 0 || (unsigned)style >= F3DS_BODY_STYLE_COUNT)
		return 0;
	return s_affinity[style][g];
}

int wreck_car_for_biome(F3DSBiome biome, float roll)
{
	int total = 0;
	for (int i = 0; i < F3DS_CAR_COUNT; ++i)
		total += wreck_weight(i, biome);
	if (total <= 0)
		return -1;
	int pick = (int)(clampf(roll, 0.0f, 0.9999f) * (float)total);
	for (int i = 0; i < F3DS_CAR_COUNT; ++i) {
		pick -= wreck_weight(i, biome);
		if (pick < 0)
			return i;
	}
	return -1;
}

/* ---- garages ------------------------------------------------------------ */

static bool garage_site_ok(const F3DSWorld *w, float cx, float cz, float fx, float fz, float yaw, float hx, float hz, float *y)
{
	const FVec3 f = yaw_forward(yaw), l = yaw_left(yaw);
	const float base = world_terrain_height(w, cx, cz);
	if (base < 1.0f || world_water_level(w, cx, cz) != WORLD_DRY)
		return false;
	/* Every corner of the building and the forecourt on one level, and dry. */
	for (int i = 0; i < 9; ++i) {
		const float u = (float)(i % 3 - 1) * hx, v = (float)(i / 3 - 1) * hz;
		const float px = cx + l.x * u + f.x * v, pz = cz + l.z * u + f.z * v;
		if (fabsf(world_terrain_height(w, px, pz) - base) > 1.1f || world_water_level(w, px, pz) != WORLD_DRY)
			return false;
	}
	if (fabsf(world_terrain_height(w, fx, fz) - base) > 1.2f || world_water_level(w, fx, fz) != WORLD_DRY)
		return false;
	if (road_clearance(w, cx, cz, 30.0f) < hx + 3.0f || near_building(w, cx, cz, hx + 2.5f, NULL) ||
	    near_building(w, fx, fz, GARAGE_ENTER_RADIUS, NULL))
		return false;
	*y = base;
	return true;
}

/* "avoid" lists spots (garages) that the new one has to stay "gap" metres away from. */
static bool spot_at_site(const F3DSWorld *w, int site, float hx, float hz, const F3DSGarageSpot *avoid, int avoidCount,
	float gap, F3DSGarageSpot *out)
{
	const F3DSSite *s = &w->sites[site];
	const FVec3 along = yaw_forward(s->roadYaw), left = yaw_left(s->roadYaw);
	/* From the road, outwards: the forecourt first, the building behind it. */
	const float forecourt = 10.0f, centre = forecourt + 4.5f + hz;
	static const float shift[11] = { 0.0f, 16.0f, -16.0f, 32.0f, -32.0f, 48.0f, -48.0f, 70.0f, -70.0f, 100.0f, -100.0f };
	for (int k = 0; k < 11; ++k)
		for (int side = 1; side >= -1; side -= 2) {
			const float rx = s->roadX + along.x * shift[k], rz = s->roadZ + along.z * shift[k];
			const float nx = left.x * (float)side, nz = left.z * (float)side;
			const float cx = rx + nx * centre, cz = rz + nz * centre;
			const float fx = rx + nx * forecourt, fz = rz + nz * forecourt;
			const float yaw = atan2f(-nx, -nz); /* the front looks at the road */
			float y;
			F3DSRoadHit hit;
			if (!world_road_nearest(w, rx, rz, 12.0f, &hit) || hit.distance > hit.half + 1.5f)
				continue; /* the shifted point has to be on the road */
			bool clear = true;
			for (int a = 0; a < avoidCount; ++a)
				clear &= hypotf(cx - avoid[a].x, cz - avoid[a].z) >= gap && hypotf(fx - avoid[a].doorX, fz - avoid[a].doorZ) >= gap;
			if (!clear || !garage_site_ok(w, cx, cz, fx, fz, yaw, hx, hz, &y))
				continue;
			out->x = cx; out->z = cz; out->y = y; out->yaw = yaw;
			out->doorX = fx; out->doorZ = fz; out->site = site;
			return true;
		}
	return false;
}

int world_find_garages(F3DSWorld *w)
{
	w->garageCount = 0;
	if (!w->height)
		return 0;
	for (int pass = 0; pass < 2 && w->garageCount == 0; ++pass)
		for (int i = 0; i < w->siteCount && w->garageCount < WORLD_SITE_MAX; ++i) {
			const int kind = w->sites[i].kind;
			const bool town = kind == F3DS_SITE_CITY || kind == F3DS_SITE_VILLAGE;
			if (pass == 0 && !town)
				continue;
			if (spot_at_site(w, i, GARAGE_HX, GARAGE_HZ, NULL, 0, 0.0f, &w->garage[w->garageCount]))
				++w->garageCount;
		}
	return w->garageCount;
}

int world_find_stations(F3DSWorld *w)
{
	w->stationCount = 0;
	if (!w->height)
		return 0;
	for (int g = 0; g < w->garageCount && w->stationCount < WORLD_SITE_MAX; ++g)
		if (spot_at_site(w, w->garage[g].site, STATION_HX, STATION_HZ, w->garage, w->garageCount, 34.0f,
			    &w->station[w->stationCount]))
			++w->stationCount;
	return w->stationCount;
}

bool world_garage_covers(const F3DSWorld *w, float x, float z, float margin)
{
	for (int i = 0; i < w->garageCount; ++i) {
		const F3DSGarageSpot *g = &w->garage[i];
		const float dx = x - g->x, dz = z - g->z;
		const FVec3 f = yaw_forward(g->yaw), l = yaw_left(g->yaw);
		if (fabsf(dx) > GARAGE_HX + GARAGE_HZ + margin || fabsf(dz) > GARAGE_HX + GARAGE_HZ + margin)
			continue;
		if (fabsf(dx * l.x + dz * l.z) < GARAGE_HX + margin && fabsf(dx * f.x + dz * f.z) < GARAGE_HZ + margin)
			return true;
	}
	for (int i = 0; i < w->stationCount; ++i) {
		const F3DSGarageSpot *g = &w->station[i];
		const float dx = x - g->x, dz = z - g->z;
		const FVec3 f = yaw_forward(g->yaw), l = yaw_left(g->yaw);
		if (fabsf(dx * l.x + dz * l.z) < STATION_HX + margin && fabsf(dx * f.x + dz * f.z) < STATION_HZ + margin)
			return true;
	}
	return false;
}

/* Where the abandoned car of sector (sx, sz) stands, if the sector has one. */
bool props_wreck(const F3DSWorld *w, int sx, int sz, F3DSProp *out)
{
	F3DSRng r = rng_make(hash_2d(hash_seed(hash_seed(w->seed, SALT_WRECKS), w->detail), sx, sz));
	if (rng_float(&r) >= WRECK_CHANCE)
		return false;
	const float x0 = (float)sx * WORLD_SECTOR - w->half, z0 = (float)sz * WORLD_SECTOR - w->half;
	for (int attempt = 0; attempt < 6; ++attempt) {
		const float x = x0 + rng_range(&r, 10.0f, WORLD_SECTOR - 10.0f);
		const float z = z0 + rng_range(&r, 10.0f, WORLD_SECTOR - 10.0f);
		const float yaw = rng_range(&r, -F3DS_PI, F3DS_PI), roll = rng_float(&r);
		const float y = world_terrain_height(w, x, z);
		if (y < 1.0f || world_water_level(w, x, z) != WORLD_DRY)
			continue;
		/* Flat enough to stand on, and clear of the road and of buildings. */
		if (fabsf(world_terrain_height(w, x + 2.0f, z) - y) > 0.8f ||
		    fabsf(world_terrain_height(w, x - 2.0f, z) - y) > 0.8f ||
		    fabsf(world_terrain_height(w, x, z + 2.0f) - y) > 0.8f ||
		    fabsf(world_terrain_height(w, x, z - 2.0f) - y) > 0.8f ||
		    road_clearance(w, x, z, 14.0f) < 3.0f || near_building(w, x, z, 3.0f, NULL) ||
		    world_garage_covers(w, x, z, 8.0f))
			continue;
		const int car = wreck_car_for_biome(world_biome(w, x, z), roll);
		if (car < 0)
			continue;
		memset(out, 0, sizeof(*out));
		out->x = x; out->y = y; out->z = z; out->yaw = yaw; out->scale = 1.0f;
		out->kind = F3DS_PROP_CAR; out->variant = (uint8_t)car; out->flags = F3DS_PROP_WRECK;
		return true;
	}
	return false;
}

/* One abandoned car at most in a sector, anywhere on dry ground away from roads
 * and buildings; its model depends on the biome. */
static void abandoned(const F3DSWorld *w, F3DSSector *s)
{
	F3DSProp p;
	if (props_wreck(w, s->sx, s->sz, &p) && add(s, F3DS_PROP_CAR, p.x, p.y, p.z, p.yaw, 1.0f, p.variant))
		s->props[s->propCount - 1].flags |= F3DS_PROP_WRECK;
}

static void structures(const F3DSWorld *w, F3DSSector *out)
{
	const uint32_t seed = hash_seed(hash_seed(w->seed, SALT_PROPS), w->detail);
	F3DSRng r = rng_make(hash_2d(seed, out->sx, out->sz));
	roadside(w, out);
	around_buildings(w, out, &r);
	if (w->wrecks) {
		abandoned(w, out);
		for (int i = 0; i < w->garageCount; ++i) {
			const F3DSGarageSpot *g = &w->garage[i];
			if ((int)floorf((g->x + w->half) / WORLD_SECTOR) == out->sx &&
			    (int)floorf((g->z + w->half) / WORLD_SECTOR) == out->sz)
				add(out, F3DS_PROP_GARAGE, g->x, g->y, g->z, g->yaw, 1.0f, i);
		}
		for (int i = 0; i < w->stationCount; ++i) {
			const F3DSGarageSpot *g = &w->station[i];
			if ((int)floorf((g->x + w->half) / WORLD_SECTOR) == out->sx &&
			    (int)floorf((g->z + w->half) / WORLD_SECTOR) == out->sz)
				add(out, F3DS_PROP_STATION, g->x, g->y, g->z, g->yaw, 1.0f, i);
		}
	}
}

static void build(const F3DSWorld *w, int sx, int sz, F3DSSector *out, bool plants)
{
	out->sx = sx;
	out->sz = sz;
	out->propCount = 0;
	out->railCount = 0;
	if (!w->height || sx < 0 || sz < 0 || sx >= w->sectors || sz >= w->sectors)
		return;
	/* Solid things first, so that vegetation never crowds them out. */
	structures(w, out);
	if (!plants)
		return;
	for (int j = sz * PLANT_CELLS; j < (sz + 1) * PLANT_CELLS; ++j)
		for (int i = sx * PLANT_CELLS; i < (sx + 1) * PLANT_CELLS; ++i)
			if (out->propCount < PROPS_MAX && props_plant(w, i, j, &out->props[out->propCount]))
				++out->propCount;
}

void props_build(const F3DSWorld *w, int sx, int sz, F3DSSector *out)
{
	build(w, sx, sz, out, true);
}

bool props_collider(const F3DSProp *p, F3DSCollider *out)
{
	float radius = 0.0f, height = 4.0f;
	uint8_t material = F3DS_MATTER_WALL;
	switch (p->kind) {
	case F3DS_PROP_PINE:
	case F3DS_PROP_SAKURA:
	case F3DS_PROP_OAK:
	case F3DS_PROP_MAPLE: radius = 0.32f * p->scale; material = F3DS_MATTER_WOOD; break;
	case F3DS_PROP_CEDAR: radius = 0.45f * p->scale; material = F3DS_MATTER_WOOD; break;
	case F3DS_PROP_PALM: radius = 0.28f * p->scale; material = F3DS_MATTER_WOOD; break;
	case F3DS_PROP_BAMBOO: radius = 0.45f * p->scale; material = F3DS_MATTER_WOOD; break;
	case F3DS_PROP_ROCK:
		/* Pebbles are driven over. */
		if (p->scale < 0.9f)
			return false;
		radius = 0.85f * p->scale;
		height = 1.2f * p->scale;
		material = F3DS_MATTER_STONE;
		break;
	case F3DS_PROP_CACTUS: radius = 0.35f * p->scale; height = 2.6f * p->scale; material = F3DS_MATTER_WOOD; break;
	case F3DS_PROP_HAY: radius = 0.75f * p->scale; height = 1.3f; material = F3DS_MATTER_WOOD; break;
	case F3DS_PROP_LAMP: radius = 0.18f; height = 7.0f; material = F3DS_MATTER_METAL; break;
	case F3DS_PROP_POLE: radius = 0.20f; height = 8.0f; material = F3DS_MATTER_METAL; break;
	case F3DS_PROP_SIGN: radius = 0.10f; height = 2.8f; material = F3DS_MATTER_METAL; break;
	case F3DS_PROP_VENDING: radius = 0.45f; height = 1.9f; material = F3DS_MATTER_METAL; break;
	case F3DS_PROP_CAR: break;
	case F3DS_PROP_GARAGE: break;
	case F3DS_PROP_STATION: break;
	default: return false;
	}
	out->shape = F3DS_COLLIDER_CIRCLE;
	out->material = material;
	out->x = p->x;
	out->z = p->z;
	out->hx = radius;
	out->hz = radius;
	out->yaw = 0.0f;
	out->y0 = p->y - 1.0f;
	out->y1 = p->y + height;
	if (p->kind == F3DS_PROP_VENDING) {
		out->shape = F3DS_COLLIDER_BOX;
		out->hx = 0.5f;
		out->hz = 0.4f;
		out->yaw = p->yaw;
		out->y0 = p->y;
		return true;
	}
	if (p->kind == F3DS_PROP_GARAGE) {
		out->shape = F3DS_COLLIDER_BOX;
		out->hx = GARAGE_HX;
		out->hz = GARAGE_HZ;
		out->yaw = p->yaw;
		out->y1 = p->y + GARAGE_HEIGHT;
		return true;
	}
	if (p->kind == F3DS_PROP_STATION) {
		out->shape = F3DS_COLLIDER_BOX;
		out->hx = STATION_HX;
		out->hz = STATION_HZ;
		out->yaw = p->yaw;
		out->y1 = p->y + STATION_HEIGHT;
		return true;
	}
	if (p->kind == F3DS_PROP_CAR) {
		const F3DSCarVisual *v = catalog_visual(p->variant);
		out->shape = F3DS_COLLIDER_BOX;
		out->hx = v->halfWidth;
		out->hz = v->halfLength;
		out->yaw = p->yaw;
		out->y1 = p->y + v->roofY;
	}
	return true;
}

void scenery_reset(F3DSScenery *s, const F3DSWorld *w, bool plants)
{
	s->world = w;
	s->plants = plants;
	s->clock = 0;
	s->builds = 0;
	for (int i = 0; i < SCENERY_CACHE; ++i) {
		s->used[i] = 0;
		s->sector[i].sx = s->sector[i].sz = -1;
	}
}

const F3DSSector *scenery_sector(F3DSScenery *s, int sx, int sz)
{
	int oldest = 0;
	for (int i = 0; i < SCENERY_CACHE; ++i) {
		if (s->used[i] && s->sector[i].sx == sx && s->sector[i].sz == sz) {
			s->used[i] = ++s->clock;
			return &s->sector[i];
		}
		if (s->used[i] < s->used[oldest])
			oldest = i;
	}
	build(s->world, sx, sz, &s->sector[oldest], s->plants);
	s->used[oldest] = ++s->clock;
	s->builds++;
	return &s->sector[oldest];
}

/* Whether an obstacle can reach the disc (x, z, radius); stores it if so. */
static int keep(const F3DSCollider *c, float x, float z, float radius, F3DSCollider *out, int n, int max)
{
	const float reach = radius + (c->shape == F3DS_COLLIDER_BOX ? c->hx + c->hz : c->hx);
	const float dx = c->x - x, dz = c->z - z;
	if (n < max && dx * dx + dz * dz < reach * reach)
		out[n++] = *c;
	return n;
}

/* Half the thickness of the walls of a tunnel: more than a car covers in one
 * simulation step, so that it is always pushed back inside. */
#define WALL_HALF 1.5f

/* The two walls of the tunnels around (x, z), as far as the retaining walls of
 * their cuttings. They stop below the hill: a car up there passes over. */
static int tunnel_walls(const F3DSWorld *w, float x, float z, float radius, F3DSCollider *out,
	int max)
{
	int n = 0;
	for (int i = 0; i < w->tunnelCount; ++i) {
		const F3DSTunnel *t = &w->tunnels[i];
		const F3DSPortal *a = &t->portal[0], *b = &t->portal[1];
		const float dx = x - a->x, dz = z - a->z;
		const float s = dx * a->fx + dz * a->fz;
		const float l = dz * a->fx - dx * a->fz;
		const float reach = radius + 6.0f;
		if (s < -PORTAL_REACH - reach || s > t->length + PORTAL_REACH + reach ||
		    fabsf(l) > a->half + 2.0f * WALL_HALF + reach)
			continue;
		for (int side = -1; side <= 1; side += 2) {
			/* Inside, then the cutting at each end where it is deep enough
			 * to need a wall. */
			const float from[3] = { 0.0f, -PORTAL_REACH, t->length };
			const float to[3] = { t->length, 0.0f, t->length + PORTAL_REACH };
			for (int k = 0; k < 3 && n < max; ++k) {
				const float lo = fmaxf(from[k], s - reach), hi = fminf(to[k], s + reach);
				if (hi - lo < 0.05f)
					continue;
				const float mid = (lo + hi) * 0.5f;
				const float y = lerpf(a->y, b->y, clampf(mid / t->length, 0.0f, 1.0f));
				if (k) {
					const float edge = side * (a->half + PORTAL_MARGIN);
					const float at = k == 1 ? -PORTAL_REACH * 0.3f :
						t->length + PORTAL_REACH * 0.3f;
					if (world_terrain_height(w, a->x + a->fx * at - a->fz * edge,
					    a->z + a->fz * at + a->fx * edge) < y + 0.7f)
						continue;
				}
				const float off = side * (a->half + WALL_HALF);
				out[n++] = (F3DSCollider){ a->x + a->fx * mid - a->fz * off,
					a->z + a->fz * mid + a->fx * off, WALL_HALF, (hi - lo) * 0.5f,
					atan2f(a->fx, a->fz), y - 2.0f, y + TUNNEL_WALL + 0.8f,
					F3DS_COLLIDER_BOX, F3DS_MATTER_WALL };
			}
		}
	}
	return n;
}

bool scenery_find_wreck(F3DSScenery *s, float x, float z, float radius, F3DSProp *out)
{
	const F3DSWorld *w = s->world;
	if (!w || !w->height || !w->wrecks)
		return false;
	const int i0 = (int)floorf((x - radius + w->half) / WORLD_SECTOR), i1 = (int)floorf((x + radius + w->half) / WORLD_SECTOR);
	const int j0 = (int)floorf((z - radius + w->half) / WORLD_SECTOR), j1 = (int)floorf((z + radius + w->half) / WORLD_SECTOR);
	for (int j = j0; j <= j1; ++j)
		for (int i = i0; i <= i1; ++i) {
			if (i < 0 || j < 0 || i >= w->sectors || j >= w->sectors)
				continue;
			const F3DSSector *sec = scenery_sector(s, i, j);
			for (int k = 0; k < sec->propCount; ++k) {
				const F3DSProp *p = &sec->props[k];
				if (p->kind != F3DS_PROP_CAR || !(p->flags & F3DS_PROP_WRECK))
					continue;
				if (hypotf(p->x - x, p->z - z) < radius) {
					*out = *p;
					return true;
				}
			}
		}
	return false;
}

bool props_cliff_cell(const F3DSWorld *w, float xa, float za, F3DSCliffCell *out)
{
	const uint32_t h = hash_2d(41u, (int)xa, (int)za);
	if (h % 5u > 2u)
		return false;
	const F3DSBiome bio = world_biome(w, xa + CLIFF_STEP * 0.5f, za + CLIFF_STEP * 0.5f);
	if (bio != F3DS_BIOME_ROCK && bio != F3DS_BIOME_HIGHLAND && bio != F3DS_BIOME_SNOW && bio != F3DS_BIOME_COAST &&
	    bio != F3DS_BIOME_VOLCANIC && bio != F3DS_BIOME_DESERT)
		return false;
	const float xb = xa + CLIFF_STEP, zb = za + CLIFF_STEP;
	const float y00 = world_height(w, xa, za), y10 = world_height(w, xb, za),
		y01 = world_height(w, xa, zb), y11 = world_height(w, xb, zb);
	const float gx = (y10 + y11 - y00 - y01) / (2.0f * CLIFF_STEP), gz = (y01 + y11 - y00 - y10) / (2.0f * CLIFF_STEP);
	if (hypotf(gx, gz) < 0.95f || fminf(fminf(y00, y10), fminf(y01, y11)) < 1.0f)
		return false;
	out->xa = xa; out->za = za;
	out->y[0] = y00; out->y[1] = y10; out->y[2] = y01; out->y[3] = y11;
	out->gx = gx; out->gz = gz; out->hash = h; out->biome = bio;
	return true;
}

/* A wall along the foot of each steep rock cell near (x, z): a car meets it before it climbs. */
static int cliff_walls(const F3DSWorld *w, float x, float z, float radius, F3DSCollider *out, int n, int max)
{
	const float half = WORLD_SECTOR * 0.5f, reach = radius + CLIFF_STEP;
	float seen[24][2];
	int seenCount = 0;
	for (float sz = z - reach; sz <= z + reach + 3.0f; sz += 6.0f)
		for (float sx = x - reach; sx <= x + reach + 3.0f; sx += 6.0f) {
			const int bi = (int)floorf((sx + w->half) / half), bj = (int)floorf((sz + w->half) / half);
			if (bi < 0 || bj < 0 || bi >= w->sectors * 2 || bj >= w->sectors * 2)
				continue;
			const float ox = (float)bi * half - w->half, oz = (float)bj * half - w->half;
			const int ci = (int)floorf((sx - ox) / CLIFF_STEP), cj = (int)floorf((sz - oz) / CLIFF_STEP);
			if (ci >= (int)(half / CLIFF_STEP) || cj >= (int)(half / CLIFF_STEP))
				continue;
			const float xa = ox + (float)ci * CLIFF_STEP, za = oz + (float)cj * CLIFF_STEP;
			bool dup = false;
			for (int k = 0; k < seenCount && !dup; ++k)
				dup = seen[k][0] == xa && seen[k][1] == za;
			if (dup || seenCount >= 24)
				continue;
			seen[seenCount][0] = xa;
			seen[seenCount][1] = za;
			++seenCount;
			F3DSCliffCell c;
			if (!props_cliff_cell(w, xa, za, &c))
				continue;
			const float len = hypotf(c.gx, c.gz);
			const float dx = -c.gx / len, dz = -c.gz / len; /* downhill */
			const float lo = fminf(fminf(c.y[0], c.y[1]), fminf(c.y[2], c.y[3])),
				hi = fmaxf(fmaxf(c.y[0], c.y[1]), fmaxf(c.y[2], c.y[3]));
			const F3DSCollider o = { xa + CLIFF_STEP * 0.5f + dx * CLIFF_STEP * 0.38f,
				za + CLIFF_STEP * 0.5f + dz * CLIFF_STEP * 0.38f, CLIFF_STEP * 0.5f + 0.5f, 0.9f,
				atan2f(dx, dz), lo - 2.0f, hi + 2.0f, F3DS_COLLIDER_BOX, F3DS_MATTER_WALL };
			n = keep(&o, x, z, radius, out, n, max);
		}
	return n;
}

int scenery_colliders(F3DSScenery *s, float x, float z, float radius, F3DSCollider *out, int max)
{
	const F3DSWorld *w = s->world;
	if (!w || !w->height)
		return 0;
	int n = tunnel_walls(w, x, z, radius, out, max);
	n = cliff_walls(w, x, z, radius, out, n, max);
	const int cx = (int)floorf((x + w->half) / WORLD_SECTOR);
	const int cz = (int)floorf((z + w->half) / WORLD_SECTOR);
	/* Buildings are few: look at every neighbouring sector. */
	for (int j = cz - 1; j <= cz + 1; ++j)
		for (int i = cx - 1; i <= cx + 1; ++i) {
			if (i < 0 || j < 0 || i >= w->sectors || j >= w->sectors)
				continue;
			const int c = j * w->sectors + i;
			for (int k = w->sectorBuildings[c]; k < w->sectorBuildings[c + 1]; ++k) {
				const F3DSBuilding *b = &w->buildings[k];
				F3DSCollider o = { b->x, b->z, b->hx, b->hz, b->yaw, b->y - 2.0f,
					b->y + b->height + 3.0f, F3DS_COLLIDER_BOX, F3DS_MATTER_WALL };
				if (b->kind == F3DS_BUILD_TANK || b->kind == F3DS_BUILD_CHIMNEY ||
				    b->kind == F3DS_BUILD_LIGHTHOUSE)
					o.shape = F3DS_COLLIDER_CIRCLE;
				if (b->kind == F3DS_BUILD_TANK)
					o.material = F3DS_MATTER_METAL;
				if (b->kind != F3DS_BUILD_TORII) {
					n = keep(&o, x, z, radius, out, n, max);
					continue;
				}
				for (int side = -1; side <= 1; side += 2) {
					F3DSCollider pillar = o;
					pillar.shape = F3DS_COLLIDER_CIRCLE;
					pillar.material = F3DS_MATTER_WOOD;   /* the torii is timber */
					pillar.x = b->x + side * b->hx * cosf(b->yaw);
					pillar.z = b->z - side * b->hx * sinf(b->yaw);
					pillar.hx = pillar.hz = 0.35f;
					n = keep(&pillar, x, z, radius, out, n, max);
				}
			}
		}
	/* The sides and the high end of a ramp are walls. */
	for (int i = 0; i < w->rampCount; ++i) {
		const F3DSRamp *r = &w->ramps[i];
		if (fabsf(x - r->x) > radius + r->length + 2.0f || fabsf(z - r->z) > radius + r->length + 2.0f)
			continue;
		const float s = sinf(r->yaw), c = cosf(r->yaw), half = r->width * 0.5f;
		for (int k = 1; k < 4; ++k) {
			const float along = (k + 0.5f) * r->length / 4.0f;
			const float top = r->height * (float)k / 4.0f - 0.1f;
			for (int side = -1; side <= 1; side += 2) {
				const F3DSCollider o = { r->x + s * along + c * half * side,
					r->z + c * along - s * half * side, 0.08f, r->length / 8.0f, r->yaw,
					r->y - 1.0f, r->y + top, F3DS_COLLIDER_BOX, F3DS_MATTER_WALL };
				n = keep(&o, x, z, radius, out, n, max);
			}
		}
		const F3DSCollider end = { r->x + s * (r->length + 0.05f), r->z + c * (r->length + 0.05f),
			half, 0.08f, r->yaw, r->y - 1.0f, r->y + r->height - 0.75f, F3DS_COLLIDER_BOX, F3DS_MATTER_WALL };
		n = keep(&end, x, z, radius, out, n, max);
	}
	/* Trees and rocks, straight from the grid. */
	const float around = radius + 1.5f;
	const int gi0 = (int)floorf((x - around + w->half) / PLANT_STEP);
	const int gi1 = (int)floorf((x + around + w->half) / PLANT_STEP);
	const int gj0 = (int)floorf((z - around + w->half) / PLANT_STEP);
	const int gj1 = (int)floorf((z + around + w->half) / PLANT_STEP);
	for (int j = gj0; j <= gj1; ++j)
		for (int i = gi0; i <= gi1; ++i) {
			float px, pz;
			plant_spot(w, i, j, &px, &pz);
			/* Nothing out of reach needs to be grown. */
			if (fabsf(px - x) > around || fabsf(pz - z) > around)
				continue;
			F3DSProp p;
			F3DSCollider o;
			if (props_plant(w, i, j, &p) && props_collider(&p, &o))
				n = keep(&o, x, z, radius, out, n, max);
		}
	/* Props and rails belong to the sector their position starts in; rails and
	 * parked cars reach a few metres beyond it. */
	const float edge = radius + 9.0f;
	const int i0 = (int)floorf((x - edge + w->half) / WORLD_SECTOR);
	const int i1 = (int)floorf((x + edge + w->half) / WORLD_SECTOR);
	const int j0 = (int)floorf((z - edge + w->half) / WORLD_SECTOR);
	const int j1 = (int)floorf((z + edge + w->half) / WORLD_SECTOR);
	for (int j = j0; j <= j1; ++j)
		for (int i = i0; i <= i1; ++i) {
			if (i < 0 || j < 0 || i >= w->sectors || j >= w->sectors)
				continue;
			const F3DSSector *sector = scenery_sector(s, i, j);
			for (int k = 0; k < sector->propCount; ++k) {
				const F3DSProp *p = &sector->props[k];
				F3DSCollider o;
				if (!(p->flags & F3DS_PROP_PLANT) &&
				    fabsf(p->x - x) < radius + 4.0f && fabsf(p->z - z) < radius + 4.0f &&
				    props_collider(p, &o))
					n = keep(&o, x, z, radius, out, n, max);
			}
			for (int k = 0; k < sector->railCount; ++k) {
				const F3DSRail *q = &sector->rails[k];
				const float dx = q->bx - q->ax, dz = q->bz - q->az;
				const bool wall = q->kind == F3DS_RAIL_WALL;
				const F3DSCollider o = { (q->ax + q->bx) * 0.5f, (q->az + q->bz) * 0.5f, wall ? 0.28f : 0.15f,
					hypotf(dx, dz) * 0.5f + 0.1f, atan2f(dx, dz), fminf(q->ay, q->by) - 1.0f,
					fmaxf(q->ay, q->by) + (wall ? 0.9f : 1.1f), F3DS_COLLIDER_BOX,
					wall ? F3DS_MATTER_STONE : F3DS_MATTER_METAL };
				n = keep(&o, x, z, radius, out, n, max);
			}
		}
	return n;
}
