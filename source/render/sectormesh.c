#include "sectorbuild.h"
#include "trees.h"
#include <string.h>
#include "catalog.h"
#include "noise.h"
#include "region.h"
#include "season.h"
#include "rng.h"
#include "textures.h"

static const F3DSColor WHITE = { 1.0f, 1.0f, 1.0f };

static F3DSColor shade(F3DSColor c, float k) { return RGBF(c.r * k, c.g * k, c.b * k); }

/* A colour times a per-channel multiplier, kept in range. */
static F3DSColor tinted(F3DSColor c, const float m[3])
{
	return RGBF(fminf(c.r * m[0], 1.0f), fminf(c.g * m[1], 1.0f), fminf(c.b * m[2], 1.0f));
}

static F3DSColor mix(F3DSColor a, F3DSColor b, float t)
{
	return RGBF(lerpf(a.r, b.r, t), lerpf(a.g, b.g, t), lerpf(a.b, b.b, t));
}

/* --------------------------------------------------------------- ground -- */

static const F3DSColor biomeColour[F3DS_BIOME_COUNT] = {
	[F3DS_BIOME_OCEAN] = { 0.50f, 0.47f, 0.34f },
	[F3DS_BIOME_BEACH] = { 0.90f, 0.81f, 0.57f },
	[F3DS_BIOME_COAST] = { 0.46f, 0.56f, 0.25f },
	[F3DS_BIOME_PLAIN] = { 0.40f, 0.62f, 0.20f },
	[F3DS_BIOME_FARM] = { 0.58f, 0.48f, 0.24f },
	[F3DS_BIOME_FOREST] = { 0.20f, 0.38f, 0.13f },
	[F3DS_BIOME_BAMBOO] = { 0.42f, 0.55f, 0.18f },
	[F3DS_BIOME_HIGHLAND] = { 0.52f, 0.50f, 0.27f },
	[F3DS_BIOME_ROCK] = { 0.55f, 0.50f, 0.44f },
	[F3DS_BIOME_SNOW] = { 0.93f, 0.96f, 1.00f },
	[F3DS_BIOME_LAKE] = { 0.52f, 0.48f, 0.34f },
	[F3DS_BIOME_RIVER] = { 0.56f, 0.52f, 0.38f },
	[F3DS_BIOME_VILLAGE] = { 0.55f, 0.55f, 0.30f },
	[F3DS_BIOME_CITY] = { 0.60f, 0.59f, 0.58f },
	[F3DS_BIOME_INDUSTRY] = { 0.52f, 0.47f, 0.42f },
	[F3DS_BIOME_DESERT] = { 0.84f, 0.67f, 0.40f },
	[F3DS_BIOME_TAIGA] = { 0.27f, 0.38f, 0.27f },
	[F3DS_BIOME_VOLCANIC] = { 0.17f, 0.14f, 0.13f },
};

static const float biomeRock[F3DS_BIOME_COUNT] = {
	[F3DS_BIOME_HIGHLAND] = 0.18f, [F3DS_BIOME_ROCK] = 0.85f, [F3DS_BIOME_SNOW] = 0.25f,
	[F3DS_BIOME_LAKE] = 0.35f, [F3DS_BIOME_RIVER] = 0.45f, [F3DS_BIOME_CITY] = 0.30f,
	[F3DS_BIOME_INDUSTRY] = 0.45f, [F3DS_BIOME_DESERT] = 0.22f, [F3DS_BIOME_TAIGA] = 0.10f,
	[F3DS_BIOME_VOLCANIC] = 0.80f,
};

static F3DSColor biome_at(const F3DSWorld *w, float x, float z, float *rock)
{
	const F3DSBiome b = world_biome(w, x, z);
	*rock = biomeRock[b];
	if (b == F3DS_BIOME_VOLCANIC) {
		/* Cooled lava flows: thin glowing veins in the black rock. */
		const float vein = fabsf(noise2(w->seed ^ 0x1A7Au, x / 23.0f, z / 23.0f)) +
			0.5f * fabsf(noise2(w->seed ^ 0x1A7Bu, x / 9.0f, z / 9.0f));
		const F3DSColor rockBlack = biomeColour[b];
		return vein < 0.07f ? RGBF(1.00f, 0.38f, 0.06f) : vein < 0.13f ? RGBF(0.55f, 0.20f, 0.08f) : rockBlack;
	}
	if (b != F3DS_BIOME_FARM)
		return biomeColour[b];
	/* A patchwork of fields. */
	static const F3DSColor field[4] = {
		{ 0.50f, 0.66f, 0.18f }, { 0.82f, 0.66f, 0.24f }, { 0.56f, 0.38f, 0.22f }, { 0.30f, 0.50f, 0.15f }
	};
	const int i = (int)floorf(x / 48.0f), j = (int)floorf(z / 40.0f);
	return field[hash_2d(w->seed ^ 0xF1E1Du, i, j) & 3u];
}

/* "wood" receives the tree cover, 0 where there is none. */
static F3DSColor ground_colour(const F3DSWorld *w, float x, float z, float y, float slope, float *rock,
	float *wood)
{
	/* Average around the point so that biomes blend into each other. */
	F3DSColor sum = { 0.0f, 0.0f, 0.0f };
	float stone = 0.0f;
	for (int k = 0; k < 4; ++k) {
		float r;
		const F3DSColor c = biome_at(w, x + (k & 1 ? 9.0f : -9.0f), z + (k & 2 ? 9.0f : -9.0f), &r);
		sum.r += c.r * 0.25f;
		sum.g += c.g * 0.25f;
		sum.b += c.b * 0.25f;
		stone += r * 0.25f;
	}
	const float steep = clampf((slope - 0.50f) / 0.45f, 0.0f, 1.0f);
	if (world_biome(w, x, z) != F3DS_BIOME_SNOW)
		sum = mix(sum, RGBF(0.56f, 0.50f, 0.44f), steep);
	else
		sum = mix(sum, RGBF(0.60f, 0.60f, 0.64f), steep);
	stone = clampf(stone + steep, 0.0f, 1.0f);
	const float vary = 1.0f + 0.14f * noise2(w->seed ^ 0xC01u, x / 61.0f, z / 61.0f) +
		0.07f * noise2(w->seed ^ 0xC02u, x / 17.0f, z / 17.0f);
	sum = shade(sum, vary);
	const float water = world_water_level(w, x, z);
	*wood = 0.0f;
	if (!(water != WORLD_DRY && water > y)) {
		/* The floor under the trees is dark. */
		*wood = props_canopy(w, x, z) * (1.0f - steep);
		const bool snow = world_biome(w, x, z) == F3DS_BIOME_SNOW;
		sum = mix(sum, snow ? RGBF(0.50f, 0.58f, 0.62f) : RGBF(0.12f, 0.23f, 0.07f), 0.62f * *wood);
		stone *= 1.0f - 0.8f * *wood;
	} else {
		/* Wet bed, darker with depth. */
		const float depth = clampf((water - y) / 3.0f, 0.0f, 1.0f);
		sum = mix(sum, RGBF(0.10f, 0.22f, 0.22f), 0.35f + 0.55f * depth);
	}
	*rock = stone;
	return sum;
}

F3DSColor sector_ground_colour(const F3DSWorld *w, float x, float z, float y, float slope, float *rock)
{
	float wood;
	return ground_colour(w, x, z, y, slope, rock, &wood);
}

float sector_sun_visibility(const F3DSWorld *w, float x, float y, float z, FVec3 sun)
{
	if (sun.y <= 0.02f)
		return 1.0f;
	static const float reach[] = { 10.0f, 20.0f, 34.0f, 54.0f, 82.0f, 122.0f, 180.0f, 262.0f, 380.0f };
	float visible = 1.0f;
	for (unsigned i = 0; i < sizeof(reach) / sizeof(reach[0]); ++i) {
		const float t = reach[i];
		const float px = x + sun.x * t, pz = z + sun.z * t;
		if (fabsf(px) > w->half || fabsf(pz) > w->half)
			break;
		const float clear = y + 0.8f + sun.y * t - world_terrain_height(w, px, pz);
		visible = fminf(visible, clampf(0.6f + clear / (1.5f + t * 0.05f), 0.0f, 1.0f));
		if (visible <= 0.0f)
			break;
	}
	return visible;
}

/* -------------------------------------------------------------- terrain -- */

void sector_terrain_indices(int lod, uint16_t *out, F3DSRange quads[SECTOR_QUADS])
{
	const int n = lod == SECTOR_LOD0 ? TERRAIN0_CELLS : TERRAIN1_CELLS, row = n + 1;
	const int skirt = row * row, half = n / 2;
	uint32_t count = 0;
	for (int q = 0; q < SECTOR_QUADS; ++q) {
		const int i0 = (q & 1) * half, j0 = (q >> 1) * half;
		quads[q].start = count;
		for (int j = j0; j < j0 + half; ++j)
			for (int i = i0; i < i0 + half; ++i) {
				const uint16_t a = (uint16_t)(j * row + i), b = (uint16_t)(a + row);
				const uint16_t c = (uint16_t)(b + 1), d = (uint16_t)(a + 1);
				const uint16_t tri[6] = { a, b, c, a, c, d };
				memcpy(&out[count], tri, sizeof(tri));
				count += 6;
			}
		/* Skirts along the two outer edges of the quadrant: z = min or max
		 * (edges 0 and 1), x = min or max (edges 2 and 3). */
		for (int side = 0; side < 2; ++side) {
			const bool alongX = side == 0;
			const int edge = alongX ? (q >> 1) : 2 + (q & 1);
			const int from = alongX ? i0 : j0;
			const bool flip = edge == 1 || edge == 2;
			for (int k = from; k < from + half; ++k) {
				const int g0 = edge == 0 ? k : edge == 1 ? n * row + k : edge == 2 ? k * row : k * row + n;
				const int g1 = alongX ? g0 + 1 : g0 + row;
				const int s0 = skirt + edge * row + k, s1 = s0 + 1;
				const int plain[6] = { g0, g1, s0, g1, s1, s0 };
				const int turned[6] = { g0, s0, g1, g1, s0, s1 };
				for (int v = 0; v < 6; ++v)
					out[count++] = (uint16_t)(flip ? turned[v] : plain[v]);
			}
		}
		quads[q].count = count - quads[q].start;
	}
}

static void terrain(const F3DSWorld *w, F3DSBuilder *b, int lod, float ox, float oz, FVec3 sun)
{
	const int n = lod == SECTOR_LOD0 ? TERRAIN0_CELLS : TERRAIN1_CELLS;
	const float step = WORLD_SECTOR / n;
	const uint32_t base = b->count;
	for (int j = 0; j <= n; ++j)
		for (int i = 0; i <= n; ++i) {
			const float lx = i * step, lz = j * step, x = ox + lx, z = oz + lz;
			const float y = tunnel_grid_height(w, lod, x, z);
			const float gx = (world_terrain_height(w, x + step, z) - world_terrain_height(w, x - step, z)) /
				(2.0f * step);
			const float gz = (world_terrain_height(w, x, z + step) - world_terrain_height(w, x, z - step)) /
				(2.0f * step);
			float rock;
			const F3DSColor c = sector_ground_colour(w, x, z, y, hypotf(gx, gz), &rock);
			b->factor = rock;
			b->sun = sector_sun_visibility(w, x, y, z, sun);
			mb_vertex(b, fvec3(lx, y, lz), fvec3_normalize(fvec3(-gx, 1.0f, -gz)), lx / 8.0f, lz / 8.0f, c);
		}
	/* Skirt vertices hang below the edges and hide cracks between levels. */
	const int row = n + 1;
	for (int edge = 0; edge < 4; ++edge)
		for (int k = 0; k <= n; ++k) {
			const int g = edge == 0 ? k : edge == 1 ? n * row + k : edge == 2 ? k * row : k * row + n;
			if (b->count >= b->capacity) {
				b->overflow = true;
				return;
			}
			F3DSVertex v = b->data[base + g];
			v.y = tunnel_skirt_height(w, ox + v.x, oz + v.z,
				v.y - (lod == SECTOR_LOD0 ? 4.0f : 12.0f));
			b->data[b->count++] = v;
		}
	b->factor = 1.0f;
	b->sun = 1.0f;
}

/* ------------------------------------------------------------- context -- */

typedef F3DSBuild Build;

/* The kind of region around a point, -1 with none. */
static int region_kind_at(const Build *c, float x, float z)
{
	if (!c->w->regions || c->w->regions->count <= 0)
		return -1;
	const F3DSRegionMix m = region_mix(c->w->regions, x, z);
	return m.a >= 0 && m.a < c->w->regions->count ? c->w->regions->region[m.a].kind : -1;
}

/* The tarmac of a region: cold and dark in the mountains, bleached by the sea, worn in the fields. */
static F3DSColor road_colour(const Build *c, float x, float z)
{
	switch (region_kind_at(c, x, z)) {
	case REGION_ALPS: return RGBF(0.86f, 0.89f, 0.96f);
	case REGION_COAST: return RGBF(1.08f, 1.05f, 0.96f);
	case REGION_COUNTRY: return RGBF(1.0f, 0.97f, 0.90f);
	case REGION_FOREST: return RGBF(0.90f, 0.94f, 0.90f);
	case REGION_METRO: return RGBF(0.92f, 0.92f, 0.95f);
	default: return WHITE;
	}
}

/* The look of the region with the colours of the season over it. */
static F3DSRegionStyle style_at(const Build *c, float x, float z)
{
	F3DSRegionStyle s = region_style(c->w->regions, x, z);
	for (int i = 0; i < 3; ++i) {
		s.foliage[i] *= c->seasonFoliage[i];
		s.roof[i] *= c->seasonRoof[i];
	}
	return s;
}

#define in_quad sector_in_quad
#define local sector_local

/* ---------------------------------------------------------------- roads -- */

static void road_side(const F3DSWorld *w, int s, float *nx, float *nz)
{
	const F3DSRoadSample *p = &w->samples[s];
	const F3DSRoadSample *a = s > 0 && !(p[-1].flags & F3DS_SAMPLE_LAST) ? p - 1 : p;
	const F3DSRoadSample *e = s + 1 < w->sampleCount && !(p->flags & F3DS_SAMPLE_LAST) ? p + 1 : p;
	const float dx = e->x - a->x, dz = e->z - a->z;
	const float len = hypotf(dx, dz);
	*nx = len > 0.01f ? -dz / len : 1.0f;
	*nz = len > 0.01f ? dx / len : 0.0f;
}

static float deck(const Build *c, float x, float z, float centre, float lift)
{
	if (c->lod == SECTOR_LOD0) {
		const float ramp = world_ramp_height(c->w, x, z);
		return world_height_at(c->w, x, z, centre + 0.5f) - fmaxf(ramp, 0.0f) + lift;
	}
	/* In a cutting the road lies below the coarse ground, which is not drawn
	 * there. */
	if (c->w->tunnelCount && world_portal_at(c->w, x, z, 1.0f, NULL, NULL) >= 0)
		return centre + 0.12f + lift;
	return fmaxf(centre, tunnel_drawn_ground(c->w, SECTOR_LOD1, x, z)) + 0.25f + lift;
}

#define KERB_HEIGHT 0.10f
#define PAVEMENT_WIDTH 1.6f

/* A stretch of pavement along a road edge from a to e; na and ne point away from the road. */
static void pavement(Build *c, float ax, float az, float ay, float ex, float ez, float ey,
	float nax, float naz, float nex, float nez, float lift, F3DSColor road)
{
	F3DSBuilder *b = c->b;
	const float u = F3DS_ROADTEX_CONCRETE / 8.0f + 0.02f, run = hypotf(ex - ax, ez - az) / 8.0f;
	const float aox = ax + nax * PAVEMENT_WIDTH, aoz = az + naz * PAVEMENT_WIDTH;
	const float eox = ex + nex * PAVEMENT_WIDTH, eoz = ez + nez * PAVEMENT_WIDTH;
	const float la = deck(c, ax, az, ay, lift), le = deck(c, ex, ez, ey, lift);
	const float oa = deck(c, aox, aoz, ay, lift), oe = deck(c, eox, eoz, ey, lift);
	const FVec3 low0 = local(c, ax, la, az), low1 = local(c, ex, le, ez);
	const FVec3 top0 = local(c, ax, la + KERB_HEIGHT, az), top1 = local(c, ex, le + KERB_HEIGHT, ez);
	const FVec3 out0 = local(c, aox, oa + KERB_HEIGHT, aoz), out1 = local(c, eox, oe + KERB_HEIGHT, eoz);
	const F3DSColor slab = RGBF(fminf(road.r * 1.1f, 1.0f), fminf(road.g * 1.1f, 1.0f), fminf(road.b * 1.1f, 1.0f));
	mb_quad_uv(b, top0, out0, out1, top1, u, 0.0f, u + 0.09f, run, fvec3(0, 1, 0), slab);
	mb_quad_uv(b, low0, top0, top1, low1, u, 0.0f, u + 0.01f, run, fvec3(-nax, 0.0f, -naz),
		RGBF(0.80f, 0.79f, 0.76f));
}

static void road_segment(Build *c, int s)
{
	const F3DSWorld *w = c->w;
	F3DSBuilder *b = c->b;
	const F3DSRoadSample *p = &w->samples[s], *q = p + 1;
	/* A junction patch covers some stretches, tunnels draw their own road. */
	if (p->flags & (F3DS_SAMPLE_JUNCTION | F3DS_SAMPLE_TUNNEL))
		return;
	const float half = road_half_width(p->type);
	const float lift = road_deck_lift(p->type);
	float n0x, n0z, n1x, n1z;
	road_side(w, s, &n0x, &n0z);
	road_side(w, s + 1, &n1x, &n1z);
	const int pieces = c->lod == SECTOR_LOD0 ? 2 : 1, lanes = c->lod == SECTOR_LOD0 ? 2 : 1;
	const float column = (float)p->type / 8.0f;
	const float v0 = (float)(s & 7);
	const F3DSColor road = road_colour(c, p->x, p->z);
	b->sun = sector_sun_visibility(w, p->x, p->y + 0.2f, p->z, c->sun);
	for (int i = 0; i < pieces; ++i) {
		FVec3 edge[2][3];
		for (int end = 0; end < 2; ++end) {
			const float t = (float)(i + end) / pieces;
			const float mx = lerpf(p->x, q->x, t), mz = lerpf(p->z, q->z, t), my = lerpf(p->y, q->y, t);
			const float nx = lerpf(n0x, n1x, t), nz = lerpf(n0z, n1z, t);
			for (int k = 0; k <= lanes; ++k) {
				const float off = half * (2.0f * k / lanes - 1.0f);
				const float x = mx + nx * off, z = mz + nz * off;
				edge[end][k] = local(c, x, deck(c, x, z, my, lift), z);
			}
		}
		for (int k = 0; k < lanes; ++k) {
			const float u0 = column + (0.012f + 0.976f * k / lanes) / 8.0f;
			const float u1 = column + (0.012f + 0.976f * (k + 1) / lanes) / 8.0f;
			mb_quad_uv(b, edge[0][k], edge[0][k + 1], edge[1][k + 1], edge[1][k],
				u0, v0 + (float)i / pieces, u1, v0 + (float)(i + 1) / pieces, fvec3(0, 1, 0), road);
		}
	}
	/* Town streets have pavements. */
	if (p->type == F3DS_ROAD_STREET && c->lod == SECTOR_LOD0 && !(p->flags & F3DS_SAMPLE_BRIDGE))
		for (int side = -1; side <= 1; side += 2) {
			const float k = (float)side;
			pavement(c, p->x + n0x * half * k, p->z + n0z * half * k, p->y,
				q->x + n1x * half * k, q->z + n1z * half * k, q->y,
				n0x * k, n0z * k, n1x * k, n1z * k, lift, road);
		}
}

/* A point of the outline of a junction. */
typedef struct {
	float x, z, lift, half, angle;
	float dx, dz;     /* unit direction of the arm it ends */
	float y;          /* road height of the sample the arm ends on */
	float nx, nz;     /* away from the arm, across it */
	int arm, type;
} Corner;

#define OUTLINE_MAX (12 * WORLD_JUNCTION_ARMS)
/* Wider gaps between two corners get a point at road width in between. */
#define OUTLINE_GAP 1.3f

/* Where the sides of two neighbouring arms meet, so that streets cross with
 * square corners. False when they do not meet inside the junction. */
static bool inner_corner(const F3DSJunction *j, const Corner *a, const Corner *b, Corner *out)
{
	const float turn = a->dx * b->dz - a->dz * b->dx;
	/* Only between arms less than about 160 degrees apart. */
	if (a->arm == b->arm || turn < 0.35f)
		return false;
	const float t = ((b->x - a->x) * b->dz - (b->z - a->z) * b->dx) / turn;
	const float x = a->x + a->dx * t, z = a->z + a->dz * t;
	/* Towards the centre from both arms, and on the same side of it. */
	if (t > 0.0f || (x - j->x) * (a->dx + b->dx) + (z - j->z) * (a->dz + b->dz) <= 0.0f)
		return false;
	*out = (Corner){ .x = x, .z = z, .lift = fminf(a->lift, b->lift),
		.angle = atan2f(z - j->z, x - j->x), .y = j->y, .arm = -1 };
	return true;
}

/* 0 .. 1 .. 0: lets one strip of asphalt cover any size of junction without a seam. */
static float fold(float x)
{
	const float f = x - 2.0f * floorf(x * 0.5f);
	return f > 1.0f ? 2.0f - f : f;
}

/* White line across the half of the arm that drives into the junction (on the left). */
static void stop_line(Build *c, const F3DSJunction *j, int s)
{
	const F3DSWorld *w = c->w;
	const F3DSRoadSample *p = &w->samples[s];
	if (p->type == F3DS_ROAD_DIRT || p->type == F3DS_ROAD_HIDDEN || p->type == F3DS_ROAD_HIGHWAY)
		return;
	const float away = hypotf(p->x - j->x, p->z - j->z);
	if (away < 0.5f)
		return;
	const float dx = (p->x - j->x) / away, dz = (p->z - j->z) / away;
	const float lx = -dz, lz = dx, half = road_half_width(p->type);
	const float lift = road_deck_lift(p->type) + 0.03f;
	static const float along[2] = { 0.15f, 0.60f };
	const float across[2] = { 0.12f, half - 0.30f };
	FVec3 v[4];
	for (int i = 0; i < 4; ++i) {
		const float a = along[(i == 1 || i == 2) ? 1 : 0], o = across[i >= 2 ? 1 : 0];
		const float x = p->x + dx * a + lx * o, z = p->z + dz * a + lz * o;
		v[i] = local(c, x, deck(c, x, z, p->y, lift), z);
	}
	const float u = (float)F3DS_ROAD_SECONDARY / 8.0f + 0.055f / 8.0f;
	mb_quad_uv(c->b, v[0], v[1], v[2], v[3], u, 0.0f, u + 0.001f, 0.1f, fvec3(0, 1, 0), RGBF(1.25f, 1.25f, 1.25f));
}

