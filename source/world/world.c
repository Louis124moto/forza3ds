/* Queries on a generated island: ground, roads, surfaces, water, biomes. */
#include "world.h"

#define SHOULDER 2.5f

float world_terrain_height(const F3DSWorld *w, float x, float z)
{
	const int n = w->n;
	const float fx = clampf((x + w->half) / w->cell, 0.0f, n - 1.001f);
	const float fz = clampf((z + w->half) / w->cell, 0.0f, n - 1.001f);
	const int i = (int)fx, j = (int)fz;
	const float u = fx - i, v = fz - j;
	const int16_t *p = &w->height[j * n + i];
	const float h00 = p[0], h11 = p[n + 1];
	/* Each cell is two triangles split along the (0,0)-(1,1) diagonal. */
	const float h = u > v ? h00 + (p[1] - h00) * u + (h11 - p[1]) * v
		: h00 + (h11 - p[n]) * u + (p[n] - h00) * v;
	return h * WORLD_HEIGHT_UNIT;
}

#define JUNCTION_MARGIN 1.2f

static int road_cell(const F3DSWorld *w, float v)
{
	const int i = (int)((v + w->half) / WORLD_ROAD_CELL);
	return i < 0 ? 0 : i >= w->roadCells ? w->roadCells - 1 : i;
}

static void project(const F3DSWorld *w, int s, float x, float z, F3DSRoadHit *hit)
{
	const F3DSRoadSample *a = &w->samples[s], *b = a + 1;
	const float dx = b->x - a->x, dz = b->z - a->z;
	const float len2 = dx * dx + dz * dz;
	const float u = len2 > 0.0f ?
		clampf(((x - a->x) * dx + (z - a->z) * dz) / len2, 0.0f, 1.0f) : 0.0f;
	hit->sample = s;
	hit->t = u;
	hit->x = a->x + dx * u;
	hit->z = a->z + dz * u;
	hit->y = lerpf(a->y, b->y, u);
	/* The patch of a junction reaches a little past its arms. */
	hit->half = road_half_width(a->type) + (a->flags & F3DS_SAMPLE_JUNCTION ? JUNCTION_MARGIN : 0.0f);
	hit->distance = sqrtf((x - hit->x) * (x - hit->x) + (z - hit->z) * (z - hit->z));
}

/* A tunnel segment only exists for someone under its vault. */
static bool hidden(const F3DSWorld *w, const F3DSRoadHit *h, float refY)
{
	return (w->samples[h->sample].flags & F3DS_SAMPLE_TUNNEL) && refY >= h->y + TUNNEL_ABOVE;
}

/* No height at all: on top of everything. */
#define SKY 1e9f

bool world_road_nearest(const F3DSWorld *w, float x, float z, float reach, F3DSRoadHit *hit)
{
	return world_road_nearest_at(w, x, z, reach, SKY, hit);
}

bool world_road_nearest_at(const F3DSWorld *w, float x, float z, float reach, float refY,
	F3DSRoadHit *hit)
{
	const int c = road_cell(w, z) * w->roadCells + road_cell(w, x);
	float best = reach;
	bool found = false;
	for (uint32_t k = w->cellStart[c]; k < w->cellStart[c + 1]; ++k) {
		F3DSRoadHit h;
		project(w, w->cellItems[k], x, z, &h);
		if (h.distance <= best && !hidden(w, &h, refY)) {
			best = h.distance;
			*hit = h;
			found = true;
		}
	}
	return found;
}

bool world_road_search(const F3DSWorld *w, float x, float z, F3DSRoadHit *hit)
{
	float best = 1e30f;
	bool found = false;
	for (int s = 0; s + 1 < w->sampleCount; ++s) {
		if (w->samples[s].flags & F3DS_SAMPLE_LAST)
			continue;
		F3DSRoadHit h;
		project(w, s, x, z, &h);
		if (h.distance < best) {
			best = h.distance;
			*hit = h;
			found = true;
		}
	}
	return found;
}

