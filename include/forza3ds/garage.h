/* Forza3DS - Free mode garage: one mechanical build and look per car.
 * Saved separately from any future progression data. */
#ifndef F3DS_GARAGE_H
#define F3DS_GARAGE_H

#include "catalog.h"
#include "parts.h"
#include "kit.h"

typedef struct {
	F3DSVehicleDef def[F3DS_CAR_COUNT];
	int32_t paint[F3DS_CAR_COUNT];
	int32_t rim[F3DS_CAR_COUNT];
	int32_t engine[F3DS_CAR_COUNT];   /* which car's engine is fitted; the car's own by default */
	int16_t part[F3DS_CAR_COUNT][F3DS_SLOT_COUNT]; /* installed parts, one per slot */
	int8_t kit[F3DS_CAR_COUNT][KIT_COUNT]; /* installed chassis kits, one per slot */
	int32_t selected;
} F3DSGarage;

void garage_defaults(F3DSGarage *g);
void garage_restore_car(F3DSGarage *g, int car);
/* Fits an engine (named by the car it comes from) in a car. The new engine comes in
 * stock tune; brakes, suspension, tyres and differentials keep their settings. */
void garage_set_engine(F3DSGarage *g, int car, int engine);
bool garage_load(F3DSGarage *g, const char *path);
bool garage_save(const F3DSGarage *g, const char *path);

/* The same record as a block of bytes, for files that hold more than the garage. */
size_t garage_blob_size(void);
bool garage_blob_write(const F3DSGarage *g, void *out, size_t size);
bool garage_blob_read(F3DSGarage *g, const void *blob, size_t size);
/* The block of a version written when the catalogue had sixteen cars. */
bool garage_blob_read_v3(F3DSGarage *g, const void *blob, size_t size);

#endif
