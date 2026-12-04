#include "meshbuild.h"

void mb_init(F3DSBuilder *b, F3DSVertex *data, uint32_t capacity)
{
	b->data = data;
	b->count = 0;
	b->capacity = capacity;
	b->overflow = false;
	b->sun = 1.0f;
	b->factor = 1.0f;
}

static int16_t to_uv(float v)
{
	return (int16_t)lroundf(clampf(v * F3DS_UV_ONE, -32767.0f, 32767.0f));
}

static int8_t to_snorm(float v) { return (int8_t)lroundf(clampf(v, -1.0f, 1.0f) * 127.0f); }
static uint8_t to_byte(float v) { return (uint8_t)(clampf(v, 0.0f, 1.0f) * 255.0f + 0.5f); }

void mb_vertex(F3DSBuilder *b, FVec3 p, FVec3 n, float u, float v, F3DSColor c)
{
	if (b->count >= b->capacity) {
		b->overflow = true;
		return;
	}
	F3DSVertex *o = &b->data[b->count++];
	o->x = p.x;
	o->y = p.y;
	o->z = p.z;
	o->u = to_uv(u);
	o->v = to_uv(v);
	o->nx = to_snorm(n.x);
	o->ny = to_snorm(n.y);
	o->nz = to_snorm(n.z);
	o->nw = to_snorm(b->factor);
	o->r = to_byte(c.r);
	o->g = to_byte(c.g);
	o->b = to_byte(c.b);
	o->a = to_byte(b->sun);
}

F3DSRange mb_since(const F3DSBuilder *b, uint32_t start)
{
	const F3DSRange r = { start, b->count - start };
	return r;
}

void mb_tri(F3DSBuilder *b, const FVec3 p[3], const float uv[6], FVec3 out, F3DSColor c)
{
	FVec3 n = fvec3_cross(fvec3_sub(p[1], p[0]), fvec3_sub(p[2], p[0]));
	int order[3] = { 0, 1, 2 };
	if (fvec3_dot(n, out) < 0.0f) {
		order[1] = 2;
		order[2] = 1;
		n = fvec3_scale(n, -1.0f);
	}
	const float len = fvec3_len(n);
	if (len < 1e-7f)
		return;
	n = fvec3_scale(n, 1.0f / len);
	for (int i = 0; i < 3; ++i) {
		const int k = order[i];
		mb_vertex(b, p[k], n, uv ? uv[2 * k] : 0.0f, uv ? uv[2 * k + 1] : 0.0f, c);
	}
}

void mb_quad(F3DSBuilder *b, FVec3 p0, FVec3 p1, FVec3 p2, FVec3 p3, FVec3 out, F3DSColor c)
{
	const FVec3 first[3] = { p0, p1, p2 }, second[3] = { p0, p2, p3 };
	mb_tri(b, first, NULL, out, c);
	mb_tri(b, second, NULL, out, c);
}

void mb_quad_uv(F3DSBuilder *b, FVec3 p0, FVec3 p1, FVec3 p2, FVec3 p3,
	float u0, float v0, float u1, float v1, FVec3 out, F3DSColor c)
{
	const FVec3 first[3] = { p0, p1, p2 }, second[3] = { p0, p2, p3 };
	const float uvA[6] = { u0, v0, u1, v0, u1, v1 }, uvB[6] = { u0, v0, u1, v1, u0, v1 };
	mb_tri(b, first, uvA, out, c);
	mb_tri(b, second, uvB, out, c);
}

void mb_hexa(F3DSBuilder *b, const FVec3 k[8], F3DSColor c, int faces)
{
	static const int idx[6][4] = {
		{ 0, 1, 2, 3 }, { 4, 5, 6, 7 }, { 0, 1, 5, 4 }, { 3, 2, 6, 7 }, { 1, 2, 6, 5 }, { 0, 3, 7, 4 }
	};
	FVec3 mid = fvec3(0, 0, 0);
	for (int i = 0; i < 8; ++i)
		mid = fvec3_add(mid, fvec3_scale(k[i], 0.125f));
	for (int f = 0; f < 6; ++f) {
		if (!(faces & (1 << f)))
			continue;
		const FVec3 p0 = k[idx[f][0]], p1 = k[idx[f][1]], p2 = k[idx[f][2]], p3 = k[idx[f][3]];
		const FVec3 centre = fvec3_scale(fvec3_add(fvec3_add(p0, p1), fvec3_add(p2, p3)), 0.25f);
		mb_quad(b, p0, p1, p2, p3, fvec3_sub(centre, mid), c);
	}
}

void mb_box(F3DSBuilder *b, float x0, float y0, float z0, float x1, float y1, float z1,
	F3DSColor c, int faces)
{
	const FVec3 k[8] = {
		{ x0, y0, z0 }, { x1, y0, z0 }, { x1, y0, z1 }, { x0, y0, z1 },
		{ x0, y1, z0 }, { x1, y1, z0 }, { x1, y1, z1 }, { x0, y1, z1 }
	};
	mb_hexa(b, k, c, faces);
}

void mb_frustum(F3DSBuilder *b, float y0, float rear0, float front0, float w0,
	float y1, float rear1, float front1, float w1, F3DSColor c, int faces)
{
	const FVec3 k[8] = {
		{ -w0, y0, rear0 }, { w0, y0, rear0 }, { w0, y0, front0 }, { -w0, y0, front0 },
		{ -w1, y1, rear1 }, { w1, y1, rear1 }, { w1, y1, front1 }, { -w1, y1, front1 }
	};
	mb_hexa(b, k, c, faces);
}

