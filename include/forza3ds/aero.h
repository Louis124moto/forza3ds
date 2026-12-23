/* Forza3DS - air and heat: how thick the air is at a height, the slipstream
 * behind another car, and how tire and brake temperature change the grip.
 * Hardware independent. */
#ifndef F3DS_AERO_H
#define F3DS_AERO_H

#include "common.h"
#include "vehicle.h"

/* Air density relative to sea level (1.0) at a height in metres. */
float aero_air_density(float altitude);

/* Multiplier on the power of an engine in thin air: forced induction
 * recovers most of what a plain engine loses. */
float aero_engine_power(float density, int inductionType);

/* Slipstream of one car ahead of another, 0 (clean air) .. 1 (right in the
 * wake). Both cars are described by position, heading and speed. */
float aero_draft(FVec3 pos, float yaw, float speed, FVec3 otherPos, float otherYaw, float otherSpeed);

/* Net downforce in newtons at a speed (negative when the body lifts) and the
 * coefficient of the air drag in N per (m/s), wake and altitude included. */
float aero_downforce(const F3DSVehicleDef *d, const F3DSVehicleState *s, float speed);
float aero_drag_coefficient(const F3DSVehicleDef *d, const F3DSVehicleState *s, float speed, float dt);

/* Temperature (degrees C) at which a tire type grips best, and how wide
 * its working window is. */
float aero_tire_optimum(F3DSTireType type);
float aero_tire_window(F3DSTireType type);
/* Grip multiplier 0.82..1 of a tire at a temperature. */
float aero_tire_factor(F3DSTireType type, float temperature);

/* Brake torque multiplier 0.5..1 of pads at a disc temperature: they fade
 * when hot. */
float aero_brake_factor(float temperature);

/* Engine heat. Reference power in watts (what the engine can make, for
 * sizing its cooling), the thermostat's share of the cooling that is open
 * at a coolant temperature, and the multiplier on power of an engine that
 * runs hot or has been burnt (0.28..1). */
float aero_engine_reference_power(const F3DSVehicleDef *d);
float aero_thermostat(float temperature);
float aero_engine_thermal_power(float temperature, float health);

/* Air temperature of the day; rain cools it. */
float aero_ambient(float wet);

#endif
