#include "test.h"
#include <math.h>
#include <string.h>
#include "season.h"
#include "weather.h"
#include "settings.h"
#include "events.h"
#include "daylight.h"
#include "effects.h"
#include "meshbuild.h"

static float diff3(const float a[3], const float b[3])
{
	return fmaxf(fabsf(a[0] - b[0]), fmaxf(fabsf(a[1] - b[1]), fabsf(a[2] - b[2])));
}

void test_season(void)
{
	F3DSSeasonLook n;
	season_neutral(&n);
	CHECK(n.stage == -1 && !season_active(&n));
	CHECK(season_slick(&n, 0.4f) == 0.4f);
	F3DSSeasonLook zero;
	memset(&zero, 0, sizeof(zero));
	CHECK(!season_active(&zero));
	CHECK(season_slick(&zero, 0.3f) == 0.3f);

	/* The whole year: values stay sane and move smoothly, day after day. */
	F3DSSeasonLook prev;
	season_look(0, 0.0f, &prev);
	float biggest = 0.0f;
	bool sawSnow = false, sawAutumn = false;
	for (int day = 0; day < 4 * CALENDAR_SEASON_DAYS; ++day) {
		const float clock = ((float)day + 0.5f) * F3DS_DAY_SECONDS;
		F3DSSeasonLook l;
		season_look(calendar_season(day), calendar_season_progress(clock), &l);
		CHECK(season_active(&l));
		CHECK(l.stage >= 0 && l.stage < SEASON_STAGES);
		CHECK(l.snow >= 0.0f && l.snow <= 1.0f && l.grip >= 0.0f && l.grip <= 0.9f);
		CHECK(l.cold >= 0.0f && l.cold <= 1.0f);
		CHECK(l.showerK > 0.0f && l.strengthK > 0.0f && l.fogK > 0.0f);
		for (int i = 0; i < 3; ++i) {
			CHECK(isfinite(l.foliage[i]) && l.foliage[i] > 0.0f && l.foliage[i] < 3.0f);
			CHECK(l.ground[i] > 0.0f && l.ground[i] < 3.5f && l.roof[i] > 0.0f && l.roof[i] < 3.0f);
		}
		biggest = fmaxf(biggest, fmaxf(diff3(l.ground, prev.ground), fmaxf(diff3(l.foliage, prev.foliage), fabsf(l.snow - prev.snow))));
		sawSnow |= l.snow > 0.95f && l.snowfall;
		sawAutumn |= l.foliage[0] > 1.8f && l.foliage[1] < 0.8f;
		prev = l;
	}
	CHECKF(biggest < 0.6f, "%f", biggest); /* no jump from one day to the next */
	CHECK(sawSnow && sawAutumn);

	/* The seasons have their character. */
	F3DSSeasonLook sp, su, au, wi;
	season_look(0, 0.5f, &sp);
	season_look(1, 0.5f, &su);
	season_look(2, 0.5f, &au);
	season_look(3, 0.5f, &wi);
	CHECK(su.snow == 0.0f && su.grip == 0.0f && !su.snowfall);
	CHECK(sp.snow == 0.0f && au.snow == 0.0f);
	CHECK(wi.snow > 0.99f && wi.snowfall && wi.grip > 0.7f);
	CHECK(wi.ground[2] > 2.0f && su.ground[2] < 1.2f); /* white ground in winter */
	CHECK(au.foliage[0] > au.foliage[1] * 2.0f); /* russet leaves */
	/* Leaves: on in summer, gone in deep winter, back before spring; the cherry trees flower in spring. */
	CHECK(su.leafless == 0.0f && wi.leafless > 0.95f && sp.leafless == 0.0f);
	CHECK(su.blossom == 0.0f && wi.blossom == 0.0f && sp.blossom > 0.5f);
	{
		F3DSSeasonLook day0, endWinter;
		season_look(0, 0.0f, &day0);
		CHECK(day0.leafless == 0.0f && day0.snow == 0.0f); /* a new year starts green and bare of snow */
		season_look(3, 0.99f, &endWinter);
		CHECK(endWinter.leafless < 0.1f);
		float last = 0.0f;
		for (int d = 0; d < 4 * CALENDAR_SEASON_DAYS; ++d) {
			F3DSSeasonLook l;
			season_look(calendar_season(d), calendar_season_progress(((float)d + 0.5f) * F3DS_DAY_SECONDS), &l);
			CHECK(l.leafless >= 0.0f && l.leafless <= 1.0f && l.blossom >= 0.0f && l.blossom <= 1.0f);
			CHECK(fabsf(l.leafless - last) < 0.45f);
			last = l.leafless;
		}
	}
	CHECK(sp.foliage[1] > sp.foliage[0]);        /* fresh green */
	CHECK(wi.roof[0] > 1.5f && su.roof[0] == 1.0f);
	CHECK(wi.sun[2] > wi.sun[0] && su.sun[0] > su.sun[2]); /* cold winter light, warm summer light */
	CHECK(au.fogK > su.fogK && su.showerK < au.showerK);

	/* The slippery ground: wet and snow add up, never beyond 1. */
	CHECK(season_slick(&wi, 0.0f) > 0.7f && season_slick(&wi, 1.0f) == 1.0f);
	CHECK(season_slick(&su, 0.0f) == 0.0f);
	for (float w = 0.0f; w <= 1.0f; w += 0.1f)
		CHECK(season_slick(&wi, w) >= w && season_slick(&wi, w) <= 1.0f);

	/* Stages: several per season, ordered along the year, baked look matches the continuous one. */
	CHECK(season_stage(0, 0.0f) == 0 && season_stage(0, 0.99f) == SEASON_STAGES_PER_SEASON - 1 && season_stage(1, 0.0f) == SEASON_STAGES_PER_SEASON && season_stage(3, 0.99f) == SEASON_STAGES - 1);
	for (int st = 0; st < SEASON_STAGES; ++st) {
		F3DSSeasonLook l;
		season_look_stage(st, &l);
		CHECK(l.stage == st && season_active(&l));
	}
	F3DSSeasonLook bad;
	season_look_stage(-1, &bad);
	CHECK(!season_active(&bad));
	season_look_stage(99, &bad);
	CHECK(!season_active(&bad));

	/* The sky follows: winter sun is weaker and bluer than the summer one at the same hour. */
	F3DSDaylight dw, ds, plain;
	daylight_compute(14.0f, &plain);
	dw = ds = plain;
	season_apply_daylight(&wi, &dw);
	season_apply_daylight(&su, &ds);
	CHECK(dw.sunColor[2] / dw.sunColor[0] > ds.sunColor[2] / ds.sunColor[0]);
	season_apply_daylight(&n, &plain);
	daylight_compute(14.0f, &ds);
	CHECK(memcmp(&plain, &ds, sizeof(plain)) == 0); /* neutral changes nothing */
	for (int i = 0; i < 3; ++i)
		CHECK(dw.zenith[i] >= 0.0f && dw.zenith[i] <= 1.0f && dw.horizon[i] >= 0.0f && dw.horizon[i] <= 1.0f);

	/* The climate of the weather: same seed, other season, other skies. */
	for (uint32_t seed = 1; seed < 12; ++seed)
		for (float t = 0.0f; t < 60.0f * F3DS_WEATHER_SLOT; t += 13.0f) {
			float r0, c0, r1, c1;
			weather_schedule(seed, t, &r0, &c0);
			weather_schedule_climate(seed, t, 1.0f, 1.0f, &r1, &c1);
			CHECK(r0 == r1 && c0 == c1);
			CHECK(weather_fog_schedule(seed, t) == weather_fog_schedule_climate(seed, t, 1.0f));
		}
	int showersSummer = 0, showersAutumn = 0, fogSummer = 0, fogAutumn = 0;
	float hardest = 0.0f;
	for (uint32_t seed = 1; seed < 20; ++seed)
		for (float t = 0.0f; t < 200.0f * F3DS_WEATHER_SLOT; t += 7.0f) {
			float r, c;
			weather_schedule_climate(seed, t, su.showerK, su.strengthK, &r, &c);
			showersSummer += r > 0.0f;
			hardest = fmaxf(hardest, r);
			CHECK(r >= 0.0f && r <= 1.0f && c >= 0.0f && c <= 1.0f);
			weather_schedule_climate(seed, t, au.showerK, au.strengthK, &r, &c);
			showersAutumn += r > 0.0f;
			fogSummer += weather_fog_schedule_climate(seed, t, su.fogK) > 0.0f;
			fogAutumn += weather_fog_schedule_climate(seed, t, au.fogK) > 0.0f;
		}
	CHECK(showersAutumn > showersSummer * 2);
	CHECK(fogAutumn > fogSummer * 2);
	CHECK(hardest > 0.9f); /* summer storms hit hard */

	F3DSWeather w;
	weather_reset(&w);
	CHECK(w.showerK == 1.0f && w.fogK == 1.0f && w.cloudBase == 0.0f);
	weather_set_climate(&w, NAN, 99.0f, -4.0f, 7.0f);
	CHECK(w.showerK == 1.0f && w.strengthK <= 1.6f && w.fogK >= 0.0f && w.cloudBase <= 0.4f);
	weather_set_climate(&w, au.showerK, au.strengthK, au.fogK, au.cloudBase);
	for (int i = 0; i < 4000; ++i)
		weather_update(&w, F3DS_WEATHER_AUTO, 7u, 0.1f);
	CHECK(w.cloud >= 0.0f && w.cloud <= 1.0f && w.rain >= 0.0f && w.rain <= 1.0f);

	/* Falling snow: flakes in the same box of air, white. */
	F3DSVertex buf[6 * F3DS_RAIN_DROPS + 64];
	F3DSBuilder b;
	mb_init(&b, buf, (uint32_t)(sizeof(buf) / sizeof(buf[0])));
	const F3DSRange flakes = effects_mesh_snow(&b, fvec3(3.0f, 2.0f, -9.0f), fvec3(1, 0, 0), 5.0f, 1.0f);
	CHECK(flakes.count > 60 && flakes.count % 6 == 0);
	for (uint32_t i = flakes.start; i < flakes.start + flakes.count; ++i)
		CHECK(isfinite(buf[i].x) && isfinite(buf[i].y) && isfinite(buf[i].z));
	mb_init(&b, buf, (uint32_t)(sizeof(buf) / sizeof(buf[0])));
	CHECK(effects_mesh_snow(&b, fvec3(0, 0, 0), fvec3(1, 0, 0), 0.0f, 0.0f).count == 0);
}
