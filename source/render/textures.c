#include "textures.h"
#include <stdlib.h>
#include <string.h>
#include "noise.h"
#include "rng.h"
#include "world.h"

static const F3DSTextureInfo info[F3DS_TEX_COUNT] = {
	[F3DS_TEX_WHITE]    = { 8, 8, F3DS_FMT_RGB565, 1, 1, 1 },
	[F3DS_TEX_GROUND]   = { 512, 512, F3DS_FMT_RGB565, 7, 1, 1 },
	[F3DS_TEX_ROCK]     = { 512, 512, F3DS_FMT_RGB565, 7, 1, 1 },
	/* Wide and short on purpose: see road_column(). */
	[F3DS_TEX_ROAD]     = { 1024, 32, F3DS_FMT_RGB565, 3, 0, 1 },
	[F3DS_TEX_BUILDING] = { 512, 128, F3DS_FMT_RGB5A1, 4, 0, 1 },
	[F3DS_TEX_FOLIAGE]  = { 512, 256, F3DS_FMT_RGBA4, 4, 0, 0 },
	[F3DS_TEX_WATER]    = { 128, 128, F3DS_FMT_RGB565, 5, 1, 1 },
	[F3DS_TEX_ENV]      = { 128, 128, F3DS_FMT_RGB565, 1, 0, 0 },
	[F3DS_TEX_SPRITE]   = { 128, 64, F3DS_FMT_A8, 1, 0, 0 },
	[F3DS_TEX_CLOUD]    = { 256, 256, F3DS_FMT_A8, 5, 1, 1 },
	[F3DS_TEX_FOG]      = { 128, 32, F3DS_FMT_RGBA8, 1, 0, 0 },
	[F3DS_TEX_ASPHALT]  = { 256, 256, F3DS_FMT_RGBA8, 6, 1, 1 },
};

const F3DSTextureInfo *texture_info(F3DSTextureId id)
{
	return &info[(unsigned)id < F3DS_TEX_COUNT ? id : 0];
}

int texture_bytes_per_pixel(int format)
{
	return format == F3DS_FMT_A8 ? 1 : format == F3DS_FMT_RGBA8 ? 4 : 2;
}

typedef struct { uint8_t *px; int width, height; unsigned look; } Image;

static const uint8_t *s_photo[F3DS_TEX_COUNT];
static size_t s_photoSize[F3DS_TEX_COUNT];

void texture_set_photo(F3DSTextureId id, const uint8_t *data, size_t size)
{
	if ((unsigned)id < F3DS_TEX_COUNT) {
		s_photo[id] = data;
		s_photoSize[id] = size;
	}
}

static bool flat(const Image *im) { return (im->look & F3DS_LOOK_CEL) != 0; }
/* Share of the grain kept: the cel style is nearly smooth. */
static float grain(const Image *im) { return flat(im) ? 0.12f : 1.0f; }
/* A flat step from 0 to 1 around "edge", about one texel soft. */
static float cut(float v, float edge) { return smoothstepf((v - edge) / 0.03f + 0.5f); }

static uint8_t byte(float v) { return (uint8_t)(clampf(v, 0.0f, 1.0f) * 255.0f + 0.5f); }

static void put(Image *im, int x, int y, float r, float g, float b, float a)
{
	if (x < 0 || y < 0 || x >= im->width || y >= im->height)
		return;
	uint8_t *p = &im->px[4 * (y * im->width + x)];
	p[0] = byte(r);
	p[1] = byte(g);
	p[2] = byte(b);
	p[3] = byte(a);
}

static void grey(Image *im, int x, int y, float v) { put(im, x, y, v, v, v, 1.0f); }

/* Paints over what is there, mixing by "amount", and keeps the texel opaque. */
static void mix(Image *im, int x, int y, float r, float g, float b, float amount)
{
	if (x < 0 || y < 0 || x >= im->width || y >= im->height)
		return;
	const uint8_t *p = &im->px[4 * (y * im->width + x)];
	put(im, x, y, lerpf(p[0] / 255.0f, r, amount), lerpf(p[1] / 255.0f, g, amount),
		lerpf(p[2] / 255.0f, b, amount), 1.0f);
}

static float random01(uint32_t seed, int x, int y)
{
	return (float)(hash_2d(seed, x, y) >> 8) * (1.0f / 16777216.0f);
}

/* Value noise that wraps every "cells" lattice steps. */
static float tile_noise(uint32_t seed, float x, float y, int cells)
{
	const int ix = (int)floorf(x), iy = (int)floorf(y);
	const float fx = x - ix, fy = y - iy;
	const float u = fx * fx * (3.0f - 2.0f * fx), v = fy * fy * (3.0f - 2.0f * fy);
	const int x0 = ((ix % cells) + cells) % cells, y0 = ((iy % cells) + cells) % cells;
	const int x1 = (x0 + 1) % cells, y1 = (y0 + 1) % cells;
	return lerpf(lerpf(random01(seed, x0, y0), random01(seed, x1, y0), u),
		lerpf(random01(seed, x0, y1), random01(seed, x1, y1), u), v);
}

/* Octaves of wrapping noise over a square or rectangular tile, about 0..1. */
static float tile_fbm(uint32_t seed, float u, float v, int cells, int octaves)
{
	float sum = 0.0f, amp = 1.0f, norm = 0.0f;
	for (int i = 0; i < octaves; ++i) {
		sum += amp * tile_noise(seed + (uint32_t)i * 77u, u * cells, v * cells, cells);
		norm += amp;
		amp *= 0.55f;
		cells *= 2;
	}
	return sum / norm;
}

/* ------------------------------------------------------------- grounds -- */

static void paint_ground_old(Image *im)
{
	const int sc = im->width / 128, area = sc * sc; /* painted for 128: details scale with it */
	if (flat(im)) {
		/* Three soft shades in wide patches and a few strokes of grass. */
		for (int y = 0; y < im->height; ++y)
			for (int x = 0; x < im->width; ++x) {
				const float n = tile_fbm(11, (float)x / im->width, (float)y / im->height, 4, 3);
				const float s = 0.465f + 0.040f * cut(n, 0.43f) + 0.040f * cut(n, 0.57f);
				put(im, x, y, s * 0.99f, s * 1.02f, s * 0.97f, 1.0f);
			}
		F3DSRng r = rng_make(13);
		for (int i = 0; i < 90 * area; ++i) {
			const int x = rng_int(&r, im->width), y = rng_int(&r, im->height);
			for (int k = 0; k < 5; ++k)
				grey(im, (x + k / 3) % im->width, (y + k) % im->height, 0.57f);
		}
		for (int i = 0; i < 14 * area; ++i) {
			const int x = rng_int(&r, im->width), y = rng_int(&r, im->height);
			grey(im, x, y, 0.56f);
			grey(im, (x + 1) % im->width, y, 0.56f);
			grey(im, x, (y + 1) % im->height, 0.41f);
			grey(im, (x + 1) % im->width, (y + 1) % im->height, 0.41f);
		}
		return;
	}
	for (int y = 0; y < im->height; ++y)
		for (int x = 0; x < im->width; ++x) {
			const float u = (float)x / im->width, v = (float)y / im->height;
			float s = 0.50f + (tile_fbm(11, u, v, 4, 4) - 0.5f) * 0.34f +
				(random01(12, x, y) - 0.5f) * 0.16f;
			/* Wide patches of dry, yellowed turf and of lush, deep green. */
			const float hue = tile_fbm(15, u, v, 3, 3);
			const float dry = smoothstepf((hue - 0.56f) / 0.16f), lush = smoothstepf((0.44f - hue) / 0.16f);
			put(im, x, y, s * (0.99f + 0.16f * dry - 0.08f * lush), s * (1.02f + 0.02f * dry + 0.05f * lush),
				s * (0.97f - 0.20f * dry - 0.06f * lush), 1.0f);
		}
	/* Bare soil showing through in wide, darker patches. */
	for (int y = 0; y < im->height; ++y)
		for (int x = 0; x < im->width; ++x) {
			const float n = tile_fbm(19, (float)x / im->width, (float)y / im->height, 3, 3);
			const float soil = smoothstepf((n - 0.60f) / 0.12f);
			if (soil > 0.0f) {
				const float s = 0.40f + (random01(20, x, y) - 0.5f) * 0.14f;
				put(im, x, y, s * 1.06f, s * 0.97f, s * 0.86f, soil * 0.85f);
			}
		}
	/* Blades of grass, leaning a little, darker at the root. */
	F3DSRng r = rng_make(13);
	for (int i = 0; i < 1100 * area; ++i) {
		const int x = rng_int(&r, im->width), y = rng_int(&r, im->height);
		const float s = rng_range(&r, 0.36f, 0.74f);
		const int lean = rng_int(&r, 3) - 1, len = (3 + rng_int(&r, 3)) * sc;
		for (int k = 0; k < len; ++k)
			grey(im, (x + (lean * k) / 3 + im->width) % im->width, (y + k) % im->height,
				s * (0.78f + 0.22f * (float)k / (float)len));
	}
	/* Pebbles: a pale top and a shadow underneath. */
	for (int i = 0; i < 26 * area; ++i) {
		const int x = rng_int(&r, im->width), y = rng_int(&r, im->height);
		const float s = rng_range(&r, 0.58f, 0.82f);
		grey(im, x, y, s);
		grey(im, (x + 1) % im->width, y, s * 0.95f);
		grey(im, x, (y + 1) % im->height, s * 0.62f);
		grey(im, (x + 1) % im->width, (y + 1) % im->height, s * 0.55f);
	}
	/* Moss and dead leaves: soft darker patches in the shade of the plants. */
	for (int y = 0; y < im->height; ++y)
		for (int x = 0; x < im->width; ++x) {
			const float m = tile_fbm(21, (float)x / im->width, (float)y / im->height, 7, 2);
			if (m > 0.66f && random01(22, x, y) > 0.35f)
				mix(im, x, y, 0.20f, 0.30f, 0.14f, 0.40f * smoothstepf((m - 0.66f) / 0.12f));
		}
	/* Small stones scattered between the blades, in two sizes. */
	for (int i = 0; i < 70 * area; ++i) {
		const int x = rng_int(&r, im->width), y = rng_int(&r, im->height);
		grey(im, x, y, rng_range(&r, 0.50f, 0.70f));
	}
	/* Clover and small flowers' leaves: lighter flecks. */
	for (int i = 0; i < 60 * area; ++i)
		grey(im, rng_int(&r, im->width), rng_int(&r, im->height), rng_range(&r, 0.74f, 0.9f));
}

