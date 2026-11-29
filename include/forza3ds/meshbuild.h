/* Forza3DS - the vertex format shared with the shader, and primitives to fill
 * vertex buffers with it. Hardware independent. */
#ifndef F3DS_MESHBUILD_H
#define F3DS_MESHBUILD_H

#include "common.h"

/* Texture coordinates are fixed point: stored = coordinate * F3DS_UV_ONE. */
#define F3DS_UV_ONE 512.0f

/* 24 bytes. The normal's fourth component is a per material factor (rock blend
 * on terrain, opacity elsewhere); the colour's alpha is the sun visibility. */
typedef struct {
	float x, y, z;
	int16_t u, v;
	int8_t nx, ny, nz, nw;
	uint8_t r, g, b, a;
} F3DSVertex;

typedef struct {
	uint32_t start, count;
} F3DSRange;

typedef struct { float r, g, b; } F3DSColor;

#define RGBF(r, g, b) ((F3DSColor){ (r), (g), (b) })

typedef struct {
	F3DSVertex *data;
	uint32_t count, capacity;
	bool overflow;
	float sun;      /* sun visibility of the vertices that follow, 0..1 */
	float factor;   /* normal.w of the vertices that follow, 0..1 */
} F3DSBuilder;

void mb_init(F3DSBuilder *b, F3DSVertex *data, uint32_t capacity);
void mb_vertex(F3DSBuilder *b, FVec3 p, FVec3 normal, float u, float v, F3DSColor c);
F3DSRange mb_since(const F3DSBuilder *b, uint32_t start);

/* Flat shaded triangle whose front face looks along "out"; uv may be NULL. */
void mb_tri(F3DSBuilder *b, const FVec3 p[3], const float uv[6], FVec3 out, F3DSColor c);
void mb_quad(F3DSBuilder *b, FVec3 p0, FVec3 p1, FVec3 p2, FVec3 p3, FVec3 out, F3DSColor c);
/* Corners in order p0 (u0,v0), p1 (u1,v0), p2 (u1,v1), p3 (u0,v1). */
void mb_quad_uv(F3DSBuilder *b, FVec3 p0, FVec3 p1, FVec3 p2, FVec3 p3,
	float u0, float v0, float u1, float v1, FVec3 out, F3DSColor c);

enum { MB_BOTTOM = 1, MB_TOP = 2, MB_BACK = 4, MB_FRONT = 8, MB_LEFT = 16, MB_RIGHT = 32,
	MB_ALL = 63, MB_SOLID = 62 /* no bottom */ };

/* Convex solid with corners 0-3 below and 4-7 above, each ring ordered
 * (-x,-z) (+x,-z) (+x,+z) (-x,+z). */
void mb_hexa(F3DSBuilder *b, const FVec3 corner[8], F3DSColor c, int faces);
void mb_box(F3DSBuilder *b, float x0, float y0, float z0, float x1, float y1, float z1,
	F3DSColor c, int faces);
/* Symmetric tapered block between two rectangles. */
void mb_frustum(F3DSBuilder *b, float y0, float rear0, float front0, float w0,
	float y1, float rear1, float front1, float w1, F3DSColor c, int faces);
/* Square beam between two points. */
void mb_beam(F3DSBuilder *b, FVec3 a, FVec3 end, float half, F3DSColor c);
/* Upright prism or truncated cone with an optional flat top. */
void mb_cylinder(F3DSBuilder *b, FVec3 base, float r0, float r1, float height, int sides,
	F3DSColor c, bool cap);
/* Replaces the flat normals of a range by averages over faces meeting at less
 * than about 50 degrees. */
void mb_smooth(F3DSBuilder *b, F3DSRange range);

#endif
