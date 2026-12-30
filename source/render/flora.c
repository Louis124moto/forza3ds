#include "flora.h"
#include "region.h"
#include <string.h>

enum { CELL_GRASS, CELL_TALL, CELL_DAISY, CELL_POPPY, CELL_LAVENDER, CELL_FERN, CELL_BUSH, CELL_SOLID };
#define CELL 128

static uint32_t mix(uint32_t a)
{
	a ^= a >> 16; a *= 0x7feb352du;
	a ^= a >> 15; a *= 0x846ca68bu;
	return a ^ (a >> 16);
}

static float roll(uint32_t *state)
{
	*state = mix(*state + 0x9e3779b9u);
	return (float)(*state >> 8) / 16777216.0f;
}

static float range(uint32_t *s, float lo, float hi) { return lo + (hi - lo) * roll(s); }

/* ---------------------------------------------------------------- atlas -- */

static void dot(uint8_t *rgba, int cell, float x, float y, float radius, const float c[3])
{
	const int ox = (cell % 4) * CELL, oy = (cell / 4) * CELL;
	for (int j = (int)floorf(y - radius); j <= (int)ceilf(y + radius); ++j)
		for (int i = (int)floorf(x - radius); i <= (int)ceilf(x + radius); ++i) {
			/* A clear border keeps neighbouring cells out of the mipmaps. */
			if (i < 2 || j < 0 || i >= CELL - 2 || j >= CELL - 2 || hypotf((float)i - x, (float)j - y) > radius)
				continue;
			uint8_t *p = rgba + 4 * ((size_t)(oy + j) * F3DS_FLORA_ATLAS_W + (size_t)(ox + i));
			for (int k = 0; k < 3; ++k)
				p[k] = (uint8_t)clampf(c[k], 0.0f, 255.0f);
			p[3] = 255;
		}
}

/* A curved stroke tapering to its end, darker at the foot. */
static void stroke(uint8_t *rgba, int cell, float x, float y, float tx, float ty, float bend, float width,
	const float c[3])
{
	const int steps = 2 * (int)hypotf(tx - x, ty - y) + 2;
	for (int i = 0; i <= steps; ++i) {
		const float t = (float)i / (float)steps;
		const float px = x + (tx - x) * t + bend * t * t, py = y + (ty - y) * t;
		const float light = 0.62f + 0.5f * t;
		const float shade[3] = { c[0] * light, c[1] * light, c[2] * light };
		dot(rgba, cell, px, py, fmaxf(width * (1.0f - 0.85f * t), 0.7f), shade);
	}
}

static void blades(uint8_t *rgba, int cell, uint32_t *s, int count, float tallest, float width)
{
	for (int i = 0; i < count; ++i) {
		const float x = range(s, 24.0f, 104.0f), h = tallest * range(s, 0.45f, 1.0f);
		const float shade = range(s, 0.75f, 1.2f);
		const float c[3] = { 104.0f * shade, 150.0f * shade, 52.0f * shade };
		stroke(rgba, cell, x, 0.0f, x + range(s, -16.0f, 16.0f), h, range(s, -24.0f, 24.0f), width, c);
	}
}

static void flowers(uint8_t *rgba, int cell, uint32_t *s, const float petal[3], const float heart[3],
	bool spike)
{
	blades(rgba, cell, s, 16, 52.0f, 2.4f);
	for (int i = 0; i < 9; ++i) {
		const float x = range(s, 22.0f, 106.0f), h = range(s, 48.0f, 108.0f);
		const float stem[3] = { 80.0f, 124.0f, 44.0f };
		stroke(rgba, cell, 64.0f + (x - 64.0f) * 0.5f, 0.0f, x, h, 0.0f, 1.6f, stem);
		if (spike) {
			for (int k = 0; k < 9; ++k)
				dot(rgba, cell, x + range(s, -3.0f, 3.0f), h - (float)k * 4.0f + 8.0f, 4.0f - 0.2f * (float)(8 - k),
					petal);
		} else {
			for (int k = 0; k < 7; ++k) {
				const float a = (float)k * 0.898f;
				dot(rgba, cell, x + 6.0f * cosf(a), h + 6.0f * sinf(a), 4.2f, petal);
			}
			dot(rgba, cell, x, h, 3.6f, heart);
		}
	}
}

