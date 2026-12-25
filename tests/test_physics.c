#include "test.h"
#include <math.h>
#include <string.h>
#include "catalog.h"
#include "physics.h"
#include "aero.h"

#define DT (1.0f / 60.0f)

static FQuat quat_roll(float angle)
{
	const FQuat q = { cosf(angle * 0.5f), 0.0f, 0.0f, sinf(angle * 0.5f) };
	return q;
}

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

/* Flat asphalt, no walls. */
static void run(Rig *r, float seconds)
{
	for (int i = 0; i < (int)(seconds / DT + 0.5f); ++i) {
		physics_step(&r->def, &r->car, &r->in, NULL, DT);
		r->in.gearUp = r->in.gearDown = 0;
	}
}

/* Straight line at a given forward speed, in a suitable gear. */
static void launch(Rig *r, float speed, int gear)
{
	physics_set_speed(&r->def, &r->car, speed);
	r->car.gear = gear;
}

static bool finite_state(const F3DSVehicleState *s)
{
	const float v[] = { s->pos.x, s->pos.z, s->vx, s->vz, s->yaw, s->yawRate, s->rpm, s->boost,
		s->pitch, s->roll, s->accelLong, s->accelLat, s->speed, s->lateralSpeed,
		s->wheelLoad[0], s->wheelLoad[1], s->wheelLoad[2], s->wheelLoad[3] };
	for (unsigned i = 0; i < sizeof(v) / sizeof(v[0]); ++i)
		if (!isfinite(v[i])) return false;
	return true;
}

static void definitions(void)
{
	for (int i = 0; i < F3DS_CAR_COUNT; ++i) {
		F3DSVehicleDef d;
		catalog_def(i, &d);
		CHECKF(vehicle_def_valid(&d), "car %d", i);
		CHECKF(vehicle_peak_power_kw(&d) > 40.0f && vehicle_peak_power_kw(&d) < 500.0f, "car %d: %.0f kW", i, vehicle_peak_power_kw(&d));
	}
}

static void rest(void)
{
	for (int i = 0; i < F3DS_CAR_COUNT; ++i) {
		Rig r = rig(i);
		run(&r, 5.0f);
		CHECK(fabsf(r.car.pos.x) < 0.01f && fabsf(r.car.pos.z) < 0.01f);
		CHECK(fabsf(r.car.rpm - r.def.idleRpm) < 1.0f);
		const float total = r.car.wheelLoad[0] + r.car.wheelLoad[1] + r.car.wheelLoad[2] + r.car.wheelLoad[3];
		CHECK(fabsf(total - r.def.mass * F3DS_GRAVITY) < 1.0f);
	}
}

static float time_to_100(int id)
{
	Rig r = rig(id);
	r.in.throttle = 1.0f;
	for (int i = 0; i < 60 * 40; ++i) {
		run(&r, DT);
		if (r.car.speed >= 100.0f / 3.6f)
			return i * DT;
	}
	return 99.0f;
}

static void acceleration(void)
{
	float t[F3DS_CAR_COUNT];
	for (int i = 0; i < F3DS_CAR_COUNT; ++i) {
		t[i] = time_to_100(i);
		printf("  car %d (%s): 0-100 km/h %.2f s\n", i, catalog_info(i)->name, t[i]);
		CHECKF(t[i] > 2.5f && t[i] < 18.0f, "car %d: %f", i, t[i]);
	}
	/* No two cars are the same machine: each pair differs clearly in at least
	 * two of acceleration, mass, peak power and driven axles. */
	for (int i = 0; i < F3DS_CAR_COUNT; ++i)
		for (int j = 0; j < i; ++j) {
			F3DSVehicleDef a, b;
			catalog_def(i, &a);
			catalog_def(j, &b);
			const int differences = (fabsf(t[i] - t[j]) > 0.15f) +
				(fabsf(a.mass - b.mass) > 80.0f) +
				(fabsf(vehicle_peak_power_kw(&a) - vehicle_peak_power_kw(&b)) > 15.0f) +
				(fabsf(a.frontTorqueShare - b.frontTorqueShare) > 0.2f);
			CHECKF(differences >= 2, "cars %d and %d feel identical", i, j);
		}

	/* Longitudinal load transfer: weight moves rearwards, the nose lifts. */
	Rig r = rig(0);
	const float staticRear = r.car.wheelLoad[2] + r.car.wheelLoad[3];
	r.in.throttle = 1.0f;
	run(&r, 1.5f);
	CHECK(r.car.wheelLoad[2] + r.car.wheelLoad[3] > staticRear * 1.05f);
	CHECK(r.car.pitch > 0.003f);
}

static void steering(void)
{
	/* Positive input steers to the driver's right: heading +Z, right is -X. */
	const float speeds[] = { 3.0f, 12.0f, 40.0f };
	for (int s = 0; s < 3; ++s) {
		for (int side = -1; side <= 1; side += 2) {
			Rig r = rig(0);
			launch(&r, speeds[s], 3);
			r.in.steer = (float)side;
			r.in.throttle = 0.3f;
			run(&r, 0.8f);
			CHECKF(r.car.yaw * side < -0.03f, "v=%f side=%d yaw=%f", speeds[s], side, r.car.yaw);
			CHECKF(r.car.pos.x * side < -0.03f, "v=%f side=%d x=%f", speeds[s], side, r.car.pos.x);
		}
	}
	/* Progressive: the wheels need time to reach lock. */
	Rig r = rig(0);
	r.in.steer = 1.0f;
	run(&r, DT);
	CHECK(fabsf(r.car.steerAngle) < r.def.maxSteerAngle * 0.2f);
	run(&r, 1.0f);
	CHECK(fabsf(r.car.steerAngle) > r.def.maxSteerAngle * 0.95f);
	/* Cornering is limited by grip, and the body rolls outwards. */
	for (int id = 0; id < F3DS_CAR_COUNT; ++id) {
		Rig c = rig(id);
		launch(&c, 28.0f, 3);
		c.in.steer = -1.0f; /* left */
		c.in.throttle = 0.4f;
		float peak = 0.0f;
		for (int i = 0; i < 180; ++i) {
			run(&c, DT);
			const float ay = fabsf(c.car.accelLat);
			if (i > 20) peak = fmaxf(peak, ay);
		}
		const float limit = tire_surface_grip(c.def.tireType, F3DS_SURFACE_ASPHALT) * F3DS_GRAVITY;
		CHECKF(peak > 0.55f * limit && peak < 1.35f * limit, "car %d: %f vs %f", id, peak, limit);
		CHECK(finite_state(&c.car));
	}
	Rig c = rig(0);
	launch(&c, 20.0f, 3);
	c.in.steer = -0.5f;
	run(&c, 0.8f);
	CHECK(c.car.roll > 0.005f); /* left turn: leans right */
	CHECK(c.car.wheelLoad[1] > c.car.wheelLoad[0]);
}

static float braking_distance(Rig *r, float speed)
{
	launch(r, speed, 6);
	r->in.throttle = 0.0f;
	r->in.brake = 1.0f;
	r->def.manualTransmission = 1;
	for (int i = 0; i < 60 * 30; ++i) {
		run(r, DT);
		if (r->car.speed < 0.2f)
			break;
	}
	CHECKF(r->car.speed < 0.2f && r->car.speed > -0.2f, "speed %f", r->car.speed);
	run(r, 1.0f);
	CHECK(fabsf(r->car.speed) < 0.05f); /* never pushed backwards */
	return r->car.pos.z;
}

static void braking_and_surfaces(void)
{
	for (int id = 0; id < F3DS_CAR_COUNT; ++id) {
		Rig r = rig(id);
		const float d = braking_distance(&r, 30.0f);
		const float decel = 30.0f * 30.0f / (2.0f * d);
		printf("  car %d: 108-0 km/h in %.1f m (%.2f g)\n", id, d, decel / F3DS_GRAVITY);
		CHECKF(decel > 6.0f && decel < 16.0f, "decel %f", decel);
	}
	Rig abs = rig(0), locked = rig(0);
	locked.in.absEnabled = 0;
	locked.def.brakeForce = abs.def.brakeForce = 30000.0f;
	const float a = braking_distance(&abs, 30.0f);
	launch(&locked, 30.0f, 3);
	locked.in.brake = 1.0f;
	run(&locked, 0.3f);
	CHECK(locked.car.wheelsLocked);
	locked = rig(0);
	locked.in.absEnabled = 0;
	locked.def.brakeForce = 30000.0f;
	const float l = braking_distance(&locked, 30.0f);
	CHECKF(l > a * 1.08f, "abs %f locked %f", a, l);

	/* Tire types against surfaces (grip table drives the simulation). */
	CHECK(tire_surface_grip(F3DS_TIRE_SLICK, F3DS_SURFACE_ASPHALT) >
		tire_surface_grip(F3DS_TIRE_ROAD, F3DS_SURFACE_ASPHALT));
	CHECK(tire_surface_grip(F3DS_TIRE_RALLY, F3DS_SURFACE_GRAVEL) >
		tire_surface_grip(F3DS_TIRE_SLICK, F3DS_SURFACE_GRAVEL) * 1.5f);
	float dist[F3DS_TIRE_COUNT];
	for (int t = 0; t < F3DS_TIRE_COUNT; ++t) {
		Rig r = rig(0);
		r.def.tireType = (F3DSTireType)t;
		r.def.brakeForce = 30000.0f;
		for (int w = 0; w < 4; ++w) /* ready for use: at their working temperature */
			r.car.tireTemp[w] = aero_tire_optimum((F3DSTireType)t);
		dist[t] = braking_distance(&r, 30.0f);
	}
	CHECK(dist[F3DS_TIRE_SLICK] < dist[F3DS_TIRE_SEMISLICK]);
	CHECK(dist[F3DS_TIRE_SEMISLICK] < dist[F3DS_TIRE_SPORT]);
	CHECK(dist[F3DS_TIRE_SPORT] < dist[F3DS_TIRE_ROAD]);
	CHECK(dist[F3DS_TIRE_ROAD] < dist[F3DS_TIRE_OFFROAD]);

	/* Grip also depends on speed. */
	Rig slow = rig(0), fast = rig(0);
	slow.def.brakeForce = fast.def.brakeForce = 30000.0f;
	slow.def.drag = fast.def.drag = 0.0f; /* tires only */
	const float s20 = braking_distance(&slow, 20.0f), s50 = braking_distance(&fast, 50.0f);
	CHECK(2500.0f / (2.0f * s50) < 400.0f / (2.0f * s20) * 1.02f);
}

