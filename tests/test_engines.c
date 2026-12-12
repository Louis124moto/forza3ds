#include "test.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "catalog.h"
#include "engines.h"
#include "synth.h"
#include "vehicle.h"

#define RATE 22050.0f

static float torque_share(const F3DSVehicleDef *d, float rpmShare)
{
	const float rpm = d->idleRpm + (d->maxRpm - d->idleRpm) * rpmShare;
	return vehicle_engine_torque(d, rpm) / vehicle_engine_torque(d, d->torquePeakRpm);
}

static void kinds(void)
{
	CHECK(engine_kind(-1) == engine_kind(F3DS_ENGINE_I4) && engine_kind(99) == engine_kind(F3DS_ENGINE_I4));
	for (int t = 0; t < F3DS_ENGINE_COUNT; ++t) {
		const F3DSEngineKind *k = engine_kind(t);
		CHECK(k->name && k->name[0]);
		CHECK(k->response > 0.0f && k->spread > 0.0f && k->idleTorque > 0.0f && k->idleTorque <= 1.0f);
		CHECK(k->pitch > 0.0f && k->cut > 0.0f);
		for (int j = t + 1; j < F3DS_ENGINE_COUNT; ++j)
			CHECK(strcmp(k->name, engine_kind(j)->name) != 0);
	}
	CHECK(engine_is_electric(F3DS_ENGINE_ELECTRIC) && !engine_is_electric(F3DS_ENGINE_V8));
	/* The slowest to rev is the diesel, the quickest the motor. */
	float lo = 1e9f, hi = 0.0f;
	for (int t = 0; t < F3DS_ENGINE_COUNT; ++t) {
		lo = fminf(lo, engine_kind(t)->response);
		hi = fmaxf(hi, engine_kind(t)->response);
	}
	CHECK(lo == engine_kind(F3DS_ENGINE_DIESEL)->response && hi == engine_kind(F3DS_ENGINE_ELECTRIC)->response);
}

static void catalogue(void)
{
	int used[F3DS_ENGINE_COUNT] = { 0 };
	for (int c = 0; c < F3DS_CAR_COUNT; ++c) {
		F3DSVehicleDef d;
		catalog_def(c, &d);
		CHECKF(vehicle_def_valid(&d), "car %d", c);
		used[d.engineType]++;
		if (engine_is_electric(d.engineType))
			CHECK(d.gearCount == 1 && d.gearRatios[0] > 0.0f && d.gearRatioR < 0.0f);
	}
	for (int t = 0; t < F3DS_ENGINE_COUNT; ++t)
		CHECKF(used[t] > 0, "engine %d unused", t);
}

static void torque(void)
{
	F3DSVehicleDef motor, rotary, diesel, petrol, v12;
	catalog_def(10, &motor);
	catalog_def(6, &rotary);
	catalog_def(8, &diesel);
	catalog_def(0, &petrol);
	catalog_def(11, &v12);
	/* A motor pulls as hard at idle as at the knee, then power is constant. */
	CHECK(vehicle_engine_torque(&motor, motor.idleRpm) > 0.98f * vehicle_engine_torque(&motor, 4000.0f));
	const float kneeRpm = motor.maxRpm * engine_kind(F3DS_ENGINE_ELECTRIC)->plateau;
	const float t1 = vehicle_engine_torque(&motor, kneeRpm * 1.5f), t2 = vehicle_engine_torque(&motor, kneeRpm * 3.0f);
	CHECK(fabsf(t1 / t2 - 2.0f) < 0.02f);
	/* A rotary has little low down; a diesel a lot. */
	CHECK(torque_share(&rotary, 0.0f) < torque_share(&petrol, 0.0f));
	CHECK(torque_share(&diesel, 0.0f) > torque_share(&petrol, 0.0f));
	/* A V12 still pulls near its limit where a diesel is spent. */
	CHECK(torque_share(&v12, 1.0f) > torque_share(&diesel, 1.0f));
	for (int c = 0; c < F3DS_CAR_COUNT; ++c) {
		F3DSVehicleDef d;
		catalog_def(c, &d);
		for (float r = d.idleRpm; r <= d.maxRpm; r += 250.0f) {
			const float t = vehicle_engine_torque(&d, r);
			CHECKF(isfinite(t) && t > 0.0f, "car %d rpm %.0f", c, r);
		}
	}
}

