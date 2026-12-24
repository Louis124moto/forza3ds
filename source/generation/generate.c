/* The island pipeline: relief, water, coast, sites, roads, earthworks,
 * buildings, biomes. Each stage draws from its own sub-seed. */
#include "gen.h"
#include <string.h>

float gen_height_at(const F3DSGen *g, float x, float z)
{
	const int n = g->w->n;
	const float fx = clampf((x + g->w->half) / g->w->cell, 0.0f, n - 1.001f);
	const float fz = clampf((z + g->w->half) / g->w->cell, 0.0f, n - 1.001f);
	const int i = (int)fx, j = (int)fz;
	const float u = fx - i, v = fz - j;
	const float *h = &g->h[j * n + i];
	return lerpf(lerpf(h[0], h[1], u), lerpf(h[n], h[n + 1], u), v);
}

int gen_bindex(const F3DSGen *g, float x, float z)
{
	const int bn = g->w->bn;
	const int i = gen_clampi((int)((x + g->w->half) / g->w->biomeCell + 0.5f), 0, bn - 1);
	const int j = gen_clampi((int)((z + g->w->half) / g->w->biomeCell + 0.5f), 0, bn - 1);
	return j * bn + i;
}

void world_set_size(F3DSWorld *w, int km)
{
	km = gen_clampi(km, WORLD_KM_MIN, WORLD_KM_MAX);
	w->km = km;
	w->size = (float)km * WORLD_KM;
	w->half = w->size * 0.5f;
	w->sectors = km * 4;
	/* The grid spacing grows with the island past 12 km, so that memory and time
	 * stay those of a 12 km one. */
	w->stride = km <= WORLD_STRIDE_KM ? 1 : km <= 2 * WORLD_STRIDE_KM ? 2 : 4; /* powers of two divide a sector */
	w->cell = WORLD_CELL * (float)w->stride;
	w->biomeCell = WORLD_BIOME_CELL * (float)w->stride;
	w->n = (int)(w->size / w->cell) + 1;
	w->bn = (int)(w->size / w->biomeCell) + 1;
	w->roadCells = (int)(w->size / WORLD_ROAD_CELL);
	w->scale = (float)km / WORLD_KM_DEFAULT;
	/* Mountains shrink and grow less than the distances do. */
	w->relief = clampf(powf(w->scale, 0.65f), 0.42f, 1.25f);
	const float area = w->scale * w->scale;
	w->sampleMax = gen_clampi((int)(26000.0f * area), 9000, WORLD_ROAD_SAMPLE_LIMIT);
	w->buildingMax = gen_clampi((int)(1500.0f * area), 600, WORLD_BUILDING_LIMIT);
}

void world_free(F3DSWorld *w)
{
	free(w->height);
	free(w->biome);
	free(w->water);
	free(w->samples);
	free(w->cellStart);
	free(w->cellItems);
	free(w->buildings);
	free(w->junctions);
	memset(w, 0, sizeof(*w));
}

size_t world_memory(const F3DSWorld *w)
{
	if (!w->height)
		return 0;
	return sizeof(int16_t) * (size_t)w->n * w->n +
		(sizeof(uint8_t) + sizeof(int16_t)) * (size_t)w->bn * w->bn +
		sizeof(F3DSRoadSample) * (size_t)w->sampleMax +
		sizeof(uint32_t) * ((size_t)w->roadCells * w->roadCells + 1) +
		sizeof(uint16_t) * (size_t)w->itemCount +
		sizeof(F3DSJunction) * (size_t)w->junctionCount +
		sizeof(F3DSBuilding) * (size_t)w->buildingMax;
}

/* FNV-1a. */
static uint32_t mix(uint32_t h, const void *data, size_t n)
{
	const uint8_t *p = data;
	for (size_t i = 0; i < n; ++i)
		h = (h ^ p[i]) * 16777619u;
	return h;
}

uint32_t world_checksum(const F3DSWorld *w)
{
	if (!w->height)
		return 0;
	uint32_t h = 2166136261u;
	h = mix(h, w->height, sizeof(int16_t) * (size_t)w->n * w->n);
	h = mix(h, w->water, sizeof(int16_t) * (size_t)w->bn * w->bn);
	h = mix(h, w->biome, (size_t)w->bn * w->bn);
	h = mix(h, w->junctions, sizeof(F3DSJunction) * (size_t)w->junctionCount);
	h = mix(h, w->samples, sizeof(F3DSRoadSample) * (size_t)w->sampleCount);
	h = mix(h, w->buildings, sizeof(F3DSBuilding) * (size_t)w->buildingCount);
	h = mix(h, w->ramps, sizeof(F3DSRamp) * (size_t)w->rampCount);
	h = mix(h, w->tunnels, sizeof(F3DSTunnel) * (size_t)w->tunnelCount);
	for (int i = 0; i < w->siteCount; ++i) {
		h = mix(h, &w->sites[i].x, sizeof(float) * 4);
		h = mix(h, w->sites[i].name, sizeof(w->sites[i].name));
	}
	return h;
}