static void gearbox(void)
{
	/* Rev limiter: first gear has a top speed. */
	Rig r = rig(0);
	r.def.manualTransmission = 1;
	r.in.throttle = 1.0f;
	run(&r, 20.0f);
	const float ratio = r.def.gearRatios[0] * r.def.finalDrive;
	const float vmax = r.def.maxRpm / 60.0f * 2.0f * F3DS_PI * r.def.wheelRadius / ratio;
	CHECKF(r.car.speed < vmax * 1.03f && r.car.speed > vmax * 0.9f, "%f vs %f", r.car.speed, vmax);
	CHECK(r.car.revLimited && r.car.rpm <= r.def.maxRpm);
	r.in.gearUp = 1;
	run(&r, 3.0f);
	CHECK(r.car.gear == 2 && r.car.speed > vmax * 1.05f);

	/* Automatic: up through the box, then down again. */
	Rig a = rig(0);
	a.in.throttle = 1.0f;
	int highest = 1;
	for (int i = 0; i < 60 * 30; ++i) {
		run(&a, DT);
		if (a.car.gear > highest) highest = a.car.gear;
	}
	CHECKF(highest >= 4, "highest %d", highest);
	a.in.throttle = 0.0f;
	a.in.brake = 0.4f;
	for (int i = 0; i < 60 * 20 && a.car.speed > 2.0f; ++i) run(&a, DT);
	CHECKF(a.car.gear == 1, "gear %d at %f", a.car.gear, a.car.speed);

	/* Automatic reverse: brake pedal at rest, accelerator brakes. */
	Rig b = rig(0);
	b.in.brake = 1.0f;
	run(&b, 3.0f);
	CHECK(b.car.gear == 0 && b.car.speed < -2.0f && b.car.pos.z < -2.0f);
	b.in.brake = 0.0f;
	b.in.throttle = 1.0f;
	run(&b, 4.0f);
	CHECK(b.car.gear == 1 && b.car.speed > 2.0f);

	/* Steering in reverse turns the other way, like a real car. */
	Rig rv = rig(0);
	rv.in.brake = 0.6f;
	rv.in.steer = 1.0f;
	run(&rv, 2.0f);
	const float rearX = rv.car.pos.x - sinf(rv.car.yaw) * rv.def.wheelBase * rv.def.weightFront;
	CHECKF(rv.car.yaw > 0.05f && rearX < -0.05f, "yaw %f rear x %f", rv.car.yaw, rearX);

	/* Manual reverse: shift down from first at rest. */
	Rig m = rig(0);
	m.def.manualTransmission = 1;
	m.in.gearDown = 1;
	run(&m, 0.5f);
	CHECK(m.car.gear == 0);
	m.in.throttle = 0.6f;
	run(&m, 2.0f);
	CHECK(m.car.speed < -1.0f);
	m.in.throttle = 0.0f;
	m.in.brake = 1.0f;
	run(&m, 3.0f);
	m.in.gearUp = 1;
	run(&m, 0.5f);
	CHECK(m.car.gear == 1);

	/* Ratios and gear count change performance. */
	Rig shortf = rig(0), longf = rig(0);
	shortf.def.finalDrive = 4.6f;
	longf.def.finalDrive = 2.4f;
	shortf.in.throttle = longf.in.throttle = 1.0f;
	run(&shortf, 3.0f);
	run(&longf, 3.0f);
	CHECK(shortf.car.speed > longf.car.speed * 1.1f);
	Rig one = rig(0);
	one.def.gearCount = 1;
	one.in.throttle = 1.0f;
	run(&one, 25.0f);
	CHECK(one.car.gear == 1 && one.car.speed < vmax * 1.03f);
	Rig ten = rig(0);
	ten.def.gearCount = F3DS_MAX_GEARS;
	ten.def.torqueBase = 900.0f;
	ten.in.throttle = 1.0f;
	run(&ten, 40.0f);
	CHECK(ten.car.gear > 6 && finite_state(&ten.car));
}

static void slides(void)
{
	/* Handbrake: the rear steps out; releasing it recovers. */
	Rig plain = rig(0), hand = rig(0);
	launch(&plain, 18.0f, 3);
	launch(&hand, 18.0f, 3);
	plain.in.steer = hand.in.steer = -0.7f;
	hand.in.handbrake = 1;
	float maxPlain = 0.0f, maxHand = 0.0f, slip = 0.0f;
	for (int i = 0; i < 60; ++i) {
		run(&plain, DT);
		run(&hand, DT);
		maxPlain = fmaxf(maxPlain, fabsf(plain.car.lateralSpeed));
		maxHand = fmaxf(maxHand, fabsf(hand.car.lateralSpeed));
		slip = fmaxf(slip, hand.car.slip[1]);
	}
	CHECKF(maxHand > maxPlain * 1.5f && slip > 0.4f, "%f %f %f", maxHand, maxPlain, slip);
	CHECK(fabsf(hand.car.yaw) > fabsf(plain.car.yaw));
	hand.in.handbrake = 0;
	hand.in.steer = 0.0f;
	run(&hand, 5.0f);
	CHECKF(fabsf(hand.car.yawRate) < 0.05f && fabsf(hand.car.lateralSpeed) < 0.3f,
		"%f %f", hand.car.yawRate, hand.car.lateralSpeed);

	/* Power oversteer without traction control on a powerful rear drive car. */
	Rig aided = rig(3), raw = rig(3);
	raw.in.tcsEnabled = 0;
	launch(&aided, 12.0f, 2);
	launch(&raw, 12.0f, 2);
	aided.in.steer = raw.in.steer = -0.8f;
	aided.in.throttle = raw.in.throttle = 1.0f;
	float spin = 0.0f;
	float drift = 0.0f, grip = 0.0f;
	for (int i = 0; i < 90; ++i) {
		run(&aided, DT);
		run(&raw, DT);
		spin = fmaxf(spin, raw.car.wheelSpin);
		drift = fmaxf(drift, fabsf(raw.car.lateralSpeed));
		grip = fmaxf(grip, fabsf(aided.car.lateralSpeed));
	}
	CHECKF(spin > 0.2f && drift > grip * 1.15f, "spin %f drift %f grip %f", spin, drift, grip);
	CHECK(aided.car.wheelSpin < 0.01f);
	/* A rear-heavy brake bias and front-limited setups change the balance. */
	Rig front = rig(2); /* front drive: power understeer */
	front.in.tcsEnabled = 0;
	launch(&front, 14.0f, 2);
	front.in.steer = -1.0f;
	Rig coast = front;
	front.in.throttle = 1.0f;
	run(&front, 1.5f);
	run(&coast, 1.5f);
	CHECKF(fabsf(front.car.yaw) < fabsf(coast.car.yaw) * 1.05f, "%f %f", front.car.yaw, coast.car.yaw);
}

