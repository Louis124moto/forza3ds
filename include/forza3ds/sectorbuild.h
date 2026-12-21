/* Forza3DS - shared by the files that build sector meshes (private to
 * render/). */
#ifndef F3DS_SECTORBUILD_H
#define F3DS_SECTORBUILD_H

#include "sectormesh.h"

#define HALF_SECTOR (WORLD_SECTOR * 0.5f)

typedef struct {
	const F3DSWorld *w;
	const F3DSSector *props;
	F3DSBuilder *b;
	F3DSSectorMesh *m;
	int sx, sz, lod, quad;
	float ox, oz;
	FVec3 sun;
	float seasonFoliage[3], seasonRoof[3]; /* the baked colours of the season */
	float seasonLeafless, seasonBlossom;   /* trees without leaves, cherry trees in flower */
	/* Foliage: sun on a 32 m grid, share of the deep wood that fits in the
	 * buffer, and the vertex where the foliage has to stop. */
	float light[9][9], keep, solidFrac;
	uint32_t foliageEnd;
	uint32_t solidLeft;     /* vertices still to spend on solid trees */
	uint32_t grassPool;     /* vertices the trees leave over, for the grass of the sector */
	uint32_t detailLeft;    /* vertices still to spend on fine relief (per quadrant) */
	/* Solid trees drawn near, for their ink: position, size, kind. */
	struct { float x, y, z, w, h; int cell; uint8_t quad; } ink[40];
	int inkCount;
	uint32_t rockLeft;      /* vertices still to spend on detailed boulders (per quadrant) */
} F3DSBuild;

static inline bool sector_in_quad(const F3DSBuild *c, float x, float z)
{
	const int qx = x - c->ox >= HALF_SECTOR, qz = z - c->oz >= HALF_SECTOR;
	return qx + 2 * qz == c->quad;
}

static inline FVec3 sector_local(const F3DSBuild *c, float x, float y, float z)
{
	return fvec3(x - c->ox, y, z - c->oz);
}

/* Height of a vertex of the terrain grid of a level, and of the ground that
 * level draws between its vertices. */
float tunnel_grid_height(const F3DSWorld *w, int lod, float x, float z);
float tunnel_drawn_ground(const F3DSWorld *w, int lod, float x, float z);
/* Bottom of a skirt hanging at (x, z): never into a tunnel. */
float tunnel_skirt_height(const F3DSWorld *w, float x, float z, float y);

/* The terrain cells cut open by portals (recorded in the mesh) with what is
 * left of them, and the ground over the roofs behind the facades. */
void tunnel_ground_part(F3DSBuild *c);
/* Facades and retaining walls, lit by the sun (road atlas). */
void tunnel_masonry(F3DSBuild *c);
/* The inside: road, walls, vault and lamps with their light painted on. */
void tunnel_inside_part(F3DSBuild *c);

#endif
