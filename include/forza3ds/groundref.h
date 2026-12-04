/* Forza3DS - the island as the physics of one car meets it. The height of the
 * car tells a tunnel from the hill over it, so every car has its own. */
#ifndef F3DS_GROUNDREF_H
#define F3DS_GROUNDREF_H

#include "physics.h"

typedef struct { const F3DSWorld *world; float y; } F3DSGroundRef;

float groundref_height(const void *ctx, float x, float z);
F3DSSurface groundref_surface(const void *ctx, float x, float z);
float groundref_water(const void *ctx, float x, float z);
/* "ref" must outlive the ground. */
void groundref_make(F3DSGround *out, const F3DSGroundRef *ref, float wet);

#endif
