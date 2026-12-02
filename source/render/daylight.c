#include "daylight.h"

static void blend3(float out[3], const float a[3], const float b[3], float t)
{
	for (int i = 0; i < 3; ++i)
		out[i] = lerpf(a[i], b[i], t);
}

static float ramp(float lo, float hi, float v) { return smoothstepf((v - lo) / (hi - lo)); }

void daylight_compute(float hour, F3DSDaylight *o)
{
	if (!isfinite(hour))
		hour = 12.0f;
	hour = fmodf(hour, 24.0f);
	if (hour < 0.0f)
		hour += 24.0f;
	const float a = (hour - 6.0f) / 12.0f * F3DS_PI;
	const float tiltY = 0.84f, tiltZ = 0.54f;
	o->sun = fvec3_normalize(fvec3(-cosf(a), sinf(a) * tiltY, -sinf(a) * tiltZ - 0.12f));
	o->moon = fvec3_normalize(fvec3(cosf(a), -sinf(a) * tiltY, -0.35f));
	const float height = o->sun.y;

	const float day = ramp(-0.12f, 0.22f, height);
	const float noon = ramp(0.04f, 0.45f, height);
	o->night = 1.0f - ramp(-0.10f, 0.14f, height);

	static const float sunLow[3] = { 0.95f, 0.50f, 0.24f }, sunHigh[3] = { 0.78f, 0.74f, 0.66f };
	static const float moonLight[3] = { 0.13f, 0.17f, 0.28f };
	static const float ambNight[3] = { 0.17f, 0.20f, 0.31f }, ambDusk[3] = { 0.44f, 0.37f, 0.45f };
	static const float ambDay[3] = { 0.46f, 0.51f, 0.62f };
	static const float zenNight[3] = { 0.015f, 0.025f, 0.075f }, zenDusk[3] = { 0.20f, 0.27f, 0.52f };
	static const float zenDay[3] = { 0.20f, 0.44f, 0.82f };
	static const float horNight[3] = { 0.055f, 0.080f, 0.160f }, horDusk[3] = { 0.96f, 0.57f, 0.36f };
	static const float horDay[3] = { 0.66f, 0.80f, 0.93f };

	/* The sun and the moon both fade out at the horizon, so the switch of the
	 * light source cannot be seen. */
	if (height > 0.0f) {
		float colour[3];
		blend3(colour, sunLow, sunHigh, noon);
		const float strength = ramp(0.0f, 0.12f, height);
		for (int i = 0; i < 3; ++i)
			o->sunColor[i] = colour[i] * strength;
		o->light = o->sun;
		o->shadow = 0.46f * ramp(0.02f, 0.25f, height);
	} else {
		const float strength = ramp(0.0f, 0.30f, o->moon.y) * o->night;
		for (int i = 0; i < 3; ++i)
			o->sunColor[i] = moonLight[i] * strength;
		o->light = o->moon.y > 0.05f ? o->moon : fvec3(0.0f, 1.0f, 0.0f);
		o->shadow = 0.18f * strength;
	}

	float dusk[3];
	blend3(dusk, ambNight, ambDusk, day);
	blend3(o->ambient, dusk, ambDay, noon);
	blend3(dusk, zenNight, zenDusk, day);
	blend3(o->zenith, dusk, zenDay, noon);
	blend3(dusk, horNight, horDusk, day);
	blend3(o->horizon, dusk, horDay, noon);
	for (int i = 0; i < 3; ++i)
		o->env[i] = clampf(lerpf(o->horizon[i], o->zenith[i], 0.35f) * 1.25f + 0.06f, 0.0f, 1.0f);
}

static void grey_toward(float c[3], float k, float darken)
{
	const float grey = (0.30f * c[0] + 0.59f * c[1] + 0.11f * c[2]) * darken;
	for (int i = 0; i < 3; ++i)
		c[i] = lerpf(c[i], grey, k);
}

void daylight_weather(F3DSDaylight *d, float cloud, float rain)
{
	const float k = clampf(cloud, 0.0f, 1.0f);
	if (k <= 0.001f)
		return;
	const float r = clampf(rain, 0.0f, 1.0f);
	grey_toward(d->zenith, 0.80f * k, 1.0f - 0.34f * k - 0.10f * r);
	grey_toward(d->horizon, 0.78f * k, 1.0f - 0.18f * k - 0.08f * r);
	grey_toward(d->ambient, 0.55f * k, 1.0f + 0.10f * k);
	for (int i = 0; i < 3; ++i)
		d->sunColor[i] *= 1.0f - 0.78f * k;
	d->shadow *= 1.0f - 0.92f * k;
	for (int i = 0; i < 3; ++i)
		d->env[i] = clampf(lerpf(d->horizon[i], d->zenith[i], 0.35f) * 1.25f + 0.06f, 0.0f, 1.0f);
}
