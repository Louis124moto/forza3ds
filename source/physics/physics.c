/* Rigid-body vehicle model.
 *
 * The chassis is a body with six degrees of freedom resting on four
 * independent spring/damper struts with anti-roll bars. Every tire combines
 * longitudinal and lateral slip on the surface it stands on: loose ground needs
 * much more slip, pushes material when sliding, has bumps and ruts and lets a
 * spinning wheel dig in. Wheels have their own rotation, driven through
 * differentials by an engine and gearbox. The air presses the car onto the
 * road with the square of its speed and shoves its side when it slides; a
 * tilted tread pushes sideways (camber thrust) and the tread trailing the
 * contact patch damps the yaw (pneumatic trail). Nothing special happens for
 * jumps: with no wheel on the ground only gravity, air drag and the reaction
 * of the spinning wheels act, and the car lands on its springs, its floor or
 * its roof; hard landings bend the corner that takes them, and a bent corner
 * loses travel, points outwards and leans outwards.
 *
 * Nothing corrects the heading, the steering or the path of the car. The only
 * interventions are the driving aids the driver switches on: ABS (brake
 * pressure), traction control and stability control (engine torque). */
#include "physics.h"
#include "damage.h"
#include "aero.h"
#include "engines.h"
#include "catalog.h"
#include "noise.h"
#include <string.h>

#define SUBSTEP_MAX (1.0f / 240.0f)
#define OMEGA_MAX 30.0f          /* rad/s, chassis */
#define WHEEL_OMEGA_MAX 4000.0f
#define SPEED_MAX 1000.0f
#define BODY_POINTS 10
#define ROUGH_SEED 0x726f7567u
#define RUT_SEED 0x72757473u
#define PATCH_SEED 0x70617463u

typedef struct {
	float x, z, h, gx, gz;    /* plane through the ground under a wheel */
	float water, patch, wet;
	F3DSSurface surface;
} Plane;

typedef struct {
	float lift[2];            /* body raised above the stock ride height */
	FVec3 com, inertia;
	float restLoad[2];        /* per wheel, per axle */
	float spring[2], dampC[2], dampR[2], stop[2], travel[2], droop[2];
	float wheelI;             /* kg m^2, one wheel */
	FVec3 body[BODY_POINTS];  /* bodywork points that can touch the ground */
} Model;

typedef struct {
	bool contact;
	float load, compression, mu;
	float camber;             /* sin of the wheel's tilt against the road */
	float travel, droop;      /* m, what this corner still has: less when bent */
	FVec3 point, n, fw, lw;
	float vx, vy;             /* contact patch velocity along fw and lw */
} Wheel;

typedef struct { FVec3 force, torque; } Accum;

static float ground_height(const F3DSGround *g, float x, float z)
{
	return g ? g->height(g->ctx, x, z) : 0.0f;
}

static float stock_lift(const F3DSVehicleDef *d, const F3DSVehicleState *s, int axle)
{
	F3DSVehicleDef stock;
	catalog_def(s->visualModelId, &stock);
	return clampf(d->rideHeight[axle] - stock.rideHeight[axle], -0.12f, 1.5f);
}

static FVec3 centre_of(const F3DSVehicleDef *d, float lift)
{
	return fvec3(0.0f, fmaxf(d->cgHeight + lift, 0.2f), d->wheelBase * (d->weightFront - 0.5f));
}

FVec3 physics_centre(const F3DSVehicleDef *d, const F3DSVehicleState *s)
{
	return centre_of(d, 0.5f * (stock_lift(d, s, 0) + stock_lift(d, s, 1)));
}

FVec3 physics_inertia(const F3DSVehicleDef *d)
{
	const float wb2 = d->wheelBase * d->wheelBase, tw2 = d->trackWidth * d->trackWidth;
	return fvec3(d->mass * (wb2 + 1.0f) / 6.0f, d->mass * (wb2 + tw2) / 6.0f,
		d->mass * (tw2 + 1.0f) / 6.0f);
}

/* Wheel contact point of the static ride pose, body frame. */
static FVec3 wheel_rest(const F3DSVehicleDef *d, int i)
{
	return fvec3((i & 1 ? -0.5f : 0.5f) * d->trackWidth, 0.0f,
		(i < 2 ? 0.5f : -0.5f) * d->wheelBase);
}

static void model_init(Model *m, const F3DSVehicleDef *d, const F3DSVehicleState *s, float dt)
{
	for (int a = 0; a < 2; ++a)
		m->lift[a] = stock_lift(d, s, a);
	m->com = centre_of(d, 0.5f * (m->lift[0] + m->lift[1]));
	m->inertia = physics_inertia(d);
	const float corner = d->mass * 0.25f;
	for (int a = 0; a < 2; ++a) {
		const float share = a == F3DS_FRONT ? d->weightFront : 1.0f - d->weightFront;
		m->restLoad[a] = d->mass * F3DS_GRAVITY * share * 0.5f;
		/* Limits that keep any workshop setup numerically stable. */
		const float kMax = 0.12f * corner / (dt * dt), cMax = 0.25f * corner / dt;
		m->spring[a] = fminf(d->springRate[a], kMax);
		m->dampC[a] = fminf(d->damperCompression[a], cMax);
		m->dampR[a] = fminf(d->damperRebound[a], cMax);
		m->stop[a] = fminf(fmaxf(6.0f * m->spring[a], 60.0f * d->mass), kMax);
		m->travel[a] = clampf(d->rideHeight[a] * 0.8f + 0.02f, 0.05f, 1.0f);
		m->droop[a] = clampf(d->rideHeight[a] * 0.8f + 0.06f, 0.09f, 0.40f);
	}
	const float r = d->wheelRadius / 0.32f;
	m->wheelI = fmaxf(0.9f * r * r, 0.05f);

	const F3DSCarVisual *v = catalog_visual(s->visualModelId);
	const float lf = m->lift[0], lr = m->lift[1], mid = 0.5f * (lf + lr);
	const float w = v->halfWidth * 0.88f, rw = v->halfWidth * 0.68f, l = v->halfLength * 0.94f;
	const FVec3 points[BODY_POINTS] = {
		{ w, v->floorY + lf, l * 0.86f }, { -w, v->floorY + lf, l * 0.86f },
		{ w, v->floorY + lr, -l * 0.86f }, { -w, v->floorY + lr, -l * 0.86f },
		{ 0.0f, v->floorY + lf + 0.2f, l }, { 0.0f, v->floorY + lr + 0.2f, -l },
		{ rw, v->roofY + mid, v->roofFront }, { -rw, v->roofY + mid, v->roofFront },
		{ rw, v->roofY + mid, v->roofRear }, { -rw, v->roofY + mid, v->roofRear },
	};
	memcpy(m->body, points, sizeof(points));
}

float physics_surface_relief(F3DSSurface surface, float x, float z)
{
	const F3DSSurfaceInfo *info = surface_info(surface);
	float h = 0.0f;
	if (info->roughness > 0.0f) {
		const float f = info->bumpScale;
		h += info->roughness * (noise2(ROUGH_SEED, x * f, z * f) +
			0.4f * noise2(ROUGH_SEED + 1u, x * f * 3.1f, z * f * 3.1f));
	}
	if (info->rut > 0.0f) {
		/* Grooves winding along the zero lines of a slow noise. */
		const float n = noise2(RUT_SEED, x * info->rutScale, z * info->rutScale) / 0.18f;
		if (n > -1.0f && n < 1.0f) {
			const float k = 1.0f - n * n;
			h -= info->rut * k * k;
		}
	}
	return h;
}

/* "slide" is the angle (rad) between where the car points and where it goes:
 * the lock may grow by that much, to catch a slide. */
#define TIRE_GRIP_SCALE 1.28f

/* How much more the tires hold than their table says: generous for low cars, and
 * kept under what the car can take before it tips (track over twice the height of the
 * centre of gravity, with a margin), so a van is not rolled by its own grip. */
static float grip_scale(const F3DSVehicleDef *d)
{
	const float tip = 0.5f * d->trackWidth / fmaxf(d->cgHeight, 0.2f);
	return clampf(0.85f * tip / 0.85f, 0.9f, TIRE_GRIP_SCALE);
}