void flora_paint(uint8_t *rgba)
{
	memset(rgba, 0, (size_t)F3DS_FLORA_ATLAS_W * F3DS_FLORA_ATLAS_H * 4u);
	uint32_t s = 4177u;
	blades(rgba, CELL_GRASS, &s, 70, 104.0f, 3.2f);
	blades(rgba, CELL_TALL, &s, 44, 120.0f, 2.8f);
	for (int i = 0; i < 12; ++i) {   /* seed heads */
		const float x = range(&s, 24.0f, 104.0f), h = range(&s, 82.0f, 116.0f);
		const float c[3] = { 190.0f, 176.0f, 104.0f };
		stroke(rgba, CELL_TALL, 64.0f + (x - 64.0f) * 0.4f, 0.0f, x, h, 0.0f, 1.3f, c);
		for (int k = 0; k < 6; ++k)
			dot(rgba, CELL_TALL, x + range(&s, -2.0f, 2.0f), h - (float)k * 3.0f, 2.6f, c);
	}
	static const float white[3] = { 244, 244, 236 }, yellow[3] = { 246, 196, 40 }, red[3] = { 218, 44, 32 },
		black[3] = { 40, 24, 22 }, violet[3] = { 142, 98, 204 };
	flowers(rgba, CELL_DAISY, &s, white, yellow, false);
	flowers(rgba, CELL_POPPY, &s, red, black, false);
	flowers(rgba, CELL_LAVENDER, &s, violet, violet, true);
	/* A fern frond: a midrib with leaflets getting shorter towards the tip. */
	const float rib[3] = { 66.0f, 108.0f, 38.0f }, leaf[3] = { 74.0f, 140.0f, 50.0f };
	stroke(rgba, CELL_FERN, 64.0f, 0.0f, 64.0f, 122.0f, 0.0f, 2.6f, rib);
	for (int y = 8; y < 116; y += 8) {
		const float reach = 46.0f * (1.0f - (float)y / 132.0f);
		stroke(rgba, CELL_FERN, 64.0f, (float)y, 64.0f - reach, (float)y + 14.0f, 0.0f, 4.4f, leaf);
		stroke(rgba, CELL_FERN, 64.0f, (float)y, 64.0f + reach, (float)y + 14.0f, 0.0f, 4.4f, leaf);
	}
	/* A bush: leaves filling a dome. */
	for (int i = 0; i < 520; ++i) {
		const float x = range(&s, 4.0f, 124.0f), y = range(&s, 3.0f, 122.0f);
		const float dx = (x - 64.0f) / 60.0f, dy = (y - 40.0f) / 82.0f;
		if (dx * dx + dy * dy > 1.0f)
			continue;
		const float shade = range(&s, 0.7f, 1.15f) * (0.65f + 0.45f * y / 128.0f);
		const float c[3] = { 74.0f * shade, 128.0f * shade, 46.0f * shade };
		dot(rgba, CELL_BUSH, x, y, range(&s, 3.5f, 6.5f), c);
	}
	for (int y = 0; y < CELL; ++y)
		memset(rgba + 4 * ((size_t)(CELL + y) * F3DS_FLORA_ATLAS_W + 3u * CELL), 255, CELL * 4);
}

/* --------------------------------------------------------------- models -- */

static void cell_uv(int cell, float a, float b, float *u, float *v)
{
	*u = ((float)((cell % 4) * CELL) + 1.0f + a * (CELL - 2)) / F3DS_FLORA_ATLAS_W;
	*v = ((float)((cell / 4) * CELL) + 0.5f + b * (CELL - 2)) / F3DS_FLORA_ATLAS_H;
}