void mb_beam(F3DSBuilder *b, FVec3 a, FVec3 e, float half, F3DSColor c)
{
	const FVec3 k[8] = {
		{ a.x - half, a.y, a.z - half }, { a.x + half, a.y, a.z - half },
		{ a.x + half, a.y, a.z + half }, { a.x - half, a.y, a.z + half },
		{ e.x - half, e.y, e.z - half }, { e.x + half, e.y, e.z - half },
		{ e.x + half, e.y, e.z + half }, { e.x - half, e.y, e.z + half }
	};
	mb_hexa(b, k, c, MB_ALL);
}

void mb_cylinder(F3DSBuilder *b, FVec3 base, float r0, float r1, float height, int sides,
	F3DSColor c, bool cap)
{
	const FVec3 top = fvec3(base.x, base.y + height, base.z);
	for (int i = 0; i < sides; ++i) {
		const float a0 = (float)i / sides * 2.0f * F3DS_PI;
		const float a1 = (float)(i + 1) / sides * 2.0f * F3DS_PI;
		const FVec3 d0 = fvec3(cosf(a0), 0.0f, sinf(a0)), d1 = fvec3(cosf(a1), 0.0f, sinf(a1));
		const FVec3 out = fvec3_add(d0, d1);
		const FVec3 p0 = fvec3_add(base, fvec3_scale(d0, r0)), p1 = fvec3_add(base, fvec3_scale(d1, r0));
		const FVec3 p2 = fvec3_add(top, fvec3_scale(d1, r1)), p3 = fvec3_add(top, fvec3_scale(d0, r1));
		if (r1 > 0.01f) {
			mb_quad(b, p0, p1, p2, p3, out, c);
		} else {
			const FVec3 tri[3] = { p0, p1, top };
			mb_tri(b, tri, NULL, fvec3_add(out, fvec3(0.0f, r0 / fmaxf(height, 0.1f), 0.0f)), c);
		}
		if (cap && r1 > 0.01f) {
			const FVec3 tri[3] = { top, p3, p2 };
			mb_tri(b, tri, NULL, fvec3(0.0f, 1.0f, 0.0f), c);
		}
	}
}

#define SMOOTH_MAX 6144
#define SMOOTH_CELL 0.04f
#define SMOOTH_BUCKETS 8192u

static uint32_t cell_hash(int x, int y, int z)
{
	return ((uint32_t)x * 73856093u ^ (uint32_t)y * 19349663u ^ (uint32_t)z * 83492791u) & (SMOOTH_BUCKETS - 1u);
}

void mb_smooth(F3DSBuilder *b, F3DSRange range)
{
	static int8_t normal[SMOOTH_MAX][3];
	static int16_t head[SMOOTH_BUCKETS], next[SMOOTH_MAX];
	static int16_t cx[SMOOTH_MAX], cy[SMOOTH_MAX], cz[SMOOTH_MAX];
	if (range.count > SMOOTH_MAX || range.start + range.count > b->count)
		return;
	F3DSVertex *v = &b->data[range.start];
	/* Vertices are filed by grid cell, so each one only meets its neighbours. */
	for (uint32_t i = 0; i < SMOOTH_BUCKETS; ++i)
		head[i] = -1;
	for (uint32_t i = 0; i < range.count; ++i) {
		cx[i] = (int16_t)floorf(v[i].x / SMOOTH_CELL);
		cy[i] = (int16_t)floorf(v[i].y / SMOOTH_CELL);
		cz[i] = (int16_t)floorf(v[i].z / SMOOTH_CELL);
		const uint32_t h = cell_hash(cx[i], cy[i], cz[i]);
		next[i] = head[h];
		head[h] = (int16_t)i;
	}
	for (uint32_t i = 0; i < range.count; ++i) {
		const FVec3 own = fvec3(v[i].nx, v[i].ny, v[i].nz);
		FVec3 sum = fvec3(0.0f, 0.0f, 0.0f);
		for (int dx = -1; dx <= 1; ++dx)
			for (int dy = -1; dy <= 1; ++dy)
				for (int dz = -1; dz <= 1; ++dz)
					for (int j = head[cell_hash(cx[i] + dx, cy[i] + dy, cz[i] + dz)]; j >= 0; j = next[j]) {
						if (cx[j] != cx[i] + dx || cy[j] != cy[i] + dy || cz[j] != cz[i] + dz)
							continue;
						if (fabsf(v[i].x - v[j].x) > 0.02f || fabsf(v[i].y - v[j].y) > 0.02f ||
						    fabsf(v[i].z - v[j].z) > 0.02f)
							continue;
						const FVec3 n = fvec3(v[j].nx, v[j].ny, v[j].nz);
						if (fvec3_dot(own, n) > 0.64f * 127.0f * 127.0f)
							sum = fvec3_add(sum, n);
					}
		sum = fvec3_normalize(sum);
		normal[i][0] = to_snorm(sum.x);
		normal[i][1] = to_snorm(sum.y);
		normal[i][2] = to_snorm(sum.z);
	}
	for (uint32_t i = 0; i < range.count; ++i) {
		v[i].nx = normal[i][0];
		v[i].ny = normal[i][1];
		v[i].nz = normal[i][2];
	}
}
