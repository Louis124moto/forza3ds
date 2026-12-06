/* Forza3DS - the generated island kept on the SD card.
 *
 * Generating a large island takes a long time and a lot of scratch memory; reading
 * the result back is quick. One cache file holds the last island made: the same
 * seed, size and generator version are read, anything else is generated again and
 * replaces it. A damaged file is refused (checksums) and the island is made
 * again. Hardware independent. */
#ifndef F3DS_WORLDCACHE_H
#define F3DS_WORLDCACHE_H

#include "world.h"

/* Writes the island to path (temporary file, then renamed). */
bool world_cache_save(const F3DSWorld *w, const char *path);
/* Reads the island for exactly this seed, detail seed, size and generator
 * version. On false the world is left empty. */
bool world_cache_load(F3DSWorld *w, uint32_t seed, uint32_t detail, int km, const char *path);

#endif