static void tuning(void)
{
	/* Every engine part adds torque at high revs, with no ceiling. */
	F3DSVehicleDef base;
	catalog_def(0, &base);
	const float rpm = 6200.0f, stock = vehicle_engine_torque(&base, rpm);
	for (int part = 0; part < 5; ++part) {
		F3DSVehicleDef d = base;
		int *level[5] = { &d.intakeLevel, &d.exhaustLevel, &d.camshaftLevel, &d.injectorLevel, &d.pistonLevel };
		*level[part] = 2;
		const float two = vehicle_engine_torque(&d, rpm);
		*level[part] = 40;
		/* A camshaft moves the power band up: compare the best torque. */
		float best = 0.0f;
		for (float n = 1000.0f; n < 40000.0f; n += 250.0f)
			best = fmaxf(best, vehicle_engine_torque(&d, n));
		CHECKF(two > stock && best > two, "part %d", part);
	}
	F3DSVehicleDef turbo = base;
	turbo.inductionType = F3DS_INDUCTION_TURBO;
	turbo.turboBoostBar = 1.0f;
	CHECK(vehicle_engine_torque(&turbo, rpm) > stock * 1.4f);
	turbo.turboBoostBar = 30.0f;
	CHECK(vehicle_engine_torque(&turbo, rpm) > stock * 10.0f);

	/* The turbo spools: response lags behind the pedal. */
	Rig t = rig(1);
	launch(&t, 15.0f, 2);
	t.in.throttle = 1.0f;
	run(&t, DT * 3);
	const float early = t.car.boost;
	run(&t, 2.0f);
	CHECK(early < t.def.turboBoostBar * 0.5f && t.car.boost > t.def.turboBoostBar * 0.8f);

	/* A change made in the workshop acts on the very next step. */
	Rig a = rig(0), b = rig(0);
	a.in.throttle = b.in.throttle = 1.0f;
	run(&a, 2.0f);
	run(&b, 2.0f);
	CHECK(memcmp(&a.car, &b.car, sizeof(a.car)) == 0); /* deterministic */
	launch(&a, 30.0f, 4);
	launch(&b, 30.0f, 4);
	b.def.torqueBase *= 1.5f;
	run(&a, DT);
	run(&b, DT);
	CHECK(b.car.vz > a.car.vz);

	/* Suspension: stiffer springs roll less, damping calms the body. */
	Rig soft = rig(0), stiff = rig(0);
	for (int i = 0; i < 2; ++i) {
		soft.def.springRate[i] = 16000.0f;
		stiff.def.springRate[i] = 90000.0f;
	}
	launch(&soft, 18.0f, 3);
	launch(&stiff, 18.0f, 3);
	soft.in.steer = stiff.in.steer = -0.5f;
	run(&soft, 2.0f);
	run(&stiff, 2.0f);
	CHECKF(soft.car.roll > stiff.car.roll * 2.0f, "%f %f", soft.car.roll, stiff.car.roll);
	Rig loose = rig(0), damped = rig(0);
	for (int i = 0; i < 2; ++i) {
		loose.def.damperCompression[i] = loose.def.damperRebound[i] = 200.0f;
		damped.def.damperCompression[i] = damped.def.damperRebound[i] = 9000.0f;
	}
	loose.car.orient = damped.car.orient = quat_roll(0.05f);
	float swingLoose = 0.0f, swingDamped = 0.0f;
	for (int i = 0; i < 120; ++i) {
		run(&loose, DT);
		run(&damped, DT);
		if (i > 30) {
			swingLoose = fmaxf(swingLoose, fabsf(loose.car.roll));
			swingDamped = fmaxf(swingDamped, fabsf(damped.car.roll));
		}
	}
	CHECKF(swingLoose > swingDamped * 3.0f, "%f %f", swingLoose, swingDamped);
	/* Compression and rebound act separately in pitch. */
	Rig comp = rig(0), reb = rig(0);
	comp.def.damperCompression[1] = 9000.0f;
	reb.def.damperRebound[1] = 9000.0f;
	comp.in.throttle = reb.in.throttle = 1.0f;
	run(&comp, 0.25f);
	run(&reb, 0.25f);
	CHECK(fabsf(comp.car.pitch - reb.car.pitch) > 1e-5f);
	Rig tall = rig(0), low = rig(0);
	tall.def.rideHeight[0] = tall.def.rideHeight[1] = 0.35f;
	low.def.rideHeight[0] = low.def.rideHeight[1] = 0.08f;
	launch(&tall, 18.0f, 3);
	launch(&low, 18.0f, 3);
	tall.in.steer = low.in.steer = -0.4f;
	run(&tall, 1.5f);
	run(&low, 1.5f);
	CHECK(tall.car.roll > low.car.roll * 1.15f);

	/* Differential lock helps traction out of a corner. */
	Rig open = rig(3), locked = rig(3);
	open.def.diffRearLock = 0.0f;
	locked.def.diffRearLock = 1.0f;
	open.in.tcsEnabled = locked.in.tcsEnabled = 1;
	launch(&open, 15.0f, 2);
	launch(&locked, 15.0f, 2);
	open.in.steer = locked.in.steer = -0.8f;
	open.in.throttle = locked.in.throttle = 1.0f;
	run(&open, 1.2f);
	run(&locked, 1.2f);
	const float vo = hypotf(open.car.vx, open.car.vz), vl = hypotf(locked.car.vx, locked.car.vz);
	CHECKF(vl > vo + 0.1f, "open %f locked %f", vo, vl);
	/* Torque split changes the drive behaviour. */
	Rig rwd = rig(1), fwd = rig(1);
	rwd.def.frontTorqueShare = 0.0f;
	fwd.def.frontTorqueShare = 1.0f;
	launch(&rwd, 10.0f, 2);
	launch(&fwd, 10.0f, 2);
	rwd.in.tcsEnabled = fwd.in.tcsEnabled = 0;
	rwd.in.throttle = fwd.in.throttle = 1.0f;
	rwd.in.steer = fwd.in.steer = -0.7f;
	run(&rwd, 1.5f);
	run(&fwd, 1.5f);
	CHECK(fabsf(rwd.car.yaw - fwd.car.yaw) > 0.05f);
	Rig c0 = rig(1), c1 = rig(1);
	c0.def.diffCenterLock = 0.0f;
	c1.def.diffCenterLock = 1.0f;
	c0.in.tcsEnabled = c1.in.tcsEnabled = 0;
	c0.def.torqueBase = c1.def.torqueBase = 600.0f; /* enough to spin an axle */
	c0.in.throttle = c1.in.throttle = 1.0f;
	run(&c0, 1.5f);
	run(&c1, 1.5f);
	const float open0 = fabsf(c0.car.wheelOmega[0] + c0.car.wheelOmega[1] -
		c0.car.wheelOmega[2] - c0.car.wheelOmega[3]);
	const float locked1 = fabsf(c1.car.wheelOmega[0] + c1.car.wheelOmega[1] -
		c1.car.wheelOmega[2] - c1.car.wheelOmega[3]);
	CHECKF(open0 > 4.0f && locked1 < 1.0f, "axle speed gap: open %f locked %f", open0, locked1);
}

/* Test grounds: one surface everywhere, plus optional shapes. */
typedef struct {
	F3DSSurface left, right; /* x > 0 and x < 0 */
	float slope;             /* height gained per metre along +Z */
	float ramp;              /* height of a kicker from z = 30 to z = 42 */
	float water;
} Field;

static float field_height(const void *ctx, float x, float z)
{
	const Field *f = ctx;
	(void)x;
	float h = f->slope * z;
	if (f->ramp > 0.0f && z >= 30.0f && z <= 42.0f)
		h += f->ramp * (z - 30.0f) / 12.0f;
	return h;
}

static F3DSSurface field_surface(const void *ctx, float x, float z)
{
	const Field *f = ctx;
	(void)z;
	return x > 0.0f ? f->left : f->right;
}

static float field_water(const void *ctx, float x, float z)
{
	(void)x;
	(void)z;
	return ((const Field *)ctx)->water;
}

static Field field(F3DSSurface surface)
{
	const Field f = { surface, surface, 0.0f, 0.0f, -1000.0f };
	return f;
}

static void run_on(Rig *r, const Field *f, float seconds)
{
	const F3DSGround g = { f, field_height, field_surface, field_water, 0.0f, 0.0f, 0.0f };
	for (int i = 0; i < (int)(seconds / DT + 0.5f); ++i) {
		physics_step(&r->def, &r->car, &r->in, &g, DT);
		r->in.gearUp = r->in.gearDown = 0;
	}
}

static Rig on_field(int id, const Field *f, float speed, int gear)
{
	Rig r = rig(id);
	const F3DSGround g = { f, field_height, field_surface, field_water, 0.0f, 0.0f, 0.0f };
	physics_place(&r.def, &r.car, &g, fvec3(0.0f, 0.0f, 0.0f), 0.0f);
	physics_set_speed(&r.def, &r.car, speed);
	r.car.gear = gear;
	return r;
}

static float stop_on(F3DSSurface surface, int abs)
{
	const Field f = field(surface);
	Rig r = on_field(0, &f, 25.0f, 4);
	r.def.manualTransmission = 1;
	r.in.absEnabled = abs;
	r.in.brake = 1.0f;
	for (int i = 0; i < 60 * 30 && r.car.speed > 0.3f; ++i)
		run_on(&r, &f, DT);
	return r.car.pos.z;
}

