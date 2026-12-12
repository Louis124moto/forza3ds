#include "region.h"
#include <stdio.h>
#include <string.h>

static uint32_t hash2(uint32_t a, uint32_t b)
{
	uint32_t h = a * 0x9E3779B1u ^ (b + 0x7F4A7C15u) * 0x85EBCA6Bu;
	h ^= h >> 15;
	h *= 0xC2B2AE35u;
	h ^= h >> 13;
	return h;
}

static float unit(uint32_t h) { return (float)(h & 0xffffu) / 65535.0f; }

const char *region_kind_name(int kind)
{
	static const char *names[REGION_KINDS] = { "Alpes", "Côte", "Campagne", "Forêts", "Métropole" };
	return (unsigned)kind < REGION_KINDS ? names[kind] : "?";
}

/* Which kind of region a biome speaks for, -1 for none. */
static int kind_of(F3DSBiome b)
{
	switch (b) {
	case F3DS_BIOME_HIGHLAND: case F3DS_BIOME_ROCK: case F3DS_BIOME_SNOW: return REGION_ALPS;
	case F3DS_BIOME_BEACH: case F3DS_BIOME_COAST: return REGION_COAST;
	case F3DS_BIOME_PLAIN: case F3DS_BIOME_FARM: case F3DS_BIOME_VILLAGE: return REGION_COUNTRY;
	case F3DS_BIOME_FOREST: case F3DS_BIOME_BAMBOO: return REGION_FOREST;
	case F3DS_BIOME_CITY: case F3DS_BIOME_INDUSTRY: return REGION_METRO;
	default: return -1;
	}
}

/* What a place is mostly made of, from a ring of samples around it. */
static int dominant(const F3DSWorld *w, float cx, float cz, float radius)
{
	float score[REGION_KINDS] = { 0 };
	for (int ring = 0; ring < 3; ++ring) {
		const float rr = radius * (float)ring / 2.0f;
		const int n = ring == 0 ? 1 : 12 * ring;
		for (int i = 0; i < n; ++i) {
			const float a = 6.2831853f * (float)i / (float)n;
			const int k = kind_of(world_biome(w, cx + cosf(a) * rr, cz + sinf(a) * rr));
			if (k >= 0)
				score[k] += (ring == 0 ? 6.0f : 1.0f) * (k == REGION_METRO ? 2.5f : 1.0f);
		}
	}
	int best = REGION_COUNTRY;
	float top = 0.0f;
	for (int k = 0; k < REGION_KINDS; ++k)
		if (score[k] > top) {
			top = score[k];
			best = k;
		}
	return best;
}

static bool land(const F3DSWorld *w, float x, float z)
{
	if (fabsf(x) > w->half * 0.97f || fabsf(z) > w->half * 0.97f)
		return false;
	return world_biome(w, x, z) != F3DS_BIOME_OCEAN;
}

static void name_region(F3DSRegions *r, const F3DSWorld *w, int i)
{
	F3DSRegion *g = &r->region[i];
	int near = -1;
	float best = 1e30f;
	for (int s = 0; s < w->siteCount; ++s) {
		const float d = hypotf(w->sites[s].x - g->x, w->sites[s].z - g->z);
		if (d < best) {
			best = d;
			near = s;
		}
	}
	const char *prefix = g->kind == REGION_COAST && near >= 0 && w->sites[near].kind == F3DS_SITE_HARBOUR ? "Port" :
		region_kind_name(g->kind);
	const char *site = near >= 0 ? w->sites[near].name : "l'île";
	int tries = 0;
	for (;;) {
		snprintf(g->name, sizeof(g->name), "%s de %.20s%s", prefix, site, tries ? " II" : "");
		bool clash = false;
		for (int j = 0; j < i; ++j)
			clash |= strcmp(r->region[j].name, g->name) == 0;
		if (!clash || ++tries > 1)
			break;
	}
}

int regions_build(F3DSRegions *r, const F3DSWorld *w)
{
	memset(r, 0, sizeof(*r));
	if (!w->biome || w->size <= 0.0f)
		return 0;
	const float spacing = REGION_MIN_SPACING * fmaxf(w->scale, 0.5f);
	const int cells = (int)ceilf(w->size / spacing);
	/* One centre per cell, shaken about; only on land. */
	for (int cz = 0; cz < cells && r->count < REGION_MAX; ++cz)
		for (int cx = 0; cx < cells && r->count < REGION_MAX; ++cx) {
			const uint32_t h = hash2(w->seed ^ 0x5eb1011u, (uint32_t)(cz * 64 + cx));
			const float x = -w->half + ((float)cx + 0.2f + 0.6f * unit(h)) * w->size / (float)cells;
			const float z = -w->half + ((float)cz + 0.2f + 0.6f * unit(h >> 16)) * w->size / (float)cells;
			if (!land(w, x, z))
				continue;
			F3DSRegion *g = &r->region[r->count];
			g->x = x;
			g->z = z;
			g->kind = dominant(w, x, z, spacing * 0.45f);
			++r->count;
		}
	if (r->count == 0) {
		/* A tiny or odd island: one region at the spawn. */
		r->region[0].x = w->spawnX;
		r->region[0].z = w->spawnZ;
		r->region[0].kind = dominant(w, w->spawnX, w->spawnZ, spacing * 0.45f);
		r->count = 1;
	}
	for (int i = 0; i < r->count; ++i)
		name_region(r, w, i);
	return r->count;
}

