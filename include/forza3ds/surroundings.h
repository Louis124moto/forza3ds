/* Forza3DS - what the island around a point sounds like: woods, town, sea,
 * rivers and tunnels. Hardware independent. */
#ifndef F3DS_SURROUNDINGS_H
#define F3DS_SURROUNDINGS_H

#include "ambience.h"
#include "world.h"

/* Fills forest, city, sea, seaPan, stream, streamPan and reverb of "out" for a
 * listener at (x, z), height refY, facing yaw (forward is (sin, cos)). The
 * other fields are left alone. */
void surroundings_sample(const F3DSWorld *w, float x, float z, float yaw, float refY,
	F3DSAmbienceParams *out);

#endif