static void loose_ground(void)
{
	/* Braking takes far longer off the road. */
	const float road = stop_on(F3DS_SURFACE_ASPHALT, 1);
	const float gravel = stop_on(F3DS_SURFACE_GRAVEL, 1);
	const float grass = stop_on(F3DS_SURFACE_GRASS, 1);
	printf("  90-0 km/h: asphalt %.1f m, gravel %.1f m, grass %.1f m\n", road, gravel, grass);
	CHECK(gravel > road * 1.25f && grass > road * 1.5f);

	/* The same corner: on loose ground the car slides and runs wide. */
	float drift[3], turn[3];
	const F3DSSurface kinds[3] = { F3DS_SURFACE_ASPHALT, F3DS_SURFACE_GRAVEL, F3DS_SURFACE_GRASS };
	for (int k = 0; k < 3; ++k) {
		const Field f = field(kinds[k]);
		Rig r = on_field(0, &f, 20.0f, 3);
		r.in.steer = -1.0f;
		r.in.throttle = 0.3f;
		drift[k] = 0.0f;
		for (int i = 0; i < 120; ++i) {
			run_on(&r, &f, DT);
			drift[k] = fmaxf(drift[k], fabsf(r.car.lateralSpeed));
		}
		turn[k] = r.car.yaw;
		CHECK(finite_state(&r.car));
		/* Letting go: the car gathers itself up. */
		r.in.steer = 0.0f;
		r.in.throttle = 0.0f;
		run_on(&r, &f, 5.0f);
		CHECKF(fabsf(r.car.lateralSpeed) < 0.5f, "surface %d still sliding %f", k, r.car.lateralSpeed);
	}
	printf("  corner at 72 km/h: sideways %.1f / %.1f / %.1f m/s, heading %.2f / %.2f / %.2f rad\n",
		drift[0], drift[1], drift[2], turn[0], turn[1], turn[2]);
	CHECK(drift[1] > drift[0] * 1.5f && drift[2] > drift[0] * 1.3f);
	CHECK(turn[2] < turn[0]);

	/* Power on grass spins the driven wheels and swings the tail. */
	const Field lawn = field(F3DS_SURFACE_GRASS), tar = field(F3DS_SURFACE_ASPHALT);
	Rig a = on_field(3, &lawn, 8.0f, 2), b = on_field(3, &tar, 8.0f, 2);
	a.in.tcsEnabled = b.in.tcsEnabled = 0;
	a.in.throttle = b.in.throttle = 0.45f;
	a.in.steer = b.in.steer = -0.4f;
	float slideA = 0.0f, slideB = 0.0f, spin = 0.0f;
	for (int i = 0; i < 150; ++i) {
		run_on(&a, &lawn, DT);
		run_on(&b, &tar, DT);
		slideA = fmaxf(slideA, fabsf(a.car.lateralSpeed));
		slideB = fmaxf(slideB, fabsf(b.car.lateralSpeed));
		spin = fmaxf(spin, a.car.wheelSpin);
	}
	CHECKF(spin > 0.5f && slideA > slideB, "spin %f slide %f / %f", spin, slideA, slideB);

	/* Grip differs from side to side: hard braking pulls to the grippy side. */
	Field split = field(F3DS_SURFACE_GRASS);
	split.right = F3DS_SURFACE_ASPHALT; /* x < 0: the driver's right */
	Rig s = on_field(0, &split, 20.0f, 3);
	s.in.brake = 1.0f;
	run_on(&s, &split, 0.8f);
	CHECKF(s.car.yaw < -0.03f, "split yaw %f", s.car.yaw);
	CHECK(s.car.wheelSurface[0] != s.car.wheelSurface[1] || fabsf(s.car.pos.x) > 0.7f);
}

static void jumps(void)
{
	Field f = field(F3DS_SURFACE_ASPHALT);
	f.ramp = 1.6f;
	Rig r = on_field(0, &f, 22.0f, 3);
	r.in.throttle = 0.5f;
	const float weight = r.def.mass * F3DS_GRAVITY;
	float air = 0.0f, top = 0.0f, hit = 0.0f, load = 0.0f, takeoffPitch = 0.0f, landingPitch = 0.0f;
	float vy0 = 0.0f, t0 = 0.0f, vy1 = 0.0f, t1 = 0.0f;
	bool flew = false;
	for (int i = 0; i < 360; ++i) {
		run_on(&r, &f, DT);
		const F3DSVehicleState *c = &r.car;
		if (c->airborne) {
			if (!flew) {
				takeoffPitch = c->pitch;
				vy0 = c->vy;
				t0 = i * DT;
				flew = true;
			}
			if (c->airTime > air) {
				air = c->airTime;
				landingPitch = c->pitch;
				vy1 = c->vy;
				t1 = i * DT;
			}
		}
		top = fmaxf(top, c->pos.y);
		if (flew) {
			hit = fmaxf(hit, c->impact);
			load = fmaxf(load, c->wheelLoad[0] + c->wheelLoad[1] + c->wheelLoad[2] + c->wheelLoad[3]);
		}
	}
	printf("  jump: %.2f s in the air, apex %.2f m, landing %.1f m/s, %.1f g on the wheels, "
		"pitch %.2f -> %.2f\n", air, top, hit, load / weight, takeoffPitch, landingPitch);
	CHECK(flew && air > 0.35f && air < 2.0f);
	CHECK(top > 1.6f && top < 4.0f);
	/* Free flight: only gravity (and a little drag) acts. */
	const float g = (vy0 - vy1) / (t1 - t0);
	CHECKF(g > 8.8f && g < 10.4f, "gravity %f", g);
	/* The nose drops after the lip, then the suspension takes the landing. */
	CHECK(landingPitch < takeoffPitch - 0.03f);
	CHECK(hit > 2.0f && load > weight * 1.6f);
	CHECK(!r.car.airborne && quat_basis(r.car.orient).y.y > 0.95f && r.car.pos.y < 0.1f);

	/* Spinning the wheels in the air raises the nose, braking them lowers it. */
	Rig up = rig(0), down = rig(0);
	physics_set_speed(&up.def, &up.car, 20.0f);
	up.car.pos.y = 30.0f;
	up.car.gear = 2;
	down = up;
	up.in.throttle = 1.0f;
	down.in.brake = 1.0f;
	down.in.absEnabled = 0;
	run(&up, 1.0f);
	run(&down, 1.0f);
	CHECKF(up.car.airborne && down.car.airborne && up.car.pitch > down.car.pitch + 0.02f,
		"%f %f", up.car.pitch, down.car.pitch);
	/* A drop falls like any object. */
	Rig drop = rig(0);
	drop.car.pos.y = 10.0f;
	run(&drop, 1.0f);
	CHECKF(fabsf(drop.car.pos.y - (10.0f - 0.5f * F3DS_GRAVITY)) < 0.25f, "y %f", drop.car.pos.y);
	run(&drop, 6.0f); /* bent dampers let it bounce for a while */
	CHECK(!drop.car.airborne && finite_state(&drop.car) && fabsf(drop.car.pos.y) < 0.1f);

	/* Rolled over: the car comes to rest, then is set back on its wheels. */
	Rig roll = rig(0);
	roll.car.pos.y = 1.5f;
	roll.car.orient = quat_roll(2.9f);
	run(&roll, 1.0f);
	CHECKF(quat_basis(roll.car.orient).y.y < 0.0f && roll.car.pos.y > -0.2f, "not on roof");
	run(&roll, 4.0f);
	CHECK(quat_basis(roll.car.orient).y.y > 0.98f && roll.car.wheelContact[0]);
}

static void slopes_and_water(void)
{
	Field hill = field(F3DS_SURFACE_ASPHALT);
	hill.slope = 0.15f;
	Rig held = on_field(0, &hill, 0.0f, 1), loose = on_field(0, &hill, 0.0f, 1);
	held.def.manualTransmission = loose.def.manualTransmission = 1;
	held.in.handbrake = 1;
	run_on(&held, &hill, 6.0f);
	run_on(&loose, &hill, 6.0f);
	CHECKF(fabsf(held.car.pos.z) < 0.05f, "parked car moved %f", held.car.pos.z);
	CHECKF(loose.car.pos.z < -5.0f, "free car only rolled %f", loose.car.pos.z);
	CHECK(held.car.pitch > 0.1f);

	Field lake = field(F3DS_SURFACE_WATER);
	lake.water = 1.0f;
	Rig wet = on_field(0, &lake, 20.0f, 3), dry = on_field(0, &hill, 20.0f, 3);
	run_on(&wet, &lake, 2.0f);
	run_on(&dry, &hill, 2.0f);
	CHECK(wet.car.speed < 4.0f && wet.car.submerged > 1.0f && dry.car.submerged == 0.0f);
}

static void abuse(void)
{
	/* Absurd but valid setups and random inputs stay finite. */
	unsigned seed = 12345u;
	for (int trial = 0; trial < 40; ++trial) {
		Rig r = rig(trial % F3DS_CAR_COUNT);
		if (trial & 1) {
			r.def.torqueBase = 20000.0f;
			r.def.inductionType = F3DS_INDUCTION_TURBO;
			r.def.turboBoostBar = 50.0f;
			r.def.maxRpm = 60000.0f;
		}
		if (trial & 2) {
			r.def.springRate[0] = r.def.springRate[1] = 1e7f;
			r.def.damperRebound[0] = 1e6f;
			r.def.brakeForce = 1e6f;
		}
		if (trial & 4) {
			r.def.finalDrive = 40.0f;
			r.def.tireGrip = 20.0f;
			r.def.rideHeight[1] = 5.0f;
		}
		if (trial & 8) {
			r.def.finalDrive = 0.5f;
			r.def.springRate[0] = 6000.0f;
			r.def.tireGrip = 0.2f;
		}
		CHECK(vehicle_def_valid(&r.def));
		bool ok = true;
		for (int i = 0; i < 1200 && ok; ++i) {
			if (i % 40 == 0) {
				seed = seed * 1664525u + 1013904223u;
				r.in.throttle = (seed >> 8) & 1;
				r.in.brake = (seed >> 9) & 1;
				r.in.handbrake = (seed >> 10) & 1;
				r.in.steer = (float)((int)((seed >> 11) % 21) - 10) / 10.0f;
				r.in.gearUp = (seed >> 16) & 1;
				r.in.gearDown = (seed >> 17) & 1;
				r.in.absEnabled = (seed >> 18) & 1;
				r.in.tcsEnabled = (seed >> 19) & 1;
				r.def.manualTransmission = (seed >> 20) & 1;
			}
			run(&r, DT);
			ok = finite_state(&r.car) && fabsf(r.car.yawRate) < 60.0f && fabsf(r.car.speed) < 2000.0f;
		}
		CHECKF(ok, "trial %d yawRate %f speed %f", trial, r.car.yawRate, r.car.speed);
	}
	/* Bad time steps are ignored. */
	Rig r = rig(0);
	const F3DSVehicleState before = r.car;
	physics_step(&r.def, &r.car, &r.in, NULL, NAN);
	physics_step(&r.def, &r.car, &r.in, NULL, -1.0f);
	CHECK(memcmp(&before, &r.car, sizeof(before)) == 0);
}