static void paint_rock_old(Image *im)
{
	for (int y = 0; y < im->height; ++y)
		for (int x = 0; x < im->width; ++x) {
			const float u = (float)x / im->width, v = (float)y / im->height;
			const float strata = tile_fbm(21, u, v + 0.18f * tile_fbm(22, u, v, 3, 3), 6, 4);
			const float crack = fabsf(tile_fbm(23, u, v, 5, 3) - 0.5f);
			float s = 0.52f + (strata - 0.5f) * 0.62f + (random01(24, x, y) - 0.5f) * 0.10f;
			if (flat(im))
				s = 0.40f + 0.13f * cut(strata, 0.44f) + 0.12f * cut(strata, 0.58f);
			if (crack < (flat(im) ? 0.018f : 0.025f))
				s *= flat(im) ? 0.45f : 0.68f;
			float r = s * 1.02f, g = s, b = s * 0.96f;
			if (!flat(im)) {
				/* Lichen and damp streaks: green in the hollows, rust in the cracks' neighbourhood. */
				const float moss = smoothstepf((tile_fbm(25, u, v, 5, 4) - 0.60f) / 0.10f);
				const float rust = smoothstepf((0.07f - crack) / 0.05f) * 0.5f;
				r = lerpf(r, 0.42f * s * 2.0f, moss * 0.55f) * (1.0f + 0.10f * rust);
				g = lerpf(g, 0.52f * s * 2.0f, moss * 0.55f);
				b = lerpf(b, 0.26f * s * 2.0f, moss * 0.55f) * (1.0f - 0.10f * rust);
			}
			put(im, x, y, r, g, b, 1.0f);
		}
}


/* ---- Painted-relief helpers: a height field is drawn first, then lit from the
 * upper left with a little ambient occlusion, which is what makes grass, soil
 * and rock look solid instead of noisy. All of them wrap, so tiles join. */

static int wrap_i(int v, int n) { return ((v % n) + n) % n; }

/* Distance to the nearest (f1) and second nearest (f2) jittered point of a
 * wrapping grid of cells x cells points, in cell units. */
static void worley(uint32_t seed, float u, float v, int cells, float *f1, float *f2, uint32_t *id)
{
	const float x = u * cells, y = v * cells;
	const int cx = (int)floorf(x), cy = (int)floorf(y);
	float d1 = 9.0f, d2 = 9.0f;
	uint32_t best = 0;
	for (int j = -1; j <= 1; ++j)
		for (int i = -1; i <= 1; ++i) {
			const int gx = cx + i, gy = cy + j;
			const int wx = wrap_i(gx, cells), wy = wrap_i(gy, cells);
			const float px = gx + random01(seed, wx, wy), py = gy + random01(seed + 1, wx, wy);
			const float d = sqrtf((px - x) * (px - x) + (py - y) * (py - y));
			if (d < d1) {
				d2 = d1;
				d1 = d;
				best = hash_2d(seed + 2, wx, wy);
			} else if (d < d2) {
				d2 = d;
			}
		}
	*f1 = d1;
	*f2 = d2;
	if (id)
		*id = best;
}

/* Light from the upper left on a height field, with soft occlusion. Returns
 * a multiplier around 1. */
static float relief(const float *h, int w, int x, int y, float strength, float occlusion)
{
	const float c = h[y * w + x];
	const float d = h[wrap_i(y - 1, w) * w + wrap_i(x - 1, w)] - h[wrap_i(y + 1, w) * w + wrap_i(x + 1, w)];
	float avg = 0.0f;
	for (int j = -2; j <= 2; j += 2)
		for (int i = -2; i <= 2; i += 2)
			avg += h[wrap_i(y + j, w) * w + wrap_i(x + i, w)];
	avg /= 9.0f;
	return 1.0f + strength * d - occlusion * clampf(avg - c, 0.0f, 1.0f);
}

/* One blade of grass or a pebble's dome into a wrapping height field. */
static void height_max(float *h, int w, int x, int y, float v)
{
	float *p = &h[wrap_i(y, w) * w + wrap_i(x, w)];
	if (v > *p)
		*p = v;
}

/* The ground from the photographic plate, when it is there and fits. */
static bool ground_from_photo(Image *im)
{
	const size_t need = (size_t)im->width * im->height * 2;
	const uint8_t *d = s_photo[F3DS_TEX_GROUND];
	if (!d || s_photoSize[F3DS_TEX_GROUND] != need)
		return false;
	for (int i = 0; i < im->width * im->height; ++i) {
		const unsigned v = d[2 * i] | ((unsigned)d[2 * i + 1] << 8);
		const float r = (float)(v >> 11) / 31.0f, g = (float)((v >> 5) & 63) / 63.0f, b = (float)(v & 31) / 31.0f;
		put(im, i % im->width, i / im->width, r, g, b, 1.0f);
	}
	return true;
}

