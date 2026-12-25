#include "test.h"
#include <math.h>
#include <string.h>
#include "aero.h"
#include "catalog.h"
#include "damage.h"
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

static float flat_height(const void *ctx, float x, float z) { (void)ctx; (void)x; (void)z; return 0.0f; }
static F3DSSurface flat_surface(const void *ctx, float x, float z) { (void)ctx; (void)x; (void)z; return F3DS_SURFACE_ASPHALT; }

/* The air against the body is what cools: a headwind cools more than a tailwind, a car at
 * speed runs cooler than one at a standstill, and wind slows or helps the car. */
static void wind_cooling(void)
{
	float tire[2], engine[2], speedAfter[2];
	for (int k = 0; k < 2; ++k) {
		F3DSGround g = { .height = flat_height, .surface = flat_surface };
		g.windZ = k == 0 ? -20.0f : 20.0f;   /* the car drives along +z: first a headwind, then a tailwind */
		Rig r = rig(0);
		physics_set_speed(&r.def, &r.car, 30.0f);
		for (int i = 0; i < 4; ++i) {
			r.car.tireTemp[i] = 120.0f;
			r.car.brakeTemp[i] = 300.0f;
		}
		r.car.engineTemp = 100.0f;
		r.in.throttle = 0.35f;
		for (int i = 0; i < 60 * 20; ++i) {
			physics_step(&r.def, &r.car, &r.in, &g, DT);
			r.in.gearUp = r.in.gearDown = 0;
		}
		tire[k] = r.car.tireTemp[0];
		engine[k] = r.car.engineTemp;
		speedAfter[k] = r.car.speed;
	}
	CHECKF(tire[0] < tire[1] - 0.5f, "tires %f (head) vs %f (tail)", tire[0], tire[1]);
	CHECKF(engine[0] < engine[1], "engine %f (head) vs %f (tail)", engine[0], engine[1]);
	CHECKF(speedAfter[0] < speedAfter[1], "speed %f (head) vs %f (tail)", speedAfter[0], speedAfter[1]);
	/* Standing still with the engine hot: cooler when moving on. */
	Rig a = rig(0), b = rig(0);
	a.car.engineTemp = b.car.engineTemp = 105.0f;
	physics_set_speed(&b.def, &b.car, 40.0f);
	a.in.throttle = b.in.throttle = 0.2f;
	a.in.brake = 1.0f;
	for (int i = 0; i < 60 * 15; ++i) {
		step(&a);
		step(&b);
	}
	CHECKF(b.car.engineTemp < a.car.engineTemp, "%f (moving) vs %f (standing)", b.car.engineTemp, a.car.engineTemp);
}