/* A leaf card from its two foot corners to its two top corners. */
static void card(F3DSBuilder *m, int cell, FVec3 a, FVec3 b, FVec3 c, FVec3 d, FVec3 n)
{
	float u0, v0, u1, v1;
	cell_uv(cell, 0.0f, 0.0f, &u0, &v0);
	cell_uv(cell, 1.0f, 1.0f, &u1, &v1);
	const F3DSColor root = RGBF(0.62f, 0.66f, 0.62f), tip = RGBF(1.0f, 1.0f, 1.0f);
	mb_vertex(m, a, n, u0, v0, root);
	mb_vertex(m, b, n, u1, v0, root);
	mb_vertex(m, c, n, u1, v1, tip);
	mb_vertex(m, a, n, u0, v0, root);
	mb_vertex(m, c, n, u1, v1, tip);
	mb_vertex(m, d, n, u0, v1, tip);
}

/* An upright card turned by "angle", its top leaning by (lx, lz). */
static void upright(F3DSBuilder *m, int cell, float x, float z, float width, float height, float angle,
	float lx, float lz)
{
	const float hx = 0.5f * width * cosf(angle), hz = 0.5f * width * sinf(angle);
	/* Lit mostly from above, like the ground they grow on. */
	const FVec3 n = fvec3_normalize(fvec3(-hz * 0.4f, 1.0f, hx * 0.4f));
	card(m, cell, fvec3(x - hx, 0.0f, z - hz), fvec3(x + hx, 0.0f, z + hz),
		fvec3(x + hx + lx, height, z + hz + lz), fvec3(x - hx + lx, height, z - hz + lz), n);
}

/* Two crossed cards. */
static void tuft(F3DSBuilder *m, uint32_t *s, int cell, float x, float z, float width, float height)
{
	const float a = range(s, 0.0f, 3.14159f), lx = range(s, -0.1f, 0.1f), lz = range(s, -0.1f, 0.1f);
	upright(m, cell, x, z, width, height, a, lx, lz);
	upright(m, cell, x, z, width, height, a + 1.5708f, lx, lz);
}

/* Fronds arching out of one point. */
static void fern(F3DSBuilder *m, uint32_t *s, float x, float z, float reach, int fronds)
{
	const float turn = range(s, 0.0f, 6.2831853f);
	for (int i = 0; i < fronds; ++i) {
		const float a = turn + 6.2831853f * (float)i / (float)fronds;
		const float dx = cosf(a), dz = sinf(a), w = 0.2f * reach;
		const float h = reach * range(s, 0.55f, 0.85f);
		const FVec3 n = fvec3_normalize(fvec3(dx * 0.3f, 1.0f, dz * 0.3f));
		card(m, CELL_FERN, fvec3(x + dz * w * 0.4f, 0.02f, z - dx * w * 0.4f),
			fvec3(x - dz * w * 0.4f, 0.02f, z + dx * w * 0.4f),
			fvec3(x + dx * reach - dz * w, h, z + dz * reach + dx * w),
			fvec3(x + dx * reach + dz * w, h, z + dz * reach - dx * w), n);
	}
}

/* A place of the patch: stratified, so that any first part of the list still
 * covers the whole square (the density setting draws a prefix). */
static void spot(uint32_t *s, int i, float *x, float *z)
{
	const float half = 0.5f * F3DS_FLORA_PATCH;
	const float gx = fmodf(0.5f + 0.7548777f * (float)i, 1.0f), gz = fmodf(0.5f + 0.5698403f * (float)i, 1.0f);
	*x = -half + gx * F3DS_FLORA_PATCH + range(s, -0.18f, 0.18f);
	*z = -half + gz * F3DS_FLORA_PATCH + range(s, -0.18f, 0.18f);
}

