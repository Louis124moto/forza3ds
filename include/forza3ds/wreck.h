/* Forza3DS - which parked cars are abandoned ones (Progression mode): decided
 * from the position alone, so scenery and discovery always agree. */
#ifndef F3DS_WRECK_H
#define F3DS_WRECK_H

#include "common.h"

static inline uint32_t wreck_key(float x, float z)
{
	const int32_t a = (int32_t)lroundf(x * 2.0f), b = (int32_t)lroundf(z * 2.0f);
	uint32_t h = (uint32_t)a * 73856093u ^ (uint32_t)b * 19349663u;
	h ^= h >> 15;
	h *= 2246822519u;
	h ^= h >> 13;
	return h | 1u;
}

/* About one parked car in four. */
static inline bool wreck_is(float x, float z)
{
	return ((wreck_key(x, z) >> 7) & 3u) == 0;
}

#endif