/* The patch joining the arms where their ribbons stop: the same asphalt, colour and
 * edge vertices as the roads, rounded corners, stop lines and pavements in town. */
static void junction(Build *c, const F3DSJunction *j)
{
	const F3DSWorld *w = c->w;
	F3DSBuilder *b = c->b;
	Corner corner[2 * WORLD_JUNCTION_ARMS], outline[OUTLINE_MAX];
	int corners = 0, type = F3DS_ROAD_TYPE_COUNT - 1;
	const bool fine = c->lod == SECTOR_LOD0;
	for (int a = 0; a < j->arms; ++a) {
		const int s = j->arm[a];
		const F3DSRoadSample *p = &w->samples[s];
		float nx, nz;
		road_side(w, s, &nx, &nz);
		const float half = road_half_width(p->type);
		const float away = fmaxf(hypotf(p->x - j->x, p->z - j->z), 0.001f);
		for (int side = -1; side <= 1; side += 2) {
			/* The very vertices where the ribbon of the arm starts. */
			Corner k = { .x = p->x + nx * half * side, .z = p->z + nz * half * side,
				.lift = road_deck_lift(p->type), .half = half,
				.dx = (p->x - j->x) / away, .dz = (p->z - j->z) / away,
				.y = p->y, .nx = nx * side, .nz = nz * side, .arm = a, .type = p->type };
			k.angle = atan2f(k.z - j->z, k.x - j->x);
			int at = corners++;
			for (; at > 0 && corner[at - 1].angle > k.angle; --at)
				corner[at] = corner[at - 1];
			corner[at] = k;
		}
		if (p->type < type)
			type = p->type;
	}
	if (corners < 4)
		return;
	const float lift = road_deck_lift(type);
	/* Which outline edges border a street block and get a pavement. */
	bool kerb[OUTLINE_MAX] = { false };
	float outX[OUTLINE_MAX], outZ[OUTLINE_MAX];
	int n = 0;
	for (int i = 0; i < corners; ++i) {
		const Corner *k = &corner[i], *next = &corner[(i + 1) % corners];
		const bool street = fine && k->type == F3DS_ROAD_STREET && next->type == F3DS_ROAD_STREET;
		outline[n] = *k;
		outX[n] = k->nx;
		outZ[n] = k->nz;
		if (k->arm == next->arm) {
			/* The mouth of an arm: its ribbon has a vertex in the middle too,
			 * without it a slit opens between the two. */
			++n;
			if (fine && n < OUTLINE_MAX) {
				const F3DSRoadSample *p = &w->samples[j->arm[k->arm]];
				outline[n] = (Corner){ .x = p->x, .z = p->z, .lift = k->lift, .half = k->half, .y = p->y, .arm = k->arm };
				++n;
			}
			continue;
		}
		Corner inner;
		if (inner_corner(j, k, next, &inner)) {
			/* A rounded corner: a curve from one edge to the other. */
			const int steps = fine ? 4 : 1;
			for (int e = 0; e < steps && n < OUTLINE_MAX; ++e) {
				const float t = (float)e / (float)steps, r = 1.0f - t;
				if (e) {
					outline[n] = (Corner){
						.x = r * r * k->x + 2.0f * r * t * inner.x + t * t * next->x,
						.z = r * r * k->z + 2.0f * r * t * inner.z + t * t * next->z,
						.lift = lerpf(k->lift, next->lift, t), .y = lerpf(k->y, next->y, t), .arm = -1 };
					const float ox = lerpf(k->nx, next->nx, t), oz = lerpf(k->nz, next->nz, t);
					const float len = fmaxf(hypotf(ox, oz), 0.2f);
					outX[n] = ox / len;
					outZ[n] = oz / len;
				}
				kerb[n] = street;
				++n;
			}
			continue;
		}
		kerb[n] = street;
		++n;
		float gap = next->angle - k->angle;
		if (gap < 0.0f)
			gap += 2.0f * F3DS_PI;
		const int extra = (int)(gap / (fine ? OUTLINE_GAP * 0.6f : OUTLINE_GAP));
		for (int e = 1; e <= extra && n < OUTLINE_MAX - 1; ++e) {
			const float t = (float)e / (extra + 1);
			const float angle = k->angle + gap * t, r = lerpf(k->half, next->half, t);
			outline[n] = (Corner){ .x = j->x + cosf(angle) * r, .z = j->z + sinf(angle) * r,
				.lift = lerpf(k->lift, next->lift, t), .y = j->y, .arm = -1 };
			outX[n] = cosf(angle);
			outZ[n] = sinf(angle);
			kerb[n] = street;
			++n;
		}
	}
	const float column = (float)type / 8.0f;
	const float lo = column + 0.12f / 8.0f, span = 0.30f / 8.0f;
	const int rings = fine ? 2 : 1;
	const FVec3 up = fvec3(0.0f, 1.0f, 0.0f);
	const F3DSColor road = road_colour(c, j->x, j->z);
	b->sun = sector_sun_visibility(w, j->x, j->y + 0.2f, j->z, c->sun);
	for (int i = 0; i < n; ++i) {
		const int ni = (i + 1) % n;
		const Corner *k = &outline[i], *next = &outline[ni];
		FVec3 point[2][5];
		float uv[2][5][2];
		for (int r = 0; r <= rings; ++r) {
			const float t = (float)r / rings;
			for (int e = 0; e < 2; ++e) {
				const Corner *o = e ? next : k;
				const float x = lerpf(j->x, o->x, t), z = lerpf(j->z, o->z, t);
				point[e][r] = local(c, x, deck(c, x, z, lerpf(j->y, o->y, t), lerpf(lift, o->lift, t)), z);
				uv[e][r][0] = lo + span * fold((x - j->x) / 5.0f + 0.5f);
				uv[e][r][1] = 4.0f + (z - j->z) / 8.0f;
			}
		}
		for (int r = 0; r < rings; ++r) {
			const FVec3 one[3] = { point[0][r], point[0][r + 1], point[1][r + 1] };
			const float t1[6] = { uv[0][r][0], uv[0][r][1], uv[0][r + 1][0], uv[0][r + 1][1],
				uv[1][r + 1][0], uv[1][r + 1][1] };
			mb_tri(b, one, t1, up, road);
			if (!r)
				continue;
			const FVec3 two[3] = { point[0][r], point[1][r + 1], point[1][r] };
			const float t2[6] = { uv[0][r][0], uv[0][r][1], uv[1][r + 1][0], uv[1][r + 1][1],
				uv[1][r][0], uv[1][r][1] };
			mb_tri(b, two, t2, up, road);
		}
	}
	for (int i = 0; i < n; ++i)
		if (kerb[i]) {
			const int ni = (i + 1) % n;
			const Corner *k = &outline[i], *next = &outline[ni];
			pavement(c, k->x, k->z, k->y, next->x, next->z, next->y, outX[i], outZ[i], outX[ni], outZ[ni],
				k->lift, road);
		}
	if (fine && j->arms >= 3)
		for (int a = 0; a < j->arms; ++a)
			stop_line(c, j, j->arm[a]);
}

/* Edges and pillars of a bridge deck. */
static void bridge_segment(Build *c, int s)
{
	const F3DSWorld *w = c->w;
	const F3DSRoadSample *p = &w->samples[s], *q = p + 1;
	if (p->flags & F3DS_SAMPLE_JUNCTION)
		return;
	const float half = road_half_width(p->type) + 0.25f;
	float n0x, n0z, n1x, n1z;
	road_side(w, s, &n0x, &n0z);
	road_side(w, s + 1, &n1x, &n1z);
	const F3DSColor concrete = RGBF(0.62f, 0.60f, 0.56f);
	for (int side = -1; side <= 1; side += 2) {
		const FVec3 a = local(c, p->x + n0x * half * side, p->y + 0.12f, p->z + n0z * half * side);
		const FVec3 e = local(c, q->x + n1x * half * side, q->y + 0.12f, q->z + n1z * half * side);
		mb_quad(c->b, a, e, fvec3(e.x, e.y - 1.0f, e.z), fvec3(a.x, a.y - 1.0f, a.z),
			fvec3(n0x * side, 0.0f, n0z * side), concrete);
	}
	if (s % 3 == 0) {
		const float ground = world_terrain_height(w, p->x, p->z);
		if (p->y - ground > 2.0f)
			mb_cylinder(c->b, local(c, p->x, ground - 1.0f, p->z), 1.1f, 0.8f, p->y - ground + 0.2f, 6,
				concrete, false);
	}
}

/* Calls "emit" for each road segment starting in the current quadrant. */
static void for_segments(Build *c, void (*emit)(Build *, int), bool bridgesOnly)
{
	const F3DSWorld *w = c->w;
	const int per = (int)(WORLD_SECTOR / WORLD_ROAD_CELL);
	for (int cj = c->sz * per; cj < (c->sz + 1) * per; ++cj)
		for (int ci = c->sx * per; ci < (c->sx + 1) * per; ++ci) {
			const int cell = cj * w->roadCells + ci;
			for (uint32_t k = w->cellStart[cell]; k < w->cellStart[cell + 1]; ++k) {
				const int s = w->cellItems[k];
				const F3DSRoadSample *a = &w->samples[s];
				if ((int)((a->x + w->half) / WORLD_ROAD_CELL) != ci ||
				    (int)((a->z + w->half) / WORLD_ROAD_CELL) != cj || !in_quad(c, a->x, a->z))
					continue;
				if (bridgesOnly && !(a->flags & a[1].flags & F3DS_SAMPLE_BRIDGE))
					continue;
				emit(c, s);
			}
		}
}

static void ramp_shape(Build *c, const F3DSRamp *r)
{
	F3DSBuilder *b = c->b;
	const float s = sinf(r->yaw), co = cosf(r->yaw), half = r->width * 0.5f;
	b->sun = sector_sun_visibility(c->w, r->x, r->y + 1.0f, r->z, c->sun);
	const float u0 = F3DS_ROADTEX_STRIPES / 8.0f + 0.004f, u1 = u0 + 0.117f;
	const float p0 = F3DS_ROADTEX_CONCRETE / 8.0f + 0.004f, p1 = p0 + 0.117f;
	FVec3 low[2], high[2], foot[2];
	for (int e = 0; e < 2; ++e) {
		const float side = e ? 1.0f : -1.0f;
		const float x = r->x + co * half * side, z = r->z - s * half * side;
		const float fx = x + s * r->length, fz = z + co * r->length;
		const float endY = world_height(c->w, r->x + s * (r->length + 0.2f), r->z + co * (r->length + 0.2f));
		low[e] = local(c, x, r->y + 0.14f, z);
		high[e] = local(c, fx, endY + r->height + 0.12f, fz);
		foot[e] = local(c, fx, endY - 0.1f, fz);
	}
	mb_quad_uv(b, low[0], low[1], high[1], high[0], u0, 0.0f, u1, 1.0f, fvec3(0, 1, 0), WHITE);
	for (int e = 0; e < 2; ++e) {
		const FVec3 tri[3] = { low[e], high[e], foot[e] };
		const float uv[6] = { p0, 0.0f, p1, 1.0f, p1, 0.0f };
		const float side = e ? 1.0f : -1.0f;
		mb_tri(b, tri, uv, fvec3(co * side, 0.0f, -s * side), RGBF(0.75f, 0.72f, 0.70f));
	}
	mb_quad_uv(b, foot[0], foot[1], high[1], high[0], p0, 0.0f, p1, 0.5f, fvec3(s, 0.0f, co),
		RGBF(0.62f, 0.60f, 0.58f));
}

static void part_road(Build *c)
{
	for_segments(c, road_segment, false);
	tunnel_masonry(c);
	const int sector = c->sz * c->w->sectors + c->sx;
	for (int k = c->w->sectorJunctions[sector]; k < c->w->sectorJunctions[sector + 1]; ++k)
		if (in_quad(c, c->w->junctions[k].x, c->w->junctions[k].z))
			junction(c, &c->w->junctions[k]);
	for (int i = 0; i < c->w->rampCount; ++i)
		if (c->w->ramps[i].x >= c->ox && c->w->ramps[i].x < c->ox + WORLD_SECTOR &&
		    c->w->ramps[i].z >= c->oz && c->w->ramps[i].z < c->oz + WORLD_SECTOR &&
		    in_quad(c, c->w->ramps[i].x, c->w->ramps[i].z))
			ramp_shape(c, &c->w->ramps[i]);
}

/* ------------------------------------------------------------ buildings -- */

typedef struct { const F3DSBuilding *b; float co, si; } Frame;

/* u across, h above the base, v along the depth. */
static FVec3 at(const Build *c, const Frame *f, float u, float h, float v)
{
	return local(c, f->b->x + u * f->co + v * f->si, f->b->y + h, f->b->z - u * f->si + v * f->co);
}

static FVec3 turned(const Frame *f, float u, float h, float v)
{
	return fvec3(u * f->co + v * f->si, h, -u * f->si + v * f->co);
}

/* A textured wall from (u0, v0) to (u1, v1) between two heights. */
static void wall(Build *c, const Frame *f, float u0, float v0, float u1, float v1, float h0, float h1,
	int column, F3DSColor colour)
{
	const float len = hypotf(u1 - u0, v1 - v0);
	const float repeat = c->lod == SECTOR_LOD0 ? 8.0f : 16.0f;
	const int pieces = (int)ceilf(len / repeat - 0.05f) > 1 ? (int)ceilf(len / repeat - 0.05f) : 1;
	/* Outward: away from the centre of the footprint. */
	const FVec3 out = turned(f, (u0 + u1) * 0.5f, 0.0f, (v0 + v1) * 0.5f);
	for (int i = 0; i < pieces; ++i) {
		const float a = (float)i / pieces, e = (float)(i + 1) / pieces;
		const float au = lerpf(u0, u1, a), av = lerpf(v0, v1, a);
		const float eu = lerpf(u0, u1, e), ev = lerpf(v0, v1, e);
		const float width = clampf(len / pieces / repeat, 0.1f, 1.0f);
		const float tu = (column + 0.008f) / 8.0f;
		mb_quad_uv(c->b, at(c, f, au, h0, av), at(c, f, eu, h0, ev), at(c, f, eu, h1, ev), at(c, f, au, h1, av),
			tu, h0 / 12.0f, tu + width * 0.984f / 8.0f, h1 / 12.0f, out, colour);
	}
}

static void walls(Build *c, const Frame *f, float hx, float hz, float h0, float h1, int column, F3DSColor col)
{
	wall(c, f, -hx, -hz, hx, -hz, h0, h1, column, col);
	wall(c, f, hx, -hz, hx, hz, h0, h1, column, col);
	wall(c, f, hx, hz, -hx, hz, h0, h1, column, col);
	wall(c, f, -hx, hz, -hx, -hz, h0, h1, column, col);
}

static void flat_roof(Build *c, const Frame *f, float hx, float hz, float h, F3DSColor col)
{
	const float u = (F3DS_WALL_PLAIN + 0.05f) / 8.0f;
	mb_quad_uv(c->b, at(c, f, -hx, h, -hz), at(c, f, hx, h, -hz), at(c, f, hx, h, hz), at(c, f, -hx, h, hz),
		u, 0.0f, u + 0.11f, 0.9f, fvec3(0, 1, 0), col);
}

/* Pitched roof with its ridge along the depth. */
static void gable_roof(Build *c, const Frame *f, float hx, float hz, float eaves, float ridge,
	float over, F3DSColor tiles, F3DSColor gable)
{
	const float u = (F3DS_WALL_ROOF + 0.008f) / 8.0f;
	const int pieces = 1 + (int)(hz * 2.0f / 8.0f);
	for (int side = -1; side <= 1; side += 2) {
		for (int i = 0; i < pieces; ++i) {
			const float v0 = lerpf(-hz - over, hz + over, (float)i / pieces);
			const float v1 = lerpf(-hz - over, hz + over, (float)(i + 1) / pieces);
			mb_quad_uv(c->b, at(c, f, side * (hx + over), eaves, v0), at(c, f, side * (hx + over), eaves, v1),
				at(c, f, 0.0f, ridge, v1), at(c, f, 0.0f, ridge, v0), u, 0.0f, u + 0.122f, 0.5f,
				turned(f, (float)side, 1.0f, 0.0f), tiles);
		}
		const FVec3 tri[3] = { at(c, f, -hx, eaves, side * hz), at(c, f, hx, eaves, side * hz),
			at(c, f, 0.0f, ridge, side * hz) };
		const float p = (F3DS_WALL_PLAIN + 0.05f) / 8.0f;
		const float uv[6] = { p, 0.0f, p + 0.11f, 0.0f, p + 0.055f, 0.3f };
		mb_tri(c->b, tri, uv, turned(f, 0.0f, 0.0f, (float)side), gable);
	}
}

/* A plain textured prism or cone, used for tanks, chimneys and towers. */
static void round_part(Build *c, const Frame *f, float r0, float r1, float h0, float h1, int sides,
	F3DSColor col, bool cap)
{
	const float u = (F3DS_WALL_PLAIN + 0.05f) / 8.0f;
	for (int i = 0; i < sides; ++i) {
		const float a0 = (float)i / sides * 2.0f * F3DS_PI, a1 = (float)(i + 1) / sides * 2.0f * F3DS_PI;
		const FVec3 out = turned(f, cosf(a0) + cosf(a1), 0.0f, sinf(a0) + sinf(a1));
		mb_quad_uv(c->b, at(c, f, cosf(a0) * r0, h0, sinf(a0) * r0), at(c, f, cosf(a1) * r0, h0, sinf(a1) * r0),
			at(c, f, cosf(a1) * r1, h1, sinf(a1) * r1), at(c, f, cosf(a0) * r1, h1, sinf(a0) * r1),
			u, h0 / 12.0f, u + 0.11f, h1 / 12.0f, out, col);
		if (cap) {
			const FVec3 tri[3] = { at(c, f, 0.0f, h1 + r1 * 0.18f, 0.0f), at(c, f, cosf(a0) * r1, h1, sinf(a0) * r1),
				at(c, f, cosf(a1) * r1, h1, sinf(a1) * r1) };
			const float uv[6] = { u + 0.05f, 0.5f, u, 0.0f, u + 0.11f, 0.0f };
			mb_tri(c->b, tri, uv, fvec3(0, 1, 0), shade(col, 0.9f));
		}
	}
}

static void solid_box(Build *c, const Frame *f, float u0, float v0, float u1, float v1, float h0, float h1,
	F3DSColor col, int column)
{
	const float u = (column + 0.05f) / 8.0f;
	const FVec3 k[8] = {
		at(c, f, u0, h0, v0), at(c, f, u1, h0, v0), at(c, f, u1, h0, v1), at(c, f, u0, h0, v1),
		at(c, f, u0, h1, v0), at(c, f, u1, h1, v0), at(c, f, u1, h1, v1), at(c, f, u0, h1, v1)
	};
	static const int idx[5][4] = { { 4, 5, 6, 7 }, { 0, 1, 5, 4 }, { 3, 2, 6, 7 }, { 1, 2, 6, 5 }, { 0, 3, 7, 4 } };
	const FVec3 mid = at(c, f, (u0 + u1) * 0.5f, (h0 + h1) * 0.5f, (v0 + v1) * 0.5f);
	for (int i = 0; i < 5; ++i) {
		const FVec3 a = k[idx[i][0]], b2 = k[idx[i][1]], d = k[idx[i][2]], e = k[idx[i][3]];
		const FVec3 centre = fvec3_scale(fvec3_add(fvec3_add(a, b2), fvec3_add(d, e)), 0.25f);
		mb_quad_uv(c->b, a, b2, d, e, u, 0.0f, u + 0.11f, fminf((h1 - h0) / 12.0f, 1.0f),
			fvec3_sub(centre, mid), col);
	}
}


/* ---------------------------------------------------------------- relief -- */

/* Fine geometry has a budget per quadrant: the buffer is shared with everything else. */
static bool detail_room(const Build *c, uint32_t need)
{
	return c->lod == SECTOR_LOD0 && c->detailLeft >= need && c->b->count + need + 9000u < c->b->capacity;
}

static void detail_spent(Build *c, uint32_t start)
{
	const uint32_t used = c->b->count - start;
	c->detailLeft = c->detailLeft > used ? c->detailLeft - used : 0u;
}

/* A box set against the front wall (front = +1 or -1 along the depth): "d0" to "d1" metres out. */
static void face_box(Build *c, const Frame *f, float front, float hz, float u0, float u1, float d0, float d1,
	float h0, float h1, F3DSColor col)
{
	const float a = front > 0.0f ? hz + d0 : -hz - d1, e = front > 0.0f ? hz + d1 : -hz - d0;
	solid_box(c, f, u0, a, u1, e, h0, h1, col, F3DS_WALL_PLAIN);
}

/* A flat polygon facing along the depth axis of a frame (side +1 or -1). */
static void plate(Build *c, const Frame *f, float hc, float r, int n, float rot, float v, int side, F3DSColor col)
{
	const FVec3 out = turned(f, 0.0f, 0.0f, (float)side), mid = at(c, f, 0.0f, hc, v);
	for (int i = 0; i < n; ++i) {
		const float a0 = rot + (float)i / n * 2.0f * F3DS_PI, a1 = rot + (float)(i + 1) / n * 2.0f * F3DS_PI;
		const FVec3 tri[3] = { mid, at(c, f, cosf(a0) * r, hc + sinf(a0) * r, v),
			at(c, f, cosf(a1) * r, hc + sinf(a1) * r, v) };
		mb_tri(c->b, tri, NULL, out, col);
	}
}