static void patch(F3DSBuilder *m, int type, int level)
{
	uint32_t s = 9001u + (uint32_t)type * 131u;
	const bool far = level != 0;
	const int count = far ? 11 : 34;
	const float wide = far ? 1.75f : 1.0f;
	float x, z;
	if (type == F3DS_FLORA_FOREST) {
		for (int i = 0; i < (far ? 2 : 4); ++i) {
			spot(&s, i + 40, &x, &z);
			fern(m, &s, x, z, range(&s, 0.6f, 0.9f), far ? 3 : 5);
		}
		for (int i = 0; i < 2; ++i) {
			spot(&s, i + 7, &x, &z);
			const float h = range(&s, 0.75f, 1.15f), a = range(&s, 0.0f, 3.14f);
			upright(m, CELL_BUSH, x, z, h * 1.3f, h, a, 0.0f, 0.0f);
			upright(m, CELL_BUSH, x, z, h * 1.3f, h, a + 1.5708f, 0.0f, 0.0f);
		}
	}
	for (int i = 0; i < count; ++i) {
		spot(&s, i, &x, &z);
		const bool tall = i % 3 == 0;
		int cell = tall ? CELL_TALL : CELL_GRASS;
		float width = 0.6f, height = tall ? range(&s, 0.75f, 1.1f) : range(&s, 0.42f, 0.66f);
		if (type == F3DS_FLORA_SHORT) {
			cell = CELL_GRASS;
			height = range(&s, 0.18f, 0.34f);
		} else if (type == F3DS_FLORA_FOREST) {
			if (i >= count / 2)
				break;
			height *= 0.7f;
		} else if (type >= F3DS_FLORA_DAISY && type <= F3DS_FLORA_LAVENDER) {
			/* A carpet: two plants in three are flowers, the grass stays low. */
			if (i % 3 != 2) {
				cell = CELL_DAISY + type - F3DS_FLORA_DAISY;
				height = range(&s, 0.34f, 0.52f);
				width = 0.66f;
			} else {
				height = range(&s, 0.3f, 0.5f);
				cell = CELL_GRASS;
			}
		}
		tuft(m, &s, cell, x, z, width * wide, height);
	}
}

/* A flat shaded box in one colour, on the white cell of the atlas. */
static void box(F3DSBuilder *m, float x0, float y0, float z0, float x1, float y1, float z1, F3DSColor c)
{
	const uint32_t first = m->count;
	mb_box(m, x0, y0, z0, x1, y1, z1, c, MB_ALL);
	float u, v;
	cell_uv(CELL_SOLID, 0.5f, 0.5f, &u, &v);
	for (uint32_t i = first; i < m->count; ++i) {
		m->data[i].u = (int16_t)(u * F3DS_UV_ONE);
		m->data[i].v = (int16_t)(v * F3DS_UV_ONE);
	}
}

/* Head towards +z. "graze" lowers it to the grass. */
static void animal(F3DSBuilder *m, int kind, bool graze)
{
	static const F3DSColor hide[3] = { RGBF(0.92f, 0.90f, 0.86f), RGBF(0.90f, 0.88f, 0.82f), RGBF(0.55f, 0.36f, 0.20f) },
		dark[3] = { RGBF(0.13f, 0.11f, 0.10f), RGBF(0.16f, 0.14f, 0.13f), RGBF(0.34f, 0.22f, 0.13f) };
	static const float len[3] = { 1.9f, 1.15f, 1.35f }, wide[3] = { 0.72f, 0.58f, 0.42f },
		leg[3] = { 0.68f, 0.38f, 0.82f }, deep[3] = { 0.72f, 0.55f, 0.48f };
	const float l = 0.5f * len[kind], w = 0.5f * wide[kind], g = leg[kind], top = g + deep[kind];
	box(m, -w, g, -l, w, top, l, hide[kind]);
	for (int i = 0; i < 4; ++i) {
		const float x = (i & 1) ? w - 0.07f : -w + 0.07f, z = (i & 2) ? l - 0.12f : -l + 0.12f;
		box(m, x - 0.06f, 0.0f, z - 0.07f, x + 0.06f, g + 0.02f, z + 0.07f, dark[kind]);
	}
	const float head = graze ? 0.28f : top + (kind == F3DS_ANIMAL_DEER ? 0.42f : 0.1f);
	const float hw = 0.42f * w + 0.03f;
	/* Neck, then head. */
	box(m, -hw * 0.7f, graze ? head : top - 0.3f, l - 0.06f, hw * 0.7f, graze ? top - 0.1f : head + 0.05f,
		l + 0.22f, hide[kind]);
	box(m, -hw, head - 0.12f, l + 0.14f, hw, head + 0.18f, l + 0.55f, kind == F3DS_ANIMAL_SHEEP ? dark[kind] : hide[kind]);
	box(m, -hw * 0.65f, head - 0.11f, l + 0.55f, hw * 0.65f, head + 0.06f, l + 0.68f, dark[kind]);
	box(m, -hw - 0.1f, head + 0.14f, l + 0.2f, -hw + 0.02f, head + 0.22f, l + 0.3f, dark[kind]);
	box(m, hw - 0.02f, head + 0.14f, l + 0.2f, hw + 0.1f, head + 0.22f, l + 0.3f, dark[kind]);
	if (kind == F3DS_ANIMAL_COW) {
		/* Patches of the hide. */
		box(m, -w - 0.012f, g + 0.22f, -l * 0.55f, w + 0.012f, top + 0.012f, -l * 0.05f, dark[kind]);
		box(m, -w - 0.012f, g + 0.1f, l * 0.35f, w + 0.012f, top - 0.2f, l * 0.75f, dark[kind]);
	} else if (kind == F3DS_ANIMAL_DEER && !graze) {
		for (int side = -1; side <= 1; side += 2) {
			const float x = (float)side * hw * 0.8f;
			box(m, x - 0.02f, head + 0.18f, l + 0.24f, x + 0.02f, head + 0.56f, l + 0.28f, dark[kind]);
			box(m, x - 0.02f, head + 0.36f, l + 0.28f, x + 0.02f, head + 0.4f, l + 0.46f, dark[kind]);
		}
	}
}

