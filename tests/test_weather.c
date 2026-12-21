#include "test.h"
#include <math.h>
#include <string.h>
#include "catalog.h"
#include "daylight.h"
#include "effects.h"
#include "physics.h"
#include "settings.h"
#include "weather.h"

#define DT (1.0f / 60.0f)

static void run_weather(F3DSWeather *w, int mode, uint32_t seed, float seconds)
{
	for (int i = 0; i < (int)(seconds / 0.1f); ++i)
		weather_update(w, mode, seed, 0.1f);
}

static void schedule(void)
{
	for (uint32_t seed = 1; seed < 40; ++seed) {
		float rain, cloud;
		weather_schedule(seed, 5.0f, &rain, &cloud);
		CHECK(rain == 0.0f); /* a drive starts dry */
		weather_schedule(seed, F3DS_WEATHER_SLOT - 1.0f, &rain, &cloud);
		CHECK(rain == 0.0f);
	}
	int wet = 0, total = 0;
	for (uint32_t seed = 1; seed < 20; ++seed)
		for (float t = 0.0f; t < 200.0f * F3DS_WEATHER_SLOT; t += 7.0f) {
			float rain, cloud;
			weather_schedule(seed, t, &rain, &cloud);
			CHECK(rain >= 0.0f && rain <= 1.0f && cloud >= 0.0f && cloud <= 1.0f);
			CHECK(rain == 0.0f || cloud >= 0.5f);
			wet += rain > 0.0f;
			++total;
		}
	const float share = (float)wet / (float)total;
	CHECKF(share > 0.08f && share < 0.30f, "showers fall %.2f of the time", share);
}

static void modes(void)
{
	F3DSWeather sun, rain, a, b;
	weather_reset(&sun);
	weather_reset(&rain);
	weather_reset(&a);
	weather_reset(&b);
	run_weather(&sun, F3DS_WEATHER_SUN, 7u, 3000.0f);
	CHECK(sun.rain == 0.0f && sun.wet == 0.0f && sun.cloud == 0.0f);
	run_weather(&rain, F3DS_WEATHER_RAIN, 7u, 120.0f);
	CHECK(rain.rain > 0.7f && rain.wet > 0.95f && rain.cloud > 0.9f);
	/* The ground dries slowly once the sky clears. */
	run_weather(&rain, F3DS_WEATHER_SUN, 7u, 30.0f);
	CHECK(rain.rain < 0.05f && rain.wet > 0.6f);
	run_weather(&rain, F3DS_WEATHER_SUN, 7u, 400.0f);
	CHECK(rain.wet < 0.02f);
	/* Automatic: the same seed gives the same weather, and it does rain. */
	float top = 0.0f, topWet = 0.0f;
	for (int i = 0; i < 20000; ++i) {
		weather_update(&a, F3DS_WEATHER_AUTO, 5u, 0.1f);
		weather_update(&b, F3DS_WEATHER_AUTO, 5u, 0.1f);
		CHECK(a.rain == b.rain && a.wet == b.wet);
		top = fmaxf(top, a.rain);
		topWet = fmaxf(topWet, a.wet);
	}
	CHECK(top > 0.3f && topWet > 0.3f);
	/* Rubbish in, nothing out of range. */
	weather_update(&a, 99, 1u, NAN);
	weather_update(&a, F3DS_WEATHER_AUTO, 1u, -4.0f);
	CHECK(isfinite(a.rain) && isfinite(a.wet) && isfinite(a.clock));
}