static void engine_heat(void)
{
	CHECK(aero_engine_thermal_power(90.0f, 1.0f) > 0.999f);
	CHECK(aero_engine_thermal_power(130.0f, 1.0f) < 0.8f);
	CHECK(aero_engine_thermal_power(130.0f, 1.0f) >= 0.7f - 1e-4f);
	CHECK(aero_engine_thermal_power(90.0f, 0.2f) < 0.6f);
	CHECK(aero_thermostat(40.0f) < aero_thermostat(100.0f));

	for (int id = 0; id < F3DS_CAR_COUNT; ++id) {
		/* Flat out for three minutes: warm, never in trouble. */
		Rig r = rig(id);
		r.in.throttle = 1.0f;
		for (int i = 0; i < 60 * 180; ++i)
			step(&r);
		CHECKF(r.car.engineTemp > 70.0f && r.car.engineTemp < 105.0f, "car %d: %f", id, r.car.engineTemp);
		CHECKF(r.car.engineHealth > 0.999f, "car %d: %f", id, r.car.engineHealth);
		CHECK(damage_smoke_rate(&r.car) == 0.0f);
	}

	/* A crushed radiator in slow, hard work: it boils and the engine burns. */
	float temp[2], health[2];
	for (int k = 0; k < 2; ++k) {
		Rig r = rig(0);
		if (k)
			r.car.damage[0] = r.car.damage[1] = 0.5f;
		/* The nose damage that matters is the radiator's; tires are pumped by hand. */
		physics_set_speed(&r.def, &r.car, 6.0f);
		r.in.throttle = 1.0f;
		r.in.brake = 0.25f;
		for (int i = 0; i < 60 * 300; ++i) {
			step(&r);
			if (r.car.speed < 3.0f)
				physics_set_speed(&r.def, &r.car, 6.0f);
			r.car.tirePressure[0] = r.car.tirePressure[1] = 1.0f;
		}
		temp[k] = r.car.engineTemp;
		health[k] = r.car.engineHealth;
	}
	CHECKF(temp[1] > temp[0] + 12.0f, "%f vs %f", temp[1], temp[0]);
	CHECKF(health[0] > 0.999f, "%f", health[0]);
	CHECKF(temp[1] > 105.0f, "%f", temp[1]);

	/* Steam only when really hot. */
	Rig s = rig(0);
	s.car.engineTemp = 95.0f;
	CHECK(damage_smoke_rate(&s.car) == 0.0f);
	s.car.engineTemp = 130.0f;
	CHECK(damage_smoke_rate(&s.car) > 6.0f);
}

static void punctures(void)
{
	Rig r = rig(0);
	for (int i = 0; i < 60 * 3; ++i)
		step(&r);
	for (int i = 0; i < 4; ++i)
		CHECK(r.car.tirePressure[i] > 0.999f);
	/* A corner knocked far out of shape bursts its tire. */
	r.car.damage[2] = 0.8f;
	for (int i = 0; i < 60 * 20; ++i)
		step(&r);
	CHECKF(r.car.tirePressure[2] < 0.01f, "%f", r.car.tirePressure[2]);
	CHECK(r.car.tirePressure[0] > 0.999f && r.car.tirePressure[1] > 0.999f && r.car.tirePressure[3] > 0.999f);
	/* Repairs pump it back up. */
	r.car.damage[2] = 0.0f;
	for (int i = 0; i < 60 * 3; ++i)
		step(&r);
	CHECK(r.car.tirePressure[2] > 0.999f);
	/* A flat front tire stops the car later. */
	float dist[2];
	for (int k = 0; k < 2; ++k) {
		Rig b = rig(0);
		if (k)
			for (int w = 0; w < 4; ++w)
				b.car.tirePressure[w] = 0.0f;
		physics_set_speed(&b.def, &b.car, 30.0f);
		b.in.brake = 1.0f;
		for (int i = 0; i < 60 * 12 && b.car.speed > 0.5f; ++i) {
			for (int w = 0; w < 4; ++w)
				if (k)
					b.car.tirePressure[w] = 0.0f;
			step(&b);
		}
		dist[k] = hypotf(b.car.pos.x, b.car.pos.z);
	}
	CHECKF(dist[1] > dist[0] * 1.15f, "%f vs %f", dist[1], dist[0]);
}

static void suspension_shape(void)
{
	/* The strut settles where the weight puts it, with or without rubbers. */
	for (int id = 0; id < F3DS_CAR_COUNT; ++id) {
		Rig r = rig(id);
		for (int i = 0; i < 60 * 4; ++i)
			step(&r);
		CHECKF(fabsf(r.car.compression[0]) < 0.06f && fabsf(r.car.compression[3]) < 0.06f,
			"car %d: %f %f", id, r.car.compression[0], r.car.compression[3]);
		CHECKF(fabsf(r.car.speed) < 0.05f, "car %d: %f", id, r.car.speed);
	}
}

void test_aero(void)
{
	printf("aero and heat\n");
	air_and_heat_laws();
	slipstream();
	gearbox_tops_out();
	brakes_heat_and_fade();
	tires_and_temperature();
	engine_heat();
	wind_cooling();
	punctures();
	suspension_shape();
}