static float steering_lock(const F3DSVehicleDef *d, float speed, float slide)
{
	const float fast = fminf(0.21f, d->maxSteerAngle);
	const float v = fabsf(speed) / 13.0f;
	const float lock = fast + (d->maxSteerAngle - fast) / (1.0f + v * v);
	/* Around 50 km/h the full lock asks for far more than the tires give: the
	 * front slides in every bend. Up to about 60 km/h the lock is held to what
	 * the grip carries (about a g, plus the slip angle of the tires); the cap
	 * fades out by 90 km/h, so fast driving keeps its feel. */
	const float u = fabsf(speed);
	const float grip = 0.05f + d->wheelBase * 7.0f * grip_scale(d) / fmaxf(u * u, 1.0f) +
		1.3f * fmaxf(fabsf(slide) - 0.08f, 0.0f);
	const float t = clampf((u - 17.0f) / 8.0f, 0.0f, 1.0f);
	const float fade = t * t * (3.0f - 2.0f * t);
	return lerpf(fminf(lock, grip), lock, fade);
}

float physics_steering_lock(const F3DSVehicleDef *d, float speed)
{
	return steering_lock(d, speed, 0.0f);
}

static void sample_plane(Plane *p, const F3DSGround *g, float x, float z)
{
	p->x = x;
	p->z = z;
	if (!g) {
		p->h = p->gx = p->gz = 0.0f;
		p->water = -1000.0f;
		p->patch = 0.0f;
		p->wet = 0.0f;
		p->surface = F3DS_SURFACE_ASPHALT;
		return;
	}
	const float e = 0.25f;
	p->surface = g->surface(g->ctx, x, z);
	p->wet = g->wet;
	if ((unsigned)p->surface >= F3DS_SURFACE_COUNT)
		p->surface = F3DS_SURFACE_ASPHALT;
	const float h = g->height(g->ctx, x, z);
	const float relief = physics_surface_relief(p->surface, x, z);
	p->h = h + relief;
	/* Steps (kerbs, ramp sides) must not become near vertical slopes. The
	 * slopes of bumps and rut walls push the wheels sideways too. */
	p->gx = clampf((g->height(g->ctx, x + e, z) - h +
		physics_surface_relief(p->surface, x + e, z) - relief) / e, -0.8f, 0.8f);
	p->gz = clampf((g->height(g->ctx, x, z + e) - h +
		physics_surface_relief(p->surface, x, z + e) - relief) / e, -0.8f, 0.8f);
	p->water = g->water ? g->water(g->ctx, x, z) : -1000.0f;
	const float patch = surface_info(p->surface)->patchiness;
	p->patch = patch > 0.0f ? patch * clampf(noise2(PATCH_SEED, x * 0.21f, z * 0.21f) * 1.6f, -0.5f, 1.0f) : 0.0f;
}

static float plane_height(const Plane *p, float x, float z)
{
	return p->h + p->gx * (x - p->x) + p->gz * (z - p->z);
}

static FVec3 plane_normal(const Plane *p)
{
	return fvec3_normalize(fvec3(-p->gx, 1.0f, -p->gz));
}

static void push(Accum *a, FVec3 centre, FVec3 point, FVec3 force)
{
	a->force = fvec3_add(a->force, force);
	a->torque = fvec3_add(a->torque, fvec3_cross(fvec3_sub(point, centre), force));
}

/* The rear tires answer a little sooner than the front ones, which keeps the
 * car stable without any artificial correction. */
static float axle_peak(int axle)
{
	return axle == F3DS_FRONT ? 1.05f : 0.93f;
}

/* Normalised tire force: rises to 1 at the peak slip, then falls towards the
 * sliding value of the surface. */
static float tire_curve(float s, float slide)
{
	if (s < 1.0f)
		return 1.5f * s - 0.5f * s * s * s;
	const float over = (s - 1.0f) / 1.6f;
	return slide + (1.0f - slide) / (1.0f + over * over);
}

static float gear_ratio(const F3DSVehicleDef *d, int gear)
{
	if (gear <= 0)
		return fabsf(d->gearRatioR) * d->finalDrive;
	return d->gearRatios[gear - 1] * d->finalDrive;
}

static float wheel_rpm(const F3DSVehicleDef *d, float speed, int gear)
{
	return fabsf(speed) / d->wheelRadius * 60.0f / (2.0f * F3DS_PI) * gear_ratio(d, gear);
}

static void engage(const F3DSVehicleDef *d, F3DSVehicleState *s, int gear)
{
	s->gear = gear;
	s->shiftTimer = d->shiftTime;
}

/* Gear selection. Returns the accelerator and brake as seen by the wheels. */
static void transmission(const F3DSVehicleDef *d, F3DSVehicleState *s, const F3DSInputState *in,
	float u, float *drivePedal, float *brakePedal)
{
	if (s->gear > d->gearCount) s->gear = d->gearCount;
	if (s->gear < 0) s->gear = 0;

	if (d->manualTransmission) {
		if (s->shiftTimer <= 0.0f) {
			if (in->gearUp && s->gear < d->gearCount) {
				if (s->gear > 0 || u > -1.0f) engage(d, s, s->gear + 1);
			} else if (in->gearDown) {
				if (s->gear > 1) engage(d, s, s->gear - 1);
				else if (s->gear == 1 && u < 1.0f) engage(d, s, 0);
			}
		}
		*drivePedal = in->throttle;
		*brakePedal = in->brake;
		return;
	}

	/* Automatic: holding the brake at rest selects reverse; in reverse the
	 * brake pedal drives backwards and the accelerator brakes. */
	if (s->gear > 0 && in->brake > 0.0f && in->throttle <= 0.0f && u < 0.5f)
		engage(d, s, 0);
	else if (s->gear == 0 && in->throttle > 0.0f && in->brake <= 0.0f && u > -0.5f)
		engage(d, s, 1);
	if (s->gear == 0) {
		*drivePedal = in->brake;
		*brakePedal = in->throttle;
		return;
	}
	*drivePedal = in->throttle;
	*brakePedal = in->brake;

	if (s->shiftTimer > 0.0f || s->airborne)
		return;
	const float rpm = wheel_rpm(d, u, s->gear);
	const float upAt = d->idleRpm + (d->maxRpm - d->idleRpm) * (0.55f + 0.38f * in->throttle);
	const float downAt = d->idleRpm + (d->maxRpm - d->idleRpm) * (0.14f + 0.22f * in->throttle);
	/* Wheels spinning far past the ground speed must not hide a full engine. */
	const bool screaming = s->rpm > d->maxRpm * 0.985f && rpm > upAt * 0.8f;
	/* Flat out and no longer gaining speed near the shift point: the next
	 * gear takes it further only if it pulls harder at that speed. */
	bool toppedOut = false;
	if (s->gear < d->gearCount && in->throttle > 0.9f && rpm >= upAt * 0.9f && s->accelLong < 0.5f) {
		const float next = wheel_rpm(d, u, s->gear + 1);
		toppedOut = next > d->idleRpm &&
			vehicle_engine_torque(d, next) * gear_ratio(d, s->gear + 1) >
			1.02f * vehicle_engine_torque(d, rpm) * gear_ratio(d, s->gear);
	}
	if (s->gear < d->gearCount && ((rpm >= upAt && s->wheelSpin < 0.3f) || screaming || toppedOut)) {
		engage(d, s, s->gear + 1);
	} else if (s->gear > 1 && rpm < downAt &&
		   wheel_rpm(d, u, s->gear - 1) < upAt * 0.92f) {
		engage(d, s, s->gear - 1);
	}
}

typedef struct {
	float torque;      /* Nm at the wheels, positive rolls forwards */
	float drag;        /* Nm of engine braking at the wheels */
	float inertia;     /* kg m^2 of the engine seen by the wheels */
	float split;       /* share of the front axle */
} Drive;

