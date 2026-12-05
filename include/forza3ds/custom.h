/* Forza3DS - imported car bodies: packages on the SD card, their assignment to
 * catalogue cars and the saved wheel placement. */
#ifndef F3DS_CUSTOM_H
#define F3DS_CUSTOM_H

#include "catalog.h"
#include "objmodel.h"

#define F3DS_CUSTOM_LIST 24
#define F3DS_CUSTOM_DIR 32

typedef struct {
	char dir[F3DS_CUSTOM_DIR];   /* folder name */
	char name[32];               /* name from vehicle.cfg, else the folder */
	bool ok;                     /* model.obj present and vehicle.cfg readable */
	char err[F3DS_OBJ_ERR];
} F3DSCustomEntry;

/* Lists the packages (folders holding model.obj) of "root", sorted by name.
 * Returns the count; a missing root gives 0. */
int custom_scan(const char *root, F3DSCustomEntry *list, int max);

/* Loads one package through the binary cache kept in cacheDir (created when
 * missing). false with a short message in err. */
bool custom_load(const char *root, const char *cacheDir, const char *dir, F3DSObjModel *out,
	char err[F3DS_OBJ_ERR]);

/* Starting wheel placement of a body on a catalogue car: the package's
 * vehicle.cfg when it gives one, otherwise the base car's scaled to the body. */
void custom_default_tune(int car, const F3DSObjModel *m, F3DSWheelTune *tune);
/* Registers the body in the catalogue (dimensions, wheels). */
void custom_activate(int car, const F3DSObjModel *m, const F3DSWheelTune *tune);
bool custom_tune_valid(const F3DSWheelTune *t);

/* What is assigned to each car, saved apart from the garage. */
typedef struct {
	char dir[F3DS_CUSTOM_DIR];
	int32_t active;
	F3DSWheelTune tune;
} F3DSCustomSlot;

typedef struct {
	F3DSCustomSlot slot[F3DS_CAR_COUNT];
} F3DSCustomSet;

void custom_set_defaults(F3DSCustomSet *s);
bool custom_set_load(F3DSCustomSet *s, const char *path);
bool custom_set_save(const F3DSCustomSet *s, const char *path);

#endif
