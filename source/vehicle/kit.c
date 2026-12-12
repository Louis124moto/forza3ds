#include "kit.h"
#include <math.h>

#define K(n, p, br, sp, da, ri, ar, lk, sh, ef, ma, dn, dg) { n, p, br, sp, da, ri, ar, lk, sh, ef, ma, dn, dg }

static const F3DSKit s_brakes[] = {
	K("Origine", 0, 1.00f, 1, 1, 1, 1, 0, 1, 0, 1, 0, 0),
	K("Sport", 900, 1.25f, 1, 1, 1, 1, 0, 1, 0, 1, 0, 0),
	K("Course", 2600, 1.55f, 1, 1, 1, 1, 0, 1, 0, 1, 0, 0),
	K("Carbone", 6500, 1.90f, 1, 1, 1, 1, 0, 1, 0, 0.995f, 0, 0),
};
static const F3DSKit s_suspension[] = {
	K("Origine", 0, 1, 1.00f, 1.00f, 1.00f, 1.00f, 0, 1, 0, 1, 0, 0),
	K("Sport", 1400, 1, 1.30f, 1.30f, 0.92f, 1.20f, 0, 1, 0, 1, 0, 0),
	K("Course", 4200, 1, 1.70f, 1.70f, 0.85f, 1.45f, 0, 1, 0, 1, 0, 0),
	K("Rallye", 3000, 1, 0.90f, 1.10f, 1.25f, 0.90f, 0, 1, 0, 1, 0, 0),
};
static const F3DSKit s_transmission[] = {
	K("Origine", 0, 1, 1, 1, 1, 1, 0.00f, 1.00f, 0.000f, 1, 0, 0),
	K("Sport", 1200, 1, 1, 1, 1, 1, 0.15f, 0.85f, 0.005f, 1, 0, 0),
	K("Course", 3800, 1, 1, 1, 1, 1, 0.35f, 0.70f, 0.010f, 1, 0, 0),
};
static const F3DSKit s_weight[] = {
	K("Origine", 0, 1, 1, 1, 1, 1, 0, 1, 0, 1.00f, 0, 0),
	K("Allégée", 1800, 1, 1, 1, 1, 1, 0, 1, 0, 0.95f, 0, 0),
	K("Course", 5200, 1, 1, 1, 1, 1, 0, 1, 0, 0.90f, 0, 0),
	K("Extrême", 12000, 1, 1, 1, 1, 1, 0, 1, 0, 0.85f, 0, 0),
};
static const F3DSKit s_aero[] = {
	K("Origine", 0, 1, 1, 1, 1, 1, 0, 1, 0, 1, 0.00f, 0.000f),
	K("Splitter", 1100, 1, 1, 1, 1, 1, 0, 1, 0, 1, 0.35f, 0.010f),
	K("Aileron", 2400, 1, 1, 1, 1, 1, 0, 1, 0, 1, 0.80f, 0.030f),
	K("Complet", 6000, 1, 1, 1, 1, 1, 0, 1, 0, 1, 1.40f, 0.050f),
};

static const F3DSKit *const s_slot[KIT_COUNT] = { s_brakes, s_suspension, s_transmission, s_weight, s_aero };
static const int s_count[KIT_COUNT] = {
	(int)(sizeof(s_brakes) / sizeof(s_brakes[0])), (int)(sizeof(s_suspension) / sizeof(s_suspension[0])),
	(int)(sizeof(s_transmission) / sizeof(s_transmission[0])), (int)(sizeof(s_weight) / sizeof(s_weight[0])),
	(int)(sizeof(s_aero) / sizeof(s_aero[0])),
};

int kit_count(int slot) { return (unsigned)slot < KIT_COUNT ? s_count[slot] : 0; }

int kit_clamp(int slot, int index)
{
	const int n = kit_count(slot);
	return n <= 0 || index < 0 ? 0 : index >= n ? n - 1 : index;
}

const F3DSKit *kit_part(int slot, int index)
{
	if ((unsigned)slot >= KIT_COUNT)
		return NULL;
	return &s_slot[slot][kit_clamp(slot, index)];
}

const char *kit_slot_name(int slot)
{
	static const char *names[KIT_COUNT] = { "Freins", "Suspension", "Transmission", "Poids", "Aéro" };
	return (unsigned)slot < KIT_COUNT ? names[slot] : "?";
}