/* Engine speed, turbo and the torque delivered to the wheels. */
static Drive powertrain(const F3DSVehicleDef *d, F3DSVehicleState *s, float pedal, float u, float dt)
{
	Drive out = { 0.0f, 0.0f, 0.0f, clampf(d->frontTorqueShare, 0.0f, 1.0f) };
	const float dir = s->gear == 0 ? -1.0f : 1.0f;
	const float ratio = gear_ratio(d, s->gear);
	const float axle = out.split * 0.5f * (s->wheelOmega[0] + s->wheelOmega[1]) +
		(1.0f - out.split) * 0.5f * (s->wheelOmega[2] + s->wheelOmega[3]);
	const float connected = fmaxf(axle * dir, 0.0f) * 60.0f / (2.0f * F3DS_PI) * ratio;
	const float range = d->maxRpm - d->idleRpm;
	const bool shifting = s->shiftTimer > 0.0f;
	/* Clutch slip lets the engine rev above wheel speed when pulling away. */
	const float launch = d->idleRpm + pedal * range * 0.38f;
	const bool locked = !shifting && connected >= fmaxf(launch, d->idleRpm * 1.02f);
	float target = fmaxf(connected, launch);
	if (shifting)
		target = fmaxf(wheel_rpm(d, u, s->gear), d->idleRpm);
	const float response = (target > s->rpm ? 9500.0f : 7500.0f) * (1.0f + d->pistonLevel * 0.08f) *
		engine_kind(d->engineType)->response;
	s->rpm = approachf(s->rpm, clampf(target, d->idleRpm, d->maxRpm), response * dt);
	/* Soft rev limiter over the last percent. */
	const float limiter = clampf((d->maxRpm - connected) / fmaxf(0.012f * d->maxRpm, 1.0f), 0.0f, 1.0f);
	s->revLimited = pedal > 0.05f && connected > d->maxRpm * 0.987f;

	/* Forced induction: each kind spools its own way. A supercharger is
	 * driven by the crank, so it has no lag and costs power; two turbos
	 * light up earlier than one, a sequential pair earlier still down low.
	 * Anti-lag keeps the turbine spinning when the throttle closes. */
	float boostTarget = 0.0f, lag = 0.08f;
	switch (d->inductionType) {
	case F3DS_INDUCTION_TURBO: {
		const float spool = smoothstepf((s->rpm - d->idleRpm) / fmaxf(range * 0.35f, 1.0f));
		boostTarget = d->turboBoostBar * spool * pedal;
		lag = 0.22f + 0.12f * fmaxf(d->turboBoostBar, 0.0f) / (1.0f + d->intakeLevel * 0.25f);
		break;
	}
	case F3DS_INDUCTION_TWIN: {
		const float spool = smoothstepf((s->rpm - d->idleRpm) / fmaxf(range * 0.22f, 1.0f));
		boostTarget = d->turboBoostBar * spool * pedal;
		lag = 0.14f + 0.08f * fmaxf(d->turboBoostBar, 0.0f) / (1.0f + d->intakeLevel * 0.25f);
		break;
	}
	case F3DS_INDUCTION_SEQUENTIAL: {
		const float spool = smoothstepf((s->rpm - d->idleRpm) / fmaxf(range * 0.12f, 1.0f));
		boostTarget = d->turboBoostBar * spool * pedal;
		lag = 0.10f + 0.06f * fmaxf(d->turboBoostBar, 0.0f) / (1.0f + d->intakeLevel * 0.25f);
		break;
	}
	case F3DS_INDUCTION_SUPERCHARGER: {
		const float drive = clampf((s->rpm - d->idleRpm * 0.5f) /
			fmaxf(d->maxRpm - d->idleRpm * 0.5f, 1.0f), 0.0f, 1.0f);
		boostTarget = d->turboBoostBar * drive * pedal;
		lag = 0.02f;
		break;
	}
	default:
		break;
	}
	const bool holding = d->antiLag && pedal < 0.2f && s->rpm > d->idleRpm + range * 0.4f;
	if (holding)
		lag = fmaxf(lag, 0.55f);
	const float k = boostTarget > s->boost ? dt / (lag + dt) : dt / ((holding ? lag : 0.08f) + dt);
	s->boost += (boostTarget - s->boost) * clampf(k, 0.0f, 1.0f);

	s->throttle = pedal;
	s->engineLoad = s->revLimited || shifting ? pedal * 0.2f : pedal;

	/* Engine heat: most of the fuel's energy that does not turn the wheels
	 * goes into the coolant, and the radiator gives it to the air. The
	 * thermostat keeps a cold engine warm; a crushed nose starves it. */
	{
		const float ref = aero_engine_reference_power(d);
		const float mech = shifting ? 0.0f : vehicle_torque_boosted(d, s->rpm, s->boost) * pedal *
			s->rpm * (2.0f * F3DS_PI / 60.0f);
		const float waste = d->engineType == F3DS_ENGINE_ELECTRIC ? 0.22f : 0.5f;
		const float heat = waste * mech + 0.06f * ref;
		const float flow = 0.8f + 0.2f * fminf(fabsf(s->speed), 30.0f) / 30.0f;
		const float radiator = 0.3f + 0.7f * damage_engine(s);
		const float cooling = 0.0082f * ref * flow * radiator * aero_thermostat(s->engineTemp);
		s->engineTemp += dt * (heat - cooling * (s->engineTemp - aero_ambient(s->wet))) / (0.4f * ref);
		s->engineTemp = clampf(s->engineTemp, -40.0f, 160.0f);
		/* Running far too hot burns the engine for good. */
		if (s->engineTemp > 118.0f)
			s->engineHealth = fmaxf(0.2f, s->engineHealth - dt * (s->engineTemp - 118.0f) * 0.0015f);
	}
	if (shifting)
		return out;

	if (pedal > 0.0f)
		out.torque = dir * vehicle_torque_boosted(d, s->rpm, s->boost) * ratio *
			d->drivetrainEff * pedal * limiter * damage_power(s) *
			aero_engine_thermal_power(s->engineTemp, s->engineHealth) *
			aero_engine_power(aero_air_density(s->pos.y), d->inductionType);
	if (locked) {
		out.inertia = (0.08f + 0.035f * d->displacementLitres) * ratio * ratio;
		/* Engine braking; strong when a downshift pushes past the rev limit. */
		float drag = (1.0f - pedal) * 0.09f * d->torqueBase *
			clampf((connected - d->idleRpm) / fmaxf(range, 1.0f), 0.0f, 1.0f);
		if (connected > d->maxRpm * 1.02f)
			drag += d->torqueBase * 0.45f;
		/* The supercharger is driven by the crank: it takes power with revs. */
		if (d->inductionType == F3DS_INDUCTION_SUPERCHARGER)
			drag += s->boost * d->torqueBase * 0.05f *
				clampf(s->rpm / fmaxf(range, 1.0f), 0.0f, 1.2f);
		out.drag = drag * ratio;
	}
	return out;
}

/* A corner is bent by what the strut and tire cannot absorb: a wheel that
 * comes down faster than its travel allows for. */
static void damage_wheel(F3DSVehicleState *s, int i, float amount)
{
	s->damage[i] = clampf(s->damage[i] + amount, 0.0f, 1.0f);
}