static void paint_ground(Image *im)
{
	if (flat(im)) {
		paint_ground_old(im);
		return;
	}
	if (ground_from_photo(im))
		return;
	const int w = im->width;
	const float k = (float)w / 512.0f; /* the numbers below are for 512 */
	float *h = malloc(sizeof(float) * (size_t)w * w), *tone = malloc(sizeof(float) * (size_t)w * w);
	if (!h || !tone) {
		free(h);
		free(tone);
		paint_ground_old(im);
		return;
	}
	/* Low turf: lumpy ground under the blades. */
	for (int y = 0; y < w; ++y)
		for (int x = 0; x < w; ++x) {
			const float u = (float)x / w, v = (float)y / w;
			h[y * w + x] = 0.16f * tile_fbm(61, u, v, 8, 4);
			tone[y * w + x] = 0.0f;
		}
	/* Pebbles in domes; most lie where the soil shows. */
	F3DSRng r = rng_make(131);
	for (int i = 0; i < 260; ++i) {
		const int cx = rng_int(&r, w), cy = rng_int(&r, w);
		const float rad = rng_range(&r, 1.6f, 5.0f) * k;
		const float soilHere = tile_fbm(19, (float)cx / w, (float)cy / w, 3, 3);
		if (soilHere < 0.54f && rng_range(&r, 0.0f, 1.0f) > 0.25f)
			continue;
		const float pale = rng_range(&r, 0.45f, 0.72f);
		for (int j = -(int)rad - 1; j <= (int)rad + 1; ++j)
			for (int i2 = -(int)rad - 1; i2 <= (int)rad + 1; ++i2) {
				const float d = sqrtf((float)(i2 * i2 + j * j)) / rad;
				if (d >= 1.0f)
					continue;
				const float dome = 0.30f + 0.34f * sqrtf(1.0f - d * d) * (rad / (5.0f * k));
				if (dome > h[wrap_i(cy + j, w) * w + wrap_i(cx + i2, w)]) {
					h[wrap_i(cy + j, w) * w + wrap_i(cx + i2, w)] = dome;
					tone[wrap_i(cy + j, w) * w + wrap_i(cx + i2, w)] = -pale; /* negative: stone */
				}
			}
	}
	/* Blades: thin curved strokes, tall at the tip, darker at the root. */
	const int blades = (int)(15000.0f * k * k);
	for (int i = 0; i < blades; ++i) {
		const int x0 = rng_int(&r, w), y0 = rng_int(&r, w);
		const float soilHere = tile_fbm(19, (float)x0 / w, (float)y0 / w, 3, 3);
		if (soilHere > 0.60f && rng_range(&r, 0.0f, 1.0f) > 0.35f)
			continue; /* few blades in the bare patches */
		const float len = rng_range(&r, 7.0f, 17.0f) * k;
		const float dir = rng_range(&r, 0.0f, 6.2831853f), bend = rng_range(&r, -0.07f, 0.07f);
		const float shade = rng_range(&r, 0.55f, 1.0f);
		float fx = (float)x0, fy = (float)y0, ang = dir;
		for (int n = 0; n < (int)len; ++n) {
			const float t = (float)n / len;
			const int px = (int)floorf(fx), py = (int)floorf(fy);
			const float height = 0.45f + 0.55f * t;
			height_max(h, w, px, py, height);
			float *tp = &tone[wrap_i(py, w) * w + wrap_i(px, w)];
			if (*tp >= 0.0f || height > 0.9f)
				*tp = shade * (0.58f + 0.55f * t);
			if (t < 0.5f)
				height_max(h, w, px + 1, py, height * 0.92f);
			fx += cosf(ang);
			fy += sinf(ang);
			ang += bend;
		}
	}
	/* Colour: broad hue patches, soil and the lit relief on top. */
	for (int y = 0; y < w; ++y)
		for (int x = 0; x < w; ++x) {
			const float u = (float)x / w, v = (float)y / w;
			const float hue = tile_fbm(15, u, v, 3, 3), mottle = tile_fbm(11, u, v, 5, 4);
			const float dry = smoothstepf((hue - 0.54f) / 0.16f), lush = smoothstepf((0.46f - hue) / 0.16f);
			const float soil = smoothstepf((tile_fbm(19, u, v, 3, 3) - 0.58f) / 0.10f);
			float lum = 0.46f + (mottle - 0.5f) * 0.26f;
			const float t = tone[y * w + x];
			if (t > 0.0f)
				lum = lerpf(lum, 0.34f + 0.46f * t, 0.45f);
			else if (t < 0.0f)
				lum = lerpf(lum, -t * 0.78f, 0.9f);
			lum += (random01(12, x, y) - 0.5f) * 0.07f;
			float r = lum * (0.99f + 0.09f * dry - 0.05f * lush), g = lum * (1.02f + 0.01f * dry + 0.03f * lush),
				b = lum * (0.97f - 0.12f * dry - 0.04f * lush);
			if (t >= 0.0f && soil > 0.0f) {
				const float sl = 0.38f + (random01(20, x, y) - 0.5f) * 0.12f + (tile_fbm(23, u, v, 14, 3) - 0.5f) * 0.18f;
				r = lerpf(r, sl * 1.10f, soil * 0.88f);
				g = lerpf(g, sl * 0.97f, soil * 0.88f);
				b = lerpf(b, sl * 0.82f, soil * 0.88f);
			}
			const float light = relief(h, w, x, y, 0.42f, 0.55f);
			put(im, x, y, r * light, g * light, b * light, 1.0f);
		}
	/* Moss and dead leaves in the shade between the tufts. */
	for (int y = 0; y < w; ++y)
		for (int x = 0; x < w; ++x) {
			const float m = tile_fbm(21, (float)x / w, (float)y / w, 7, 2);
			if (m > 0.64f && random01(22, x, y) > 0.30f)
				mix(im, x, y, 0.20f, 0.30f, 0.14f, 0.35f * smoothstepf((m - 0.64f) / 0.12f));
			else if (m < 0.30f && random01(25, x, y) > 0.985f)
				mix(im, x, y, 0.45f, 0.30f, 0.14f, 0.7f); /* a dead leaf's fleck */
		}
	free(h);
	free(tone);
}

static void paint_rock(Image *im)
{
	if (flat(im)) {
		paint_rock_old(im);
		return;
	}
	const int w = im->width;
	float *h = malloc(sizeof(float) * (size_t)w * w);
	if (!h) {
		paint_rock_old(im);
		return;
	}
	/* Height: layered strata warped by noise, cut into blocks by cracks. */
	for (int y = 0; y < w; ++y)
		for (int x = 0; x < w; ++x) {
			const float u = (float)x / w, v = (float)y / w;
			const float warp = 0.12f * tile_fbm(22, u, v, 3, 3);
			const float strata = tile_fbm(21, u, v + warp, 5, 5);
			const float band = 0.5f + 0.5f * sinf(6.2831853f * (9.0f * v + 3.0f * tile_fbm(30, u, v, 3, 3)));
			float f1, f2, g1, g2;
			worley(41, u + 0.06f * tile_fbm(26, u, v, 4, 3), v + 0.06f * tile_fbm(31, u, v, 4, 3), 4, &f1, &f2, NULL);
			worley(43, u + 0.04f * tile_fbm(32, u, v, 5, 3), v + 0.04f * tile_fbm(33, u, v, 5, 3), 9, &g1, &g2, NULL);
			float height = 0.42f * strata + 0.16f * band + 0.16f * smoothstepf((f2 - f1) / 0.20f) +
				0.10f * smoothstepf((g2 - g1) / 0.16f) + 0.16f * tile_fbm(27, u, v, 24, 4);
			height += (random01(24, x, y) - 0.5f) * 0.04f;
			h[y * w + x] = height;
		}
	for (int y = 0; y < w; ++y)
		for (int x = 0; x < w; ++x) {
			const float u = (float)x / w, v = (float)y / w;
			float f1, f2, g1, g2;
			uint32_t id, gid;
			worley(41, u + 0.06f * tile_fbm(26, u, v, 4, 3), v + 0.06f * tile_fbm(31, u, v, 4, 3), 4, &f1, &f2, &id);
			worley(43, u + 0.04f * tile_fbm(32, u, v, 5, 3), v + 0.04f * tile_fbm(33, u, v, 5, 3), 9, &g1, &g2, &gid);
			const float width = 0.030f + 0.030f * tile_fbm(34, u, v, 9, 3);
			const float crack = (1.0f - smoothstepf((f2 - f1) / width)) +
				0.55f * (1.0f - smoothstepf((g2 - g1) / (0.6f * width)));
			const float band = 0.5f + 0.5f * sinf(6.2831853f * (9.0f * v + 3.0f * tile_fbm(30, u, v, 3, 3)));
			const float blockTone = 0.90f + 0.20f * (float)(id & 255) / 255.0f + 0.05f * (float)(gid & 255) / 255.0f - 0.025f;
			const float warm = ((id >> 8) & 255) / 255.0f - 0.5f;
			float s = (0.30f + 0.42f * h[y * w + x] + 0.10f * band) * blockTone;
			s *= 1.0f - 0.50f * clampf(crack, 0.0f, 1.0f);
			float r = s * (1.04f + 0.10f * warm), g = s * (1.00f + 0.02f * warm), b = s * (0.94f - 0.12f * warm);
			/* Damp streaks running down the face, rust near the cracks, lichen in patches. */
			const float streak = tile_fbm(28, u * 4.0f, v * 0.5f, 9, 3);
			const float damp = smoothstepf((streak - 0.58f) / 0.14f);
			r *= 1.0f - 0.20f * damp;
			g *= 1.0f - 0.18f * damp;
			b *= 1.0f - 0.10f * damp;
			const float rust = smoothstepf((0.10f - (f2 - f1)) / 0.08f) * 0.45f;
			r *= 1.0f + 0.12f * rust;
			b *= 1.0f - 0.14f * rust;
			const float moss = smoothstepf((tile_fbm(25, u, v, 6, 4) - 0.64f) / 0.10f) * (0.4f + 0.6f * random01(29, x, y));
			r = lerpf(r, 0.80f * s, moss * 0.50f);
			g = lerpf(g, 1.02f * s, moss * 0.50f);
			b = lerpf(b, 0.50f * s, moss * 0.50f);
			const float light = relief(h, w, x, y, 2.4f, 0.6f);
			put(im, x, y, r * light, g * light, b * light, 1.0f);
		}
	free(h);
	/* The grain of a real rock face over the painted blocks. */
	const uint8_t *grain8 = s_photo[F3DS_TEX_ROCK];
	if (grain8 && s_photoSize[F3DS_TEX_ROCK] == (size_t)w * w)
		for (int i = 0; i < w * w; ++i) {
			const float m = (float)grain8[i] / 128.0f;
			uint8_t *p = &im->px[4 * i];
			p[0] = byte(p[0] / 255.0f * m);
			p[1] = byte(p[1] / 255.0f * m);
			p[2] = byte(p[2] / 255.0f * m);
		}
}