static void fog(void)
{
	/* The schedule: none at the start, banks of mist now and then, in range. */
	int foggy = 0, total = 0;
	for (uint32_t seed = 1; seed < 20; ++seed) {
		CHECK(weather_fog_schedule(seed, 5.0f) == 0.0f);
		for (float t = 0.0f; t < 200.0f * F3DS_WEATHER_SLOT; t += 7.0f) {
			const float f = weather_fog_schedule(seed, t);
			CHECK(f >= 0.0f && f <= 1.0f);
			foggy += f > 0.0f;
			++total;
		}
	}
	const float share = (float)foggy / (float)total;
	CHECKF(share > 0.06f && share < 0.30f, "fog %.2f of the time", share);
	/* The fog mode thickens it slowly, the visibility shrinks, no rain falls. */
	F3DSWeather w;
	weather_reset(&w);
	CHECK(weather_visibility(&w) == 1.0f);
	run_weather(&w, F3DS_WEATHER_FOG, 3u, 30.0f);
	const float early = w.fog;
	run_weather(&w, F3DS_WEATHER_FOG, 3u, 200.0f);
	CHECK(early > 0.0f && early < w.fog && w.fog > 0.8f && w.rain == 0.0f);
	CHECK(weather_visibility(&w) < 0.45f && weather_visibility(&w) >= 0.1f);
	CHECK(w.wet > 0.1f && w.wet < 0.5f);   /* damp, not soaked */
	/* Clear again: the mist lifts and the ground dries. */
	run_weather(&w, F3DS_WEATHER_SUN, 3u, 120.0f);
	CHECK(w.fog < 0.1f);
	run_weather(&w, F3DS_WEATHER_SUN, 3u, 600.0f);
	CHECK(w.fog == 0.0f && w.wet < 0.02f);
	/* Heavy rain also shortens what one sees, less than fog. */
	F3DSWeather r;
	weather_reset(&r);
	run_weather(&r, F3DS_WEATHER_RAIN, 3u, 200.0f);
	CHECK(weather_visibility(&r) < 1.0f && weather_visibility(&r) > weather_visibility(&w) - 1.0f);
	/* Rain varies: gusts, never beyond range. */
	float lo = 2.0f, hi = -1.0f;
	for (int i = 0; i < 6000; ++i) {
		weather_update(&r, F3DS_WEATHER_RAIN, 3u, 0.1f);
		lo = fminf(lo, r.rain);
		hi = fmaxf(hi, r.rain);
		CHECK(r.rain >= 0.0f && r.rain <= 1.0f && r.fog >= 0.0f && r.fog <= 1.0f);
	}
	CHECKF(hi - lo > 0.05f, "rain %.2f..%.2f does not vary", lo, hi);
	/* Automatic mode: fog appears with a seed, identically twice. */
	F3DSWeather a, b;
	weather_reset(&a);
	weather_reset(&b);
	float top = 0.0f;
	for (int i = 0; i < 30000; ++i) {
		weather_update(&a, F3DS_WEATHER_AUTO, 5u, 0.1f);
		weather_update(&b, F3DS_WEATHER_AUTO, 5u, 0.1f);
		CHECK(a.fog == b.fog);
		top = fmaxf(top, a.fog);
	}
	CHECK(top > 0.15f);
}

static float flat(const void *ctx, float x, float z) { (void)ctx; (void)x; (void)z; return 0.0f; }
static F3DSSurface surf(const void *ctx, float x, float z)
{
	(void)x; (void)z;
	return *(const F3DSSurface *)ctx;
}

static float stop_distance(F3DSSurface surface, float wet)
{
	F3DSVehicleDef def;
	F3DSVehicleState car;
	catalog_def(0, &def);
	memset(&car, 0, sizeof(car));
	car.visualModelId = 0;
	vehicle_state_reset(&car, &def, fvec3(0, 0, 0), 0.0f);
	F3DSGround g = { .ctx = &surface, .height = flat, .surface = surf, .wet = wet };
	physics_place(&def, &car, &g, fvec3(0, 0, 0), 0.0f);
	physics_set_speed(&def, &car, 30.0f);
	F3DSInputState in;
	memset(&in, 0, sizeof(in));
	in.absEnabled = in.tcsEnabled = 1;
	in.brake = 1.0f;
	def.manualTransmission = 1;
	for (int i = 0; i < 60 * 40 && car.speed > 0.3f; ++i) {
		physics_step(&def, &car, &in, &g, DT);
		in.gearUp = in.gearDown = 0;
	}
	return car.pos.z;
}