/* ---- Handling without hidden help, driving aids, loose ground, landings. */

/* All aids off. */
static Rig bare(int id)
{
	Rig r = rig(id);
	r.in.absEnabled = r.in.tcsEnabled = r.in.escEnabled = 0;
	return r;
}

static float front_slip(const F3DSVehicleState *s) { return 0.5f * (fabsf(s->slipLat[0]) + fabsf(s->slipLat[1])); }
static float rear_slip(const F3DSVehicleState *s) { return 0.5f * (fabsf(s->slipLat[2]) + fabsf(s->slipLat[3])); }

static bool same_motion(const F3DSVehicleState *a, const F3DSVehicleState *b)
{
	return !memcmp(&a->pos, &b->pos, sizeof(a->pos)) && !memcmp(&a->orient, &b->orient, sizeof(a->orient)) &&
		!memcmp(&a->omega, &b->omega, sizeof(a->omega)) && a->vx == b->vx && a->vz == b->vz &&
		!memcmp(a->wheelOmega, b->wheelOmega, sizeof(a->wheelOmega)) && a->steerAngle == b->steerAngle;
}

static void speed_steering(void)
{
	F3DSVehicleDef d;
	catalog_def(0, &d);
	CHECK(physics_steering_lock(&d, 0.0f) == d.maxSteerAngle);
	float last = d.maxSteerAngle;
	for (float v = 2.0f; v < 90.0f; v += 2.0f) {
		const float lock = physics_steering_lock(&d, v);
		/* Tire-limited up to about 60 km/h: shrinking; faster, the old range. */
		CHECK(lock > 0.1f);
		if (v <= 16.0f)
			CHECK(lock < last);
		else if (v >= 25.0f)
			CHECK(lock > 0.19f);
		CHECK(lock == physics_steering_lock(&d, -v));
		last = lock;
	}
	/* The road wheels depend on the stick and the speed only: not on the
	 * surface, nor on how the car slides or spins. */
	const Field grass = field(F3DS_SURFACE_GRASS);
	for (int aids = 0; aids < 2; ++aids) {
		Rig straight = bare(0), sliding = bare(0), onGrass = on_field(0, &grass, 20.0f, 3);
		onGrass.in.absEnabled = onGrass.in.tcsEnabled = 0;
		straight.in.escEnabled = sliding.in.escEnabled = onGrass.in.escEnabled = aids;
		launch(&straight, 20.0f, 3);
		launch(&sliding, 20.0f, 3);
		sliding.car.vx = 7.0f;
		sliding.car.omega.y = -0.9f;
		straight.in.steer = sliding.in.steer = onGrass.in.steer = -0.6f;
		run(&straight, 0.5f);
		run(&sliding, 0.5f);
		run_on(&onGrass, &grass, 0.5f);
		const Rig *all[3] = { &straight, &sliding, &onGrass };
		for (int i = 0; i < 3; ++i) {
			const float asked = 0.6f * physics_steering_lock(&all[i]->def, all[i]->car.speed);
			/* A car that is sliding may turn the wheels further, to catch it;
			 * otherwise the same stick gives the same angle. */
			if (i == 1)
				CHECKF(all[i]->car.steerAngle >= asked - 0.004f, "car %d: %f asked %f", i,
					all[i]->car.steerAngle, asked);
			else
				CHECKF(fabsf(all[i]->car.steerAngle - asked) < 0.004f, "car %d: %f asked %f", i,
					all[i]->car.steerAngle, asked);
		}
		/* Hands off in a slide: no automatic counter-steer. */
		sliding.in.steer = 0.0f;
		sliding.car.vx = 8.0f;
		run(&sliding, 1.0f);
		CHECKF(sliding.car.steerAngle == 0.0f, "wheels moved by themselves: %f", sliding.car.steerAngle);
	}
	/* Less angle for the same stick at high speed. */
	Rig slow = bare(0), fast = bare(0);
	launch(&slow, 8.0f, 2);
	launch(&fast, 40.0f, 5);
	slow.in.steer = fast.in.steer = -0.8f;
	run(&slow, 0.7f);
	run(&fast, 0.7f);
	CHECK(slow.car.steerAngle > fast.car.steerAngle * 1.5f && fast.car.steerAngle > 0.1f);
}

/* Steady cornering at a held speed; returns the mean lateral acceleration. */
static float corner(Rig *r, float speed, float stick, float *radiusRatio)
{
	launch(r, speed, 3);
	r->in.steer = -stick;
	float ay = 0.0f, ratio = 0.0f;
	int n = 0;
	for (int i = 0; i < 150; ++i) {
		r->in.throttle = clampf((speed - r->car.speed) * 0.4f + 0.15f, 0.0f, 0.7f);
		run(r, DT);
		if (i >= 90) {
			ay += fabsf(r->car.accelLat);
			ratio += r->car.yawRate /
				(r->car.speed * tanf(r->car.steerAngle) / r->def.wheelBase);
			++n;
		}
	}
	if (radiusRatio) *radiusRatio = ratio / n;
	return ay / n;
}

static void understeer_and_saturation(void)
{
	/* Asking for more than the front tires have: the car runs wide. */
	for (int id = 0; id < F3DS_CAR_COUNT; id += 5) {
		Rig r = bare(id);
		float ratio;
		corner(&r, 25.0f, 1.0f, &ratio);
		CHECKF(ratio < 0.75f && ratio > 0.05f, "car %d follows %f of the demand", id, ratio);
		CHECKF(front_slip(&r.car) > rear_slip(&r.car), "car %d: %f %f", id,
			front_slip(&r.car), rear_slip(&r.car));
		CHECK(!r.car.escActive && !r.car.tcsActive && !r.car.absActive);
	}
	/* Lateral grip builds up with the demand, reaches the limit and fades
	 * gently: no cliff between two neighbouring stick positions. */
	float ay[11], best = 0.0f;
	for (int k = 1; k <= 10; ++k) {
		Rig r = bare(0);
		ay[k] = corner(&r, 25.0f, 0.1f * k, NULL);
		best = fmaxf(best, ay[k]);
		if (k > 1)
			CHECKF(ay[k] > ay[k - 1] * 0.85f, "step %d: %f after %f", k, ay[k], ay[k - 1]);
	}
	printf("  lateral g by stick: %.2f %.2f %.2f %.2f %.2f %.2f\n", ay[1] / F3DS_GRAVITY,
		ay[2] / F3DS_GRAVITY, ay[4] / F3DS_GRAVITY, ay[6] / F3DS_GRAVITY, ay[8] / F3DS_GRAVITY,
		ay[10] / F3DS_GRAVITY);
	CHECK(ay[1] < 0.6f * best && ay[3] > ay[1] * 1.5f && best < 1.4f * F3DS_GRAVITY);
}

/* A slide provoked by a short pull on the handbrake in a bend. */
static Rig provoke(int esc, float throttle)
{
	Rig r = bare(3);
	r.in.escEnabled = esc;
	launch(&r, 20.0f, 3);
	r.in.steer = -0.7f;
	r.in.throttle = throttle;
	run(&r, 0.3f);
	r.in.handbrake = 1;
	run(&r, 0.6f);
	r.in.handbrake = 0;
	return r;
}

static void oversteer_and_countersteer(void)
{
	/* Power oversteer on a rear drive car: the tail comes round. */
	Rig power = bare(3), coast;
	launch(&power, 12.0f, 2);
	power.in.steer = -1.0f;
	run(&power, 0.5f);
	coast = power;
	power.in.throttle = 1.0f;
	float ps = 0.0f, cs = 0.0f;
	for (int i = 0; i < 90; ++i) {
		run(&power, DT);
		run(&coast, DT);
		ps = fmaxf(ps, rear_slip(&power.car) - front_slip(&power.car));
		cs = fmaxf(cs, rear_slip(&coast.car) - front_slip(&coast.car));
	}
	CHECKF(ps > cs + 0.05f && fabsf(power.car.yaw) > fabsf(coast.car.yaw), "%f %f", ps, cs);

	/* Same slide, two drivers: one keeps the wheel turned into the bend, one
	 * counter-steers by hand. Only the second catches it. */
	Rig held = provoke(0, 0.0f), caught = held;
	CHECKF(rear_slip(&held.car) > 0.15f, "no slide: %f", rear_slip(&held.car));
	float heldTurn = 0.0f, caughtTurn = 0.0f;
	const float yaw0 = held.car.yaw;
	for (int i = 0; i < 90; ++i) {
		const float slide = atan2f(caught.car.lateralSpeed, fmaxf(caught.car.speed, 1.0f));
		/* Point the front wheels where the car is going (stick right = -). */
		const float lock = physics_steering_lock(&caught.def, caught.car.speed);
		caught.in.steer = -clampf((slide - 0.15f * caught.car.yawRate) / lock, -1.0f, 1.0f);
		run(&held, DT);
		run(&caught, DT);
		heldTurn = fmaxf(heldTurn, fabsf(wrap_angle(held.car.yaw - yaw0)));
		caughtTurn = fmaxf(caughtTurn, fabsf(wrap_angle(caught.car.yaw - yaw0)));
	}
	printf("  slide: held %.2f rad, counter-steered %.2f rad, final yaw rates %.2f / %.2f\n",
		heldTurn, caughtTurn, held.car.yawRate, caught.car.yawRate);
	CHECKF(caughtTurn < heldTurn * 0.75f, "%f %f", caughtTurn, heldTurn);
	CHECK(fabsf(caught.car.yawRate) < 0.35f);
}

