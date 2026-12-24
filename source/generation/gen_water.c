/* Rivers, lakes and waterfalls follow the topology: a priority flood from the
 * sea gives every cell a downhill route and the level any hollow fills to. */
#include "gen.h"
#include <string.h>

#define LAKE_DEPTH 1.4f

typedef struct { float key; int32_t cell; } Item;
typedef struct { Item *items; int count, capacity; bool full; } Heap;

static void heap_push(Heap *h, float key, int32_t cell)
{
	if (h->count >= h->capacity) {
		h->full = true;
		return;
	}
	int i = h->count++;
	while (i > 0) {
		const int p = (i - 1) / 2;
		if (h->items[p].key <= key)
			break;
		h->items[i] = h->items[p];
		i = p;
	}
	h->items[i].key = key;
	h->items[i].cell = cell;
}

static Item heap_pop(Heap *h)
{
	const Item top = h->items[0], last = h->items[--h->count];
	int i = 0;
	for (;;) {
		int c = i * 2 + 1;
		if (c >= h->count)
			break;
		if (c + 1 < h->count && h->items[c + 1].key < h->items[c].key)
			++c;
		if (h->items[c].key >= last.key)
			break;
		h->items[i] = h->items[c];
		i = c;
	}
	if (h->count)
		h->items[i] = last;
	return top;
}

static float bheight(const F3DSGen *g, int cell)
{
	return g->h[(cell / g->w->bn) * 2 * g->w->n + (cell % g->w->bn) * 2];
}

/* The channel wanders: both ends of a stretch are moved by the same smooth
 * field, so the river stays in one piece. Nothing moves at the mouth. */
static void meander(const F3DSGen *g, float level, float half, float *x, float *z)
{
	const uint32_t seed = g->relief;
	const float amp = clampf(half * 0.9f, 6.0f, 12.0f) * smoothstepf(level / 3.0f);
	*x += amp * noise_fbm(seed + 51u, *x / 150.0f, *z / 150.0f, 2);
	*z += amp * noise_fbm(seed + 53u, *x / 150.0f, *z / 150.0f, 2);
}

/* Lower the ground along a stretch of river and mark its water. */
static int gen_maxi_water(int a, int b) { return a > b ? a : b; }

static void carve_river(F3DSGen *g, float ax, float az, float al, float bx, float bz, float bl, float half)
{
	const float reach = half + 22.0f;
	const int n = g->w->n, bn = g->w->bn;
	const float half_size = g->w->half;
	const int i0 = gen_clampi((int)((fminf(ax, bx) - reach + half_size) / g->w->cell), 0, n - 1);
	const int i1 = gen_clampi((int)((fmaxf(ax, bx) + reach + half_size) / g->w->cell) + 1, 0, n - 1);
	const int j0 = gen_clampi((int)((fminf(az, bz) - reach + half_size) / g->w->cell), 0, n - 1);
	const int j1 = gen_clampi((int)((fmaxf(az, bz) + reach + half_size) / g->w->cell) + 1, 0, n - 1);
	const float dx = bx - ax, dz = bz - az;
	const float len2 = dx * dx + dz * dz;
	for (int j = j0; j <= j1; ++j)
		for (int i = i0; i <= i1; ++i) {
			const float x = gen_x(g, i), z = gen_x(g, j);
			const float u = len2 > 0.0f ?
				clampf(((x - ax) * dx + (z - az) * dz) / len2, 0.0f, 1.0f) : 0.0f;
			const float ex = x - ax - dx * u, ez = z - az - dz * u;
			const float d = sqrtf(ex * ex + ez * ez);
			if (d > reach)
				continue;
			const float level = lerpf(al, bl, u);
			float target;
			if (d < half)
				target = level - 1.7f * (1.0f - 0.5f * (d / half) * (d / half));
			else
				{
				/* A flood plain first, then the valley side. */
				const float t = d - half;
				target = level - 0.4f + (t < 12.0f ? t * 0.14f : 1.68f + (t - 12.0f) * 0.42f);
			}
			float *h = &g->h[j * n + i];
			if (target < *h)
				*h = fmaxf(target, -28.0f);
			if (d < half + 11.0f + 0.5f * (g->w->biomeCell - WORLD_BIOME_CELL) && (i & 1) == 0 && (j & 1) == 0) {
				const int c = (j / 2) * bn + i / 2;
				if (!(g->wet[c] & GEN_WET_LAKE) && level > 0.3f &&
				    (g->wlevel[c] == WORLD_DRY || level < g->wlevel[c])) {
					g->wlevel[c] = level;
					g->wet[c] |= GEN_WET_RIVER;
				}
			}
		}
}