/* Doors, awnings, balconies, rooftops, lanterns: what makes a wall a building. */
static void building_relief(Build *c, const F3DSBuilding *bd, const Frame *f, const F3DSRegionStyle *sty)
{
	const float hx = bd->hx, hz = bd->hz, h = bd->height;
	const int v = bd->variant & 3;
	const float front = (hash_2d(11u, (int)bd->x, (int)bd->z) & 1u) ? -1.0f : 1.0f;
	const F3DSColor dark = RGBF(0.30f, 0.20f, 0.13f), trim = RGBF(0.90f, 0.88f, 0.82f),
		steel = RGBF(0.58f, 0.60f, 0.63f), stone = RGBF(0.62f, 0.60f, 0.57f);
	const float uc = ((bd->variant >> 1) & 1 ? 0.35f : -0.35f) * hx;
	switch (bd->kind) {
	case F3DS_BUILD_HOUSE: {
		const float eaves = h * 0.66f;
		face_box(c, f, front, hz, uc - 0.5f, uc + 0.5f, 0.0f, 0.10f, 0.0f, 2.1f, dark);
		face_box(c, f, front, hz, uc - 0.9f, uc + 0.9f, 0.0f, 0.7f, -0.2f, 0.18f, stone);
		face_box(c, f, front, hz, uc - 1.2f, uc + 1.2f, 0.0f, 1.1f, 2.35f, 2.5f, tinted(RGBF(0.34f, 0.30f, 0.28f), sty->roof));
		face_box(c, f, front, hz, uc - 1.1f, uc - 0.98f, 0.95f, 1.05f, 0.0f, 2.35f, trim);
		face_box(c, f, front, hz, uc + 0.98f, uc + 1.1f, 0.95f, 1.05f, 0.0f, 2.35f, trim);
		/* Chimney of brick, with its cap. */
		solid_box(c, f, -hx * 0.55f - 0.3f, -hz * 0.25f - 0.3f, -hx * 0.55f + 0.3f, -hz * 0.25f + 0.3f,
			eaves * 0.9f, h + 0.9f, RGBF(0.58f, 0.30f, 0.24f), F3DS_WALL_PLAIN);
		solid_box(c, f, -hx * 0.55f - 0.4f, -hz * 0.25f - 0.4f, -hx * 0.55f + 0.4f, -hz * 0.25f + 0.4f,
			h + 0.9f, h + 1.05f, stone, F3DS_WALL_PLAIN);
		/* Gutters along both eaves. */
		for (int side = -1; side <= 1; side += 2)
			mb_beam(c->b, at(c, f, side * (hx + 0.5f), eaves - 0.04f, -hz - 0.5f),
				at(c, f, side * (hx + 0.5f), eaves - 0.04f, hz + 0.5f), 0.06f, RGBF(0.28f, 0.29f, 0.31f));
		break;
	}
	case F3DS_BUILD_SHOP: {
		/* A striped awning over the shop front, its sign and its door. */
		static const F3DSColor stripe[4][2] = {
			{ { 0.80f, 0.16f, 0.14f }, { 0.96f, 0.94f, 0.88f } }, { { 0.14f, 0.40f, 0.68f }, { 0.96f, 0.94f, 0.88f } },
			{ { 0.16f, 0.52f, 0.32f }, { 0.96f, 0.94f, 0.88f } }, { { 0.90f, 0.62f, 0.14f }, { 0.34f, 0.24f, 0.18f } } };
		const int strips = 6;
		const float span = hx * 1.8f;
		for (int i = 0; i < strips; ++i) {
			const float u0 = -span * 0.5f + span * i / strips, u1 = -span * 0.5f + span * (i + 1) / strips;
			const F3DSColor col = stripe[v][i & 1];
			const FVec3 a = at(c, f, u0, 3.2f, front * hz), b2 = at(c, f, u1, 3.2f, front * hz),
				d = at(c, f, u1, 2.6f, front * (hz + 1.5f)), e = at(c, f, u0, 2.6f, front * (hz + 1.5f));
			mb_quad(c->b, a, b2, d, e, turned(f, 0.0f, 1.0f, front), col);
			mb_quad(c->b, e, d, at(c, f, u1, 2.3f, front * (hz + 1.5f)), at(c, f, u0, 2.3f, front * (hz + 1.5f)),
				turned(f, 0.0f, 0.0f, front), col);
		}
		face_box(c, f, front, hz, uc - 0.7f, uc + 0.7f, 0.0f, 0.08f, 0.0f, 2.3f, RGBF(0.16f, 0.22f, 0.27f));
		if (h > 5.0f)
			face_box(c, f, front, hz, -hx * 0.7f, hx * 0.7f, 0.0f, 0.15f, 3.5f, 4.3f,
				v & 1 ? RGBF(0.92f, 0.90f, 0.80f) : RGBF(0.16f, 0.18f, 0.30f));
		solid_box(c, f, hx * 0.2f, -hz * 0.4f, hx * 0.2f + 1.5f, -hz * 0.4f + 1.0f, h, h + 0.9f, steel, F3DS_WALL_PLAIN);
		break;
	}
	case F3DS_BUILD_BLOCK: {
		const F3DSColor rim = shade(trim, 0.92f);
		solid_box(c, f, -hx, -hz, hx, -hz + 0.25f, h, h + 0.9f, rim, F3DS_WALL_PLAIN);
		solid_box(c, f, -hx, hz - 0.25f, hx, hz, h, h + 0.9f, rim, F3DS_WALL_PLAIN);
		solid_box(c, f, -hx, -hz + 0.25f, -hx + 0.25f, hz - 0.25f, h, h + 0.9f, rim, F3DS_WALL_PLAIN);
		solid_box(c, f, hx - 0.25f, -hz + 0.25f, hx, hz - 0.25f, h, h + 0.9f, rim, F3DS_WALL_PLAIN);
		solid_box(c, f, hx * 0.3f, hz * 0.3f, hx * 0.3f + 1.6f, hz * 0.3f + 1.0f, h, h + 0.9f, steel, F3DS_WALL_PLAIN);
		round_part(c, f, 1.0f, 1.0f, h + 0.1f, h + 1.9f, 7, RGBF(0.55f, 0.58f, 0.62f), true);
		const int floors = (int)(h / 3.1f);
		for (int k = 0, level = 2; level < floors && k < 3; level += 2, ++k)
			for (int side = -1; side <= 1; side += 2) {
				const float u = side * hx * 0.5f, base = level * 3.1f;
				face_box(c, f, front, hz, u - 1.3f, u + 1.3f, 0.0f, 1.4f, base - 0.2f, base, rim);
				face_box(c, f, front, hz, u - 1.3f, u + 1.3f, 1.25f, 1.4f, base, base + 1.0f, steel);
			}
		break;
	}
	case F3DS_BUILD_TOWER: {
		const F3DSColor col = shade(RGBF(0.82f, 0.88f, 0.95f), 0.85f);
		for (int su = -1; su <= 1; su += 2)
			for (int sv = -1; sv <= 1; sv += 2)
				solid_box(c, f, su * hx - 0.3f - (su > 0 ? 0.05f : -0.05f), sv * hz - 0.3f, su * hx + 0.3f + (su > 0 ? 0.05f : -0.05f),
					sv * hz + 0.3f, 0.0f, h, col, F3DS_WALL_PLAIN);
		solid_box(c, f, -hx - 0.3f, -hz - 0.3f, hx + 0.3f, hz + 0.3f, h - 0.6f, h, stone, F3DS_WALL_PLAIN);
		break;
	}
	case F3DS_BUILD_WAREHOUSE: {
		face_box(c, f, front, hz, uc - 2.2f, uc + 2.2f, 0.0f, 0.15f, 0.0f, 4.2f, RGBF(0.42f, 0.45f, 0.50f));
		face_box(c, f, front, hz, uc - 3.0f, uc + 3.0f, 0.0f, 2.0f, -0.1f, 0.9f, stone);
		for (int i = -1; i <= 1; ++i)
			solid_box(c, f, -0.5f, i * hz * 0.5f - 0.5f, 0.5f, i * hz * 0.5f + 0.5f, h, h + 0.8f, shade(steel, 0.85f), F3DS_WALL_PLAIN);
		break;
	}
	case F3DS_BUILD_FACTORY: {
		const F3DSColor pipe = RGBF(0.60f, 0.62f, 0.64f);
		mb_beam(c->b, at(c, f, -hx * 0.8f, h * 0.45f, -hz - 0.35f), at(c, f, hx * 0.8f, h * 0.45f, -hz - 0.35f), 0.25f, pipe);
		for (int i = -1; i <= 1; ++i)
			mb_beam(c->b, at(c, f, i * hx * 0.6f, 0.0f, -hz - 0.35f), at(c, f, i * hx * 0.6f, h * 0.45f, -hz - 0.35f), 0.12f, pipe);
		face_box(c, f, front, hz, uc - 1.6f, uc + 1.6f, 0.0f, 0.15f, 0.0f, 3.4f, RGBF(0.42f, 0.45f, 0.50f));
		break;
	}
	case F3DS_BUILD_SHRINE: {
		for (int side = -1; side <= 1; side += 2) {
			const float u = side * (hx + 1.7f);
			const float a = front * (hz + 2.2f);
			solid_box(c, f, u - 0.3f, a - 0.3f, u + 0.3f, a + 0.3f, 0.0f, 0.35f, stone, F3DS_WALL_PLAIN);
			solid_box(c, f, u - 0.13f, a - 0.13f, u + 0.13f, a + 0.13f, 0.35f, 1.5f, stone, F3DS_WALL_PLAIN);
			solid_box(c, f, u - 0.34f, a - 0.34f, u + 0.34f, a + 0.34f, 1.5f, 2.0f, shade(stone, 0.9f), F3DS_WALL_PLAIN);
			solid_box(c, f, u - 0.46f, a - 0.46f, u + 0.46f, a + 0.46f, 2.0f, 2.18f, shade(stone, 0.8f), F3DS_WALL_PLAIN);
		}
		for (int i = 0; i < 3; ++i)
			face_box(c, f, front, hz, -1.2f, 1.2f, 0.6f, 1.8f - 0.5f * i, 0.0f, 0.7f - 0.2f * i, shade(stone, 1.0f - 0.04f * i));
		break;
	}
	case F3DS_BUILD_TORII:
		solid_box(c, f, -0.35f, -0.22f, 0.35f, 0.22f, h - 1.0f, h, RGBF(0.12f, 0.10f, 0.10f), F3DS_WALL_PLAIN);
		for (int side = -1; side <= 1; side += 2)
			solid_box(c, f, side * hx - 0.42f, -0.42f, side * hx + 0.42f, 0.42f, -1.0f, 0.4f, stone, F3DS_WALL_PLAIN);
		break;
	case F3DS_BUILD_LIGHTHOUSE:
		round_part(c, f, bd->hx * 0.9f, bd->hx * 0.9f, h * 0.78f, h * 0.8f, 8, steel, false);
		break;
	default:
		break;
	}
}

static void building(Build *c, const F3DSBuilding *bd)
{
	static const F3DSColor apartments[4] = {
		{ 0.96f, 0.90f, 0.80f }, { 0.80f, 0.87f, 0.95f }, { 0.98f, 0.80f, 0.68f }, { 0.86f, 0.87f, 0.86f } };
	static const F3DSColor towers[4] = {
		{ 0.72f, 0.86f, 1.0f }, { 0.92f, 0.96f, 1.0f }, { 0.68f, 0.95f, 0.90f }, { 0.98f, 0.88f, 0.76f } };
	static const F3DSColor plaster[4] = {
		{ 1.0f, 0.97f, 0.90f }, { 0.96f, 0.88f, 0.72f }, { 0.82f, 0.76f, 0.70f }, { 0.90f, 0.93f, 0.92f } };
	static const F3DSColor tiles[4] = {
		{ 0.34f, 0.40f, 0.52f }, { 0.68f, 0.30f, 0.20f }, { 0.28f, 0.36f, 0.32f }, { 0.46f, 0.30f, 0.22f } };
	static const F3DSColor metal[4] = {
		{ 0.76f, 0.82f, 0.88f }, { 0.90f, 0.66f, 0.42f }, { 0.66f, 0.78f, 0.66f }, { 0.80f, 0.80f, 0.82f } };
	const Frame f = { bd, cosf(bd->yaw), sinf(bd->yaw) };
	const F3DSRegionStyle sty = style_at(c, bd->x, bd->z);
	const float hx = bd->hx, hz = bd->hz, h = bd->height;
	const int v = bd->variant & 3;
	const bool fine = c->lod == SECTOR_LOD0;
	c->b->sun = sector_sun_visibility(c->w, bd->x, bd->y + h * 0.6f, bd->z, c->sun);
	const F3DSColor stone = RGBF(0.60f, 0.58f, 0.55f), red = RGBF(0.86f, 0.18f, 0.10f);
	if (fine && bd->kind != F3DS_BUILD_PIER && bd->kind != F3DS_BUILD_TORII &&
	    bd->kind != F3DS_BUILD_TANK && bd->kind != F3DS_BUILD_CHIMNEY && bd->kind != F3DS_BUILD_LIGHTHOUSE)
		walls(c, &f, hx, hz, -1.8f, 0.02f, F3DS_WALL_PLAIN, shade(stone, 0.75f));
	switch (bd->kind) {
	case F3DS_BUILD_HOUSE: {
		const int region = region_kind_at(c, bd->x, bd->z);
		if (region == REGION_ALPS) {
			/* A chalet: stone foot, timber walls, a steep deep roof, a balcony and a chimney. */
			static const F3DSColor timber[4] = { { 0.62f, 0.44f, 0.27f }, { 0.55f, 0.38f, 0.23f },
				{ 0.70f, 0.52f, 0.33f }, { 0.48f, 0.34f, 0.21f } };
			const float eaves = h * 0.52f;
			const F3DSColor stone = RGBF(0.62f, 0.60f, 0.57f);
			const F3DSColor wood = timber[v];
			solid_box(c, &f, -hx - 0.05f, -hz - 0.05f, hx + 0.05f, hz + 0.05f, -0.2f, 0.7f, stone, F3DS_WALL_PLAIN);
			walls(c, &f, hx, hz, 0.7f, eaves, F3DS_WALL_PLAIN, wood);
			gable_roof(c, &f, hx, hz, eaves, h * 1.18f, fine ? 1.1f : 0.4f,
				tinted(RGBF(0.34f, 0.27f, 0.22f), sty.roof), wood);
			if (fine && detail_room(c, 300u)) {
				const uint32_t start = c->b->count;
				solid_box(c, &f, hx * 0.30f, hz * 0.45f, hx * 0.30f + 0.5f, hz * 0.45f + 0.5f, eaves * 0.9f, h * 1.18f + 1.0f,
					stone, F3DS_WALL_PLAIN);
				solid_box(c, &f, -hx * 0.7f, hz + 0.02f, hx * 0.7f, hz + 1.1f, eaves * 0.55f, eaves * 0.60f, shade(wood, 0.8f), F3DS_WALL_PLAIN);
				for (int k = -1; k <= 1; k += 2)
					solid_box(c, &f, k * hx * 0.66f - 0.05f, hz + 1.0f, k * hx * 0.66f + 0.05f, hz + 1.1f, eaves * 0.55f, eaves * 0.95f,
						shade(wood, 0.8f), F3DS_WALL_PLAIN);
				detail_spent(c, start);
			}
			break;
		}
		const float eaves = h * 0.66f;
		walls(c, &f, hx, hz, 0.0f, eaves, F3DS_WALL_HOUSE, tinted(plaster[v], sty.wall));
		gable_roof(c, &f, hx, hz, eaves, h, fine ? 0.5f : 0.2f, tinted(tiles[(bd->variant >> 2) & 3], sty.roof), tinted(plaster[v], sty.wall));
		/* In the fields, a paddy or two beside the farm, when the ground is level enough. */
		if (fine && region == REGION_COUNTRY && detail_room(c, 400u)) {
			const uint32_t start = c->b->count;
			const float pw = 11.0f + 3.0f * (float)(v & 1), pd = 8.0f + 2.0f * (float)((v >> 1) & 1);
			for (int side = (v & 1) ? -1 : 1; side <= 1; side += 2) {
				const float u0 = side > 0 ? hx + 3.0f : -hx - 3.0f - pw, u1 = u0 + pw, v0 = -pd * 0.5f, v1 = pd * 0.5f;
				bool flat = true;
				for (int k = 0; k < 4 && flat; ++k) {
					const float cu = k & 1 ? u1 : u0, cv = k & 2 ? v1 : v0;
					const float gx = bd->x + cu * f.co + cv * f.si, gz = bd->z - cu * f.si + cv * f.co;
					flat = fabsf(world_height(c->w, gx, gz) - bd->y) < 0.35f &&
						world_biome(c->w, gx, gz) != F3DS_BIOME_OCEAN && world_biome(c->w, gx, gz) != F3DS_BIOME_LAKE;
				}
				if (!flat)
					continue;
				solid_box(c, &f, u0, v0, u1, v1, 0.0f, 0.045f, RGBF(0.42f, 0.60f, 0.38f), F3DS_WALL_PLAIN);
				const F3DSColor bank = RGBF(0.40f, 0.34f, 0.22f);
				solid_box(c, &f, u0 - 0.25f, v0 - 0.25f, u1 + 0.25f, v0, 0.0f, 0.22f, bank, F3DS_WALL_PLAIN);
				solid_box(c, &f, u0 - 0.25f, v1, u1 + 0.25f, v1 + 0.25f, 0.0f, 0.22f, bank, F3DS_WALL_PLAIN);
				solid_box(c, &f, u0 - 0.25f, v0, u0, v1, 0.0f, 0.22f, bank, F3DS_WALL_PLAIN);
				solid_box(c, &f, u1, v0, u1 + 0.25f, v1, 0.0f, 0.22f, bank, F3DS_WALL_PLAIN);
			}
			detail_spent(c, start);
		}
		break;
	}
	case F3DS_BUILD_SHOP:
		walls(c, &f, hx, hz, 0.0f, h, F3DS_WALL_SHOP, tinted(plaster[v], sty.wall));
		flat_roof(c, &f, hx, hz, h, shade(tinted(tiles[v], sty.roof), 1.1f));
		break;
	case F3DS_BUILD_BLOCK:
		walls(c, &f, hx, hz, 0.0f, h, F3DS_WALL_APARTMENT, tinted(apartments[v], sty.wall));
		flat_roof(c, &f, hx, hz, h, shade(tinted(apartments[v], sty.wall), 0.62f));
		if (fine)
			solid_box(c, &f, -hx * 0.35f, -hz * 0.35f, hx * 0.15f, hz * 0.25f, h, h + 1.6f, stone, F3DS_WALL_PLAIN);
		break;
	case F3DS_BUILD_TOWER:
		walls(c, &f, hx, hz, 0.0f, h, F3DS_WALL_TOWER, tinted(towers[v], sty.wall));
		flat_roof(c, &f, hx, hz, h, stone);
		solid_box(c, &f, -hx * 0.5f, -hz * 0.5f, hx * 0.5f, hz * 0.5f, h, h + 3.0f, shade(tinted(towers[v], sty.wall), 0.6f),
			F3DS_WALL_PLAIN);
		if (fine)
			solid_box(c, &f, -0.15f, -0.15f, 0.15f, 0.15f, h + 3.0f, h + 9.0f, red, F3DS_WALL_PLAIN);
		break;
	case F3DS_BUILD_WAREHOUSE:
		walls(c, &f, hx, hz, 0.0f, h * 0.82f, F3DS_WALL_WAREHOUSE, metal[v]);
		gable_roof(c, &f, hx, hz, h * 0.82f, h, 0.15f, shade(metal[v], 0.78f), metal[v]);
		/* By the sea, containers are stacked beside the sheds. */
		if (fine && region_kind_at(c, bd->x, bd->z) == REGION_COAST && detail_room(c, 400u)) {
			const uint32_t start = c->b->count;
			static const F3DSColor box[5] = { { 0.78f, 0.20f, 0.14f }, { 0.16f, 0.34f, 0.66f }, { 0.20f, 0.52f, 0.30f },
				{ 0.90f, 0.52f, 0.12f }, { 0.86f, 0.86f, 0.84f } };
			const float u0 = hx + 2.5f;
			for (int row = 0; row < 2; ++row)
				for (int col = 0; col < 2; ++col) {
					const int tiers = 1 + ((bd->variant + row + col) & 1);
					for (int t = 0; t < tiers; ++t)
						solid_box(c, &f, u0 + row * 2.7f, -7.4f + col * 6.4f, u0 + row * 2.7f + 2.45f, -7.4f + col * 6.4f + 6.0f,
							t * 2.6f, t * 2.6f + 2.55f, box[(bd->variant + row * 3 + col + t) % 5], F3DS_WALL_PLAIN);
				}
			detail_spent(c, start);
		}
		break;
	case F3DS_BUILD_FACTORY: {
		walls(c, &f, hx, hz, 0.0f, h * 0.7f, F3DS_WALL_WAREHOUSE, metal[v]);
		/* Saw tooth roof. */
		const int teeth = 3;
		const float p = (F3DS_WALL_PLAIN + 0.05f) / 8.0f;
		for (int i = 0; i < teeth; ++i) {
			const float v0 = -hz + 2.0f * hz * i / teeth, v1 = -hz + 2.0f * hz * (i + 1) / teeth;
			mb_quad_uv(c->b, at(c, &f, -hx, h * 0.7f, v0), at(c, &f, hx, h * 0.7f, v0),
				at(c, &f, hx, h, v1), at(c, &f, -hx, h, v1), p, 0.0f, p + 0.11f, 0.6f,
				turned(&f, 0.0f, 1.0f, -0.5f), shade(metal[v], 0.7f));
			wall(c, &f, hx, v1, -hx, v1, h * 0.7f, h, F3DS_WALL_TOWER, towers[0]);
			for (int side = -1; side <= 1; side += 2) {
				const FVec3 tri[3] = { at(c, &f, side * hx, h * 0.7f, v0), at(c, &f, side * hx, h * 0.7f, v1),
					at(c, &f, side * hx, h, v1) };
				const float uv[6] = { p, 0.0f, p + 0.11f, 0.0f, p + 0.11f, 0.3f };
				mb_tri(c->b, tri, uv, turned(&f, (float)side, 0.0f, 0.0f), metal[v]);
			}
		}
		break;
	}
	case F3DS_BUILD_TANK:
		round_part(c, &f, hx, hx, -1.0f, h, fine ? 10 : 6, v & 1 ? RGBF(0.90f, 0.90f, 0.86f) : metal[v], true);
		break;
	case F3DS_BUILD_CHIMNEY: {
		const int bands = fine ? 6 : 3;
		for (int i = 0; i < bands; ++i)
			round_part(c, &f, lerpf(hx, hx * 0.65f, (float)i / bands),
				lerpf(hx, hx * 0.65f, (float)(i + 1) / bands), i ? h * i / bands : -1.0f,
				h * (i + 1) / bands, 6, i & 1 ? red : RGBF(0.90f, 0.88f, 0.84f), false);
		break;
	}
	case F3DS_BUILD_LIGHTHOUSE: {
		for (int i = 0; i < 4; ++i)
			round_part(c, &f, lerpf(hx, hx * 0.6f, i / 4.0f), lerpf(hx, hx * 0.6f, (i + 1) / 4.0f),
				i ? h * 0.8f * i / 4.0f : -1.5f, h * 0.8f * (i + 1) / 4.0f, 8,
				i & 1 ? red : RGBF(0.96f, 0.95f, 0.92f), false);
		round_part(c, &f, hx * 0.52f, hx * 0.52f, h * 0.8f, h * 0.92f, 8, RGBF(1.0f, 0.92f, 0.55f), false);
		round_part(c, &f, hx * 0.75f, 0.05f, h * 0.92f, h, 8, red, false);
		break;
	}
	case F3DS_BUILD_SHRINE:
		solid_box(c, &f, -hx - 0.6f, -hz - 0.6f, hx + 0.6f, hz + 0.6f, -1.0f, 0.7f, stone, F3DS_WALL_PLAIN);
		walls(c, &f, hx * 0.85f, hz * 0.85f, 0.7f, h * 0.6f, F3DS_WALL_PLANKS, red);
		gable_roof(c, &f, hx, hz, h * 0.58f, h, 1.3f, RGBF(0.22f, 0.30f, 0.30f), red);
		break;
	case F3DS_BUILD_PIER:
		solid_box(c, &f, -hx, -hz, hx, hz, h - 0.35f, h, RGBF(0.62f, 0.46f, 0.30f), F3DS_WALL_PLANKS);
		for (float d = -hz + 1.0f; fine && d < hz; d += 7.0f)
			for (int side = -1; side <= 1; side += 2)
				solid_box(c, &f, side * (hx - 0.5f) - 0.2f, d - 0.2f, side * (hx - 0.5f) + 0.2f, d + 0.2f,
					-5.0f, h - 0.3f, RGBF(0.36f, 0.27f, 0.18f), F3DS_WALL_PLANKS);
		break;
	default: /* torii */
		for (int side = -1; side <= 1; side += 2)
			solid_box(c, &f, side * hx - 0.28f, -0.28f, side * hx + 0.28f, 0.28f, -1.0f, h, red, F3DS_WALL_PLANKS);
		solid_box(c, &f, -hx - 0.5f, -0.2f, hx + 0.5f, 0.2f, h - 1.2f, h - 0.8f, red, F3DS_WALL_PLANKS);
		solid_box(c, &f, -hx - 1.1f, -0.36f, hx + 1.1f, 0.36f, h, h + 0.5f, RGBF(0.16f, 0.12f, 0.12f),
			F3DS_WALL_PLANKS);
		break;
	}
	if (fine && detail_room(c, 500u)) {
		const uint32_t start = c->b->count;
		building_relief(c, bd, &f, &sty);
		detail_spent(c, start);
	}
}

