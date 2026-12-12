#include "parts.h"
#include "engines.h"
#include <math.h>
#include <stdlib.h>

/* One row per slot, in the order of the slot's own list. The macros fill
 * every field so no initializer is left implicit. */
#define LEVEL_PART(slot, name, lv) { name, slot, lv, 0, 0 }
#define IND_PART(name, ind) { name, F3DS_SLOT_INDUCTION, 0, ind, 0 }
#define AL_PART(name, al) { name, F3DS_SLOT_ANTILAG, 0, 0, al }

static const F3DSPart s_intake[] = {
	LEVEL_PART(F3DS_SLOT_INTAKE, "Origine", 0),
	LEVEL_PART(F3DS_SLOT_INTAKE, "Sport", 2),
	LEVEL_PART(F3DS_SLOT_INTAKE, "Course", 5),
};
static const F3DSPart s_exhaust[] = {
	LEVEL_PART(F3DS_SLOT_EXHAUST, "Origine", 0),
	LEVEL_PART(F3DS_SLOT_EXHAUST, "Sport", 2),
	LEVEL_PART(F3DS_SLOT_EXHAUST, "Course", 5),
};
static const F3DSPart s_camshaft[] = {
	LEVEL_PART(F3DS_SLOT_CAMSHAFT, "Origine", 0),
	LEVEL_PART(F3DS_SLOT_CAMSHAFT, "Sport", 2),
};
static const F3DSPart s_injectors[] = {
	LEVEL_PART(F3DS_SLOT_INJECTORS, "Origine", 0),
	LEVEL_PART(F3DS_SLOT_INJECTORS, "Sport", 2),
};
static const F3DSPart s_pistons[] = {
	LEVEL_PART(F3DS_SLOT_PISTONS, "Origine", 0),
	LEVEL_PART(F3DS_SLOT_PISTONS, "Forgés", 2),
};
static const F3DSPart s_induction[] = {
	IND_PART("Atmo", F3DS_INDUCTION_NONE),
	IND_PART("Turbo", F3DS_INDUCTION_TURBO),
	IND_PART("Bi-turbo", F3DS_INDUCTION_TWIN),
	IND_PART("Séquentiel", F3DS_INDUCTION_SEQUENTIAL),
	IND_PART("Compresseur", F3DS_INDUCTION_SUPERCHARGER),
};
static const F3DSPart s_antilag[] = {
	AL_PART("Non", 0),
	AL_PART("Oui", 1),
};

static const F3DSPart *const s_slot[F3DS_SLOT_COUNT] = {
	[F3DS_SLOT_INTAKE] = s_intake,
	[F3DS_SLOT_EXHAUST] = s_exhaust,
	[F3DS_SLOT_CAMSHAFT] = s_camshaft,
	[F3DS_SLOT_INJECTORS] = s_injectors,
	[F3DS_SLOT_PISTONS] = s_pistons,
	[F3DS_SLOT_INDUCTION] = s_induction,
	[F3DS_SLOT_ANTILAG] = s_antilag,
};
static const int s_count[F3DS_SLOT_COUNT] = {
	(int)(sizeof(s_intake) / sizeof(s_intake[0])),
	(int)(sizeof(s_exhaust) / sizeof(s_exhaust[0])),
	(int)(sizeof(s_camshaft) / sizeof(s_camshaft[0])),
	(int)(sizeof(s_injectors) / sizeof(s_injectors[0])),
	(int)(sizeof(s_pistons) / sizeof(s_pistons[0])),
	(int)(sizeof(s_induction) / sizeof(s_induction[0])),
	(int)(sizeof(s_antilag) / sizeof(s_antilag[0])),
};

int parts_count(int slot)
{
	return (unsigned)slot < F3DS_SLOT_COUNT ? s_count[slot] : 0;
}