int world_tunnel_at(const F3DSWorld *w, float x, float z, float refY, float *along,
	float *across)
{
	for (int i = 0; i < w->tunnelCount; ++i) {
		const F3DSTunnel *t = &w->tunnels[i];
		const F3DSPortal *a = &t->portal[0], *b = &t->portal[1];
		const float dx = x - a->x, dz = z - a->z;
		const float s = dx * a->fx + dz * a->fz;
		const float l = dz * a->fx - dx * a->fz;
		if (s < 0.0f || s > t->length || fabsf(l) > a->half + 0.8f)
			continue;
		/* The floor follows the road samples, one segment after the other. */
		const float y = lerpf(a->y, b->y, s / t->length);
		if (refY >= y + TUNNEL_ABOVE)
			continue;
		if (along)
			*along = s;
		if (across)
			*across = l;
		return i;
	}
	return -1;
}

void world_tunnel_clamp(const F3DSWorld *w, float refY, float margin, FVec3 *p)
{
	for (int i = 0; i < w->tunnelCount; ++i) {
		const F3DSTunnel *t = &w->tunnels[i];
		const F3DSPortal *a = &t->portal[0], *b = &t->portal[1];
		const float dx = p->x - a->x, dz = p->z - a->z;
		const float s = dx * a->fx + dz * a->fz;
		const float l = dz * a->fx - dx * a->fz;
		if (s < -PORTAL_REACH || s > t->length + PORTAL_REACH || fabsf(l) > a->half + 4.0f)
			continue;
		const float y = lerpf(a->y, b->y, clampf(s / t->length, 0.0f, 1.0f));
		if (refY >= y + TUNNEL_ABOVE)
			continue;
		const float inside = a->half - margin;
		const float kept = clampf(l, -inside, inside);
		p->x += (l - kept) * a->fz;
		p->z -= (l - kept) * a->fx;
		if (s >= -1.0f && s <= t->length + 1.0f)
			p->y = fminf(p->y, y + TUNNEL_WALL - 0.1f);
		return;
	}
}

int world_portal_at(const F3DSWorld *w, float x, float z, float margin, float *s, float *l)
{
	for (int i = 0; i < w->tunnelCount; ++i)
		for (int e = 0; e < 2; ++e) {
			const F3DSPortal *p = &w->tunnels[i].portal[e];
			const float dx = x - p->x, dz = z - p->z;
			const float u = dx * p->fx + dz * p->fz, v = dz * p->fx - dx * p->fz;
			if (fabsf(u) > PORTAL_REACH + margin || fabsf(v) > p->half + PORTAL_MARGIN + margin)
				continue;
			if (s)
				*s = u;
			if (l)
				*l = v;
			return i * 2 + e;
		}
	return -1;
}

float world_portal_roof(const F3DSWorld *w, const F3DSPortal *p, float s, float l)
{
	/* From the top of the facade to the hillside where the masonry ends. */
	const float bx = p->x + p->fx * PORTAL_REACH - p->fz * l;
	const float bz = p->z + p->fz * PORTAL_REACH + p->fx * l;
	return lerpf(p->top, world_terrain_height(w, bx, bz),
		clampf(s / PORTAL_REACH, 0.0f, 1.0f));
}

float world_height(const F3DSWorld *w, float x, float z)
{
	return world_height_at(w, x, z, SKY);
}

/* Height of the floor of a tunnel under a point known to be in one. */
static float tunnel_floor(const F3DSWorld *w, int c, float x, float z)
{
	float best = 1e30f, y = 0.0f;
	for (uint32_t k = w->cellStart[c]; k < w->cellStart[c + 1]; ++k) {
		const int s = w->cellItems[k];
		if (!(w->samples[s].flags & F3DS_SAMPLE_TUNNEL))
			continue;
		F3DSRoadHit h;
		project(w, s, x, z, &h);
		if (h.distance < best) {
			best = h.distance;
			y = h.y;
		}
	}
	return best < 1e30f ? y : world_terrain_height(w, x, z);
}