static void driving_aids(void)
{
	/* Each aid acts only when on, whatever the others are. */
	for (int mask = 0; mask < 8; ++mask) {
		Rig r = rig(3);
		r.in.absEnabled = mask & 1;
		r.in.tcsEnabled = (mask >> 1) & 1;
		r.in.escEnabled = (mask >> 2) & 1;
		r.def.brakeForce = 30000.0f;
		bool abs = false, tcs = false, esc = false;
		launch(&r, 9.0f, 1);
		r.in.throttle = 1.0f;
		r.in.steer = -1.0f;
		for (int i = 0; i < 420; ++i) {
			if (i == 150) { r.in.steer = 0.8f; r.in.handbrake = 1; }
			if (i == 175) r.in.handbrake = 0;
			if (i == 280) { r.in.throttle = 0.0f; r.in.brake = 1.0f; r.in.steer = 0.0f; }
			run(&r, DT);
			abs |= r.car.absActive;
			tcs |= r.car.tcsActive;
			esc |= r.car.escActive;
			if (!r.in.escEnabled) CHECK(r.car.escCut == 0.0f);
		}
		CHECKF(abs == ((mask & 1) != 0) && tcs == ((mask & 2) != 0) && esc == ((mask & 4) != 0),
			"mask %d: %d %d %d", mask, abs, tcs, esc);
	}

	/* Stability control only takes engine torque away. Off the accelerator
	 * there is none to take: the car moves exactly as without it, so no brake
	 * and no force is ever added. */
	Rig off = provoke(0, 0.0f), on = provoke(1, 0.0f);
	CHECK(same_motion(&off.car, &on.car));
	for (int i = 0; i < 120; ++i) {
		off.in.steer = on.in.steer = i < 60 ? 0.7f : -0.2f;
		run(&off, DT);
		run(&on, DT);
		CHECK(!on.car.escActive);
	}
	CHECK(same_motion(&off.car, &on.car));
	/* Same under braking: the wheels get the pedal's torque and no more. */
	off.in.brake = on.in.brake = 0.7f;
	run(&off, 1.0f);
	run(&on, 1.0f);
	CHECK(same_motion(&off.car, &on.car));

	/* On the throttle it cuts the engine and the slide stays smaller. */
	Rig wild = provoke(0, 0.8f), calm = provoke(1, 0.8f);
	wild.in.steer = calm.in.steer = -1.0f;
	wild.in.throttle = calm.in.throttle = 1.0f;
	float ws = 0.0f, cs = 0.0f;
	bool acted = false;
	for (int i = 0; i < 120; ++i) {
		run(&wild, DT);
		run(&calm, DT);
		ws += fabsf(wild.car.lateralSpeed);
		cs += fabsf(calm.car.lateralSpeed);
		acted |= calm.car.escActive;
		CHECK(!wild.car.escActive);
	}
	printf("  throttle slide, sideways: %.1f m/s without ESC, %.1f with\n", ws / 120, cs / 120);
	CHECKF(acted && cs < ws * 0.85f, "%f %f", cs, ws);
	/* Driving gently it never interferes. */
	Rig gentle = rig(0);
	gentle.in.escEnabled = 1;
	gentle.in.throttle = 0.35f;
	for (int i = 0; i < 600; ++i) {
		gentle.in.steer = 0.15f * sinf(i * 0.02f);
		run(&gentle, DT);
		CHECKF(!gentle.car.escActive, "frame %d", i);
	}
	/* No ABS means no intervention: the wheels lock. */
	Rig locked = bare(0);
	locked.def.brakeForce = 30000.0f;
	launch(&locked, 25.0f, 4);
	locked.in.brake = 1.0f;
	run(&locked, 0.4f);
	CHECK(locked.car.wheelsLocked && !locked.car.absActive);
}

static void ruts_and_digging(void)
{
	float low[F3DS_SURFACE_COUNT], high[F3DS_SURFACE_COUNT], mean[F3DS_SURFACE_COUNT];
	for (int s = 0; s < F3DS_SURFACE_COUNT; ++s) {
		low[s] = high[s] = mean[s] = 0.0f;
		float prev = physics_surface_relief((F3DSSurface)s, 0.0f, 3.3f);
		for (int i = 1; i < 4000; ++i) {
			const float h = physics_surface_relief((F3DSSurface)s, i * 0.1f, 3.3f + i * 0.031f);
			low[s] = fminf(low[s], h);
			high[s] = fmaxf(high[s], h);
			mean[s] += fabsf(h - prev) / 4000.0f;
			prev = h;
		}
	}
	CHECK(low[F3DS_SURFACE_ASPHALT] == 0.0f && high[F3DS_SURFACE_ASPHALT] == 0.0f);
	CHECKF(low[F3DS_SURFACE_DIRT] < -0.035f && low[F3DS_SURFACE_SAND] < -0.025f, "%f %f",
		low[F3DS_SURFACE_DIRT], low[F3DS_SURFACE_SAND]);
	/* Gravel is a fine chatter, sand a long swell. */
	CHECK(mean[F3DS_SURFACE_GRAVEL] > 1.5f * mean[F3DS_SURFACE_SAND] * 0.5f);
	CHECK(mean[F3DS_SURFACE_GRASS] > 0.0005f);

	/* Bumps and ruts load the four wheels unevenly and nudge the car. */
	float shake[F3DS_SURFACE_COUNT], drift[F3DS_SURFACE_COUNT], coast[F3DS_SURFACE_COUNT];
	for (int s = F3DS_SURFACE_ASPHALT; s <= F3DS_SURFACE_SAND; ++s) {
		const Field f = field((F3DSSurface)s);
		Rig r = on_field(0, &f, 14.0f, 2);
		shake[s] = drift[s] = 0.0f;
		for (int i = 0; i < 180; ++i) {
			run_on(&r, &f, DT);
			shake[s] += fabsf(r.car.compression[0] - r.car.compression[1]) / 180.0f;
			drift[s] = fmaxf(drift[s], fabsf(r.car.pos.x));
		}
		coast[s] = r.car.speed;
	}
	printf("  loose: strut difference %.1f / %.1f / %.1f / %.1f / %.1f mm\n", shake[0] * 1000,
		shake[1] * 1000, shake[2] * 1000, shake[3] * 1000, shake[4] * 1000);
	CHECK(shake[0] < 0.0002f && drift[0] < 0.01f);
	for (int s = F3DS_SURFACE_GRAVEL; s <= F3DS_SURFACE_SAND; ++s)
		CHECKF(shake[s] > 0.0015f && drift[s] > 0.01f, "surface %d: %f %f", s, shake[s], drift[s]);
	CHECK(coast[4] < coast[2] && coast[2] < coast[1] && coast[1] < coast[0]);

	/* Spinning wheels dig into sand; rolling gets them out again. */
	const Field sand = field(F3DS_SURFACE_SAND), road = field(F3DS_SURFACE_ASPHALT);
	Rig spin = on_field(3, &sand, 0.0f, 1), firm = on_field(3, &road, 0.0f, 1);
	spin.in.tcsEnabled = firm.in.tcsEnabled = 0;
	spin.in.throttle = firm.in.throttle = 1.0f;
	run_on(&spin, &sand, 2.5f);
	run_on(&firm, &road, 2.5f);
	const float dug = fmaxf(spin.car.dig[2], spin.car.dig[3]);
	CHECKF(dug > 0.25f && firm.car.dig[2] == 0.0f, "%f %f", dug, firm.car.dig[2]);
	/* A light foot, helped by traction control, digs less. */
	Rig soft = on_field(3, &sand, 0.0f, 1);
	soft.in.throttle = 1.0f;
	run_on(&soft, &sand, 2.5f);
	CHECKF(fmaxf(soft.car.dig[2], soft.car.dig[3]) < dug * 0.6f, "%f %f", soft.car.dig[2], dug);
	spin.in.throttle = 0.3f;
	spin.in.tcsEnabled = 1;
	const float z = spin.car.pos.z;
	run_on(&spin, &sand, 8.0f);
	CHECKF(spin.car.pos.z > z + 10.0f && spin.car.dig[2] < 0.1f, "stuck: %f %f",
		spin.car.pos.z - z, spin.car.dig[2]);
}

static float worst(const F3DSVehicleState *s)
{
	return fmaxf(fmaxf(s->damage[0], s->damage[1]), fmaxf(s->damage[2], s->damage[3]));
}

static Rig dropped(float height, float roll, float speed)
{
	Rig r = bare(0);
	launch(&r, speed, 3);
	r.car.pos.y = height;
	r.car.orient = quat_roll(roll);
	return r;
}

