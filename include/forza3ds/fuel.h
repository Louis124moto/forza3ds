/* Forza3DS - fuel (or charge): tank size, consumption and price.
 * Hardware independent. */
#ifndef F3DS_FUEL_H
#define F3DS_FUEL_H

#include "vehicle.h"

/* One litre of Progression: what it costs at a station, in yen. */
#define FUEL_PRICE 4.0f
/* Fill speed at a pump, litres per second. */
#define FUEL_PUMP_RATE 9.0f
/* Consumption is stretched so that a tank lasts a few hundred kilometres of
 * the island rather than the thousands of the real world. */
#define FUEL_ARCADE 5.0f
/* Below this share of the tank the warning shows. */
#define FUEL_LOW 0.15f

/* Tank capacity in litres (kWh-equivalent for an electric car). */
float fuel_tank_litres(const F3DSVehicleDef *d);
/* Litres burnt per second at "rpm" with "load" (0..1 of the torque available). */
float fuel_rate(const F3DSVehicleDef *d, float rpm, float load);
/* Cost in yen of putting "litres" in. */
int fuel_cost(float litres);

#endif