/* Wings at one point of their beat, head towards +z. */
static void bird(F3DSBuilder *m, int pose)
{
	const float a = 0.75f * sinf(6.2831853f * (float)pose / F3DS_BIRD_POSES);
	float u, v;
	cell_uv(CELL_SOLID, 0.5f, 0.5f, &u, &v);
	const F3DSColor body = RGBF(0.16f, 0.16f, 0.18f), tip = RGBF(0.30f, 0.30f, 0.33f);
	const FVec3 up = fvec3(0.0f, 1.0f, 0.0f);
	const FVec3 nose = fvec3(0.0f, 0.0f, 0.22f), tail = fvec3(0.0f, 0.0f, -0.24f);
	for (int side = -1; side <= 1; side += 2) {
		const FVec3 elbow = fvec3((float)side * 0.34f * cosf(a), 0.34f * sinf(a), 0.02f);
		const FVec3 end = fvec3_add(elbow, fvec3((float)side * 0.36f * cosf(a * 1.6f), 0.36f * sinf(a * 1.6f), -0.12f));
		mb_vertex(m, nose, up, u, v, body);
		mb_vertex(m, elbow, up, u, v, body);
		mb_vertex(m, tail, up, u, v, body);
		mb_vertex(m, elbow, up, u, v, body);
		mb_vertex(m, end, up, u, v, tip);
		mb_vertex(m, fvec3(elbow.x, elbow.y, -0.16f), up, u, v, body);
	}
}

bool flora_build(F3DSFloraLib *lib, F3DSVertex *data, uint32_t capacity)
{
	F3DSBuilder m;
	mb_init(&m, data, capacity);
	for (int t = 0; t < F3DS_FLORA_TYPES; ++t)
		for (int level = 0; level < 2; ++level) {
			const uint32_t first = m.count;
			patch(&m, t, level);
			lib->patch[t][level] = mb_since(&m, first);
		}
	for (int k = 0; k < F3DS_ANIMAL_KINDS; ++k)
		for (int graze = 0; graze < 2; ++graze) {
			const uint32_t first = m.count;
			animal(&m, k, graze != 0);
			lib->animal[k][graze] = mb_since(&m, first);
		}
	for (int p = 0; p < F3DS_BIRD_POSES; ++p) {
		const uint32_t first = m.count;
		bird(&m, p);
		lib->bird[p] = mb_since(&m, first);
	}
	lib->count = m.count;
	return !m.overflow;
}

/* -------------------------------------------------------------- terrain -- */

void flora_reset(F3DSFlora *f)
{
	memset(f->cell, 0, sizeof(f->cell));
	memset(f->herd, 0, sizeof(f->herd));
}

