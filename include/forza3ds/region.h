/* Forza3DS - the named regions of the island. Derived from the biomes and the
 * sites of a finished world, deterministically: nothing is stored in a save. */
#ifndef F3DS_REGION_H
#define F3DS_REGION_H

#include "world.h"

#define REGION_MAX 12
#define REGION_MIN_SPACING 2200.0f  /* m between centres on the 8 km island */

typedef enum {
	REGION_ALPS = 0,   /* mountains, snow, cedars */
	REGION_COAST,      /* beaches, harbours */
	REGION_COUNTRY,    /* fields, paddies, villages */
	REGION_FOREST,     /* forests and bamboo */
	REGION_METRO,      /* cities and industry */
	REGION_KINDS
} F3DSRegionKind;

typedef struct {
	int kind;
	float x, z;        /* centre, m */
	char name[40];
} F3DSRegion;

typedef struct F3DSRegions {
	int count;
	F3DSRegion region[REGION_MAX];
} F3DSRegions;

/* A smooth mix of two regions: "a" mostly, "b" ever more towards the border. */
typedef struct {
	int a, b;
	float t;           /* 0 inside a .. 0.5 on the border */
} F3DSRegionMix;

/* Builds the regions of a finished world. Returns the count (>= 1 on any
 * island with land). */
int regions_build(F3DSRegions *r, const F3DSWorld *w);
/* Index of the region around a point, -1 with none. */
int region_at(const F3DSRegions *r, float x, float z);
F3DSRegionMix region_mix(const F3DSRegions *r, float x, float z);
const char *region_kind_name(int kind);

/* How a region looks: multipliers on colours, density of trees, and the air.
 * Blended across borders. */
typedef struct {
	float foliage[3];  /* leaf colour multiplier */
	float wall[3];     /* house and building walls */
	float roof[3];     /* roofs */
	float trees;       /* tree cover multiplier */
	float haze[3];     /* added to the horizon colour, before the fog mix */
	float visibility;  /* multiplier on the view distance of the haze */
} F3DSRegionStyle;

/* The style at a point: neutral (all 1, haze 0) with no regions. */
F3DSRegionStyle region_style(const F3DSRegions *r, float x, float z);
/* Style of one kind alone. */
F3DSRegionStyle region_kind_style(int kind);

#endif
