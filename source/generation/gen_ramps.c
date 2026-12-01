/* Jump ramps on long straight stretches of country roads. A ramp takes one
 * side of the road only, so it is always possible to drive past it. */
#include "gen.h"

#define SEGMENTS_BEFORE 3
#define SEGMENTS_AFTER 8   /* room to land */
#define RAMP_SPACING 380.0f

static bool settled(F3DSBiome b)
{
	return b == F3DS_BIOME_CITY || b == F3DS_BIOME_VILLAGE || b == F3DS_BIOME_INDUSTRY;
}

/* Whether the road runs straight and level around sample k. */
static bool straight(const F3DSWorld *w, int k)
{
	if (k < SEGMENTS_BEFORE || k + SEGMENTS_AFTER + 1 >= w->sampleCount)
		return false;
	const F3DSRoadSample *p = &w->samples[k];
	const float yaw = atan2f(p[1].x - p[0].x, p[1].z - p[0].z);
	for (int i = -SEGMENTS_BEFORE; i < SEGMENTS_AFTER; ++i) {
		const F3DSRoadSample *a = &p[i], *b = a + 1;
		if ((a->flags & (F3DS_SAMPLE_LAST | F3DS_SAMPLE_BRIDGE | F3DS_SAMPLE_JUNCTION |
		    F3DS_SAMPLE_TUNNEL)) || (b->flags & (F3DS_SAMPLE_BRIDGE | F3DS_SAMPLE_JUNCTION |
		    F3DS_SAMPLE_TUNNEL)) || world_portal_at(w, a->x, a->z, 20.0f, NULL, NULL) >= 0 ||
		    a->type != p->type)
			return false;
		const float len = hypotf(b->x - a->x, b->z - a->z);
		if (len < 4.0f || fabsf(wrap_angle(atan2f(b->x - a->x, b->z - a->z) - yaw)) > 0.13f ||
		    fabsf(b->y - a->y) > 0.055f * len || settled(world_biome(w, a->x, a->z)) ||
		    a->y < 1.5f)
			return false;
	}
	return true;
}

/* No other road may share the ramp or its landing. */
static bool alone(const F3DSWorld *w, int k)
{
	const F3DSRoadSample *p = &w->samples[k];
	for (int i = 0; i < w->sampleCount; ++i) {
		if (i >= k - SEGMENTS_BEFORE - 2 && i <= k + SEGMENTS_AFTER + 2)
			continue;
		const float dx = w->samples[i].x - p[2].x, dz = w->samples[i].z - p[2].z;
		if (dx * dx + dz * dz < 40.0f * 40.0f)
			return false;
	}
	return true;
}

void gen_ramps(F3DSGen *g)
{
	F3DSWorld *w = g->w;
	F3DSRng rng = rng_make(hash_seed(g->roads, 0x4A4D50u));
	w->rampCount = 0;
	if (w->sampleCount < 32)
		return;
	/* Random probes keep the ramps spread over the whole network. */
	for (int attempt = 0; attempt < 12000 && w->rampCount < WORLD_RAMP_MAX; ++attempt) {
		const int k = rng_int(&rng, w->sampleCount - 16);
		const float side = rng_float(&rng) < 0.5f ? -1.0f : 1.0f;
		const bool reverse = rng_float(&rng) < 0.5f;
		const F3DSRoadSample *p = &w->samples[k];
		/* Dirt tracks first, then secondary roads. */
		if (p->type != F3DS_ROAD_DIRT && !(attempt > 3000 && p->type == F3DS_ROAD_SECONDARY) &&
		    !(attempt > 8000 && p->type == F3DS_ROAD_MAIN))
			continue;
		bool close = false;
		for (int i = 0; i < w->rampCount; ++i)
			close |= hypotf(w->ramps[i].x - p->x, w->ramps[i].z - p->z) < RAMP_SPACING;
		for (int i = 0; i < w->siteCount; ++i)
			close |= hypotf(w->sites[i].roadX - p->x, w->sites[i].roadZ - p->z) < 90.0f;
		if (close || !straight(w, k) || !alone(w, k))
			continue;
		F3DSRamp *r = &w->ramps[w->rampCount];
		const float half = road_half_width(p->type);
		float yaw = atan2f(p[1].x - p[0].x, p[1].z - p[0].z);
		r->width = 2.8f;
		r->length = 8.0f;
		r->height = 1.15f;
		const float off = side * (half - r->width * 0.5f - 0.1f);
		float x = p->x + cosf(yaw) * off, z = p->z - sinf(yaw) * off;
		if (reverse) {
			/* Jump the other way: start at the far end. */
			x += sinf(yaw) * r->length;
			z += cosf(yaw) * r->length;
			yaw = wrap_angle(yaw + F3DS_PI);
		}
		r->x = x;
		r->z = z;
		r->yaw = yaw;
		r->y = world_height(w, x, z);
		w->rampCount++;
	}
}