/* Struts: where each wheel meets the ground and how hard it presses. */
static void suspension(const Model *m, const F3DSVehicleDef *d, F3DSVehicleState *s,
	const F3DSBasis *b, FVec3 com, FVec3 vel, FVec3 spin, const Plane plane[4], Wheel wheel[4],
	float dt)
{
	float rate[4];
	for (int i = 0; i < 4; ++i) {
		Wheel *w = &wheel[i];
		const int a = i / 2;
		memset(w, 0, sizeof(*w));
		/* A bent corner has lost travel: it reaches the bump stop sooner
		 * and cannot hang as low. */
		w->droop = m->droop[a] * (1.0f - 0.35f * s->damage[i]);
		w->travel = m->travel[a] * (1.0f - 0.35f * s->damage[i]);
		w->compression = -w->droop;
		rate[i] = 0.0f;
		const FVec3 q = fvec3_add(com, basis_to_world(b, fvec3_sub(wheel_rest(d, i), m->com)));
		const Plane *p = &plane[i];
		w->n = plane_normal(p);
		const float cosUp = fvec3_dot(w->n, b->y);
		if (cosUp < 0.35f)
			continue; /* the wheel points away from the ground */
		const FVec3 on = fvec3(q.x, plane_height(p, q.x, q.z), q.z);
		float delta = fvec3_dot(w->n, fvec3_sub(on, q)) / cosUp;
		/* A wheel that has dug in sits lower in the loose material. */
		delta -= 0.45f * s->dig[i] * surface_info(p->surface)->dig;
		if (delta < -w->droop)
			continue;
		delta = fminf(delta, w->travel + 0.30f);
		w->contact = true;
		w->compression = delta;
		w->point = fvec3_add(q, fvec3_scale(b->y, delta));
		const FVec3 v = fvec3_add(vel, fvec3_cross(spin, fvec3_sub(w->point, com)));
		rate[i] = clampf(-fvec3_dot(v, w->n) / cosUp, -30.0f, 30.0f);
	}
	for (int i = 0; i < 4; ++i) {
		Wheel *w = &wheel[i];
		const int a = i / 2;
		/* A loaded wheel follows the ground; a free one drops to full droop
		 * as fast as its spring can throw it. */
		s->compression[i] = w->contact ? fminf(w->compression, w->travel + 0.05f) :
			fmaxf(s->compression[i] - 1.6f * dt, -w->droop);
		if (!w->contact)
			continue;
		const float bent = s->damage[i];
		if (s->wheelAir[i] > 0.2f) {
			const float hard = rate[i] - (5.6f + 9.0f * m->travel[a]);
			if (hard > 0.0f) {
				damage_wheel(s, i, 0.16f * hard);
				s->impact = fmaxf(s->impact, rate[i]);
			}
		}
		/* Bump rubbers make the spring harder as the strut runs out of travel. */
		const float deep = clampf(w->compression / fmaxf(w->travel, 0.02f), 0.0f, 1.0f);
		const float spring = m->spring[a] * (1.0f - 0.25f * bent) * (1.0f + 0.6f * deep * deep);
		float force = m->restLoad[a] + spring * (w->compression - 0.04f * bent);
		if (w->compression > w->travel)
			force += m->stop[a] * (w->compression - w->travel);
		/* Digressive damper: firm over small bumps, easing off at high piston speed. */
		const float digressive = 1.12f * (0.7f + 0.3f / (1.0f + fabsf(rate[i]) / 0.3f));
		force += rate[i] * (rate[i] > 0.0f ? m->dampC[a] : m->dampR[a]) * digressive * (1.0f - 0.55f * bent);
		/* Anti-roll bar between the two wheels of the axle; the stiffer front
		 * one gives the usual safe understeer through load transfer. */
		const float other = wheel[i ^ 1].compression;
		force += d->antiRoll[a] * spring *
			clampf(w->compression - other, -0.25f, 0.25f);
		w->load = clampf(force, 0.0f, d->mass * F3DS_GRAVITY * 6.0f);
		w->contact = w->load > 0.0f;
	}
	for (int i = 0; i < 4; ++i)
		s->wheelAir[i] = wheel[i].contact ? 0.0f : fminf(s->wheelAir[i] + dt, 60.0f);
}

/* Stability control compares the motion of the car with what the steering asks
 * for. When the two part it takes engine torque away, and does nothing else: no
 * brake, no steering, no force on the body. */
static void stability(const F3DSVehicleDef *d, F3DSVehicleState *s, const F3DSInputState *in,
	float u, float side, float drivePedal, Drive *drive, float dt)
{
	if (!in->escEnabled) {
		s->escCut = 0.0f;
		return;
	}
	float want = 0.0f;
	int touching = 0;
	for (int i = 0; i < 4; ++i)
		touching += s->wheelContact[i] ? 1 : 0;
	if (u > 6.0f && s->gear > 0 && touching >= 3) {
		const F3DSSurface surface = (F3DSSurface)s->wheelSurface[2];
		const float grip = tire_surface_grip(d->tireType, surface) * fmaxf(d->tireGrip, 0.05f) *
			surface_wet_grip(surface, s->wet);
		const float most = grip * F3DS_GRAVITY / u;
		const float k = u / 24.0f;
		const float ref = clampf(u * tanf(s->steerAngle) / (d->wheelBase * (1.0f + k * k)),
			-most, most);
		const float along = ref >= 0.0f ? s->yawRate : -s->yawRate;
		/* Turning more than asked (or the other way), or much less. */
		const float over = fmaxf(fabsf(s->yawRate) - fabsf(ref),
			-along) - (0.10f + 0.12f * fabsf(ref));
		const float under = fabsf(ref) - along - (0.16f + 0.35f * fabsf(ref));
		const float limit = 0.04f + 0.9f * tire_peak_slip(d->tireType) *
			surface_info(surface)->peakScale;
		const float slide = fabsf(atan2f(side, u)) - limit;
		want = clampf(fmaxf(fmaxf(over / 0.20f, under / 0.30f), slide / 0.08f), 0.0f, 1.0f);
	}
	s->escCut = approachf(s->escCut, want, (want > s->escCut ? 10.0f : 2.5f) * dt);
	if (drivePedal > 0.0f && s->escCut > 0.05f) {
		drive->torque *= 1.0f - 0.95f * s->escCut;
		s->engineLoad *= 1.0f - 0.8f * s->escCut;
		s->escActive = true;
	}
}

/* Lock the two sides (or axles) of a differential together, within the torque
 * the clutches can transmit. */
static void couple(float *a, float *b, float ia, float ib, float lock, float torque, float dt)
{
	if (lock <= 0.0f)
		return;
	float impulse = (*a - *b) / (1.0f / ia + 1.0f / ib);
	if (lock < 0.999f) {
		const float cap = lock * (fabsf(torque) + 150.0f * lock) * dt;
		impulse = clampf(impulse, -cap, cap);
	}
	*a -= impulse / ia;
	*b += impulse / ib;
}

/* Thermal model. Heat capacities in J/K for a 1300 kg car, cooling in W/K. */
#define TIRE_HEAT_CAPACITY 2900.0f
#define TIRE_HEAT_SLIDE 0.25f
#define TIRE_HEAT_FLEX 0.6f
#define TIRE_COOL_BASE 12.0f
#define TIRE_COOL_FLOW 0.6f
#define BRAKE_HEAT_CAPACITY 2400.0f
#define BRAKE_COOL_BASE 6.0f
#define BRAKE_COOL_FLOW 2.4f