static void landings(void)
{
	/* In flight: no force from the ground, the wheels drop to full droop. */
	Rig r = dropped(8.0f, 0.0f, 20.0f);
	float last = 0.0f;
	run(&r, DT);
	CHECK(r.car.airborne);
	float first = r.car.compression[0];
	last = first;
	for (int i = 0; i < 20; ++i) {
		run(&r, DT);
		CHECK(r.car.airborne && r.car.compression[0] <= last);
		for (int w = 0; w < 4; ++w)
			CHECK(r.car.wheelLoad[w] == 0.0f && r.car.slipAmount[w] == 0.0f);
		last = r.car.compression[0];
	}
	CHECKF(last < first - 0.05f, "%f %f", first, last);
	/* Steering in the air moves the wheels, not the car. */
	Rig steer = dropped(8.0f, 0.0f, 20.0f), still = steer;
	steer.in.steer = -1.0f;
	run(&steer, 0.5f);
	run(&still, 0.5f);
	CHECK(steer.car.vx == still.car.vx && steer.car.vz == still.car.vz &&
		steer.car.omega.y == still.car.omega.y && steer.car.steerAngle > 0.1f);

	/* A small hop is harmless; a big drop bends the car. */
	Rig hop = dropped(0.6f, 0.0f, 15.0f), big = dropped(4.5f, 0.0f, 15.0f);
	run(&hop, 3.0f);
	run(&big, 3.0f);
	printf("  landings: 0.6 m damage %.2f, 4.5 m damage %.2f\n", worst(&hop.car), worst(&big.car));
	CHECKF(worst(&hop.car) == 0.0f, "%f", worst(&hop.car));
	CHECKF(worst(&big.car) > 0.2f, "%f", worst(&big.car));
	/* A landing on one side hurts that side most and throws the car off
	 * line, with nothing to straighten it. */
	Rig tilted = dropped(2.6f, 0.45f, 22.0f);
	float turn = 0.0f;
	for (int i = 0; i < 150; ++i) {
		run(&tilted, DT);
		turn = fmaxf(turn, fabsf(tilted.car.yaw));
	}
	const float left = tilted.car.damage[0] + tilted.car.damage[2];
	const float right = tilted.car.damage[1] + tilted.car.damage[3];
	printf("  tilted landing: damage %.2f left, %.2f right, heading moved %.2f rad\n",
		left, right, turn);
	CHECKF(fabsf(left - right) > 0.05f && turn > 0.015f, "%f %f %f", left, right, turn);

	/* A bent corner pulls the car, and stays bent while driving. */
	Rig bent = bare(0), sound = bare(0);
	launch(&bent, 15.0f, 3);
	launch(&sound, 15.0f, 3);
	bent.car.damage[0] = 0.8f;
	run(&bent, 3.0f);
	run(&sound, 3.0f);
	CHECKF(bent.car.pos.x > 0.5f && fabsf(sound.car.pos.x) < 0.01f, "pull %f", bent.car.pos.x);
	CHECK(bent.car.damage[0] == 0.8f);
	/* Putting the car back on the road repairs it. */
	physics_place(&bent.def, &bent.car, NULL, bent.car.pos, 0.0f);
	CHECK(worst(&bent.car) == 0.0f);
	/* Standing a rolled car back up does not. */
	Rig roll = bare(0);
	roll.car.pos.y = 1.5f;
	roll.car.orient = quat_roll(2.9f);
	roll.car.damage[1] = 0.5f;
	run(&roll, 5.0f);
	CHECK(quat_basis(roll.car.orient).y.y > 0.98f && roll.car.damage[1] >= 0.5f);

	/* Deterministic, jumps and all. */
	Rig a = dropped(3.0f, 0.3f, 18.0f), b = a;
	run(&a, 4.0f);
	run(&b, 4.0f);
	CHECK(!memcmp(&a.car, &b.car, sizeof(a.car)));
}

/* ---- The air on the body, the tilt of the tread, the trail behind it. */

static float axle_load(const F3DSVehicleState *s, int axle)
{
	return axle == F3DS_FRONT ? s->wheelLoad[0] + s->wheelLoad[1] :
		s->wheelLoad[2] + s->wheelLoad[3];
}

static void air_and_tread(void)
{
	/* The lean a bent corner has: outwards, symmetrically, and nowhere else. */
	F3DSVehicleState bent;
	memset(&bent, 0, sizeof(bent));
	CHECK(vehicle_camber(&bent, 0) == 0.0f && vehicle_camber(&bent, 3) == 0.0f);
	CHECK(vehicle_camber(&bent, 4) == 0.0f);
	bent.damage[0] = bent.damage[1] = bent.damage[2] = bent.damage[3] = 1.0f;
	CHECKF(vehicle_camber(&bent, 0) > 0.0f && vehicle_camber(&bent, 2) > 0.0f,
		"left %f %f", vehicle_camber(&bent, 0), vehicle_camber(&bent, 2));
	CHECKF(vehicle_camber(&bent, 1) < 0.0f && vehicle_camber(&bent, 3) < 0.0f,
		"right %f %f", vehicle_camber(&bent, 1), vehicle_camber(&bent, 3));
	CHECKF(vehicle_camber(&bent, 0) == -vehicle_camber(&bent, 1) &&
		vehicle_camber(&bent, 2) == -vehicle_camber(&bent, 3), "asymmetric");

	/* Downforce grows with the square of the speed and presses exactly the
	 * share of it that the balance puts on the front axle. No drag, no rolling
	 * resistance: both cars keep their speed and differ only in the air. */
	Rig aero = rig(3), plain = rig(3);
	plain.def.downforce = 0.0f;
	aero.def.drag = aero.def.rollResist = plain.def.drag = plain.def.rollResist = 0.0f;
	launch(&aero, 40.0f, 5);
	launch(&plain, 40.0f, 5);
	run(&aero, 1.5f);
	run(&plain, 1.5f);
	const float df = aero.def.downforce * aero.car.speed * aero.car.speed;
	const float front = axle_load(&aero.car, F3DS_FRONT) - axle_load(&plain.car, F3DS_FRONT);
	const float rear = axle_load(&aero.car, F3DS_REAR) - axle_load(&plain.car, F3DS_REAR);
	printf("  downforce: %.0f N at %.1f m/s, front +%.0f, rear +%.0f (balance %.2f)\n",
		df, aero.car.speed, front, rear, aero.def.aeroBalance);
	CHECKF(fabsf(front + rear - df) < 0.20f * df, "%f %f %f", front, rear, df);
	CHECKF(fabsf(front - aero.def.aeroBalance * df) < 0.15f * df, "%f %f", front, df);
	CHECKF(fabsf(axle_load(&plain.car, F3DS_FRONT) + axle_load(&plain.car, F3DS_REAR) -
		plain.def.mass * F3DS_GRAVITY) < 0.05f * plain.def.mass * F3DS_GRAVITY, "weight");

	/* The side of the body is shoved by the air it crosses: in flight, with
	 * no tire to hold it, sliding sideways bleeds off half again as fast as
	 * flying straight ahead. */
	Rig sideways = bare(0), ahead = bare(0);
	sideways.car.pos.y = ahead.car.pos.y = 30.0f;
	sideways.car.vx = 20.0f;
	ahead.car.vz = 20.0f;
	run(&sideways, 1.0f);
	run(&ahead, 1.0f);
	const float sideLoss = 20.0f - sideways.car.vx;
	const float aheadLoss = 20.0f - ahead.car.vz;
	printf("  side air: lost %.3f m/s sideways, %.3f m/s ahead\n", sideLoss, aheadLoss);
	CHECKF(sideLoss > aheadLoss * 1.3f, "%f %f", sideLoss, aheadLoss);

	/* The anti-roll bar ties the two sides of an axle together: the same
	 * bend rolls the body less with it than without. */
	Rig bar = bare(0), open = bare(0);
	open.def.antiRoll[0] = open.def.antiRoll[1] = 0.0f;
	launch(&bar, 20.0f, 4);
	launch(&open, 20.0f, 4);
	bar.in.steer = open.in.steer = 1.0f;
	bar.in.throttle = open.in.throttle = 0.3f;
	run(&bar, 2.5f);
	run(&open, 2.5f);
	printf("  anti-roll: bar roll %.3f rad, open bar %.3f rad\n",
		fabsf(bar.car.roll), fabsf(open.car.roll));
	CHECKF(fabsf(open.car.roll) > fabsf(bar.car.roll) * 1.1f, "%f %f",
		open.car.roll, bar.car.roll);

	/* A body held leaning on its springs pushes the car the way it leans:
	 * the wheels point straight ahead, so only the camber of the tread can
	 * do that. The attitude is reset every step so no roll-rate transient
	 * sweeps the contact patches sideways. */
	Rig flat = bare(0), lean = bare(0);
	launch(&flat, 25.0f, 4);
	launch(&lean, 25.0f, 4);
	float still = 0.0f, pushed = 0.0f;
	for (int i = 0; i < 60; ++i) {
		lean.car.orient = quat_roll(0.06f);
		lean.car.omega = fvec3(0.0f, 0.0f, 0.0f);
		run(&flat, DT);
		run(&lean, DT);
		/* What each car feels sideways beyond the gravity its lean tilts
		 * into: only the tread's camber can add to it. */
		still = fmaxf(still, fabsf(flat.car.accelLat -
			F3DS_GRAVITY * sinf(flat.car.roll)));
		pushed = fminf(pushed, lean.car.accelLat - F3DS_GRAVITY * sinf(lean.car.roll));
	}
	printf("  camber thrust: extra lateral accel flat %.3f, leaning %.3f m/s^2, "
		"drift %.3f m, vx %.3f\n", still, pushed,
		lean.car.pos.x - flat.car.pos.x, lean.car.vx - flat.car.vx);
	CHECKF(pushed < still - 0.10f, "%f %f", pushed, still);
	CHECKF(lean.car.vx < flat.car.vx - 0.02f, "vx %f", lean.car.vx - flat.car.vx);
	CHECKF(lean.car.pos.x < flat.car.pos.x - 0.02f, "drift %f",
		lean.car.pos.x - flat.car.pos.x);

	/* The pneumatic trail damps the yaw: the same gentle bend is taken with
	 * less of it when the tread drags behind the contact patch, and a long
	 * trail (four times the car's own) damps clearly more. Slow cornering
	 * keeps the slip small, and with it the trail near its full length. */
	Rig trail = bare(0), cut = bare(0), wide = bare(0);
	cut.def.tireTrail = 0.0f;
	wide.def.tireTrail = 0.20f;
	launch(&trail, 25.0f, 4);
	launch(&cut, 25.0f, 4);
	launch(&wide, 25.0f, 4);
	trail.in.steer = cut.in.steer = wide.in.steer = 0.35f;
	trail.in.throttle = cut.in.throttle = wide.in.throttle = 0.3f;
	run(&trail, 2.5f);
	run(&cut, 2.5f);
	run(&wide, 2.5f);
	printf("  aligning torque: yaw rate %.4f with trail, %.4f without, %.4f with a wide one\n",
		trail.car.yawRate, cut.car.yawRate, wide.car.yawRate);
	CHECKF(fabsf(trail.car.yawRate) < fabsf(cut.car.yawRate), "%f %f",
		trail.car.yawRate, cut.car.yawRate);
	CHECKF(fabsf(wide.car.yawRate) < fabsf(trail.car.yawRate) * 0.97f, "%f %f",
		wide.car.yawRate, trail.car.yawRate);

	/* A bent corner has lost travel: it hangs less when the wheel is off
	 * the ground. */
	Rig hung = dropped(2.0f, 0.0f, 0.0f), hungBent = hung;
	hungBent.car.damage[0] = 1.0f;
	run(&hung, 0.4f);
	run(&hungBent, 0.4f);
	printf("  bent travel: droop sound %.3f m, bent %.3f m\n",
		hung.car.compression[0], hungBent.car.compression[0]);
	CHECKF(hungBent.car.compression[0] > hung.car.compression[0] + 0.02f,
		"%f %f", hungBent.car.compression[0], hung.car.compression[0]);

	/* And it reaches the bump stop sooner on a hard landing. */
	Rig land = dropped(1.5f, 0.0f, 0.0f), landBent = land;
	landBent.car.damage[0] = 1.0f;
	float peakSound = -10.0f, peakBent = -10.0f;
	for (int i = 0; i < 180; ++i) {
		run(&land, DT);
		run(&landBent, DT);
		peakSound = fmaxf(peakSound, land.car.compression[0]);
		peakBent = fmaxf(peakBent, landBent.car.compression[0]);
	}
	printf("  bent travel: landing peak sound %.3f m, bent %.3f m (damage %.2f)\n",
		peakSound, peakBent, worst(&land.car));
	CHECKF(peakBent < peakSound - 0.02f, "%f %f", peakBent, peakSound);
	CHECKF(worst(&land.car) == 0.0f, "the healthy car bent: %f", worst(&land.car));
}