/* Where the car is dropped when travelling to each site. */
static void arrival_points(F3DSWorld *w)
{
	for (int i = 0; i < w->siteCount; ++i) {
		F3DSSite *s = &w->sites[i];
		float best = 1e30f;
		int sample = 0;
		for (int k = 1; k + 2 < w->sampleCount; ++k) {
			const F3DSRoadSample *p = &w->samples[k];
			if ((p->flags & (F3DS_SAMPLE_LAST | F3DS_SAMPLE_BRIDGE | F3DS_SAMPLE_JUNCTION |
			    F3DS_SAMPLE_TUNNEL)) || (p[1].flags & F3DS_SAMPLE_LAST) ||
			    /* Not in the mouth of a tunnel either. */
			    world_portal_at(w, p->x, p->z, 4.0f, NULL, NULL) >= 0)
				continue;
			const float dx = p->x - s->x, dz = p->z - s->z;
			float d = dx * dx + dz * dz;
			/* Prefer a wide road when it is about as close. */
			if (p->type == F3DS_ROAD_HIDDEN || p->type == F3DS_ROAD_DIRT)
				d = d * 3.0f + 900.0f;
			if (d < best) {
				best = d;
				sample = k;
			}
		}
		const F3DSRoadSample *p = &w->samples[sample];
		s->roadX = (p[0].x + p[1].x) * 0.5f;
		s->roadZ = (p[0].z + p[1].z) * 0.5f;
		s->roadYaw = atan2f(p[1].x - p[0].x, p[1].z - p[0].z);
		/* Face the destination. */
		if (sinf(s->roadYaw) * (s->x - s->roadX) + cosf(s->roadYaw) * (s->z - s->roadZ) < 0.0f)
			s->roadYaw = wrap_angle(s->roadYaw + F3DS_PI);
	}
}

static void make_gen(F3DSGen *g, F3DSWorld *w, uint32_t seed, F3DSProgress progress, void *user)
{
	memset(g, 0, sizeof(*g));
	g->w = w;
	g->relief = hash_seed(seed, GEN_SEED_RELIEF);
	g->biome = hash_seed(seed, GEN_SEED_BIOME);
	g->roads = hash_seed(seed, GEN_SEED_ROADS);
	g->cities = hash_seed(seed, GEN_SEED_CITIES);
	g->buildings = hash_seed(seed, GEN_SEED_BUILDINGS);
	g->progress = progress;
	g->user = user;
	g->scale = w->scale;
	g->relief_scale = w->relief;
}

bool world_generate(F3DSWorld *w, uint32_t seed, uint32_t detail, int km, F3DSProgress progress,
	void *user)
{
	memset(w, 0, sizeof(*w));
	w->seed = seed;
	w->detail = detail;
	w->version = WORLD_GEN_VERSION;
	w->vegetation = 100;
	world_set_size(w, km);

	F3DSGen g;
	make_gen(&g, w, seed, progress, user);
	const size_t nh = (size_t)w->n * w->n, nb = (size_t)w->bn * w->bn;

	/* Long-lived buffers first, so that the scratch memory freed at the end
	 * stays in one piece. The heights are made in place at the end. */
	w->biome = malloc(nb);
	w->water = malloc(sizeof(int16_t) * nb);
	w->samples = malloc(sizeof(F3DSRoadSample) * (size_t)w->sampleMax);
	w->buildings = malloc(sizeof(F3DSBuilding) * (size_t)w->buildingMax);
	g.h = malloc(sizeof(float) * nh);
	g.coast = malloc(sizeof(float) * nb);
	g.wlevel = malloc(sizeof(float) * nb);
	g.wet = malloc(nb);
	bool ok = w->biome && w->water && w->samples && w->buildings &&
		g.h && g.coast && g.wlevel && g.wet;

	gen_report(&g, 0, "Contour de l'île");
	ok = ok && gen_relief(&g);
	if (ok) gen_report(&g, 40, "Rivières et lacs");
	ok = ok && gen_water(&g) && gen_coast(&g);
	if (ok) gen_report(&g, 46, "Villes et villages");
	ok = ok && gen_sites(&g);
	if (ok) gen_report(&g, 50, "Route principale");
	ok = ok && gen_roads(&g) && w->sampleCount > 2;
	if (ok) gen_report(&g, 76, "Terrassement des routes");
	ok = ok && gen_road_index(&g) && gen_carve_roads(&g);
	if (ok) gen_report(&g, 84, "Bâtiments");
	ok = ok && gen_buildings(&g);
	if (ok) gen_report(&g, 92, "Forêts et paysages");
	ok = ok && gen_biomes(&g);
	if (ok) {
		/* The 16 bit heights fill the first half of the float grid, which
		 * is then given back. */
		unsigned char *bytes = (unsigned char *)g.h;
		for (size_t i = 0; i < nh; ++i) {
			float metres;
			memcpy(&metres, bytes + i * sizeof(float), sizeof(float));
			const int16_t unit = (int16_t)lroundf(clampf(metres, -1000.0f, 1000.0f) /
				WORLD_HEIGHT_UNIT);
			memcpy(bytes + i * sizeof(int16_t), &unit, sizeof(int16_t));
		}
		int16_t *shrunk = realloc(g.h, sizeof(int16_t) * nh);
		w->height = shrunk ? shrunk : (int16_t *)bytes;
		g.h = NULL;
		gen_portals(w);
		/* Only needed while generating: free them before the rest. */
		arrival_points(w);
		gen_ramps(&g);
		const F3DSSite *start = &w->sites[0];
		w->spawnX = start->roadX;
		w->spawnZ = start->roadZ;
		w->spawnYaw = start->roadYaw;
	}
	free(g.h);
	free(g.coast);
	free(g.wlevel);
	free(g.wet);
	if (!ok) {
		world_free(w);
		return false;
	}
	gen_report(&g, 100, "Prêt");
	return true;
}
