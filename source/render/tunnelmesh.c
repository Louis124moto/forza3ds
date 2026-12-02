/* Geometry of the tunnels. The terrain grid cannot hold a vertical mouth, so
 * the ground is cut away from PORTAL_REACH metres before to PORTAL_REACH
 * metres behind each portal plane and replaced by masonry: a cutting with
 * retaining walls in front, a facade with its arch, and a roof rising to the
 * hillside behind it. Inside, a closed vault carries its own lamp light. */
#include <string.h>
#include "sectorbuild.h"
#include "textures.h"

/* The vault of the coarse level and its lift above the road. */
#define ARCH0 4
#define ARCH1 2
#define FACADE_WING 2.5f
#define RIM 0.55f

static float cell_of(int lod) { return WORLD_SECTOR / (lod == SECTOR_LOD0 ? TERRAIN0_CELLS : TERRAIN1_CELLS); }

/* ---------------------------------------------------------------- ground -- */

float tunnel_grid_height(const F3DSWorld *w, int lod, float x, float z)
{
	const float y = world_terrain_height(w, x, z);
	if (lod == SECTOR_LOD0 || !w->tunnelCount)
		return y;
	/* The coarse triangles must not dip into a vault. */
	for (int i = 0; i < w->tunnelCount; ++i) {
		const F3DSTunnel *t = &w->tunnels[i];
		const F3DSPortal *a = &t->portal[0], *b = &t->portal[1];
		const float dx = x - a->x, dz = z - a->z;
		const float s = dx * a->fx + dz * a->fz, l = dz * a->fx - dx * a->fz;
		if (s < 0.5f || s > t->length - 0.5f || fabsf(l) > a->half + 10.0f)
			continue;
		return fmaxf(y, lerpf(a->y, b->y, s / t->length) + TUNNEL_CEILING + 0.8f);
	}
	return y;
}

float tunnel_drawn_ground(const F3DSWorld *w, int lod, float x, float z)
{
	if (lod == SECTOR_LOD0)
		return world_terrain_height(w, x, z);
	const float step = cell_of(lod);
	const float fx = floorf((x + w->half) / step) * step - w->half;
	const float fz = floorf((z + w->half) / step) * step - w->half;
	const float u = (x - fx) / step, v = (z - fz) / step;
	const float h00 = tunnel_grid_height(w, lod, fx, fz);
	const float h11 = tunnel_grid_height(w, lod, fx + step, fz + step);
	if (u > v) {
		const float h10 = tunnel_grid_height(w, lod, fx + step, fz);
		return h00 + (h10 - h00) * u + (h11 - h10) * v;
	}
	const float h01 = tunnel_grid_height(w, lod, fx, fz + step);
	return h00 + (h11 - h01) * u + (h01 - h00) * v;
}

float tunnel_skirt_height(const F3DSWorld *w, float x, float z, float y)
{
	for (int i = 0; i < w->tunnelCount; ++i) {
		const F3DSTunnel *t = &w->tunnels[i];
		const F3DSPortal *a = &t->portal[0], *b = &t->portal[1];
		const float dx = x - a->x, dz = z - a->z;
		const float s = dx * a->fx + dz * a->fz, l = dz * a->fx - dx * a->fz;
		if (s < 0.0f || s > t->length || fabsf(l) > a->half + 9.0f)
			continue;
		return fmaxf(y, lerpf(a->y, b->y, s / t->length) + TUNNEL_CEILING + 0.3f);
	}
	return y;
}

/* A point of the frame of a portal: s metres inside, l to the right. */
static void portal_point(const F3DSPortal *p, float s, float l, float *x, float *z)
{
	*x = p->x + p->fx * s - p->fz * l;
	*z = p->z + p->fz * s + p->fx * l;
}