/* Full lock in a bend: from walking pace to 60 km/h the front tires must work
 * near their peak, not slide, and the car must still turn hard. */
static float flat0(const void *ctx, float x, float z) { (void)ctx; (void)x; (void)z; return 0.0f; }
static F3DSSurface asphalt0(const void *ctx, float x, float z)
{
	(void)ctx; (void)x; (void)z;
	return F3DS_SURFACE_ASPHALT;
}

static void full_lock(void)
{
	for (int id = 0; id < 3; ++id)
		for (int kmh = 30; kmh <= 60; kmh += 10) {
			F3DSVehicleDef def;
			F3DSVehicleState car;
			catalog_def(id, &def);
			memset(&car, 0, sizeof(car));
			vehicle_state_reset(&car, &def, fvec3(0, 0, 0), 0.0f);
			F3DSGround g = { .height = flat0, .surface = asphalt0 };
			physics_place(&def, &car, &g, fvec3(0, 0, 0), 0.0f);
			const float u = kmh / 3.6f;
			physics_set_speed(&def, &car, u);
			F3DSInputState in;
			memset(&in, 0, sizeof(in));
			in.absEnabled = in.tcsEnabled = 1;
			for (int i = 0; i < 60 * 5; ++i) {
				in.steer = 1.0f;
				in.throttle = car.speed < u ? 0.4f : 0.1f;
				physics_step(&def, &car, &in, &g, DT);
			}
			const float peak = tire_peak_slip(def.tireType);
			const float front = fmaxf(fabsf(car.slipLat[0]), fabsf(car.slipLat[1]));
			const float latG = fabsf(car.yawRate * car.speed) / 9.81f;
			CHECKF(front < peak * 1.6f, "car %d %d km/h: front slip %.3f (peak %.3f)", id, kmh, front, peak);
			CHECKF(latG > 0.55f, "car %d %d km/h: only %.2f g", id, kmh, latG);
			CHECKF(car.speed > u * 0.85f, "car %d %d km/h: speed fell to %.1f", id, kmh, car.speed);
		}
	/* Fast driving keeps its full lock range. */
	F3DSVehicleDef def;
	catalog_def(0, &def);
	CHECK(physics_steering_lock(&def, 100.0f / 3.6f) > 0.24f);
	CHECK(physics_steering_lock(&def, 2.0f) > 0.9f * def.maxSteerAngle);
}

/* Each kind of forced induction spools its own way: a supercharger answers at
 * once, two turbos light up earlier than one, a sequential pair earlier still,
 * and anti-lag holds the pressure when the throttle closes. */
static void forced_induction(void)
{
	static const int kinds[4] = { F3DS_INDUCTION_TURBO, F3DS_INDUCTION_TWIN,
		F3DS_INDUCTION_SEQUENTIAL, F3DS_INDUCTION_SUPERCHARGER };
	float early[4], full[4];
	for (int k = 0; k < 4; ++k) {
		Rig r = rig(1);
		r.def.inductionType = kinds[k];
		r.def.turboBoostBar = 1.2f;
		launch(&r, 12.0f, 2);
		r.in.throttle = 1.0f;
		run(&r, 0.25f);
		early[k] = r.car.boost;
		run(&r, 2.5f);
		full[k] = r.car.boost;
		CHECK(finite_state(&r.car));
		CHECKF(full[k] > 0.9f, "kind %d only reached %.2f bar", k, full[k]);
	}
	printf("  induction: early turbo %.2f twin %.2f seq %.2f comp %.2f bar\n",
		early[0], early[1], early[2], early[3]);
	CHECKF(early[3] > early[0], "supercharger %.2f vs turbo %.2f", early[3], early[0]);
	CHECKF(early[1] > early[0], "twin %.2f vs turbo %.2f", early[1], early[0]);
	CHECKF(early[2] >= early[1] - 1e-4f, "sequential %.2f vs twin %.2f", early[2], early[1]);

	float held[2];
	for (int a = 0; a < 2; ++a) {
		Rig r = rig(1);
		r.def.inductionType = F3DS_INDUCTION_TURBO;
		r.def.turboBoostBar = 1.2f;
		r.def.antiLag = a;
		launch(&r, 25.0f, 3);
		r.in.throttle = 1.0f;
		run(&r, 2.0f);
		r.in.throttle = 0.0f;
		run(&r, 0.6f);
		held[a] = r.car.boost;
	}
	printf("  induction: lift-off boost %.2f bar, anti-lag %.2f bar\n", held[0], held[1]);
	CHECKF(held[1] > held[0] * 1.5f, "anti-lag held %.2f, plain %.2f", held[1], held[0]);
}

/* Issue #3: the front must reach its grip. A slow bend at full lock asks as much
 * of the tires as a fast one, and the front never runs far more slip than the rear. */
static void front_grip(void)
{
	for (int id = 0; id < F3DS_CAR_COUNT; ++id) {
		float lat[2], ratio[2];
		const float speeds[2] = { 14.0f, 30.0f };
		for (int k = 0; k < 2; ++k) {
			Rig r = rig(id);
			launch(&r, speeds[k], 3);
			float best = 0.0f, bf = 0.0f, br = 1.0f;
			for (int i = 0; i < 60 * 14; ++i) {
				r.in.steer = -fminf(i * DT / 12.0f, 1.0f);
				const float err = speeds[k] - r.car.speed;
				r.in.throttle = clampf(0.3f + 0.3f * err, 0.0f, 1.0f);
				run(&r, DT);
				const float g = fabsf(r.car.accelLat) / F3DS_GRAVITY;
				if (g > best && r.car.speed > 0.8f * speeds[k]) {
					best = g;
					bf = fabsf(r.car.slipLat[0] + r.car.slipLat[1]);
					br = fabsf(r.car.slipLat[2] + r.car.slipLat[3]);
				}
			}
			lat[k] = best;
			ratio[k] = bf / fmaxf(br, 0.01f);
		}
		CHECKF(lat[0] > 0.78f * lat[1], "car %d: slow bend %.2f g against fast %.2f g", id, lat[0], lat[1]);
		CHECKF(ratio[1] < 2.9f, "car %d: front runs %.2f times the rear slip", id, ratio[1]);
	}
}

void test_physics(void)
{
	front_grip();
	full_lock();
	definitions();
	rest();
	acceleration();
	steering();
	braking_and_surfaces();
	gearbox();
	slides();
	loose_ground();
	jumps();
	slopes_and_water();
	tuning();
	speed_steering();
	understeer_and_saturation();
	oversteer_and_countersteer();
	driving_aids();
	ruts_and_digging();
	landings();
	air_and_tread();
	forced_induction();
	abuse();
}