/* ---------------------------------------------------------------- road -- */

/* A road is seen at a grazing angle: far away, one pixel of the screen covers
 * metres of road along the way but only centimetres across it. The GPU picks
 * the reduced copy of a texture from the worse of the two and has no
 * anisotropic filtering, so the texels have to be few along the road (4 a
 * metre) and many across it (128), or the markings melt a few metres ahead. */
static void road_column(Image *im, int column)
{
	const int w = im->width / 8, x0 = column * w;
	for (int y = 0; y < im->height; ++y)
		for (int i = 0; i < w; ++i) {
			const float across = (i + 0.5f) / w;      /* 0 right edge .. 1 left edge */
			const float along = (float)y / im->height; /* one repeat is 8 m */
			/* Grains of about 13 x 25 cm on asphalt, square ones on tracks. */
			const int grit = column >= F3DS_ROAD_DIRT && column != F3DS_ROAD_HIGHWAY ? 4 : 2;
			const float speck = (random01(31, i / grit + column * 64, y) - 0.5f) * grain(im);
			const float patch = (tile_fbm(32 + (uint32_t)column, across, along, 4, 3) - 0.5f) * grain(im);
			/* Drawn asphalt is one flat tone: faint noise would only show as blocks. */
			const float wear = flat(im) && (column <= F3DS_ROAD_STREET || column == F3DS_ROAD_HIGHWAY) ? 0.0f : 1.0f;
			float r, g, b;
			if (column <= F3DS_ROAD_STREET || column == F3DS_ROAD_HIGHWAY) {
				float s = 0.27f + wear * (speck * 0.09f + patch * 0.08f);
				/* Darker wheel tracks. */
				if (fabsf(across - 0.29f) < 0.07f || fabsf(across - 0.71f) < 0.07f)
					s -= 0.025f;
				if (!flat(im)) {
					/* Tar seams across the road, thin cracks, repaired patches and
					 * oil dripped between the wheel tracks. */
					if (y == 0)
						s -= 0.045f;
					if (fabsf(tile_fbm(37 + (uint32_t)column, across, along, 7, 3) - 0.5f) < 0.010f)
						s -= 0.07f;
					if (random01(38 + (uint32_t)column, 3, y / 9) > 0.93f && across > 0.12f && across < 0.45f)
						s -= 0.028f;
					if ((fabsf(across - 0.29f) < 0.05f || fabsf(across - 0.71f) < 0.05f) &&
					    tile_fbm(39, across, along, 5, 3) > 0.62f)
						s -= 0.035f;
				}
				if (!flat(im)) {
					/* Dark patches of repair with straight edges, and wide oil
					 * stains where cars wait. */
					const int cell = (int)(along * 12.0f);
					if (random01(42 + (uint32_t)column, 5, cell) > 0.90f) {
						const float lo = 0.10f + 0.5f * random01(43, 1, cell), hi = lo + 0.28f;
						const float inCell = along * 12.0f - (float)cell;
						if (across > lo && across < hi && inCell > 0.15f && inCell < 0.85f)
							s -= 0.032f;
					}
					const float oil = tile_fbm(44 + (uint32_t)column, across, along, 3, 3);
					if (oil > 0.66f)
						s -= (oil - 0.66f) * 0.35f;
					/* The shoulder is dusty and gritty beyond the line. */
					if (across < 0.035f || across > 0.965f) {
						const float grit = random01(45, i, y / 2);
						s += (grit - 0.5f) * 0.16f + 0.03f;
					}
				}
				r = s; g = s; b = s + 0.015f;
				if (!flat(im) && (across < 0.035f || across > 0.965f)) {
					r += 0.018f; g += 0.008f; b -= 0.012f;
				}
				const bool edge = across < 0.075f || across > 0.925f;
				const bool line = (edge && !(across < 0.035f || across > 0.965f));
				const bool centre = fabsf(across - 0.5f) < 0.028f;
				/* Paint wears away in patches and is scuffed by tyres. */
				float paint = 1.0f;
				if (!flat(im))
					paint = 1.0f - 0.36f * smoothstepf((tile_fbm(46 + (uint32_t)column, across * 0.5f + 0.1f, along, 6, 3) - 0.56f) / 0.14f) -
						0.10f * random01(47, i, y);
				float mr = r, mg = g, mb = b;
				if (column != F3DS_ROAD_STREET && line)
					mr = mg = mb = 0.86f + speck * 0.12f;
				if (column == F3DS_ROAD_MAIN && centre) {
					mr = 0.93f; mg = 0.72f; mb = 0.18f;
				} else if (column != F3DS_ROAD_MAIN && centre && (along < 0.5f || column == F3DS_ROAD_HIGHWAY)) {
					mr = mg = mb = 0.84f + speck * 0.12f;
				}
				const bool lane4 = column == F3DS_ROAD_HIGHWAY && along < 0.5f &&
					(fabsf(across - 0.25f) < 0.014f || fabsf(across - 0.75f) < 0.014f);
				if (lane4)
					mr = mg = mb = 0.84f + speck * 0.12f;
				if ((line && column != F3DS_ROAD_STREET) || centre || lane4) {
					r = lerpf(r, mr, paint);
					g = lerpf(g, mg, paint);
					b = lerpf(b, mb, paint);
				}
				if (column == F3DS_ROAD_STREET && edge) {
					r = g = b = 0.52f + speck * 0.14f;
				}
			} else if (column == F3DS_ROAD_DIRT) {
				const bool rut = fabsf(across - 0.27f) < 0.11f || fabsf(across - 0.73f) < 0.11f;
				const float s = 1.0f + speck * 0.30f + patch * 0.35f - (rut ? 0.16f : 0.0f);
				r = 0.50f * s; g = 0.37f * s; b = 0.23f * s;
				if (fabsf(across - 0.5f) < 0.07f && (flat(im) || random01(33, i / 4, y) > 0.55f)) {
					r = 0.30f; g = 0.38f; b = 0.16f; /* grass between the ruts */
				}
			} else if (column == F3DS_ROAD_HIDDEN) {
				const float stone = random01(34, i / 4, y);
				const float s = 0.50f + (stone - 0.5f) * 0.42f * grain(im) + patch * 0.20f;
				r = s * 1.06f; g = s * 0.98f; b = s * 0.86f;
			} else if (column == F3DS_ROADTEX_STRIPES) {
				const bool band = ((i / 2 + y * 2) / 12) & 1;
				r = 0.95f; g = band ? 0.93f : 0.46f; b = band ? 0.88f : 0.05f;
				r += speck * 0.08f; g += speck * 0.08f;
			} else {
				float s = 0.62f + speck * 0.10f + patch * 0.16f;
				if (!flat(im)) {
					/* Slabs 4 m long with expansion joints, a seam down the middle,
					 * rust-brown run-off and weathered stains. */
					if ((y % (im->height / 2)) == 0 || fabsf(across - 0.5f) < 0.006f)
						s -= 0.16f;
					const float stain = tile_fbm(48, across, along, 4, 3);
					s -= 0.10f * smoothstepf((stain - 0.58f) / 0.14f);
				}
				r = g = s; b = s * 0.97f;
				if (!flat(im) && tile_fbm(49, across, along, 5, 3) > 0.68f) {
					r *= 1.05f; b *= 0.90f;
				}
			}
			put(im, x0 + i, y, r, g, b, 1.0f);
		}
}

