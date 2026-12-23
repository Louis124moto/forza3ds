#include "aero.h"
#include <math.h>

float aero_air_density(float altitude)
{
	return clampf(expf(-altitude / 8500.0f), 0.55f, 1.05f);
}

float aero_engine_power(float density, int inductionType)
{
	const float thin = 1.0f - clampf(density, 0.0f, 1.0f);
	/* A plain engine loses nearly as much as the air thins; boost makes up most of it. */
	const float loss = inductionType == F3DS_INDUCTION_NONE ? 0.9f : 0.3f;
	return 1.0f - loss * thin;
}

float aero_draft(FVec3 pos, float yaw, float speed, FVec3 otherPos, float otherYaw, float otherSpeed)
{
	if (speed < 15.0f || otherSpeed < 15.0f)
		return 0.0f;
	/* Same way of travel, within about 30 degrees. */
	if (cosf(otherYaw - yaw) < 0.85f)
		return 0.0f;
	const float fx = sinf(yaw), fz = cosf(yaw);
	const float dx = otherPos.x - pos.x, dz = otherPos.z - pos.z;
	const float ahead = dx * fx + dz * fz;
	const float across = fabsf(dx * fz - dz * fx);
	if (ahead < 3.0f || ahead > 40.0f)
		return 0.0f;
	/* The wake widens a little with distance. */
	const float width = 1.3f + 0.04f * ahead;
	if (across > width)
		return 0.0f;
	const float length = powf(1.0f - ahead / 40.0f, 1.2f);
	return clampf(length * (1.0f - across / width), 0.0f, 1.0f);
}

float aero_tire_optimum(F3DSTireType type)
{
	static const float t[F3DS_TIRE_COUNT] = { 45.0f, 60.0f, 75.0f, 85.0f, 45.0f, 40.0f };
	return t[(unsigned)type < F3DS_TIRE_COUNT ? (int)type : 0];
}

float aero_tire_window(F3DSTireType type)
{
	static const float w[F3DS_TIRE_COUNT] = { 45.0f, 38.0f, 30.0f, 26.0f, 50.0f, 55.0f };
	return w[(unsigned)type < F3DS_TIRE_COUNT ? (int)type : 0];
}

float aero_tire_factor(F3DSTireType type, float temperature)
{
	const float off = (temperature - aero_tire_optimum(type)) / aero_tire_window(type);
	return 1.0f - 0.18f * fminf(off * off, 1.0f);
}

float aero_brake_factor(float temperature)
{
	return 1.0f - 0.5f * smoothstepf((temperature - 350.0f) / 350.0f);
}

float aero_ambient(float wet)
{
	return 22.0f - 10.0f * clampf(wet, 0.0f, 1.0f);
}

float aero_engine_reference_power(const F3DSVehicleDef *d)
{
	return fmaxf(d->torqueBase * d->maxRpm * 0.8f * (2.0f * F3DS_PI / 60.0f) *
		(1.0f + 0.3f * fmaxf(d->turboBoostBar, 0.0f)), 10000.0f);
}

float aero_thermostat(float temperature)
{
	return 0.2f + 0.8f * smoothstepf((temperature - 70.0f) / 30.0f);
}

float aero_engine_thermal_power(float temperature, float health)
{
	const float hot = 1.0f - clampf((temperature - 105.0f) * 0.02f, 0.0f, 0.3f);
	return hot * (0.4f + 0.6f * clampf(health, 0.0f, 1.0f));
}

float aero_downforce(const F3DSVehicleDef *d, const F3DSVehicleState *s, float speed)
{
	return clampf((d->downforce - d->lift) * aero_air_density(s->pos.y) * speed * speed,
		-0.6f * d->mass * F3DS_GRAVITY, 4.0f * d->mass * F3DS_GRAVITY);
}

float aero_drag_coefficient(const F3DSVehicleDef *d, const F3DSVehicleState *s, float speed, float dt)
{
	const float wake = clampf(s->draft, 0.0f, 1.0f);
	const float dragScale = aero_air_density(s->pos.y) * (1.0f - 0.35f * wake);
	/* The wing that presses the car down also drags: induced drag. */
	const float induced = 0.12f * fmaxf(aero_downforce(d, s, speed), 0.0f) * (1.0f - 0.35f * wake);
	return fminf(d->drag * speed * dragScale + (speed > 0.5f ? induced / speed : 0.0f), d->mass / dt * 0.5f);
}
