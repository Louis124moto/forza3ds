#include "weather.h"
#include "settings.h"

static uint32_t mix(uint32_t a, uint32_t b)
{
	uint32_t h = a * 0x9e3779b1u ^ (b + 0x7f4a7c15u) * 0x85ebca6bu;
	h ^= h >> 15;
	h *= 0xc2b2ae35u;
	h ^= h >> 13;
	return h;
}

static float unit(uint32_t h) { return (float)(h & 0xffffu) / 65535.0f; }

void weather_schedule(uint32_t seed, float clock, float *rain, float *cloud)
{
	const float slotF = clock / F3DS_WEATHER_SLOT;
	const uint32_t slot = slotF > 0.0f ? (uint32_t)slotF : 0u;
	const float into = (slotF - (float)slot) * F3DS_WEATHER_SLOT;
	/* The first slot is always dry: a drive starts under a clear sky. */
	const uint32_t h = mix(seed ^ 0x57e47e12u, slot);
	const bool shower = slot > 0 && unit(h) < 0.45f;
	const float start = 10.0f + 50.0f * unit(h >> 16);
	const float length = 70.0f + 110.0f * unit(mix(h, 3u));
	const float strength = 0.45f + 0.55f * unit(mix(h, 5u));
	*rain = shower && into >= start && into < start + length ? strength : 0.0f;
	/* A grey sky comes before and stays after a shower. */
	const float grey = shower ? 0.55f : 0.30f * unit(mix(h, 7u));
	*cloud = *rain > 0.0f ? 0.5f + 0.5f * strength : grey;
}

float weather_fog_schedule(uint32_t seed, float clock)
{
	const float slotF = clock / F3DS_WEATHER_SLOT;
	const uint32_t slot = slotF > 0.0f ? (uint32_t)slotF : 0u;
	const float into = (slotF - (float)slot) * F3DS_WEATHER_SLOT;
	const uint32_t h = mix(seed ^ 0xf06f06f0u, slot);
	if (slot == 0 || unit(h) >= 0.28f)
		return 0.0f;
	const float start = 20.0f * unit(h >> 16);
	const float length = 120.0f + 100.0f * unit(mix(h, 3u));
	const float density = 0.40f + 0.55f * unit(mix(h, 5u));
	return into >= start && into < start + length ? density : 0.0f;
}

float weather_visibility(const F3DSWeather *w)
{
	return clampf(1.0f - 0.75f * w->fog - 0.30f * w->rain, 0.1f, 1.0f);
}

void weather_reset(F3DSWeather *w)
{
	w->clock = 0.0f;
	w->rain = w->cloud = w->wet = w->fog = 0.0f;
}

void weather_update(F3DSWeather *w, int mode, uint32_t seed, float dt)
{
	if (!isfinite(dt) || dt <= 0.0f)
		return;
	dt = fminf(dt, 0.25f);
	w->clock += dt;
	float rain = 0.0f, cloud = 0.0f, fog = 0.0f;
	if (mode == F3DS_WEATHER_RAIN) {
		rain = 0.85f;
		cloud = 1.0f;
		fog = 0.12f;
	} else if (mode == F3DS_WEATHER_FOG) {
		cloud = 0.6f;
		fog = 0.85f;
	} else if (mode == F3DS_WEATHER_AUTO) {
		weather_schedule(seed, w->clock, &rain, &cloud);
		fog = weather_fog_schedule(seed, w->clock);
		if (fog > 0.0f)
			cloud = fmaxf(cloud, 0.35f + 0.3f * fog);
	}
	/* Rain comes in gusts: heavier and lighter over tens of seconds. */
	if (rain > 0.0f)
		rain *= 0.86f + 0.14f * sinf(w->clock * 0.21f + 1.3f * sinf(w->clock * 0.067f));
	/* Mist hangs on after rain while the ground steams. */
	if (mode == F3DS_WEATHER_AUTO)
		fog = fmaxf(fog, 0.35f * w->wet);
	/* Showers start and stop over a few seconds, clouds over longer. */
	w->rain = approachf(w->rain, rain, (rain > w->rain ? 0.12f : 0.08f) * dt);
	w->cloud = approachf(w->cloud, cloud, 0.04f * dt);
	w->fog = approachf(w->fog, fog, (fog > w->fog ? 0.012f : 0.02f) * dt);
	/* The road soaks quickly and takes minutes to dry. */
	const float soak = clampf(fmaxf(w->rain * 1.6f, w->fog * 0.25f), 0.0f, 1.0f);
	w->wet = soak > w->wet ? approachf(w->wet, soak, 0.10f * dt) : approachf(w->wet, soak, 0.007f * dt);
}