static void tires(const Model *m, const F3DSVehicleDef *d, F3DSVehicleState *s,
	const F3DSInputState *in, const Plane plane[4], Wheel wheel[4], const Drive *drive,
	float brakePedal, float drivePedal, Accum *acc, FVec3 com, float reaction[4], float dt)
{
	const float radius = d->wheelRadius;
	const float peak = tire_peak_slip(d->tireType);
	const float travelSpeed = sqrtf(s->vx * s->vx + s->vy * s->vy + s->vz * s->vz);
	const float dir = s->gear == 0 ? -1.0f : 1.0f;
	float share[4], torque[4], limit[4], inertia[4];

	for (int i = 0; i < 4; ++i) {
		Wheel *w = &wheel[i];
		const int a = i / 2;
		share[i] = 0.5f * (a == F3DS_FRONT ? drive->split : 1.0f - drive->split);
		inertia[i] = m->wheelI + drive->inertia * share[i];
		torque[i] = drive->torque * share[i];
		limit[i] = 120.0f;
		if (!w->contact)
			continue;
		float mu = tire_surface_grip(d->tireType, plane[i].surface) * fmaxf(d->tireGrip, 0.05f) *
			surface_wet_grip(plane[i].surface, plane[i].wet);
		/* Slightly wider rear tires: mild understeer at the limit. */
		if (a == F3DS_REAR)
			mu *= 1.08f;
		/* Tires are generous: players expect a road car to hold a bend at 80 km/h, and the
		 * grip fades only a little with speed (the aero part is the tuning's own). */
		mu *= grip_scale(d) * (1.0f - clampf((travelSpeed - 20.0f) * 0.0010f, 0.0f, 0.06f));
		/* Load sensitivity: a heavily loaded tire is less efficient. */
		mu *= clampf(1.0f - 0.15f * (w->load / fmaxf(m->restLoad[a], 1.0f) - 1.0f), 0.6f, 1.15f);
		mu *= 1.0f - plane[i].patch;
		/* A tire grips best inside its own temperature window. */
		mu *= aero_tire_factor(d->tireType, s->tireTemp[i]);
		/* A flat tire has little to grip with. */
		mu *= 1.0f - 0.55f * (1.0f - clampf(s->tirePressure[i], 0.0f, 1.0f));
		w->mu = mu;
		const float side = clampf(fabsf(s->slipLat[i]) /
			(peak * surface_info(plane[i].surface)->peakScale * axle_peak(a)), 0.0f, 1.0f);
		limit[i] = fmaxf(radius * mu * w->load * 0.93f * sqrtf(1.0f - 0.75f * side * side), 120.0f);
	}

	/* Traction control: an open differential gives both sides the torque the
	 * weaker one can take, a locked one lets each take its own. */
	if (in->tcsEnabled && drivePedal > 0.0f) {
		for (int i = 0; i < 4; ++i) {
			const int a = i / 2;
			const float lock = a == F3DS_FRONT ? d->diffFrontLock : d->diffRearLock;
			if (!wheel[0].contact && !wheel[1].contact && !wheel[2].contact && !wheel[3].contact)
				break; /* in flight the wheels are free to change speed */
			float cap = lerpf(fminf(limit[i], limit[i ^ 1]), limit[i], lock);
			const Wheel *w = &wheel[i];
			if (w->contact) {
				/* Spinning loose material away takes more torque than the
				 * peak grip alone. */
				cap *= 1.0f + 0.5f * (surface_info(plane[i].surface)->peakScale - 1.0f);
				/* Loose ground needs some wheelspin to be climbed at all, so a
				 * minimum slip speed is tolerated there. */
				const float loose = surface_info(plane[i].surface)->peakScale;
				const float kp = 0.9f * peak * loose;
				const float allowed = fmaxf(1.15f * kp * fmaxf(fabsf(w->vx), 1.5f),
					0.8f * (loose - 1.0f));
				const float over = (s->wheelOmega[i] * radius - w->vx) * dir;
				if (over > allowed) {
					/* The further the wheel runs away, the harder the torque is cut. */
					cap *= clampf(0.35f * allowed * 2.0f / over, 0.06f, 0.35f);
					s->tcsActive = true;
				}
			}
			if (fabsf(torque[i]) > cap) {
				torque[i] = copysignf(cap, torque[i]);
				s->tcsActive = true;
			}
		}
	}

	for (int i = 0; i < 4; ++i) {
		Wheel *w = &wheel[i];
		const int a = i / 2;
		const float before = s->wheelOmega[i];
		float omega = before;
		/* Tread and discs lose heat to the air, faster the faster it flows. */
		const float massScale = d->mass * (1.0f / 1300.0f);
		const float flow = fminf(travelSpeed, 90.0f);
		const float ambient = aero_ambient(s->wet);
		s->tireTemp[i] -= dt * (s->tireTemp[i] - ambient) * massScale *
			(TIRE_COOL_BASE + TIRE_COOL_FLOW * flow) / (TIRE_HEAT_CAPACITY * massScale);
		const float discScale = massScale; /* discs are sized to the car */
		s->brakeTemp[i] -= dt * (s->brakeTemp[i] - ambient) * discScale *
			(BRAKE_COOL_BASE + BRAKE_COOL_FLOW * flow) / (BRAKE_HEAT_CAPACITY * discScale);
		float fx = 0.0f, fy = 0.0f, stiffness = 0.0f, den = 1.5f, kp = peak, lateral = 0.0f;
		const F3DSSurfaceInfo *info = surface_info(plane[i].surface);
		if (w->contact) {
			den = fmaxf(fabsf(w->vx), 1.5f);
			kp = 0.9f * peak * info->peakScale;
			const float sp = peak * info->peakScale * axle_peak(a);
			const float kappa = (omega * radius - w->vx) / den;
			const float target = clampf(-w->vy / den, -4.0f, 4.0f);
			/* Lateral force builds up over a rolling distance. */
			const float follow = clampf(dt * fabsf(w->vx) / info->relax +
				clampf(1.0f - fabsf(w->vx) * 0.25f, 0.0f, 1.0f), 0.0f, 1.0f);
			s->slipLat[i] += (target - s->slipLat[i]) * follow;
			/* Camber thrust: the tilted tread pushes sideways like a small
			 * slip angle, about a twentieth of its own tilt. */
			const float x = kappa / kp, y = (s->slipLat[i] + 0.05f * w->camber) / sp;
			const float slip = sqrtf(x * x + y * y);
			const float full = w->mu * w->load;
			const float secant = slip > 1e-3f ? tire_curve(slip, info->slide) / slip : 1.5f;
			fx = full * secant * x;
			fy = full * secant * y;
			stiffness = full * secant / kp;
			lateral = slip;
		} else {
			s->slipLat[i] = 0.0f;
		}
		const float denom = inertia[i] + dt * radius * radius * stiffness / den;

		/* Engine and tire torque, integrated implicitly: stiff but stable. */
		omega += dt * (torque[i] - radius * fx) / denom;

		/* Brakes and engine braking slow the wheel and can only stop it. */
		float brake = 0.5f * radius * brakePedal * d->brakeForce *
			(a == F3DS_FRONT ? d->brakeBiasFront : 1.0f - d->brakeBiasFront) *
			aero_brake_factor(s->brakeTemp[i]);
		const bool hand = a == F3DS_REAR && in->handbrake;
		if (brake > 0.0f && in->absEnabled && w->contact && fabsf(w->vx) > 2.0f) {
			const float side = clampf(fabsf(s->slipLat[i]) / (peak * info->peakScale), 0.0f, 1.0f);
			const float most = radius * w->mu * w->load * sqrtf(1.0f - 0.6f * side * side);
			if (brake > most) {
				brake = most;
				s->absActive = true;
			}
			const float kappa = (s->wheelOmega[i] * radius - w->vx) / den;
			if (kappa * (w->vx > 0.0f ? 1.0f : -1.0f) < -1.15f * kp) {
				brake *= 0.2f;
				s->absActive = true;
			}
		}
		if (hand)
			brake = fmaxf(brake, 0.5f * radius * d->handbrakeForce);
		/* Braking turns motion into heat in the disc. */
		s->brakeTemp[i] = fminf(s->brakeTemp[i] + dt * brake * fabsf(before) /
			(BRAKE_HEAT_CAPACITY * discScale), 1100.0f);
		brake += drive->drag * share[i];
		if (!w->contact)
			brake += 1.5f;
		const float slow = dt * brake / denom;
		omega = fabsf(omega) <= slow ? 0.0f : omega - copysignf(slow, omega);
		s->wheelOmega[i] = clampf(omega, -WHEEL_OMEGA_MAX, WHEEL_OMEGA_MAX);
		reaction[i] = s->wheelOmega[i] - before;

		if (!w->contact) {
			s->slipAmount[i] = 0.0f;
			continue;
		}
		/* The force on the chassis matches the new wheel speed. */
		fx += stiffness * radius / den * (s->wheelOmega[i] - before);
		const float full = w->mu * w->load;
		fx = clampf(fx, -full, full);
		/* A tire can at most cancel its own sliding speed within a step. */
		const float hold = 0.125f * d->mass / dt;
		const float slipX = fmaxf(fabsf(before * radius - w->vx), fabsf(s->wheelOmega[i] * radius - w->vx));
		fx = clampf(fx, -hold * slipX, hold * slipX);
		fy = clampf(fy, -hold * fabsf(w->vy), hold * fabsf(w->vy));

		/* A wheel spinning on loose ground digs itself a hole; rolling on
		 * climbs out of it. */
		if (info->dig > 0.0f) {
			const float spin = fabsf(s->wheelOmega[i] * radius - w->vx);
			/* A hole forms under a wheel that stays in place: one that keeps
			 * travelling leaves it behind, spinning or not. */
			const float still = clampf(1.0f - fabsf(w->vx) * 0.25f, 0.0f, 1.0f);
			if (spin > 2.0f)
				s->dig[i] += dt * (fminf(spin - 2.0f, 8.0f) * 0.12f * still -
					0.08f * fabsf(w->vx));
			else
				s->dig[i] -= dt * (0.05f + 0.3f * fabsf(w->vx));
			s->dig[i] = clampf(s->dig[i], 0.0f, 1.0f);
		} else {
			s->dig[i] = 0.0f;
		}

		/* Rolling resistance, and loose material pushed by a sliding tire. */
		float rx = -((info->rolling + info->dig * s->dig[i] + 0.04f * (1.0f - clampf(s->tirePressure[i], 0.0f, 1.0f))) * w->load +
			0.15f * d->rollResist * fabsf(w->vx)) * clampf(w->vx * 2.0f, -1.0f, 1.0f);
		float ry = 0.0f;
		if (info->plough > 0.0f) {
			const float sx = w->vx - s->wheelOmega[i] * radius, sy = w->vy;
			const float v = sqrtf(sx * sx + sy * sy);
			if (v > 0.05f) {
				const float f = fminf(info->plough * w->load * clampf((v - 0.3f) / 3.0f, 0.0f, 1.0f),
					hold * v);
				rx -= f * sx / v;
				ry -= f * sy / v;
			}
		}
		push(acc, com, w->point, fvec3_scale(w->n, w->load));
		push(acc, com, w->point, fvec3_add(fvec3_scale(w->fw, fx + rx), fvec3_scale(w->lw, fy + ry)));
		/* The tread flexes and slides: that work heats it. */
		const float slideWork = fabsf(fx * (s->wheelOmega[i] * radius - w->vx)) + fabsf(fy * w->vy);
		const float flexWork = 0.015f * w->load * fabsf(w->vx);
		s->tireTemp[i] = fminf(s->tireTemp[i] + dt * (TIRE_HEAT_SLIDE * slideWork + TIRE_HEAT_FLEX * flexWork) /
			(TIRE_HEAT_CAPACITY * massScale), 200.0f);
		/* The tread dragging behind the contact patch turns the wheel back
		 * into line; the pneumatic trail damps the yaw of the chassis and
		 * fades away as the tire slides. */
		if (d->tireTrail > 0.0f) {
			const float trail = d->tireTrail * fmaxf(1.0f - 0.8f * lateral, 0.15f);
			acc->torque = fvec3_add(acc->torque, fvec3_scale(w->n, -trail * fy));
		}

		const float moving = clampf((fabsf(w->vx) + fabsf(w->vy) +
			fabsf(s->wheelOmega[i] * radius) - 1.0f) / 3.0f, 0.0f, 1.0f);
		s->slipAmount[i] = clampf((lateral - 1.0f) * moving, 0.0f, 1.0f);
		const bool braking = brakePedal > 0.0f || hand;
		if (braking && fabsf(s->wheelOmega[i]) * radius < 0.2f && fabsf(w->vx) > 2.0f) {
			s->wheelsLocked = true;
			s->slipAmount[i] = fmaxf(s->slipAmount[i], 0.7f);
		}
		if (drivePedal > 0.0f && share[i] > 0.01f) {
			const float spun = (s->wheelOmega[i] * radius - w->vx) * dir / den / kp;
			if (spun > 1.3f && fabsf(s->wheelOmega[i] * radius) > 2.0f)
				s->wheelSpin = fmaxf(s->wheelSpin, clampf(0.15f + (spun - 1.3f) * 0.5f, 0.0f, 1.0f));
		}
	}

	/* Differentials. */
	couple(&s->wheelOmega[0], &s->wheelOmega[1], inertia[0], inertia[1], d->diffFrontLock,
		torque[0] + torque[1], dt);
	couple(&s->wheelOmega[2], &s->wheelOmega[3], inertia[2], inertia[3], d->diffRearLock,
		torque[2] + torque[3], dt);
	if (drive->split > 0.001f && drive->split < 0.999f) {
		float front = 0.5f * (s->wheelOmega[0] + s->wheelOmega[1]);
		float rear = 0.5f * (s->wheelOmega[2] + s->wheelOmega[3]);
		const float f0 = front, r0 = rear;
		couple(&front, &rear, inertia[0] + inertia[1], inertia[2] + inertia[3], d->diffCenterLock,
			drive->torque, dt);
		for (int i = 0; i < 4; ++i)
			s->wheelOmega[i] += i < 2 ? front - f0 : rear - r0;
	}
}

