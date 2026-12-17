#include "test.h"
#include <math.h>
#include <stdint.h>
#include <string.h>
#include "synth.h"
#include "engines.h"

#define TEST_RATE 22050.0f
#define TEST_SAMPLES 4096

static const int s_cylinders[F3DS_ENGINE_COUNT] = {
	4, 4, 3, 6, 6, 8, 10, 12, 2, 0, 4, 2, 3, 16
};

static void render_voice(const F3DSSynthParams *p, int16_t *out)
{
	F3DSSynth s;
	synth_init(&s);
	synth_render(&s, p, out, TEST_SAMPLES, TEST_RATE);
}

static int differs(const int16_t *a, const int16_t *b)
{
	return memcmp(a, b, sizeof(int16_t) * TEST_SAMPLES) != 0;
}

void test_procedural_audio(void)
{
	static int16_t base[TEST_SAMPLES], changed[TEST_SAMPLES], reference[TEST_SAMPLES];
	for (int type = 0; type < F3DS_ENGINE_COUNT; ++type) {
		F3DSSynthParams p;
		memset(&p, 0, sizeof(p));
		p.active = true;
		p.engineType = type;
		p.cylinders = s_cylinders[type];
		p.rpm = 900.0f;
		p.idleRpm = 650.0f;
		p.maxRpm = 7600.0f;
		p.load = 0.78f;
		p.boost = 1.1f;
		p.displacementLitres = 3.0f;
		p.engineVolume = 1.0f;
		p.grounded = 1;
		p.surface = F3DS_SURFACE_ASPHALT;
		p.bank = NULL;

		render_voice(&p, base);
		CHECKF(memcmp(base, (int16_t[TEST_SAMPLES]){0}, sizeof(base)) != 0,
			"engine family %d rendered silence", type);
		if (type == F3DS_ENGINE_I4)
			memcpy(reference, base, sizeof(reference));
		else
			CHECKF(differs(reference, base), "engine family %d has no distinct signature", type);

		/* Every combustion family must react to every compatible engine part.
		 * EVs have no exhaust, intake valves, injectors or pistons to upgrade. */
		if (type != F3DS_ENGINE_ELECTRIC) {
			for (int part = 0; part < 5; ++part) {
				F3DSSynthParams q = p;
				int *levels[] = { &q.intake, &q.exhaust, &q.camshaft, &q.injectors, &q.pistons };
				*levels[part] = 5;
				render_voice(&q, changed);
				CHECKF(differs(base, changed), "engine %d ignores mechanical part %d", type, part);
			}
			/* Forced induction and the supercharger each alter the same voice. */
			for (int induction = F3DS_INDUCTION_TURBO;
			     induction <= F3DS_INDUCTION_SUPERCHARGER; ++induction) {
				F3DSSynthParams q = p;
				q.induction = induction;
				render_voice(&q, changed);
				CHECKF(differs(base, changed), "engine %d ignores induction %d", type, induction);
			}
		}

		/* Interior and exterior are two renderings of every engine family. */
		F3DSSynthParams cabin = p;
		cabin.cockpit = 1;
		render_voice(&cabin, changed);
		CHECKF(differs(base, changed), "engine %d has identical interior/exterior", type);
	}
	/* Mechanical ticking is barely present at idle and is not triggered
	 * once the engine reaches the upper half of its rev range. */
	{
		F3DSSynthParams p;
		F3DSSynth low, high;
		int16_t sample;
		memset(&p, 0, sizeof(p));
		p.active = true;
		p.engineType = F3DS_ENGINE_DIESEL;
		p.cylinders = 4;
		p.idleRpm = 650.0f;
		p.maxRpm = 7600.0f;
		p.load = 0.5f;
		p.displacementLitres = 2.0f;
		p.engineVolume = 1.0f;
		p.grounded = 1;
		p.surface = F3DS_SURFACE_ASPHALT;

		p.rpm = 700.0f;
		synth_init(&low);
		low.crank = 1.0f - p.rpm / (120.0f * TEST_RATE) * 0.5f;
		synth_render(&low, &p, &sample, 1, TEST_RATE);
		CHECKF(low.tick > 0.1f && low.knock > 0.8f,
			"low-rpm diesel lost its faint mechanical character");

		p.rpm = 6000.0f;
		synth_init(&high);
		high.crank = 1.0f - p.rpm / (120.0f * TEST_RATE) * 0.5f;
		synth_render(&high, &p, &sample, 1, TEST_RATE);
		CHECKF(high.tick == 0.0f && high.knock == 0.0f,
			"mechanical clatter is still triggered at high rpm");
	}

	/* The rev limiter may cut combustion, but it must never create exhaust
	 * pops while the driver is holding the throttle. */
	{
		F3DSSynthParams p;
		F3DSSynth s;
		static int16_t samples[22050];
		memset(&p, 0, sizeof(p));
		p.active = true;
		p.engineType = F3DS_ENGINE_V8;
		p.cylinders = 8;
		p.rpm = p.maxRpm = 7600.0f;
		p.idleRpm = 650.0f;
		p.load = 1.0f;
		p.speed = 25.0f;
		p.displacementLitres = 5.0f;
		p.engineVolume = 1.0f;
		p.grounded = 1;
		p.surface = F3DS_SURFACE_ASPHALT;
		synth_init(&s);
		synth_render(&s, &p, samples, 22050, TEST_RATE);
		CHECKF(s.pops == 0 && s.bangs == 0, "rev limiter generated exhaust pops under throttle");
		CHECKF(s.limiterCuts > 0, "rev limiter never cut the fuel");
	}

	/* Overrun pops are allowed after lifting off at speed, and a throttle
	 * re-application must cancel the remaining transient immediately. */
	{
		F3DSSynthParams p;
		F3DSSynth s;
		int16_t sample;
		memset(&p, 0, sizeof(p));
		p.active = true;
		p.engineType = F3DS_ENGINE_V8;
		p.cylinders = 8;
		p.rpm = 5600.0f;
		p.idleRpm = 650.0f;
		p.maxRpm = 7600.0f;
		p.load = 0.0f;
		p.speed = 25.0f;
		p.displacementLitres = 5.0f;
		p.engineVolume = 1.0f;
		p.grounded = 1;
		p.surface = F3DS_SURFACE_ASPHALT;
		synth_init(&s);
		/* Late combustions are random: one second of overrun makes some. */
		{
			static int16_t second[22050];
			synth_render(&s, &p, second, 22050, TEST_RATE);
		}
		CHECKF(s.pops > 0, "V8 produced no exhaust pops during sustained overrun");
		p.load = 0.85f;
		synth_render(&s, &p, &sample, 1, TEST_RATE);
		for (int k = 0; k < 4; ++k)
			CHECKF(s.popAmp[k] == 0.0f, "exhaust pop %d continued after throttle re-application", k);
	}

}