/* A basin dug into gentle high ground when the relief offers no lake. */
static void dig_lake(F3DSGen *g, uint32_t seed)
{
	F3DSRng r = rng_make(seed);
	const int n = g->w->n, bn = g->w->bn;
	const float k_plan = g->scale, hk = g->relief_scale;
	float bestX = 0.0f, bestZ = 0.0f, bestScore = 1e9f, bestLevel = 0.0f;
	const float radius = 150.0f * clampf(k_plan, 0.5f, 1.0f);
	for (int t = 0; t < 600; ++t) {
		const float x = rng_range(&r, -2400.0f, 2400.0f) * k_plan;
		const float z = rng_range(&r, -2400.0f, 2400.0f) * k_plan;
		const float h = gen_height_at(g, x, z);
		if (h < 18.0f * hk || h > 150.0f * hk)
			continue;
		float lo = h, hi = h;
		for (int k = 0; k < 16; ++k) {
			const float a = k * F3DS_PI / 8.0f;
			const float v = gen_height_at(g, x + cosf(a) * radius, z + sinf(a) * radius);
			lo = fminf(lo, v);
			hi = fmaxf(hi, v);
		}
		if (lo > 6.0f * hk && hi - lo < bestScore) {
			bestScore = hi - lo;
			bestX = x;
			bestZ = z;
			bestLevel = lo;
		}
	}
	if (bestScore >= 1e9f)
		return;
	const float level = bestLevel - 0.5f;
	for (int j = 0; j < n; ++j)
		for (int i = 0; i < n; ++i) {
			const float dx = gen_x(g, i) - bestX, dz = gen_x(g, j) - bestZ;
			const float d = sqrtf(dx * dx + dz * dz) / radius;
			if (d >= 1.0f)
				continue;
			float *h = &g->h[j * n + i];
			*h = fminf(*h, level + 1.5f - 6.5f * (1.0f - d * d));
			if ((i & 1) == 0 && (j & 1) == 0 && *h < level) {
				const int c = (j / 2) * bn + i / 2;
				g->wlevel[c] = level;
				g->wet[c] = GEN_WET_LAKE;
			}
		}
	g->w->lakeCount = 1;
}

