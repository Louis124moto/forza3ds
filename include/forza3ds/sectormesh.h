/* Forza3DS - geometry of the island, built one 256 m sector at a time at two
 * levels of detail, plus a coarse mesh of the whole island for the distance.
 * Hardware independent. */
#ifndef F3DS_SECTORMESH_H
#define F3DS_SECTORMESH_H

#include "meshbuild.h"
#include "props.h"

enum { SECTOR_LOD0 = 0, SECTOR_LOD1, SECTOR_LODS };

/* Parts of a quadrant, each drawn with its own material. */
enum {
	SPART_ROAD = 0,   /* road atlas */
	SPART_BUILDING,   /* building atlas, lit windows at night */
	SPART_OUTLINE,    /* hulls around the buildings, drawn black from inside */
	SPART_SOLID,      /* rocks, rails, poles, boats... */
	SPART_GROUND,     /* terrain redrawn around the mouths of tunnels */
	SPART_TUNNEL,     /* inside the tunnels, with its own light */
	SPART_FOLIAGE,    /* alpha tested */
	SPART_SHADOW,     /* cast onto the ground by the sun */
	SPART_WATER,      /* lakes and rivers */
	SPART_GLOW,       /* lamp light at night */
	SPART_WETGLOW,    /* the lamps mirrored in a wet road */
	SPART_INK,        /* hulls around the solid trees, drawn black from inside, after the foliage */
	SPART_TREES,      /* records of the trees drawn one by one (trees.h), never drawn as triangles */
	SPART_COUNT
};

#define SECTOR_QUADS 4
#define SECTOR_PARKED_MAX 24
/* Cells and skirt pieces of the shared terrain pattern left out of a sector. */
#define SECTOR_HOLES_MAX 64

typedef struct {
	F3DSRange part[SPART_COUNT]; /* vertices of the sector buffer */
	F3DSRange terrain;           /* indices of the shared terrain pattern */
	float cx, cy, cz, radius;    /* bounding sphere, sector coordinates */
} F3DSQuad;

typedef struct { float x, y, z, yaw; uint8_t car, paint, wreck; } F3DSParked;

/* Vertex positions are relative to (ox, 0, oz); the terrain vertices come
 * first in the buffer. */
typedef struct {
	int sx, sz, lod;
	float ox, oz;
	F3DSQuad quad[SECTOR_QUADS];
	F3DSParked parked[SECTOR_PARKED_MAX];
	int parkedCount;
	/* First index of each six-index piece not to be drawn, in order. */
	uint16_t hole[SECTOR_HOLES_MAX];
	int holeCount;
	uint32_t vertices;
} F3DSSectorMesh;

#define SECTOR_LOD0_CAPACITY 42000u
#define SECTOR_LOD1_CAPACITY 8000u

/* Terrain grid of each level: cells per side, vertices (grid then skirts). */
#define TERRAIN0_CELLS 32
#define TERRAIN1_CELLS 16
#define TERRAIN_VERTICES(n) (((n) + 1) * ((n) + 1) + 4 * ((n) + 1))
#define TERRAIN_INDICES(n) (6 * (n) * (n) + 24 * (n))

/* The index pattern shared by every sector of a level, grouped by quadrant.
 * "out" holds TERRAIN_INDICES entries. */
void sector_terrain_indices(int lod, uint16_t *out, F3DSRange quads[SECTOR_QUADS]);

/* "sun" points to the light and shades the ground behind mountains. "props"
 * is the scenery of the sector. Returns false when "capacity" is too small. */
bool sector_mesh_build(const F3DSWorld *w, const F3DSSector *props, int sx, int sz, int lod,
	FVec3 sun, F3DSVertex *out, uint32_t capacity, F3DSSectorMesh *m);
/* The same with the baked colours (leaves, roofs) of a season stage, -1 for none. */
bool sector_mesh_build_season(const F3DSWorld *w, const F3DSSector *props, int sx, int sz, int lod,
	FVec3 sun, int seasonStage, F3DSVertex *out, uint32_t capacity, F3DSSectorMesh *m);

/* How much of the light reaches (x, y, z) past the surrounding relief. */
float sector_sun_visibility(const F3DSWorld *w, float x, float y, float z, FVec3 sun);

/* Colour of the ground and share of bare rock at a point. */
F3DSColor sector_ground_colour(const F3DSWorld *w, float x, float z, float y, float slope, float *rock);

/* The whole island on a 64 m grid, in world coordinates. The buffers fit the
 * largest island. */
#define FAR_PER_SECTOR 4
#define FAR_STEP (WORLD_SECTOR / FAR_PER_SECTOR)
#define FAR_CELLS_MAX (WORLD_STRIDE_KM * 4 * FAR_PER_SECTOR)
#define FAR_VERTICES_MAX ((FAR_CELLS_MAX + 1) * (FAR_CELLS_MAX + 1))
#define FAR_INDICES_MAX (FAR_CELLS_MAX * FAR_CELLS_MAX * 6)

typedef struct {
	/* Index ranges, empty at sea: sectors * sectors of the island. */
	F3DSRange sector[WORLD_SECTORS_MAX * WORLD_SECTORS_MAX];
	float cy[WORLD_SECTORS_MAX * WORLD_SECTORS_MAX], radius[WORLD_SECTORS_MAX * WORLD_SECTORS_MAX];
} F3DSFarMesh;

/* Indices are stored sector after sector, in row order. */
void far_mesh_build(const F3DSWorld *w, FVec3 sun, F3DSVertex *vertices, uint16_t *indices, F3DSFarMesh *m);
/* The same with the tree tops of a season stage (-1 none). */
void far_mesh_build_season(const F3DSWorld *w, FVec3 sun, int seasonStage, F3DSVertex *vertices, uint16_t *indices, F3DSFarMesh *m);

#endif