/* Whether the square (or edge, when thin) meets the cut around a portal. */
static bool meets_cut(const F3DSPortal *p, float x0, float z0, float x1, float z1)
{
	const float width = p->half + PORTAL_MARGIN, e = 0.01f;
	float s0 = 1e9f, s1 = -1e9f, l0 = 1e9f, l1 = -1e9f;
	for (int k = 0; k < 4; ++k) {
		const float dx = (k & 1 ? x1 : x0) - p->x, dz = (k & 2 ? z1 : z0) - p->z;
		const float s = dx * p->fx + dz * p->fz, l = dz * p->fx - dx * p->fz;
		s0 = fminf(s0, s);
		s1 = fmaxf(s1, s);
		l0 = fminf(l0, l);
		l1 = fmaxf(l1, l);
	}
	if (s1 <= -PORTAL_REACH + e || s0 >= PORTAL_REACH - e || l1 <= -width + e || l0 >= width - e)
		return false;
	float ax = 1e9f, bx = -1e9f, az = 1e9f, bz = -1e9f;
	for (int k = 0; k < 4; ++k) {
		float x, z;
		portal_point(p, k & 1 ? PORTAL_REACH : -PORTAL_REACH, k & 2 ? width : -width, &x, &z);
		ax = fminf(ax, x);
		bx = fmaxf(bx, x);
		az = fminf(az, z);
		bz = fmaxf(bz, z);
	}
	return bx >= x0 - e && ax <= x1 + e && bz >= z0 - e && az <= z1 + e;
}

/* The portals close enough to a sector to cut it. */
static int portals_near(const F3DSBuild *c, const F3DSPortal **out)
{
	int n = 0;
	const float reach = PORTAL_REACH + 10.0f;
	for (int i = 0; i < c->w->tunnelCount; ++i)
		for (int e = 0; e < 2; ++e) {
			const F3DSPortal *p = &c->w->tunnels[i].portal[e];
			if (p->x > c->ox - reach && p->x < c->ox + WORLD_SECTOR + reach &&
			    p->z > c->oz - reach && p->z < c->oz + WORLD_SECTOR + reach)
				out[n++] = p;
		}
	return n;
}

/* A polygon of terrain being cut: a triangle gains at most a corner per cut. */
#define CORNERS 12
typedef struct { F3DSVertex v[CORNERS]; int n; } Poly;

static F3DSVertex between(const F3DSVertex *a, const F3DSVertex *b, float t)
{
	F3DSVertex o;
	#define MIX(f) o.f = (__typeof__(o.f))lroundf(lerpf((float)a->f, (float)b->f, t))
	o.x = lerpf(a->x, b->x, t);
	o.y = lerpf(a->y, b->y, t);
	o.z = lerpf(a->z, b->z, t);
	MIX(u); MIX(v);
	MIX(nx); MIX(ny); MIX(nz); MIX(nw);
	MIX(r); MIX(g); MIX(b); MIX(a);
	#undef MIX
	return o;
}

/* Splits a polygon along the line a*x + b*z = c (sector coordinates). */
static void split(const Poly *in, float a, float b, float c, Poly *over, Poly *under)
{
	over->n = under->n = 0;
	for (int i = 0; i < in->n; ++i) {
		const F3DSVertex *p = &in->v[i], *q = &in->v[(i + 1) % in->n];
		const float dp = a * p->x + b * p->z - c, dq = a * q->x + b * q->z - c;
		if (dp >= 0.0f && over->n < CORNERS)
			over->v[over->n++] = *p;
		if (dp <= 0.0f && under->n < CORNERS)
			under->v[under->n++] = *p;
		if ((dp > 0.0f && dq < 0.0f) || (dp < 0.0f && dq > 0.0f)) {
			const F3DSVertex m = between(p, q, dp / (dp - dq));
			if (over->n < CORNERS)
				over->v[over->n++] = m;
			if (under->n < CORNERS)
				under->v[under->n++] = m;
		}
	}
}

static void put(F3DSBuilder *b, const F3DSVertex *v)
{
	if (b->count >= b->capacity)
		b->overflow = true;
	else
		b->data[b->count++] = *v;
}

