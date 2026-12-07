#include "fuel.h"
#include "engines.h"
#include <math.h>

float fuel_tank_litres(const F3DSVehicleDef *d)
{
	const float kw = vehicle_peak_power_kw(d);
	return clampf(34.0f + kw * 0.20f, 40.0f, 85.0f);
}

float fuel_rate(const F3DSVehicleDef *d, float rpm, float load)
{
	if (!(rpm > 0.0f))
		rpm = 0.0f;
	load = clampf(load, 0.0f, 1.0f);
	const float watts = load * vehicle_engine_torque(d, fmaxf(rpm, d->idleRpm)) * rpm * (2.0f * F3DS_PI / 60.0f);
	const bool electric = engine_is_electric(d->engineType);
	/* Litres per kWh of shaft work, and what the engine burns just turning. */
	const float perKwh = electric ? 0.14f : d->engineType == F3DS_ENGINE_DIESEL ? 0.26f : 0.34f;
	const float idle = electric ? 0.00002f : 0.00010f * (0.6f + rpm / fmaxf(d->maxRpm, 1.0f));
	return FUEL_ARCADE * (idle + watts / 3.6e6f * perKwh);
}

int fuel_cost(float litres)
{
	return litres <= 0.0f ? 0 : (int)ceilf(litres * FUEL_PRICE);
}