/* Floor, bumpers and roof against the ground. */
static void bodywork(const Model *m, const F3DSVehicleDef *d, F3DSVehicleState *s,
	const F3DSGround *g, const F3DSBasis *b, FVec3 com, FVec3 vel, FVec3 spin,
	const Plane plane[4], Accum *acc, float dt)
{
	const float corner = d->mass * 0.25f;
	const float k = fminf(450.0f * d->mass, 0.08f * corner / (dt * dt));
	const float c = fminf(0.8f * sqrtf(k * corner), 0.25f * corner / dt);
	for (int i = 0; i < BODY_POINTS; ++i) {
		const FVec3 p = fvec3_add(com, basis_to_world(b, fvec3_sub(m->body[i], m->com)));
		float h;
		FVec3 n = fvec3(0.0f, 1.0f, 0.0f);
		if (i < 4 && b->y.y > 0.8f) {
			h = plane_height(&plane[i], p.x, p.z);
			n = plane_normal(&plane[i]);
		} else {
			if (p.y > com.y + 0.2f && b->y.y > 0.6f)
				continue; /* roof well clear of the ground */
			h = ground_height(g, p.x, p.z);
		}
		const float depth = fminf((h - p.y) * n.y, 0.5f);
		if (depth <= 0.0f)
			continue;
		const FVec3 v = fvec3_add(vel, fvec3_cross(spin, fvec3_sub(p, com)));
		const float vn = fvec3_dot(v, n);
		const float force = clampf(k * depth - c * vn, 0.0f, d->mass * F3DS_GRAVITY * 8.0f);
		FVec3 f = fvec3_scale(n, force);
		const FVec3 vt = fvec3_sub(v, fvec3_scale(n, vn));
		const float slide = fvec3_len(vt);
		if (slide > 0.01f)
			f = fvec3_sub(f, fvec3_scale(vt, fminf(0.45f * force, 0.08f * d->mass * slide / dt) / slide));
		push(acc, com, p, f);
		if (-vn > 1.5f)
			s->impact = fmaxf(s->impact, -vn);
		/* The floor or the roof striking the ground bends what is nearest:
		 * points 0..3 floor corners, 4 and 5 the bumpers, 6..9 the roof. */
		if (-vn > 5.5f) {
			const float hurt = (-vn - 5.5f) * (i < 6 ? 0.8f : 0.4f) * dt;
			if (i == 4 || i == 5) {
				damage_wheel(s, i == 4 ? 0 : 2, hurt);
				damage_wheel(s, i == 4 ? 1 : 3, hurt);
			} else {
				damage_wheel(s, i < 4 ? i : i - 6, hurt * 4.0f);
			}
		}
	}
}

static void derive(F3DSVehicleState *s, const F3DSBasis *b)
{
	const FVec3 f = b->z;
	if (f.x * f.x + f.z * f.z > 0.04f)
		s->yaw = atan2f(f.x, f.z);
	else
		s->yaw = atan2f(-b->x.z, b->x.x);
	s->pitch = asinf(clampf(f.y, -1.0f, 1.0f));
	s->roll = atan2f(b->x.y, b->y.y);
	const FVec3 v = fvec3(s->vx, s->vy, s->vz);
	s->speed = fvec3_dot(v, b->z);
	s->lateralSpeed = fvec3_dot(v, b->x);
	s->yawRate = basis_to_world(b, s->omega).y;
	s->wheelAngle = 0.5f * (s->wheelRot[0] + s->wheelRot[1]);
}

typedef struct {
	Model model;
	Plane plane[4];
} Context;