/* Draws what remains of a triangle outside every cut. */
static void cut_triangle(F3DSBuild *c, const Poly *tri, const F3DSPortal *const *portals, int count,
	int from)
{
	if (tri->n < 3)
		return;
	if (from >= count) {
		for (int i = 1; i + 1 < tri->n; ++i) {
			/* Slivers left by cuts through a corner. */
			const float area = (tri->v[i].x - tri->v[0].x) * (tri->v[i + 1].z - tri->v[0].z) -
				(tri->v[i].z - tri->v[0].z) * (tri->v[i + 1].x - tri->v[0].x);
			if (fabsf(area) < 0.02f)
				continue;
			put(c->b, &tri->v[0]);
			put(c->b, &tri->v[i]);
			put(c->b, &tri->v[i + 1]);
		}
		return;
	}
	const F3DSPortal *p = portals[from];
	const float px = p->x - c->ox, pz = p->z - c->oz;
	const float width = p->half + PORTAL_MARGIN;
	/* s = f . (point - portal), l = r . (point - portal) with r = (-fz, fx). */
	const float line[4][3] = {
		{ p->fx, p->fz, p->fx * px + p->fz * pz + PORTAL_REACH },
		{ -p->fx, -p->fz, -(p->fx * px + p->fz * pz) + PORTAL_REACH },
		{ -p->fz, p->fx, -p->fz * px + p->fx * pz + width },
		{ p->fz, -p->fx, p->fz * px - p->fx * pz + width },
	};
	Poly rest = *tri;
	for (int k = 0; k < 4 && rest.n >= 3; ++k) {
		Poly outside, inside;
		split(&rest, line[k][0], line[k][1], line[k][2], &outside, &inside);
		cut_triangle(c, &outside, portals, count, from + 1);
		rest = inside;
	}
}

static void hole(F3DSBuild *c, uint32_t at)
{
	if (c->m->holeCount < SECTOR_HOLES_MAX)
		c->m->hole[c->m->holeCount++] = (uint16_t)at;
}

/* Cells and skirts of the shared pattern that a portal cuts: they are left out
 * of the indexed draw, and the cells are redrawn without the cut part. */
static void cut_cells(F3DSBuild *c, const F3DSPortal *const *portals, int count)
{
	const int n = c->lod == SECTOR_LOD0 ? TERRAIN0_CELLS : TERRAIN1_CELLS, row = n + 1, half = n / 2;
	const float step = cell_of(c->lod);
	const int i0 = (c->quad & 1) * half, j0 = (c->quad >> 1) * half;
	const uint32_t start = c->m->quad[c->quad].terrain.start;
	for (int j = j0; j < j0 + half; ++j)
		for (int i = i0; i < i0 + half; ++i) {
			const float x = c->ox + i * step, z = c->oz + j * step;
			const F3DSPortal *cutting[4];
			int cuts = 0;
			for (int k = 0; k < count && cuts < 4; ++k)
				if (meets_cut(portals[k], x, z, x + step, z + step))
					cutting[cuts++] = portals[k];
			if (!cuts)
				continue;
			hole(c, start + (uint32_t)((j - j0) * half + (i - i0)) * 6u);
			const int a = j * row + i;
			const int tri[2][3] = { { a, a + row, a + row + 1 }, { a, a + row + 1, a + 1 } };
			for (int t = 0; t < 2; ++t) {
				Poly p = { .n = 3 };
				for (int v = 0; v < 3; ++v)
					p.v[v] = c->b->data[tri[t][v]];
				cut_triangle(c, &p, cutting, cuts, 0);
			}
		}
	for (int side = 0; side < 2; ++side) {
		const bool alongX = side == 0;
		const int edge = alongX ? (c->quad >> 1) : 2 + (c->quad & 1);
		const int from = alongX ? i0 : j0;
		for (int k = from; k < from + half; ++k) {
			const float at = (edge == 1 || edge == 3 ? n : 0) * step;
			const float x = c->ox + (alongX ? k * step : at);
			const float z = c->oz + (alongX ? at : k * step);
			for (int q = 0; q < count; ++q)
				if (meets_cut(portals[q], x, z, x + (alongX ? step : 0.0f),
				    z + (alongX ? 0.0f : step))) {
					hole(c, start + (uint32_t)(half * half + side * half + (k - from)) * 6u);
					break;
				}
		}
	}
}

/* Distances along a straight line, from t0 to t1, where the ground of a level
 * may bend: its triangles are straight in between. */
#define BREAKS 40