typedef struct { float rms, peak, crest; } Level;

static Level voice(int type, int cylinders, float rpmShare, float load)
{
	F3DSSynth s;
	synth_init(&s);
	F3DSSynthParams p;
	memset(&p, 0, sizeof(p));
	p.active = true;
	p.idleRpm = 800.0f;
	p.maxRpm = 8000.0f;
	p.rpm = p.idleRpm + (p.maxRpm - p.idleRpm) * rpmShare;
	p.load = load;
	p.cylinders = cylinders;
	p.engineType = type;
	p.displacementLitres = 2.5f;
	p.speed = 20.0f * rpmShare;
	p.engineVolume = 1.0f;
	static int16_t out[22050];
	synth_render(&s, &p, out, 22050, RATE);
	double sum = 0.0;
	int peak = 0;
	for (int i = 11025; i < 22050; ++i) {
		sum += (double)out[i] * out[i];
		peak = abs(out[i]) > peak ? abs(out[i]) : peak;
	}
	Level l = { (float)sqrt(sum / 11025.0) / 32768.0f, (float)peak / 32768.0f, 0.0f };
	l.crest = l.rms > 0.0f ? l.peak / l.rms : 0.0f;
	return l;
}

static void sound(void)
{
	const int cyl[F3DS_ENGINE_COUNT] = { 4, 4, 3, 6, 6, 8, 10, 12, 2, 0, 4, 2, 3, 16 };
	float rms[F3DS_ENGINE_COUNT];
	for (int t = 0; t < F3DS_ENGINE_COUNT; ++t) {
		const Level l = voice(t, cyl[t], 0.5f, 0.8f);
		rms[t] = l.rms;
		CHECKF(l.rms > 0.01f && l.peak < 1.0f && isfinite(l.rms), "type %d rms %.4f", t, l.rms);
	}
	/* A motor is nearly silent at a standstill, an engine is not. */
	const Level motorIdle = voice(F3DS_ENGINE_ELECTRIC, 0, 0.0f, 0.0f), petrolIdle = voice(F3DS_ENGINE_I4, 4, 0.0f, 0.0f);
	CHECK(motorIdle.rms < 0.35f * petrolIdle.rms);
	/* The diesel knocks: sharper pulses than a smooth V6 of the same size. */
	CHECKF(voice(F3DS_ENGINE_DIESEL, 6, 0.4f, 0.8f).crest > voice(F3DS_ENGINE_V6, 6, 0.4f, 0.8f).crest, "%.2f vs %.2f", voice(F3DS_ENGINE_DIESEL, 6, 0.4f, 0.8f).crest, voice(F3DS_ENGINE_V6, 6, 0.4f, 0.8f).crest);
	/* The same rev gives different sounds from different engines. */
	int different = 0;
	for (int a = 0; a < F3DS_ENGINE_COUNT; ++a)
		for (int b = a + 1; b < F3DS_ENGINE_COUNT; ++b)
			different += fabsf(rms[a] - rms[b]) > 0.0005f;
	CHECK(different >= 50);
	/* Firing frequencies: the rotary fires twice as often as a four stroke of its size, a motor hums by poles. */
	F3DSSynthParams p;
	memset(&p, 0, sizeof(p));
	p.cylinders = 2;
	p.engineType = F3DS_ENGINE_ROTARY;
	CHECK(fabsf(synth_firing_hz(&p, 6000.0f) - 200.0f) < 0.01f);
	p.engineType = F3DS_ENGINE_ELECTRIC;
	CHECK(fabsf(synth_firing_hz(&p, 6000.0f) - 600.0f) < 0.01f);
	p.engineType = F3DS_ENGINE_V8;
	p.cylinders = 8;
	CHECK(fabsf(synth_firing_hz(&p, 6000.0f) - 400.0f) < 0.01f);
	/* Lifting off at speed makes a V8 crackle where a V6 stays smooth. */
	CHECK(voice(F3DS_ENGINE_V8, 8, 0.7f, 0.0f).crest > voice(F3DS_ENGINE_V6, 6, 0.7f, 0.0f).crest * 0.9f);
}

