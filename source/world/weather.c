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
	weather_schedule_climate(seed, clock, 1.0f, 1.0f, rain, cloud);
}

void weather_schedule_climate(uint32_t seed, float clock, float showerK, float strengthK, float *rain, float *cloud)
{
	const float slotF = clock / F3DS_WEATHER_SLOT;
	const uint32_t slot = slotF > 0.0f ? (uint32_t)slotF : 0u;
	const float into = (slotF - (float)slot) * F3DS_WEATHER_SLOT;
	/* The first slot is always dry: a drive starts under a clear sky. */
	const uint32_t h = mix(seed ^ 0x57e47e12u, slot);
	const bool shower = slot > 0 && unit(h) < 0.45f * showerK;
	const float start = 10.0f + 50.0f * unit(h >> 16);
	const float length = 70.0f + 110.0f * unit(mix(h, 3u));
	const float strength = clampf((0.45f + 0.55f * unit(mix(h, 5u))) * strengthK, 0.30f, 1.0f);
	*rain = shower && into >= start && into < start + length ? strength : 0.0f;
	/* A grey sky comes before and stays after a shower. */
	const float grey = shower ? 0.55f : 0.30f * unit(mix(h, 7u));
	*cloud = *rain > 0.0f ? 0.5f + 0.5f * strength : grey;
}

float weather_fog_schedule(uint32_t seed, float clock)
{
	return weather_fog_schedule_climate(seed, clock, 1.0f);
}

float weather_fog_schedule_climate(uint32_t seed, float clock, float fogK)
{
	const float slotF = clock / F3DS_WEATHER_SLOT;
	const uint32_t slot = slotF > 0.0f ? (uint32_t)slotF : 0u;
	const float into = (slotF - (float)slot) * F3DS_WEATHER_SLOT;
	const uint32_t h = mix(seed ^ 0xf06f06f0u, slot);
	if (slot == 0 || unit(h) >= 0.28f * fogK)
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
	w->showerK = w->strengthK = w->fogK = 1.0f;
	w->cloudBase = 0.0f;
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
		weather_schedule_climate(seed, w->clock, w->showerK, w->strengthK, &rain, &cloud);
		cloud = clampf(cloud + w->cloudBase, 0.0f, 1.0f);
		fog = weather_fog_schedule_climate(seed, w->clock, w->fogK);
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

void weather_set_climate(F3DSWeather *w, float showerK, float strengthK, float fogK, float cloudBase)
{
	w->showerK = isfinite(showerK) ? clampf(showerK, 0.0f, 2.0f) : 1.0f;
	w->strengthK = isfinite(strengthK) ? clampf(strengthK, 0.5f, 1.6f) : 1.0f;
	w->fogK = isfinite(fogK) ? clampf(fogK, 0.0f, 2.5f) : 1.0f;
	w->cloudBase = isfinite(cloudBase) ? clampf(cloudBase, 0.0f, 0.4f) : 0.0f;
}

/* Smooth value noise on a time axis: 0..1. */
static float slow(uint32_t seed, uint32_t salt, float t)
{
	const float f = floorf(t);
	const float u = t - f, k = u * u * (3.0f - 2.0f * u);
	const uint32_t i = (uint32_t)(int32_t)f;
	return unit(mix(seed + salt, i)) * (1.0f - k) + unit(mix(seed + salt, i + 1u)) * k;
}

void weather_wind(const F3DSWeather *w, uint32_t seed, float *windX, float *windZ)
{
	/* A breeze of 1 to 5 m/s that turns over about ten minutes. */
	const float angle = 6.2831853f * slow(seed, 0x51u, w->clock / 600.0f);
	float speed = 1.0f + 4.0f * slow(seed, 0x52u, w->clock / 420.0f);
	/* Storms blow harder, in gusts of a few seconds. */
	speed += w->rain * 5.0f;
	speed *= 1.0f + 0.35f * (slow(seed, 0x53u, w->clock / 3.0f) - 0.5f) * (0.4f + w->rain);
	*windX = cosf(angle) * speed;
	*windZ = sinf(angle) * speed;
}
