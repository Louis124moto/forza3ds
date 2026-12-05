/* Forza3DS - custom car bodies imported from Wavefront OBJ/MTL files on the SD
 * card. Hardware independent: text and files are handled by the caller.
 *
 * A package is a folder holding model.obj, an optional model.mtl and an
 * optional vehicle.cfg. Only the bodywork is imported; the wheels are drawn by
 * the game (faces whose material is named wheel, tyre or rim are dropped).
 * Material names choose the part: paint (body, carrosserie, peinture...),
 * glass (vitre, window...), head lamps, tail lamps; anything else is trim and
 * keeps its MTL diffuse colour. Textures are not read. */
#ifndef F3DS_OBJMODEL_H
#define F3DS_OBJMODEL_H

#include "meshbuild.h"

#define F3DS_OBJ_MAX_FILE   (2u * 1024u * 1024u)
#define F3DS_OBJ_MAX_TRIS   4000u
#define F3DS_OBJ_MAX_VERTS  (F3DS_OBJ_MAX_TRIS * 3u)
#define F3DS_OBJ_MAX_POS    40000u
#define F3DS_OBJ_MAX_MATS   48u
#define F3DS_OBJ_ERR        64
#define F3DS_OBJ_CONVERTER  1u   /* bumped whenever the conversion changes */

typedef enum {
	F3DS_OBJ_PAINT = 0, F3DS_OBJ_GLASS, F3DS_OBJ_TRIM, F3DS_OBJ_HEADS, F3DS_OBJ_TAILS,
	F3DS_OBJ_PARTS
} F3DSObjPart;

typedef enum { F3DS_OBJ_FWD_PZ = 0, F3DS_OBJ_FWD_NZ, F3DS_OBJ_FWD_PX, F3DS_OBJ_FWD_NX } F3DSObjForward;

/* vehicle.cfg. Lines "key value..."; '#' starts a comment. Every key is
 * optional:
 *   id <text>          identifier (default: the folder name)
 *   name <text>        name shown in menus
 *   scale <f>          model units to metres
 *   length <f>         scale so the body is that long in metres (wins)
 *   up y | z           which model axis points up
 *   forward +z -z +x -x   which model axis points to the front
 *   origin <x> <y> <z> model point that sits on the ground under the middle of
 *                      the wheelbase (default: centred, lifted by clearance)
 *   clearance <f>      lowest point above the ground, metres (default 0.18)
 *   wheel_front <x> <z>  wheel centre: half track and position along the car
 *   wheel_rear <x> <z>   (z of the rear axle is negative)
 *   wheel_radius <f>, wheel_width <f>   visual size of the wheels, metres
 *   box <hx> <hy> <hz> collision box half sizes (default: from the body) */
typedef struct {
	char id[32], name[32];
	float scale, length;
	int up;                      /* 0 = Y, 1 = Z */
	int forward;                 /* F3DSObjForward */
	bool hasOrigin;
	float origin[3];
	float clearance;
	bool hasWheels;
	float wheelFront[2], wheelRear[2];
	float wheelRadius, wheelHalfWidth;
	bool hasBox;
	float box[3];
} F3DSObjConfig;

typedef struct {
	F3DSObjConfig cfg;
	F3DSVertex *verts;           /* triangles in the car frame, grouped by part */
	uint32_t count;
	F3DSRange part[F3DS_OBJ_PARTS];
	float lo[3], hi[3];          /* body bounds in the car frame */
	uint32_t tris, dropped;      /* kept triangles; triangles of wheels left out */
} F3DSObjModel;

void objcfg_defaults(F3DSObjConfig *cfg);
/* "text" is NUL terminated. false with a short French message in err. */
bool objcfg_parse(const char *text, F3DSObjConfig *cfg, char err[F3DS_OBJ_ERR]);

/* Converts OBJ (and MTL, NULL when absent) text, both NUL terminated, into
 * car frame triangles. On success the caller releases it with objmodel_free. */
bool objmodel_build(const char *obj, const char *mtl, const F3DSObjConfig *cfg, F3DSObjModel *out,
	char err[F3DS_OBJ_ERR]);
void objmodel_free(F3DSObjModel *m);

/* Part of a material or group name (exposed for tests). */
int objmodel_classify(const char *name, bool *isWheel);

/* Binary cache of a converted model. The stamp ties it to its sources and to
 * F3DS_OBJ_CONVERTER. */
uint32_t objmodel_stamp(const void *obj, size_t objLen, const void *mtl, size_t mtlLen,
	const void *cfg, size_t cfgLen);
bool objmodel_cache_write(const char *path, uint32_t stamp, const F3DSObjModel *m);
bool objmodel_cache_read(const char *path, uint32_t stamp, F3DSObjModel *out);

#endif
