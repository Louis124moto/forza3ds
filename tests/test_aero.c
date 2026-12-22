#include "test.h"
#include <math.h>
#include <string.h>
#include "aero.h"
#include "catalog.h"
#include "physics.h"

#define DT (1.0f / 60.0f)

typedef struct {
	F3DSVehicleDef def;
	F3DSVehicleState car;
	F3DSInputState in;
} Rig;

static Rig rig(int id)
{
	Rig r;
	memset(&r, 0, sizeof(r));
	catalog_def(id, &r.def);
	r.car.visualModelId = id;
	vehicle_state_reset(&r.car, &r.def, fvec3(0, 0, 0), 0.0f);
	r.in.absEnabled = r.in.tcsEnabled = 1;
	return r;
}

static void step(Rig *r)
{
	physics_step(&r->def, &r->car, &r->in, NULL, DT);
	r->in.gearUp = r->in.gearDown = 0;
}

static float stop_distance(Rig *r, float from)
{
	physics_set_speed(&r->def, &r->car, from);
	r->car.pos = fvec3(0, 0, 0);
	r->in.throttle = 0.0f;
	r->in.brake = 1.0f;
	for (int i = 0; i < 60 * 14 && r->car.speed > 0.5f; ++i)
		step(r);
	return hypotf(r->car.pos.x, r->car.pos.z);
}

static void air_and_heat_laws(void)
{
	CHECK(aero_air_density(0.0f) > 0.99f && aero_air_density(0.0f) < 1.06f);
	CHECK(aero_air_density(1500.0f) < aero_air_density(500.0f));
	CHECK(aero_air_density(100000.0f) >= 0.55f);
	/* Thin air costs a plain engine more than a turbocharged one. */
	const float thin = aero_air_density(3000.0f);
	CHECK(aero_engine_power(thin, F3DS_INDUCTION_NONE) < aero_engine_power(thin, F3DS_INDUCTION_TURBO));
	CHECK(aero_engine_power(thin, F3DS_INDUCTION_NONE) > 0.5f);
	CHECK(fabsf(aero_engine_power(1.0f, F3DS_INDUCTION_NONE) - 1.0f) < 1e-4f);

	for (int t = 0; t < F3DS_TIRE_COUNT; ++t) {
		const float opt = aero_tire_optimum((F3DSTireType)t), win = aero_tire_window((F3DSTireType)t);
		CHECKF(fabsf(aero_tire_factor((F3DSTireType)t, opt) - 1.0f) < 1e-5f, "type %d", t);
		CHECK(aero_tire_factor((F3DSTireType)t, opt - win * 0.5f) < 1.0f);
		CHECK(aero_tire_factor((F3DSTireType)t, opt + win * 0.5f) < 1.0f);
		CHECK(aero_tire_factor((F3DSTireType)t, -50.0f) >= 0.82f - 1e-5f);
		CHECK(aero_tire_factor((F3DSTireType)t, 400.0f) >= 0.82f - 1e-5f);
	}
	/* Slicks need more heat than road tires. */
	CHECK(aero_tire_optimum(F3DS_TIRE_SLICK) > aero_tire_optimum(F3DS_TIRE_ROAD));
	CHECK(aero_brake_factor(40.0f) > 0.999f);
	CHECK(aero_brake_factor(500.0f) < aero_brake_factor(400.0f));
	CHECK(aero_brake_factor(1000.0f) >= 0.5f - 1e-5f);
	CHECK(aero_ambient(1.0f) < aero_ambient(0.0f));
}

static void slipstream(void)
{
	const FVec3 me = fvec3(0, 0, 0);
	/* A car 12 m ahead on the same line, going the same way. */
	const float behind = aero_draft(me, 0.0f, 50.0f, fvec3(0, 0, 12), 0.0f, 50.0f);
	CHECKF(behind > 0.4f && behind <= 1.0f, "%f", behind);
	/* Closer is better than farther. */
	CHECK(aero_draft(me, 0.0f, 50.0f, fvec3(0, 0, 6), 0.0f, 50.0f) >
		aero_draft(me, 0.0f, 50.0f, fvec3(0, 0, 30), 0.0f, 50.0f));
	/* Beside, behind, far ahead, slow, oncoming or well off the line: clean air. */
	CHECK(aero_draft(me, 0.0f, 50.0f, fvec3(4, 0, 12), 0.0f, 50.0f) == 0.0f);
	CHECK(aero_draft(me, 0.0f, 50.0f, fvec3(0, 0, -12), 0.0f, 50.0f) == 0.0f);
	CHECK(aero_draft(me, 0.0f, 50.0f, fvec3(0, 0, 60), 0.0f, 50.0f) == 0.0f);
	CHECK(aero_draft(me, 0.0f, 50.0f, fvec3(0, 0, 12), 0.0f, 8.0f) == 0.0f);
	CHECK(aero_draft(me, 0.0f, 8.0f, fvec3(0, 0, 12), 0.0f, 50.0f) == 0.0f);
	CHECK(aero_draft(me, 0.0f, 50.0f, fvec3(0, 0, 12), F3DS_PI, 50.0f) == 0.0f);
	/* The same holds when both head east. */
	const float east = aero_draft(me, F3DS_PI * 0.5f, 50.0f, fvec3(12, 0, 0), F3DS_PI * 0.5f, 50.0f);
	CHECKF(fabsf(east - behind) < 1e-3f, "%f %f", east, behind);

	/* In the wake a car goes faster for the same power. */
	float top[2];
	for (int k = 0; k < 2; ++k) {
		Rig r = rig(3);
		r.in.throttle = 1.0f;
		for (int i = 0; i < 60 * 80; ++i) {
			r.car.draft = k ? 1.0f : 0.0f;
			step(&r);
		}
		top[k] = r.car.speed;
	}
	CHECKF(top[1] > top[0] * 1.02f, "%f vs %f", top[1], top[0]);
	CHECKF(top[1] < top[0] * 1.2f, "%f vs %f", top[1], top[0]);
}