static void for_buildings(Build *c, void (*emit)(Build *, const F3DSBuilding *))
{
	const F3DSWorld *w = c->w;
	const int cell = c->sz * c->w->sectors + c->sx;
	for (int k = w->sectorBuildings[cell]; k < w->sectorBuildings[cell + 1]; ++k)
		if (in_quad(c, w->buildings[k].x, w->buildings[k].z))
			emit(c, &w->buildings[k]);
}

/* The garages of Progression stand as props; drawn like a shop. */
static F3DSBuilding garage_building(const F3DSProp *p)
{
	F3DSBuilding b;
	memset(&b, 0, sizeof(b));
	const bool station = p->kind == F3DS_PROP_STATION;
	b.x = p->x; b.z = p->z; b.y = p->y; b.hx = station ? STATION_HX : GARAGE_HX; b.hz = station ? STATION_HZ : GARAGE_HZ;
	b.height = station ? STATION_HEIGHT : GARAGE_HEIGHT; b.yaw = p->yaw; b.kind = F3DS_BUILD_SHOP;
	return b;
}

static void for_garages(Build *c, void (*emit)(Build *, const F3DSBuilding *))
{
	for (int k = 0; k < c->props->propCount; ++k) {
		const F3DSProp *p = &c->props->props[k];
		if ((p->kind != F3DS_PROP_GARAGE && p->kind != F3DS_PROP_STATION) || !in_quad(c, p->x, p->z))
			continue;
		const F3DSBuilding b = garage_building(p);
		emit(c, &b);
	}
}

/* A petrol station: a kiosk, a canopy over the forecourt on four posts, two pumps. */
static void station(Build *c, const F3DSBuilding *bd)
{
	const Frame f = { bd, cosf(bd->yaw), sinf(bd->yaw) };
	const float hx = bd->hx, hz = bd->hz, h = bd->height;
	const F3DSColor wallc = RGBF(0.92f, 0.92f, 0.90f), red = RGBF(0.86f, 0.12f, 0.10f),
		dark = RGBF(0.14f, 0.15f, 0.17f), glass = RGBF(0.30f, 0.45f, 0.55f), post = RGBF(0.78f, 0.78f, 0.80f);
	c->b->sun = sector_sun_visibility(c->w, bd->x, bd->y + h * 0.6f, bd->z, c->sun);
	walls(c, &f, hx, hz, -0.2f, h, F3DS_WALL_PLAIN, wallc);
	flat_roof(c, &f, hx, hz, h, red);
	solid_box(c, &f, -hx + 0.6f, hz, hx - 0.6f, hz + 0.1f, 0.9f, 2.5f, glass, F3DS_WALL_PLAIN);
	/* The canopy over the forecourt, 4.8 m up, with its posts. */
	const float v0 = hz + 2.2f, v1 = hz + 9.0f, u = 5.2f;
	solid_box(c, &f, -u, v0, u, v1, 4.5f, 4.9f, red, F3DS_WALL_PLAIN);
	solid_box(c, &f, -u, v0 + 0.1f, u, v0 + 0.3f, 4.9f, 5.1f, wallc, F3DS_WALL_PLAIN);
	if (c->lod == SECTOR_LOD0) {
		for (int i = 0; i < 4; ++i) {
			const float pu = (i & 1) ? u - 0.5f : -u + 0.5f, pv = (i & 2) ? v1 - 0.4f : v0 + 0.4f;
			solid_box(c, &f, pu - 0.18f, pv - 0.18f, pu + 0.18f, pv + 0.18f, 0.0f, 4.5f, post, F3DS_WALL_PLAIN);
		}
		/* Two pumps, one each side of the lane. */
		for (int side = -1; side <= 1; side += 2) {
			const float pu = side * 3.4f, pv = hz + 4.5f;
			solid_box(c, &f, pu - 0.3f, pv - 0.25f, pu + 0.3f, pv + 0.25f, 0.0f, 1.35f, red, F3DS_WALL_PLAIN);
			solid_box(c, &f, pu - 0.25f, pv - 0.26f, pu + 0.25f, pv + 0.26f, 0.85f, 1.15f, dark, F3DS_WALL_PLAIN);
		}
	}
}

static void garage(Build *c, const F3DSBuilding *bd)
{
	if (fabsf(bd->hx - STATION_HX) < 0.01f) {
		station(c, bd);
		return;
	}
	const Frame f = { bd, cosf(bd->yaw), sinf(bd->yaw) };
	const float hx = bd->hx, hz = bd->hz, h = bd->height;
	const F3DSColor wallc = RGBF(0.86f, 0.87f, 0.88f), dark = RGBF(0.14f, 0.15f, 0.17f),
		sign = RGBF(0.95f, 0.48f, 0.08f), paint = RGBF(0.96f, 0.82f, 0.10f);
	c->b->sun = sector_sun_visibility(c->w, bd->x, bd->y + h * 0.6f, bd->z, c->sun);
	walls(c, &f, hx, hz, -0.2f, h, F3DS_WALL_WAREHOUSE, wallc);
	flat_roof(c, &f, hx, hz, h, RGBF(0.40f, 0.42f, 0.46f));
	/* Two bays, a sign above them, and the painted forecourt. */
	for (int side = -1; side <= 1; side += 2)
		solid_box(c, &f, side * 3.3f - 2.7f, hz, side * 3.3f + 2.7f, hz + 0.12f, 0.0f, 3.6f, dark, F3DS_WALL_PLAIN);
	solid_box(c, &f, -hx + 0.4f, hz, hx - 0.4f, hz + 0.45f, 3.9f, 4.9f, sign, F3DS_WALL_PLAIN);
	if (c->lod == SECTOR_LOD0) {
		const float v0 = hz + 4.5f, v1 = hz + 13.0f;
		solid_box(c, &f, -5.0f, v0, 5.0f, v0 + 0.30f, 0.0f, 0.05f, paint, F3DS_WALL_PLAIN);
		solid_box(c, &f, -5.0f, v1 - 0.30f, 5.0f, v1, 0.0f, 0.05f, paint, F3DS_WALL_PLAIN);
		solid_box(c, &f, -5.0f, v0, -4.7f, v1, 0.0f, 0.05f, paint, F3DS_WALL_PLAIN);
		solid_box(c, &f, 4.7f, v0, 5.0f, v1, 0.0f, 0.05f, paint, F3DS_WALL_PLAIN);
	}
}

static void part_building(Build *c)
{
	c->detailLeft = 1800u;
	for_buildings(c, building);
	for_garages(c, garage);
}

/* ------------------------------------------------------------- outlines -- */

/* How far the hulls stand out, metres. */
#define INK 0.15f

static void hull_box(Build *c, const Frame *f, float u0, float v0, float u1, float v1, float h0, float h1)
{
	const FVec3 k[8] = {
		at(c, f, u0, h0, v0), at(c, f, u1, h0, v0), at(c, f, u1, h0, v1), at(c, f, u0, h0, v1),
		at(c, f, u0, h1, v0), at(c, f, u1, h1, v0), at(c, f, u1, h1, v1), at(c, f, u0, h1, v1)
	};
	const F3DSColor ink = RGBF(0.0f, 0.0f, 0.0f);
	mb_quad(c->b, k[4], k[5], k[6], k[7], fvec3(0.0f, 1.0f, 0.0f), ink);
	mb_quad(c->b, k[0], k[1], k[5], k[4], turned(f, 0.0f, 0.0f, -1.0f), ink);
	mb_quad(c->b, k[3], k[2], k[6], k[7], turned(f, 0.0f, 0.0f, 1.0f), ink);
	mb_quad(c->b, k[1], k[2], k[6], k[5], turned(f, 1.0f, 0.0f, 0.0f), ink);
	mb_quad(c->b, k[0], k[3], k[7], k[4], turned(f, -1.0f, 0.0f, 0.0f), ink);
}

/* A centred box of half sizes (hx, hz), grown by the ink. */
static void hull_block(Build *c, const Frame *f, float hx, float hz, float h0, float h1)
{
	hull_box(c, f, -hx - INK, -hz - INK, hx + INK, hz + INK, h0, h1 + INK);
}

/* The two slopes and the two ends of a pitched roof, grown by the ink. */
static void hull_gable(Build *c, const Frame *f, float hx, float hz, float eaves, float ridge, float over)
{
	const F3DSColor ink = RGBF(0.0f, 0.0f, 0.0f);
	const float x = hx + over + INK * 1.5f, z = hz + over + INK;
	const float low = eaves - INK * 0.5f, top = ridge + INK * 1.3f;
	for (int side = -1; side <= 1; side += 2) {
		mb_quad(c->b, at(c, f, side * x, low, -z), at(c, f, side * x, low, z), at(c, f, 0.0f, top, z),
			at(c, f, 0.0f, top, -z), turned(f, (float)side, 1.0f, 0.0f), ink);
		const FVec3 tri[3] = { at(c, f, -x, low, side * z), at(c, f, x, low, side * z),
			at(c, f, 0.0f, top, side * z) };
		mb_tri(c->b, tri, NULL, turned(f, 0.0f, 0.0f, (float)side), ink);
	}
}

static void hull_round(Build *c, const Frame *f, float r0, float r1, float h0, float h1, int sides)
{
	const F3DSColor ink = RGBF(0.0f, 0.0f, 0.0f);
	for (int i = 0; i < sides; ++i) {
		const float a0 = (float)i / sides * 2.0f * F3DS_PI, a1 = (float)(i + 1) / sides * 2.0f * F3DS_PI;
		mb_quad(c->b, at(c, f, cosf(a0) * r0, h0, sinf(a0) * r0), at(c, f, cosf(a1) * r0, h0, sinf(a1) * r0),
			at(c, f, cosf(a1) * r1, h1, sinf(a1) * r1), at(c, f, cosf(a0) * r1, h1, sinf(a0) * r1),
			turned(f, cosf(a0) + cosf(a1), 0.0f, sinf(a0) + sinf(a1)), ink);
	}
}

/* Only the back of each hull shows, around the building it encloses. */
static void building_outline(Build *c, const F3DSBuilding *bd)
{
	const Frame f = { bd, cosf(bd->yaw), sinf(bd->yaw) };
	const float hx = bd->hx, hz = bd->hz, h = bd->height;
	switch (bd->kind) {
	case F3DS_BUILD_HOUSE:
		hull_block(c, &f, hx, hz, -0.4f, h * 0.66f - INK);
		hull_gable(c, &f, hx, hz, h * 0.66f, h, 0.5f);
		break;
	case F3DS_BUILD_WAREHOUSE:
		hull_block(c, &f, hx, hz, -0.4f, h * 0.82f - INK);
		hull_gable(c, &f, hx, hz, h * 0.82f, h, 0.15f);
		break;
	case F3DS_BUILD_SHOP:
		hull_block(c, &f, hx, hz, -0.4f, h);
		break;
	case F3DS_BUILD_BLOCK: /* the small things on the roof go without: city
	                        * sectors are the fullest ones */
		hull_block(c, &f, hx, hz, -0.4f, h);
		break;
	case F3DS_BUILD_TOWER:
		hull_block(c, &f, hx, hz, -0.4f, h);
		hull_block(c, &f, hx * 0.5f, hz * 0.5f, h, h + 3.0f);
		break;
	case F3DS_BUILD_FACTORY:
		hull_block(c, &f, hx, hz, -0.4f, h * 0.85f);
		break;
	case F3DS_BUILD_TANK:
		hull_round(c, &f, hx + INK, hx + INK, -0.4f, h + INK, 10);
		break;
	case F3DS_BUILD_CHIMNEY:
		hull_round(c, &f, hx + INK, hx * 0.65f + INK, -0.4f, h + INK, 6);
		break;
	case F3DS_BUILD_LIGHTHOUSE:
		hull_round(c, &f, hx + INK, hx * 0.6f + INK, -0.4f, h * 0.8f, 8);
		hull_round(c, &f, hx * 0.75f + INK, 0.05f + INK, h * 0.92f - INK, h + INK, 8);
		break;
	case F3DS_BUILD_SHRINE:
		hull_block(c, &f, hx + 0.6f, hz + 0.6f, -0.4f, 0.7f - INK);
		hull_block(c, &f, hx * 0.85f, hz * 0.85f, 0.7f, h * 0.58f - INK);
		hull_gable(c, &f, hx, hz, h * 0.58f, h, 1.3f);
		break;
	case F3DS_BUILD_PIER:
		break;
	default: /* torii */
		for (int side = -1; side <= 1; side += 2)
			hull_box(c, &f, side * hx - 0.28f - INK, -0.28f - INK, side * hx + 0.28f + INK, 0.28f + INK,
				-0.4f, h);
		hull_box(c, &f, -hx - 0.5f - INK, -0.2f - INK, hx + 0.5f + INK, 0.2f + INK, h - 1.2f - INK,
			h - 0.8f + INK);
		hull_box(c, &f, -hx - 1.1f - INK, -0.36f - INK, hx + 1.1f + INK, 0.36f + INK, h - INK,
			h + 0.5f + INK);
		break;
	}
}

/* A black shell a little larger than the crown: a cone for the conifers, rings for the broadleaves. */
static void ink_cone(Build *c, float x, float y, float z, float r, float h)
{
	const F3DSColor ink = RGBF(0.0f, 0.0f, 0.0f);
	const int sides = 7;
	const FVec3 tip = local(c, x, y + h, z);
	for (int i = 0; i < sides; ++i) {
		const float a0 = 6.2831853f * (float)i / sides, a1 = 6.2831853f * (float)(i + 1) / sides;
		const FVec3 p[3] = { local(c, x + cosf(a0) * r, y, z + sinf(a0) * r), local(c, x + cosf(a1) * r, y, z + sinf(a1) * r), tip };
		mb_tri(c->b, p, NULL, fvec3(cosf(a0) + cosf(a1), r / h, sinf(a0) + sinf(a1)), ink);
	}
}

static void ink_blob(Build *c, float x, float y, float z, float rx, float ry, float rz)
{
	const F3DSColor ink = RGBF(0.0f, 0.0f, 0.0f);
	const int seg = 6;
	rx += 0.18f; ry += 0.18f; rz += 0.18f;
	const float cr[2] = { 0.89f, 0.89f }, sy[2] = { -0.45f, 0.45f };
	for (int i = 0; i < seg; ++i) {
		const float a0 = 6.2831853f * (float)i / seg, a1 = 6.2831853f * (float)(i + 1) / seg;
		FVec3 lo0 = local(c, x + cosf(a0) * cr[0] * rx, y + sy[0] * ry, z + sinf(a0) * cr[0] * rz),
			lo1 = local(c, x + cosf(a1) * cr[0] * rx, y + sy[0] * ry, z + sinf(a1) * cr[0] * rz),
			hi1 = local(c, x + cosf(a1) * cr[1] * rx, y + sy[1] * ry, z + sinf(a1) * cr[1] * rz),
			hi0 = local(c, x + cosf(a0) * cr[1] * rx, y + sy[1] * ry, z + sinf(a0) * cr[1] * rz);
		const FVec3 nrm = fvec3(cosf(a0) + cosf(a1), 0.0f, sinf(a0) + sinf(a1));
		mb_quad(c->b, lo0, lo1, hi1, hi0, nrm, ink);
		const FVec3 cap[3] = { hi0, hi1, local(c, x, y + ry, z) };
		mb_tri(c->b, cap, NULL, fvec3(0.0f, 1.0f, 0.0f), ink);
		const FVec3 base[3] = { lo0, lo1, local(c, x, y - ry, z) };
		mb_tri(c->b, base, NULL, fvec3(0.0f, -1.0f, 0.0f), ink);
	}
}

static void part_ink(Build *c)
{
	for (int k = 0; k < c->inkCount; ++k) {
		if (c->ink[k].quad != c->quad || c->b->count + 260u >= c->b->capacity)
			continue;
		const float x = c->ink[k].x, y = c->ink[k].y, z = c->ink[k].z, w = c->ink[k].w, h = c->ink[k].h;
		switch (c->ink[k].cell) {
		case F3DS_LEAF_PINE: ink_cone(c, x, y + 0.1f * h, z, w * 1.02f + INK, h * 1.0f + INK); break;
		case F3DS_LEAF_CEDAR: ink_cone(c, x, y + 0.1f * h, z, w * 0.98f + INK, h * 0.88f + INK); break;
		case F3DS_LEAF_BUSH: ink_blob(c, x, y + h * 0.35f, z, w * 0.9f, h * 0.38f, w * 0.9f); break;
		default:
			ink_blob(c, x, y + h * 0.68f, z, w * 0.62f, h * 0.30f, w * 0.62f);
			break;
		}
	}
}

static void part_outline(Build *c)
{
	if (c->lod == SECTOR_LOD0) {
		for_buildings(c, building_outline);
		for_garages(c, building_outline);
	}
}

/* -------------------------------------------------------------- scenery -- */

typedef struct { float width, height; int cell; } Tree;

static bool tree_of(const F3DSProp *p, Tree *t)
{
	switch (p->kind) {
	case F3DS_PROP_PINE: *t = (Tree){ 5.2f, 9.5f, p->variant ? F3DS_LEAF_SNOWPINE : F3DS_LEAF_PINE }; break;
	case F3DS_PROP_CEDAR: *t = (Tree){ 5.6f, 14.0f, F3DS_LEAF_CEDAR }; break;
	case F3DS_PROP_SAKURA: *t = (Tree){ 6.4f, 7.0f, F3DS_LEAF_SAKURA }; break;
	case F3DS_PROP_MAPLE: *t = (Tree){ 6.8f, 8.0f, F3DS_LEAF_MAPLE }; break;
	case F3DS_PROP_OAK: *t = (Tree){ 7.4f, 9.6f, F3DS_LEAF_OAK }; break;
	case F3DS_PROP_BAMBOO: *t = (Tree){ 4.4f, 10.5f, F3DS_LEAF_BAMBOO }; break;
	case F3DS_PROP_PALM: *t = (Tree){ 6.0f, 8.0f, F3DS_LEAF_PALM }; break;
	case F3DS_PROP_BUSH: *t = (Tree){ 2.2f, 1.5f, F3DS_LEAF_BUSH }; break;
	default: return false;
	}
	t->width *= p->scale;
	t->height *= p->scale;
	return true;
}

/* The patch of forest a tree is part of when seen from afar, or -1. */
static int clump_of(const Tree *t)
{
	switch (t->cell) {
	case F3DS_LEAF_PINE: return F3DS_LEAF_WOOD_PINE;
	case F3DS_LEAF_SNOWPINE: return F3DS_LEAF_WOOD_SNOW;
	case F3DS_LEAF_CEDAR: return F3DS_LEAF_WOOD_CEDAR;
	case F3DS_LEAF_OAK: return F3DS_LEAF_WOOD_BROAD;
	case F3DS_LEAF_MAPLE: return F3DS_LEAF_WOOD_MAPLE;
	case F3DS_LEAF_BAMBOO: return F3DS_LEAF_WOOD_BAMBOO;
	case F3DS_LEAF_SAKURA: return F3DS_LEAF_WOOD_SAKURA;
	default: return -1;
	}
}

static float foliage_sun(const Build *c, float x, float z)
{
	const float fx = clampf((x - c->ox) / (WORLD_SECTOR / 8.0f), 0.0f, 7.999f);
	const float fz = clampf((z - c->oz) / (WORLD_SECTOR / 8.0f), 0.0f, 7.999f);
	const int i = (int)fx, j = (int)fz;
	const float u = fx - i, v = fz - j;
	return lerpf(lerpf(c->light[j][i], c->light[j][i + 1], u),
		lerpf(c->light[j + 1][i], c->light[j + 1][i + 1], u), v);
}