/* ----------------------------------------------------------- buildings -- */

/* A column is 8 m wide and 12 m high (four floors of 32 texels). */
static void wall_texel(const Image *im, int column, int x, int y, float *r, float *g, float *b,
	float *lit)
{
	const float speck = (random01(41, x + column * 64, y) - 0.5f) * grain(im);
	const float patch = (tile_fbm(42 + (uint32_t)column, x / 64.0f, y / 128.0f, 4, 3) - 0.5f) * grain(im);
	const int fy = y % 32, floorIndex = y / 32;
	float s = 0.80f + speck * 0.08f + patch * 0.12f;
	*r = *g = *b = s;
	*lit = 0.0f;
	bool glass = false, frame = false;
	int cell = 0;
	switch (column) {
	case F3DS_WALL_APARTMENT: {
		const int fx = x % 21;
		cell = x / 21;
		glass = fx >= 4 && fx < 17 && fy >= 9 && fy < 25;
		frame = fx >= 3 && fx < 18 && fy >= 7 && fy < 27;
		if (fy < 4) *r = *g = *b = s * 0.78f; /* balcony slab */
		break;
	}
	case F3DS_WALL_TOWER: {
		const int fx = x % 16;
		cell = x / 16;
		glass = fx >= 1 && fx < 15 && fy >= 4 && fy < 30;
		frame = true;
		break;
	}
	case F3DS_WALL_HOUSE: {
		const int fx = x % 32;
		cell = x / 32;
		glass = fx >= 8 && fx < 24 && fy >= 10 && fy < 24;
		frame = fx >= 6 && fx < 26 && fy >= 8 && fy < 26;
		if (fx < 2 || fy < 2) { *r = 0.36f; *g = 0.24f; *b = 0.15f; }
		if (glass && (fx == 16 || fy == 17)) { glass = false; }
		break;
	}
	case F3DS_WALL_SHOP: {
		cell = x / 32;
		if (floorIndex == 0) {
			glass = x % 32 >= 2 && x % 32 < 30 && fy >= 2 && fy < 22;
			frame = fy < 24;
			if (fy >= 24 && fy < 30) {
				const bool stripe = (x / 6) & 1;
				*r = stripe ? 0.92f : 0.80f; *g = stripe ? 0.90f : 0.20f; *b = stripe ? 0.85f : 0.16f;
			}
		} else {
			glass = x % 32 >= 7 && x % 32 < 25 && fy >= 10 && fy < 24;
			frame = x % 32 >= 6 && x % 32 < 26 && fy >= 9 && fy < 25;
		}
		break;
	}
	case F3DS_WALL_WAREHOUSE: {
		const float ridge = (x % 6 < 3) ? 0.07f : -0.07f;
		*r = *g = *b = s * 0.88f + ridge;
		cell = x / 32;
		glass = floorIndex == 1 && x % 32 >= 8 && x % 32 < 24 && fy >= 14 && fy < 24;
		if (y < 3) { *r *= 0.7f; *g *= 0.7f; *b *= 0.7f; }
		break;
	}
	case F3DS_WALL_ROOF: {
		const int row = y % 8, offset = (y / 8) & 1 ? 4 : 0;
		float k = 0.62f + row * 0.05f + speck * 0.12f;
		if ((x + offset) % 8 == 0) k *= 0.72f;
		*r = *g = *b = k;
		return;
	}
	case F3DS_WALL_PLANKS: {
		float k = 0.85f + speck * 0.10f + patch * 0.20f;
		if (x % 10 == 0) k *= 0.70f;
		*r = *g = *b = k;
		return;
	}
	default:
		return;
	}
	if (glass) {
		/* Sky reflected in the pane: lighter towards the top. */
		const float k = (float)fy / 32.0f;
		*r = 0.14f + 0.20f * k + speck * 0.03f;
		*g = 0.22f + 0.26f * k + speck * 0.03f;
		*b = 0.32f + 0.34f * k;
		if (flat(im)) {
			*r = 0.20f; *g = 0.40f; *b = 0.62f;
		}
		if (((x + fy) % 23) < 3) { *r += 0.14f; *g += 0.14f; *b += 0.12f; }
		/* Which rooms have their lights on after dusk. */
		*lit = random01(43 + (uint32_t)column, cell, floorIndex) < 0.48f ? 1.0f : 0.0f;
	} else if (frame && column != F3DS_WALL_SHOP) {
		const float k = (im->look & F3DS_LOOK_INK) ? 0.16f : 0.62f;
		*r *= k; *g *= k; *b *= k * 1.03f;
	}
}

static void paint_building(Image *im)
{
	const int w = im->width / 8;
	for (int column = 0; column < 8; ++column)
		for (int y = 0; y < im->height; ++y)
			for (int x = 0; x < w; ++x) {
				float r, g, b, lit;
				wall_texel(im, column, x, y, &r, &g, &b, &lit);
				put(im, column * w + x, y, r, g, b, lit);
			}
}

/* ------------------------------------------------------------- foliage -- */

/* One cell of the atlas: x0, y0 is its bottom left corner. */
typedef struct { Image *im; int x0, y0, w, h; F3DSRng rng; } Leaf;

static void blob(Leaf *l, float cx, float cy, float rx, float ry, float r, float g, float b)
{
	for (int y = (int)(cy - ry) - 1; y <= (int)(cy + ry) + 1; ++y)
		for (int x = (int)(cx - rx) - 1; x <= (int)(cx + rx) + 1; ++x) {
			if (x < 1 || x >= l->w - 1 || y < 0 || y >= l->h - 1)
				continue;
			const float dx = (x - cx) / rx, dy = (y - cy) / ry;
			const float ragged = random01(51, x + l->x0, y + l->y0) * (flat(l->im) ? 0.14f : 0.55f);
			if (dx * dx + dy * dy > (flat(l->im) ? 0.98f : 1.15f) - ragged)
				continue;
			/* Brighter towards the upper side of each clump. */
			float k = 0.86f + 0.28f * dy + (random01(52, x + l->x0, y + l->y0) - 0.5f) * 0.22f;
			if (flat(l->im))
				k = dy > 0.25f ? 1.22f : dy > -0.55f ? 0.98f : 0.78f;
			put(l->im, l->x0 + x, l->y0 + y, r * k, g * k, b * k, 1.0f);
		}
}

static void trunk(Leaf *l, float x, float from, float to, float half, float r, float g, float b)
{
	for (int y = (int)from; y < (int)to; ++y)
		for (int i = (int)(x - half); i <= (int)(x + half); ++i) {
			const float k = 1.0f + 0.3f * grain(l->im) * (random01(53, i + l->x0, (y + l->y0) / 3) - 0.5f);
			if (i >= 0 && i < l->w && y >= 0 && y < l->h)
				put(l->im, l->x0 + i, l->y0 + y, r * k, g * k, b * k, 1.0f);
		}
}

/* A fir or a cedar around the vertical line x, "reach" tall and "width" wide
 * at the bottom. */
static void conifer(Leaf *l, float x, float reach, float width, int tiers, float r, float g, float b,
	bool snow)
{
	trunk(l, x, 0.0f, reach * 0.55f, width * 0.09f, 0.34f, 0.22f, 0.13f);
	const float base = reach * (tiers > 10 ? 0.20f : 0.24f);
	for (int t = 0; t < tiers; ++t) {
		const float k = (float)t / (tiers - 1);
		const float y = base + k * (reach * 0.94f - base);
		const float half = width * (1.0f - k * 0.82f);
		for (int i = -2; i <= 2; ++i)
			blob(l, x + i * half * 0.36f, y - fabsf((float)i) * 2.2f * reach / l->h, half * 0.40f,
				fmaxf(reach / (tiers * 1.7f), 3.0f), r, g, b);
		if (snow)
			blob(l, x, y + 4.0f * reach / l->h, half * 0.72f, 2.6f, 0.90f, 0.94f, 1.0f);
	}
}

