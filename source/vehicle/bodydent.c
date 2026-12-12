#include "bodydent.h"
#include <math.h>

#define MIN_SPEED 2.5f
#define DEPTH_MAX 0.45f

float dent_worst(const F3DSVehicleState *s)
{
	float worst = 0.0f;
	for (int i = 0; i < s->dentCount && i < F3DS_DENTS; ++i)
		worst = fmaxf(worst, s->dent[i].depth);
	return worst;
}

void dent_add_patch(F3DSVehicleState *s, float x, float z, float pushX, float pushZ,
	float depth, float radius)
{
	if (!(depth > 0.0f) || !isfinite(x + z + pushX + pushZ + depth + radius))
		return;
	const float len = sqrtf(pushX * pushX + pushZ * pushZ);
	if (len < 1e-4f)
		return;
	depth = fminf(depth, DEPTH_MAX);
	radius = clampf(radius, 0.2f, 1.4f);
	F3DSDent *hit = NULL;
	for (int i = 0; i < s->dentCount; ++i) {
		const float dx = s->dent[i].x - x, dz = s->dent[i].z - z;
		if (dx * dx + dz * dz < 0.36f * radius * radius) {
			hit = &s->dent[i];
			break;
		}
	}
	if (hit) {
		/* A second blow in the same place crumples the same patch deeper. */
		hit->depth = fminf(hit->depth + depth * 0.6f, DEPTH_MAX);
		hit->radius = fmaxf(hit->radius, radius);
		hit->x = 0.5f * (hit->x + x);
		hit->z = 0.5f * (hit->z + z);
		return;
	}
	if (s->dentCount < F3DS_DENTS) {
		hit = &s->dent[s->dentCount++];
	} else {
		/* The slightest dent makes room. */
		hit = &s->dent[0];
		for (int i = 1; i < F3DS_DENTS; ++i)
			if (s->dent[i].depth < hit->depth)
				hit = &s->dent[i];
	}
	*hit = (F3DSDent){ x, z, pushX / len, pushZ / len, depth, radius };
}

void dent_add(F3DSVehicleState *s, float x, float z, float pushX, float pushZ, float speed)
{
	if (speed < MIN_SPEED || !isfinite(speed))
		return;
	const float depth = fminf((speed - MIN_SPEED) * 0.03f + 0.02f, 0.30f);
	const float radius = fminf(0.45f + 0.05f * speed, 1.4f);
	dent_add_patch(s, x, z, pushX, pushZ, depth, radius);
}

static float hash01(uint32_t i)
{
	i ^= i >> 15;
	i *= 0x2C1B3C6Du;
	i ^= i >> 12;
	i *= 0x297A2D39u;
	i ^= i >> 15;
	return (float)(i & 0xFFFFu) / 65535.0f;
}

void dent_apply(F3DSVertex *dst, const F3DSVertex *src, uint32_t count, const F3DSDent *dent, int n)
{
	for (uint32_t i = 0; i < count; ++i) {
		F3DSVertex v = src[i];
		float dark = 0.0f;
		for (int k = 0; k < n; ++k) {
			const F3DSDent *d = &dent[k];
			const float dx = src[i].x - d->x, dz = src[i].z - d->z;
			const float q = (dx * dx + dz * dz) / (d->radius * d->radius);
			if (q >= 1.0f)
				continue;
			/* Roof and upper body hold their shape better than the wings. */
			const float tall = fminf(fmaxf(1.45f - src[i].y, 0.3f), 1.0f);
			const float w = (1.0f - q) * (1.0f - q) * tall;
			const float crumple = 0.7f + 0.6f * hash01((uint32_t)i * 2654435761u + (uint32_t)k);
			const float move = d->depth * w * crumple;
			v.x += d->nx * move;
			v.z += d->nz * move;
			v.y -= move * 0.25f;
			dark = fmaxf(dark, w);
		}
		if (dark > 0.0f) {
			const float keep = 1.0f - 0.38f * dark;
			v.r = (uint8_t)(v.r * keep);
			v.g = (uint8_t)(v.g * keep);
			v.b = (uint8_t)(v.b * keep);
		}
		dst[i] = v;
	}
}