/* Upright quads showing an atlas cell, "crossed" at right angles. */
static void leaves(Build *c, float x, float y, float z, float yaw, const Tree *t, int crossed, float low,
	float tint)
{
	const F3DSRegionStyle sty = style_at(c, x, z);
	if (c->b->count + 6u * (uint32_t)crossed > c->foliageEnd)
		return;
	c->b->sun = foliage_sun(c, x, z);
	const float u0 = (t->cell % F3DS_LEAF_COLUMNS + 0.01f) / F3DS_LEAF_COLUMNS;
	const float u1 = (t->cell % F3DS_LEAF_COLUMNS + 0.99f) / F3DS_LEAF_COLUMNS;
	const float v0 = (t->cell / F3DS_LEAF_COLUMNS + 0.004f) / F3DS_LEAF_ROWS;
	const float v1 = (t->cell / F3DS_LEAF_COLUMNS + 0.996f) / F3DS_LEAF_ROWS;
	const F3DSColor foot = tinted(shade(WHITE, low * tint), sty.foliage), head = tinted(shade(WHITE, fminf(tint, 1.0f)), sty.foliage);
	const FVec3 up = fvec3(0.0f, 1.0f, 0.0f);
	for (int q = 0; q < crossed; ++q) {
		const float a = yaw + q * F3DS_PI * 0.5f;
		const float dx = cosf(a) * t->width * 0.5f, dz = sinf(a) * t->width * 0.5f;
		const FVec3 b0 = local(c, x - dx, y - 0.25f, z - dz);
		const FVec3 b1 = local(c, x + dx, y - 0.25f, z + dz);
		const FVec3 t1 = fvec3(b1.x, b1.y + t->height, b1.z), t0 = fvec3(b0.x, b0.y + t->height, b0.z);
		mb_vertex(c->b, b0, up, u0, v0, foot);
		mb_vertex(c->b, b1, up, u1, v0, foot);
		mb_vertex(c->b, t1, up, u1, v1, head);
		mb_vertex(c->b, b0, up, u0, v0, foot);
		mb_vertex(c->b, t1, up, u1, v1, head);
		mb_vertex(c->b, t0, up, u0, v1, head);
	}
}

/* ---- trees as solid models: trunks and stacked cones or lumps, textured with the
 * opaque forest cells of the leaf atlas, for the trees beside the road. ---- */

static void solid_uv(int cell, float a, float b, float *u, float *v)
{
	*u = ((float)(cell % F3DS_LEAF_COLUMNS) + 0.12f + 0.76f * a) / F3DS_LEAF_COLUMNS;
	*v = ((float)(cell / F3DS_LEAF_COLUMNS) + 0.12f + 0.76f * b) / F3DS_LEAF_ROWS;
}

static void solid_vertex(Build *c, FVec3 at, FVec3 n, int cell, float a, float b, F3DSColor col)
{
	float u, v;
	solid_uv(cell, a, b, &u, &v);
	mb_vertex(c->b, at, fvec3_normalize(n), u, v, col);
}

/* A frustum standing on (x, y, z): radius r0 at the foot, r1 at the top. */
static void solid_prism(Build *c, float x, float y, float z, float r0, float r1, float h, int sides, int cell,
	F3DSColor col)
{
	for (int i = 0; i < sides; ++i) {
		const float a0 = 6.2831853f * (float)i / (float)sides, a1 = 6.2831853f * (float)(i + 1) / (float)sides;
		const FVec3 p00 = local(c, x + cosf(a0) * r0, y, z + sinf(a0) * r0);
		const FVec3 p10 = local(c, x + cosf(a1) * r0, y, z + sinf(a1) * r0);
		const FVec3 p01 = local(c, x + cosf(a0) * r1, y + h, z + sinf(a0) * r1);
		const FVec3 p11 = local(c, x + cosf(a1) * r1, y + h, z + sinf(a1) * r1);
		const FVec3 n0 = fvec3(cosf(a0), 0.2f, sinf(a0)), n1 = fvec3(cosf(a1), 0.2f, sinf(a1));
		const float f0 = (float)i / (float)sides, f1 = (float)(i + 1) / (float)sides;
		solid_vertex(c, p00, n0, cell, f0, 0.0f, col);
		solid_vertex(c, p10, n1, cell, f1, 0.0f, col);
		solid_vertex(c, p11, n1, cell, f1, 1.0f, col);
		solid_vertex(c, p00, n0, cell, f0, 0.0f, col);
		solid_vertex(c, p11, n1, cell, f1, 1.0f, col);
		solid_vertex(c, p01, n0, cell, f0, 1.0f, col);
	}
}

/* A lump: a squashed sphere of "seg" slices and three rings. */
static void solid_blob(Build *c, float x, float y, float z, float rx, float ry, float rz, int seg, int cell,
	F3DSColor col, F3DSColor top)
{
	static const float ring[4][2] = { { -1.0f, 0.0f }, { -0.45f, 0.89f }, { 0.45f, 0.89f }, { 1.0f, 0.0f } };
	for (int r = 0; r < 3; ++r)
		for (int i = 0; i < seg; ++i) {
			const float a0 = 6.2831853f * (float)i / (float)seg, a1 = 6.2831853f * (float)(i + 1) / (float)seg;
			FVec3 p[4], n[4];
			const float ang[4] = { a0, a1, a1, a0 };
			const int lv[4] = { r, r, r + 1, r + 1 };
			for (int k = 0; k < 4; ++k) {
				const float cr = ring[lv[k]][1], sy = ring[lv[k]][0];
				n[k] = fvec3(cosf(ang[k]) * cr, sy, sinf(ang[k]) * cr);
				p[k] = local(c, x + n[k].x * rx, y + n[k].y * ry, z + n[k].z * rz);
			}
			const F3DSColor c0 = r == 0 ? col : top, c1 = r == 2 ? top : r == 0 ? col : top;
			const float f0 = (float)i / (float)seg, f1 = (float)(i + 1) / (float)seg;
			solid_vertex(c, p[0], n[0], cell, f0, (float)r / 3.0f, c0);
			solid_vertex(c, p[1], n[1], cell, f1, (float)r / 3.0f, c0);
			solid_vertex(c, p[2], n[2], cell, f1, (float)(r + 1) / 3.0f, c1);
			solid_vertex(c, p[0], n[0], cell, f0, (float)r / 3.0f, c0);
			solid_vertex(c, p[2], n[2], cell, f1, (float)(r + 1) / 3.0f, c1);
			solid_vertex(c, p[3], n[3], cell, f0, (float)(r + 1) / 3.0f, c1);
		}
}

/* A tapered limb between two points: the bare branches of the winter trees. */
static void solid_limb(Build *c, FVec3 a, FVec3 b, float r0, float r1, int cell, F3DSColor col)
{
	const int sides = 4;
	FVec3 d = fvec3_sub(b, a);
	const float len = fvec3_len(d);
	if (len < 1e-4f)
		return;
	d = fvec3_scale(d, 1.0f / len);
	const FVec3 ref = fabsf(d.y) < 0.9f ? fvec3(0, 1, 0) : fvec3(1, 0, 0);
	const FVec3 u = fvec3_normalize(fvec3_cross(d, ref)), v = fvec3_cross(d, u);
	for (int i = 0; i < sides; ++i) {
		const float a0 = 6.2831853f * (float)i / (float)sides, a1 = 6.2831853f * (float)(i + 1) / (float)sides;
		const FVec3 r00 = fvec3_add(fvec3_scale(u, cosf(a0)), fvec3_scale(v, sinf(a0)));
		const FVec3 r10 = fvec3_add(fvec3_scale(u, cosf(a1)), fvec3_scale(v, sinf(a1)));
		const FVec3 p00 = fvec3_add(a, fvec3_scale(r00, r0)), p10 = fvec3_add(a, fvec3_scale(r10, r0));
		const FVec3 p01 = fvec3_add(b, fvec3_scale(r00, r1)), p11 = fvec3_add(b, fvec3_scale(r10, r1));
		const float f0 = (float)i / (float)sides, f1 = (float)(i + 1) / (float)sides;
		solid_vertex(c, p00, r00, cell, f0, 0.0f, col);
		solid_vertex(c, p10, r10, cell, f1, 0.0f, col);
		solid_vertex(c, p11, r10, cell, f1, 1.0f, col);
		solid_vertex(c, p00, r00, cell, f0, 0.0f, col);
		solid_vertex(c, p11, r10, cell, f1, 1.0f, col);
		solid_vertex(c, p01, r00, cell, f0, 1.0f, col);
	}
}

/* Hash of a tree's place, 0..1: leaves fall and return tree by tree, not all on one day. */
static float tree_chance(float x, float z)
{
	uint32_t h = (uint32_t)(int)(x * 7.31f) * 0x9E3779B1u ^ (uint32_t)(int)(z * 5.17f) * 0x85EBCA6Bu;
	h ^= h >> 15;
	h *= 0xC2B2AE35u;
	h ^= h >> 13;
	return (float)(h & 0xffffu) / 65535.0f;
}

/* A broadleaf tree in winter: the trunk forks into five limbs, each with a twig. */
static void bare_tree(Build *c, float x, float y, float z, float w, float h, float yaw, F3DSColor bark)
{
	const F3DSColor wood = RGBF(bark.r * 0.9f, bark.g * 0.88f, bark.b * 0.86f);
	const int cell = F3DS_LEAF_WOOD_SAKURA;
	solid_prism(c, x, y, z, 0.16f * w, 0.09f * w, h * 0.52f, 6, cell, bark);
	for (int k = 0; k < 5; ++k) {
		const float a = yaw + 1.2566371f * (float)k;
		const float reach = w * (0.50f + 0.10f * (float)(k & 1)), top = h * (0.78f + 0.07f * (float)((k * 3) % 4) / 3.0f);
		const FVec3 from = local(c, x, y + h * (0.46f + 0.03f * (float)(k & 1)), z);
		const FVec3 to = local(c, x + cosf(a) * reach, y + top, z + sinf(a) * reach);
		solid_limb(c, from, to, 0.060f * w, 0.020f * w, cell, wood);
		const FVec3 mid = fvec3_add(fvec3_scale(from, 0.45f), fvec3_scale(to, 0.55f));
		const float a2 = a + (k & 1 ? 0.7f : -0.7f);
		const FVec3 tip = local(c, x + cosf(a) * reach * 0.8f + cosf(a2) * w * 0.28f, y + top + h * 0.10f,
			z + sinf(a) * reach * 0.8f + sinf(a2) * w * 0.28f);
		solid_limb(c, mid, tip, 0.028f * w, 0.010f * w, cell, wood);
	}
}

/* How finely one solid tree is built: stacked cones and their sides, lumps
 * of crown and their slices. Roadside trees follow the "tree detail" setting;
 * with it on, the trees inside a wood are solid too, in a lighter model. */
typedef struct { int stack, sides, blobs, seg; } Shape;

static Shape tree_shape(const Build *c, bool dense)
{
	const int detail = c->w->treeDetail;
	if (detail >= 2 && !dense)
		return (Shape){ 6, 9, 4, 8 };
	if (dense)
		return detail >= 2 ? (Shape){ 3, 6, 2, 6 } : (Shape){ 2, 5, 1, 5 };
	return (Shape){ 4, 7, 3, 6 };
}

/* Vertices a solid tree takes, for the budget. */
static uint32_t solid_cost(const Tree *t, const Shape *s)
{
	const uint32_t cone = 6u * (uint32_t)s->sides, blob = 18u * (uint32_t)s->seg, trunk = 36u;
	switch (t->cell) {
	case F3DS_LEAF_PINE: case F3DS_LEAF_SNOWPINE: return cone * (uint32_t)s->stack + trunk;
	case F3DS_LEAF_CEDAR: return cone * (uint32_t)(s->stack + 1) + trunk;
	case F3DS_LEAF_OAK: case F3DS_LEAF_MAPLE: case F3DS_LEAF_SAKURA: return blob * (uint32_t)s->blobs + trunk;
	case F3DS_LEAF_BAMBOO: return 3u * (30u + blob);
	case F3DS_LEAF_PALM: return trunk * 2u + 18u;
	case F3DS_LEAF_BUSH: return blob;
	default: return 0u;
	}
}

/* Draws one tree as a solid model. Returns false (nothing drawn) when it does not fit. */
/* The ink of the solid trees comes after the foliage: it knows which trees came out solid. */
static void ink_note(Build *c, float x, float y, float z, float w, float h, int cell)
{
	if (c->inkCount >= 40)
		return;
	c->ink[c->inkCount].x = x;
	c->ink[c->inkCount].y = y;
	c->ink[c->inkCount].z = z;
	c->ink[c->inkCount].w = w;
	c->ink[c->inkCount].h = h;
	c->ink[c->inkCount].cell = cell;
	c->ink[c->inkCount].quad = (uint8_t)c->quad;
	++c->inkCount;
}

static bool solid_tree(Build *c, const F3DSProp *p, const Tree *t, float tint)
{
	const bool dense = (p->flags & F3DS_PROP_DENSE) != 0;
	const Shape sh = tree_shape(c, dense);
	const uint32_t cost = solid_cost(t, &sh);
	if (cost == 0u || cost > c->solidLeft || c->b->count + cost + 12u > c->foliageEnd)
		return false;
	c->solidLeft -= cost;
	const F3DSRegionStyle sty = style_at(c, p->x, p->z);
	c->b->sun = foliage_sun(c, p->x, p->z);
	const F3DSColor bark = RGBF(0.62f * tint, 0.46f * tint, 0.32f * tint);
	const F3DSColor leaf = tinted(shade(WHITE, 0.92f * tint), sty.foliage);
	const F3DSColor lit = tinted(shade(WHITE, fminf(1.1f * tint, 1.0f)), sty.foliage);
	const float x = p->x, y = p->y - 0.25f, z = p->z, w = t->width * 0.5f, h = t->height;
	const float yaw = p->yaw;
	switch (t->cell) {
	case F3DS_LEAF_PINE:
	case F3DS_LEAF_SNOWPINE: {
		ink_note(c, x, y, z, w, h, F3DS_LEAF_PINE);
		const int cell = t->cell == F3DS_LEAF_SNOWPINE ? F3DS_LEAF_WOOD_SNOW : F3DS_LEAF_WOOD_PINE;
		solid_prism(c, x, y, z, 0.13f * w, 0.09f * w, h * 0.3f, 6, F3DS_LEAF_WOOD_SAKURA, bark);
		for (int k = 0; k < sh.stack; ++k) {
			const float f = (float)k / (float)sh.stack;
			const float step = 0.8f / (float)sh.stack;
			const float r = w * (1.0f - 0.72f * f), base = h * (0.16f + step * (float)k);
			/* A cone: a prism that closes to a point. */
			solid_prism(c, x, y + base, z, r, 0.04f * w, h * (step + 0.14f), sh.sides, cell,
				k * 2 >= sh.stack ? lit : leaf);
		}
		break;
	}
	case F3DS_LEAF_CEDAR: {
		ink_note(c, x, y, z, w, h, F3DS_LEAF_CEDAR);
		solid_prism(c, x, y, z, 0.15f * w, 0.10f * w, h * 0.28f, 6, F3DS_LEAF_WOOD_SAKURA, bark);
		const int cones = sh.stack + 1;
		for (int k = 0; k < cones; ++k) {
			const float f = (float)k / (float)cones;
			const float step = 0.8f / (float)cones;
			solid_prism(c, x, y + h * (0.12f + step * (float)k), z, w * (0.95f - 0.7f * f), 0.04f * w,
				h * (step + 0.10f), sh.sides, F3DS_LEAF_WOOD_CEDAR, k * 5 >= cones * 3 ? lit : leaf);
		}
		break;
	}
	case F3DS_LEAF_OAK:
	case F3DS_LEAF_MAPLE:
	case F3DS_LEAF_SAKURA: {
		const int cell = t->cell == F3DS_LEAF_OAK ? F3DS_LEAF_WOOD_BROAD :
			t->cell == F3DS_LEAF_MAPLE ? F3DS_LEAF_WOOD_MAPLE : F3DS_LEAF_WOOD_SAKURA;
		/* The leaves fall tree by tree in autumn and come back in late winter. */
		if (c->seasonLeafless > 0.02f && c->seasonLeafless > 0.12f + 0.80f * tree_chance(p->x, p->z)) {
			bare_tree(c, x, y, z, w, h, yaw, bark);
			break;
		}
		solid_prism(c, x, y, z, 0.16f * w, 0.10f * w, h * 0.5f, 6, F3DS_LEAF_WOOD_SAKURA, bark);
		ink_note(c, x, y, z, w, h, t->cell);
		const float ox = cosf(yaw) * w * 0.42f, oz = sinf(yaw) * w * 0.42f;
		/* Cherry trees in flower: the pink of the leaf cell, not the green of the region. */
		F3DSColor crown = leaf, crownTop = lit;
		if (t->cell == F3DS_LEAF_SAKURA && c->seasonBlossom > 0.4f) {
			const float bl[3] = { 1.12f, 1.0f, 1.06f };
			crown = tinted(shade(WHITE, 0.92f * tint), bl);
			crownTop = tinted(shade(WHITE, fminf(1.1f * tint, 1.0f)), bl);
		}
		if (sh.blobs == 1) {
			solid_blob(c, x, y + h * 0.66f, z, w * 0.78f, h * 0.34f, w * 0.78f, sh.seg, cell, crown, crownTop);
		} else {
			solid_blob(c, x, y + h * 0.68f, z, w * 0.62f, h * 0.30f, w * 0.62f, sh.seg, cell, crown, crownTop);
			solid_blob(c, x + ox, y + h * 0.58f, z + oz, w * 0.46f, h * 0.22f, w * 0.46f, sh.seg, cell, crown, crownTop);
			if (sh.blobs >= 3)
				solid_blob(c, x - ox, y + h * 0.62f, z - oz, w * 0.44f, h * 0.20f, w * 0.44f, sh.seg, cell, crown,
					crownTop);
			if (sh.blobs >= 4)
				solid_blob(c, x - oz * 0.4f, y + h * 0.82f, z + ox * 0.4f, w * 0.34f, h * 0.16f, w * 0.34f, sh.seg, cell,
					crown, crownTop);
		}
		break;
	}
	case F3DS_LEAF_BAMBOO:
		for (int k = 0; k < 3; ++k) {
			const float a = yaw + 2.0944f * (float)k;
			const float sx = x + cosf(a) * w * 0.28f, sz = z + sinf(a) * w * 0.28f, stem = h * (0.85f + 0.1f * (float)k);
			solid_prism(c, sx, y, sz, 0.05f * w + 0.03f, 0.03f * w + 0.02f, stem, 5, F3DS_LEAF_WOOD_BAMBOO, lit);
			solid_blob(c, sx, y + stem, sz, w * 0.28f, h * 0.07f, w * 0.28f, sh.seg, F3DS_LEAF_WOOD_BAMBOO, leaf, lit);
		}
		break;
	case F3DS_LEAF_PALM: {
		const float lx = cosf(yaw) * h * 0.1f, lz = sinf(yaw) * h * 0.1f;
		solid_prism(c, x, y, z, 0.14f * w, 0.10f * w, h * 0.5f, 6, F3DS_LEAF_WOOD_SAKURA, bark);
		solid_prism(c, x + lx * 0.5f, y + h * 0.5f, z + lz * 0.5f, 0.10f * w, 0.07f * w, h * 0.42f, 6,
			F3DS_LEAF_WOOD_SAKURA, bark);
		Tree fronds = { t->width * 1.2f, h * 0.38f, F3DS_LEAF_PALM };
		leaves(c, x + lx, y + h * 0.88f, z + lz, yaw, &fronds, 3, 0.8f, tint);
		break;
	}
	default:   /* bush */
		ink_note(c, x, y, z, w, h, F3DS_LEAF_BUSH);
		solid_blob(c, x, y + h * 0.35f, z, w * 0.9f, h * 0.38f, w * 0.9f, sh.seg, F3DS_LEAF_WOOD_BROAD, leaf, lit);
		break;
	}
	return true;
}

static float leaf_tint(int k) { return 0.88f + 0.22f * (float)((k * 37) & 7) / 7.0f; }

/* Measures what the foliage has to fit into. */
static void foliage_prepare(Build *c)
{
	const F3DSWorld *w = c->w;
	for (int j = 0; j <= 8; ++j)
		for (int i = 0; i <= 8; ++i) {
			const float x = c->ox + i * WORLD_SECTOR / 8.0f, z = c->oz + j * WORLD_SECTOR / 8.0f;
			c->light[j][i] = sector_sun_visibility(w, x, world_terrain_height(w, x, z) + 6.0f, z, c->sun);
		}
	/* Room for what comes after: water, then shadows and lamp light. */
	const int per = (int)(WORLD_SECTOR / w->biomeCell);
	uint32_t after = (uint32_t)(per * per) * 6u;
	uint32_t deep = 0, near = 0;
	float nearCost = 0.0f, denseCost = 0.0f;   /* what solid models of every tree would take */
	const Shape nearShape = tree_shape(c, false), denseShape = tree_shape(c, true);
	for (int k = 0; k < c->props->propCount; ++k) {
		const F3DSProp *p = &c->props->props[k];
		Tree t;
		const bool tree = tree_of(p, &t);
		if (tree) {
			if (p->flags & F3DS_PROP_DENSE) {
				++deep;
				denseCost += (float)solid_cost(&t, &denseShape);
			} else {
				++near;
				nearCost += (float)solid_cost(&t, &nearShape);
			}
		}
		if (c->lod != SECTOR_LOD0)
			continue;
		if ((tree && !(p->flags & F3DS_PROP_DENSE)) || p->kind == F3DS_PROP_ROCK ||
		    p->kind == F3DS_PROP_CAR || p->kind == F3DS_PROP_HAY)
			after += 6u;
		else if (p->kind == F3DS_PROP_CACTUS)
			after += 90u;
		else if (p->kind == F3DS_PROP_LAMP)
			after += 18u;
	}
	if (c->lod == SECTOR_LOD0) {
		const int cell = c->sz * w->sectors + c->sx;
		after += 30u * (uint32_t)(w->sectorBuildings[cell + 1] - w->sectorBuildings[cell]);
	}
	after += 200u * (uint32_t)(near < 40 ? near : 40);
	c->foliageEnd = c->b->capacity > c->b->count + after ? c->b->capacity - after : c->b->count;
	const float room = (float)(c->foliageEnd - c->b->count) - 12.0f * near;
	/* A share of the room goes to solid trees, the rest stays for the forest. */
	const float share = c->w->treeDetail ? 0.92f : deep ? 0.30f : 0.60f;
	c->solidLeft = c->lod == SECTOR_LOD0 && room > 0.0f ? (uint32_t)(room * share) : 0u;
	c->keep = deep ? clampf((room - (float)c->solidLeft) / (6.0f * deep), 0.0f, 1.0f) : 1.0f;
	c->solidFrac = 0.0f;
	if (c->w->treeDetail && c->lod == SECTOR_LOD0 && deep) {
		/* Forest trees are solid in an even share, as far as the room allows; the
		 * others stay single quads, thinned out if even those do not fit. */
		const float budget = fmaxf(room * share - nearCost, 0.0f);
		c->solidFrac = denseCost > 0.0f ? clampf(budget / denseCost, 0.0f, 1.0f) : 1.0f;
		const float left = room - fminf(nearCost, room * share) - c->solidFrac * denseCost;
		c->keep = c->solidFrac >= 1.0f ? 1.0f :
			clampf(left / (6.0f * (float)deep * (1.0f - c->solidFrac) + 1.0f), 0.0f, 1.0f);
	}
	/* What the trees cannot use is the grass's, shared out between the quadrants. */
	const float solidNeed = fminf((float)c->solidLeft, nearCost + c->solidFrac * denseCost);
	const float quadNeed = 6.0f * (float)deep * (c->solidFrac >= 1.0f ? 0.0f : (1.0f - c->solidFrac) * c->keep);
	const float spare = room - solidNeed - quadNeed;
	c->grassPool = c->lod == SECTOR_LOD0 && spare > 0.0f ? (uint32_t)spare : 0u;
}