bool kit_change(F3DSVehicleDef *d, int slot, int from, int to)
{
	if (!d || (unsigned)slot >= KIT_COUNT)
		return false;
	const F3DSKit *a = kit_part(slot, from), *b = kit_part(slot, to);
	F3DSVehicleDef n = *d;
	n.brakeForce *= b->brake / a->brake;
	for (int i = 0; i < 2; ++i) {
		n.springRate[i] *= b->spring / a->spring;
		n.damperCompression[i] *= b->damper / a->damper;
		n.damperRebound[i] *= b->damper / a->damper;
		n.rideHeight[i] *= b->ride / a->ride;
		n.antiRoll[i] *= b->antiRoll / a->antiRoll;
	}
	n.diffFrontLock = clampf(n.diffFrontLock + b->lock - a->lock, 0.0f, 1.0f);
	n.diffCenterLock = clampf(n.diffCenterLock + b->lock - a->lock, 0.0f, 1.0f);
	n.diffRearLock = clampf(n.diffRearLock + b->lock - a->lock, 0.0f, 1.0f);
	n.shiftTime *= b->shift / a->shift;
	n.drivetrainEff = fminf(n.drivetrainEff + b->efficiency - a->efficiency, 1.0f);
	n.mass *= b->mass / a->mass;
	n.downforce = fmaxf(n.downforce + b->downforce - a->downforce, 0.0f);
	n.drag = fmaxf(n.drag + b->drag - a->drag, 0.0f);
	if (!vehicle_def_valid(&n))
		return false;
	*d = n;
	return true;
}

int kit_swap_cost(int slot, int from, int to)
{
	return kit_part(slot, to)->price - kit_part(slot, from)->price / 2;
}

uint32_t kit_pack(const int8_t *installed)
{
	uint32_t bits = 0;
	for (int s = 0; s < KIT_COUNT; ++s)
		bits |= (uint32_t)(kit_clamp(s, installed[s]) & 7) << (3 * s);
	return bits;
}

void kit_unpack(uint32_t bits, int8_t *installed)
{
	for (int s = 0; s < KIT_COUNT; ++s)
		installed[s] = (int8_t)kit_clamp(s, (int)(bits >> (3 * s) & 7u));
}

int vehicle_pi(const F3DSVehicleDef *d)
{
	const float mass = fmaxf(d->mass, 200.0f);
	const float power = vehicle_peak_power_kw(d) * 1000.0f;
	const float wkg = power / mass;
	const float grip = tire_surface_grip(d->tireType, F3DS_SURFACE_ASPHALT) * fmaxf(d->tireGrip, 0.05f);
	const float brake = d->brakeForce / mass;
	const float aero = d->downforce * 1600.0f / (mass * 9.81f);
	const float handling = 0.5f * (d->springRate[0] + d->springRate[1]) / mass / 60.0f;
	const float score = 0.46f * clampf(wkg / 500.0f, 0.0f, 1.2f) + 0.26f * clampf(grip / 1.7f, 0.0f, 1.2f) +
		0.12f * clampf(brake / 16.0f, 0.0f, 1.2f) + 0.10f * clampf(aero / 0.6f, 0.0f, 1.2f) +
		0.06f * clampf(handling / 1.5f, 0.0f, 1.2f);
	return (int)lroundf(clampf(100.0f + 899.0f * score, 100.0f, 999.0f));
}

const char *pi_class(int pi)
{
	return pi < 300 ? "E" : pi < 400 ? "D" : pi < 500 ? "C" : pi < 600 ? "B" : pi < 700 ? "A" : pi < 800 ? "S" : "X";
}

void kit_restore_hidden(F3DSVehicleDef *d, const int8_t *installed)
{
	for (int s = 0; s < KIT_COUNT; ++s) {
		const F3DSKit *k = kit_part(s, installed[s]);
		d->mass *= k->mass;
		d->downforce += k->downforce;
		d->drag += k->drag;
		d->shiftTime *= k->shift;
		d->drivetrainEff = fminf(d->drivetrainEff + k->efficiency, 1.0f);
		d->antiRoll[0] *= k->antiRoll;
		d->antiRoll[1] *= k->antiRoll;
	}
}