int region_at(const F3DSRegions *r, float x, float z)
{
	return region_mix(r, x, z).a;
}

F3DSRegionMix region_mix(const F3DSRegions *r, float x, float z)
{
	F3DSRegionMix m = { -1, -1, 0.0f };
	float d1 = 1e30f, d2 = 1e30f;
	for (int i = 0; i < r->count; ++i) {
		const float d = hypotf(x - r->region[i].x, z - r->region[i].z);
		if (d < d1) {
			d2 = d1;
			m.b = m.a;
			d1 = d;
			m.a = i;
		} else if (d < d2) {
			d2 = d;
			m.b = i;
		}
	}
	if (m.b >= 0) {
		/* Over the last 300 m before the border the second region fades in. */
		const float edge = (d2 - d1) * 0.5f;
		m.t = clampf(0.5f - edge / 600.0f, 0.0f, 0.5f);
	}
	return m;
}

F3DSRegionStyle region_kind_style(int kind)
{
	F3DSRegionStyle s = { { 1, 1, 1 }, { 1, 1, 1 }, { 1, 1, 1 }, 1.0f, { 0, 0, 0 }, 1.0f };
	switch (kind) {
	case REGION_ALPS:      /* cool, dark cedars; stone and dark timber; mountain mist */
		s = (F3DSRegionStyle){ { 0.80f, 0.96f, 0.98f }, { 0.82f, 0.80f, 0.78f }, { 0.62f, 0.58f, 0.56f },
			1.15f, { 0.02f, 0.03f, 0.05f }, 0.82f };
		break;
	case REGION_COAST:     /* bright salt air; white plaster, blue-grey tiles; sparse trees */
		s = (F3DSRegionStyle){ { 1.08f, 1.06f, 0.92f }, { 1.08f, 1.08f, 1.06f }, { 0.78f, 0.92f, 1.14f },
			0.55f, { 0.04f, 0.03f, 0.0f }, 1.15f };
		break;
	case REGION_COUNTRY:   /* lush yellow-green; warm timber, grey kawara roofs; open fields */
		s = (F3DSRegionStyle){ { 1.06f, 1.12f, 0.80f }, { 0.96f, 0.90f, 0.80f }, { 0.74f, 0.74f, 0.80f },
			0.55f, { 0.02f, 0.02f, 0.0f }, 1.0f };
		break;
	case REGION_FOREST:    /* deep green, dense, a little damp haze */
		s = (F3DSRegionStyle){ { 0.82f, 1.02f, 0.86f }, { 0.92f, 0.90f, 0.86f }, { 0.80f, 0.74f, 0.66f },
			1.30f, { 0.0f, 0.02f, 0.02f }, 0.92f };
		break;
	case REGION_METRO:     /* dull greens, brighter walls, smog */
		s = (F3DSRegionStyle){ { 0.92f, 0.94f, 0.92f }, { 1.04f, 1.04f, 1.06f }, { 0.90f, 0.90f, 0.94f },
			0.50f, { 0.04f, 0.04f, 0.04f }, 0.85f };
		break;
	}
	return s;
}

F3DSRegionStyle region_style(const F3DSRegions *r, float x, float z)
{
	if (!r || r->count <= 0)
		return region_kind_style(-1);
	const F3DSRegionMix m = region_mix(r, x, z);
	const F3DSRegionStyle a = region_kind_style(r->region[m.a].kind);
	if (m.b < 0 || m.t <= 0.0f)
		return a;
	const F3DSRegionStyle b = region_kind_style(r->region[m.b].kind);
	F3DSRegionStyle o;
	for (int i = 0; i < 3; ++i) {
		o.foliage[i] = lerpf(a.foliage[i], b.foliage[i], m.t);
		o.wall[i] = lerpf(a.wall[i], b.wall[i], m.t);
		o.roof[i] = lerpf(a.roof[i], b.roof[i], m.t);
		o.haze[i] = lerpf(a.haze[i], b.haze[i], m.t);
	}
	o.trees = lerpf(a.trees, b.trees, m.t);
	o.visibility = lerpf(a.visibility, b.visibility, m.t);
	return o;
}
