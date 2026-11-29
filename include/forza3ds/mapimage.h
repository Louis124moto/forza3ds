/* Forza3DS - pictures of the island for the lower screen. North (+Z) is up and
 * +X is to the left, as a driver facing north sees it. Hardware independent. */
#ifndef F3DS_MAPIMAGE_H
#define F3DS_MAPIMAGE_H

#include "world.h"

#define MAP_DETAIL 512          /* 16 m per pixel */
#define MAP_OVERVIEW 184
#define MAP_DETAIL_METRES (WORLD_SIZE / MAP_DETAIL)

typedef struct {
	uint16_t *detail;       /* MAP_DETAIL^2, RGB565, rows from north */
	uint16_t *overview;     /* MAP_OVERVIEW^2 */
} F3DSMapImages;

/* Paints both pictures, allocating them on first use. */
bool map_images_build(F3DSMapImages *m, const F3DSWorld *w);
void map_images_free(F3DSMapImages *m);

#endif
