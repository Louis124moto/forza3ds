/* Procedural car sound, built as a small physical model.
 *
 *  - the crankshaft turns; every cylinder fires at its own crank angle and
 *    blows a pressure pulse into its exhaust bank, another one is drawn from
 *    the intake;
 *  - the pulses travel along pipes made of delay lines: the primaries of each
 *    bank, the collector and the main pipe, with the reflection at the open
 *    end, the heat and the muffler that take the highs away;
 *  - the block rings at each combustion, the valves tick, the gearbox whines;
 *  - the turbocharger has a rotor with inertia, blows off when the throttle
 *    closes; the supercharger whines with the crank; the electric motor and
 *    its inverter have their own tones;
 *  - the tyres hiss, hum, throw stones and squeal in stick-slip; the wind
 *    rushes and gusts; impacts crunch.
 * The engine runs at twice the output rate (the pulses are sharp and the
 * clipper makes harmonics) unless the "lite" quality is chosen. */
#include "synth.h"
#include "engines.h"
#include <string.h>

#define SOUND_SPEED 343.0f

/* How each family of engines is plumbed and how hard it is on its parts. */
typedef struct {
	float pulseDeg;      /* length of a blow-down pulse, crank degrees */
	float header0, header1; /* primary pipes of each bank, m */
	float main;          /* collector and tail pipe, m */
	float muffler;       /* muffler cut-off, Hz */
	float grit;          /* how hard the voice is clipped */
	float block;         /* resonance of the block, Hz */
	float rough;         /* idle roughness: ripple of the revs and misses */
	float knock;         /* diesel knock, 0 for petrol */
} Voice;

static const Voice VOICE[F3DS_ENGINE_COUNT] = {
	[F3DS_ENGINE_I4]         = { 112.0f, 0.62f, 0.62f, 2.00f, 1500.0f, 0.55f,  95.0f, 0.55f, 0.0f },
	[F3DS_ENGINE_BOXER4]     = { 112.0f, 0.50f, 0.92f, 2.10f, 1400.0f, 0.60f,  85.0f, 0.65f, 0.0f },
	[F3DS_ENGINE_I3]         = { 118.0f, 0.70f, 0.70f, 1.70f, 1500.0f, 0.65f, 110.0f, 1.00f, 0.0f },
	[F3DS_ENGINE_V6]         = { 106.0f, 0.80f, 0.86f, 2.20f, 1700.0f, 0.50f,  90.0f, 0.45f, 0.0f },
	[F3DS_ENGINE_I6]         = { 100.0f, 0.95f, 0.95f, 2.30f, 1900.0f, 0.38f,  80.0f, 0.30f, 0.0f },
	[F3DS_ENGINE_V8]         = { 100.0f, 0.74f, 0.82f, 2.20f, 1500.0f, 0.78f,  72.0f, 0.55f, 0.0f },
	[F3DS_ENGINE_V10]        = {  88.0f, 0.58f, 0.64f, 1.60f, 3200.0f, 0.62f,  85.0f, 0.35f, 0.0f },
	[F3DS_ENGINE_V12]        = {  82.0f, 0.55f, 0.60f, 1.60f, 3400.0f, 0.40f,  80.0f, 0.25f, 0.0f },
	[F3DS_ENGINE_ROTARY]     = {  62.0f, 0.30f, 0.34f, 1.20f, 3000.0f, 1.00f, 130.0f, 0.40f, 0.0f },
	[F3DS_ENGINE_ELECTRIC]   = { 100.0f, 0.60f, 0.60f, 1.50f, 2000.0f, 0.00f,  70.0f, 0.00f, 0.0f },
	[F3DS_ENGINE_DIESEL]     = { 150.0f, 0.80f, 0.80f, 2.50f,  800.0f, 0.50f,  75.0f, 0.60f, 1.0f },
	[F3DS_ENGINE_V2]         = { 124.0f, 0.90f, 1.05f, 1.30f, 1700.0f, 0.82f,  90.0f, 1.00f, 0.0f },
	[F3DS_ENGINE_TWO_STROKE] = {  72.0f, 0.45f, 0.45f, 0.90f, 3000.0f, 0.75f, 140.0f, 0.60f, 0.0f },
	[F3DS_ENGINE_W16]        = {  82.0f, 0.58f, 0.62f, 1.80f, 3000.0f, 0.45f,  70.0f, 0.25f, 0.0f },
};

#define LUT_SIZE 1024
static float s_sine[LUT_SIZE + 1];

void synth_init(F3DSSynth *s)
{
	memset(s, 0, sizeof(*s));
	s->rng = 0x1234ABCDu;
	for (int i = 0; i <= LUT_SIZE; ++i)
		s_sine[i] = sinf((float)i * (2.0f * F3DS_PI / LUT_SIZE));
}

/* phase in cycles, any non-negative value. */
static inline float osc(float phase)
{
	const float x = (phase - (float)(int)phase) * LUT_SIZE;
	const int i = (int)x;
	return s_sine[i] + (s_sine[i + 1] - s_sine[i]) * (x - (float)i);
}

static inline float noise(F3DSSynth *s)
{
	s->rng ^= s->rng << 13;
	s->rng ^= s->rng >> 17;
	s->rng ^= s->rng << 5;
	return (float)(int32_t)s->rng * (1.0f / 2147483648.0f);
}

/* One-pole low-pass coefficient for a cut-off frequency. */
static float pole(float hz, float rate)
{
	return clampf(1.0f - expf(-2.0f * F3DS_PI * hz / rate), 0.0f, 1.0f);
}