static void grip(void)
{
	for (int s = 0; s < F3DS_SURFACE_COUNT; ++s) {
		CHECK(surface_wet_grip((F3DSSurface)s, 0.0f) == 1.0f);
		CHECK(surface_wet_grip((F3DSSurface)s, 1.0f) <= 1.0f);
		CHECK(surface_wet_grip((F3DSSurface)s, 1.0f) >= 0.5f);
		CHECK(surface_wet_grip((F3DSSurface)s, 0.5f) >= surface_wet_grip((F3DSSurface)s, 1.0f));
	}
	CHECK(surface_wet_grip(F3DS_SURFACE_ASPHALT, 1.0f) < 0.7f);
	const float dry = stop_distance(F3DS_SURFACE_ASPHALT, 0.0f);
	const float soaked = stop_distance(F3DS_SURFACE_ASPHALT, 1.0f);
	printf("  108-0 km/h: dry %.1f m, soaked %.1f m\n", dry, soaked);
	CHECKF(soaked > dry * 1.25f && soaked < dry * 2.2f, "dry %f wet %f", dry, soaked);
	/* Gravel drains: it loses little. */
	const float g0 = stop_distance(F3DS_SURFACE_GRAVEL, 0.0f);
	const float g1 = stop_distance(F3DS_SURFACE_GRAVEL, 1.0f);
	CHECKF(g1 >= g0 && g1 < g0 * 1.25f, "gravel %f %f", g0, g1);
}

static void sky(void)
{
	F3DSDaylight clear, grey;
	for (float hour = 0.0f; hour < 24.0f; hour += 1.5f) {
		daylight_compute(hour, &clear);
		grey = clear;
		daylight_weather(&grey, 0.0f, 0.0f);
		CHECK(!memcmp(&clear, &grey, sizeof(clear)));
		daylight_weather(&grey, 1.0f, 1.0f);
		CHECK(grey.sunColor[0] < clear.sunColor[0] * 0.5f + 1e-6f);
		CHECK(grey.shadow <= clear.shadow * 0.2f + 1e-6f);
		for (int i = 0; i < 3; ++i)
			CHECK(grey.zenith[i] >= 0.0f && grey.zenith[i] <= 1.0f && grey.horizon[i] >= 0.0f &&
				grey.horizon[i] <= 1.0f && grey.env[i] >= 0.0f && grey.env[i] <= 1.0f);
		/* Greyer: the colours come closer together. */
		const float spread0 = fabsf(clear.zenith[2] - clear.zenith[0]);
		const float spread1 = fabsf(grey.zenith[2] - grey.zenith[0]);
		CHECK(spread1 <= spread0 + 1e-6f);
	}
}

static void streaks(void)
{
	static F3DSVertex room[F3DS_RAIN_DROPS * 6 + 6];
	F3DSBuilder b;
	uint32_t prev = 0;
	for (int step = 0; step <= 4; ++step) {
		mb_init(&b, room, sizeof(room) / sizeof(room[0]));
		const F3DSRange r = effects_mesh_rain(&b, fvec3(12.5f, 3.0f, -480.0f), fvec3(1, 0, 0), 4.2f,
			step / 4.0f);
		CHECK(r.count % 6 == 0 && r.count >= prev && r.count <= F3DS_RAIN_DROPS * 6);
		for (uint32_t i = 0; i < r.count; ++i) {
			const F3DSVertex *v = &room[r.start + i];
			/* Every drop stays inside the box around the eye. */
			CHECK(fabsf(v->x) < 11.0f && fabsf(v->z) < 11.0f && v->y > -4.0f && v->y < 6.0f);
		}
		prev = r.count;
	}
	CHECK(prev == F3DS_RAIN_DROPS * 6);
	mb_init(&b, room, 5); /* too small for one quad: nothing, no overrun */
	CHECK(effects_mesh_rain(&b, fvec3(0, 0, 0), fvec3(1, 0, 0), 0.0f, 1.0f).count == 0);
}

void test_weather(void)
{
	schedule();
	modes();
	fog();
	grip();
	sky();
	streaks();
}

/* ------------------------------------------------------------ camera -- */
#include "camera.h"