static bool grows(F3DSBiome b)
{
	switch (b) {
	case F3DS_BIOME_COAST: case F3DS_BIOME_PLAIN: case F3DS_BIOME_FARM: case F3DS_BIOME_FOREST:
	case F3DS_BIOME_HIGHLAND: case F3DS_BIOME_VILLAGE: case F3DS_BIOME_TAIGA:
		return true;
	default:
		return false;
	}
}

/* Smooth noise, 0..1, of features about "size" metres across. */
static float noise(uint32_t seed, float x, float z, float size)
{
	x /= size;
	z /= size;
	const int ix = (int)floorf(x), iz = (int)floorf(z);
	float tx = x - (float)ix, tz = z - (float)iz;
	tx = tx * tx * (3.0f - 2.0f * tx);
	tz = tz * tz * (3.0f - 2.0f * tz);
	float v[4];
	for (int i = 0; i < 4; ++i)
		v[i] = (float)(mix(seed ^ mix((uint32_t)(ix + (i & 1)) * 73856093u ^ (uint32_t)(iz + (i >> 1)) * 19349663u)) >> 8) /
			16777216.0f;
	return (v[0] + (v[1] - v[0]) * tx) * (1.0f - tz) + (v[2] + (v[3] - v[2]) * tx) * tz;
}

static bool dry(const F3DSWorld *w, float x, float z)
{
	const float water = world_water_level(w, x, z);
	return water == WORLD_DRY || water < world_terrain_height(w, x, z) - 0.05f;
}

static void survey(const F3DSWorld *w, F3DSFloraCell *c)
{
	c->type = F3DS_FLORA_NONE;
	const float x = ((float)c->cx + 0.5f) * F3DS_FLORA_PATCH, z = ((float)c->cz + 0.5f) * F3DS_FLORA_PATCH;
	const F3DSBiome biome = world_biome(w, x, z);
	if (!grows(biome) || !dry(w, x, z))
		return;
	F3DSRoadHit hit;
	/* Right up to the verge: the patch stops half its side short of its middle. */
	if (world_road_nearest(w, x, z, 16.0f, &hit) && hit.distance - hit.half < 2.0f)
		return;
	const float h = 0.5f * F3DS_FLORA_PATCH;
	const float a = world_terrain_height(w, x - h, z - h), b = world_terrain_height(w, x + h, z - h),
		d = world_terrain_height(w, x - h, z + h), e = world_terrain_height(w, x + h, z + h);
	/* Broken ground: a flat patch would float or sink. */
	if (fabsf(a + e - b - d) > 0.9f)
		return;
	c->y = 0.25f * (a + b + d + e) - 0.05f;
	c->slopeX = (b + e - a - d) / (2.0f * F3DS_FLORA_PATCH);
	c->slopeZ = (d + e - a - b) / (2.0f * F3DS_FLORA_PATCH);
	const uint32_t hash = mix(w->seed ^ mix((uint32_t)c->cx * 73856093u ^ (uint32_t)c->cz * 19349663u));
	c->turn = (uint8_t)(hash & 3u);
	const float shade = 0.86f + 0.28f * (float)((hash >> 8) & 255u) / 255.0f;
	float leaf[3] = { 1.0f, 1.0f, 1.0f };
	if (w->regions) {
		const F3DSRegionStyle style = region_style(w->regions, x, z);
		memcpy(leaf, style.foliage, sizeof(leaf));
	}
	for (int k = 0; k < 3; ++k)
		c->tint[k] = (uint8_t)clampf(100.0f * shade * leaf[k], 0.0f, 255.0f);
	if (biome == F3DS_BIOME_FOREST || biome == F3DS_BIOME_TAIGA)
		c->type = noise(w->seed, x, z, 14.0f) > 0.45f ? F3DS_FLORA_FOREST : F3DS_FLORA_MEADOW;
	else if (noise(w->seed ^ 0xF10Bu, x, z, 34.0f) > 0.62f)
		c->type = (uint8_t)(F3DS_FLORA_DAISY + (int)(noise(w->seed ^ 0xC01u, x, z, 70.0f) * 2.999f));
	else if (biome == F3DS_BIOME_HIGHLAND || biome == F3DS_BIOME_VILLAGE)
		c->type = F3DS_FLORA_SHORT;
	else
		c->type = F3DS_FLORA_MEADOW;
}