static int breaks(const F3DSBuild *c, float x0, float z0, float dx, float dz, float t0, float t1,
	float *out)
{
	const float step = cell_of(c->lod), half = c->w->half;
	int n = 0;
	out[n++] = t0;
	/* Grid lines across x, across z and along the diagonals. */
	const float base[3] = { x0 + half, z0 + half, (x0 + half) - (z0 + half) };
	const float rate[3] = { dx, dz, dx - dz };
	for (int k = 0; k < 3; ++k) {
		if (fabsf(rate[k]) < 1e-4f)
			continue;
		const float a = (base[k] + rate[k] * t0) / step, b = (base[k] + rate[k] * t1) / step;
		for (float line = ceilf(fminf(a, b)); line <= fmaxf(a, b) && n < BREAKS - 1; line += 1.0f) {
			const float t = (line * step - base[k]) / rate[k];
			if (t > t0 + 0.02f && t < t1 - 0.02f)
				out[n++] = t;
		}
	}
	out[n++] = t1;
	for (int i = 1; i < n; ++i) {
		const float v = out[i];
		int j = i;
		for (; j > 0 && out[j - 1] > v; --j)
			out[j] = out[j - 1];
		out[j] = v;
	}
	return n;
}

static void ground_vertex_data(const F3DSBuild *c, float x, float z, float y, F3DSColor *colour,
	float *rock)
{
	const float e = 4.0f;
	const float gx = (world_terrain_height(c->w, x + e, z) - world_terrain_height(c->w, x - e, z)) /
		(2.0f * e);
	const float gz = (world_terrain_height(c->w, x, z + e) - world_terrain_height(c->w, x, z - e)) /
		(2.0f * e);
	*colour = sector_ground_colour(c->w, x, z, y, fminf(hypotf(gx, gz), 0.7f), rock);
}

/* A quad of natural ground over the masonry. */
static void turf(F3DSBuild *c, const FVec3 p[4], FVec3 out)
{
	FVec3 q[4];
	for (int i = 0; i < 4; ++i)
		q[i] = sector_local(c, p[i].x, p[i].y, p[i].z);
	float rock;
	F3DSColor colour;
	const float mx = (p[0].x + p[2].x) * 0.5f, mz = (p[0].z + p[2].z) * 0.5f;
	ground_vertex_data(c, mx, mz, (p[0].y + p[2].y) * 0.5f, &colour, &rock);
	c->b->factor = rock;
	mb_quad_uv(c->b, q[0], q[1], q[2], q[3], q[0].x / 8.0f, q[0].z / 8.0f, q[2].x / 8.0f,
		q[2].z / 8.0f, out, colour);
	c->b->factor = 1.0f;
}

/* The roof from the top of a facade to the hillside, and the banks that close
 * its sides. */
static void roof(F3DSBuild *c, const F3DSPortal *p)
{
	const float width = p->half + PORTAL_MARGIN;
	const FVec3 up = fvec3(0.0f, 1.0f, 0.0f);
	float x0, z0, t[BREAKS];
	float mx, mz;
	portal_point(p, PORTAL_REACH * 0.5f, 0.0f, &mx, &mz);
	c->b->sun = sector_sun_visibility(c->w, mx, p->top + 0.5f, mz, c->sun);
	portal_point(p, PORTAL_REACH, 0.0f, &x0, &z0);
	int n = breaks(c, x0, z0, -p->fz, p->fx, -width, width, t);
	for (int i = 0; i + 1 < n; ++i) {
		FVec3 q[4];
		for (int k = 0; k < 2; ++k) {
			const float l = t[i + k];
			float x, z;
			portal_point(p, 0.0f, l, &x, &z);
			q[k] = fvec3(x, p->top, z);
			portal_point(p, PORTAL_REACH, l, &x, &z);
			q[3 - k] = fvec3(x, tunnel_drawn_ground(c->w, c->lod, x, z), z);
		}
		turf(c, q, up);
	}
	for (int side = -1; side <= 1; side += 2) {
		const float l = side * width;
		portal_point(p, 0.0f, l, &x0, &z0);
		n = breaks(c, x0, z0, p->fx, p->fz, 0.0f, PORTAL_REACH, t);
		float x, z;
		portal_point(p, PORTAL_REACH, l, &x, &z);
		const float end = tunnel_drawn_ground(c->w, c->lod, x, z);
		for (int i = 0; i + 1 < n; ++i) {
			float lid[2], land[2];
			FVec3 q[4];
			for (int k = 0; k < 2; ++k) {
				portal_point(p, t[i + k], l, &x, &z);
				lid[k] = lerpf(p->top, end, t[i + k] / PORTAL_REACH);
				land[k] = tunnel_drawn_ground(c->w, c->lod, x, z);
				q[k] = fvec3(x, lid[k], z);
				q[3 - k] = fvec3(x, land[k], z);
			}
			/* Seen from the roof where the land is higher, from outside
			 * where it is lower. */
			const float face = (land[0] + land[1] > lid[0] + lid[1] ? -1.0f : 1.0f) * side;
			turf(c, q, fvec3(-p->fz * face, 0.0f, p->fx * face));
		}
	}
	c->b->sun = 1.0f;
}

