#ifndef F3DS_COMMON_H
#define F3DS_COMMON_H

#include <3ds.h>
#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define F3DS_PI 3.14159265358979323846f
#define F3DS_GRAVITY 9.81f

typedef struct { float x, y, z; } FVec3;

static inline FVec3 fvec3(float x, float y, float z)
{
	FVec3 v = { x, y, z };
	return v;
}

static inline FVec3 fvec3_add(FVec3 a, FVec3 b) { return fvec3(a.x + b.x, a.y + b.y, a.z + b.z); }
static inline FVec3 fvec3_sub(FVec3 a, FVec3 b) { return fvec3(a.x - b.x, a.y - b.y, a.z - b.z); }
static inline FVec3 fvec3_scale(FVec3 a, float s) { return fvec3(a.x * s, a.y * s, a.z * s); }
static inline float fvec3_dot(FVec3 a, FVec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static inline float fvec3_len(FVec3 a) { return sqrtf(fvec3_dot(a, a)); }

/* World axes (right-handed, +Y up). Yaw 0 faces +Z; increasing yaw turns LEFT
 * as seen by the driver. See docs/COORDINATE_CONVENTIONS.md. */
static inline FVec3 yaw_forward(float yaw) { return fvec3(sinf(yaw), 0.0f, cosf(yaw)); }
static inline FVec3 yaw_left(float yaw) { return fvec3(cosf(yaw), 0.0f, -sinf(yaw)); }

/* Unit quaternion (w, x, y, z) rotating body vectors into world vectors. */
typedef struct { float w, x, y, z; } FQuat;

/* Body axes expressed in the world: x = left, y = up, z = forward. */
typedef struct { FVec3 x, y, z; } F3DSBasis;

static inline FVec3 fvec3_cross(FVec3 a, FVec3 b)
{
	return fvec3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x);
}

static inline FVec3 fvec3_normalize(FVec3 a)
{
	const float len = sqrtf(fvec3_dot(a, a));
	return len > 1e-9f ? fvec3_scale(a, 1.0f / len) : fvec3(0.0f, 1.0f, 0.0f);
}

static inline FQuat quat_yaw(float yaw)
{
	const FQuat q = { cosf(yaw * 0.5f), 0.0f, sinf(yaw * 0.5f), 0.0f };
	return q;
}

static inline FQuat quat_mul(FQuat a, FQuat b)
{
	const FQuat q = {
		a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z,
		a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
		a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
		a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w
	};
	return q;
}

static inline FQuat quat_normalize(FQuat q)
{
	const float n = sqrtf(q.w * q.w + q.x * q.x + q.y * q.y + q.z * q.z);
	if (!(n > 1e-6f)) {
		const FQuat id = { 1.0f, 0.0f, 0.0f, 0.0f };
		return id;
	}
	const FQuat r = { q.w / n, q.x / n, q.y / n, q.z / n };
	return r;
}

static inline F3DSBasis quat_basis(FQuat q)
{
	const float xx = q.x * q.x, yy = q.y * q.y, zz = q.z * q.z;
	const float xy = q.x * q.y, xz = q.x * q.z, yz = q.y * q.z;
	const float wx = q.w * q.x, wy = q.w * q.y, wz = q.w * q.z;
	const F3DSBasis b = {
		{ 1.0f - 2.0f * (yy + zz), 2.0f * (xy + wz), 2.0f * (xz - wy) },
		{ 2.0f * (xy - wz), 1.0f - 2.0f * (xx + zz), 2.0f * (yz + wx) },
		{ 2.0f * (xz + wy), 2.0f * (yz - wx), 1.0f - 2.0f * (xx + yy) }
	};
	return b;
}

/* Body vector to world, and back. */
static inline FVec3 basis_to_world(const F3DSBasis *b, FVec3 v)
{
	return fvec3(b->x.x * v.x + b->y.x * v.y + b->z.x * v.z,
		b->x.y * v.x + b->y.y * v.y + b->z.y * v.z,
		b->x.z * v.x + b->y.z * v.y + b->z.z * v.z);
}

static inline FVec3 basis_to_body(const F3DSBasis *b, FVec3 v)
{
	return fvec3(fvec3_dot(b->x, v), fvec3_dot(b->y, v), fvec3_dot(b->z, v));
}

/* Quaternion of an orthonormal basis. */
static inline FQuat basis_quat(const F3DSBasis *b)
{
	const float m00 = b->x.x, m01 = b->y.x, m02 = b->z.x;
	const float m10 = b->x.y, m11 = b->y.y, m12 = b->z.y;
	const float m20 = b->x.z, m21 = b->y.z, m22 = b->z.z;
	FQuat q;
	const float tr = m00 + m11 + m22;
	if (tr > 0.0f) {
		const float s = sqrtf(tr + 1.0f) * 2.0f;
		q.w = 0.25f * s; q.x = (m21 - m12) / s; q.y = (m02 - m20) / s; q.z = (m10 - m01) / s;
	} else if (m00 > m11 && m00 > m22) {
		const float s = sqrtf(1.0f + m00 - m11 - m22) * 2.0f;
		q.w = (m21 - m12) / s; q.x = 0.25f * s; q.y = (m01 + m10) / s; q.z = (m02 + m20) / s;
	} else if (m11 > m22) {
		const float s = sqrtf(1.0f + m11 - m00 - m22) * 2.0f;
		q.w = (m02 - m20) / s; q.x = (m01 + m10) / s; q.y = 0.25f * s; q.z = (m12 + m21) / s;
	} else {
		const float s = sqrtf(1.0f + m22 - m00 - m11) * 2.0f;
		q.w = (m10 - m01) / s; q.x = (m02 + m20) / s; q.y = (m12 + m21) / s; q.z = 0.25f * s;
	}
	return quat_normalize(q);
}

/* Orientation with the given heading, tilted so that "up" follows a normal. */
static inline F3DSBasis basis_from_up(float yaw, FVec3 up)
{
	F3DSBasis b;
	b.y = fvec3_normalize(up);
	const FVec3 f = yaw_forward(yaw);
	b.x = fvec3_normalize(fvec3_cross(b.y, f));
	b.z = fvec3_cross(b.x, b.y);
	return b;
}

static inline float clampf(float v, float lo, float hi)
{
	if (v < lo) return lo;
	if (v > hi) return hi;
	return v;
}

static inline float lerpf(float a, float b, float t) { return a + (b - a) * t; }

static inline float smoothstepf(float t)
{
	t = clampf(t, 0.0f, 1.0f);
	return t * t * (3.0f - 2.0f * t);
}

static inline float approachf(float current, float target, float maxDelta)
{
	if (current < target) return clampf(current + maxDelta, current, target);
	return clampf(current - maxDelta, target, current);
}

/* Wrap an angle to [-pi, pi]. */
static inline float wrap_angle(float a)
{
	if (!isfinite(a)) return 0.0f;
	a = fmodf(a + F3DS_PI, 2.0f * F3DS_PI);
	if (a < 0.0f) a += 2.0f * F3DS_PI;
	return a - F3DS_PI;
}

#endif