float world_height_at(const F3DSWorld *w, float x, float z, float refY)
{
	const float ground = world_terrain_height(w, x, z);
	const int c = road_cell(w, z) * w->roadCells + road_cell(w, x);
	if (w->tunnelCount) {
		if (world_tunnel_at(w, x, z, refY, NULL, NULL) >= 0)
			return tunnel_floor(w, c, x, z);
		/* On the masonry roof behind a portal. */
		float along, across;
		const int mouth = world_portal_at(w, x, z, 0.0f, &along, &across);
		if (mouth >= 0 && along > 0.0f) {
			const F3DSPortal *p = &w->tunnels[mouth / 2].portal[mouth % 2];
			if (refY >= p->y + TUNNEL_ABOVE)
				return world_portal_roof(w, p, along, across);
		}
	}
	float sum = 0.0f, weight = 0.0f, cover = 0.0f;
	/* One candidate per stretch of road (segments of a cell are listed in
	 * order). Inside a bend the nearest segments of a stretch overlap and give
	 * different heights, which would make steps: their heights are blended by
	 * distance, so that the surface is continuous. */
	F3DSRoadHit best = { .sample = -1 };
	float bestY = 0.0f, blend = 0.0f, blendY = 0.0f;
	int previous = -2;
	for (uint32_t k = w->cellStart[c]; k <= w->cellStart[c + 1]; ++k) {
		const bool end = k == w->cellStart[c + 1];
		const int s = end ? -10 : w->cellItems[k];
		if (end || previous - s != 1) {
			if (best.sample >= 0) {
				const bool bridge = w->samples[best.sample].flags &
					w->samples[best.sample + 1].flags & F3DS_SAMPLE_BRIDGE;
				/* A deck high above the ground has no shoulder to slide down. */
				const float y = blend > 0.0f ? blendY / blend : bestY;
				const float high = bridge ? clampf((y - ground - 0.5f) / 1.5f, 0.0f, 1.0f) : 0.0f;
				const float edge = lerpf(SHOULDER, 0.3f, high);
				const float reach = best.half + edge - best.distance;
				if (reach > 0.0f) {
					const float q = reach * reach;
					sum += y * q;
					weight += q;
					cover = fmaxf(cover, clampf(reach / edge, 0.0f, 1.0f));
				}
				best.sample = -1;
			}
			blend = blendY = 0.0f;
		}
		if (end)
			break;
		previous = s;
		F3DSRoadHit h;
		project(w, s, x, z, &h);
		if (w->samples[s].flags & F3DS_SAMPLE_TUNNEL)
			continue;
		if (h.distance < h.half + SHOULDER) {
			const float fade = clampf((h.half + SHOULDER - h.distance) * 0.5f, 0.0f, 1.0f);
			const float d2 = h.distance * h.distance + 0.25f;
			const float q = fade / (d2 * d2 * d2);
			blend += q;
			blendY += q * h.y;
			if (best.sample < 0 || h.distance < best.distance) {
				best = h;
				bestY = h.y;
			}
		}
	}
	const float deck = weight > 0.0f ? lerpf(ground, sum / weight, cover) : ground;
	const float ramp = world_ramp_height(w, x, z);
	return ramp >= 0.0f ? deck + ramp : deck;
}

float world_deck_lift(const F3DSWorld *w, float x, float z)
{
	return world_deck_lift_at(w, x, z, SKY);
}

float world_deck_lift_at(const F3DSWorld *w, float x, float z, float refY)
{
	if (w->rampCount && world_ramp_height(w, x, z) >= 0.0f)
		return 0.13f;
	F3DSRoadHit hit;
	if (!world_road_nearest_at(w, x, z, 7.0f, refY, &hit))
		return 0.0f;
	const float cover = clampf((hit.half + 0.6f - hit.distance) / 0.6f, 0.0f, 1.0f);
	return cover * road_deck_lift(w->samples[hit.sample].type);
}

float world_visual_height(const F3DSWorld *w, float x, float z)
{
	return world_visual_height_at(w, x, z, SKY);
}

float world_visual_height_at(const F3DSWorld *w, float x, float z, float refY)
{
	if (w->tunnelCount) {
		if (world_tunnel_at(w, x, z, refY, NULL, NULL) >= 0)
			return world_height_at(w, x, z, refY) + world_deck_lift_at(w, x, z, refY);
		float along;
		if (world_portal_at(w, x, z, 0.0f, &along, NULL) >= 0 && along > 0.0f)
			return world_height_at(w, x, z, refY);
	}
	const float terrain = world_terrain_height(w, x, z);
	const float lift = world_deck_lift_at(w, x, z, refY);
	return lift > 0.0f ? fmaxf(terrain, world_height_at(w, x, z, refY) + lift) : terrain;
}