void tunnel_ground_part(F3DSBuild *c)
{
	if (!c->w->tunnelCount)
		return;
	const F3DSPortal *portals[WORLD_TUNNEL_MAX * 2];
	const int count = portals_near(c, portals);
	if (!count)
		return;
	cut_cells(c, portals, count);
	for (int k = 0; k < count; ++k)
		if (sector_in_quad(c, portals[k]->x, portals[k]->z))
			roof(c, portals[k]);
}

/* --------------------------------------------------------------- masonry -- */

#define CONCRETE_U (F3DS_ROADTEX_CONCRETE / 8.0f)

/* A quad of concrete, textured by its size. */
static void concrete(F3DSBuild *c, const FVec3 p[4], FVec3 out, float width, float height,
	F3DSColor colour)
{
	FVec3 q[4];
	for (int i = 0; i < 4; ++i)
		q[i] = sector_local(c, p[i].x, p[i].y, p[i].z);
	const float u1 = CONCRETE_U + (0.012f + 0.976f * clampf(width / 8.0f, 0.1f, 1.0f)) / 8.0f;
	mb_quad_uv(c->b, q[0], q[1], q[2], q[3], CONCRETE_U + 0.012f / 8.0f, 0.0f, u1, height / 8.0f,
		out, colour);
}

/* Height of the floor of a cutting, s metres before the portal (s < 0). */
static float cutting_floor(const F3DSBuild *c, const F3DSPortal *p, float s)
{
	float x, z;
	portal_point(p, s, 0.0f, &x, &z);
	F3DSRoadHit hit;
	return world_road_nearest(c->w, x, z, 4.0f, &hit) ? hit.y : p->y;
}

/* Arch point k of n: offset and height above the road, "grow" metres out. */
static void arch(const F3DSPortal *p, int k, int n, float grow, float *l, float *h)
{
	const float a = F3DS_PI * (float)k / n;
	*l = (p->half + grow) * cosf(a);
	*h = TUNNEL_WALL + (TUNNEL_CEILING - TUNNEL_WALL + grow) * sinf(a);
}

