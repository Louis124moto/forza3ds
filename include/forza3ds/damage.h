/* Forza3DS - what the bent corners of a car mean for its engine, lights and
 * glass. Everything is derived from the corner damage already saved with the
 * car, so repairing it repairs all of this. Hardware independent. */
#ifndef F3DS_DAMAGE_H
#define F3DS_DAMAGE_H

#include "vehicle.h"

/* Mean damage of the two front / rear corners, 0..1. */
float damage_front(const F3DSVehicleState *s);
float damage_rear(const F3DSVehicleState *s);

/* Engine health 0.2..1: a crushed nose hurts the radiator and the engine. */
float damage_engine(const F3DSVehicleState *s);

/* Multiplier on engine torque, 0.4..1. */
float damage_power(const F3DSVehicleState *s);

/* Share of the lamps still working, 0..1 (each corner counts for half). */
float damage_headlights(const F3DSVehicleState *s);
float damage_taillights(const F3DSVehicleState *s);

/* How cracked the glass is, 0 (clean) .. 1 (shattered). */
float damage_glass(const F3DSVehicleState *s);

/* Engine smoke, particles per second; 0 while the engine is healthy. */
float damage_smoke_rate(const F3DSVehicleState *s);

/* Multiplier on the damage of a blow between two cars. */
#define F3DS_PAIR_HARSHNESS 1.8f

#endif