/* Near the car every plant stands on its own. Deep in a wood one quad is
 * enough, as the trees around fill the gaps. */
static void foliage_near(Build *c)
{
	for (int k = 0; k < c->props->propCount; ++k) {
		const F3DSProp *p = &c->props->props[k];
		Tree t;
		if (c->w->treeModels || !tree_of(p, &t) || !in_quad(c, p->x, p->z))
			continue;
		const bool deep = p->flags & F3DS_PROP_DENSE;
		const float order = k * 0.6180339f, spread = order - floorf(order);
		if (!deep && solid_tree(c, p, &t, leaf_tint(k)))
			continue;
		/* Forest trees: an even share of them is solid, the rest quads. */
		if (deep && spread < c->solidFrac && solid_tree(c, p, &t, leaf_tint(k)))
			continue;
		/* An even share is left out when a sector holds too much. */
		const float rest = c->solidFrac < 1.0f ? (spread - c->solidFrac) / (1.0f - c->solidFrac) : 0.0f;
		if (deep && rest >= c->keep)
			continue;
		leaves(c, p->x, p->y, p->z, p->yaw, &t, deep ? 1 : 2, deep ? 0.52f : 0.68f, leaf_tint(k));
	}
}

#define WOOD_CELLS 8            /* per quadrant side */
#define WOOD_CELL (HALF_SECTOR / WOOD_CELLS)
#define WOOD_KINDS (F3DS_LEAF_CELLS - F3DS_LEAF_WOOD_PINE)

static int wood_cell(const Build *c, const F3DSProp *p)
{
	const float x = p->x - c->ox - (c->quad & 1) * HALF_SECTOR;
	const float z = p->z - c->oz - (c->quad >> 1) * HALF_SECTOR;
	const int i = (int)clampf(x / WOOD_CELL, 0.0f, WOOD_CELLS - 1.0f);
	const int j = (int)clampf(z / WOOD_CELL, 0.0f, WOOD_CELLS - 1.0f);
	return j * WOOD_CELLS + i;
}

/* Farther away, the trees of a 16 m square become one patch of forest; lone
 * trees stay, a little larger, and bushes are left out. */
static void foliage_far(Build *c)
{
	struct { float x, y, z, height; uint16_t count; uint8_t kind[WOOD_KINDS]; } cell[WOOD_CELLS * WOOD_CELLS];
	memset(cell, 0, sizeof(cell));
	for (int k = 0; k < c->props->propCount; ++k) {
		const F3DSProp *p = &c->props->props[k];
		Tree t;
		if (!tree_of(p, &t) || !in_quad(c, p->x, p->z) || clump_of(&t) < 0)
			continue;
		const int n = wood_cell(c, p);
		cell[n].x += p->x;
		cell[n].y += p->y;
		cell[n].z += p->z;
		cell[n].height += t.height;
		cell[n].count++;
		cell[n].kind[clump_of(&t) - F3DS_LEAF_WOOD_PINE]++;
	}
	for (int k = 0; k < c->props->propCount; ++k) {
		const F3DSProp *p = &c->props->props[k];
		Tree t;
		if (!tree_of(p, &t) || !in_quad(c, p->x, p->z) || p->kind == F3DS_PROP_BUSH)
			continue;
		if (clump_of(&t) >= 0 && cell[wood_cell(c, p)].count >= 3)
			continue;
		t.width *= 1.3f;
		t.height *= 1.1f;
		leaves(c, p->x, p->y, p->z, p->yaw, &t, 2, 0.68f, leaf_tint(k));
	}
	for (int n = 0; n < WOOD_CELLS * WOOD_CELLS; ++n) {
		const int count = cell[n].count;
		if (count < 3)
			continue;
		int most = 0;
		for (int k = 1; k < WOOD_KINDS; ++k)
			if (cell[n].kind[k] > cell[n].kind[most])
				most = k;
		const float inv = 1.0f / count;
		const Tree t = { 15.0f + 0.6f * (count < 8 ? count : 8), cell[n].height * inv * 1.12f,
			F3DS_LEAF_WOOD_PINE + most };
		const float x = cell[n].x * inv, z = cell[n].z * inv;
		const uint32_t h = hash_2d(11u, (int)floorf(x), (int)floorf(z));
		leaves(c, x, cell[n].y * inv - 0.5f, z, (h & 1023u) / 1024.0f * F3DS_PI, &t, 2, 0.60f,
			leaf_tint((int)(h >> 10 & 15u)));
	}
}

/* ---- grass: tufts of blades in real volume, on the verges and the meadows near the
 * car (detail sectors only). Each blade is a narrow three-sided spike. ---- */

#define GRASS_REACH 15.0f      /* m from the road edge at which the tufts thin out to nothing */

static bool grass_ground(F3DSBiome b)
{
	switch (b) {
	case F3DS_BIOME_COAST: case F3DS_BIOME_PLAIN: case F3DS_BIOME_FARM: case F3DS_BIOME_FOREST:
	case F3DS_BIOME_HIGHLAND: case F3DS_BIOME_VILLAGE: case F3DS_BIOME_TAIGA:
		return true;
	default:
		return false;
	}
}

/* One blade: a spike leaning by (lx, lz) at its tip. */
static void grass_blade(Build *c, float x, float y, float z, float width, float height, float lx, float lz,
	F3DSColor root, F3DSColor tip)
{
	const FVec3 apex = local(c, x + lx, y + height, z + lz);
	FVec3 base[3];
	for (int i = 0; i < 3; ++i) {
		const float a = 2.0943951f * (float)i + 0.5f;
		base[i] = local(c, x + cosf(a) * width, y, z + sinf(a) * width);
	}
	for (int i = 0; i < 3; ++i) {
		const FVec3 a = base[i], b = base[(i + 1) % 3];
		const FVec3 n = fvec3_normalize(fvec3_add(fvec3_sub(fvec3_scale(fvec3_add(a, b), 0.5f), local(c, x, y, z)),
			fvec3(0.0f, 0.8f, 0.0f)));
		solid_vertex(c, a, n, F3DS_LEAF_WOOD_BROAD, 0.0f, 0.0f, root);
		solid_vertex(c, b, n, F3DS_LEAF_WOOD_BROAD, 1.0f, 0.0f, root);
		solid_vertex(c, apex, n, F3DS_LEAF_WOOD_BROAD, 0.5f, 1.0f, tip);
	}
}

static void grass_tufts(Build *c)
{
	const int level = c->w->grass;
	if (level <= 0 || c->lod != SECTOR_LOD0 || c->w->floraModels)
		return;
	const F3DSWorld *w = c->w;
	const float step = level >= 2 ? 1.7f : 2.6f;
	const int blades = level >= 2 ? 5 : 3;
	const uint32_t cost = 9u * (uint32_t)blades;
	/* What trees left over, up to a ceiling: the trees come first. */
	const uint32_t ceiling = level >= 2 ? 26000u : 16000u;
	uint32_t room = c->foliageEnd > c->b->count ? c->foliageEnd - c->b->count : 0u;
	const uint32_t share = c->grassPool / (uint32_t)(SECTOR_QUADS - c->quad);
	if (room > share)
		room = share;
	if (room > ceiling / SECTOR_QUADS)
		room = ceiling / SECTOR_QUADS;
	const uint32_t allowed = room;
	const float x0 = c->ox + (c->quad & 1) * HALF_SECTOR, z0 = c->oz + (c->quad >> 1) * HALF_SECTOR;
	const int n = (int)(HALF_SECTOR / step);
	for (int j = 0; j < n && room >= cost; ++j)
		for (int i = 0; i < n && room >= cost; ++i) {
			const uint32_t h = hash_2d(w->seed ^ 0x6A55u, (int)floorf((x0 + i * step) / step), (int)floorf((z0 + j * step) / step));
			const float x = x0 + (i + (float)(h & 255u) / 255.0f) * step;
			const float z = z0 + (j + (float)((h >> 8) & 255u) / 255.0f) * step;
			if (!in_quad(c, x, z) || !grass_ground(world_biome(w, x, z)))
				continue;
			F3DSRoadHit hit;
			float clear = GRASS_REACH;
			if (world_road_nearest(w, x, z, GRASS_REACH + 4.0f, &hit))
				clear = hit.distance - hit.half;
			if (clear < 1.2f)
				continue;
			/* Thick by the road, thinning with the distance from it. */
			const float chance = 0.85f * (1.0f - clampf((clear - 1.2f) / GRASS_REACH, 0.0f, 1.0f)) + 0.08f;
			if ((float)((h >> 16) & 1023u) / 1023.0f >= chance)
				continue;
			const float y = world_terrain_height(w, x, z) - 0.04f;
			const F3DSRegionStyle sty = style_at(c, x, z);
			c->b->sun = foliage_sun(c, x, z);
			const float tint = 0.80f + 0.30f * (float)((h >> 26) & 7u) / 7.0f;
			const F3DSColor root = tinted(shade(WHITE, 0.55f * tint), sty.foliage);
			const F3DSColor tip = tinted(shade(WHITE, fminf(1.05f * tint, 1.0f)), sty.foliage);
			const float tall = 0.26f + 0.30f * (float)((h >> 20) & 15u) / 15.0f;
			for (int k = 0; k < blades; ++k) {
				const uint32_t g = hash_2d(h, k, 7);
				const float a = (float)(g & 1023u) / 1023.0f * 6.2831853f;
				const float r = 0.05f + 0.16f * (float)((g >> 10) & 255u) / 255.0f;
				const float lean = 0.04f + 0.16f * (float)((g >> 18) & 255u) / 255.0f;
				const float bh = tall * (0.7f + 0.5f * (float)((g >> 26) & 7u) / 7.0f);
				grass_blade(c, x + cosf(a) * r, y, z + sinf(a) * r, 0.018f, bh, cosf(a) * lean, sinf(a) * lean, root, tip);
			}
			room -= cost;
		}
	c->grassPool -= allowed - room;
}

static void part_foliage(Build *c)
{
	if (c->lod == SECTOR_LOD0) {
		foliage_near(c);
		grass_tufts(c);
	} else {
		foliage_far(c);
	}
}

/* The trees of this quadrant, for the renderer to draw at the level their distance asks for. */
static void part_trees(Build *c)
{
	if (!c->w->treeModels || c->lod != SECTOR_LOD0)
		return;
	for (int k = 0; k < c->props->propCount; ++k) {
		const F3DSProp *p = &c->props->props[k];
		Tree t;
		if (!tree_of(p, &t) || !in_quad(c, p->x, p->z))
			continue;
		if (c->b->count >= c->b->capacity) {
			c->b->overflow = true;
			break;
		}
		const F3DSRegionStyle sty = style_at(c, p->x, p->z);
		const float light = (0.62f + 0.38f * foliage_sun(c, p->x, p->z)) * leaf_tint(k);
		float tint[3] = { light * sty.foliage[0], light * sty.foliage[1], light * sty.foliage[2] };
		int kind = t.cell;
		/* The leaves fall tree by tree in autumn and come back in late winter. */
		if ((kind == F3DS_LEAF_OAK || kind == F3DS_LEAF_MAPLE || kind == F3DS_LEAF_SAKURA) &&
		    c->seasonLeafless > 0.02f && c->seasonLeafless > 0.12f + 0.80f * tree_chance(p->x, p->z)) {
			kind = F3DS_TREE_BARE;
			tint[0] = tint[1] = tint[2] = light;
		}
		const FVec3 at = local(c, p->x, p->y, p->z);
		c->b->data[c->b->count++] = trees_record(at.x, at.y, at.z, t.width, t.height, p->yaw, kind,
			tint[0], tint[1], tint[2]);
	}
}

/* Texture coordinates of the ground detail used by plain solids. */
static void rock(Build *c, const F3DSProp *p)
{
	F3DSRng r = rng_make(hash_2d(7u, (int)(p->x * 8.0f), (int)(p->z * 8.0f)));
	const float s = p->scale * (p->variant ? 1.0f : 0.9f);
	const FVec3 o = local(c, p->x, p->y, p->z);
	FVec3 ring[5];
	for (int i = 0; i < 5; ++i) {
		const float a = p->yaw + i / 5.0f * 2.0f * F3DS_PI, d = s * rng_range(&r, 0.75f, 1.25f);
		ring[i] = fvec3(o.x + cosf(a) * d, o.y + s * rng_range(&r, 0.05f, 0.45f), o.z + sinf(a) * d);
	}
	const FVec3 top = fvec3(o.x + rng_range(&r, -0.3f, 0.3f) * s, o.y + s * rng_range(&r, 0.9f, 1.4f),
		o.z + rng_range(&r, -0.3f, 0.3f) * s);
	const bool snow = c->w && world_biome(c->w, p->x, p->z) == F3DS_BIOME_SNOW;
	const F3DSColor grey = RGBF(0.50f, 0.47f, 0.43f), cap = snow ? RGBF(0.94f, 0.96f, 1.0f) : RGBF(0.60f, 0.56f, 0.50f);
	for (int i = 0; i < 5; ++i) {
		const FVec3 a = ring[i], e = ring[(i + 1) % 5];
		const float uv[6] = { 0.0f, 0.0f, s * 0.4f, 0.0f, s * 0.2f, s * 0.4f };
		const FVec3 upper[3] = { a, e, top };
		mb_tri(c->b, upper, uv, fvec3(a.x + e.x - 2.0f * o.x, s, a.z + e.z - 2.0f * o.z), cap);
		const FVec3 lower[4] = { a, e, fvec3(e.x, o.y - 0.5f, e.z), fvec3(a.x, o.y - 0.5f, a.z) };
		mb_quad(c->b, lower[0], lower[1], lower[2], lower[3],
			fvec3(a.x + e.x - 2.0f * o.x, 0.0f, a.z + e.z - 2.0f * o.z), grey);
	}
}

static void rail(Build *c, const F3DSRail *r)
{
	const FVec3 a = local(c, r->ax, r->ay, r->az), e = local(c, r->bx, r->by, r->bz);
	const float dx = e.x - a.x, dz = e.z - a.z, len = fmaxf(hypotf(dx, dz), 0.1f);
	const FVec3 side = fvec3(-dz / len, 0.0f, dx / len);
	/* Steel, but timber in the mountains and painted white by the sea. */
	const int kind = region_kind_at(c, r->ax, r->az);
	const F3DSColor steel = kind == REGION_ALPS ? RGBF(0.55f, 0.38f, 0.22f) :
		kind == REGION_COAST ? RGBF(0.93f, 0.93f, 0.92f) : RGBF(0.78f, 0.80f, 0.82f);
	const F3DSColor postColour = kind == REGION_ALPS ? RGBF(0.40f, 0.28f, 0.17f) :
		kind == REGION_COAST ? RGBF(0.80f, 0.80f, 0.80f) : RGBF(0.45f, 0.46f, 0.48f);
	for (int face = -1; face <= 1; face += 2)
		mb_quad(c->b, fvec3(a.x, a.y + 0.48f, a.z), fvec3(e.x, e.y + 0.48f, e.z),
			fvec3(e.x, e.y + 0.80f, e.z), fvec3(a.x, a.y + 0.80f, a.z), fvec3_scale(side, (float)face), steel);
	const float px = dx / len * 0.09f, pz = dz / len * 0.09f;
	for (int face = -1; face <= 1; face += 2)
		mb_quad(c->b, fvec3(a.x - px, a.y - 0.2f, a.z - pz), fvec3(a.x + px, a.y - 0.2f, a.z + pz),
			fvec3(a.x + px, a.y + 0.74f, a.z + pz), fvec3(a.x - px, a.y + 0.74f, a.z - pz),
			fvec3_scale(side, (float)face), postColour);
}


/* A faceted boulder: a buried foot, a belly, a shoulder and a crown, each ring
 * lumpy in its own way; moss on top where it is damp, snow where it is cold. */
static void boulder(Build *c, float x, float y, float z, float s, float yaw, uint32_t seed, int tier)
{
	enum { N = 7 };
	F3DSRng r = rng_make(seed);
	const FVec3 o = local(c, x, y, z);
	static const float rad[3] = { 1.00f, 1.14f, 0.74f }, rise[3] = { -0.30f, 0.30f, 0.80f };
	FVec3 ring[3][N];
	for (int k = 0; k < 3; ++k)
		for (int i = 0; i < N; ++i) {
			const float a = yaw + ((float)i + rng_range(&r, -0.2f, 0.2f)) / N * 2.0f * F3DS_PI;
			const float d = s * rad[k] * rng_range(&r, 0.78f, 1.22f);
			ring[k][i] = fvec3(o.x + cosf(a) * d, o.y + s * (rise[k] + rng_range(&r, -0.08f, 0.10f)),
				o.z + sinf(a) * d);
		}
	const FVec3 top = fvec3(o.x + rng_range(&r, -0.25f, 0.25f) * s, o.y + s * rng_range(&r, 0.95f, 1.25f),
		o.z + rng_range(&r, -0.25f, 0.25f) * s);
	const F3DSBiome biome = c->w ? world_biome(c->w, x, z) : F3DS_BIOME_ROCK;
	const bool snow = biome == F3DS_BIOME_SNOW;
	const bool damp = biome == F3DS_BIOME_FOREST || biome == F3DS_BIOME_BAMBOO || biome == F3DS_BIOME_COAST ||
		biome == F3DS_BIOME_PLAIN || biome == F3DS_BIOME_RIVER || biome == F3DS_BIOME_LAKE || biome == F3DS_BIOME_TAIGA;
	const float tone = rng_range(&r, 0.88f, 1.08f);
	const F3DSColor grey = RGBF(0.50f * tone, 0.47f * tone, 0.43f * tone);
	const F3DSColor crown = snow ? RGBF(0.94f, 0.96f, 1.0f) :
		damp && tier == 0 ? mix(RGBF(0.60f, 0.56f, 0.50f), RGBF(0.30f, 0.42f, 0.20f), 0.55f) : RGBF(0.62f, 0.58f, 0.52f);
	for (int i = 0; i < N; ++i) {
		const int e = (i + 1) % N;
		const FVec3 mid = fvec3(ring[1][i].x + ring[1][e].x - 2.0f * o.x, s, ring[1][i].z + ring[1][e].z - 2.0f * o.z);
		const float strata = 1.0f + 0.10f * (float)(((int)(rng_float(&r) * 5.0f)) - 2) / 2.0f;
		/* Foot and belly: darker down low, with strata. */
		mb_quad(c->b, ring[0][i], ring[0][e], ring[1][e], ring[1][i], fvec3(mid.x, 0.2f, mid.z), shade(grey, 0.78f * strata));
		mb_quad(c->b, ring[1][i], ring[1][e], ring[2][e], ring[2][i], fvec3(mid.x, 0.8f, mid.z), shade(grey, 1.0f * strata));
		const FVec3 cap[3] = { ring[2][i], ring[2][e], top };
		mb_tri(c->b, cap, NULL, fvec3(mid.x, s * 1.5f, mid.z), i & 1 ? crown : shade(crown, 0.94f));
	}
}

/* A boulder with company: a pebble or two beside it, and on big ones a second tier. */
static void rock_group(Build *c, const F3DSProp *p)
{
	const uint32_t seed = hash_2d(7u, (int)(p->x * 8.0f), (int)(p->z * 8.0f));
	const float s = p->scale * (p->variant ? 1.0f : 0.9f);
	uint32_t t = c->b->count;
	boulder(c, p->x, p->y, p->z, s, p->yaw, seed, 0);
	if (s > 1.25f && c->rockLeft > 260u + (c->b->count - t)) {
		F3DSRng r = rng_make(seed ^ 0x5A17u);
		const int sat = 1 + (s > 1.8f ? 1 : 0);
		for (int i = 0; i < sat; ++i) {
			const float a = rng_range(&r, 0.0f, 2.0f * F3DS_PI), d = s * rng_range(&r, 1.15f, 1.45f);
			const float x = p->x + cosf(a) * d, z = p->z + sinf(a) * d;
			boulder(c, x, world_terrain_height(c->w, x, z), z, s * rng_range(&r, 0.30f, 0.45f), a, seed + 31u * (uint32_t)(i + 1), 1);
		}
	}
	if (s > 2.2f)
		boulder(c, p->x + 0.2f * s, p->y + 0.55f * s, p->z - 0.15f * s, s * 0.55f, p->yaw + 1.1f, seed ^ 0x77u, 1);
	const uint32_t used = c->b->count - t;
	c->rockLeft = c->rockLeft > used ? c->rockLeft - used : 0u;
}

/* A street lamp: base, tapered shaft, bent arm and a lantern. */
static void lamp_model(Build *c, const F3DSProp *p)
{
	const FVec3 o = local(c, p->x, p->y, p->z), f = yaw_forward(p->yaw);
	const F3DSColor iron = RGBF(0.30f, 0.32f, 0.36f);
	mb_cylinder(c->b, fvec3(o.x, o.y - 0.3f, o.z), 0.24f, 0.15f, 0.9f, 6, shade(iron, 0.9f), true);
	mb_cylinder(c->b, fvec3(o.x, o.y + 0.55f, o.z), 0.12f, 0.075f, 5.8f, 6, iron, false);
	const FVec3 p0 = fvec3(o.x, o.y + 6.3f, o.z);
	const FVec3 p1 = fvec3(p0.x + f.x * 0.35f, p0.y + 0.35f, p0.z + f.z * 0.35f);
	const FVec3 p2 = fvec3(p1.x + f.x * 0.65f, p1.y + 0.18f, p1.z + f.z * 0.65f);
	const FVec3 p3 = fvec3(p2.x + f.x * 0.55f, p2.y - 0.10f, p2.z + f.z * 0.55f);
	mb_beam(c->b, p0, p1, 0.055f, iron);
	mb_beam(c->b, p1, p2, 0.05f, iron);
	mb_beam(c->b, p2, p3, 0.045f, iron);
	mb_box(c->b, p3.x - 0.30f, p3.y - 0.10f, p3.z - 0.30f, p3.x + 0.30f, p3.y + 0.08f, p3.z + 0.30f,
		RGBF(0.80f, 0.80f, 0.76f), MB_ALL);
	mb_box(c->b, p3.x - 0.22f, p3.y - 0.14f, p3.z - 0.22f, p3.x + 0.22f, p3.y - 0.10f, p3.z + 0.22f,
		RGBF(1.0f, 0.93f, 0.68f), MB_ALL);
}