const F3DSPart *parts_part(int slot, int index)
{
	if ((unsigned)slot >= F3DS_SLOT_COUNT || s_count[slot] <= 0)
		return NULL;
	const int i = parts_clamp(slot, index);
	return &s_slot[slot][i];
}

int parts_clamp(int slot, int index)
{
	const int n = parts_count(slot);
	if (n <= 0)
		return 0;
	return index < 0 ? 0 : index >= n ? n - 1 : index;
}

void parts_apply(F3DSVehicleDef *d, const int16_t *installed)
{
	if (!d || !installed)
		return;
	d->intakeLevel = parts_part(F3DS_SLOT_INTAKE, installed[F3DS_SLOT_INTAKE])->level;
	d->exhaustLevel = parts_part(F3DS_SLOT_EXHAUST, installed[F3DS_SLOT_EXHAUST])->level;
	d->camshaftLevel = parts_part(F3DS_SLOT_CAMSHAFT, installed[F3DS_SLOT_CAMSHAFT])->level;
	d->injectorLevel = parts_part(F3DS_SLOT_INJECTORS, installed[F3DS_SLOT_INJECTORS])->level;
	d->pistonLevel = parts_part(F3DS_SLOT_PISTONS, installed[F3DS_SLOT_PISTONS])->level;
	const F3DSPart *ind = parts_part(F3DS_SLOT_INDUCTION, installed[F3DS_SLOT_INDUCTION]);
	d->inductionType = engine_is_electric(d->engineType) ? F3DS_INDUCTION_NONE : ind->induction;
	/* Anti-lag only does anything with a turbo that can keep spinning. */
	const bool blown = d->inductionType == F3DS_INDUCTION_TURBO ||
		d->inductionType == F3DS_INDUCTION_TWIN || d->inductionType == F3DS_INDUCTION_SEQUENTIAL;
	d->antiLag = blown && parts_part(F3DS_SLOT_ANTILAG, installed[F3DS_SLOT_ANTILAG])->antiLag ? 1 : 0;
}

/* Index of the part of a slot whose level is closest to "level". */
static int nearest_level(int slot, int level)
{
	int best = 0;
	float bestDist = 1e30f;
	for (int i = 0; i < parts_count(slot); ++i) {
		const float dist = fabsf((float)(parts_part(slot, i)->level - level));
		if (dist < bestDist) {
			bestDist = dist;
			best = i;
		}
	}
	return best;
}

void parts_from_def(const F3DSVehicleDef *d, int16_t *installed)
{
	if (!d || !installed)
		return;
	installed[F3DS_SLOT_INTAKE] = (int16_t)nearest_level(F3DS_SLOT_INTAKE, d->intakeLevel);
	installed[F3DS_SLOT_EXHAUST] = (int16_t)nearest_level(F3DS_SLOT_EXHAUST, d->exhaustLevel);
	installed[F3DS_SLOT_CAMSHAFT] = (int16_t)nearest_level(F3DS_SLOT_CAMSHAFT, d->camshaftLevel);
	installed[F3DS_SLOT_INJECTORS] = (int16_t)nearest_level(F3DS_SLOT_INJECTORS, d->injectorLevel);
	installed[F3DS_SLOT_PISTONS] = (int16_t)nearest_level(F3DS_SLOT_PISTONS, d->pistonLevel);
	int ind = 0;
	if (!engine_is_electric(d->engineType)) {
		float bestDist = 1e30f;
		for (int i = 0; i < parts_count(F3DS_SLOT_INDUCTION); ++i) {
			const F3DSPart *p = parts_part(F3DS_SLOT_INDUCTION, i);
			const float dist = p->induction == d->inductionType ? 0.0f : 100.0f + fabsf((float)i);
			if (dist < bestDist) {
				bestDist = dist;
				ind = i;
			}
		}
	}
	installed[F3DS_SLOT_INDUCTION] = (int16_t)ind;
	installed[F3DS_SLOT_ANTILAG] = (int16_t)(d->antiLag ? 1 : 0);
}