/* State variable band-pass: "f" from band_f(), "damp" is 1/Q. */
static float band_f(float hz, float rate) { return 2.0f * sinf(F3DS_PI * clampf(hz / rate, 0.0005f, 0.16f)); }

static inline float band(F3DSBand *b, float x, float f, float damp)
{
	b->low += f * b->band;
	const float high = x - b->low - damp * b->band;
	b->band += f * high;
	return b->band;
}

static bool electric_now(const F3DSSynthParams *p) { return engine_is_electric(p->engineType); }

/* Tyres start to sing a little before they let go and get louder and rougher as they slide. */
static float squeal_curve(float slip)
{
	const float x = clampf((slip - 0.06f) * 2.0f, 0.0f, 1.0f);
	return x * x * (3.0f - 2.0f * x) * (0.35f + 0.65f * x);
}

void synth_params_from_car(F3DSSynthParams *p, const F3DSVehicleDef *d, const F3DSVehicleState *car)
{
	memset(p, 0, sizeof(*p));
	p->active = true;
	p->rpm = car->rpm;
	p->idleRpm = d->idleRpm;
	p->maxRpm = d->maxRpm;
	p->load = car->engineLoad;
	p->boost = car->boost;
	p->induction = d->inductionType;
	p->antiLag = d->antiLag;
	p->cylinders = d->cylinders;
	p->engineType = d->engineType;
	p->displacementLitres = d->displacementLitres;
	p->intake = d->intakeLevel;
	p->exhaust = d->exhaustLevel;
	p->camshaft = d->camshaftLevel;
	p->injectors = d->injectorLevel;
	p->pistons = d->pistonLevel;
	p->speed = fabsf(car->speed);
	p->slip = fmaxf(car->slip[0], fmaxf(car->slip[1], car->wheelSpin));
	p->impact = car->impact;
	p->surface = car->surface;
	p->grounded = !car->airborne;
	p->wet = car->wet;
	p->gear = car->gear;
	p->compression = fmaxf(fmaxf(car->compression[0], car->compression[1]), fmaxf(car->compression[2], car->compression[3]));
}

float synth_firing_hz(const F3DSSynthParams *p, float rpm)
{
	const F3DSEngineKind *k = engine_kind(p->engineType);
	/* A motor hums at six poles per turn. */
	if (engine_is_electric(p->engineType))
		return rpm * 6.0f / 60.0f;
	/* Four stroke: each cylinder fires once every two revolutions. */
	return rpm * (float)(p->cylinders > 0 ? p->cylinders : 4) * k->pitch / 120.0f;
}

/* Part levels are unbounded; their effect on the tone saturates smoothly. */
static float soft(int level) { return (float)level / ((float)level + 3.0f); }

/* The shape of a pressure pulse: a fast rise and a slower fall, 0..1 over u in 0..1. */
static inline float pulse_shape(float u)
{
	const float v = 1.0f - u;
	return 6.75f * u * v * v;
}

/* The ring of a delay line: the value written "delay" samples ago. */
static inline float tap(const float *line, int pos, int size)
{
	return line[pos >= size ? pos - size : pos];
}