/* A wooden pole with two cross arms, ceramic insulators and sometimes a transformer. */
static void pole_model(Build *c, const F3DSProp *p)
{
	const FVec3 o = local(c, p->x, p->y, p->z), l = yaw_left(p->yaw);
	const F3DSColor wood = RGBF(0.40f, 0.32f, 0.25f), ceramic = RGBF(0.88f, 0.86f, 0.80f);
	mb_cylinder(c->b, fvec3(o.x, o.y - 0.3f, o.z), 0.17f, 0.11f, 8.4f, 6, wood, true);
	for (int arm = 0; arm < 2; ++arm) {
		const float hgt = arm ? 6.7f : 7.5f, half = arm ? 0.8f : 1.1f;
		mb_beam(c->b, fvec3(o.x - l.x * half, o.y + hgt, o.z - l.z * half),
			fvec3(o.x + l.x * half, o.y + hgt, o.z + l.z * half), 0.06f, wood);
	}
	for (int i = -1; i <= 1; ++i) {
		const float u = i * 0.95f;
		mb_box(c->b, o.x + l.x * u - 0.06f, o.y + 7.56f, o.z + l.z * u - 0.06f,
			o.x + l.x * u + 0.06f, o.y + 7.76f, o.z + l.z * u + 0.06f, ceramic, MB_ALL);
	}
	if (hash_2d(19u, (int)p->x, (int)p->z) & 1u)
		mb_cylinder(c->b, fvec3(o.x + l.x * 0.38f, o.y + 5.2f, o.z + l.z * 0.38f), 0.26f, 0.26f, 0.8f, 7,
			RGBF(0.50f, 0.52f, 0.54f), true);
}

/* Wires from a pole to the nearest one that follows it along the same road, sagging in between. */
static void pole_wires(Build *c, int k)
{
	const F3DSProp *p = &c->props->props[k];
	int best = -1;
	float bestD = 70.0f * 70.0f;
	for (int j = k + 1; j < c->props->propCount; ++j) {
		const F3DSProp *q = &c->props->props[j];
		if (q->kind != F3DS_PROP_POLE)
			continue;
		const float d = (q->x - p->x) * (q->x - p->x) + (q->z - p->z) * (q->z - p->z);
		float dy = fabsf(q->yaw - p->yaw);
		if (dy > 3.14159f)
			dy = 6.28318f - dy;
		if (d > 100.0f && d < bestD && dy < 0.35f) {
			bestD = d;
			best = j;
		}
	}
	if (best < 0)
		return;
	const F3DSProp *q = &c->props->props[best];
	const FVec3 a = local(c, p->x, p->y, p->z), b = local(c, q->x, q->y, q->z), l = yaw_left(p->yaw);
	const float sag = 0.012f * sqrtf(bestD);
	const F3DSColor wire = RGBF(0.10f, 0.10f, 0.11f);
	for (int i = -1; i <= 1; ++i) {
		const float u = i * 0.95f;
		FVec3 prev = fvec3(a.x + l.x * u, a.y + 7.72f, a.z + l.z * u);
		for (int seg = 1; seg <= 3; ++seg) {
			const float t = (float)seg / 3.0f, drop = 4.0f * sag * t * (1.0f - t);
			const FVec3 cur = fvec3(a.x + (b.x - a.x) * t + l.x * u, a.y + 7.72f + (b.y - a.y) * t - drop,
				a.z + (b.z - a.z) * t + l.z * u);
			mb_beam(c->b, prev, cur, 0.018f, wire);
			prev = cur;
		}
	}
}

/* A low stone wall where a village road runs above a drop. */
static void stone_wall(Build *c, const F3DSRail *r)
{
	const FVec3 a = local(c, r->ax, r->ay, r->az), e = local(c, r->bx, r->by, r->bz);
	const float dx = e.x - a.x, dz = e.z - a.z, len = fmaxf(hypotf(dx, dz), 0.1f);
	const float sx = -dz / len * 0.26f, sz = dx / len * 0.26f;
	const F3DSColor stone = RGBF(0.63f, 0.60f, 0.55f), cap = RGBF(0.74f, 0.71f, 0.66f);
	FVec3 k[8] = {
		fvec3(a.x - sx, a.y - 0.4f, a.z - sz), fvec3(e.x - sx, e.y - 0.4f, e.z - sz),
		fvec3(e.x + sx, e.y - 0.4f, e.z + sz), fvec3(a.x + sx, a.y - 0.4f, a.z + sz),
		fvec3(a.x - sx, a.y + 0.78f, a.z - sz), fvec3(e.x - sx, e.y + 0.78f, e.z - sz),
		fvec3(e.x + sx, e.y + 0.78f, e.z + sz), fvec3(a.x + sx, a.y + 0.78f, a.z + sz) };
	mb_hexa(c->b, k, stone, MB_SOLID & ~MB_TOP);
	for (int i = 4; i < 8; ++i) {
		k[i].x += (k[i].x - (a.x + e.x) * 0.5f) * 0.12f;
		k[i].z += (k[i].z - (a.z + e.z) * 0.5f) * 0.0f;
		k[i].y += 0.07f;
	}
	mb_quad(c->b, k[4], k[5], k[6], k[7], fvec3(0.0f, 1.0f, 0.0f), cap);
}

/* A board with a chevron on the outside of a bend. The prop faces the way the
 * driver travels; variant 4 points the arrow to the left, 5 to the right. */
static void chevron_model(Build *c, const F3DSProp *p)
{
	const FVec3 o = local(c, p->x, p->y, p->z);
	const FVec3 fwd = yaw_forward(p->yaw), back = fvec3_scale(fwd, -1.0f);
	const FVec3 right = fvec3(-cosf(p->yaw), 0.0f, sinf(p->yaw));
	const F3DSColor steel = RGBF(0.62f, 0.64f, 0.66f), yellow = RGBF(0.98f, 0.82f, 0.12f), black = RGBF(0.08f, 0.08f, 0.10f);
	mb_cylinder(c->b, fvec3(o.x, o.y - 0.2f, o.z), 0.05f, 0.04f, 2.65f, 5, steel, true);
	const float hc = 2.3f, hw = 0.62f, hh = 0.34f;
#define PT(u, v, off) fvec3(o.x + right.x * (u) + back.x * (off), o.y + (v), o.z + right.z * (u) + back.z * (off))
	mb_quad(c->b, PT(-hw, hc - hh, 0.06f), PT(hw, hc - hh, 0.06f), PT(hw, hc + hh, 0.06f), PT(-hw, hc + hh, 0.06f), back, yellow);
	mb_quad(c->b, PT(-hw, hc - hh, 0.06f), PT(hw, hc - hh, 0.06f), PT(hw, hc + hh, 0.06f), PT(-hw, hc + hh, 0.06f), fwd, steel);
	const float sg = p->variant == 4 ? 1.0f : -1.0f;
	/* Two arms of a chevron: from the tail to the tip and back out. */
	const float au = 0.20f * sg, tu = -0.20f * sg;
	const float arm[2][4] = { { au, hc + 0.22f, tu, hc }, { tu, hc, au, hc - 0.22f } };
	for (int i = 0; i < 2; ++i) {
		const float ux = arm[i][2] - arm[i][0], uy = arm[i][3] - arm[i][1], l = hypotf(ux, uy);
		const float nu = -uy / l * 0.045f, nv = ux / l * 0.045f;
		mb_quad(c->b, PT(arm[i][0] + nu, arm[i][1] + nv, 0.075f), PT(arm[i][2] + nu, arm[i][3] + nv, 0.075f),
			PT(arm[i][2] - nu, arm[i][3] - nv, 0.075f), PT(arm[i][0] - nu, arm[i][1] - nv, 0.075f), back, black);
	}
#undef PT
}

/* Road signs on a post: a limit disc, a warning triangle, a direction board, a diamond. */
static void sign_model(Build *c, const F3DSProp *p)
{
	if (p->variant >= 4) {
		chevron_model(c, p);
		return;
	}
	F3DSBuilding at0 = { 0 };
	at0.x = p->x;
	at0.y = p->y;
	at0.z = p->z;
	at0.yaw = p->yaw;
	const Frame f = { &at0, cosf(p->yaw), sinf(p->yaw) };
	const F3DSColor steel = RGBF(0.62f, 0.64f, 0.66f), white = RGBF(0.97f, 0.96f, 0.92f), red = RGBF(0.82f, 0.10f, 0.08f);
	const float top = p->variant == 2 ? 2.7f : 2.6f;
	const FVec3 o = local(c, p->x, p->y, p->z);
	mb_cylinder(c->b, fvec3(o.x, o.y - 0.2f, o.z), 0.05f, 0.04f, top, 5, steel, true);
	for (int side = -1; side <= 1; side += 2) {
		const float v = side * 0.04f;
		switch (p->variant & 3) {
		case 0: /* limit */
			plate(c, &f, top + 0.15f, 0.42f, 8, 0.39f, v, side, red);
			plate(c, &f, top + 0.15f, 0.31f, 8, 0.39f, v + side * 0.01f, side, white);
			break;
		case 1: /* warning */
			plate(c, &f, top + 0.12f, 0.50f, 3, 1.5708f, v, side, red);
			plate(c, &f, top + 0.10f, 0.33f, 3, 1.5708f, v + side * 0.01f, side, RGBF(0.98f, 0.82f, 0.12f));
			break;
		case 2: { /* direction */
			const FVec3 a = at(c, &f, -0.75f, top - 0.30f, v), b2 = at(c, &f, 0.75f, top - 0.30f, v),
				d = at(c, &f, 0.75f, top + 0.30f, v), e = at(c, &f, -0.75f, top + 0.30f, v);
			mb_quad(c->b, a, b2, d, e, turned(&f, 0.0f, 0.0f, (float)side), RGBF(0.12f, 0.36f, 0.62f));
			const float w = v + side * 0.01f;
			mb_quad(c->b, at(c, &f, -0.62f, top - 0.18f, w), at(c, &f, 0.62f, top - 0.18f, w),
				at(c, &f, 0.62f, top + 0.18f, w), at(c, &f, -0.62f, top + 0.18f, w),
				turned(&f, 0.0f, 0.0f, (float)side), white);
			break;
		}
		default: /* curve */
			plate(c, &f, top + 0.15f, 0.48f, 4, 0.0f, v, side, RGBF(0.98f, 0.82f, 0.12f));
			plate(c, &f, top + 0.15f, 0.30f, 4, 0.0f, v + side * 0.01f, side, RGBF(0.10f, 0.10f, 0.12f));
			break;
		}
	}
}

/* A vending machine: a lit front that faces away from the wall. */
static void vending_model(Build *c, const F3DSProp *p)
{
	static const F3DSColor body[4] = { { 0.80f, 0.14f, 0.12f }, { 0.14f, 0.34f, 0.70f }, { 0.92f, 0.92f, 0.90f },
		{ 0.16f, 0.50f, 0.34f } };
	F3DSBuilding at0 = { 0 };
	at0.x = p->x;
	at0.y = p->y;
	at0.z = p->z;
	at0.yaw = p->yaw;
	const Frame f = { &at0, cosf(p->yaw), sinf(p->yaw) };
	const F3DSColor col = body[p->variant & 3];
	solid_box(c, &f, -0.45f, -0.34f, 0.45f, 0.34f, 0.0f, 1.85f, col, F3DS_WALL_PLAIN);
	solid_box(c, &f, -0.38f, 0.34f, 0.38f, 0.38f, 0.75f, 1.65f, RGBF(0.92f, 0.96f, 1.0f), F3DS_WALL_PLAIN);
	solid_box(c, &f, -0.38f, 0.34f, 0.38f, 0.38f, 0.30f, 0.62f, shade(col, 0.5f), F3DS_WALL_PLAIN);
	solid_box(c, &f, -0.47f, -0.36f, 0.47f, 0.36f, 1.85f, 1.92f, shade(col, 0.8f), F3DS_WALL_PLAIN);
}

/* Bare rock faces over the steepest slopes: strata bands and a jagged outcrop on each patch. */
static void cliffs(Build *c)
{
	const float step = CLIFF_STEP, x0 = c->ox + (float)(c->quad & 1) * HALF_SECTOR, z0 = c->oz + (float)(c->quad >> 1) * HALF_SECTOR;
	const int n = (int)(HALF_SECTOR / step);
	int placed = 0;
	for (int j = 0; j < n && placed < 40; ++j)
		for (int i = 0; i < n && placed < 40; ++i) {
			const float xa = x0 + i * step, za = z0 + j * step, xb = xa + step, zb = za + step;
			F3DSCliffCell cell;
			if (!props_cliff_cell(c->w, xa, za, &cell))
				continue;
			const uint32_t h = cell.hash;
			const F3DSBiome bio = cell.biome;
			const float y00 = cell.y[0], y10 = cell.y[1], y01 = cell.y[2], y11 = cell.y[3], gx = cell.gx, gz = cell.gz;
			if (c->rockLeft < 60u || c->b->count + 9000u >= c->b->capacity)
				break;
			const uint32_t start = c->b->count;
			const float inv = 1.0f / sqrtf(gx * gx + 1.0f + gz * gz);
			const FVec3 nrm = fvec3(-gx * inv, inv, -gz * inv);
			const bool snow = bio == F3DS_BIOME_SNOW;
			const F3DSColor base = snow ? RGBF(0.80f, 0.82f, 0.86f) : bio == F3DS_BIOME_COAST ? RGBF(0.70f, 0.64f, 0.54f) : RGBF(0.50f, 0.47f, 0.43f);
			const float ys[4] = { y00, y10, y01, y11 }, xs[4] = { xa, xb, xa, xb }, zs[4] = { za, za, zb, zb };
			FVec3 v[4];
			for (int k = 0; k < 4; ++k) {
				const float push = 0.25f + 0.35f * (float)((h >> (k * 3)) & 7u) / 7.0f;
				v[k] = fvec3(xs[k] - c->ox + nrm.x * push, ys[k] + nrm.y * push, zs[k] - c->oz + nrm.z * push);
			}
			const FVec3 m0 = fvec3((v[0].x + v[1].x) * 0.5f, (v[0].y + v[1].y) * 0.5f, (v[0].z + v[1].z) * 0.5f),
				m1 = fvec3((v[2].x + v[3].x) * 0.5f, (v[2].y + v[3].y) * 0.5f, (v[2].z + v[3].z) * 0.5f);
			c->b->sun = sector_sun_visibility(c->w, xa + 6.0f, (y00 + y11) * 0.5f + 1.0f, za + 6.0f, c->sun);
			mb_quad(c->b, v[0], m0, m1, v[2], nrm, shade(base, 0.82f + 0.12f * (float)(h & 3u)));
			mb_quad(c->b, m0, v[1], v[3], m1, nrm, shade(base, 1.08f - 0.10f * (float)((h >> 2) & 3u)));
			const FVec3 tip = fvec3((m0.x + m1.x) * 0.5f + nrm.x * 1.3f, (m0.y + m1.y) * 0.5f + nrm.y * 1.3f,
				(m0.z + m1.z) * 0.5f + nrm.z * 1.3f);
			const FVec3 ts[3] = { m0, m1, tip };
			const float uv[6] = { 0.0f, 0.0f, 2.0f, 0.0f, 1.0f, 2.0f };
			mb_tri(c->b, ts, uv, fvec3(nrm.x + 0.3f, nrm.y, nrm.z), shade(base, 1.15f));
			const uint32_t used = c->b->count - start;
			c->rockLeft = c->rockLeft > used ? c->rockLeft - used : 0u;
			++placed;
		}
}

static void part_solid(Build *c)
{
	c->detailLeft = 2400u;
	c->rockLeft = 1200u;
	for_segments(c, bridge_segment, true);
	if (c->lod == SECTOR_LOD0)
		cliffs(c);
	for (int k = 0; k < c->props->propCount; ++k) {
		const F3DSProp *p = &c->props->props[k];
		if (!in_quad(c, p->x, p->z))
			continue;
		const bool fine = c->lod == SECTOR_LOD0;
		const bool wanted = p->kind == F3DS_PROP_ROCK ? fine || p->scale > 1.1f :
			p->kind == F3DS_PROP_BOAT || (fine && (p->kind == F3DS_PROP_HAY ||
			p->kind == F3DS_PROP_LAMP || p->kind == F3DS_PROP_POLE || p->kind == F3DS_PROP_SIGN ||
			p->kind == F3DS_PROP_VENDING || p->kind == F3DS_PROP_CACTUS));
		if (!wanted)
			continue;
		c->b->sun = sector_sun_visibility(c->w, p->x, p->y + 2.0f, p->z, c->sun);
		const FVec3 o = local(c, p->x, p->y, p->z), f = yaw_forward(p->yaw), l = yaw_left(p->yaw);
		switch (p->kind) {
		case F3DS_PROP_ROCK:
			if (fine && c->rockLeft >= 130u && c->b->count + 9000u < c->b->capacity)
				rock_group(c, p);
			else
				rock(c, p);
			break;
		case F3DS_PROP_SIGN:
			if (detail_room(c, 200u)) {
				const uint32_t start = c->b->count;
				sign_model(c, p);
				detail_spent(c, start);
			}
			break;
		case F3DS_PROP_VENDING:
			if (detail_room(c, 200u)) {
				const uint32_t start = c->b->count;
				vending_model(c, p);
				detail_spent(c, start);
			}
			break;
		case F3DS_PROP_CACTUS: {
			/* A ribbed trunk with an arm on each side. */
			const F3DSColor green = RGBF(0.22f, 0.45f, 0.24f);
			const float s = p->scale;
			mb_cylinder(c->b, fvec3(o.x, o.y - 0.1f, o.z), 0.30f * s, 0.26f * s, 2.6f * s, 6, green, true);
			mb_beam(c->b, fvec3(o.x + l.x * 0.25f * s, o.y + 1.2f * s, o.z + l.z * 0.25f * s),
				fvec3(o.x + l.x * 0.95f * s, o.y + 1.4f * s, o.z + l.z * 0.95f * s), 0.15f * s, green);
			mb_beam(c->b, fvec3(o.x + l.x * 0.95f * s, o.y + 1.4f * s, o.z + l.z * 0.95f * s),
				fvec3(o.x + l.x * 0.95f * s, o.y + 2.2f * s, o.z + l.z * 0.95f * s), 0.14f * s, green);
			mb_beam(c->b, fvec3(o.x - l.x * 0.25f * s, o.y + 1.7f * s, o.z - l.z * 0.25f * s),
				fvec3(o.x - l.x * 0.85f * s, o.y + 1.9f * s, o.z - l.z * 0.85f * s), 0.14f * s, green);
			mb_beam(c->b, fvec3(o.x - l.x * 0.85f * s, o.y + 1.9f * s, o.z - l.z * 0.85f * s),
				fvec3(o.x - l.x * 0.85f * s, o.y + 2.5f * s, o.z - l.z * 0.85f * s), 0.13f * s, green);
			break;
		}
		case F3DS_PROP_HAY:
			mb_cylinder(c->b, fvec3(o.x, o.y - 0.15f, o.z), 0.75f * p->scale, 0.70f * p->scale, 1.35f, 7,
				RGBF(0.88f, 0.70f, 0.25f), true);
			break;
		case F3DS_PROP_LAMP: {
			if (detail_room(c, 320u)) {
				const uint32_t start = c->b->count;
				lamp_model(c, p);
				detail_spent(c, start);
				break;
			}
			const F3DSColor iron = RGBF(0.30f, 0.32f, 0.36f);
			mb_beam(c->b, fvec3(o.x, o.y - 0.3f, o.z), fvec3(o.x, o.y + 6.4f, o.z), 0.09f, iron);
			const FVec3 head = fvec3(o.x + f.x * 1.5f, o.y + 6.7f, o.z + f.z * 1.5f);
			mb_beam(c->b, fvec3(o.x, o.y + 6.35f, o.z), head, 0.06f, iron);
			mb_box(c->b, head.x - 0.28f, head.y - 0.12f, head.z - 0.28f, head.x + 0.28f, head.y + 0.08f,
				head.z + 0.28f, RGBF(0.85f, 0.84f, 0.76f), MB_ALL);
			break;
		}
		case F3DS_PROP_POLE: {
			if (detail_room(c, 320u)) {
				const uint32_t start = c->b->count;
				pole_model(c, p);
				if (detail_room(c, 260u))
					pole_wires(c, k);
				detail_spent(c, start);
				break;
			}
			const F3DSColor wood = RGBF(0.40f, 0.32f, 0.25f);
			mb_beam(c->b, fvec3(o.x, o.y - 0.3f, o.z), fvec3(o.x, o.y + 8.0f, o.z), 0.13f, wood);
			mb_beam(c->b, fvec3(o.x - l.x * 1.1f, o.y + 7.4f, o.z - l.z * 1.1f),
				fvec3(o.x + l.x * 1.1f, o.y + 7.4f, o.z + l.z * 1.1f), 0.07f, wood);
			break;
		}
		default: { /* boat */
			static const F3DSColor hull[4] = {
				{ 0.92f, 0.92f, 0.90f }, { 0.20f, 0.42f, 0.72f }, { 0.82f, 0.24f, 0.18f }, { 0.20f, 0.55f, 0.42f } };
			const float s = p->scale;
			const float w0 = 0.7f * s, w1 = 1.15f * s, len = 2.8f * s;
			#define HULL(sd, al, up, wd) fvec3(o.x + l.x * (sd) * (wd) + f.x * (al), o.y + (up), \
				o.z + l.z * (sd) * (wd) + f.z * (al))
			const FVec3 k8[8] = {
				HULL(-1, -len, -0.3f, w0), HULL(1, -len, -0.3f, w0), HULL(1, len * 0.7f, -0.3f, w0 * 0.6f),
				HULL(-1, len * 0.7f, -0.3f, w0 * 0.6f), HULL(-1, -len, 0.65f, w1), HULL(1, -len, 0.65f, w1),
				HULL(1, len, 0.75f, 0.12f), HULL(-1, len, 0.75f, 0.12f) };
			mb_hexa(c->b, k8, hull[p->variant & 3], MB_SOLID);
			const FVec3 cab = HULL(0, -len * 0.45f, 0.65f, 0.0f);
			mb_box(c->b, cab.x - 0.55f * s, cab.y, cab.z - 0.55f * s, cab.x + 0.55f * s, cab.y + 0.9f * s,
				cab.z + 0.55f * s, RGBF(0.94f, 0.93f, 0.88f), MB_SOLID);
			#undef HULL
			break;
		}
		}
	}
	if (c->lod == SECTOR_LOD0)
		for (int k = 0; k < c->props->railCount; ++k)
			if (in_quad(c, c->props->rails[k].ax, c->props->rails[k].az)) {
				if (c->props->rails[k].kind == F3DS_RAIL_WALL)
					stone_wall(c, &c->props->rails[k]);
				else
					rail(c, &c->props->rails[k]);
			}
}