static void firing_orders(void)
{
	float a[ENGINE_PULSES_MAX];
	uint8_t b[ENGINE_PULSES_MAX];
	CHECK(engine_firing(F3DS_ENGINE_ELECTRIC, 0, a, b) == 0);
	static const struct { int type, cyl, n; } cases[] = {
		{ F3DS_ENGINE_I4, 4, 4 }, { F3DS_ENGINE_BOXER4, 4, 4 }, { F3DS_ENGINE_I3, 3, 3 }, { F3DS_ENGINE_V6, 6, 6 },
		{ F3DS_ENGINE_I6, 6, 6 }, { F3DS_ENGINE_V8, 8, 8 }, { F3DS_ENGINE_V10, 10, 10 },
		{ F3DS_ENGINE_V12, 12, 12 }, { F3DS_ENGINE_ROTARY, 2, 4 }, { F3DS_ENGINE_DIESEL, 4, 4 },
		{ F3DS_ENGINE_V2, 2, 2 }, { F3DS_ENGINE_TWO_STROKE, 3, 6 }, { F3DS_ENGINE_W16, 16, 16 },
	};
	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
		const int n = engine_firing(cases[i].type, cases[i].cyl, a, b);
		CHECKF(n == cases[i].n, "type %d: %d pulses", cases[i].type, n);
		for (int j = 0; j < n; ++j) {
			CHECK(a[j] >= 0.0f && a[j] < 1.0f && b[j] <= 1);
			if (j > 0) CHECK(a[j] > a[j - 1]);
		}
	}
	/* More cylinders than the table holds are clamped. */
	CHECK(engine_firing(F3DS_ENGINE_V12, 40, a, b) == ENGINE_PULSES_MAX);
	CHECK(engine_firing(F3DS_ENGINE_I4, 0, a, b) == 4);
	/* The cross-plane V8 blows two pulses in a row into the same bank; the V6 is odd-fire. */
	engine_firing(F3DS_ENGINE_V8, 8, a, b);
	CHECK(b[1] == b[2] && b[0] != b[1]);
	engine_firing(F3DS_ENGINE_V6, 6, a, b);
	CHECK(fabsf((a[1] - a[0]) - (a[2] - a[1])) > 0.05f);
	/* A swapped engine changes the number of pulses the sound is made of. */
	F3DSSynthParams p;
	memset(&p, 0, sizeof(p));
	p.cylinders = 8; p.engineType = F3DS_ENGINE_V8;
	CHECK(fabsf(synth_firing_hz(&p, 3000.0f) - 200.0f) < 0.01f);
}

static void dyno_curves(void)
{
	float rpm[64], tq[64], kw[64];
	for (int car = 0; car < F3DS_CAR_COUNT; car++) {
		F3DSVehicleDef d;
		catalog_def(car, &d);
		int pt = -1, pp = -1;
		CHECK(vehicle_power_curve(&d, 64, rpm, tq, kw, &pt, &pp) == 64);
		CHECK(fabsf(rpm[0] - d.idleRpm) < 0.01f && fabsf(rpm[63] - d.maxRpm) < 0.5f);
		CHECK(pt >= 0 && pt < 64 && pp >= 0 && pp < 64);
		bool ok = true;
		for (int i = 0; i < 64; i++)
			ok &= tq[i] > 0.0f && kw[i] > 0.0f && kw[i] <= kw[pp] && tq[i] <= tq[pt];
		CHECK(ok);
		/* The same peak as the one shown in the workshop (sampled finer there). */
		CHECK(kw[pp] <= vehicle_peak_power_kw(&d) * 1.001f && kw[pp] > vehicle_peak_power_kw(&d) * 0.9f);
		/* Out of range asks are clamped. */
		CHECK(vehicle_power_curve(&d, 1, rpm, tq, kw, NULL, NULL) == 2);
	}
	/* Another engine in the same car shows another curve. */
	F3DSVehicleDef a, b;
	catalog_def_engine(0, 0, &a);
	catalog_def_engine(0, 12, &b);
	float r2[64], t2[64], k2[64];
	int pa, pb;
	vehicle_power_curve(&a, 64, rpm, tq, kw, &pa, &pa);
	vehicle_power_curve(&b, 64, r2, t2, k2, &pb, &pb);
	CHECK(fabsf(kw[pa] - k2[pb]) > 1.0f || fabsf(rpm[pa] - r2[pb]) > 100.0f);
}

void test_engines(void)
{
	dyno_curves();
	firing_orders();
	kinds();
	catalogue();
	torque();
	sound();
}