bool gen_water(F3DSGen *g)
{
	const int bn = g->w->bn, cells = bn * bn;
	/* Upstream cells (256 m2 each) that make a river, and the size of a
	 * lake: both follow the area of the island. */
	const float cellArea = (g->w->biomeCell / WORLD_BIOME_CELL) * (g->w->biomeCell / WORLD_BIOME_CELL);
	/* Past 12 km the catchment that makes a river stops growing: the grid cells are bigger. */
	const float sc = fminf(g->scale, 1.5f);
	const float threshold = fmaxf(1100.0f * sc * sc / cellArea, 160.0f / cellArea);
	const int lakeMin = gen_maxi_water((int)(gen_clampi((int)(28.0f * sc), 10, 36) / cellArea), 6);
	const float narrow = 7.0f * clampf(g->scale + 0.4f, 0.6f, 1.0f);
	/* The distance to the sea is computed later: its buffer holds the
	 * flooded levels meanwhile. */
	float *filled = g->coast;
	int32_t *parent = malloc(sizeof(int32_t) * (size_t)cells);
	int32_t *order = malloc(sizeof(int32_t) * (size_t)cells);
	float *flow = malloc(sizeof(float) * (size_t)cells);
	Heap heap = { malloc(sizeof(Item) * (size_t)(cells / 2)), 0, cells / 2, false };
	bool ok = parent && order && flow && heap.items;
	if (!ok)
		goto done;

	for (int c = 0; c < cells; ++c) {
		g->wlevel[c] = WORLD_DRY;
		g->wet[c] = 0;
		/* Land is unvisited; the sea drains to nowhere. */
		const int x = c % bn, y = c / bn;
		const bool border = x == 0 || y == 0 || x == bn - 1 || y == bn - 1;
		parent[c] = !border && bheight(g, c) > 0.0f ? -2 : -1;
		filled[c] = fmaxf(bheight(g, c), 0.0f);
	}
	static const int dx[8] = { 1, -1, 0, 0, 1, 1, -1, -1 };
	static const int dy[8] = { 0, 0, 1, -1, 1, -1, 1, -1 };
	/* The flood starts from the shore only. */
	for (int c = 0; c < cells; ++c) {
		if (parent[c] != -1)
			continue;
		const int x = c % bn, y = c / bn;
		bool shore = bheight(g, c) > 0.0f;
		for (int d = 0; d < 8 && !shore; ++d) {
			const int nx = x + dx[d], ny = y + dy[d];
			shore = nx >= 0 && ny >= 0 && nx < bn && ny < bn && parent[ny * bn + nx] == -2;
		}
		if (shore)
			heap_push(&heap, filled[c], c);
	}
	int visited = 0;
	while (heap.count) {
		const int c = heap_pop(&heap).cell;
		order[visited++] = c;
		const int x = c % bn, y = c / bn;
		/* Visit order of the neighbours varies so that drainage does not
		 * prefer one compass direction. */
		const int turn = (int)(hash_u32((uint32_t)c) & 7u);
		for (int k = 0; k < 8; ++k) {
			const int d = (k + turn) & 7;
			const int nx = x + dx[d], ny = y + dy[d];
			if (nx < 0 || ny < 0 || nx >= bn || ny >= bn)
				continue;
			const int n = ny * bn + nx;
			if (parent[n] != -2)
				continue;
			parent[n] = c;
			filled[n] = fmaxf(bheight(g, n), filled[c] + 0.004f);
			heap_push(&heap, filled[n], n);
		}
	}
	if (heap.full) {
		ok = false;
		goto done;
	}
	/* Land the flood did not reach cannot exist; treat it as sea. */
	for (int c = 0; c < cells; ++c)
		if (parent[c] == -2)
			parent[c] = -1;
	gen_report(g, 43, "Rivières et lacs");

	for (int c = 0; c < cells; ++c)
		flow[c] = 1.0f;
	for (int k = visited - 1; k >= 0; --k) {
		const int c = order[k];
		if (parent[c] >= 0)
			flow[parent[c]] += flow[c];
	}

	/* Lakes: connected hollows deep and wide enough. "order" is reused as
	 * the flood stack and member list. */
	g->w->lakeCount = 0;
	for (int c = 0; c < cells; ++c)
		g->wet[c] = 0;
	for (int c = 0; c < cells; ++c) {
		if (g->wet[c] || parent[c] < 0 || filled[c] - bheight(g, c) < LAKE_DEPTH)
			continue;
		int n = 0, head = 0;
		order[n++] = c;
		g->wet[c] = 0x80;
		float level = filled[c];
		while (head < n) {
			const int q = order[head++];
			level = fminf(level, filled[q]);
			const int x = q % bn, y = q / bn;
			for (int d = 0; d < 4; ++d) {
				const int nx = x + dx[d], ny = y + dy[d];
				if (nx < 1 || ny < 1 || nx >= bn - 1 || ny >= bn - 1)
					continue;
				const int m = ny * bn + nx;
				if (!g->wet[m] && parent[m] >= 0 && filled[m] - bheight(g, m) >= LAKE_DEPTH) {
					g->wet[m] = 0x80;
					order[n++] = m;
				}
			}
		}
		const bool lake = n >= lakeMin && level > 1.0f;
		if (lake)
			g->w->lakeCount++;
		for (int k = 0; k < n; ++k) {
			const int q = order[k];
			if (lake && bheight(g, q) < level) {
				g->wet[q] = 0x80 | GEN_WET_LAKE;
				g->wlevel[q] = level;
			}
		}
	}
	for (int c = 0; c < cells; ++c)
		g->wet[c] &= GEN_WET_LAKE;

	/* Rivers: carve every channel cell towards its downstream neighbour. */
	g->w->riverCells = 0;
	g->w->fallCount = 0;
	for (int c = 0; c < cells; ++c) {
		const int p = parent[c];
		if (p < 0 || flow[c] < threshold || bheight(g, c) <= 0.0f)
			continue;
		if ((g->wet[c] & GEN_WET_LAKE) && (g->wet[p] & GEN_WET_LAKE))
			continue;
		g->w->riverCells++;
		const float half = clampf(narrow + (flow[c] - threshold) * 0.0016f, narrow, 15.0f);
		const float al = filled[c] - 0.7f;
		const float bl = parent[p] < 0 ? 0.0f : filled[p] - 0.7f;
		const float ax = gen_bx(g, c % bn), az = gen_bx(g, c / bn);
		const float bx = gen_bx(g, p % bn), bz = gen_bx(g, p / bn);
		float cx = ax, cz = az, ex = bx, ez = bz;
		meander(g, al, half, &cx, &cz);
		meander(g, bl, half, &ex, &ez);
		carve_river(g, cx, cz, al, ex, ez, bl, half);
		if (al - bl > 4.5f && g->w->fallCount < WORLD_FALL_MAX) {
			F3DSWaterfall *f = &g->w->falls[g->w->fallCount];
			bool close = false;
			for (int k = 0; k < g->w->fallCount && !close; ++k) {
				const float ex = g->w->falls[k].x - ax, ez = g->w->falls[k].z - az;
				close = ex * ex + ez * ez < 80.0f * 80.0f;
			}
			if (!close) {
				f->x = (ax + bx) * 0.5f;
				f->z = (az + bz) * 0.5f;
				f->top = al;
				f->bottom = bl;
				f->width = half * 1.4f;
				f->yaw = atan2f(bx - ax, bz - az);
				g->w->fallCount++;
			}
		}
	}
	if (g->w->lakeCount == 0)
		dig_lake(g, hash_seed(g->relief, 77));

	/* Water standing above the carved ground only. */
	for (int c = 0; c < cells; ++c)
		if (g->wlevel[c] != WORLD_DRY && bheight(g, c) > g->wlevel[c] + 1.5f) {
			g->wlevel[c] = WORLD_DRY;
			g->wet[c] = 0;
		}
done:
	free(parent);
	free(order);
	free(flow);
	free(heap.items);
	return ok;
}

/* Distance from every cell to the sea (two-pass chamfer transform). */
bool gen_coast(F3DSGen *g)
{
	const int bn = g->w->bn;
	float *d = g->coast;
	for (int c = 0; c < bn * bn; ++c)
		d[c] = bheight(g, c) <= 0.0f ? 0.0f : 1e9f;
	const float a = g->w->biomeCell, b = g->w->biomeCell * 1.41421356f;
	for (int pass = 0; pass < 2; ++pass) {
		const int step = pass ? -1 : 1;
		for (int y = pass ? bn - 1 : 0; y >= 0 && y < bn; y += step)
			for (int x = pass ? bn - 1 : 0; x >= 0 && x < bn; x += step) {
				float *v = &d[y * bn + x];
				const int px = x - step, py = y - step, qx = x + step;
				if (px >= 0 && px < bn)
					*v = fminf(*v, d[y * bn + px] + a);
				if (py >= 0 && py < bn) {
					*v = fminf(*v, d[py * bn + x] + a);
					if (px >= 0 && px < bn)
						*v = fminf(*v, d[py * bn + px] + b);
					if (qx >= 0 && qx < bn)
						*v = fminf(*v, d[py * bn + qx] + b);
				}
			}
	}
	return true;
}