void synth_render(F3DSSynth *s, const F3DSSynthParams *p, int16_t *out, int count, float rate)
{
	if (count <= 0)
		return;
	if (!p->active) {
		memset(out, 0, sizeof(int16_t) * (size_t)count);
		s->primed = false;
		return;
	}
	const bool electric = electric_now(p);
	const F3DSEngineKind *kind = engine_kind(p->engineType);
	const Voice *voice = &VOICE[(unsigned)p->engineType < F3DS_ENGINE_COUNT ? p->engineType : 0];
	const bool fine = !p->lite;
	const int over = fine ? 2 : 1;
	const float ri = rate * (float)over;

	/* The suspension: a quick compression on the ground is a knock. */
	{
		const float rateC = (p->compression - s->prevCompression) * rate / (float)count;
		if (s->primed && p->grounded && rateC > 0.5f)
			s->susp = fmaxf(s->susp, clampf(rateC / 3.0f, 0.1f, 0.9f));
		s->prevCompression = p->compression;
	}
	if (!s->primed) {
		s->rpm = p->rpm;
		s->load = p->load;
		s->boost = p->boost;
		s->lastGear = p->gear;
		s->turbo = (p->boost / (p->boost + 0.7f)) * (0.25f + 0.75f * clampf(p->load, 0.0f, 1.0f));
		s->primed = true;
	}
	/* A gear change cuts the torque for a moment and the driveline clunks. */
	if (p->gear != s->lastGear) {
		if (p->grounded && p->gear > 0 && s->lastGear > 0 && !electric) {
			s->shiftDuck = 1.0f;
			s->clunk = fmaxf(s->clunk, 0.35f);
		}
		s->lastGear = p->gear;
	}
	const float inv = 1.0f / (float)count;
	const float dRpm = (p->rpm - s->rpm) * inv, dLoad = (p->load - s->load) * inv, dBoost = (p->boost - s->boost) * inv;
	const bool blown = p->induction == F3DS_INDUCTION_TURBO || p->induction == F3DS_INDUCTION_TWIN ||
		p->induction == F3DS_INDUCTION_SEQUENTIAL;
	/* Lifting off with pressure in the intake vents it. */
	if (blown && s->load > 0.5f && p->load < 0.2f && s->boost > 0.25f) {
		s->blow = fmaxf(s->blow, fminf(0.20f + s->boost * 0.40f, 1.2f));
		s->blowFlutter = s->blow;
		s->chirp = fmaxf(s->chirp, 0.6f * s->blow);
	}
	if (p->impact > 1.0f)
		s->thump = fmaxf(s->thump, clampf(p->impact / 15.0f, 0.1f, 1.0f));

	const float intakeK = soft(p->intake), exhaustK = soft(p->exhaust), cam = soft(p->camshaft);
	const float injectors = soft(p->injectors), pistons = soft(p->pistons);
	const float size = clampf(p->displacementLitres / 5.0f, 0.1f, 1.6f);
	const float span = fmaxf(p->maxRpm - p->idleRpm, 1.0f);

	/* Firing order of this engine. */
	float angle[ENGINE_PULSES_MAX];
	uint8_t bank[ENGINE_PULSES_MAX];
	const int pulses = electric ? 0 : engine_firing(p->engineType, p->cylinders, angle, bank);
	float cylVar[ENGINE_PULSES_MAX];
	for (int j = 0; j < ENGINE_PULSES_MAX; ++j)
		cylVar[j] = 1.0f + 0.07f * (float)(((j * 37 + 11) & 15) - 8) / 8.0f;
	const float exWidth = voice->pulseDeg / 720.0f, inWidth = (voice->pulseDeg * 0.85f) / 720.0f;

	/* The pipes. */
	const int hLen0 = (int)clampf(2.0f * voice->header0 * (1.0f - 0.10f * exhaustK) * ri / SOUND_SPEED + 0.5f, 8.0f, (float)SYNTH_HEADER_MAX);
	const int hLen1 = (int)clampf(2.0f * voice->header1 * (1.0f - 0.10f * exhaustK) * ri / SOUND_SPEED + 0.5f, 8.0f, (float)SYNTH_HEADER_MAX);
	const int mLen = (int)clampf(2.0f * voice->main * (1.0f - 0.18f * exhaustK) * ri / SOUND_SPEED + 0.5f, 16.0f, (float)SYNTH_MAIN_MAX);
	const int iLen = (int)clampf(2.0f * (0.62f - 0.16f * intakeK - 0.10f * size) * ri / SOUND_SPEED + 0.5f, 8.0f, (float)SYNTH_INTAKE_MAX);
	const float headerG = 0.50f + 0.28f * exhaustK, mainG = 0.28f + 0.34f * exhaustK, intakeG = 0.42f + 0.25f * intakeK;
	const float aHeat = pole(3600.0f + 2400.0f * exhaustK, ri);
	const float mufflerHz = voice->muffler * (1.0f + 1.7f * exhaustK) * kind->cut;
	const float aMuf = pole(mufflerHz, ri), aMufTail = pole(mufflerHz * 2.2f, ri);
	const float aIntake = pole(1800.0f + 2400.0f * intakeK, ri);
	const float aDc = pole(28.0f, ri);
	/* The block rings: a two-pole resonance. */
	const float blockHz = voice->block * (1.2f - 0.4f * size);
	const float blockR = expf(-F3DS_PI * blockHz * 0.45f / ri);
	const float blockA1 = 2.0f * blockR * cosf(2.0f * F3DS_PI * blockHz / ri), blockA2 = -blockR * blockR;

	const float aEngine = pole(p->cockpit ? 620.0f : 9000.0f, ri);
	const float aCabin = pole(p->cockpit ? 1500.0f : 9000.0f, ri);
	const float aOut = pole(p->cockpit ? 1500.0f : 9500.0f, rate);
	const float engineVol = clampf(p->engineVolume, 0.0f, 1.0f);
	const float tyreVol = clampf(p->tyreVolume, 0.0f, 1.0f), windVol = clampf(p->windVolume, 0.0f, 1.0f);

	/* Tyres, wind, squeal: targets for this buffer. */
	static const float rollHz[F3DS_SURFACE_COUNT] = { 560.0f, 2200.0f, 760.0f, 1400.0f, 600.0f, 1600.0f };
	static const float rollQ[F3DS_SURFACE_COUNT] = { 0.9f, 0.6f, 1.2f, 0.8f, 1.0f, 0.5f };
	static const float rollGain[F3DS_SURFACE_COUNT] = { 0.30f, 0.30f, 0.22f, 0.30f, 0.22f, 0.28f };
	const int surface = (unsigned)p->surface < F3DS_SURFACE_COUNT ? (int)p->surface : 0;
	const float wet = clampf(p->wet, 0.0f, 1.0f) * (surface == F3DS_SURFACE_WATER ? 0.0f : 1.0f);
	const float wetK = surface == F3DS_SURFACE_ASPHALT ? 1.0f : 0.4f;
	const float speedN = clampf(p->speed / 45.0f, 0.0f, 1.5f);
	const bool loose = surface == F3DS_SURFACE_GRAVEL || surface == F3DS_SURFACE_DIRT || surface == F3DS_SURFACE_SAND;
	const float rollTarget = p->grounded ? powf(clampf(p->speed / 40.0f, 0.0f, 1.4f), 1.25f) * rollGain[surface] *
		(1.0f + 0.5f * wet * wetK) : 0.0f;
	const float rollCentre = rollHz[surface] * (1.0f + 0.9f * speedN) * (1.0f + 1.2f * wet * wetK);
	const float rollF = band_f(p->cockpit ? rollCentre * 0.45f : rollCentre, rate);
	const float rollDamp = 1.0f / (rollQ[surface] + 0.4f * wet);
	const float windTarget = speedN * speedN * speedN * (p->cockpit ? 0.16f : 0.34f) * (p->speed > 1.0f ? 1.0f : 0.0f);
	const float windF = band_f((p->cockpit ? 380.0f : 620.0f) + 36.0f * p->speed, rate);
	const float squealTarget = (p->grounded && p->speed > 3.0f) ?
		squeal_curve(p->slip) * (surface == F3DS_SURFACE_ASPHALT ? 0.24f : 0.03f) * (1.0f - 0.45f * wet) : 0.0f;
	const float scrubTarget = (p->grounded && loose) ? clampf(p->slip, 0.0f, 1.0f) * clampf(p->speed / 6.0f, 0.3f, 1.0f) * 0.9f : 0.0f;
	const float splashTarget = p->grounded ? wet * (powf(clampf(p->speed / 30.0f, 0.0f, 1.3f), 1.5f) * 0.30f +
		clampf(p->slip, 0.0f, 1.0f) * (p->speed > 3.0f ? 0.40f : 0.0f) * wetK) : 0.0f;
	const float stoneRate = loose && p->grounded ? (0.4f + clampf(p->slip, 0.0f, 1.0f)) * p->speed * 7.0f / rate : 0.0f;
	const float treadK = surface == F3DS_SURFACE_ASPHALT ? 1.0f : 0.0f;
	const float whineTarget = electric ? 0.0f : (p->gear == 0 ? 1.0f : p->gear <= 2 ? 0.8f : 0.4f) *
		(0.30f + 0.70f * p->load) * clampf(p->speed / 6.0f, 0.0f, 1.0f);

	const float limitRpm = p->maxRpm * 0.985f;
	const bool atLimit = !electric && p->rpm >= limitRpm && p->load > 0.6f;

	for (int i = 0; i < count; ++i) {
		float acc = 0.0f;          /* engine, averaged over the sub-steps */
		s->rpm += dRpm;
		s->load += dLoad;
		s->boost += dBoost;
		const float rpm = s->rpm;
		const float revN = clampf((rpm - p->idleRpm) / span, 0.0f, 1.2f);
		const float idleness = clampf(1.0f - revN * 3.2f, 0.0f, 1.0f);
		s->shiftDuck *= 1.0f - 9.0f / rate;
		const float load = clampf(s->load * (1.0f - 0.75f * s->shiftDuck), 0.0f, 1.0f);
		const float n0 = noise(s);

		/* The rev limiter cuts the fuel in bursts. */
		bool cutting = false;
		if (atLimit) {
			s->limTimer += 13.0f / rate;
			if (s->limTimer >= 1.0f)
				s->limTimer -= 1.0f;
			cutting = s->limTimer < 0.40f;
			if (cutting && s->limTimer < 13.0f / rate * 1.5f)
				++s->limiterCuts;
		} else {
			s->limTimer = 0.5f;
		}
		/* Idle: the revs wander and each stroke pushes the flywheel. */
		s->lpWander += 0.0015f * (n0 - s->lpWander);
		const float wander = s->lpWander * 9.0f * idleness * (0.4f + voice->rough);
		const float firingHz = synth_firing_hz(p, rpm);
		const float ripple = (0.020f + 0.050f * voice->rough) * idleness * idleness * (3.0f / (float)(pulses > 0 ? pulses : 4));
		/* Overrun and anti-lag: late combustions in the hot exhaust. */
		const float lifted = clampf((0.10f - s->load) / 0.10f, 0.0f, 1.0f);
		const bool overrun = !electric && p->speed > 4.0f && lifted > 0.5f && s->shiftDuck < 0.05f && revN > 0.32f;
		if (!overrun) {
			s->burble = 0.0f;
			s->popWait = fmaxf(s->popWait, 0.0f);
		}
		s->popWait = fmaxf(0.0f, s->popWait - 1.0f / rate);
		if (overrun && kind->pop > 0.0f && s->popWait <= 0.0f && (s->rng & 4095u) == 0u) {
			/* A pop, sometimes followed by a burble of smaller ones. */
			const float pk = clampf(0.55f + 0.5f * revN, 0.0f, 1.0f) * (0.7f + 0.5f * exhaustK) * (0.5f + 0.7f * kind->pop);
			for (int k = 0; k < 4; ++k)
				if (s->popAge[k] >= 1.0f || s->popAmp[k] <= 0.0f) {
					s->popAge[k] = 0.0f;
					s->popAmp[k] = pk;
					++s->pops;
					break;
				}
			s->burble = kind->uneven > 0.5f || kind->pop > 0.6f ? 2.0f : 0.0f;
			s->popWait = 0.9f + 0.9f / (0.55f + exhaustK) + 0.4f * (1.0f - revN);
		}
		if (overrun && s->burble > 0.0f && (s->rng & 1023u) == 3u) {
			for (int k = 0; k < 4; ++k)
				if (s->popAge[k] >= 1.0f || s->popAmp[k] <= 0.0f) {
					s->popAge[k] = 0.0f;
					s->popAmp[k] = 0.35f + 0.25f * (float)(s->rng & 3u);
					++s->pops;
					break;
				}
			s->burble -= 1.0f;
		}
		if (p->antiLag && !electric && s->load < 0.12f && s->shiftDuck < 0.05f && revN > 0.40f && (s->rng & 2047u) == 7u)
			for (int k = 0; k < 4; ++k)
				if (s->popAge[k] >= 1.0f || s->popAmp[k] <= 0.0f) {
					s->popAge[k] = 0.0f;
					s->popAmp[k] = 1.1f + 0.5f * noise(s);
					++s->bangs;
					break;
				}
		if (s->load > 0.15f)
			for (int k = 0; k < 4; ++k)
				s->popAmp[k] = 0.0f;          /* the throttle ends every afterfire at once */

		/* Environment, at the output rate. */
		s->wind += (windTarget - s->wind) * 0.002f;
		s->roll += (rollTarget - s->roll) * 0.002f;
		s->squeal += (squealTarget - s->squeal) * 0.004f;
		s->scrub += (scrubTarget - s->scrub) * 0.002f;
		s->splash += (splashTarget - s->splash) * 0.002f;
		s->whine += (whineTarget - s->whine) * 0.001f;

		const float cylFire = (0.10f + 0.90f * load) * (0.55f + 0.45f * powf(load, 0.6f));
		for (int sub = 0; sub < over; ++sub) {
			const float rpmI = rpm * (1.0f + wander + ripple * osc(s->ripplePhase));
			const float adv = rpmI / 120.0f / ri;
			const float c0 = s->crank;
			float c1 = c0 + adv;
			const bool wrapped = c1 >= 1.0f;
			if (wrapped)
				c1 -= 1.0f;
			float force = 0.0f;
			float bankIn[SYNTH_BANKS] = { 0.0f, 0.0f };
			float intakeIn = 0.0f;
			if (!electric && !p->bank) {
				for (int j = 0; j < pulses; ++j) {
					const float at = angle[j];
					const bool fire = wrapped ? (at > c0 || at <= c1) : (at > c0 && at <= c1);
					float in = at + 0.5f;
					if (in >= 1.0f)
						in -= 1.0f;
					const bool breathe = wrapped ? (in > c0 || in <= c1) : (in > c0 && in <= c1);
					if (fire && !cutting) {
						/* Each stroke is a little different; idle misses now and then. */
						const float jit = 1.0f + (0.03f + 0.22f * idleness * voice->rough) * noise(s);
						const float lope = 1.0f - (0.10f + 0.55f * cam) * idleness * ((s->rng & 7u) == 0u ? 1.0f : 0.0f);
						s->exAge[j] = 0.0f;
						s->exAmp[j] = cylFire * cylVar[j] * jit * lope * (1.0f + 0.30f * pistons);
						if (voice->knock > 0.0f || injectors > 0.0f) {
							/* Valves and injectors tick; the diesel knocks. */
							const float fade = 1.0f - clampf(revN / 0.55f, 0.0f, 1.0f);
							s->tick = fmaxf(s->tick, fade * (0.15f + 0.85f * injectors));
							if (voice->knock > 0.0f)
								s->knock = fmaxf(s->knock, fade);
						}
					}
					if (breathe) {
						s->inAge[j] = 0.0f;
						s->inAmp[j] = (0.12f + 0.88f * load) * (0.30f + 0.70f * powf(clampf(revN + 0.25f, 0.0f, 1.0f), 0.7f));
					}
					if (s->exAge[j] < 1.0f) {
						const float v = s->exAmp[j] * pulse_shape(s->exAge[j]);
						bankIn[bank[j] & 1] += v;
						force += v;
						s->exAge[j] += adv / exWidth;
					}
					if (s->inAge[j] < 1.0f) {
						intakeIn += s->inAmp[j] * pulse_shape(s->inAge[j]);
						s->inAge[j] += adv / inWidth;
					}
				}
				s->crank = c1;
				s->ripplePhase += firingHz / ri;
				if (s->ripplePhase >= 64.0f)
					s->ripplePhase -= 64.0f;
			}
			for (int k = 0; k < 4; ++k)
				if (s->popAmp[k] > 0.0f && s->popAge[k] < 1.0f) {
					/* A pop is shorter and sharper than a combustion. */
					bankIn[k & 1] += s->popAmp[k] * 1.6f * pulse_shape(s->popAge[k]);
					s->popAge[k] += 1.0f / (ri * 0.0035f);
				}

			float engine = 0.0f;
			if (p->bank && p->bank->bands > 0) {
				/* Sampled engine: the loops carry the character, the level follows the load. */
				engine = engine_bank_sample(p->bank, s->bankPhase, rpm, load) * (0.55f + 0.45f * load);
			} else if (!electric) {
				/* Primaries of each bank: the pulse rings between the valve (closed end) and the
				 * collector (open end, which reflects it upside down). */
				float header[SYNTH_BANKS];
				for (int b = 0; b < SYNTH_BANKS; ++b) {
					const int len = b ? hLen1 : hLen0;
					if (s->hpos[b] >= len)
						s->hpos[b] = 0;
					const float past = s->hbuf[b][s->hpos[b]];
					s->hlp[b] += aHeat * (past - s->hlp[b]);
					const float y = bankIn[b] - headerG * s->hlp[b];
					s->hbuf[b][s->hpos[b]++] = y;
					header[b] = y;
				}
				/* Collector and main pipe, then the muffler and the tail pipe. */
				const float feed = 0.5f * (header[0] + header[1]);
				if (s->mpos >= mLen)
					s->mpos = 0;
				const float pastMain = s->mbuf[s->mpos];
				s->mlp += aHeat * (pastMain - s->mlp);
				const float main = feed - mainG * s->mlp;
				s->mbuf[s->mpos++] = main;
				s->muf[0] += aMuf * (main - s->muf[0]);
				s->muf[1] += aMuf * (s->muf[0] - s->muf[1]);
				s->muf[2] += aMufTail * (main - s->muf[2]);
				/* Radiation from the open end follows the flow: no steady part, a little tilt. */
				float radiated = 0.78f * s->muf[1] + 0.22f * s->muf[2];
				s->dcOut += aDc * (radiated - s->dcOut);
				radiated -= s->dcOut;
				/* Intake: the same, with the throttle as the valve. */
				if (s->ipos >= iLen)
					s->ipos = 0;
				const float pastIn = s->ibuf[s->ipos];
				s->ilp += aIntake * (pastIn - s->ilp);
				const float inY = intakeIn - intakeG * s->ilp;
				s->ibuf[s->ipos++] = inY;
				const float breath = noise(s) * (0.05f + 0.35f * intakeK) * load * (0.3f + revN);
				float roar = inY + breath * intakeIn;
				s->lpMech += 0.08f * (roar - s->lpMech);
				roar -= s->lpMech * 0.6f;
				/* The block: a ringing that the combustion force starts. */
				const float by = blockA1 * s->block[0] + blockA2 * s->block[1] + 0.045f * force * (1.0f - 0.75f * clampf(revN, 0.0f, 1.0f));
				s->block[1] = s->block[0];
				s->block[0] = by;

				float mech = 0.0f;
				if (s->tick > 0.001f) {
					mech += noise(s) * s->tick * (0.004f + 0.020f * injectors) * (0.6f + revN);
					s->tick *= 1.0f - 1.0f / (ri * 0.0005f);
				}
				if (s->knock > 0.001f) {
					mech += noise(s) * s->knock * 0.032f * voice->knock * (0.4f + 0.6f * load);
					s->knock *= 1.0f - 1.0f / (ri * 0.0014f);
				}
				if (p->cockpit) {
					/* Inside: the block and the intake, the exhaust through the floor. */
					engine = 1.9f * radiated + 2.6f * roar * (0.4f + intakeK) + 1.2f * by + 0.45f * mech;
				} else {
					engine = 2.3f * radiated * (1.0f + 0.25f * clampf(revN, 0.0f, 1.0f)) + 0.85f * roar * (0.3f + intakeK) + 0.30f * by + 0.5f * mech +
						0.12f * (header[0] + header[1]) * (0.3f + exhaustK);
				}
				/* Pulses only push one way: take the steady pressure out before clipping. */
				s->dcIn += aDc * (engine - s->dcIn);
				engine -= s->dcIn;
				/* Resonances of the pipes make the level swing with the revs: even it out so that the
				 * parts change the timbre, and the load changes the loudness. */
				s->tilt += (fabsf(engine) - s->tilt) * (1.0f / (0.04f * ri));
				engine *= 0.42f / (0.12f + s->tilt);
				/* Parts after the levelling: open pipes and big intakes add the highs, cams and pistons the bark. */
				s->lpDc += pole(1100.0f, ri) * (engine - s->lpDc);
				engine = s->lpDc + (engine - s->lpDc) * (0.45f + 2.4f * exhaustK + 1.1f * intakeK +
					(2.0f * cam * (0.3f + idleness) + 1.6f * pistons) * (1.0f - 0.45f * clampf(revN, 0.0f, 1.0f)));
#ifdef SYNTH_DEBUG
				{ extern double dbg_sum, dbg_peak; extern int dbg_n; dbg_sum += engine*engine; if (fabsf(engine) > dbg_peak) dbg_peak = fabsf(engine); ++dbg_n; }
#endif
				/* Hard on the parts: odd harmonics that grow with the load. */
				const float drive = (0.55f + 1.5f * load * voice->grit + 0.3f * voice->grit * revN) * (1.0f + 0.5f * pistons);
				engine = engine * drive / (1.0f + fabsf(engine * drive) * 0.9f) * (1.0f / (0.5f + 0.5f * drive)) * (0.30f + 0.85f * load);
				/* The rasp of a high-revving engine. */
				engine += noise(s) * 0.006f * revN * voice->grit * (0.4f + load);
			} else {
				/* Electric: tones of the motor orders, whining up with the speed. */
				const float drive = 0.05f + 0.55f * revN + 0.28f * load * revN;
				engine = (osc(s->motorPhase) * 0.34f + osc(s->motorPhase * 2.0f) * (0.14f + 0.10f * revN) +
					osc(s->motorPhase * 3.0f) * 0.08f * (0.3f + load) + osc(s->motorPhase * 5.0f) * 0.04f * load) * drive;
				/* The inverter switches at a pitch that climbs in steps with the load. */
				const float step = floorf(3.0f + 5.0f * clampf(load * 0.7f + revN * 0.5f, 0.0f, 1.0f));
				engine += osc(s->inverter) * 0.022f * (0.25f + load) * (p->cockpit ? 0.7f : 1.0f);
				s->inverter += (1200.0f + step * 520.0f) / ri;
				if (s->inverter >= 64.0f)
					s->inverter -= 64.0f;
				s->motorPhase += firingHz / ri;
				if (s->motorPhase >= 64.0f)
					s->motorPhase -= 64.0f;
				/* A little hiss of cooling and air. */
				engine += noise(s) * 0.01f * drive;
				/* Regeneration whines when the throttle is closed at speed. */
				s->regen += ((p->speed > 3.0f && s->load < 0.1f ? 1.0f : 0.0f) - s->regen) * (1.0f / (ri * 0.12f));
				engine += osc(s->motorPhase * 1.5f) * 0.04f * s->regen * revN;
			}
			s->lpEngine[0] += aEngine * (engine - s->lpEngine[0]);
			s->lpEngine[1] += aCabin * (s->lpEngine[0] - s->lpEngine[1]);
			acc += p->cockpit ? s->lpEngine[1] : s->lpEngine[0];
		}
		float engine = acc / (float)over;

		/* Mechanical whirr growing with the revs, the gearbox whine and the driveline clunk. */
		if (!electric && fine) {
			engine += n0 * revN * revN * (0.0004f + 0.0008f * cam + 0.0006f * injectors) * (p->cockpit ? 1.4f : 1.0f);
		}
		if (s->whine > 0.002f)
			engine += (osc(s->whinePhase) + 0.35f * osc(s->whinePhase * 2.0f)) * s->whine * (p->cockpit ? 0.060f : 0.030f);
		if (s->clunk > 0.001f) {
			s->lpThump += 0.05f * (n0 - s->lpThump);
			engine += s->lpThump * 5.0f * s->clunk * (p->cockpit ? 1.4f : 0.6f);
			s->clunk *= 1.0f - 20.0f / rate;
		}

		/* Forced induction. */
		if (blown) {
			/* The rotor has inertia and spins with the exhaust gas. */
			/* More pressure spins the rotor faster, whistles higher and louder, and vents harder. */
			const float bk = clampf(s->boost / 2.0f, 0.0f, 1.4f);
			const float target = bk * (0.25f + 0.75f * clampf(s->load + 0.2f * revN, 0.0f, 1.0f));
			const float tc = target > s->turbo ? 0.40f : 0.75f;
			s->turbo += (target - s->turbo) / (tc * rate);
			const float spd = clampf(s->turbo, 0.0f, 1.0f);
			float whistle = 2200.0f + 5600.0f * spd + 2600.0f * bk;
			float tone = osc(s->turboPhase) + 0.30f * osc(s->turboPhase * 2.0f) + 0.10f * osc(s->turboPhase * 3.0f);
			if (p->induction == F3DS_INDUCTION_TWIN) {
				tone = 0.6f * tone + 0.4f * osc(s->turboPhase2);
				s->turboPhase2 += fminf(whistle * 1.04f, rate * 0.45f) / rate;
				if (s->turboPhase2 >= 64.0f) s->turboPhase2 -= 64.0f;
			}
			if (p->induction == F3DS_INDUCTION_SEQUENTIAL && revN > 0.45f)
				whistle *= 1.25f;
			/* Blades chop the air: the whistle wobbles a little with the pulses. */
			const float level = spd * spd * (0.45f + 0.9f * bk) * (p->cockpit ? 0.150f : 0.320f);
			s->rush += 0.30f * (n0 - s->rush);
			engine += tone * level + (n0 - s->rush) * spd * spd * load * (p->cockpit ? 0.06f : 0.14f);
			s->turboPhase += fminf(whistle, rate * 0.45f) / rate;
			if (s->turboPhase >= 64.0f) s->turboPhase -= 64.0f;
		} else if (p->induction == F3DS_INDUCTION_SUPERCHARGER) {
			/* A belt-driven blower whines with the crank and its lobes. */
			const float drv = clampf(revN * 1.1f + load * 0.35f + 0.08f, 0.0f, 1.5f);
			engine += (osc(s->scPhase) + 0.45f * osc(s->scPhase * 2.0f) + 0.2f * osc(s->scPhase * 3.0f)) * drv *
				(p->cockpit ? 0.034f : 0.070f);
			s->scPhase += fminf(rpm / 60.0f * 5.6f, rate * 0.45f) / rate;
			if (s->scPhase >= 64.0f) s->scPhase -= 64.0f;
		}
		if (s->blow > 0.001f) {
			/* The valve flutters as the pressure leaves. */
			const float flutter = 0.45f + 0.55f * osc(s->blowFlutter * 14.0f);
			s->lpBang += 0.18f * (n0 - s->lpBang);
			engine += (n0 - s->lpBang) * s->blow * flutter * (p->cockpit ? 0.22f : 0.45f);
			s->blow *= 1.0f - 6.5f / rate;
		}
		if (s->chirp > 0.001f) {
			engine += osc(s->turboPhase2 + 0.25f) * s->chirp * (p->cockpit ? 0.04f : 0.10f);
			s->turboPhase2 += (900.0f + 3200.0f * s->chirp) / rate;
			if (s->turboPhase2 >= 64.0f) s->turboPhase2 -= 64.0f;
			s->chirp *= 1.0f - 5.0f / rate;
		}
		s->blowFlutter += 0.0f;

		/* Wind: a rush with gusts. */
		s->lpGust += 0.0008f * (noise(s) - s->lpGust);
		const float gust = clampf(1.0f + 14.0f * s->lpGust, 0.4f, 1.7f);
		const float rush = band(&s->windBand, noise(s), windF, 1.4f);
		float windBus = rush * s->wind * gust * 1.6f;
		if (p->speed > 38.0f && !p->cockpit)
			windBus += osc(s->squealPhase * 1.7f) * 0.0f;

		/* Tyres: road noise, treads, stones, spray, squeal, impacts. */
		float amb = 0.0f;
		{
			float rn = noise(s);
			const float band1 = band(&s->rollBand[0], rn, rollF, rollDamp);
			amb += band1 * s->roll * 0.9f;
			s->lpRoll += 0.04f * (noise(s) - s->lpRoll);
			amb += s->lpRoll * s->roll * (loose ? 1.6f : 1.0f) * (surface == F3DS_SURFACE_GRASS ? 1.4f : 1.0f);
		}
		if (stoneRate > 0.0f) {
			/* Stones: sparse clicks through a small resonance, and the scrub of the sliding. */
			const float hit = ((float)(s->rng & 0xffffu) < stoneRate * 65536.0f) ? noise(s) * 3.0f : 0.0f;
			amb += band(&s->stoneBand, hit, band_f(2600.0f, rate), 0.25f) * 0.9f * (0.4f + s->scrub);
			s->lpRoll += 0.0f;
		}
		if (s->scrub > 0.002f)
			amb += band(&s->rollBand[1], noise(s), band_f(p->cockpit ? 450.0f : 900.0f, rate), 0.8f) * s->scrub * 0.9f;
		if (s->splash > 0.001f) {
			const float spray = noise(s);
			s->lpSpray += 0.35f * (spray - s->lpSpray);
			amb += (spray - s->lpSpray) * s->splash * (p->cockpit ? 0.35f : 1.0f);
		}
		/* Squeal: stick-slip. The rubber grabs and lets go at a rate that climbs with the slip,
		 * a sawtooth rings in resonances of the tyre and the rim. */
		if (s->squeal > 0.001f) {
			/* Stick-slip: the rubber grips and lets go many times a second, irregularly, and the
			 * pitch drifts with the load of the tyre. Mostly a narrow band of noise, with a
			 * little of the tone, so that it does not sound like an oscillator. */
			s->squealSlip += (noise(s) - s->squealSlip) * 0.0008f;
			s->squealGrip += (noise(s) - s->squealGrip) * 0.004f;
			const float f0 = (760.0f + 380.0f * clampf(s->squeal * 4.0f, 0.0f, 1.0f) + 3.0f * p->speed) *
				(1.0f + 0.9f * s->squealSlip);
			s->squealPhase += f0 / rate;
			if (s->squealPhase >= 1.0f)
				s->squealPhase -= 1.0f;
			const float saw = s->squealPhase * 2.0f - 1.0f;
			const float hiss = noise(s);
			const float tone = band(&s->squealBand[0], saw * 0.5f + hiss * 0.9f, band_f(f0, rate), 0.16f) +
				0.5f * band(&s->squealBand[1], saw * 0.3f + hiss, band_f(f0 * 1.52f, rate), 0.22f) +
				0.25f * band(&s->squealBand[2], hiss, band_f(f0 * 2.3f, rate), 0.30f);
			const float chatter = 0.55f + 0.45f * clampf(0.5f + 2.5f * s->squealGrip, 0.0f, 1.0f);
			amb += tone * s->squeal * 0.85f * chatter * (p->cockpit ? 0.45f : 1.0f);
		}
		if (fine && treadK > 0.0f && s->roll > 0.001f) {
			amb += osc(s->treadPhase) * s->roll * 0.05f * (p->cockpit ? 1.4f : 1.0f);
			s->treadPhase += (90.0f + 22.0f * p->speed) / rate;
			if (s->treadPhase >= 64.0f) s->treadPhase -= 64.0f;
		}
		if (fine && p->grounded && surface == F3DS_SURFACE_ASPHALT && p->speed > 4.0f) {
			s->seamDist += p->speed / rate;
			if (s->seamArm == 0 && s->seamDist >= 11.0f) {
				s->seamDist -= 11.0f;
				s->seam = fmaxf(s->seam, clampf(p->speed / 45.0f, 0.1f, 0.65f));
				s->seamArm = 1;
			} else if (s->seamArm == 1 && s->seamDist >= 2.7f) {
				s->seam = fmaxf(s->seam, clampf(p->speed / 55.0f, 0.1f, 0.55f));
				s->seamArm = 0;
			}
		}
		if (s->seam > 0.001f) {
			amb += (s->lpRoll * 5.0f + osc(s->lopePhase * 2.5f) * 0.10f) * s->seam * (p->cockpit ? 1.8f : 1.0f);
			s->seam *= 1.0f - 28.0f / rate;
		}
		if (wet > 0.01f && fine) {
			/* Rain drumming on the body: sparse drops over a soft patter. */
			s->lpRain += 0.45f * (noise(s) * ((s->rng & 7u) == 0u ? 3.0f : 0.25f) - s->lpRain);
			amb += s->lpRain * wet * (p->cockpit ? 0.30f : 0.10f);
		}
		if (s->thump > 0.001f) {
			/* A crash: the metal rings in three modes and the noise breaks. */
			const float hit = noise(s) * s->thump;
			amb += (band(&s->crunchBand[0], hit, band_f(230.0f, rate), 0.12f) +
				band(&s->crunchBand[1], hit, band_f(610.0f, rate), 0.10f) * 0.8f +
				band(&s->crunchBand[2], hit, band_f(1500.0f, rate), 0.10f) * 0.6f) * 2.2f +
				osc(s->thumpPhase) * s->thump * 0.45f + s->lpRoll * s->thump * 2.0f;
			s->thumpPhase += 62.0f / rate;
			if (s->thumpPhase >= 64.0f) s->thumpPhase -= 64.0f;
			s->thump *= 1.0f - 9.0f / rate;
		}
		if (s->susp > 0.001f) {
			amb += (s->lpRoll * 3.0f + osc(s->lopePhase * 2.0f) * 0.25f) * s->susp;
			s->susp *= 1.0f - 16.0f / rate;
		}
		s->lopePhase += 0.001f;
		if (s->lopePhase >= 64.0f) s->lopePhase -= 64.0f;
		s->whinePhase += (rpm / 60.0f) * (p->gear == 0 ? 17.0f : 11.0f) / rate;
		if (s->whinePhase >= 64.0f) s->whinePhase -= 64.0f;

		const float mixed = engine * engineVol + amb * tyreVol + windBus * windVol;
		s->lpOut += aOut * (mixed - s->lpOut);
		/* Soft clipper: extreme tuning stays loud without harsh wrap-around. */
		const float y = s->lpOut / (1.0f + 0.45f * fabsf(s->lpOut));
		out[i] = (int16_t)(clampf(y, -0.98f, 0.98f) * 32767.0f);
	}
	s->rpm = p->rpm;
	s->load = p->load;
	s->boost = p->boost;
}