static void facade(F3DSBuild *c, const F3DSPortal *p)
{
	const F3DSColor stone = { 0.86f, 0.83f, 0.78f }, trim = { 0.55f, 0.52f, 0.50f };
	const FVec3 out = fvec3(-p->fx, 0.0f, -p->fz);
	const int n = c->lod == SECTOR_LOD0 ? ARCH0 : ARCH1;
	const float edge = p->half + FACADE_WING, foot = p->y - 1.0f;
	float x, z;
	portal_point(p, -1.5f, 0.0f, &x, &z);
	c->b->sun = sector_sun_visibility(c->w, x, p->y + 4.0f, z, c->sun);
	#define AT(s, l, y) do { portal_point(p, (s), (l), &x, &z); q[at++] = fvec3(x, (y), z); } while (0)
	FVec3 q[4];
	int at;
	/* The two piers. */
	for (int side = -1; side <= 1; side += 2) {
		at = 0;
		AT(0.0f, side * p->half, foot);
		AT(0.0f, side * edge, foot);
		AT(0.0f, side * edge, p->top);
		AT(0.0f, side * p->half, p->top);
		concrete(c, q, out, FACADE_WING, p->top - foot, stone);
		/* The end of the wing. */
		at = 0;
		AT(0.0f, side * edge, foot);
		AT(1.2f, side * edge, foot);
		AT(1.2f, side * edge, p->top);
		AT(0.0f, side * edge, p->top);
		concrete(c, q, fvec3(-p->fz * side, 0.0f, p->fx * side), 1.2f, p->top - foot, trim);
	}
	/* Above the arch, and the stones around it. */
	for (int k = 0; k < n; ++k) {
		float l0, h0, l1, h1, o0, g0, o1, g1;
		arch(p, k, n, 0.0f, &l0, &h0);
		arch(p, k + 1, n, 0.0f, &l1, &h1);
		at = 0;
		AT(0.0f, l0, p->y + h0);
		AT(0.0f, l1, p->y + h1);
		AT(0.0f, l1, p->top);
		AT(0.0f, l0, p->top);
		concrete(c, q, out, fabsf(l0 - l1), p->top - p->y - h0, stone);
		arch(p, k, n, RIM, &o0, &g0);
		arch(p, k + 1, n, RIM, &o1, &g1);
		at = 0;
		AT(-0.12f, l0, p->y + h0);
		AT(-0.12f, l1, p->y + h1);
		AT(-0.12f, o1, p->y + g1);
		AT(-0.12f, o0, p->y + g0);
		concrete(c, q, out, 4.0f, RIM, trim);
	}
	for (int side = -1; side <= 1; side += 2) {
		at = 0;
		AT(-0.12f, side * p->half, foot);
		AT(-0.12f, side * (p->half + RIM), foot);
		AT(-0.12f, side * (p->half + RIM), p->y + TUNNEL_WALL);
		AT(-0.12f, side * p->half, p->y + TUNNEL_WALL);
		concrete(c, q, out, RIM, TUNNEL_WALL, trim);
	}
	/* The coping along the top. */
	at = 0;
	AT(-0.45f, -edge, p->top);
	AT(-0.45f, edge, p->top);
	AT(-0.45f, edge, p->top + 0.45f);
	AT(-0.45f, -edge, p->top + 0.45f);
	concrete(c, q, out, 8.0f, 0.45f, trim);
	at = 0;
	AT(-0.45f, -edge, p->top + 0.45f);
	AT(-0.45f, edge, p->top + 0.45f);
	AT(0.8f, edge, p->top + 0.45f);
	AT(0.8f, -edge, p->top + 0.45f);
	concrete(c, q, fvec3(0.0f, 1.0f, 0.0f), 8.0f, 1.25f, stone);
	#undef AT
	c->b->sun = 1.0f;
}

