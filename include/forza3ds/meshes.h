/* Forza3DS - fixed geometry: cars, sky, sea and the workshop. Hardware
 * independent: the caller provides the vertex buffer (linear memory on the
 * console). The island itself is built sector by sector (sectormesh.h). */
#ifndef F3DS_MESHES_H
#define F3DS_MESHES_H

#include "catalog.h"
#include "meshbuild.h"
#include "objmodel.h"

#define F3DS_MESH_CAPACITY 340000u
/* Room after the fixed meshes for imported bodies (two large ones). */
#define F3DS_IMPORT_CAPACITY 24000u
#define F3DS_MESH_TOTAL (F3DS_MESH_CAPACITY + F3DS_IMPORT_CAPACITY)

/* Car local frame: +Z forward, +X left, origin on the ground under the middle
 * of the wheelbase. "paint" ranges are tinted with the body colour. */
typedef struct {
	F3DSRange paint;       /* reflective */
	F3DSRange glass;       /* reflective, dark */
	F3DSRange trim;        /* matte */
	F3DSRange heads;       /* head lamps, self lit */
	F3DSRange tails;       /* tail lamps, self lit */
	F3DSRange cockpitPaint, cockpitTrim;
	F3DSRange cockpitGlow; /* instruments */
	F3DSRange steering;    /* wheel centred on the origin, facing -Z */
	F3DSRange parkedWheels;/* the four wheels at rest, for parked cars */
	F3DSRange hull;        /* coarse body shell, only used to cast the shadow */
	F3DSRange vinyl[F3DS_VINYL_COUNT]; /* flat decals following the body (0: none), drawn in the vinyl colour */
	/* Box around the body, used to grow its black outline evenly. */
	float centre[3], half[3];
} F3DSCarMesh;

typedef struct {
	F3DSVertex *data;
	uint32_t count;
	F3DSRange sky;         /* unit dome; normal.y is the height in the gradient */
	F3DSRange stars;       /* on the unit dome */
	F3DSRange sunDisc;     /* unit square in XY, facing -Z */
	F3DSRange glow;        /* same with the soft sprite */
	F3DSRange clouds;      /* unit radius disc at y = 0, seen from below */
	F3DSRange sea;         /* y = 0, texture coordinates = metres / 256 */
	F3DSRange garage, garageFloor, garageLamps;
	F3DSCarMesh cars[F3DS_CAR_COUNT];
	F3DSCarMesh stock[F3DS_CAR_COUNT]; /* as built, before any imported body */
	F3DSRange tyre, rim;   /* unit radius and half width, axle along X */
	F3DSRange rimStyle[3]; /* five spokes, seven thin spokes, steel dish; rim is the first */
	F3DSRange box;         /* unit cube, half extent 1: body kits are boxes scaled onto the car */
	F3DSRange needle;      /* unit length along +Y, facing -Z */
	F3DSRange blob;        /* soft disc, unit half extents in X and Z */
	F3DSRange beam;        /* head light patch ahead of the car */
} F3DSMeshes;

/* Cockpit instrument placement relative to the driver's eye. */
#define F3DS_DIAL_OFFSET_X 0.075f
#define F3DS_DIAL_Y (-0.295f)
#define F3DS_DIAL_Z 0.505f
#define F3DS_DIAL_RADIUS 0.062f
#define F3DS_STEERING_Y (-0.34f)
#define F3DS_STEERING_Z 0.45f
#define F3DS_STEERING_TILT 0.30f

#define F3DS_SEA_TILE 256.0f    /* metres per stored texture unit of the sea */
#define F3DS_SEA_REACH 3200.0f

/* Returns false when the buffer is too small. */
bool meshes_build(F3DSMeshes *m, F3DSVertex *buffer, uint32_t capacity);

/* Replaces the bodywork of the cars that have a model (NULL = stock) with the
 * imported triangles, kept in the buffer after the fixed meshes. The wheels
 * parked cars use follow catalog_wheel(), so register the bodies in the
 * catalogue first. Returns false when the room is short; cars that do not fit
 * keep their stock body. The caller makes sure the GPU is not reading. */
bool meshes_apply_customs(F3DSMeshes *m, F3DSVertex *buffer, uint32_t capacity,
	const F3DSObjModel *const models[F3DS_CAR_COUNT]);

#endif
