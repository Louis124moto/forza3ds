#include "damage.h"
#include <math.h>

#define LAMP_BREAKS 0.18f /* corner damage at which its lamp is gone */

float damage_front(const F3DSVehicleState *s)
{
	return 0.5f * (s->damage[0] + s->damage[1]);
}

float damage_rear(const F3DSVehicleState *s)
{
	return 0.5f * (s->damage[2] + s->damage[3]);
}

float damage_engine(const F3DSVehicleState *s)
{
	return clampf(1.0f - 1.6f * damage_front(s), 0.2f, 1.0f);
}

float damage_power(const F3DSVehicleState *s)
{
	return 0.4f + 0.6f * (damage_engine(s) - 0.2f) / 0.8f;
}

static float lamps(float a, float b)
{
	return 0.5f * ((a < LAMP_BREAKS ? 1.0f : 0.0f) + (b < LAMP_BREAKS ? 1.0f : 0.0f));
}

float damage_headlights(const F3DSVehicleState *s)
{
	return lamps(s->damage[0], s->damage[1]);
}

float damage_taillights(const F3DSVehicleState *s)
{
	return lamps(s->damage[2], s->damage[3]);
}

float damage_glass(const F3DSVehicleState *s)
{
	float worst = 0.0f;
	for (int i = 0; i < 4; ++i)
		worst = fmaxf(worst, s->damage[i]);
	return clampf((worst - 0.10f) * 2.2f, 0.0f, 1.0f);
}

float damage_smoke_rate(const F3DSVehicleState *s)
{
	const float health = damage_engine(s);
	const float crushed = health >= 0.65f ? 0.0f : 6.0f + 22.0f * clampf((0.65f - health) / 0.45f, 0.0f, 1.0f);
	/* Steam from an engine running far too hot. */
	const float steam = s->engineTemp > 112.0f ? 6.0f + 1.2f * clampf(s->engineTemp - 112.0f, 0.0f, 30.0f) : 0.0f;
	return fmaxf(crushed, steam);
}