static void feel(void)
{
	F3DSVehicleDef def;
	F3DSVehicleState car;
	catalog_def(0, &def);
	memset(&car, 0, sizeof(car));
	vehicle_state_reset(&car, &def, fvec3(0, 0, 0), 0.0f);
	F3DSCamera cam;
	camera_init(&cam);
	const F3DSCarVisual *vis = catalog_visual(0);
	F3DSInputState in;
	memset(&in, 0, sizeof(in));
	float fovStill = 0.0f, fovFast = 0.0f, still = 0.0f, shaken = 0.0f, landing = 0.0f;
	for (int mode = 0; mode < 2; ++mode) {
		cam.mode = (F3DSCameraMode)mode;
		for (int k = 0; k < 3; ++k) {
			car.speed = k == 0 ? 0.0f : 55.0f;
			car.airborne = false;
			for (int i = 0; i < 90; ++i) {
				car.pos = fvec3(0, 0, i * car.speed / 60.0f);
				camera_update(&cam, vis, car.pos, car.orient, car.speed, &in, DT);
				const FVec3 before = cam.eye;
				camera_feel(&cam, &car, 1.0f, DT);
				const float moved = fvec3_len(fvec3_sub(cam.eye, before));
				CHECK(isfinite(moved) && isfinite(cam.fov) && isfinite(cam.up.y));
				if (i > 60) {
					if (k == 0) { still = fmaxf(still, moved); fovStill = cam.fov; }
					else { shaken = fmaxf(shaken, moved); fovFast = cam.fov; }
				}
			}
			/* A landing kicks the view. */
			if (k == 2) {
				car.airborne = true;
				car.airTime = 1.0f;
				camera_update(&cam, vis, car.pos, car.orient, car.speed, &in, DT);
				camera_feel(&cam, &car, 1.0f, DT);
				car.airborne = false;
				camera_update(&cam, vis, car.pos, car.orient, car.speed, &in, DT);
				camera_feel(&cam, &car, 1.0f, DT);
				landing = cam.kick;
			}
		}
	}
	CHECKF(fovFast > fovStill + 0.04f && fovFast < 1.6f && fovStill < F3DS_FOV_BASE + 0.01f,
		"fov %f -> %f", fovStill, fovFast);
	CHECKF(shaken >= still, "rolling %f still %f", shaken, still);
	CHECKF(landing > 0.1f, "landing kick %f", landing);
	/* Strength 0 leaves the view as it is. */
	camera_update(&cam, vis, car.pos, car.orient, car.speed, &in, DT);
	const FVec3 base = cam.eye;
	for (int i = 0; i < 30; ++i)
		camera_feel(&cam, &car, 0.0f, DT);
	CHECK(fvec3_len(fvec3_sub(cam.eye, base)) < 1e-4f);
	camera_feel(&cam, NULL, 1.0f, DT);
	CHECK(cam.fov == F3DS_FOV_BASE);
}

static void profiles(void)
{
	F3DSSettings s;
	settings_defaults(&s);
	settings_apply_profile(&s, F3DS_PROFILE_QUALITY);
	CHECK(settings_valid(&s) && settings_profile(&s) == F3DS_PROFILE_QUALITY);
	const int qView = s.viewDistance;
	settings_apply_profile(&s, F3DS_PROFILE_PERFORMANCE);
	CHECK(settings_valid(&s) && settings_profile(&s) == F3DS_PROFILE_PERFORMANCE);
	CHECK(s.viewDistance < qView && !s.shadows);
	settings_apply_profile(&s, F3DS_PROFILE_MAXIMUM);
	CHECK(settings_valid(&s) && settings_profile(&s) == F3DS_PROFILE_MAXIMUM);
	CHECK(s.viewDistance > qView && s.antiAlias == F3DS_AA_X4 && s.clouds == 2 && s.dynamicLight == 2 &&
		s.textureSharpness == F3DS_TEXSHARP_COUNT - 1);
	s.lodNear -= 10;
	CHECK(settings_profile(&s) == F3DS_PROFILE_CUSTOM);
	settings_apply_profile(&s, 7); /* unknown: nothing changes */
	CHECK(settings_profile(&s) == F3DS_PROFILE_CUSTOM);
	CHECK(settings_camera_strength(&s) > 0.0f);
	s.cameraEffects = 0;
	CHECK(settings_camera_strength(&s) == 0.0f);
}

void test_camera_feel(void)
{
	feel();
	profiles();
}
