/* Forza3DS - swappable engine parts.
 *
 * Each slot holds one part at a time; a part sets the engine fields it owns
 * (levels, induction kind, anti-lag). The installed set is what the garage
 * keeps, and parts_apply() is the only writer of those fields, so a part
 * change is exact: it never accumulates and can always be undone.
 * Hardware independent. */
#ifndef F3DS_PARTS_H
#define F3DS_PARTS_H

#include "vehicle.h"

typedef enum {
	F3DS_SLOT_INTAKE = 0,
	F3DS_SLOT_EXHAUST,
	F3DS_SLOT_CAMSHAFT,
	F3DS_SLOT_INJECTORS,
	F3DS_SLOT_PISTONS,
	F3DS_SLOT_INDUCTION,
	F3DS_SLOT_ANTILAG,
	F3DS_SLOT_COUNT
} F3DSPartSlot;

typedef struct {
	const char *name;
	int slot;
	/* Effect, by slot. */
	int level;        /* intake, exhaust, camshaft, injectors, pistons */
	int induction;    /* F3DSInductionType of the induction slot */
	int antiLag;      /* the anti-lag slot: 0 or 1 */
} F3DSPart;

int parts_count(int slot);
const F3DSPart *parts_part(int slot, int index);
/* A valid index in the slot's list. */
int parts_clamp(int slot, int index);
/* Writes the fields the installed parts own into a definition. */
void parts_apply(F3DSVehicleDef *d, const int16_t *installed);
/* The parts closest to what a definition already has (stock, or the
 * factory's turbo): fills "installed" for every slot. */
void parts_from_def(const F3DSVehicleDef *d, int16_t *installed);

#endif