/* A broadleaf crown centred at (x, y). */
static void crown(Leaf *l, float x, float y, float rx, float ry, int blobs, float size, float r, float g,
	float b)
{
	for (int i = 0; i < blobs; ++i) {
		const float a = rng_range(&l->rng, 0.0f, 2.0f * F3DS_PI);
		const float d = sqrtf(rng_float(&l->rng));
		const float shade = rng_range(&l->rng, 0.85f, 1.12f);
		blob(l, x + cosf(a) * d * rx, y + sinf(a) * d * ry, size, size, r * shade, g * shade, b * shade);
	}
}

/* A patch of forest seen from afar: dense foliage down to the ground and an
 * outline of separate tree tops. The cell is shown wider than it is tall, so
 * the trees in it are drawn narrow. */
static void clump(Leaf *l, int cell)
{
	static const float colour[8][3] = {
		[F3DS_LEAF_WOOD_PINE - 8] = { 0.12f, 0.34f, 0.18f },
		[F3DS_LEAF_WOOD_CEDAR - 8] = { 0.10f, 0.29f, 0.17f },
		[F3DS_LEAF_WOOD_BROAD - 8] = { 0.20f, 0.42f, 0.13f },
		[F3DS_LEAF_WOOD_MAPLE - 8] = { 0.70f, 0.30f, 0.09f },
		[F3DS_LEAF_WOOD_BAMBOO - 8] = { 0.38f, 0.56f, 0.18f },
		[F3DS_LEAF_WOOD_SNOW - 8] = { 0.14f, 0.32f, 0.22f },
		[F3DS_LEAF_WOOD_SAKURA - 8] = { 0.93f, 0.66f, 0.76f },
	};
	const float *c = colour[cell - 8];
	const bool sharp = cell == F3DS_LEAF_WOOD_PINE || cell == F3DS_LEAF_WOOD_CEDAR ||
		cell == F3DS_LEAF_WOOD_SNOW;
	/* Back row, darker, then the front row. */
	for (int row = 0; row < 2; ++row) {
		const float k = row ? 1.0f : 0.76f;
		const int trees = row ? 4 : 5;
		for (int i = 0; i < trees; ++i) {
			const float x = (i + 0.5f) * l->w / trees + rng_range(&l->rng, -3.0f, 3.0f);
			const float top = l->h * (row ? rng_range(&l->rng, 0.62f, 0.86f) : rng_range(&l->rng, 0.78f, 0.99f));
			if (sharp) {
				conifer(l, x, top, 12.0f, 7, c[0] * k, c[1] * k, c[2] * k,
					cell == F3DS_LEAF_WOOD_SNOW);
			} else if (cell == F3DS_LEAF_WOOD_BAMBOO) {
				trunk(l, x, 0.0f, top, 0.9f, 0.52f * k, 0.66f * k, 0.26f * k);
				for (int n = 0; n < 16; ++n)
					blob(l, x + rng_range(&l->rng, -7.0f, 7.0f), rng_range(&l->rng, l->h * 0.28f, top),
						5.0f, 3.2f, c[0] * k, c[1] * k, c[2] * k);
			} else {
				trunk(l, x, 0.0f, top * 0.6f, 1.0f, 0.30f * k, 0.20f * k, 0.14f * k);
				crown(l, x, top * 0.68f, 9.0f, top * 0.26f, 22, 6.0f, c[0] * k, c[1] * k, c[2] * k);
			}
		}
		/* Undergrowth closes the bottom of the wood. */
		for (int i = 0; i < 26; ++i)
			blob(l, rng_range(&l->rng, 2.0f, l->w - 2.0f), rng_range(&l->rng, 4.0f, l->h * (row ? 0.30f : 0.50f)),
				8.0f, 10.0f, c[0] * k * 0.78f, c[1] * k * 0.78f, c[2] * k * 0.78f);
	}
}

static void paint_foliage(Image *im)
{
	const int w = im->width / F3DS_LEAF_COLUMNS, h = im->height / F3DS_LEAF_ROWS;
	/* Transparent texels keep a leafy colour so filtering has no dark rim. */
	for (int y = 0; y < im->height; ++y)
		for (int x = 0; x < im->width; ++x)
			put(im, x, y, 0.20f, 0.34f, 0.14f, 0.0f);
	for (int cell = 0; cell < F3DS_LEAF_CELLS; ++cell) {
		Leaf l = { im, (cell % F3DS_LEAF_COLUMNS) * w, (cell / F3DS_LEAF_COLUMNS) * h, w, h,
			rng_make(60u + (uint32_t)cell) };
		const float mid = w * 0.5f;
		switch (cell) {
		case F3DS_LEAF_PINE:
		case F3DS_LEAF_SNOWPINE:
			conifer(&l, mid, (float)h, 29.0f, 8, 0.12f, 0.36f, 0.18f, cell == F3DS_LEAF_SNOWPINE);
			break;
		case F3DS_LEAF_CEDAR:
			conifer(&l, mid, (float)h, 20.0f, 13, 0.10f, 0.30f, 0.17f, false);
			break;
		case F3DS_LEAF_SAKURA:
		case F3DS_LEAF_MAPLE: {
			const bool pink = cell == F3DS_LEAF_SAKURA;
			trunk(&l, mid, 0.0f, h * 0.48f, 3.0f, 0.30f, 0.20f, 0.14f);
			trunk(&l, mid - 9.0f, h * 0.36f, h * 0.62f, 1.0f, 0.30f, 0.20f, 0.14f);
			trunk(&l, mid + 9.0f, h * 0.38f, h * 0.64f, 1.0f, 0.30f, 0.20f, 0.14f);
			crown(&l, mid, h * 0.69f, 23.0f, 29.0f, 46, 8.0f, pink ? 0.97f : 0.82f, pink ? 0.68f : 0.30f,
				pink ? 0.78f : 0.10f);
			break;
		}
		case F3DS_LEAF_OAK:
			trunk(&l, mid, 0.0f, h * 0.46f, 3.6f, 0.32f, 0.23f, 0.15f);
			trunk(&l, mid - 10.0f, h * 0.30f, h * 0.55f, 1.4f, 0.32f, 0.23f, 0.15f);
			trunk(&l, mid + 10.0f, h * 0.32f, h * 0.58f, 1.4f, 0.32f, 0.23f, 0.15f);
			crown(&l, mid, h * 0.64f, 22.0f, 34.0f, 40, 9.0f, 0.18f, 0.38f, 0.12f);
			crown(&l, mid - 6.0f, h * 0.74f, 14.0f, 18.0f, 14, 7.0f, 0.27f, 0.49f, 0.15f);
			break;
		case F3DS_LEAF_BAMBOO:
			for (int stem = 0; stem < 5; ++stem) {
				const float x = 9.0f + stem * 11.5f + rng_range(&l.rng, -2.0f, 2.0f);
				const float top = h * rng_range(&l.rng, 0.70f, 0.94f);
				trunk(&l, x, 0.0f, top, 1.4f, 0.52f, 0.66f, 0.26f);
				for (int y = 14; y < (int)top; y += 17)
					trunk(&l, x, (float)y, (float)y + 1.0f, 2.0f, 0.30f, 0.40f, 0.14f);
				for (int i = 0; i < 12; ++i)
					blob(&l, x + rng_range(&l.rng, -8.0f, 8.0f), rng_range(&l.rng, h * 0.35f, top + 6.0f),
						6.5f, 2.6f, 0.36f, 0.56f, 0.18f);
			}
			break;
		case F3DS_LEAF_PALM:
			for (int y = 0; y < (int)(h * 0.72f); ++y)
				trunk(&l, mid + 7.0f * sinf((float)y / h * 2.6f) - 4.0f, (float)y, (float)y + 1.0f,
					2.4f, 0.48f, 0.36f, 0.22f);
			for (int frond = 0; frond < 8; ++frond) {
				const float a = F3DS_PI * (frond / 7.0f) * 1.3f - 0.45f;
				for (int i = 0; i < 12; ++i) {
					const float d = i / 11.0f;
					blob(&l, mid + 3.0f + cosf(a) * d * 27.0f,
						h * 0.73f + sinf(a) * d * 26.0f - d * d * 17.0f,
						5.6f * (1.1f - d * 0.7f), 4.0f * (1.1f - d * 0.7f), 0.20f, 0.50f, 0.16f);
				}
			}
			blob(&l, mid + 3.0f, h * 0.72f, 5.0f, 4.0f, 0.42f, 0.30f, 0.14f);
			break;
		case F3DS_LEAF_BUSH:
			for (int i = 0; i < 34; ++i) {
				const float a = rng_range(&l.rng, 0.0f, F3DS_PI);
				const float d = sqrtf(rng_float(&l.rng));
				const float shade = rng_range(&l.rng, 0.8f, 1.15f);
				blob(&l, mid + cosf(a) * d * 24.0f, 14.0f + sinf(a) * d * 82.0f, 8.0f, 17.0f,
					0.22f * shade, 0.42f * shade, 0.14f * shade);
			}
			break;
		default:
			clump(&l, cell);
			break;
		}
	}
}