/* -------------------------------------------------------------- shadows -- */

/* A shadow vertex lies on the ground; the shader pushes it away from the sun
 * by "height" metres of cast length, following the slope (gx, gz). */
static void shadow_vertex(Build *c, float x, float y, float z, float gx, float gz, float height,
	float u, float v)
{
	const F3DSColor h = RGBF(clampf(height / 127.5f, 0.0f, 1.0f), 0.0f, 0.0f);
	mb_vertex(c->b, local(c, x, y, z), fvec3(gx, 0.0f, gz), u, v, h);
}

static void building_shadow(Build *c, const F3DSBuilding *bd)
{
	if (bd->kind == F3DS_BUILD_PIER || bd->kind == F3DS_BUILD_TORII)
		return;
	const float co = cosf(bd->yaw), si = sinf(bd->yaw);
	const bool round = bd->kind == F3DS_BUILD_TANK || bd->kind == F3DS_BUILD_CHIMNEY ||
		bd->kind == F3DS_BUILD_LIGHTHOUSE;
	const float k = round ? 0.8f : 1.0f;
	const float h = bd->height * (bd->kind == F3DS_BUILD_HOUSE ? 0.82f : 1.0f);
	float x[4], z[4];
	for (int i = 0; i < 4; ++i) {
		const float u = (i == 1 || i == 2 ? bd->hx : -bd->hx) * k, v = (i >= 2 ? bd->hz : -bd->hz) * k;
		x[i] = bd->x + u * co + v * si;
		z[i] = bd->z - u * si + v * co;
	}
	/* The roof, moved away, and the sweep of each side towards it. */
	static const int top[6] = { 0, 1, 2, 0, 2, 3 };
	for (int i = 0; i < 6; ++i)
		shadow_vertex(c, x[top[i]], bd->y, z[top[i]], 0, 0, h, 0.25f, 0.5f);
	for (int i = 0; i < 4; ++i) {
		const int j = (i + 1) % 4;
		const int corner[6] = { i, j, j, i, j, i };
		const bool raised[6] = { false, false, true, false, true, true };
		for (int n = 0; n < 6; ++n)
			shadow_vertex(c, x[corner[n]], bd->y, z[corner[n]], 0, 0, raised[n] ? h : 0.0f, 0.25f, 0.5f);
	}
}

static void blob_shadow(Build *c, float px, float pz, float half, float nearH, float farH)
{
	const F3DSWorld *w = c->w;
	const float y = world_terrain_height(w, px, pz);
	const float gx = (world_terrain_height(w, px + 4.0f, pz) - world_terrain_height(w, px - 4.0f, pz)) / 8.0f;
	const float gz = (world_terrain_height(w, px, pz + 4.0f) - world_terrain_height(w, px, pz - 4.0f)) / 8.0f;
	static const float cx[6] = { -1, 1, 1, -1, 1, -1 }, cz[6] = { -1, -1, 1, -1, 1, 1 };
	for (int i = 0; i < 6; ++i)
		shadow_vertex(c, px + cx[i] * half, y + gx * cx[i] * half + gz * cz[i] * half, pz + cz[i] * half,
			gx, gz, cx[i] < 0.0f ? nearH : farH, (cx[i] + 1.0f) * 0.25f, (cz[i] + 1.0f) * 0.5f);
}

static void part_shadow(Build *c)
{
	if (c->lod != SECTOR_LOD0)
		return;
	for_buildings(c, building_shadow);
	for_garages(c, building_shadow);
	for (int k = 0; k < c->props->propCount; ++k) {
		const F3DSProp *p = &c->props->props[k];
		if (!in_quad(c, p->x, p->z))
			continue;
		Tree t;
		if (tree_of(p, &t)) {
			/* Deep in a wood the ground is already dark. */
			if (p->flags & F3DS_PROP_DENSE)
				continue;
			if (p->kind == F3DS_PROP_BUSH)
				blob_shadow(c, p->x, p->z, t.width * 0.62f, 0.2f, 0.7f);
			else
				blob_shadow(c, p->x, p->z, t.width * 0.66f, t.height * 0.28f, t.height * 0.74f);
		} else if (p->kind == F3DS_PROP_ROCK) {
			blob_shadow(c, p->x, p->z, p->scale * 1.5f, 0.2f, p->scale);
		} else if (p->kind == F3DS_PROP_CAR) {
			blob_shadow(c, p->x, p->z, 2.6f, 0.3f, 0.9f);
		} else if (p->kind == F3DS_PROP_HAY) {
			blob_shadow(c, p->x, p->z, 1.2f, 0.2f, 1.1f);
		} else if (p->kind == F3DS_PROP_CACTUS) {
			blob_shadow(c, p->x, p->z, 1.0f * p->scale, 0.2f, 1.0f);
		}
	}
}

/* ---------------------------------------------------------------- water -- */

static float water_at(const F3DSWorld *w, int i, int j)
{
	if (i < 0 || j < 0 || i >= w->bn || j >= w->bn)
		return WORLD_DRY;
	const int v = w->water[j * w->bn + i];
	return v == WORLD_NO_WATER ? WORLD_DRY : v * WORLD_HEIGHT_UNIT;
}

/* Water height at a grid corner, borrowed from the neighbours on the banks so
 * that adjacent cells meet without steps. */
static float water_corner(const F3DSWorld *w, int i, int j)
{
	float level = water_at(w, i, j);
	if (level != WORLD_DRY)
		return level;
	for (int dj = -1; dj <= 1; ++dj)
		for (int di = -1; di <= 1; ++di)
			level = fmaxf(level, water_at(w, i + di, j + dj));
	return level;
}

static void part_water(Build *c)
{
	const F3DSWorld *w = c->w;
	const int per = (int)(WORLD_SECTOR / w->biomeCell), half = per / 2;
	const int i0 = c->sx * per + (c->quad & 1) * half, j0 = c->sz * per + (c->quad >> 1) * half;
	const F3DSColor deep = RGBF(0.07f, 0.30f, 0.36f);
	c->b->sun = 1.0f;
	for (int j = j0; j < j0 + half; ++j)
		for (int i = i0; i < i0 + half; ++i) {
			float top = WORLD_DRY;
			for (int k = 0; k < 4; ++k)
				top = fmaxf(top, water_at(w, i + (k & 1), j + (k >> 1)));
			if (top == WORLD_DRY || top < 0.06f)
				continue;
			const float x = i * w->biomeCell - w->half, z = j * w->biomeCell - w->half;
			float lowest = top;
			for (int k = 0; k < 9; ++k)
				lowest = fminf(lowest, world_terrain_height(w, x + (k % 3) * w->biomeCell * 0.5f, z + (k / 3) * w->biomeCell * 0.5f));
			if (lowest >= top - 0.02f)
				continue;
			FVec3 p[4];
			for (int k = 0; k < 4; ++k) {
				const int di = k == 1 || k == 2, dj = k >= 2;
				float level = water_corner(w, i + di, j + dj);
				if (level == WORLD_DRY)
					level = top;
				p[k] = local(c, x + di * w->biomeCell, level + 0.03f, z + dj * w->biomeCell);
			}
			static const int order[6] = { 0, 2, 1, 0, 3, 2 };
			for (int n = 0; n < 6; ++n) {
				const FVec3 q = p[order[n]];
				mb_vertex(c->b, q, fvec3(0.0f, 1.0f, 0.0f), q.x / 256.0f, q.z / 256.0f, deep);
			}
		}
}

/* ----------------------------------------------------------- lamp light -- */

static void part_glow(Build *c)
{
	if (c->lod != SECTOR_LOD0)
		return;
	const F3DSColor amber = RGBF(1.0f, 0.80f, 0.46f);
	for (int k = 0; k < c->props->propCount; ++k) {
		const F3DSProp *p = &c->props->props[k];
		if (p->kind != F3DS_PROP_LAMP || !in_quad(c, p->x, p->z))
			continue;
		const FVec3 f = yaw_forward(p->yaw), o = local(c, p->x + f.x * 1.5f, p->y, p->z + f.z * 1.5f);
		/* Two halos around the bulb and a pool on the ground. */
		for (int q = 0; q < 2; ++q) {
			const float dx = q ? 0.0f : 0.9f, dz = q ? 0.9f : 0.0f, y = o.y + 6.6f;
			mb_quad_uv(c->b, fvec3(o.x - dx, y - 0.9f, o.z - dz), fvec3(o.x + dx, y - 0.9f, o.z + dz),
				fvec3(o.x + dx, y + 0.9f, o.z + dz), fvec3(o.x - dx, y + 0.9f, o.z - dz),
				0.0f, 0.0f, 0.5f, 1.0f, fvec3(0.0f, 0.0f, 1.0f), amber);
		}
		float y[4];
		static const float cx[4] = { -1, 1, 1, -1 }, cz[4] = { -1, -1, 1, 1 };
		for (int n = 0; n < 4; ++n)
			y[n] = world_height(c->w, p->x + f.x * 2.0f + cx[n] * 5.5f, p->z + f.z * 2.0f + cz[n] * 5.5f) + 0.22f;
		const float gx = o.x + f.x * 0.5f, gz = o.z + f.z * 0.5f;
		mb_quad_uv(c->b, fvec3(gx - 5.5f, y[0], gz - 5.5f), fvec3(gx + 5.5f, y[1], gz - 5.5f),
			fvec3(gx + 5.5f, y[2], gz + 5.5f), fvec3(gx - 5.5f, y[3], gz + 5.5f),
			0.0f, 0.0f, 0.5f, 1.0f, fvec3(0.0f, 1.0f, 0.0f), shade(amber, 0.7f));
	}
}

/* On a wet road each lamp draws a long streak along the carriageway, the way a
 * low glance sees it. The disc of the glow texture stretched is the streak. */
static void part_wetglow(Build *c)
{
	if (c->lod != SECTOR_LOD0)
		return;
	const F3DSColor amber = RGBF(1.0f, 0.82f, 0.50f);
	for (int k = 0; k < c->props->propCount; ++k) {
		const F3DSProp *p = &c->props->props[k];
		if (p->kind != F3DS_PROP_LAMP || !in_quad(c, p->x, p->z))
			continue;
		/* The arm points at the road, so the road runs across it. */
		const FVec3 f = yaw_forward(p->yaw), a = yaw_left(p->yaw);
		const float gx = p->x + f.x * 2.6f, gz = p->z + f.z * 2.6f;
		FVec3 q[4];
		static const float along[4] = { -1, 1, 1, -1 }, across[4] = { -1, -1, 1, 1 };
		for (int n = 0; n < 4; ++n) {
			const float x = gx + a.x * 10.0f * along[n] + f.x * 0.55f * across[n];
			const float z = gz + a.z * 10.0f * along[n] + f.z * 0.55f * across[n];
			q[n] = local(c, x, world_height(c->w, x, z) + 0.24f, z);
		}
		mb_quad_uv(c->b, q[0], q[1], q[2], q[3], 0.0f, 0.0f, 0.5f, 1.0f, fvec3(0.0f, 1.0f, 0.0f), amber);
	}
}

/* ------------------------------------------------------------- assembly -- */

bool sector_mesh_build(const F3DSWorld *w, const F3DSSector *props, int sx, int sz, int lod,
	FVec3 sun, F3DSVertex *out, uint32_t capacity, F3DSSectorMesh *m)
{
	return sector_mesh_build_season(w, props, sx, sz, lod, sun, -1, out, capacity, m);
}

bool sector_mesh_build_season(const F3DSWorld *w, const F3DSSector *props, int sx, int sz, int lod,
	FVec3 sun, int seasonStage, F3DSVertex *out, uint32_t capacity, F3DSSectorMesh *m)
{
	memset(m, 0, sizeof(*m));
	m->sx = sx;
	m->sz = sz;
	m->lod = lod;
	m->ox = sx * WORLD_SECTOR - w->half;
	m->oz = sz * WORLD_SECTOR - w->half;
	F3DSBuilder b;
	mb_init(&b, out, capacity);
	terrain(w, &b, lod, m->ox, m->oz, sun);

	static uint16_t indices[TERRAIN_INDICES(TERRAIN0_CELLS)];
	F3DSRange quads[SECTOR_QUADS];
	sector_terrain_indices(lod, indices, quads);
	for (int q = 0; q < SECTOR_QUADS; ++q)
		m->quad[q].terrain = quads[q];

	static void (*const emit[SPART_COUNT])(Build *) = {
		[SPART_ROAD] = part_road, [SPART_BUILDING] = part_building, [SPART_SOLID] = part_solid,
		[SPART_FOLIAGE] = part_foliage, [SPART_SHADOW] = part_shadow, [SPART_WATER] = part_water,
		[SPART_GLOW] = part_glow, [SPART_WETGLOW] = part_wetglow, [SPART_OUTLINE] = part_outline, [SPART_INK] = part_ink,
		[SPART_GROUND] = tunnel_ground_part, [SPART_TUNNEL] = tunnel_inside_part,
		[SPART_TREES] = part_trees
	};
	Build c = { .w = w, .props = props, .b = &b, .m = m, .sx = sx, .sz = sz, .lod = lod,
		.ox = m->ox, .oz = m->oz, .sun = sun };
	F3DSSeasonLook look;
	season_look_stage(seasonStage, &look);
	memcpy(c.seasonFoliage, look.foliage, sizeof(c.seasonFoliage));
	memcpy(c.seasonRoof, look.roof, sizeof(c.seasonRoof));
	c.seasonLeafless = look.leafless;
	c.seasonBlossom = look.blossom;
	/* One part after the other, so that neighbouring quadrants of a part can
	 * be drawn together. */
	for (int part = 0; part < SPART_COUNT; ++part) {
		if (part == SPART_FOLIAGE)
			foliage_prepare(&c);
		for (int q = 0; q < SECTOR_QUADS; ++q) {
			const uint32_t start = b.count;
			c.quad = q;
			b.sun = 1.0f;
			b.factor = 1.0f;
			emit[part](&c);
			m->quad[q].part[part].start = start;
			m->quad[q].part[part].count = part == SPART_TREES ? b.count - start : (b.count - start) / 3 * 3;
		}
	}
	m->vertices = b.count;

	if (lod == SECTOR_LOD0)
		for (int k = 0; k < props->propCount && m->parkedCount < SECTOR_PARKED_MAX; ++k) {
			const F3DSProp *p = &props->props[k];
			if (p->kind != F3DS_PROP_CAR)
				continue;
			m->parked[m->parkedCount++] = (F3DSParked){ p->x, p->y, p->z, p->yaw,
				(uint8_t)(p->variant % F3DS_CAR_COUNT),
				(uint8_t)(hash_2d(5u, (int)p->x, (int)p->z) % F3DS_PAINT_COUNT),
				(uint8_t)((p->flags & F3DS_PROP_WRECK) != 0) };
		}

	/* Bounds of each quadrant. */
	const int n = lod == SECTOR_LOD0 ? TERRAIN0_CELLS : TERRAIN1_CELLS, half = n / 2;
	for (int q = 0; q < SECTOR_QUADS; ++q) {
		float lo[3] = { 1e9f, 1e9f, 1e9f }, hi[3] = { -1e9f, -1e9f, -1e9f };
		#define GROW(v) do { const float p3[3] = { (v)->x, (v)->y, (v)->z }; \
			for (int a = 0; a < 3; ++a) { lo[a] = fminf(lo[a], p3[a]); hi[a] = fmaxf(hi[a], p3[a]); } } while (0)
		for (int j = (q >> 1) * half; j <= (q >> 1) * half + half; ++j)
			for (int i = (q & 1) * half; i <= (q & 1) * half + half; ++i)
				if ((uint32_t)(j * (n + 1) + i) < b.count)
					GROW(&out[j * (n + 1) + i]);
		for (int part = 0; part < SPART_COUNT; ++part) {
			if (part == SPART_SHADOW)
				continue;
			const F3DSRange r = m->quad[q].part[part];
			for (uint32_t v = r.start; v < r.start + r.count; ++v) {
				GROW(&out[v]);
				/* A record stands for a whole tree above its foot. */
				if (part == SPART_TREES)
					hi[1] = fmaxf(hi[1], out[v].y + out[v].v * 0.001f);
			}
		}
		#undef GROW
		F3DSQuad *quad = &m->quad[q];
		quad->cx = (lo[0] + hi[0]) * 0.5f;
		quad->cy = (lo[1] + hi[1]) * 0.5f;
		quad->cz = (lo[2] + hi[2]) * 0.5f;
		quad->radius = 0.5f * sqrtf((hi[0] - lo[0]) * (hi[0] - lo[0]) + (hi[1] - lo[1]) * (hi[1] - lo[1]) +
			(hi[2] - lo[2]) * (hi[2] - lo[2]));
	}
	return !b.overflow;
}

/* ------------------------------------------------------------ far mesh --- */

void far_mesh_build(const F3DSWorld *w, FVec3 sun, F3DSVertex *vertices, uint16_t *indices, F3DSFarMesh *m)
{
	far_mesh_build_season(w, sun, -1, vertices, indices, m);
}

void far_mesh_build_season(const F3DSWorld *w, FVec3 sun, int seasonStage, F3DSVertex *vertices, uint16_t *indices, F3DSFarMesh *m)
{
	/* The whole mesh is drawn with the tint of the season's ground: the tops are divided by it,
	 * so that they come out in the colour of the season's trees. */
	F3DSSeasonLook look;
	season_look_stage(seasonStage, &look);
	const bool seasonal = season_active(&look);
	F3DSBuilder b;
	mb_init(&b, vertices, FAR_VERTICES_MAX);
	const int fp = FAR_PER_SECTOR / w->stride;   /* cells per sector: fewer on the big islands */
	const float step = (float)WORLD_SECTOR / (float)fp;
	const int cells = w->sectors * fp, row = cells + 1;
	for (int j = 0; j <= cells; ++j)
		for (int i = 0; i <= cells; ++i) {
			const float x = i * step - w->half, z = j * step - w->half;
			const float ground = world_terrain_height(w, x, z);
			const float water = world_water_level(w, x, z);
			const float gx = (world_terrain_height(w, x + step, z) -
				world_terrain_height(w, x - step, z)) / (2.0f * step);
			const float gz = (world_terrain_height(w, x, z + step) -
				world_terrain_height(w, x, z - step)) / (2.0f * step);
			float rock, wood;
			F3DSColor c = ground_colour(w, x, z, ground, hypotf(gx, gz), &rock, &wood);
			float y = ground - 0.8f;
			FVec3 normal = fvec3_normalize(fvec3(-gx, 1.0f, -gz));
			if (wood > 0.0f) {
				/* Tree tops, seen from above. */
				const F3DSBiome biome = world_biome(w, x, z);
				F3DSColor tops = biome == F3DS_BIOME_SNOW ? RGBF(0.34f, 0.46f, 0.46f) :
					biome == F3DS_BIOME_BAMBOO ? RGBF(0.34f, 0.48f, 0.14f) :
					biome == F3DS_BIOME_TAIGA ? RGBF(0.10f, 0.24f, 0.14f) : RGBF(0.13f, 0.28f, 0.09f);
				if (seasonal) {
					const F3DSColor bare = RGBF(0.30f, 0.26f, 0.22f), white = RGBF(0.88f, 0.90f, 0.94f);
					const bool conifer = biome == F3DS_BIOME_SNOW || biome == F3DS_BIOME_HIGHLAND || biome == F3DS_BIOME_TAIGA;
					F3DSColor leafy = RGBF(tops.r * look.foliage[0], tops.g * look.foliage[1], tops.b * look.foliage[2]);
					if (!conifer)
						leafy = mix(leafy, bare, look.leafless);
					leafy = mix(leafy, white, look.snow * (conifer ? 0.55f : 0.75f));
					tops = RGBF(clampf(leafy.r / fmaxf(look.ground[0], 0.2f), 0.0f, 1.2f),
						clampf(leafy.g / fmaxf(look.ground[1], 0.2f), 0.0f, 1.2f),
						clampf(leafy.b / fmaxf(look.ground[2], 0.2f), 0.0f, 1.2f));
				}
				c = mix(c, tops, 0.8f * wood);
				c = shade(c, 1.0f + 0.16f * noise2(w->seed ^ 0xC03u, x / 29.0f, z / 29.0f));
				/* Woods stand above the ground. Sector edges stay down so
				 * that no gap opens towards the closer meshes. */
				if (i % fp && j % fp)
					y += wood * (6.0f + 2.5f * noise2(w->seed ^ 0xC04u, x / 90.0f, z / 90.0f));
			}
			/* At kilometres the depth buffer cannot separate a shallow sea
			 * floor from the surface: sink it well out of the way. */
			if (ground < 0.2f && !(water > 0.06f))
				y = fminf(y, -6.0f);
			if (water != WORLD_DRY && water > ground + 0.2f && water > 0.06f) {
				y = water - 0.3f;
				c = RGBF(0.16f, 0.40f, 0.54f);
				rock = 0.0f;
				normal = fvec3(0.0f, 1.0f, 0.0f);
			}
			b.factor = rock;
			b.sun = sector_sun_visibility(w, x, y + 1.0f, z, sun);
			mb_vertex(&b, fvec3(x, y, z), normal, x / 128.0f, z / 128.0f, c);
		}
	uint32_t count = 0;
	for (int sz = 0; sz < w->sectors; ++sz)
		for (int sx = 0; sx < w->sectors; ++sx) {
			const int s = sz * w->sectors + sx;
			float lo = 1e9f, hi = -1e9f;
			for (int j = sz * fp; j <= (sz + 1) * fp; ++j)
				for (int i = sx * fp; i <= (sx + 1) * fp; ++i) {
					lo = fminf(lo, vertices[j * row + i].y);
					hi = fmaxf(hi, vertices[j * row + i].y);
				}
			m->sector[s].start = count;
			m->cy[s] = (lo + hi) * 0.5f;
			m->radius[s] = sqrtf(2.0f * HALF_SECTOR * HALF_SECTOR + 0.25f * (hi - lo) * (hi - lo));
			if (hi > -1.2f)
				for (int j = sz * fp; j < (sz + 1) * fp; ++j)
					for (int i = sx * fp; i < (sx + 1) * fp; ++i) {
						const uint16_t a = (uint16_t)(j * row + i), n = (uint16_t)(a + row);
						const uint16_t tri[6] = { a, n, (uint16_t)(n + 1), a, (uint16_t)(n + 1), (uint16_t)(a + 1) };
						memcpy(&indices[count], tri, sizeof(tri));
						count += 6;
					}
			m->sector[s].count = count - m->sector[s].start;
		}
}
