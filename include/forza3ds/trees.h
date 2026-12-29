/* Forza3DS - trees drawn one by one with three levels of detail: a detailed
 * model, a simplified one, then a picture facing the camera, dissolving into
 * one another. Models and pictures come from trees.f3a (tools/make_trees.py),
 * read from the program's RomFS on the SD card. Hardware independent.
 *
 * A sector mesh lists its trees as records stored like vertices (part
 * SPART_TREES): position of the foot; u, v = crown width and height in
 * millimetres; normal = yaw, kind; colour = tint. */
#ifndef F3DS_TREES_H
#define F3DS_TREES_H

#include "meshbuild.h"

#define F3DS_TREE_KINDS 10      /* the leaf cells 0..8, then the bare winter broadleaf */
#define F3DS_TREE_BARE 9
#define F3DS_TREE_ATLAS_W 1024
#define F3DS_TREE_ATLAS_H 512
#define F3DS_TREE_TINT_ONE 200.0f
/* Most detailed and simplified models drawn in a frame, and pictures. */
#define F3DS_TREES_NEAR_MAX 36
#define F3DS_TREES_MID_MAX 220
#define F3DS_TREES_FAR_MAX 1600
/* Half width of the dissolve between two levels, m. */
#define F3DS_TREE_FADE 4.0f

typedef struct {
	const F3DSVertex *vertices;      /* all the models, one after the other */
	uint32_t count;
	F3DSRange model[F3DS_TREE_KINDS][2];   /* detailed, simplified */
	const uint8_t *atlas;            /* RGBA8, F3DS_TREE_ATLAS_W x H */
} F3DSTreeLib;

/* Reads a trees.f3a image; the library points into "data", which must be
 * aligned to four bytes and stay. False when it is damaged or of another version. */
bool trees_parse(F3DSTreeLib *lib, const void *data, size_t size);

F3DSVertex trees_record(float x, float y, float z, float width, float height, float yaw, int kind,
	float r, float g, float b);
void trees_unpack(const F3DSVertex *record, float *width, float *height, float *yaw, int *kind, float tint[3]);

/* The alpha factor of a level that is "shown" (0..1) into its dissolve. */
float trees_dissolve(float shown);

/* Six vertices of the picture of a tree, foot at (x, y, z), spread along the
 * horizontal unit direction (rx, rz), with the normal (nx, ny, nz). */
void trees_picture(F3DSVertex out[6], float x, float y, float z, float width, float height, int kind,
	float rx, float rz, float nx, float ny, float nz, const float tint[3], float shown);

#endif