static void paint_water(Image *im)
{
	for (int y = 0; y < im->height; ++y)
		for (int x = 0; x < im->width; ++x) {
			const float u = (float)x / im->width, v = (float)y / im->height;
			const float a = tile_fbm(71, u, v, 6, 3), b = tile_fbm(72, v, u + 0.37f, 9, 2);
			const float crest = 1.0f - fabsf(a + b - 1.0f) * 3.2f;
			float s = 0.47f + (a - 0.5f) * 0.12f + (crest > 0.35f ? (crest - 0.35f) * 0.22f : 0.0f);
			if (!flat(im)) {
				/* Long swells crossing at an angle, wind chop on top of them, and
				 * lacy foam torn off the steepest crests. */
				const float warp = (tile_fbm(74, u, v, 4, 3) - 0.5f) * 0.9f;
				const float swell1 = sinf(2.0f * F3DS_PI * (2.0f * u + 1.0f * v + warp));
				const float swell2 = sinf(2.0f * F3DS_PI * (-1.0f * u + 3.0f * v + warp * 0.7f));
				const float chop = tile_fbm(75, u, v, 16, 2) - 0.5f;
				s = 0.47f + 0.035f * swell1 + 0.025f * swell2 + 0.07f * chop;
				const float steep = 0.5f * (swell1 + swell2) + 1.4f * chop;
				const float foam = smoothstepf((steep - 0.80f) / 0.25f) * (0.55f + 0.45f * random01(76, x, y));
				s += foam * 0.20f;
			}
			if (flat(im)) /* two blues and thin white foam lines */
				s = 0.480f + 0.030f * cut(a, 0.52f) + 0.10f * cut(crest, 0.90f);
			grey(im, x, y, s);
		}
}

/* v: 0 looking down, 0.5 at the horizon, 1 straight up. Neutral colours, the
 * renderer tints them with the sky of the hour. */
static void paint_env(Image *im)
{
	for (int y = 0; y < im->height; ++y)
		for (int x = 0; x < im->width; ++x) {
			const float u = (float)x / im->width, v = (y + 0.5f) / im->height;
			float r, g, b;
			if (flat(im)) {
				/* Black but for a hard highlight and a band at the horizon:
				 * added to the paint, they read as drawn gleams. */
				const float dx = u - 0.66f, dy = v - 0.80f, ex = u - 0.34f, ey = v - 0.74f;
				float s = 0.20f * cut(v, 0.50f) * (1.0f - cut(v, 0.56f));
				s += 0.80f * (1.0f - cut(sqrtf(dx * dx + dy * dy), 0.085f));
				s += 0.45f * (1.0f - cut(sqrtf(ex * ex + ey * ey), 0.040f));
				put(im, x, y, s, s, s, 1.0f);
				continue;
			}
			if (v < 0.47f) {
				/* Ground: dark, with a few broken shapes. */
				const float s = 0.10f + 0.28f * v + (tile_fbm(81, u, v, 5, 3) - 0.5f) * 0.16f;
				r = s; g = s * 1.05f; b = s * 0.92f;
			} else if (v < 0.53f) {
				const float jag = tile_fbm(82, u, 0.0f, 9, 3);
				r = g = b = v < 0.49f + jag * 0.05f ? 0.30f : 0.96f;
			} else {
				const float k = (v - 0.53f) / 0.47f;
				const float cloud = clampf((tile_fbm(83, u, v * 2.2f, 5, 4) - 0.52f) * 3.5f, 0.0f, 1.0f);
				r = lerpf(0.90f - 0.45f * k, 1.0f, cloud);
				g = lerpf(0.94f - 0.34f * k, 1.0f, cloud);
				b = lerpf(1.0f - 0.08f * k, 1.0f, cloud);
				/* A soft light high up gives bodywork a moving highlight. */
				const float dx = u - 0.68f, dy = v - 0.82f;
				const float glow = clampf(1.0f - sqrtf(dx * dx + dy * dy) * 7.0f, 0.0f, 1.0f);
				r += glow * 0.6f; g += glow * 0.5f; b += glow * 0.3f;
			}
			put(im, x, y, r, g, b, 1.0f);
		}
}

static void paint_sprite(Image *im)
{
	const int half = im->width / 2;
	for (int y = 0; y < im->height; ++y)
		for (int x = 0; x < im->width; ++x) {
			const float dx = ((x % half) + 0.5f) / half * 2.0f - 1.0f;
			const float dy = (y + 0.5f) / im->height * 2.0f - 1.0f;
			const float d = sqrtf(dx * dx + dy * dy);
			float a;
			if (x < half) {
				a = clampf((1.0f - d) * 1.35f, 0.0f, 1.0f);
			} else {
				const float disc = clampf((0.42f - d) * 14.0f, 0.0f, 1.0f);
				const float halo = clampf(1.0f - d, 0.0f, 1.0f);
				a = fminf(disc + halo * halo * 0.55f, 1.0f);
			}
			put(im, x, y, 1.0f, 1.0f, 1.0f, a);
		}
}

static void paint_cloud(Image *im)
{
	for (int y = 0; y < im->height; ++y)
		for (int x = 0; x < im->width; ++x) {
			const float u = (float)x / im->width, v = (float)y / im->height;
			const float n = tile_fbm(91, u, v, 4, flat(im) ? 3 : 5);
			const float a = flat(im) ? 0.55f * cut(n, 0.54f) + 0.40f * cut(n, 0.61f) :
				clampf((n - 0.50f) * 3.4f, 0.0f, 1.0f);
			float shade = 1.0f;
			if (!flat(im)) {
				/* Denser cloud is darker at its heart and underneath: sample the
				 * noise a little lower in the picture to find the lit edge. */
				const float below = tile_fbm(91, u, v + 0.035f, 4, 5);
				shade = clampf(1.0f - (below - n) * 2.4f - clampf((n - 0.62f) * 1.1f, 0.0f, 0.22f), 0.62f, 1.0f);
			}
			put(im, x, y, shade, shade, shade * 1.02f, a);
		}
}

static float fog_curve(int x, int width)
{
	const float t = (float)x / (width - 1);
	return t * t * (3.0f - 2.0f * t) * 0.35f + t * t * 0.65f;
}

static void paint_fog(Image *im)
{
	for (int y = 0; y < im->height; ++y)
		for (int x = 0; x < im->width; ++x)
			put(im, x, y, 0.5f, 0.5f, 0.5f, fog_curve(x, im->width));
}

void texture_paint_light(const float sun[3], const float ambient[3], uint8_t *rgba)
{
	const F3DSTextureInfo *t = texture_info(F3DS_TEX_FOG);
	Image im = { rgba, t->width, t->height, F3DS_LOOK_CEL };
	for (int y = 0; y < im.height; ++y) {
		/* Three bands: shade, half light and full light. */
		const float v = (y + 0.5f) / im.height;
		const float k = v < F3DS_BAND_MID ? 0.06f : v < F3DS_BAND_LIT ? 0.50f : 0.96f;
		float c[3];
		for (int i = 0; i < 3; ++i)
			c[i] = (ambient[i] * 0.97f + sun[i] * k) * 0.5f;
		for (int x = 0; x < im.width; ++x)
			put(&im, x, y, c[0], c[1], c[2], fog_curve(x, im.width));
	}
}

/* Stronger colours for the cel style. */
static void saturate(Image *im, float amount)
{
	for (int i = 0; i < im->width * im->height; ++i) {
		uint8_t *p = &im->px[4 * i];
		const float lum = 0.30f * p[0] + 0.59f * p[1] + 0.11f * p[2];
		for (int c = 0; c < 3; ++c)
			p[c] = (uint8_t)(clampf(p[c] + (p[c] - lum) * amount, 0.0f, 255.0f) + 0.5f);
	}
}

/* A black line around every drawn shape of the foliage atlas, inside its
 * cell. New texels are marked first so that the line stays one texel wide
 * (two across). */