const F3DSFloraCell *flora_cell(F3DSFlora *f, const F3DSWorld *w, int cx, int cz)
{
	F3DSFloraCell *c = &f->cell[(cz & (F3DS_FLORA_CACHE - 1)) * F3DS_FLORA_CACHE + (cx & (F3DS_FLORA_CACHE - 1))];
	if (c->valid && c->cx == cx && c->cz == cz)
		return c;
	if (f->budget <= 0)
		return NULL;
	--f->budget;
	c->cx = cx;
	c->cz = cz;
	c->valid = 1;
	survey(w, c);
	return c;
}

/* -------------------------------------------------------------- animals -- */

static bool pasture(const F3DSWorld *w, float x, float z, float clear)
{
	F3DSRoadHit hit;
	return grows(world_biome(w, x, z)) && world_biome(w, x, z) != F3DS_BIOME_VILLAGE && dry(w, x, z) &&
		!(world_road_nearest(w, x, z, clear + 8.0f, &hit) && hit.distance - hit.half < clear);
}

F3DSHerd *flora_herd(F3DSFlora *f, const F3DSWorld *w, int cx, int cz)
{
	F3DSHerd *h = &f->herd[(cz & (F3DS_HERD_CACHE - 1)) * F3DS_HERD_CACHE + (cx & (F3DS_HERD_CACHE - 1))];
	if (h->valid && h->cx == cx && h->cz == cz)
		return h;
	memset(h, 0, sizeof(*h));
	h->cx = cx;
	h->cz = cz;
	h->valid = 1;
	uint32_t s = w->seed ^ mix((uint32_t)cx * 2654435761u ^ (uint32_t)cz * 40503u);
	const float x = ((float)cx + 0.3f + 0.4f * roll(&s)) * F3DS_ANIMAL_CELL;
	const float z = ((float)cz + 0.3f + 0.4f * roll(&s)) * F3DS_ANIMAL_CELL;
	if (roll(&s) > 0.45f || !pasture(w, x, z, 14.0f))
		return h;
	const F3DSBiome b = world_biome(w, x, z);
	h->kind = b == F3DS_BIOME_FOREST || b == F3DS_BIOME_TAIGA ? F3DS_ANIMAL_DEER :
		b == F3DS_BIOME_HIGHLAND || roll(&s) < 0.4f ? F3DS_ANIMAL_SHEEP : F3DS_ANIMAL_COW;
	const int wanted = 2 + (int)(roll(&s) * 2.99f);
	for (int i = 0; i < wanted; ++i) {
		F3DSAnimal *a = &h->animal[h->count];
		a->x = x + range(&s, -9.0f, 9.0f);
		a->z = z + range(&s, -9.0f, 9.0f);
		a->yaw = range(&s, 0.0f, 6.2831853f);
		if (pasture(w, a->x, a->z, 9.0f))
			++h->count;
	}
	return h;
}

void flora_scare(F3DSHerd *herd, const F3DSWorld *w, float x, float z, float speed, float dt)
{
	for (int i = 0; i < herd->count; ++i) {
		F3DSAnimal *a = &herd->animal[i];
		const float dx = a->x - x, dz = a->z - z, d = hypotf(dx, dz);
		if (d < 14.0f && fabsf(speed) > 1.5f) {
			a->panic = 2.5f;
			a->yaw = atan2f(dx, dz);
		}
		if (a->panic <= 0.0f)
			continue;
		a->panic -= dt;
		const float step = (herd->kind == F3DS_ANIMAL_DEER ? 9.0f : 4.5f) * dt;
		const float nx = a->x + sinf(a->yaw) * step, nz = a->z + cosf(a->yaw) * step;
		/* Never into the water; turn aside instead. */
		if (dry(w, nx, nz)) {
			a->x = nx;
			a->z = nz;
		} else {
			a->yaw += 1.3f;
		}
	}
}