float world_ramp_height(const F3DSWorld *w, float x, float z)
{
	for (int i = 0; i < w->rampCount; ++i) {
		const F3DSRamp *r = &w->ramps[i];
		const float dx = x - r->x, dz = z - r->z;
		if (fabsf(dx) > 16.0f || fabsf(dz) > 16.0f)
			continue;
		const float s = sinf(r->yaw), c = cosf(r->yaw);
		const float along = dx * s + dz * c, across = dx * c - dz * s;
		if (along >= 0.0f && along <= r->length && fabsf(across) <= r->width * 0.5f)
			return r->height * along / r->length;
	}
	return -1.0f;
}

static int biome_index(const F3DSWorld *w, float v)
{
	const int i = (int)((v + w->half) / w->biomeCell + 0.5f);
	return i < 0 ? 0 : i >= w->bn ? w->bn - 1 : i;
}

F3DSBiome world_biome(const F3DSWorld *w, float x, float z)
{
	if (fabsf(x) > w->half || fabsf(z) > w->half)
		return F3DS_BIOME_OCEAN;
	return (F3DSBiome)w->biome[biome_index(w, z) * w->bn + biome_index(w, x)];
}

float world_water_level(const F3DSWorld *w, float x, float z)
{
	if (fabsf(x) > w->half || fabsf(z) > w->half)
		return 0.0f;
	const float ground = world_terrain_height(w, x, z);
	const int i = (int)clampf((x + w->half) / w->biomeCell, 0.0f, w->bn - 2.0f);
	const int j = (int)clampf((z + w->half) / w->biomeCell, 0.0f, w->bn - 2.0f);
	int level = WORLD_NO_WATER;
	for (int dj = 0; dj <= 1; ++dj)
		for (int di = 0; di <= 1; ++di) {
			const int v = w->water[(j + dj) * w->bn + i + di];
			if (v > level)
				level = v;
		}
	if (level != WORLD_NO_WATER && level * WORLD_HEIGHT_UNIT > ground)
		return level * WORLD_HEIGHT_UNIT;
	return ground < 0.0f ? 0.0f : WORLD_DRY;
}

F3DSSurface world_surface(const F3DSWorld *w, float x, float z)
{
	return world_surface_at(w, x, z, SKY);
}

F3DSSurface world_surface_at(const F3DSWorld *w, float x, float z, float refY)
{
	F3DSRoadHit hit;
	if (w->tunnelCount && world_tunnel_at(w, x, z, refY, NULL, NULL) >= 0)
		return F3DS_SURFACE_ASPHALT;
	/* Ramps are surfaced. */
	if (w->rampCount && world_ramp_height(w, x, z) >= 0.0f)
		return F3DS_SURFACE_ASPHALT;
	if (world_road_nearest(w, x, z, 5.5f, &hit) && hit.distance <= hit.half) {
		const int type = w->samples[hit.sample].type;
		return type == F3DS_ROAD_DIRT ? F3DS_SURFACE_DIRT :
			type == F3DS_ROAD_HIDDEN ? F3DS_SURFACE_GRAVEL : F3DS_SURFACE_ASPHALT;
	}
	const float water = world_water_level(w, x, z);
	if (water != WORLD_DRY && water - world_terrain_height(w, x, z) > 0.12f)
		return F3DS_SURFACE_WATER;
	switch (world_biome(w, x, z)) {
	case F3DS_BIOME_BEACH:
	case F3DS_BIOME_OCEAN:
	case F3DS_BIOME_DESERT:
		return F3DS_SURFACE_SAND;
	case F3DS_BIOME_VOLCANIC:
	case F3DS_BIOME_ROCK:
	case F3DS_BIOME_SNOW:
	case F3DS_BIOME_LAKE:
	case F3DS_BIOME_RIVER:
		return F3DS_SURFACE_GRAVEL;
	case F3DS_BIOME_FARM:
		return F3DS_SURFACE_DIRT;
	case F3DS_BIOME_CITY:
	case F3DS_BIOME_INDUSTRY:
		return F3DS_SURFACE_ASPHALT;
	default:
		return F3DS_SURFACE_GRASS;
	}
}

const char *world_biome_name(F3DSBiome b)
{
	static const char *names[F3DS_BIOME_COUNT] = {
		"Océan", "Plage", "Littoral", "Plaine", "Campagne", "Forêt", "Bambouseraie",
		"Hauts plateaux", "Rochers", "Neiges", "Lac", "Rivière", "Village", "Ville",
		"Industrie", "Désert", "Taïga", "Volcan"
	};
	return names[(unsigned)b < F3DS_BIOME_COUNT ? b : 0];
}
