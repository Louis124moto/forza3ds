#include "mapimage.h"
#include <stdlib.h>
#include "canvas.h"

static const uint8_t biomeColour[F3DS_BIOME_COUNT][3] = {
	{ 38, 96, 150 }, { 224, 204, 142 }, { 122, 150, 72 }, { 112, 166, 62 }, { 178, 154, 74 },
	{ 48, 108, 44 }, { 130, 164, 52 }, { 140, 132, 76 }, { 150, 138, 120 }, { 236, 242, 250 },
	{ 52, 124, 180 }, { 62, 136, 188 }, { 176, 150, 110 }, { 172, 172, 178 }, { 158, 134, 122 },
	{ 214, 172, 102 }, { 62, 94, 66 }, { 54, 42, 40 }
};

static uint16_t ground_pixel(const F3DSWorld *w, float x, float z, float step)
{
	const F3DSBiome b = world_biome(w, x, z);
	const float h = world_terrain_height(w, x, z);
	const float water = world_water_level(w, x, z);
	if (water != WORLD_DRY && water > h + 0.1f) {
		const float deep = clampf((water - h) / 20.0f, 0.0f, 1.0f);
		return RGB565C((int)(70 - 42 * deep), (int)(148 - 66 * deep), (int)(190 - 50 * deep));
	}
	/* Light from the north west picks out the relief. */
	const float slope = (h - world_terrain_height(w, x + step, z + step)) / step;
	const float shade = clampf(1.0f + slope * 0.9f, 0.60f, 1.30f);
	int c[3];
	for (int i = 0; i < 3; ++i)
		c[i] = (int)clampf(biomeColour[b][i] * shade, 0.0f, 255.0f);
	return RGB565C(c[0], c[1], c[2]);
}

static void plot(uint16_t *px, int size, int x, int y, uint16_t colour)
{
	if (x >= 0 && y >= 0 && x < size && y < size)
		px[y * size + x] = colour;
}

static void road_line(uint16_t *px, int size, float x0, float y0, float x1, float y1, int width,
	uint16_t colour)
{
	const int steps = 1 + (int)(2.0f * fmaxf(fabsf(x1 - x0), fabsf(y1 - y0)));
	for (int i = 0; i <= steps; ++i) {
		const float t = (float)i / steps;
		const int x = (int)lerpf(x0, x1, t), y = (int)lerpf(y0, y1, t);
		for (int dy = 0; dy < width; ++dy)
			for (int dx = 0; dx < width; ++dx)
				plot(px, size, x + dx - width / 2, y + dy - width / 2, colour);
	}
}

static void paint(const F3DSWorld *w, uint16_t *px, int size, bool detail)
{
	const float step = w->size / size;
	for (int j = 0; j < size; ++j)
		for (int i = 0; i < size; ++i)
			px[j * size + i] = ground_pixel(w, w->half - (i + 0.5f) * step,
				w->half - (j + 0.5f) * step, step);
	for (int i = 0; i < w->buildingCount && detail; ++i)
		plot(px, size, (int)((w->half - w->buildings[i].x) / step),
			(int)((w->half - w->buildings[i].z) / step), RGB565C(96, 84, 84));
	/* Small roads first, so that the main road stays on top. */
	static const uint16_t colour[F3DS_ROAD_TYPE_COUNT] = {
		RGB565C(255, 214, 90), RGB565C(246, 246, 246), RGB565C(224, 224, 228),
		RGB565C(150, 96, 50), RGB565C(206, 180, 140), RGB565C(255, 140, 40)
	};
	for (int type = F3DS_ROAD_TYPE_COUNT - 1; type >= 0; --type) {
		const int width = detail && (type <= F3DS_ROAD_SECONDARY || type == F3DS_ROAD_HIGHWAY) ? 2 : 1;
		for (int s = 0; s + 1 < w->sampleCount; ++s) {
			const F3DSRoadSample *a = &w->samples[s], *b = a + 1;
			if ((a->flags & F3DS_SAMPLE_LAST) || a->type != type || (a->flags & F3DS_SAMPLE_TUNNEL))
				continue;
			road_line(px, size, (w->half - a->x) / step, (w->half - a->z) / step,
				(w->half - b->x) / step, (w->half - b->z) / step, width, colour[type]);
		}
	}
	/* Tunnels run under the hill: a dashed dark line, over the ground. */
	for (int s = 0; s + 1 < w->sampleCount; ++s) {
		const F3DSRoadSample *a = &w->samples[s], *b = a + 1;
		if ((a->flags & F3DS_SAMPLE_LAST) || !(a->flags & F3DS_SAMPLE_TUNNEL) || ((s / 2) & 1))
			continue;
		road_line(px, size, (w->half - a->x) / step, (w->half - a->z) / step,
			(w->half - b->x) / step, (w->half - b->z) / step, 1, RGB565C(70, 70, 86));
	}
}

bool map_images_build(F3DSMapImages *m, const F3DSWorld *w)
{
	if (!m->detail)
		m->detail = malloc(sizeof(uint16_t) * MAP_DETAIL * MAP_DETAIL);
	if (!m->overview)
		m->overview = malloc(sizeof(uint16_t) * MAP_OVERVIEW * MAP_OVERVIEW);
	if (!m->detail || !m->overview) {
		map_images_free(m);
		return false;
	}
	paint(w, m->detail, MAP_DETAIL, true);
	paint(w, m->overview, MAP_OVERVIEW, false);
	return true;
}

void map_images_free(F3DSMapImages *m)
{
	free(m->detail);
	free(m->overview);
	m->detail = m->overview = NULL;
}
