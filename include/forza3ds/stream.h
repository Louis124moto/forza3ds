/* Forza3DS - keeps the sector meshes around the camera built. One job at a
 * time: planning and committing happen on the render thread, building may run
 * on another core. Hardware independent. */
#ifndef F3DS_STREAM_H
#define F3DS_STREAM_H

#include "sectormesh.h"

/* How many sector meshes of each level are kept depends on the memory of the
 * console. With few slots, the nearest sectors get them and the far mesh shows
 * the rest. */
#define STREAM_SLOTS0_MAX 20
#define STREAM_SLOTS1_MAX 90
#define STREAM_SLOTS_MAX (STREAM_SLOTS0_MAX + STREAM_SLOTS1_MAX)
/* Enough for the default distances. */
#define STREAM_SLOTS0_FULL 9
#define STREAM_SLOTS1_FULL 36
/* The fewest the game starts with. */
#define STREAM_SLOTS0_MIN 4
#define STREAM_SLOTS1_MIN 9
/* Vertices behind "slots0" and "slots1" slots. Each level has one spare
 * buffer, filled while the old mesh of the target slot is still being drawn. */
#define STREAM_VERTICES(slots0, slots1) \
	(((size_t)(slots0) + 1u) * SECTOR_LOD0_CAPACITY + ((size_t)(slots1) + 1u) * SECTOR_LOD1_CAPACITY)

typedef struct {
	F3DSSectorMesh mesh;
	F3DSVertex *data;
	FVec3 sun;
	int season;            /* season stage baked into the mesh, -1 none */
	bool ready;
} F3DSSlot;

typedef enum { STREAM_JOB_SECTOR = 0, STREAM_JOB_FAR } F3DSJobKind;

typedef struct {
	F3DSJobKind kind;
	int sx, sz, lod, slot, season;
	FVec3 sun;
	F3DSVertex *data;      /* destination vertices */
	uint16_t *indices;     /* far mesh only */
	F3DSSectorMesh mesh;
	bool complete;         /* false: the buffer was too small */
} F3DSJob;

typedef struct {
	const F3DSWorld *world;
	F3DSScenery scenery;
	int slots0, slots1; /* in use: first the detailed ones */
	F3DSSlot slot[STREAM_SLOTS_MAX];
	F3DSVertex *spare[SECTOR_LODS];

	F3DSVertex *farData[2];
	uint16_t *farIndices, *farScratch;
	F3DSFarMesh farMesh[2];
	int farFront;
	bool farReady;
	FVec3 farSun;
	int farSeason;         /* season stage baked into the far mesh */
	uint32_t builds, overflows;
	int season;            /* season stage wanted for new and stale meshes */
} F3DSStream;

/* The largest numbers of slots whose vertices fit in "bytes", never fewer than
 * the minimum. */
void stream_fit(size_t bytes, int *slots0, int *slots1);
/* "vertices" holds STREAM_VERTICES(slots0, slots1) entries, "farVertices" twice
 * FAR_VERTICES_MAX, the index buffers FAR_INDICES_MAX entries each. */
void stream_init(F3DSStream *s, F3DSVertex *vertices, int slots0, int slots1, F3DSVertex *farVertices,
	uint16_t *farIndices, uint16_t *farScratch);
/* Forgets everything; call when the island changes (no job may be running). */
void stream_reset(F3DSStream *s, const F3DSWorld *w);
/* Picks the most useful thing to build: detailed sectors up to "near" metres,
 * simple ones up to "mid". False when everything is up to date. */
bool stream_plan(F3DSStream *s, float x, float z, float near, float mid, FVec3 sun, F3DSJob *job);
void stream_build(F3DSStream *s, F3DSJob *job);
void stream_commit(F3DSStream *s, const F3DSJob *job);

const F3DSSlot *stream_find(const F3DSStream *s, int sx, int sz, int lod);
const F3DSFarMesh *stream_far(const F3DSStream *s);
/* Horizontal distance from a point to a sector. */
float stream_sector_distance(const F3DSWorld *w, float x, float z, int sx, int sz);

#endif