/* The floor and the retaining walls in front of a portal. */
static void cutting(F3DSBuild *c, const F3DSPortal *p)
{
	const F3DSColor stone = { 0.76f, 0.73f, 0.68f }, floor = { 0.55f, 0.52f, 0.47f };
	const float width = p->half + PORTAL_MARGIN;
	float x, z, t[BREAKS];
	portal_point(p, -PORTAL_REACH * 0.5f, 0.0f, &x, &z);
	c->b->sun = sector_sun_visibility(c->w, x, p->y + 1.5f, z, c->sun);
	const int slices = c->lod == SECTOR_LOD0 ? 3 : 1;
	for (int i = 0; i < slices; ++i) {
		FVec3 q[4];
		for (int k = 0; k < 2; ++k) {
			const float s = -PORTAL_REACH * (1.0f - (float)(i + k) / slices);
			const float y = cutting_floor(c, p, s) - 0.03f;
			portal_point(p, s, -width, &x, &z);
			q[k ? 3 : 0] = fvec3(x, y, z);
			portal_point(p, s, width, &x, &z);
			q[k ? 2 : 1] = fvec3(x, y, z);
		}
		concrete(c, q, fvec3(0.0f, 1.0f, 0.0f), 8.0f, PORTAL_REACH / slices, floor);
	}
	for (int side = -1; side <= 1; side += 2) {
		float x0, z0;
		portal_point(p, 0.0f, side * width, &x0, &z0);
		const int n = breaks(c, x0, z0, p->fx, p->fz, -PORTAL_REACH, 0.0f, t);
		for (int i = 0; i + 1 < n; ++i) {
			float base[2], land[2];
			FVec3 a[2], b[2];
			for (int k = 0; k < 2; ++k) {
				base[k] = cutting_floor(c, p, t[i + k]) - 0.3f;
				portal_point(p, t[i + k], side * width, &x, &z);
				land[k] = tunnel_drawn_ground(c->w, c->lod, x, z) + 0.05f;
				a[k] = fvec3(x, base[k], z);
				b[k] = fvec3(x, land[k], z);
			}
			const float rise = land[0] - base[0] + land[1] - base[1];
			const float face = rise > 0.0f ? -(float)side : (float)side;
			const FVec3 q[4] = { a[0], a[1], b[1], b[0] };
			concrete(c, q, fvec3(-p->fz * face, 0.0f, p->fx * face), t[i + 1] - t[i],
				fabsf(rise) * 0.5f, stone);
			if (rise > 1.2f) {
				/* A ledge covering the seam with the hillside. */
				FVec3 ledge[4] = { b[0], b[1], b[1], b[0] };
				ledge[2].x -= p->fz * side * 0.5f;
				ledge[2].z += p->fx * side * 0.5f;
				ledge[3].x -= p->fz * side * 0.5f;
				ledge[3].z += p->fx * side * 0.5f;
				ledge[0].y += 0.06f;
				ledge[1].y += 0.06f;
				for (int k = 2; k < 4; ++k)
					ledge[k].y = fmaxf(tunnel_drawn_ground(c->w, c->lod, ledge[k].x,
						ledge[k].z), ledge[3 - k].y - 0.06f) + 0.06f;
				concrete(c, ledge, fvec3(0.0f, 1.0f, 0.0f), t[i + 1] - t[i], 0.5f, stone);
			}
		}
	}
	c->b->sun = 1.0f;
}

void tunnel_masonry(F3DSBuild *c)
{
	for (int i = 0; i < c->w->tunnelCount; ++i)
		for (int e = 0; e < 2; ++e) {
			const F3DSPortal *p = &c->w->tunnels[i].portal[e];
			if (p->x < c->ox || p->x >= c->ox + WORLD_SECTOR || p->z < c->oz ||
			    p->z >= c->oz + WORLD_SECTOR || !sector_in_quad(c, p->x, p->z))
				continue;
			facade(c, p);
			cutting(c, p);
		}
}

/* ---------------------------------------------------------------- inside -- */