static void substep(const F3DSVehicleDef *d, F3DSVehicleState *s, const F3DSInputState *in,
	const F3DSGround *g, Context *ctx, bool sample, float dt)
{
	const Model *m = &ctx->model;
	F3DSBasis b = quat_basis(s->orient);
	FVec3 com = fvec3_add(s->pos, basis_to_world(&b, m->com));
	FVec3 vel = fvec3(s->vx, s->vy, s->vz);
	const FVec3 spin = basis_to_world(&b, s->omega);
	const float u = fvec3_dot(vel, b.z), side = fvec3_dot(vel, b.x);

	/* The steering passes the driver's demand on, with less lock the faster
	 * the car goes. It never looks at how the car is sliding or turning:
	 * understeer, oversteer and counter-steering are the tires' and the
	 * driver's business. */
	const float command = -clampf(in->steer, -1.0f, 1.0f);
	const float wanted = command * steering_lock(d, u, atan2f(s->lateralSpeed, fmaxf(fabsf(u), 1.0f)));
	/* The hands move a little more gently the faster the car goes. */
	const float hands = d->steerRate / (1.0f + fmaxf(fabsf(u) - 15.0f, 0.0f) * 0.035f);
	s->steerAngle = approachf(s->steerAngle, wanted, hands * dt);

	if (s->shiftTimer > 0.0f)
		s->shiftTimer = fmaxf(0.0f, s->shiftTimer - dt);
	float drivePedal, brakePedal;
	transmission(d, s, in, u, &drivePedal, &brakePedal);
	Drive drive = powertrain(d, s, drivePedal, u, dt);
	stability(d, s, in, u, side, drivePedal, &drive, dt);

	if (sample) {
		for (int i = 0; i < 4; ++i) {
			const FVec3 q = fvec3_add(com, basis_to_world(&b, fvec3_sub(wheel_rest(d, i), m->com)));
			sample_plane(&ctx->plane[i], g, q.x, q.z);
		}
	}

	Wheel wheel[4];
	suspension(m, d, s, &b, com, vel, spin, ctx->plane, wheel, dt);
	int touching = 0;
	FVec3 upSum = fvec3(0.0f, 0.0f, 0.0f);
	for (int i = 0; i < 4; ++i) {
		Wheel *w = &wheel[i];
		s->wheelContact[i] = w->contact;
		s->wheelLoad[i] = w->contact ? w->load : 0.0f;
		s->wheelSurface[i] = (uint8_t)ctx->plane[i].surface;
		if (!w->contact)
			continue;
		++touching;
		upSum = fvec3_add(upSum, w->n);
		s->contact[i] = w->point;
		/* A bent corner points slightly outwards. */
		const float angle = (i < 2 ? s->steerAngle : 0.0f) + vehicle_toe(s, i);
		const FVec3 head = fvec3_add(fvec3_scale(b.z, cosf(angle)), fvec3_scale(b.x, sinf(angle)));
		w->fw = fvec3_normalize(fvec3_sub(head, fvec3_scale(w->n, fvec3_dot(head, w->n))));
		w->lw = fvec3_cross(w->n, w->fw);
		/* The tilt of the wheel plane against the road: how the body leans
		 * on its springs, plus the outward lean of a bent corner. */
		const FVec3 up = fvec3_sub(b.y, fvec3_scale(w->fw, fvec3_dot(b.y, w->fw)));
		w->camber = fvec3_dot(up, w->lw) / fmaxf(fvec3_len(up), 1e-4f) + vehicle_camber(s, i);
		const FVec3 v = fvec3_add(vel, fvec3_cross(spin, fvec3_sub(w->point, com)));
		w->vx = fvec3_dot(v, w->fw);
		w->vy = fvec3_dot(v, w->lw);
	}

	Accum acc = { { 0.0f, -F3DS_GRAVITY * d->mass, 0.0f }, { 0.0f, 0.0f, 0.0f } };
	float reaction[4];
	tires(m, d, s, in, ctx->plane, wheel, &drive, brakePedal, drivePedal, &acc, com, reaction, dt);
	bodywork(m, d, s, g, &b, com, vel, spin, ctx->plane, &acc, dt);

	/* Air: thinner up high, thinner still in the wake of another car. */
	const float speed = fvec3_len(vel);
	const float density = aero_air_density(s->pos.y);
	const float wake = clampf(s->draft, 0.0f, 1.0f);
	const float dragScale = density * (1.0f - 0.35f * wake);
	/* Downforce (negative for a body that lifts) grows with the square of
	 * the speed. Pitching the nose down in braking loads the front wing and
	 * unloads the rear; a wake starves the front first. */
	const float df = clampf((d->downforce - d->lift) * density * speed * speed,
		-0.6f * d->mass * F3DS_GRAVITY, 4.0f * d->mass * F3DS_GRAVITY);
	/* The wing that presses the car down also drags: induced drag. */
	const float induced = 0.12f * fmaxf(df, 0.0f) * (1.0f - 0.35f * wake);
	const float airDrag = fminf(d->drag * speed * dragScale + (speed > 0.5f ? induced / speed : 0.0f),
		d->mass / dt * 0.5f);
	acc.force = fvec3_sub(acc.force, fvec3_scale(vel, airDrag));
	const float balance = clampf(d->aeroBalance - 4.0f * s->pitch - 0.12f * wake, 0.15f, 0.85f);
	if (df != 0.0f) {
		const FVec3 nose = fvec3_add(com, basis_to_world(&b,
			fvec3_sub(fvec3(0.0f, 0.0f, 0.5f * d->wheelBase), m->com)));
		const FVec3 tail = fvec3_add(com, basis_to_world(&b,
			fvec3_sub(fvec3(0.0f, 0.0f, -0.5f * d->wheelBase), m->com)));
		push(&acc, com, nose, fvec3(0.0f, -df * balance, 0.0f));
		push(&acc, com, tail, fvec3(0.0f, -df * (1.0f - balance), 0.0f));
	}
	/* The air shoving the side of the body, felt at the centre of pressure:
	 * a tail that weathervanes back into line. */
	if (fabsf(side) > 0.01f && d->drag > 0.0f) {
		const float shove = fminf(1.5f * d->drag * density * speed * fabsf(side),
			2.0f * d->mass * F3DS_GRAVITY);
		const FVec3 cop = fvec3_add(com, basis_to_world(&b, fvec3_sub(
			fvec3(0.0f, 0.0f, (2.0f * balance - 1.0f) * 0.5f * d->wheelBase), m->com)));
		push(&acc, com, cop, fvec3_scale(b.x, side > 0.0f ? -shove : shove));
	}

	/* Water drags and partly floats the car. */
	float water = -1000.0f;
	for (int i = 0; i < 4; ++i)
		water = fmaxf(water, ctx->plane[i].water);
	const float depth = water - s->pos.y;
	const float sunk = clampf(depth / (m->com.y * 1.8f), 0.0f, 1.0f);
	if (sunk > 0.0f) {
		acc.force = fvec3_sub(acc.force, fvec3_scale(vel,
			sunk * d->mass * fminf(0.9f + 0.12f * speed, 20.0f)));
		acc.force.y += sunk * 0.55f * d->mass * F3DS_GRAVITY;
		s->omega = fvec3_scale(s->omega, 1.0f - clampf(2.5f * sunk * dt, 0.0f, 0.5f));
	}
	s->submerged = depth > 0.7f ? s->submerged + dt : 0.0f;

	/* Parking: a braked car at walking pace holds still, even on a slope. */
	const bool parked = touching >= 3 && drivePedal <= 0.0f && (brakePedal > 0.0f || in->handbrake) &&
		speed < 0.35f && b.y.y > 0.8f;
	if (parked) {
		const FVec3 n = fvec3_normalize(upSum);
		const FVec3 slope = fvec3_sub(fvec3(0.0f, -F3DS_GRAVITY, 0.0f), fvec3_scale(n, -F3DS_GRAVITY * n.y));
		acc.force = fvec3_sub(acc.force, fvec3_scale(slope, d->mass));
		const float hold = clampf(20.0f * dt, 0.0f, 1.0f);
		vel = fvec3_sub(vel, fvec3_scale(fvec3_sub(vel, fvec3_scale(n, fvec3_dot(vel, n))), hold));
		s->omega.y *= 1.0f - hold;
		for (int i = 0; i < 4; ++i)
			s->slipLat[i] *= 1.0f - hold;
	}

	/* Integrate. */
	const FVec3 felt = fvec3_scale(fvec3_add(acc.force, fvec3(0.0f, F3DS_GRAVITY * d->mass, 0.0f)),
		1.0f / d->mass);
	s->accelLong = fvec3_dot(felt, b.z);
	s->accelLat = fvec3_dot(felt, b.x);
	vel = fvec3_add(vel, fvec3_scale(acc.force, dt / d->mass));
	const float v = fvec3_len(vel);
	if (v > SPEED_MAX)
		vel = fvec3_scale(vel, SPEED_MAX / v);

	const FVec3 I = m->inertia, t = basis_to_body(&b, acc.torque);
	const FVec3 o = s->omega, L = fvec3(I.x * o.x, I.y * o.y, I.z * o.z);
	const FVec3 gyro = fvec3_cross(o, L);
	FVec3 om = fvec3(o.x + dt * (t.x - gyro.x) / I.x, o.y + dt * (t.y - gyro.y) / I.y,
		o.z + dt * (t.z - gyro.z) / I.z);
	/* A wheel spun up or braked in the air pushes the chassis the other way. */
	for (int i = 0; i < 4; ++i)
		if (!wheel[i].contact)
			om.x -= m->wheelI * clampf(reaction[i], -4.0f, 4.0f) / I.x;
	const float rate = fvec3_len(om);
	if (rate > OMEGA_MAX)
		om = fvec3_scale(om, OMEGA_MAX / rate);
	s->omega = om;

	com = fvec3_add(com, fvec3_scale(vel, dt));
	const FQuat dq = { 0.0f, om.x, om.y, om.z };
	const FQuat qd = quat_mul(s->orient, dq);
	s->orient.w += 0.5f * dt * qd.w;
	s->orient.x += 0.5f * dt * qd.x;
	s->orient.y += 0.5f * dt * qd.y;
	s->orient.z += 0.5f * dt * qd.z;
	s->orient = quat_normalize(s->orient);
	b = quat_basis(s->orient);
	s->pos = fvec3_sub(com, basis_to_world(&b, m->com));
	s->vx = vel.x;
	s->vy = vel.y;
	s->vz = vel.z;

	for (int i = 0; i < 4; ++i)
		s->wheelRot[i] = fmodf(s->wheelRot[i] + s->wheelOmega[i] * dt, 2.0f * F3DS_PI);
	if (touching == 0) {
		s->airborne = true;
		s->airTime += dt;
	} else {
		if (s->airborne && s->airTime > 0.12f) {
			const float hit = -fvec3_dot(vel, fvec3_normalize(upSum));
			s->impact = fmaxf(s->impact, hit);
		}
		s->airborne = false;
		s->airTime = 0.0f;
	}
	derive(s, &b);
}

