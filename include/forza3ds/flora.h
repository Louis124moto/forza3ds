/* Forza3DS - ground life drawn one patch at a time around the camera: tall
 * grass, carpets of flowers, ferns and bushes, grazing animals that run from
 * the car, and flocks of birds. The atlas and every model are generated here.
 * Hardware independent. */
#ifndef F3DS_FLORA_H
#define F3DS_FLORA_H

#include "meshbuild.h"
#include "world.h"

#define F3DS_FLORA_ATLAS_W 512
#define F3DS_FLORA_ATLAS_H 256
/* Side of a patch, m. */
#define F3DS_FLORA_PATCH 3.2f
/* Detailed patches up to this distance, m. */
#define F3DS_FLORA_NEAR 15.0f
/* Cells kept around the camera (a power of two, wider than the longest reach). */
#define F3DS_FLORA_CACHE 64
#define F3DS_FLORA_MAX_VERTICES 24000

typedef enum {
	F3DS_FLORA_MEADOW, F3DS_FLORA_DAISY, F3DS_FLORA_POPPY, F3DS_FLORA_LAVENDER,
	F3DS_FLORA_FOREST, F3DS_FLORA_SHORT, F3DS_FLORA_TYPES, F3DS_FLORA_NONE = 255
} F3DSFloraType;

typedef enum { F3DS_ANIMAL_COW, F3DS_ANIMAL_SHEEP, F3DS_ANIMAL_DEER, F3DS_ANIMAL_KINDS } F3DSAnimalKind;

#define F3DS_BIRD_POSES 6
#define F3DS_ANIMAL_CELL 48.0f
#define F3DS_HERD_MAX 4
#define F3DS_HERD_CACHE 8

typedef struct {
	F3DSRange patch[F3DS_FLORA_TYPES][2];       /* detailed, far */
	F3DSRange animal[F3DS_ANIMAL_KINDS][2];     /* standing, grazing */
	F3DSRange bird[F3DS_BIRD_POSES];
	uint32_t count;
} F3DSFloraLib;

/* One cell of the grid: what grows there and the plane it stands on. */
typedef struct {
	int32_t cx, cz;
	float y, slopeX, slopeZ;
	uint8_t type, turn, valid;
	uint8_t tint[3];       /* leaf colour of the region, 100 = as painted */
} F3DSFloraCell;

typedef struct {
	float x, z, yaw;
	float panic;           /* seconds left running */
} F3DSAnimal;

typedef struct {
	int32_t cx, cz;
	uint8_t valid, kind, count;
	F3DSAnimal animal[F3DS_HERD_MAX];
} F3DSHerd;

typedef struct F3DSFlora {
	F3DSFloraLib lib;
	F3DSFloraCell cell[F3DS_FLORA_CACHE * F3DS_FLORA_CACHE];
	F3DSHerd herd[F3DS_HERD_CACHE * F3DS_HERD_CACHE];
	uint32_t worldRevision;
	int budget;            /* cells still to survey in this frame */
	float time;            /* of the last frame */
} F3DSFlora;

/* Paints the RGBA8 atlas; image row 0 is v = 0. */
void flora_paint(uint8_t *rgba);
/* Fills the vertex buffer with all the models; false when it does not fit. */
bool flora_build(F3DSFloraLib *lib, F3DSVertex *data, uint32_t capacity);

/* Forgets what was surveyed (new island). */
void flora_reset(F3DSFlora *f);
/* The cell (cx, cz), surveyed now if the budget allows; NULL if not yet. */
const F3DSFloraCell *flora_cell(F3DSFlora *f, const F3DSWorld *w, int cx, int cz);
/* The herd of animal cell (cx, cz). */
F3DSHerd *flora_herd(F3DSFlora *f, const F3DSWorld *w, int cx, int cz);
/* Animals run away from (x, z) when it comes close. */
void flora_scare(F3DSHerd *herd, const F3DSWorld *w, float x, float z, float speed, float dt);

#endif