/* One stretch of the vault between two points of the road. */
static void stretch(F3DSBuild *c, const F3DSTunnel *t, int from, int to)
{
	const F3DSWorld *w = c->w;
	const F3DSPortal *p = &t->portal[0];
	const F3DSRoadSample *a = &w->samples[from], *b = &w->samples[to];
	const int n = c->lod == SECTOR_LOD0 ? ARCH0 : ARCH1;
	const float rx = -p->fz, rz = p->fx;
	/* Lamps hang over every other point: the light swells under them, and
	 * daylight reaches a little way in from the mouths. */
	float glow[2];
	for (int k = 0; k < 2; ++k) {
		const int s = k ? to : from;
		const int near = s - t->first < t->last - s ? s - t->first : t->last - s;
		glow[k] = ((s - t->first) & 1 ? 1.0f : 0.72f) + (near < 3 ? 0.14f * (3 - near) : 0.0f);
	}
	const float glowMid = (glow[0] + glow[1]) * 0.5f;
	const float v0 = (float)((from - t->first) & 7), v1 = v0 + (float)(to - from);
	#define AT(s, l, h) sector_local(c, (s)->x + rx * (l), (s)->y + (h), (s)->z + rz * (l))
	#define TINT(r, g, bl) RGBF(fminf((r) * glowMid, 1.0f), fminf((g) * glowMid, 1.0f), \
		fminf((bl) * glowMid, 1.0f))
	const float u0 = CONCRETE_U + 0.012f / 8.0f, u1 = CONCRETE_U + 0.988f / 8.0f;
	const float half = p->half;
	/* The road, and the gutters beside it. */
	const float road = road_half_width(a->type), lift = road_deck_lift(a->type);
	const float column = (float)a->type / 8.0f;
	mb_quad_uv(c->b, AT(a, -road, lift), AT(a, road, lift), AT(b, road, lift), AT(b, -road, lift),
		column + 0.012f / 8.0f, v0, column + 0.988f / 8.0f, v1, fvec3(0, 1, 0),
		TINT(0.80f, 0.72f, 0.58f));
	for (int side = -1; side <= 1; side += 2) {
		const float in = side * road, out = side * half;
		mb_quad_uv(c->b, AT(a, in, lift * 0.5f), AT(a, out, 0.02f), AT(b, out, 0.02f),
			AT(b, in, lift * 0.5f), u0, v0, u0 + 0.02f, v1, fvec3(0, 1, 0),
			TINT(0.40f, 0.36f, 0.30f));
		/* Wall: a pale lining up to the springing of the vault. */
		const FVec3 face = fvec3(-rx * side, 0.0f, -rz * side);
		mb_quad_uv(c->b, AT(a, out, 0.0f), AT(b, out, 0.0f), AT(b, out, 1.1f), AT(a, out, 1.1f),
			u0, v0, u0 + 0.05f, v1, face, TINT(0.46f, 0.40f, 0.32f));
		mb_quad_uv(c->b, AT(a, out, 1.1f), AT(b, out, 1.1f), AT(b, out, TUNNEL_WALL),
			AT(a, out, TUNNEL_WALL), u0, v0, u1, v1, face, TINT(0.94f, 0.80f, 0.54f));
	}
	for (int k = 0; k < n; ++k) {
		float l0, h0, l1, h1;
		arch(p, k, n, 0.0f, &l0, &h0);
		arch(p, k + 1, n, 0.0f, &l1, &h1);
		const float shade = k == 0 || k == n - 1 ? 0.72f : 0.52f;
		mb_quad_uv(c->b, AT(a, l0, h0), AT(b, l0, h0), AT(b, l1, h1), AT(a, l1, h1), u0, v0,
			u1, v1, fvec3(-rx * (l0 + l1), -1.0f, -rz * (l0 + l1)),
			TINT(shade, shade * 0.88f, shade * 0.68f));
	}
	/* The row of lamps under the crown. */
	for (int s = from; s < to; ++s) {
		const F3DSRoadSample *q = &w->samples[s];
		if (!((s - t->first) & 1) && c->lod == SECTOR_LOD0)
			continue;
		const F3DSRoadSample *e = q + 1;
		const F3DSRoadSample end = { .x = lerpf(q->x, e->x, 0.3f), .z = lerpf(q->z, e->z, 0.3f),
			.y = lerpf(q->y, e->y, 0.3f) };
		const float hq = TUNNEL_CEILING - 0.12f;
		mb_quad_uv(c->b, AT(q, -0.45f, hq), AT((&end), -0.45f, hq), AT((&end), 0.45f, hq),
			AT(q, 0.45f, hq), u1 - 0.01f, 0.0f, u1, 0.1f, fvec3(0, -1, 0),
			RGBF(1.0f, 0.96f, 0.72f));
	}
	#undef AT
	#undef TINT
}

void tunnel_inside_part(F3DSBuild *c)
{
	const F3DSWorld *w = c->w;
	/* The coarse level joins the segments two by two: the road is straight. */
	const int stride = c->lod == SECTOR_LOD0 ? 1 : 2;
	for (int i = 0; i < w->tunnelCount; ++i) {
		const F3DSTunnel *t = &w->tunnels[i];
		for (int s = t->first; s < t->last; s += stride) {
			const F3DSRoadSample *a = &w->samples[s];
			if (a->x < c->ox || a->x >= c->ox + WORLD_SECTOR || a->z < c->oz ||
			    a->z >= c->oz + WORLD_SECTOR || !sector_in_quad(c, a->x, a->z))
				continue;
			stretch(c, t, s, s + stride < t->last ? s + stride : t->last);
		}
	}
}
