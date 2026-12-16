#include "synth.h"
#include "engines.h"
#include <string.h>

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

static bool electric_now(const F3DSSynthParams *p) { return engine_is_electric(p->engineType); }

/* One-pole low-pass coefficient for a cut-off frequency. */
static float pole(float hz, float rate)
{
	return clampf(1.0f - expf(-2.0f * F3DS_PI * hz / rate), 0.0f, 1.0f);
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

void synth_render(F3DSSynth *s, const F3DSSynthParams *p, int16_t *out, int count, float rate)
{
	if (count <= 0)
		return;
	if (!p->active) {
		memset(out, 0, sizeof(int16_t) * (size_t)count);
		s->primed = false;
		return;
	}
	/* The suspension: a quick compression on the ground is a knock. */
	{
		const float rateC = (p->compression - s->prevCompression) * rate / (float)count;
		if (s->primed && p->grounded && rateC > 0.5f)
			s->susp = fmaxf(s->susp, clampf(rateC / 3.0f, 0.1f, 0.9f));
		s->prevCompression = p->compression;
	}
	/* The gearbox: gears whine, low ones and reverse more, harder under load. */
	const float whineTarget = engine_is_electric(p->engineType) ? 0.0f :
		(p->gear == 0 ? 1.0f : p->gear <= 2 ? 0.7f : 0.35f) * (0.35f + 0.65f * p->load) * clampf(p->speed / 6.0f, 0.0f, 1.0f);
	if (!s->primed) {
		s->rpm = p->rpm;
		s->load = p->load;
		s->boost = p->boost;
		s->lastGear = p->gear;
		s->primed = true;
	}
	/* A gear change cuts the torque for a moment and the box clunks. */
	if (p->gear != s->lastGear) {
		if (p->grounded && p->gear > 0 && s->lastGear > 0 && !electric_now(p)) {
			s->shiftDuck = 1.0f;
			s->seam = fmaxf(s->seam, 0.25f);
		}
		s->lastGear = p->gear;
	}
	/* Parameters ramp across the buffer to avoid zipper noise. */
	const float inv = 1.0f / (float)count;
	const float dRpm = (p->rpm - s->rpm) * inv;
	const float dLoad = (p->load - s->load) * inv;
	const float dBoost = (p->boost - s->boost) * inv;
	/* Lifting off with pressure in the intake vents it; anti-lag keeps
	 * burning in the exhaust instead, with bangs. */
	const bool blown = p->induction == F3DS_INDUCTION_TURBO ||
		p->induction == F3DS_INDUCTION_TWIN || p->induction == F3DS_INDUCTION_SEQUENTIAL;
	if (blown && s->load > 0.5f && p->load < 0.2f && s->boost > 0.25f)
	{
		s->blowoff = fminf(0.25f + s->boost * 0.25f, 0.8f);
		s->chirp = fmaxf(s->chirp, s->blowoff);
	}

	const float intake = soft(p->intake), exhaust = soft(p->exhaust), cam = soft(p->camshaft);
	const float injectors = soft(p->injectors), pistons = soft(p->pistons);
	const float size = clampf(p->displacementLitres / 5.0f, 0.1f, 1.6f);
	const F3DSEngineKind *kind = engine_kind(p->engineType);
	const bool electric = engine_is_electric(p->engineType);

	const float revDark = 0.40f + 0.60f * clampf((p->rpm - p->idleRpm) / fmaxf(p->maxRpm - p->idleRpm, 1.0f), 0.0f, 1.0f);
	const float cutoff = p->cockpit ? 560.0f : (2400.0f + exhaust * 3000.0f + intake * 1000.0f) * kind->cut * revDark *
		(p->bank ? 0.45f + 0.55f * clampf(p->load, 0.0f, 1.0f) : 1.0f);
	const float aEngine = pole(cutoff, rate);
	const float aWind = pole(p->cockpit ? 450.0f : 900.0f + p->speed * 12.0f, rate);
	/* Tyre noise colour and level per surface. */
	static const float rollCuts[F3DS_SURFACE_COUNT] = { 240.0f, 2600.0f, 700.0f, 1500.0f, 900.0f, 3800.0f };
	static const float rollGains[F3DS_SURFACE_COUNT] = { 0.35f, 0.65f, 0.45f, 0.55f, 0.55f, 0.75f };
	const int surface = (unsigned)p->surface < F3DS_SURFACE_COUNT ? (int)p->surface : 0;
	/* A wet road hisses: brighter and louder, most on asphalt. */
	const float wet = clampf(p->wet, 0.0f, 1.0f) * (surface == F3DS_SURFACE_WATER ? 0.0f : 1.0f);
	const float wetK = surface == F3DS_SURFACE_ASPHALT ? 1.0f : 0.4f;
	const float rollCut = rollCuts[surface] * (1.0f + 1.4f * wet * wetK);
	const float aRoll = pole(p->cockpit ? rollCut * 0.5f : rollCut, rate);
	const float aOut = pole(p->cockpit ? 1100.0f : 9000.0f, rate);

	const float speedN = clampf(p->speed / 60.0f, 0.0f, 1.3f);
	const float windTarget = speedN * speedN * (p->cockpit ? 0.22f : 0.45f);
	const float rollGain = rollGains[surface] * (1.0f + 0.55f * wet * wetK);
	const float rollTarget = p->grounded ? clampf(p->speed / 35.0f, 0.0f, 1.0f) * rollGain : 0.0f;
	const float squealTarget = (p->grounded && p->speed > 3.0f) ?
		clampf(p->slip, 0.0f, 1.0f) * (p->surface == F3DS_SURFACE_ASPHALT ? 0.30f : 0.06f) *
		(1.0f - 0.5f * wet) : 0.0f;
	/* Spray thrown by the tires, and the hiss of a skid on a wet road. */
	const float speedK = clampf(p->speed / 30.0f, 0.0f, 1.3f);
	const float splashTarget = p->grounded ? wet * (speedK * sqrtf(speedK) * 0.26f +
		clampf(p->slip, 0.0f, 1.0f) * (p->speed > 3.0f ? 0.35f : 0.0f) * wetK) : 0.0f;
	/* Sliding on loose ground scrubs and throws stones instead of squealing. */
	const bool loose = surface != F3DS_SURFACE_ASPHALT;
	const float scrubTarget = (p->grounded && loose) ? clampf(p->slip, 0.0f, 1.0f) *
		clampf(p->speed / 6.0f, 0.3f, 1.0f) * 0.9f : 0.0f;
	if (p->impact > 1.0f)
		s->thump = fmaxf(s->thump, clampf(p->impact / 15.0f, 0.1f, 0.9f));

	/* Firing order and the rings of the exhaust and intake for this engine. */
	float angle[ENGINE_PULSES_MAX];
	uint8_t bank[ENGINE_PULSES_MAX];
	const int pulses = engine_firing(p->engineType, p->cylinders, angle, bank);
	const float pulseDecay = expf(-1.0f / (rate * (0.0009f + 0.0007f * size)));
	const float tickDecay = expf(-1.0f / (rate * 0.0004f)), knockDecay = expf(-1.0f / (rate * 0.0012f));
	const float intakeDecay = expf(-1.0f / (rate * 0.0010f));
	const float pipeHz = clampf(175.0f / sqrtf(size + 0.05f) * (1.0f - 0.08f * exhaust), 90.0f, 420.0f);
	const float detune = p->engineType == F3DS_ENGINE_BOXER4 ? 1.14f : p->engineType == F3DS_ENGINE_V8 ? 1.06f : 1.02f;
	float pipeA1[2], pipeA2[2], pipeIn[2];
	for (int b = 0; b < 2; ++b) {
		const float f = pipeHz * (b ? detune : 1.0f);
		const float bw = f * (0.62f - 0.28f * exhaust);
		const float r = expf(-F3DS_PI * bw / rate);
		pipeA1[b] = 2.0f * r * cosf(2.0f * F3DS_PI * f / rate);
		pipeA2[b] = -r * r;
		pipeIn[b] = (1.0f - r) * 2.4f;
	}
	/* The pulse sum grows with the revs and with the number of cylinders; keep the
	 * overall level close to what it always was. */
	const float revTop = clampf((p->rpm - p->idleRpm) / fmaxf(p->maxRpm - p->idleRpm, 1.0f), 0.0f, 1.0f);
	/* Engines grow louder with the revs; many-cylinder engines lose more to the fixed filters. */
	const float level = 0.70f * powf(fmaxf(p->rpm, 600.0f) / 900.0f, 0.05f) * (1.0f + 1.8f * revTop * clampf((float)(pulses - 4) / 4.0f, 0.0f, 1.0f)) * sqrtf(4.0f / (float)(pulses > 0 ? pulses : 4));
	const float bankGain[2] = { 1.0f, p->engineType == F3DS_ENGINE_BOXER4 ? 0.8f : 1.0f };
	const float inHz = clampf(520.0f - 160.0f * size + 260.0f * intake, 300.0f, 900.0f);
	const float inR = expf(-F3DS_PI * inHz * 0.5f / rate);
	const float inA1 = 2.0f * inR * cosf(2.0f * F3DS_PI * inHz / rate), inA2 = -inR * inR;
	const float inIn = (1.0f - inR) * 2.0f;

	/* The muffler drones: a low second resonance, loudest inside the cabin. */
	const float droneHz = clampf(70.0f / sqrtf(size + 0.1f), 45.0f, 150.0f);
	const float droneR = expf(-F3DS_PI * droneHz * 0.35f / rate);
	const float droneA1 = 2.0f * droneR * cosf(2.0f * F3DS_PI * droneHz / rate), droneA2 = -droneR * droneR;
	const float droneIn = (1.0f - droneR) * 1.6f;
	const float aBody = pole(260.0f, rate), aSub = pole(55.0f, rate);
	const float aWob = pole(22.0f, rate), aBandHi = pole(3200.0f, rate), aBandLo = pole(1100.0f, rate);
	const float limitRpm = p->maxRpm * 0.985f;
	const bool atLimit = !electric && p->rpm >= limitRpm && p->load > 0.6f;
	const float treadK = surface == F3DS_SURFACE_ASPHALT ? 1.0f : surface == F3DS_SURFACE_WATER ? 0.0f : 0.18f;

	const float engineVol = clampf(p->engineVolume, 0.0f, 1.0f);
	const float tyreVol = clampf(p->tyreVolume, 0.0f, 1.0f), windVol = clampf(p->windVolume, 0.0f, 1.0f);
	const bool fine = !p->lite;

	for (int i = 0; i < count; ++i) {
		s->rpm += dRpm;
		s->load += dLoad;
		s->boost += dBoost;
		s->shiftDuck *= 1.0f - 9.0f / rate;
		const float load = clampf(s->load * (1.0f - 0.7f * s->shiftDuck), 0.0f, 1.0f);
		/* The rev limiter cuts the fuel in bursts. */
		bool cutting = false;
		if (atLimit) {
			s->limTimer += 15.0f / rate;
			if (s->limTimer >= 1.0f)
				s->limTimer -= 1.0f;
			cutting = s->limTimer < 0.42f;
		} else {
			s->limTimer = 0.5f;
		}
		s->limiter = cutting ? 1.0f : 0.0f;
		const float revN = clampf((s->rpm - p->idleRpm) / fmaxf(p->maxRpm - p->idleRpm, 1.0f), 0.0f, 1.2f);
		const float firing = synth_firing_hz(p, s->rpm);
		const float idleness = clampf(1.0f - revN * 3.0f, 0.0f, 1.0f);
		const float jitter = (0.05f + (0.05f + 0.45f * cam) * idleness) * (0.6f + 0.6f * kind->uneven + 0.4f * kind->beat + 0.5f * kind->sub * 0.3f);

		float e;
		const float n = noise(s);
		if (p->bank && p->bank->bands > 0) {
			/* Sampled engine: the loops already carry the character of
			 * the engine, only the level follows the load. */
			e = engine_bank_sample(p->bank, s->bankPhase, s->rpm, load) * (0.55f + 0.45f * load);
		} else if (electric) {
			/* Inverter whine rising with the speed, nearly silent at a standstill. */
			const float drive = 0.04f + 0.60f * revN + 0.30f * load * revN;
			e = osc(s->phase) * 0.34f + osc(s->phase * 2.0f) * (0.12f + 0.10f * revN) +
				osc(s->phase * 3.0f) * 0.07f * (0.3f + load) + osc(s->phase * 0.25f) * 0.05f;
			e = e * drive + n * 0.012f * drive;
		} else {
			/* Every cylinder fires at its own crank angle and blows a pulse of
			 * pressure into its exhaust bank, which rings like a pipe. */
			const float c0 = s->crank, adv = s->rpm / 120.0f / rate;
			float c1 = c0 + adv;
			const bool wrapped = c1 >= 1.0f;
			if (wrapped)
				c1 -= 1.0f;
			for (int j = 0; j < pulses; ++j) {
				const float at = angle[j];
				const bool fire = wrapped ? (at > c0 || at <= c1) : (at > c0 && at <= c1);
				float in = at + 0.5f;
				if (in >= 1.0f)
					in -= 1.0f;
				const bool breathe = wrapped ? (in > c0 || in <= c1) : (in > c0 && in <= c1);
				if (fire && !cutting) {
					/* Each cylinder fires a little differently. */
					const float cyl = 1.0f + 0.07f * ((float)((j * 37 + 11) & 15) - 7.5f) * (1.0f / 7.5f);
					const float amp = (0.30f + 0.70f * load) * (1.0f + 0.35f * pistons) * (1.0f + jitter * n) * cyl;
					s->exc[bank[j]] += amp * bankGain[bank[j]];
					/* Mechanical ticking is only faintly audible at low revs.
					 * It fades out completely before the engine reaches its upper range. */
					const float clatterFade = 1.0f - clampf(revN / 0.45f, 0.0f, 1.0f);
					if (clatterFade > 0.0f) {
						s->tick = clatterFade;
						if (kind->clatter > 0.0f)
							s->knock = clatterFade;
					}
				}
				if (breathe)
					s->intakeExc += (0.20f + load) * (0.25f + intake * 1.3f) * (1.0f + 0.5f * jitter * n);
			}
			s->crank = c1;
			const float x0 = s->exc[0], x1 = s->exc[1];
			s->exc[0] *= pulseDecay;
			s->exc[1] *= pulseDecay;
			float ring[2];
			for (int b = 0; b < 2; ++b) {
				const float x = b ? x1 : x0;
				const float y = pipeA1[b] * s->pipe[b][0] + pipeA2[b] * s->pipe[b][1] + pipeIn[b] * x;
				s->pipe[b][1] = s->pipe[b][0];
				s->pipe[b][0] = y;
				ring[b] = y;
			}
			e = (ring[0] + ring[1]) * (0.75f + 0.5f * size) + (x0 + x1) * (0.14f + 0.10f * exhaust);
			if (fine) {
				const float dy = droneA1 * s->drone[0] + droneA2 * s->drone[1] + droneIn * (x0 + x1);
				s->drone[1] = s->drone[0];
				s->drone[0] = dy;
				e += dy * (p->cockpit ? 0.45f : 0.28f) * (0.35f + 0.65f * load) / (1.0f + 3.0f * kind->clatter);
			}
			/* Induction: the engine breathing through the intake, a roar when open. */
			const float iy = inA1 * s->intakeRes[0] + inA2 * s->intakeRes[1] + inIn * s->intakeExc;
			s->intakeRes[1] = s->intakeRes[0];
			s->intakeRes[0] = iy;
			s->intakeExc *= intakeDecay;
			e += iy * (0.10f + 0.9f * intake) * (0.25f + 0.75f * load);
			/* Combustion roughness: a rumble, not a hiss. */
			s->lpRough += 0.10f * (n - s->lpRough);
			const float nr = s->lpRough * 3.0f;
			e += nr * (x0 + x1) * (0.05f + load * (0.06f + 0.45f * intake));
			e += nr * (kind->rasp * revN * revN + 0.5f * pistons) * (x0 + x1 + 0.05f) * (0.55f + 0.9f * load);
			/* Keep injector/valvetrain noise subtle; the main firing pulse carries
			 * the engine character. Diesel knock is also heavily restrained. */
			if (s->tick > 0.001f) {
				e += s->lpRough * 0.06f * s->tick * (0.03f + 5.0f * injectors) * (0.5f + revN);
				s->tick *= tickDecay;
			}
			if (s->knock > 0.001f) {
				e += n * s->knock * 0.02f * kind->clatter * (0.45f + 0.55f * load);
				s->knock *= knockDecay;
			}
			/* Overrun pops belong to closed-throttle deceleration, never to
			 * acceleration or the rev limiter. Their character follows the
			 * exhaust and engine parts rather than a fixed generic sample. */
			const float overrun = clampf((0.12f - s->load) / 0.12f, 0.0f, 1.0f);
			const float popRpm = clampf((revN - 0.35f) / 0.55f, 0.0f, 1.0f);
			const float exhaustParts = clampf(0.65f + 0.55f * soft(p->exhaust) +
				0.22f * soft(p->camshaft) + 0.18f * soft(p->injectors) +
				0.10f * soft(p->pistons), 0.55f, 1.45f);
			const float popCharacter = kind->pop * exhaustParts * popRpm;
			const bool overrunActive = !electric && p->speed > 4.0f &&
				overrun > 0.5f && s->shiftDuck < 0.05f && popRpm > 0.0f;
			/* A throttle re-application cancels any pending exhaust transient
			 * immediately; it must not leak into the next acceleration. */
			if (!overrunActive || popCharacter <= 0.001f)
				s->crackle = 0.0f;
			if (overrunActive && kind->pop > 0.0f && s->popWait <= 0.0f &&
				(s->rng & 8191u) == 0u) {
				s->crackle = clampf(0.65f + 0.35f * popRpm, 0.0f, 1.0f);
				/* Freer exhausts and more aggressive valve/fuel setups pop
				 * somewhat more often, but remain intermittent. */
				s->popWait = 0.75f + 0.75f / fmaxf(exhaustParts, 0.55f) +
					0.35f * (1.0f - popRpm);
			}
			s->popWait = fmaxf(0.0f, s->popWait - 1.0f / rate);
			if (s->crackle > 0.001f && overrunActive) {
				/* A dull exhaust thump, coloured by the installed hardware. */
				s->lpPop += 0.09f * (n - s->lpPop);
				e += s->lpPop * s->crackle * popCharacter * 7.0f;
				s->crackle *= 1.0f - 70.0f / rate;
			}
			e *= level;
			/* A small, engine-specific harmonic bed reinforces the firing train.
			 * The weights are tuned per engine family in engines.c; the half-order
			 * and near-order terms add the uneven beat heard on boxer/V engines. */
			float harmonicBed = 0.0f;
			for (int h = 0; h < 5; ++h)
				harmonicBed += kind->harm[h] * osc(s->phase * (float)(h + 1)) / (float)(h + 1);
			const float harmonicGain = (0.012f + 0.020f * load) * (0.25f + 0.75f * revN);
			e += harmonicBed * harmonicGain * level;
			if (kind->sub > 0.0f)
				e += osc(s->subPhase) * kind->sub * harmonicGain * 0.30f * level;
			if (kind->beat > 0.0f)
				e += osc(s->beatPhase) * kind->beat * harmonicGain * 0.22f * level;
		}
		/* A wild camshaft makes the idle lope. */
		const float lope = 1.0f - (0.08f + 0.55f * cam) * clampf(1.0f - revN * 3.0f, 0.0f, 1.0f) *
			(0.5f + 0.5f * osc(s->lopePhase));
		const float loud = (0.20f + 0.46f * load + 0.18f * revN) * (1.0f + 0.35f * exhaust);
		/* A sampled engine already has its lope and loudness: only the
		 * synthesiser applies them again. */
		if (!p->bank)
			e *= loud * lope * 0.42f;
		s->lpEngine += aEngine * (e - s->lpEngine);
		s->lpEngine2 += aEngine * (s->lpEngine - s->lpEngine2);
		float engine = s->lpEngine2;
		if (!electric) {
			/* Nothing below ~55 Hz: a small speaker cannot play it, it only eats headroom and
			 * the pulses of the exhaust carry a steady part that would bias what follows. */
			s->lpSub += aSub * (engine - s->lpSub);
			engine -= s->lpSub;
			/* Power: the low body of the engine is pushed into harmonics that a small
			 * speaker can play, and the whole voice gets a gritty edge that grows with
			 * the load. */
			s->lpBody += aBody * (engine - s->lpBody);
			const float body = s->lpBody;
			const float drive = 0.5f + 0.9f * load;
			engine += body * (0.55f + 0.5f * size) * (0.4f + 0.6f * load) +
				(body * drive / (1.0f + 3.0f * fabsf(body * drive))) * (1.1f + 0.7f * size) * (0.35f + 0.65f * load);
			const float g = (0.9f + 1.6f * load * (0.5f + kind->rasp)) / (1.0f + 4.0f * kind->clatter);
			engine = engine * (1.0f + 0.25f * g) / (1.0f + g * fabsf(engine) * 0.55f) * 0.72f;
		}
		if (!electric && fine) {
			/* Valvetrain and chain whirr, growing with the revs. */
			s->lpMech += 0.30f * (n - s->lpMech);
			engine += (n - s->lpMech) * revN * revN * (0.006f + 0.010f * cam + 0.008f * injectors) * (p->cockpit ? 1.0f : 1.0f);
		}

		if (blown) {
			const float pressure = fmaxf(s->boost, 0.0f);
			const float amount = pressure / (pressure + 0.8f);
			float tone = osc(s->turboPhase);
			if (p->induction == F3DS_INDUCTION_TWIN)
				tone = 0.7f * tone + 0.3f * osc(s->turboPhase * 1.5f);
			float whistle = 900.0f + 2600.0f * amount + 1800.0f * revN;
			/* The second turbo of a sequential pair joins up top. */
			if (p->induction == F3DS_INDUCTION_SEQUENTIAL && revN > 0.45f)
				whistle *= 1.25f;
			/* A pure whistle with a second ring and the rush of air behind it. */
			const float rush = (n - s->lpMech) * amount * revN;
			engine += (tone + 0.25f * osc(s->turboPhase * 2.0f)) * amount * (p->cockpit ? 0.04f : 0.10f) + rush * (p->cockpit ? 0.03f : 0.07f);
			s->turboPhase += fminf(whistle, rate * 0.45f) / rate;
		} else if (p->induction == F3DS_INDUCTION_SUPERCHARGER) {
			/* A blower whines with the crank, louder as the revs rise. */
			const float drive = clampf(revN * 1.2f + load * 0.3f, 0.0f, 1.5f);
			engine += (osc(s->turboPhase) + 0.35f * osc(s->turboPhase * 2.0f)) * drive *
				(p->cockpit ? 0.04f : 0.10f);
			s->turboPhase += fminf(180.0f + 900.0f * drive, rate * 0.45f) / rate;
		}
		/* Anti-lag: unburnt fuel lights in the exhaust while off the throttle. */
		if (p->antiLag && s->load < 0.1f && s->shiftDuck < 0.05f && revN > 0.40f && s->popWait <= 0.0f && (s->rng & 8191u) == 0u) {
			s->bang = 0.9f;
			s->popWait = 0.8f;
		}
		if (s->load > 0.12f)
			s->bang = 0.0f; /* Reapplying throttle ends exhaust afterfire immediately. */
		if (s->bang > 0.001f) {
			s->lpPop += 0.12f * (n - s->lpPop);
			engine += s->lpPop * s->bang * (p->cockpit ? 1.4f : 2.8f);
			s->bang *= 1.0f - 30.0f / rate;
		}
		if (s->blowoff > 0.001f) {
			/* The valve flutters as the pressure leaves, and the wheel slows with a chirp. */
			const float flutter = 0.55f + 0.45f * osc(s->flutterPhase);
			s->flutterPhase += 13.0f / rate;
			if (s->flutterPhase >= 64.0f) s->flutterPhase -= 64.0f;
			s->lpPop += 0.12f * (n - s->lpPop);
			engine += s->lpPop * 3.0f * s->blowoff * flutter * (p->cockpit ? 0.4f : 0.8f);
			s->blowoff *= 1.0f - 9.0f / rate;
		}
		if (s->chirp > 0.001f) {
			engine += osc(s->chirpPhase) * s->chirp * (p->cockpit ? 0.03f : 0.07f);
			s->chirpPhase += (500.0f + 2600.0f * s->chirp) / rate;
			if (s->chirpPhase >= 64.0f) s->chirpPhase -= 64.0f;
			s->chirp *= 1.0f - 5.0f / rate;
		}
		s->hpPrev = n;

		/* Environment: wind, rolling, squeal and impacts. */
		s->wind += (windTarget - s->wind) * 0.002f;
		s->roll += (rollTarget - s->roll) * 0.002f;
		s->squeal += (squealTarget - s->squeal) * 0.003f;
		s->scrub += (scrubTarget - s->scrub) * 0.002f;
		s->splash += (splashTarget - s->splash) * 0.002f;
		s->lpWind += aWind * (noise(s) - s->lpWind);
		float rollNoise = noise(s);
		if ((p->surface == F3DS_SURFACE_GRAVEL || p->surface == F3DS_SURFACE_DIRT) &&
		    (s->rng & 31u) == 0u)
			rollNoise *= 4.0f; /* stones */
		s->lpRoll += aRoll * (rollNoise - s->lpRoll);
		const float windBus = s->lpWind * s->wind;
		float amb = s->lpRoll * (s->roll + s->scrub);
		if (s->splash > 0.001f) {
			const float spray = noise(s);
			s->lpSplash += 0.35f * (spray - s->lpSplash);
			amb += (spray - s->lpSplash) * s->splash * (p->cockpit ? 0.4f : 1.0f);
		}
		if ((surface == F3DS_SURFACE_GRAVEL || surface == F3DS_SURFACE_DIRT) &&
		    (s->rng & 127u) == 1u)
			amb += rollNoise * s->scrub * 0.8f; /* stones hitting the arches */
		/* Squeal: stick-slip wobbles the pitch and the level, with a rubbery hiss on top. */
		s->lpWob += aWob * (n - s->lpWob);
		const float wob = s->lpWob * 4.0f;
		float hiss = 0.0f;
		if (fine) {
			s->lpSq += aBandHi * (n - s->lpSq);
			s->squealNoise += aBandLo * (n - s->squealNoise);
			hiss = 0.9f * (s->lpSq - s->squealNoise);
		}
		amb += (osc(s->squealPhase) + 0.4f * osc(s->squealPhase * 2.02f) + 0.18f * osc(s->squealPhase * 3.01f) +
			hiss) * s->squeal * (1.0f + 0.30f * wob) * (p->cockpit ? 0.5f : 1.0f);
		/* Tread hum, rising with the speed, and the seams of the road. */
		if (fine && treadK > 0.0f && s->roll > 0.001f) {
			amb += osc(s->treadPhase) * s->roll * 0.07f * treadK * (p->cockpit ? 1.4f : 1.0f);
			s->treadPhase += (110.0f + 13.0f * p->speed) / rate;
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
			amb += (s->lpWind * 3.0f + osc(s->lopePhase * 2.5f) * 0.12f) * s->seam * (p->cockpit ? 1.8f : 1.0f);
			s->seam *= 1.0f - 28.0f / rate;
		}
		if (wet > 0.01f && fine) {
			/* Rain drumming on the body: sparse drops over a soft patter. */
			s->lpRain += 0.45f * (noise(s) * ((s->rng & 7u) == 0u ? 3.0f : 0.25f) - s->lpRain);
			amb += s->lpRain * wet * (p->cockpit ? 0.30f : 0.10f);
		}
		amb += s->lpRoll * s->thump * 2.5f + osc(s->lopePhase * 3.0f) * s->thump * 0.35f;
		s->thump *= 1.0f - 12.0f / rate;
		s->whine += (whineTarget - s->whine) * 0.001f;
		if (s->whine > 0.002f)
			amb += osc(s->whinePhase) * s->whine * (p->cockpit ? 0.09f : 0.04f);
		if (s->susp > 0.001f) {
			amb += (s->lpRoll * 1.6f + osc(s->lopePhase * 2.0f) * 0.3f) * s->susp;
			s->susp *= 1.0f - 16.0f / rate;
		}

		const float mixed = engine * engineVol + amb * tyreVol + windBus * windVol;
		s->lpOut += aOut * (mixed - s->lpOut);
		/* Soft clipper: extreme tuning stays loud without harsh wrap-around. */
		const float y = s->lpOut / (1.0f + 0.45f * fabsf(s->lpOut));
		out[i] = (int16_t)(clampf(y, -0.98f, 0.98f) * 32767.0f);

		s->phase += firing / rate;
		s->subPhase += firing * 0.5f / rate;
		s->beatPhase += firing * 1.04f / rate;
		s->lopePhase += (s->rpm / 480.0f) / rate;
		s->whinePhase += (s->rpm / 60.0f) * (p->gear == 0 ? 17.0f : 11.0f) / rate;
		s->squealPhase += (560.0f + 900.0f * clampf(s->squeal * 3.0f, 0.0f, 1.0f) + 3.0f * p->speed) *
			(1.0f + 0.05f * s->lpWob * 4.0f) / rate;
		/* Keep phases small; multiples used above stay continuous. */
		if (s->phase >= 64.0f) s->phase -= 64.0f;
		if (s->subPhase >= 64.0f) s->subPhase -= 64.0f;
		if (s->beatPhase >= 64.0f) s->beatPhase -= 64.0f;
		if (s->lopePhase >= 64.0f) s->lopePhase -= 64.0f;
		if (s->turboPhase >= 64.0f) s->turboPhase -= 64.0f;
		if (s->squealPhase >= 50.0f) s->squealPhase -= 50.0f;
		if (s->whinePhase >= 64.0f) s->whinePhase -= 64.0f;
	}
	s->rpm = p->rpm;
	s->load = p->load;
	s->boost = p->boost;
}