static void ink_outlines(Image *im, int cellWidth, int cellHeight)
{
	for (int y = 0; y < im->height; ++y)
		for (int x = 0; x < im->width; ++x) {
			uint8_t *p = &im->px[4 * (y * im->width + x)];
			if (p[3])
				continue;
			bool edge = false;
			for (int dy = -2; dy <= 2 && !edge; ++dy)
				for (int dx = -2; dx <= 2 && !edge; ++dx) {
					const int nx = x + dx, ny = y + dy;
					if (dx * dx + dy * dy > 4 || nx < 0 || ny < 0 || nx >= im->width || ny >= im->height ||
					    nx / cellWidth != x / cellWidth || ny / cellHeight != y / cellHeight)
						continue;
					edge = im->px[4 * (ny * im->width + nx) + 3] == 255;
				}
			if (edge && x % cellWidth > 0 && x % cellWidth < cellWidth - 1)
				p[3] = 128;
		}
	for (int i = 0; i < im->width * im->height; ++i) {
		uint8_t *p = &im->px[4 * i];
		if (p[3] == 128) {
			p[0] = p[1] = p[2] = 8;
			p[3] = 255;
		}
	}
}

/* ------------------------------------------------------------- asphalt -- */

/* Wrapping value noise with its own number of cells along each axis. */
static float tile_noise2(uint32_t seed, float u, float v, int cu, int cv)
{
	const float x = u * cu, y = v * cv;
	const int ix = (int)floorf(x), iy = (int)floorf(y);
	const float fx = x - ix, fy = y - iy;
	const float a = fx * fx * (3.0f - 2.0f * fx), b = fy * fy * (3.0f - 2.0f * fy);
	const int x0 = ((ix % cu) + cu) % cu, y0 = ((iy % cv) + cv) % cv;
	const int x1 = (x0 + 1) % cu, y1 = (y0 + 1) % cv;
	return lerpf(lerpf(random01(seed, x0, y0), random01(seed, x1, y0), a),
		lerpf(random01(seed, x0, y1), random01(seed, x1, y1), a), b);
}

/* One tile is the width of the road by 32 m of it. */
static float puddle(float u, float v)
{
	const float n = 0.55f * tile_noise2(61, u, v, 3, 12) + 0.30f * tile_noise2(62, u, v, 7, 27) +
		0.15f * tile_noise2(63, u, v, 17, 64);
	/* Water gathers in the wheel ruts and along the verges. */
	const float rut = fmaxf(1.0f - fabsf(u - 0.27f) / 0.10f, 1.0f - fabsf(u - 0.73f) / 0.10f);
	const float side = fmaxf(1.0f - u / 0.09f, 1.0f - (1.0f - u) / 0.09f);
	return smoothstepf((n + 0.07f * fmaxf(rut, 0.0f) + 0.09f * fmaxf(side, 0.0f) - 0.56f) / 0.09f);
}

/* Height of the stones of the surface, per texel. */
static float stone(int x, int y)
{
	x &= 255;
	y &= 255;
	return 0.6f * tile_noise(64, x / 2.0f, y / 2.0f, 128) + 0.4f * random01(65, x, y);
}

static void paint_asphalt(Image *im)
{
	for (int y = 0; y < im->height; ++y)
		for (int x = 0; x < im->width; ++x) {
			const float wet = puddle((x + 0.5f) / im->width, (y + 0.5f) / im->height);
			/* Under water the surface is smooth. */
			const float bump = 0.28f * (1.0f - 0.92f * wet);
			const float nx = (stone(x - 1, y) - stone(x + 1, y)) * bump;
			const float ny = (stone(x, y - 1) - stone(x, y + 1)) * bump;
			const float k = 1.0f / sqrtf(nx * nx + ny * ny + 1.0f);
			put(im, x, y, 0.5f + 0.5f * nx * k, 0.5f + 0.5f * ny * k, 0.5f + 0.5f * k, wet);
		}
}

void texture_paint(F3DSTextureId id, unsigned look, uint8_t *rgba)
{
	const F3DSTextureInfo *t = texture_info(id);
	Image im = { rgba, t->width, t->height, look };
	memset(rgba, 255, (size_t)4 * t->width * t->height);
	switch (id) {
	case F3DS_TEX_GROUND: paint_ground(&im); break;
	case F3DS_TEX_ROCK: paint_rock(&im); break;
	case F3DS_TEX_ROAD:
		for (int c = 0; c < 8; ++c)
			road_column(&im, c);
		break;
	case F3DS_TEX_BUILDING: paint_building(&im); break;
	case F3DS_TEX_FOLIAGE: paint_foliage(&im); break;
	case F3DS_TEX_WATER: paint_water(&im); break;
	case F3DS_TEX_ENV: paint_env(&im); break;
	case F3DS_TEX_SPRITE: paint_sprite(&im); break;
	case F3DS_TEX_CLOUD: paint_cloud(&im); break;
	case F3DS_TEX_FOG: paint_fog(&im); break;
	case F3DS_TEX_ASPHALT: paint_asphalt(&im); break;
	default: break; /* white */
	}
	if (!flat(&im))
		return;
	if (id == F3DS_TEX_ROCK || id == F3DS_TEX_ROAD || id == F3DS_TEX_BUILDING)
		saturate(&im, 0.25f);
	if (id == F3DS_TEX_FOLIAGE) {
		saturate(&im, 0.30f);
		if (look & F3DS_LOOK_INK)
			ink_outlines(&im, im.width / F3DS_LEAF_COLUMNS, im.height / F3DS_LEAF_ROWS);
	}
}

void texture_downsample(const uint8_t *src, int width, int height, uint8_t *dst, bool cutout)
{
	const int w = width / 2, h = height / 2;
	for (int y = 0; y < h; ++y)
		for (int x = 0; x < w; ++x) {
			int sum[4] = { 0, 0, 0, 0 };
			for (int k = 0; k < 4; ++k) {
				const uint8_t *p = &src[4 * ((2 * y + (k >> 1)) * width + 2 * x + (k & 1))];
				for (int c = 0; c < 4; ++c)
					sum[c] += p[c];
			}
			uint8_t *o = &dst[4 * (y * w + x)];
			for (int c = 0; c < 4; ++c)
				o[c] = (uint8_t)((sum[c] + 2) / 4);
			if (cutout) {
				const int a = o[3] * 5 / 4;
				o[3] = (uint8_t)(a > 255 ? 255 : a);
			}
		}
}

/* Bits of x and y interleaved: the order of texels inside an 8 x 8 tile. */
static unsigned morton(unsigned x, unsigned y)
{
	unsigned m = 0;
	for (int i = 0; i < 3; ++i)
		m |= ((x >> i) & 1u) << (2 * i) | ((y >> i) & 1u) << (2 * i + 1);
	return m;
}

size_t texture_encode(const uint8_t *rgba, int width, int height, int format, void *out)
{
	uint8_t *o8 = out;
	uint16_t *o16 = out;
	for (int y = 0; y < height; ++y) {
		/* The GPU stores the row of v = 0 last. */
		const int row = height - 1 - y;
		for (int x = 0; x < width; ++x) {
			const uint8_t *p = &rgba[4 * (y * width + x)];
			const size_t at = (size_t)((row >> 3) * (width >> 3) + (x >> 3)) * 64 +
				morton((unsigned)x & 7u, (unsigned)row & 7u);
			switch (format) {
			case F3DS_FMT_A8:
				o8[at] = p[3];
				break;
			case F3DS_FMT_RGBA8:
				/* The PICA200 reads the bytes as alpha, blue, green, red. */
				o8[4 * at] = p[3];
				o8[4 * at + 1] = p[2];
				o8[4 * at + 2] = p[1];
				o8[4 * at + 3] = p[0];
				break;
			case F3DS_FMT_RGBA4:
				o16[at] = (uint16_t)((p[0] >> 4) << 12 | (p[1] >> 4) << 8 | (p[2] >> 4) << 4 | p[3] >> 4);
				break;
			case F3DS_FMT_RGB5A1:
				o16[at] = (uint16_t)((p[0] >> 3) << 11 | (p[1] >> 3) << 6 | (p[2] >> 3) << 1 | (p[3] >= 128));
				break;
			default:
				o16[at] = (uint16_t)((p[0] >> 3) << 11 | (p[1] >> 2) << 5 | p[2] >> 3);
				break;
			}
		}
	}
	return (size_t)width * height * (size_t)texture_bytes_per_pixel(format);
}
