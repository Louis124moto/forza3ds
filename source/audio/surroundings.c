#include "surroundings.h"

#define RING 16
#define RING_RADIUS 70.0f
#define WATER_REACH 5
static const float WATER_RADIUS[WATER_REACH] = { 25.0f, 55.0f, 100.0f, 170.0f, 260.0f };

static float wood_weight(F3DSBiome b)
{
	switch (b) {
	case F3DS_BIOME_FOREST: case F3DS_BIOME_BAMBOO: return 1.0f;
	case F3DS_BIOME_HIGHLAND: case F3DS_BIOME_COAST: return 0.45f;
	case F3DS_BIOME_PLAIN: case F3DS_BIOME_FARM: return 0.35f;
	case F3DS_BIOME_VILLAGE: return 0.2f;
	default: return 0.0f;
	}
}

static float town_weight(F3DSBiome b)
{
	switch (b) {
	case F3DS_BIOME_CITY: case F3DS_BIOME_INDUSTRY: return 1.0f;
	case F3DS_BIOME_VILLAGE: return 0.55f;
	default: return 0.0f;
	}
}

void surroundings_sample(const F3DSWorld *w, float x, float z, float yaw, float refY,
	F3DSAmbienceParams *out)
{
	out->forest = out->city = out->sea = out->stream = 0.0f;
	out->seaPan = out->streamPan = 0.0f;
	out->reverb = F3DS_REVERB_OPEN;
	if (!w || !w->height)
		return;
	const float fx = sinf(yaw), fz = cosf(yaw);
	const float rx = -fz, rz = fx; /* to the right of the heading */
	float forest = wood_weight(world_biome(w, x, z)), city = town_weight(world_biome(w, x, z));
	float seaX = 0.0f, seaZ = 0.0f, seaSum = 0.0f, seaBest = 0.0f;
	float streamX = 0.0f, streamZ = 0.0f, streamSum = 0.0f, streamBest = 0.0f;
	for (int i = 0; i < RING; ++i) {
		const float a = (float)i * (2.0f * F3DS_PI / RING);
		const float dx = sinf(a), dz = cosf(a);
		const F3DSBiome b = world_biome(w, x + dx * RING_RADIUS, z + dz * RING_RADIUS);
		forest += wood_weight(b);
		city += town_weight(b);
		/* The nearest water in this direction. */
		for (int k = 0; k < WATER_REACH; ++k) {
			const float px = x + dx * WATER_RADIUS[k], pz = z + dz * WATER_RADIUS[k];
			const F3DSBiome wb = world_biome(w, px, pz);
			const bool sea = wb == F3DS_BIOME_OCEAN;
			const bool fresh = wb == F3DS_BIOME_RIVER || wb == F3DS_BIOME_LAKE;
			if (!sea && !fresh)
				continue;
			const float close = 1.0f - WATER_RADIUS[k] / (WATER_RADIUS[WATER_REACH - 1] + 40.0f);
			const float weight = fresh && wb == F3DS_BIOME_LAKE ? close * 0.55f : close;
			if (sea) {
				seaX += dx * weight; seaZ += dz * weight; seaSum += weight;
				seaBest = fmaxf(seaBest, weight);
			} else {
				streamX += dx * weight; streamZ += dz * weight; streamSum += weight;
				streamBest = fmaxf(streamBest, weight);
			}
			break;
		}
	}
	out->forest = clampf(forest / (RING + 1) * 1.6f, 0.0f, 1.0f);
	out->city = clampf(city / (RING + 1) * 2.0f, 0.0f, 1.0f);
	/* The loudest water decides how loud; the sum of directions where it is. */
	out->sea = clampf(seaBest * 1.5f, 0.0f, 1.0f);
	out->stream = clampf(streamBest * 1.6f, 0.0f, 1.0f);
	if (seaSum > 0.0f) {
		const float len = sqrtf(seaX * seaX + seaZ * seaZ);
		out->seaPan = len > 1e-3f ? clampf((seaX * rx + seaZ * rz) / len, -1.0f, 1.0f) : 0.0f;
	}
	if (streamSum > 0.0f) {
		const float len = sqrtf(streamX * streamX + streamZ * streamZ);
		out->streamPan = len > 1e-3f ? clampf((streamX * rx + streamZ * rz) / len, -1.0f, 1.0f) : 0.0f;
	}
	if (world_tunnel_at(w, x, z, refY, NULL, NULL) >= 0)
		out->reverb = F3DS_REVERB_TUNNEL;
	else if (out->city > 0.45f)
		out->reverb = F3DS_REVERB_CITY;
}
