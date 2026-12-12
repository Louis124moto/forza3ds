/* Forza3DS - chassis upgrade kits: brakes, suspension, transmission, weight
 * and aero. Each slot holds one kit at a time. Fitting changes the
 * definition by the exact ratio (or amount) between the new kit and the one
 * it replaces, so a swap can always be undone. Also the performance index.
 * Hardware independent. */
#ifndef F3DS_KIT_H
#define F3DS_KIT_H

#include "vehicle.h"

typedef enum {
	KIT_BRAKES = 0,
	KIT_SUSPENSION,
	KIT_TRANSMISSION,
	KIT_WEIGHT,
	KIT_AERO,
	KIT_COUNT
} F3DSKitSlot;

#define KIT_MAX_PARTS 8   /* three bits each in the save */

typedef struct {
	const char *name;
	int price;            /* ¥ in Progression; the stock kit costs nothing */
	float brake;          /* x brake force */
	float spring, damper; /* x spring rate and dampers, both axles */
	float ride;           /* x ride height */
	float antiRoll;       /* x anti-roll bars */
	float lock;           /* + on each differential lock, 0..1 */
	float shift;          /* x shift time */
	float efficiency;     /* + drivetrain efficiency */
	float mass;           /* x mass */
	float downforce;      /* + N per (m/s)^2 */
	float drag;           /* + drag */
} F3DSKit;

int kit_count(int slot);
const F3DSKit *kit_part(int slot, int index);
int kit_clamp(int slot, int index);
const char *kit_slot_name(int slot);
/* Swaps the kit of a slot in a definition. Returns false (and changes
 * nothing) when the result would not be a valid definition. */
bool kit_change(F3DSVehicleDef *d, int slot, int from, int to);
/* The fields a garage record does not keep (mass, aero, shift time, drivetrain
 * efficiency, anti-roll bars): puts the effect of the installed kits on a
 * stock definition. The stored fields already hold theirs. */
void kit_restore_hidden(F3DSVehicleDef *d, const int8_t *installed);
/* Money of a swap: the new kit paid, the old one resold at half price.
 * Negative when it refunds more than it costs. */
int kit_swap_cost(int slot, int from, int to);
/* The kits of a car in three bits each, for the save. */
uint32_t kit_pack(const int8_t *installed);
void kit_unpack(uint32_t bits, int8_t *installed);

/* Performance index, about 100 (a tired runabout) to 999 (a racing machine):
 * power to weight, grip, brakes and aero together. */
int vehicle_pi(const F3DSVehicleDef *d);
const char *pi_class(int pi);

#endif
