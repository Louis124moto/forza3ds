/* Forza3DS - small scenery of the island, derived on demand from the details
 * seed: forests, groves, hedges, rocks, lamps, rails, parked cars... and the
 * obstacles a car can hit. Hardware independent. */
#ifndef F3DS_PROPS_H
#define F3DS_PROPS_H

#include "world.h"

/* Plants and rocks grow on one fixed grid: at most one per cell. A spot gives
 * the same plant whoever asks, so drawing and collisions always agree. */
#define PLANT_CELLS 40                      /* per axis and sector */
#define PLANT_STEP (WORLD_SECTOR / PLANT_CELLS)
#define PROPS_MAX (PLANT_CELLS * PLANT_CELLS + 192)
#define PROPS_RAIL_MAX 320
#define SCENERY_CACHE 4

typedef enum {
	F3DS_PROP_PINE = 0,
	F3DS_PROP_CEDAR,
	F3DS_PROP_SAKURA,
	F3DS_PROP_MAPLE,
	F3DS_PROP_BAMBOO,
	F3DS_PROP_PALM,
	F3DS_PROP_BUSH,
	F3DS_PROP_ROCK,
	F3DS_PROP_HAY,
	F3DS_PROP_LAMP,       /* yaw points the arm over the road */
	F3DS_PROP_POLE,
	F3DS_PROP_BOAT,
	F3DS_PROP_CAR,        /* variant: catalogue car */
	F3DS_PROP_OAK,
	F3DS_PROP_GARAGE,     /* a garage of Progression; yaw faces the road */
	F3DS_PROP_STATION,    /* a petrol station of Progression; yaw faces the road */
	F3DS_PROP_SIGN,       /* road sign; yaw faces along the road; variant is its kind, 4 and 5 are bend boards */
	F3DS_PROP_VENDING,    /* vending machine against a wall; yaw faces away from it */
	F3DS_PROP_CACTUS,     /* desert plant: a trunk with two arms */
	F3DS_PROP_COUNT
} F3DSPropKind;

enum {
	F3DS_PROP_PLANT = 1,  /* grown on the plant grid */
	F3DS_PROP_DENSE = 2,  /* deep inside a wood: drawn the cheap way */
	F3DS_PROP_WRECK = 4   /* an abandoned car (Progression mode only) */
};

typedef struct {
	float x, y, z, yaw, scale;
	uint8_t kind, variant;
	uint16_t flags;
} F3DSProp;

enum { F3DS_RAIL_STEEL = 0, F3DS_RAIL_WALL };  /* a guard rail, or a low stone wall */
typedef struct { float ax, ay, az, bx, by, bz; uint8_t kind; } F3DSRail;

typedef struct {
	int sx, sz;
	int propCount, railCount;
	F3DSProp props[PROPS_MAX];
	F3DSRail rails[PROPS_RAIL_MAX];
} F3DSSector;

typedef enum { F3DS_COLLIDER_CIRCLE = 0, F3DS_COLLIDER_BOX } F3DSColliderShape;

/* What an obstacle is made of: how its surface answers a blow (restitution
 * and friction, in the collision module). */
typedef enum {
	F3DS_MATTER_WALL = 0,   /* concrete, brick, buildings: the default */
	F3DS_MATTER_WOOD,       /* trees and hay: splinter and absorb */
	F3DS_MATTER_STONE,      /* rocks: hard and unforgiving */
	F3DS_MATTER_METAL       /* lamps, poles, rails: bend and ring */
} F3DSMatter;

#define F3DS_MATTER_COUNT 4

/* An upright obstacle between heights y0 and y1. A circle uses hx as radius;
 * a box has half extents hx (across) and hz (along its yaw). */
typedef struct {
	float x, z, hx, hz, yaw, y0, y1;
	uint8_t shape;
	uint8_t material;   /* F3DSMatter */
} F3DSCollider;

/* Abandoned cars (Progression): how likely a car is to be found in a biome, 0 to 4,
 * and the car picked for a roll between 0 and 1 (-1 where none lives). */
int wreck_weight(int car, F3DSBiome biome);
int wreck_car_for_biome(F3DSBiome biome, float roll);

/* Garage building: half width across the front, half depth, height. The
 * forecourt in front of it is where the car goes in. */
#define GARAGE_HX 7.0f
#define GARAGE_HZ 5.5f
#define GARAGE_HEIGHT 5.2f
#define GARAGE_ENTER_RADIUS 4.5f
/* Looks, for every town and village of the island, for a flat free place
 * beside its road and fills w->garage. Cities and villages come first; an
 * island without any gets one at another site. Returns the number found. */
int world_find_garages(F3DSWorld *w);
/* Petrol station: the kiosk (half width, half depth, height); the pumps stand
 * on the forecourt under a canopy, and a stopped car at its door is served. */
#define STATION_HX 4.0f
#define STATION_HZ 2.6f
#define STATION_HEIGHT 3.4f
#define STATION_SERVE_RADIUS 5.0f
/* One station by each garage, on the same road, clear of it. Returns how many. */
int world_find_stations(F3DSWorld *w);
/* True when (x, z) lies within "margin" of a garage building. */
bool world_garage_covers(const F3DSWorld *w, float x, float z, float margin);

/* The abandoned car of one sector, if it has one (same answer as props_build). */
bool props_wreck(const F3DSWorld *w, int sx, int sz, F3DSProp *out);

/* Everything standing in one sector. */
void props_build(const F3DSWorld *w, int sx, int sz, F3DSSector *out);
/* The plant or rock of cell (gi, gj) of the island-wide grid, if there is one. */
bool props_plant(const F3DSWorld *w, int gi, int gj, F3DSProp *out);
/* How closed the tree cover is around (x, z): 0 open ground, 1 woodland. Used
 * to darken the ground and to show forests in the distance. */
float props_canopy(const F3DSWorld *w, float x, float z);
/* False for scenery a car drives through. */
bool props_collider(const F3DSProp *p, F3DSCollider *out);

/* A few recently used sectors: roadside furniture and cars always, plants only
 * for whoever draws them (collisions read the plant grid directly). */
typedef struct {
	const F3DSWorld *world;
	F3DSSector sector[SCENERY_CACHE];
	uint32_t used[SCENERY_CACHE];
	uint32_t clock, builds;
	bool plants;
} F3DSScenery;

void scenery_reset(F3DSScenery *s, const F3DSWorld *w, bool plants);
const F3DSSector *scenery_sector(F3DSScenery *s, int sx, int sz);
/* An abandoned car (flag F3DS_PROP_WRECK) within "radius" of (x, z), if the world has any. */
bool scenery_find_wreck(F3DSScenery *s, float x, float z, float radius, F3DSProp *out);
/* Obstacles whose footprint may come within "radius" of (x, z). */
/* Bare rock faces: cells of CLIFF_STEP metres, laid out from the corner of each half sector,
 * where the slope is steep and the ground is rock. Shared by the mesh and the collisions. */
#define CLIFF_STEP 12.0f
typedef struct { float xa, za, y[4], gx, gz; uint32_t hash; F3DSBiome biome; } F3DSCliffCell;
bool props_cliff_cell(const F3DSWorld *w, float xa, float za, F3DSCliffCell *out);

int scenery_colliders(F3DSScenery *s, float x, float z, float radius, F3DSCollider *out, int max);

#endif
