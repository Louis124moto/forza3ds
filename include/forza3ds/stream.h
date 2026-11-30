/* Forza3DS - keeps the sector meshes around the camera built. One job at a
 * time: planning and committing happen on the render thread, building may run
 * on another core. Hardware independent. */
#ifndef F3DS_STREAM_H
#define F3DS_STREAM_H

#include "sectormesh.h"

#define STREAM_SLOTS0 9
#define STREAM_SLOTS1 36
#define STREAM_SLOTS (STREAM_SLOTS0 + STREAM_SLOTS1)
/* Sector buffers include one spare per level, filled while the old mesh of the
 * target slot is still being drawn. */
#define STREAM_VERTICES ((STREAM_SLOTS0 + 1) * SECTOR_LOD0_CAPACITY + \
	(STREAM_SLOTS1 + 1) * SECTOR_LOD1_CAPACITY)

/* Sectors closer than this use the detailed level. */
#define STREAM_NEAR 130.0f

typedef struct {
	F3DSSectorMesh mesh;
	F3DSVertex *data;
	FVec3 sun;
	bool ready;
} F3DSSlot;

typedef enum { STREAM_JOB_SECTOR = 0, STREAM_JOB_FAR } F3DSJobKind;

typedef struct {
	F3DSJobKind kind;
	int sx, sz, lod, slot;
	FVec3 sun;
	F3DSVertex *data;      /* destination vertices */
	uint16_t *indices;     /* far mesh only */
	F3DSSectorMesh mesh;
	bool complete;         /* false: the buffer was too small */
} F3DSJob;

typedef struct {
	const F3DSWorld *world;
	F3DSScenery scenery;
	F3DSSlot slot[STREAM_SLOTS];
	F3DSVertex *spare[SECTOR_LODS];

	F3DSVertex *farData[2];
	uint16_t *farIndices, *farScratch;
	F3DSFarMesh farMesh[2];
	int farFront;
	bool farReady;
	FVec3 farSun;
	uint32_t builds, overflows;
} F3DSStream;

/* "vertices" holds STREAM_VERTICES entries, "farVertices" twice
 * FAR_VERTICES_MAX, the index buffers FAR_INDICES_MAX entries each. */
void stream_init(F3DSStream *s, F3DSVertex *vertices, F3DSVertex *farVertices,
	uint16_t *farIndices, uint16_t *farScratch);
/* Forgets everything; call when the island changes (no job may be running). */
void stream_reset(F3DSStream *s, const F3DSWorld *w);
/* Picks the most useful thing to build. False when everything is up to date. */
bool stream_plan(F3DSStream *s, float x, float z, int drawDistance, FVec3 sun, F3DSJob *job);
void stream_build(F3DSStream *s, F3DSJob *job);
void stream_commit(F3DSStream *s, const F3DSJob *job);

const F3DSSlot *stream_find(const F3DSStream *s, int sx, int sz, int lod);
const F3DSFarMesh *stream_far(const F3DSStream *s);
/* Horizontal distance from a point to a sector. */
float stream_sector_distance(const F3DSWorld *w, float x, float z, int sx, int sz);
/* Radius of the coarse level for a draw distance setting. */
float stream_mid_radius(int drawDistance);

#endif
