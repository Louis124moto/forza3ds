/* Forza3DS - turns the application view into an ordered draw list with its
 * lighting. Uses the citro3d maths library only, so it also runs in host
 * tests. */
#ifndef F3DS_SCENE_H
#define F3DS_SCENE_H

#include <c3d/maths.h>
#include "app.h"
#include "daylight.h"
#include "meshes.h"
#include "stream.h"
#include "trees.h"
#include "flora.h"

#define F3DS_SCENE_MAX_DRAWS 2048
#define F3DS_NEAR_CHASE 0.40f
#define F3DS_NEAR_COCKPIT 0.15f
#define F3DS_FOV_Y (60.0f * F3DS_PI / 180.0f)

#define F3DS_SHADOW_RANGE 150.0f
#define F3DS_PARKED_RANGE 90.0f
#define F3DS_PARKED_DRAWN 10
/* Black outlines: buildings up to this distance, parked cars closer. */
#define F3DS_OUTLINE_RANGE 220.0f
#define F3DS_PARKED_OUTLINE_RANGE 40.0f

/* Everything the renderer must change between two kinds of surfaces. */
typedef enum {
	F3DS_MAT_PAINT = 0,   /* car bodywork: lit, reflective */
	F3DS_MAT_GLASS,
	F3DS_MAT_RIM,
	F3DS_MAT_TRIM,        /* lit, untextured */
	F3DS_MAT_EMISSIVE,    /* own colour, untextured */
	F3DS_MAT_TERRAIN,
	F3DS_MAT_ROAD,
	F3DS_MAT_BUILDING,
	F3DS_MAT_SOLID,       /* ground detail texture */
	F3DS_MAT_FOLIAGE,
	F3DS_MAT_SEA,
	F3DS_MAT_SKY,
	F3DS_MAT_STARS,
	F3DS_MAT_SPRITE,      /* sun and moon, additive */
	F3DS_MAT_CLOUDS,
	F3DS_MAT_SHADOW,      /* scenery shadows cast along the ground */
	F3DS_MAT_CAR_SHADOW,  /* car projected onto the ground */
	F3DS_MAT_BLOB,        /* soft contact shadow */
	F3DS_MAT_WATER,       /* translucent lakes and rivers */
	F3DS_MAT_GLOW,        /* lamp light, additive */
	F3DS_MAT_FLOOR,       /* polished workshop floor */
	F3DS_MAT_MARK,        /* tire tracks laid on the ground */
	F3DS_MAT_PARTICLE,    /* dust, smoke, stones and spray */
	F3DS_MAT_OUTLINE,     /* black hulls, only their back faces */
	F3DS_MAT_TUNNEL,      /* road atlas with the light painted on */
	F3DS_MAT_TREE,        /* trees drawn one by one, their own atlas */
	F3DS_MAT_FLORA,       /* grass patches, animals and birds */
	F3DS_MAT_COUNT
} F3DSMaterial;

/* Vertex buffers: the fixed meshes, the horizon, the vertices rebuilt every
 * frame for the effects, and F3DS_BUF_SLOT + n for slot n of the stream. */
enum { F3DS_BUF_STATIC = 0, F3DS_BUF_FAR = 1, F3DS_BUF_FX = 2, F3DS_BUF_TREES = 3, F3DS_BUF_FLORA = 4,
	F3DS_BUF_SLOT = 5 };
/* Indexed draws use the far indices or the terrain pattern of the level. */
enum { F3DS_DRAW_INDEXED = 1, F3DS_DRAW_MIRRORED = 2 };

typedef struct {
	uint8_t material, flags;
	uint16_t buffer;
	F3DSRange range;      /* vertices, or indices when indexed */
	C3D_Mtx mvp;          /* projection * view * model */
	float tint[4];
	/* Directions and camera position in model space. */
	float sunDir[3], upDir[3], sideDir[3], eye[3];
	float uv[4];          /* texture coordinate scale and offset */
	float wind[4];        /* sway of plants (see the shader); all zero: still */
} F3DSDraw;

typedef struct {
	float sun[3], ambient[3];
	float hemi[2];        /* sky light: by n.up, constant */
	float reflect[3];     /* base, grazing, highlight */
	float fog[2];         /* fog = distance * x + y */
} F3DSMaterialLight;

typedef struct {
	F3DSDraw draws[F3DS_SCENE_MAX_DRAWS];
	int count, dropped;
	uint32_t vertices;
	uint32_t clearColor;  /* RGBA8 */
	F3DSMaterialLight light[F3DS_MAT_COUNT];
	float fogColor[3], envTint[3], windowGlow[3], sheen[3];
	float shadowOff[2];
	/* Room for the effect geometry, supplied by the owner (may be NULL). */
	/* The tree models, supplied by the owner (NULL: no trees drawn one by one). */
	const F3DSTreeLib *trees;
	int treesNear, treesMid, treesFar;   /* drawn in the last frame */
	/* Grass, animals and birds, supplied by the owner (NULL: none). */
	F3DSFlora *flora;
	int floraPatches, floraAnimals;      /* drawn in the last frame */
	F3DSVertex *fx;
	uint32_t fxCapacity, fxCount;
} F3DSScene;

/* "stream" may be NULL (workshop, or island not loaded). */
void scene_build(F3DSScene *scene, const F3DSMeshes *meshes, const F3DSStream *stream,
	const F3DSView *view);

#endif
