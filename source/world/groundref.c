#include <string.h>
#include "groundref.h"

float groundref_height(const void *ctx, float x, float z)
{
	const F3DSGroundRef *g = ctx;
	return world_height_at(g->world, x, z, g->y);
}

F3DSSurface groundref_surface(const void *ctx, float x, float z)
{
	const F3DSGroundRef *g = ctx;
	return world_surface_at(g->world, x, z, g->y);
}

float groundref_water(const void *ctx, float x, float z)
{
	return world_water_level(((const F3DSGroundRef *)ctx)->world, x, z);
}

void groundref_make(F3DSGround *out, const F3DSGroundRef *ref, float wet)
{
	memset(out, 0, sizeof(*out));
	out->ctx = ref;
	out->height = groundref_height;
	out->surface = groundref_surface;
	out->water = groundref_water;
	out->wet = wet;
}
