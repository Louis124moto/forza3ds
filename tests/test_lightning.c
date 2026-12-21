/* Storm lightning: strikes only in heavy rain, a flash that fades, thunder
 * that arrives after the light by the distance of the strike. */
#include "test.h"
#include <math.h>
#include "daylight.h"
#include "lightning.h"

#define DT (1.0f / 60.0f)

void test_lightning(void)
{
	F3DSLightning l;
	lightning_reset(&l, 7u);
	/* Dry or drizzly: nothing, however long. */
	float peak = 0.0f;
	for (int i = 0; i < 60 * 300; ++i) {
		lightning_update(&l, 0.3f, true, DT);
		peak = fmaxf(peak, l.flash + lightning_thunder(&l));
	}
	CHECK(peak == 0.0f);
	/* Switched off in heavy rain: nothing either. */
	lightning_reset(&l, 7u);
	for (int i = 0; i < 60 * 300; ++i) {
		lightning_update(&l, 1.0f, false, DT);
		peak = fmaxf(peak, l.flash + lightning_thunder(&l));
	}
	CHECK(peak == 0.0f);

	/* A downpour: strikes come, each light before its thunder. */
	lightning_reset(&l, 7u);
	int strikes = 0;
	float flashAt = -1.0f, thunderAt = -1.0f, maxFlash = 0.0f, maxThunder = 0.0f, t = 0.0f;
	bool wasFlash = false, ordered = true;
	for (int i = 0; i < 60 * 600; ++i) {
		lightning_update(&l, 1.0f, true, DT);
		t += DT;
		CHECK(l.flash >= 0.0f && l.flash <= 1.0f);
		const float th = lightning_thunder(&l);
		CHECK(th >= 0.0f && th <= 1.0f);
		maxFlash = fmaxf(maxFlash, l.flash);
		maxThunder = fmaxf(maxThunder, th);
		if (l.flash > 0.0f && !wasFlash) {
			++strikes;
			flashAt = t;
			thunderAt = -1.0f;
		}
		wasFlash = l.flash > 0.0f;
		if (th > 0.0f && thunderAt < 0.0f) {
			thunderAt = t;
			/* Sound travels slower than light: the gap follows the distance. */
			const float gap = thunderAt - flashAt;
			if (fabsf(gap - l.distance / F3DS_SOUND_SPEED) > 0.5f)
				ordered = false;
		}
	}
	CHECKF(strikes >= 15 && strikes <= 70, "%d strikes in ten minutes", strikes);
	CHECK(maxFlash > 0.25f && maxThunder > 0.1f && ordered);

	/* The same seed gives the same storm. */
	F3DSLightning a, b;
	lightning_reset(&a, 3u);
	lightning_reset(&b, 3u);
	for (int i = 0; i < 60 * 120; ++i) {
		lightning_update(&a, 0.9f, true, DT);
		lightning_update(&b, 0.9f, true, DT);
		CHECK(a.flash == b.flash);
	}

	/* A flash brightens the sky and the ambient light, never past white. */
	F3DSDaylight d, e;
	daylight_compute(2.0f, &d);
	e = d;
	daylight_flash(&e, 1.0f);
	CHECK(e.horizon[2] > d.horizon[2] && e.ambient[0] > d.ambient[0]);
	for (int i = 0; i < 3; ++i)
		CHECK(e.zenith[i] <= 1.0f && e.horizon[i] <= 1.0f && e.ambient[i] <= 1.0f && e.env[i] <= 1.0f);
	e = d;
	daylight_flash(&e, 0.0f);
	CHECK(e.zenith[0] == d.zenith[0]);
}