static bool state_finite(const F3DSVehicleState *s)
{
	const float v[] = { s->pos.x, s->pos.y, s->pos.z, s->vx, s->vy, s->vz, s->orient.w, s->orient.x,
		s->orient.y, s->orient.z, s->omega.x, s->omega.y, s->omega.z, s->rpm, s->boost,
		s->wheelOmega[0], s->wheelOmega[1], s->wheelOmega[2], s->wheelOmega[3],
		s->slipLat[0], s->slipLat[1], s->slipLat[2], s->slipLat[3] };
	for (unsigned i = 0; i < sizeof(v) / sizeof(v[0]); ++i)
		if (!isfinite(v[i]))
			return false;
	return true;
}

void physics_place(const F3DSVehicleDef *d, F3DSVehicleState *s, const F3DSGround *g,
	FVec3 pos, float yaw)
{
	vehicle_state_reset(s, d, pos, yaw);
	const FVec3 f = yaw_forward(yaw), l = yaw_left(yaw);
	float h[4];
	for (int i = 0; i < 4; ++i) {
		const FVec3 r = wheel_rest(d, i);
		h[i] = ground_height(g, pos.x + l.x * r.x + f.x * r.z, pos.z + l.z * r.x + f.z * r.z);
	}
	const float forward = (h[0] + h[1] - h[2] - h[3]) * 0.5f / d->wheelBase;
	const float left = (h[0] + h[2] - h[1] - h[3]) * 0.5f / d->trackWidth;
	const FVec3 up = fvec3_normalize(fvec3(-f.x * forward - l.x * left, 1.0f,
		-f.z * forward - l.z * left));
	const F3DSBasis b = basis_from_up(yaw, up);
	s->orient = basis_quat(&b);
	s->pos.y = 0.25f * (h[0] + h[1] + h[2] + h[3]);
	if (g) {
		const F3DSSurface surface = g->surface(g->ctx, pos.x, pos.z);
		s->surface = surface;
		for (int i = 0; i < 4; ++i)
			s->wheelSurface[i] = (uint8_t)surface;
	}
	derive(s, &b);
}

void physics_set_speed(const F3DSVehicleDef *d, F3DSVehicleState *s, float speed)
{
	const F3DSBasis b = quat_basis(s->orient);
	s->vx = b.z.x * speed;
	s->vy = b.z.y * speed;
	s->vz = b.z.z * speed;
	for (int i = 0; i < 4; ++i)
		s->wheelOmega[i] = speed / d->wheelRadius;
	derive(s, &b);
}

void physics_step(const F3DSVehicleDef *d, F3DSVehicleState *s, const F3DSInputState *in,
	const F3DSGround *g, float dt)
{
	if (!isfinite(dt) || dt <= 0.0f)
		return;
	dt = fminf(dt, 0.25f);
	const FVec3 safe = s->pos;
	const float safeYaw = s->yaw;
	int n = (int)ceilf(dt / SUBSTEP_MAX - 0.001f);
	if (n < 1) n = 1;
	const float h = dt / (float)n;

	Context ctx;
	model_init(&ctx.model, d, s, h);
	s->impact = 0.0f;
	s->hit = (F3DSHit){ 0 };
	s->wet = g ? clampf(g->wet, 0.0f, 1.0f) : 0.0f;
	s->absActive = s->tcsActive = s->escActive = s->wheelsLocked = false;
	s->wheelSpin = 0.0f;
	F3DSInputState sub = *in;
	for (int i = 0; i < n; ++i) {
		/* The ground under the wheels is refreshed every other substep. */
		substep(d, s, &sub, g, &ctx, (i & 1) == 0, h);
		sub.gearUp = sub.gearDown = 0; /* one shift request per step */
	}

	/* A corner knocked far out of shape has burst its tire; repairs pump it up again. */
	for (int i = 0; i < 4; ++i) {
		if (s->damage[i] > 0.55f)
			s->tirePressure[i] = fmaxf(0.0f, s->tirePressure[i] - dt / 12.0f);
		else
			s->tirePressure[i] = fminf(1.0f, s->tirePressure[i] + dt);
	}

	for (int a = 0; a < 2; ++a)
		s->slip[a] = fmaxf(s->slipAmount[a * 2], s->slipAmount[a * 2 + 1]);
	s->surface = (F3DSSurface)s->wheelSurface[s->wheelContact[2] || !s->wheelContact[3] ? 2 : 3];

	if (!state_finite(s)) {
		const bool ok = isfinite(safe.x) && isfinite(safe.z) && isfinite(safeYaw);
		physics_place(d, s, g, ok ? safe : fvec3(0.0f, 0.0f, 0.0f), ok ? safeYaw : 0.0f);
		return;
	}

	/* A car left on its side or roof is set back on its wheels. */
	const F3DSBasis b = quat_basis(s->orient);
	const float speed2 = s->vx * s->vx + s->vy * s->vy + s->vz * s->vz;
	if (b.y.y < 0.35f && speed2 < 4.0f)
		s->flipTimer += dt;
	else
		s->flipTimer = fmaxf(0.0f, s->flipTimer - dt);
	if (s->flipTimer > 2.0f) {
		float damage[4], pressure[4];
		F3DSDent dent[F3DS_DENTS];
		const int dents = s->dentCount;
		const float health = s->engineHealth, heat = s->engineTemp;
		memcpy(damage, s->damage, sizeof(damage));
		memcpy(pressure, s->tirePressure, sizeof(pressure));
		memcpy(dent, s->dent, sizeof(dent));
		physics_place(d, s, g, s->pos, s->yaw);
		memcpy(s->damage, damage, sizeof(damage)); /* standing it up repairs nothing */
		memcpy(s->tirePressure, pressure, sizeof(pressure));
		s->engineHealth = health;
		s->engineTemp = heat;
		memcpy(s->dent, dent, sizeof(dent));
		s->dentCount = dents;
	}
}