static void gearbox_tops_out(void)
{
	/* Left in automatic, flat out, a car reaches the speed its power allows
	 * and does not sit in a gear that cannot pull any further. */
	Rig r = rig(9);
	r.in.throttle = 1.0f;
	for (int i = 0; i < 60 * 120; ++i)
		step(&r);
	CHECKF(r.car.speed * 3.6f > 228.0f, "%f", r.car.speed * 3.6f);
	CHECKF(r.car.gear == r.def.gearCount, "gear %d", r.car.gear);
}

static void brakes_heat_and_fade(void)
{
	for (int id = 0; id < F3DS_CAR_COUNT; ++id) {
		Rig r = rig(id);
		const float first = stop_distance(&r, 150.0f / 3.6f);
		CHECKF(r.car.brakeTemp[0] > 120.0f, "car %d: %f", id, r.car.brakeTemp[0]);
		float last = first;
		for (int s = 0; s < 4; ++s) {
			r.in.brake = 0.0f;
			r.in.throttle = 0.4f;
			for (int i = 0; i < 60 * 10; ++i)
				step(&r);
			last = stop_distance(&r, 150.0f / 3.6f);
		}
		/* Repeated hard stops fade the pads, but never throw the car away. */
		CHECKF(last > first * 1.01f && last < first * 1.35f, "car %d: %f -> %f", id, first, last);
		/* A long cool-down restores them. */
		r.in.brake = 0.0f;
		r.in.throttle = 0.5f;
		for (int i = 0; i < 60 * 150; ++i)
			step(&r);
		CHECKF(r.car.brakeTemp[0] < 200.0f, "car %d: %f", id, r.car.brakeTemp[0]);
	}
	/* The front discs, which do most of the braking, run hotter than the rear. */
	Rig r = rig(0);
	stop_distance(&r, 150.0f / 3.6f);
	CHECK(r.car.brakeTemp[0] > r.car.brakeTemp[2]);
}

static float circle_lateral(float tireTemp)
{
	Rig r = rig(0);
	physics_set_speed(&r.def, &r.car, 18.0f);
	for (int i = 0; i < 4; ++i)
		r.car.tireTemp[i] = tireTemp;
	r.in.steer = 0.7f;
	r.in.throttle = 0.35f;
	float sum = 0.0f;
	int n = 0;
	for (int i = 0; i < 60 * 4; ++i) {
		/* Hold the temperature: this measures grip, not heating. */
		for (int k = 0; k < 4; ++k)
			r.car.tireTemp[k] = tireTemp;
		step(&r);
		if (i > 120) {
			sum += fabsf(r.car.accelLat);
			++n;
		}
	}
	return sum / (float)n;
}

static void tires_and_temperature(void)
{
	const float warm = aero_tire_optimum(F3DS_TIRE_ROAD);
	const float lateralWarm = circle_lateral(warm);
	const float lateralCold = circle_lateral(-10.0f);
	CHECKF(lateralWarm > lateralCold * 1.03f, "%f vs %f", lateralWarm, lateralCold);
	CHECKF(lateralWarm < lateralCold * 1.3f, "%f vs %f", lateralWarm, lateralCold);

	/* Driving hard heats the tires; cruising a long time brings them to a
	 * steady warmth; they cool down when parked. */
	Rig r = rig(0);
	const float start = r.car.tireTemp[0];
	physics_set_speed(&r.def, &r.car, 20.0f);
	r.in.steer = 0.5f;
	r.in.throttle = 0.5f;
	for (int i = 0; i < 60 * 40; ++i)
		step(&r);
	CHECKF(r.car.tireTemp[0] > start + 15.0f, "%f -> %f", start, r.car.tireTemp[0]);
	CHECK(r.car.tireTemp[0] < 200.0f);
	const float hot = r.car.tireTemp[0];
	r.in.steer = 0.0f;
	r.in.throttle = 0.0f;
	r.in.brake = 1.0f;
	for (int i = 0; i < 60 * 400; ++i)
		step(&r);
	CHECKF(r.car.tireTemp[0] < hot - 30.0f && r.car.tireTemp[0] < 60.0f,
		"%f -> %f", hot, r.car.tireTemp[0]);

	/* Slicks start with their working temperature still to come. */
	Rig s = rig(5);
	CHECK(s.car.tireTemp[0] < aero_tire_optimum(F3DS_TIRE_SEMISLICK));
}

void test_aero(void)
{
	printf("aero and heat\n");
	air_and_heat_laws();
	slipstream();
	gearbox_tops_out();
	brakes_heat_and_fade();
	tires_and_temperature();
}
