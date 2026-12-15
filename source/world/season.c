#include "season.h"
#include <string.h>

typedef struct {
	float foliage[3], roof[3], ground[3], sun[3], ambient[3], zenith[3], horizon[3];
	float snow, cold, shower, strength, fog, cloud;
} Key;

/* Spring, summer, autumn, winter: the look in the middle of each season. */
static const Key KEYS[4] = {
	{ { 0.95f, 1.12f, 0.92f }, { 1.0f, 1.0f, 1.0f }, { 0.97f, 1.08f, 0.95f }, { 1.0f, 1.0f, 1.0f },
	  { 1.0f, 1.0f, 1.02f }, { 1.0f, 1.0f, 1.02f }, { 1.0f, 1.0f, 1.0f },
	  0.0f, 0.15f, 1.25f, 0.95f, 1.0f, 0.04f },
	{ { 1.0f, 1.0f, 0.93f }, { 1.0f, 1.0f, 1.0f }, { 1.06f, 1.02f, 0.88f }, { 1.05f, 1.0f, 0.93f },
	  { 1.0f, 1.0f, 0.97f }, { 0.90f, 0.96f, 1.12f }, { 0.96f, 0.98f, 1.06f },
	  0.0f, 0.0f, 0.55f, 1.25f, 0.35f, 0.0f },
	{ { 2.30f, 0.62f, 0.30f }, { 1.0f, 0.97f, 0.94f }, { 1.25f, 0.95f, 0.68f }, { 1.10f, 0.93f, 0.78f },
	  { 1.08f, 0.97f, 0.88f }, { 1.02f, 0.96f, 0.92f }, { 1.12f, 0.96f, 0.84f },
	  0.0f, 0.30f, 1.45f, 1.0f, 1.7f, 0.12f },
	{ { 1.25f, 1.35f, 1.42f }, { 1.9f, 1.95f, 2.1f }, { 2.4f, 2.5f, 2.8f }, { 0.90f, 0.96f, 1.10f },
	  { 1.12f, 1.14f, 1.22f }, { 1.08f, 1.08f, 1.14f }, { 1.06f, 1.06f, 1.10f },
	  1.0f, 1.0f, 1.10f, 0.80f, 1.3f, 0.12f }
};

void season_neutral(F3DSSeasonLook *o)
{
	memset(o, 0, sizeof(*o));
	o->stage = -1;
	for (int i = 0; i < 3; ++i)
		o->foliage[i] = o->roof[i] = o->ground[i] = o->sun[i] = o->ambient[i] = o->zenith[i] = o->horizon[i] = 1.0f;
	o->showerK = o->strengthK = o->fogK = 1.0f;
}

static float year_position(int season, float progress)
{
	const int s = ((season % 4) + 4) % 4;
	return (float)s + clampf(progress, 0.0f, 0.9999f);
}

static void look_at(float pos, F3DSSeasonLook *o)
{
	season_neutral(o);
	float u = pos - 0.5f;
	if (u < 0.0f)
		u += 4.0f;
	const int i = (int)u % 4, j = (i + 1) % 4;
	const float f = smoothstepf(u - floorf(u));
	const Key *a = &KEYS[i], *b = &KEYS[j];
	for (int k = 0; k < 3; ++k) {
		o->foliage[k] = lerpf(a->foliage[k], b->foliage[k], f);
		o->roof[k] = lerpf(a->roof[k], b->roof[k], f);
		o->sun[k] = lerpf(a->sun[k], b->sun[k], f);
		o->ambient[k] = lerpf(a->ambient[k], b->ambient[k], f);
		o->zenith[k] = lerpf(a->zenith[k], b->zenith[k], f);
		o->horizon[k] = lerpf(a->horizon[k], b->horizon[k], f);
	}
	/* Snow settles at the turn of autumn and melts before spring: a new year starts bare. */
	o->snow = smoothstepf((pos - 2.75f) / 0.40f) * (1.0f - smoothstepf((pos - 3.60f) / 0.39f));
	/* Leaves fall from autumn to winter and come back before spring; the cherry trees flower early. */
	o->leafless = smoothstepf((pos - 2.6f) / 0.55f) * (1.0f - smoothstepf((pos - 3.7f) / 0.3f));
	{
		const float p2 = pos >= 3.7f ? pos - 4.0f : pos;
		o->blossom = p2 < 1.0f ? smoothstepf((p2 + 0.3f) / 0.3f) * (1.0f - smoothstepf((p2 - 0.5f) / 0.4f)) : 0.0f;
	}
	/* The ground and the roofs turn white with the snow cover, not with the keyframe mix. */
	for (int k = 0; k < 3; ++k) {
		const int ia = i == 3 ? 0 : i, ib = j == 3 ? 0 : j;
		const float plain = lerpf(KEYS[ia].ground[k], KEYS[ib].ground[k], f);
		o->ground[k] = lerpf(plain, KEYS[3].ground[k], o->snow);
		o->roof[k] = lerpf(1.0f, KEYS[3].roof[k], o->snow);
	}
	o->cold = lerpf(a->cold, b->cold, f);
	o->grip = 0.85f * o->snow;
	o->showerK = lerpf(a->shower, b->shower, f);
	o->strengthK = lerpf(a->strength, b->strength, f);
	o->fogK = lerpf(a->fog, b->fog, f);
	o->cloudBase = lerpf(a->cloud, b->cloud, f);
	o->snowfall = o->snow > 0.35f && o->cold > 0.5f;
}

void season_look(int season, float progress, F3DSSeasonLook *o)
{
	const float pos = year_position(season, progress);
	look_at(pos, o);
	o->stage = season_stage(season, progress);
}

int season_stage(int season, float progress)
{
	const float pos = year_position(season, progress);
	int st = (int)(pos * SEASON_STAGES_PER_SEASON);
	return st < 0 ? 0 : st >= SEASON_STAGES ? SEASON_STAGES - 1 : st;
}

void season_look_stage(int stage, F3DSSeasonLook *o)
{
	if (stage < 0 || stage >= SEASON_STAGES) {
		season_neutral(o);
		return;
	}
	look_at(((float)stage + 0.5f) / (float)SEASON_STAGES_PER_SEASON, o);
	o->stage = stage;
}

bool season_active(const F3DSSeasonLook *l)
{
	return l && l->stage >= 0 && l->sun[0] > 0.0f && l->ambient[0] > 0.0f && l->zenith[0] > 0.0f &&
		l->horizon[0] > 0.0f && l->ground[0] > 0.0f;
}

void season_apply_daylight(const F3DSSeasonLook *l, F3DSDaylight *d)
{
	if (!season_active(l))
		return;
	for (int i = 0; i < 3; ++i) {
		d->sunColor[i] *= l->sun[i];
		d->glow[i] *= l->sun[i];
		d->ambient[i] *= l->ambient[i];
		d->zenith[i] = clampf(d->zenith[i] * l->zenith[i], 0.0f, 1.0f);
		d->horizon[i] = clampf(d->horizon[i] * l->horizon[i], 0.0f, 1.0f);
	}
}

float season_slick(const F3DSSeasonLook *l, float wet)
{
	wet = clampf(wet, 0.0f, 1.0f);
	if (!season_active(l))
		return wet;
	return wet + (1.0f - wet) * clampf(l->grip, 0.0f, 1.0f);
}
