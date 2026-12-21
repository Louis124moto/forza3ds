#include "lightning.h"
#include <math.h>

#define THUNDER_LENGTH 5.5f

static float roll(F3DSLightning *l)
{
	l->rng = l->rng * 1664525u + 1013904223u;
	return (float)(l->rng >> 8) * (1.0f / 16777216.0f);
}

static float next_wait(F3DSLightning *l, float rain)
{
	/* Harder rain, closer strikes: from about 40 s apart in a shower to 12 s in a downpour. */
	const float k = clampf((rain - F3DS_LIGHTNING_RAIN) / (1.0f - F3DS_LIGHTNING_RAIN), 0.0f, 1.0f);
	return (40.0f - 28.0f * k) * (0.6f + 0.8f * roll(l));
}

void lightning_reset(F3DSLightning *l, uint32_t seed)
{
	l->rng = seed * 2654435761u + 12345u;
	l->wait = 12.0f;
	l->flashClock = -1.0f;
	l->flash = 0.0f;
	l->thunderIn = -1.0f;
	l->thunderAge = -1.0f;
	l->thunderPower = 0.0f;
	l->distance = 0.0f;
}

/* A strike is a stuttering double flash: a hard one, then a softer one. */
static float flash_at(float t)
{
	if (t < 0.0f)
		return 0.0f;
	const float a = t < 0.05f ? t / 0.05f : expf(-(t - 0.05f) * 14.0f);
	const float t2 = t - 0.20f;
	const float b = t2 < 0.0f ? 0.0f : 0.7f * (t2 < 0.04f ? t2 / 0.04f : expf(-(t2 - 0.04f) * 9.0f));
	return clampf(fmaxf(a, b), 0.0f, 1.0f);
}

void lightning_update(F3DSLightning *l, float rain, bool enabled, float dt)
{
	if (!isfinite(dt) || dt <= 0.0f)
		return;
	dt = fminf(dt, 0.25f);
	const bool stormy = enabled && rain >= F3DS_LIGHTNING_RAIN;
	if (stormy) {
		l->wait -= dt;
		if (l->wait <= 0.0f) {
			/* Mostly far, sometimes right overhead. */
			const float u = roll(l);
			l->distance = 250.0f + 4200.0f * u * u;
			l->flashClock = 0.0f;
			l->thunderIn = l->distance / F3DS_SOUND_SPEED;
			l->thunderAge = -1.0f;
			l->thunderPower = clampf(1.15f - l->distance / 3500.0f, 0.2f, 1.0f);
			l->wait = next_wait(l, rain);
		}
	}
	if (l->flashClock >= 0.0f) {
		l->flashClock += dt;
		/* Far strikes light the sky less. */
		l->flash = flash_at(l->flashClock) * clampf(1.1f - l->distance / 5000.0f, 0.25f, 1.0f);
		if (l->flashClock > 1.2f) {
			l->flashClock = -1.0f;
			l->flash = 0.0f;
		}
	}
	if (l->thunderIn >= 0.0f) {
		l->thunderIn -= dt;
		if (l->thunderIn < 0.0f) {
			l->thunderIn = -1.0f;
			l->thunderAge = 0.0f;
		}
	}
	if (l->thunderAge >= 0.0f) {
		l->thunderAge += dt;
		if (l->thunderAge > THUNDER_LENGTH)
			l->thunderAge = -1.0f;
	}
}

float lightning_thunder(const F3DSLightning *l)
{
	if (l->thunderAge < 0.0f)
		return 0.0f;
	const float t = l->thunderAge;
	/* A crack, then a long rolling that dies away. */
	const float attack = clampf(t / 0.12f, 0.0f, 1.0f);
	const float roll = expf(-t * 0.75f) * (0.75f + 0.25f * sinf(t * 7.0f));
	return clampf(attack * roll * l->thunderPower, 0.0f, 1.0f);
}
