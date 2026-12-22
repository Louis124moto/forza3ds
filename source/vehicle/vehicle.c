#include "vehicle.h"
#include "aero.h"
#include "engines.h"
#include <string.h>

const char *induction_name(int type)
{
	static const char *const names[F3DS_INDUCTION_COUNT] = {
		"Aucune", "Turbo", "Bi-turbo", "Turbo séquentiel", "Compresseur"
	};
	return (unsigned)type < F3DS_INDUCTION_COUNT ? names[type] : names[0];
}

void vehicle_state_reset(F3DSVehicleState *s, const F3DSVehicleDef *d, FVec3 pos, float yaw)
{
	const int model = s->visualModelId;
	memset(s, 0, sizeof(*s));
	s->visualModelId = model;
	s->pos = pos;
	s->yaw = yaw;
	s->orient = quat_yaw(yaw);
	s->gear = 1;
	s->rpm = d->idleRpm;
	s->engineTemp = 80.0f;
	s->engineHealth = 1.0f;
	const float front = d->mass * F3DS_GRAVITY * d->weightFront * 0.5f;
	const float rear = d->mass * F3DS_GRAVITY * (1.0f - d->weightFront) * 0.5f;
	s->wheelLoad[0] = s->wheelLoad[1] = front;
	s->wheelLoad[2] = s->wheelLoad[3] = rear;
	for (int i = 0; i < F3DS_WHEELS; ++i) {
		s->wheelContact[i] = true;
		/* Off the garage floor: tires part warm, discs cool. */
		s->tireTemp[i] = 0.85f * aero_tire_optimum(d->tireType);
		s->brakeTemp[i] = 40.0f;
		s->tirePressure[i] = 1.0f;
	}
}

/* Naturally aspirated curve: builds up to the torque peak, then falls away
 * smoothly. The camshaft moves the peak up; intake and exhaust help most at
 * high revs. No ceiling is applied to any part level or to the rev limit. */
float vehicle_torque_boosted(const F3DSVehicleDef *d, float rpm, float boostBar)
{
	const F3DSEngineKind *kind = engine_kind(d->engineType);
	const float peak = fmaxf(d->torquePeakRpm + d->camshaftLevel * 350.0f, d->idleRpm + 100.0f);
	float curve;
	if (kind->plateau > 0.0f) {
		/* A motor pulls the same from standstill, then power is constant. */
		const float knee = fmaxf(d->maxRpm * kind->plateau, d->idleRpm + 100.0f);
		curve = rpm <= knee ? 1.0f : knee / rpm;
	} else if (rpm <= peak) {
		const float t = (rpm - d->idleRpm) / (peak - d->idleRpm);
		const float low = fmaxf(0.35f, kind->idleTorque - d->camshaftLevel * 0.025f);
		curve = low + (1.0f - low) * smoothstepf(t);
	} else {
		const float span = peak * kind->spread * (0.75f + 0.04f * (d->intakeLevel + d->exhaustLevel));
		const float over = (rpm - peak) / fmaxf(span, 100.0f);
		curve = 1.0f / (1.0f + 0.55f * over * over);
	}
	const float highRev = smoothstepf((rpm - d->idleRpm) / fmaxf(peak - d->idleRpm, 100.0f));
	const float parts = 1.0f
		+ d->intakeLevel * (0.025f + 0.030f * highRev)
		+ d->exhaustLevel * (0.030f + 0.035f * highRev)
		+ d->camshaftLevel * (0.060f * highRev)
		+ d->injectorLevel * 0.040f
		+ d->pistonLevel * 0.055f;
	const float charge = 1.0f + (d->inductionType != F3DS_INDUCTION_NONE ? fmaxf(boostBar, 0.0f) * 0.55f : 0.0f);
	return d->torqueBase * curve * parts * charge;
}

float vehicle_engine_torque(const F3DSVehicleDef *d, float rpm)
{
	return vehicle_torque_boosted(d, rpm, d->turboBoostBar);
}

int vehicle_power_curve(const F3DSVehicleDef *d, int points, float *rpm, float *torque, float *kw,
	int *peakTorque, int *peakPower)
{
	if (points < 2) points = 2;
	if (points > 128) points = 128;
	int bt = 0, bp = 0;
	for (int i = 0; i < points; i++) {
		const float r = d->idleRpm + (d->maxRpm - d->idleRpm) * (float)i / (float)(points - 1);
		const float t = vehicle_engine_torque(d, r);
		rpm[i] = r;
		torque[i] = t;
		kw[i] = t * r * (2.0f * F3DS_PI / 60.0f) / 1000.0f;
		if (t > torque[bt]) bt = i;
		if (kw[i] > kw[bp]) bp = i;
	}
	if (peakTorque) *peakTorque = bt;
	if (peakPower) *peakPower = bp;
	return points;
}

float vehicle_peak_power_kw(const F3DSVehicleDef *d)
{
	float best = 0.0f;
	const float step = fmaxf((d->maxRpm - d->idleRpm) / 64.0f, 1.0f);
	for (float rpm = d->idleRpm; rpm <= d->maxRpm; rpm += step) {
		const float kw = vehicle_engine_torque(d, rpm) * rpm * (2.0f * F3DS_PI / 60.0f) / 1000.0f;
		best = fmaxf(best, kw);
	}
	return best;
}

float surface_wet_grip(F3DSSurface surface, float wet)
{
	/* Rain hurts asphalt most (a film of water) and mud next; gravel drains. */
	static const float loss[F3DS_SURFACE_COUNT] = { 0.38f, 0.08f, 0.28f, 0.34f, 0.10f, 0.0f };
	if ((unsigned)surface >= F3DS_SURFACE_COUNT)
		surface = F3DS_SURFACE_ASPHALT;
	return 1.0f - loss[surface] * clampf(wet, 0.0f, 1.0f);
}

float tire_surface_grip(F3DSTireType tire, F3DSSurface surface)
{
	static const float grip[F3DS_TIRE_COUNT][F3DS_SURFACE_COUNT] = {
		/* asphalt, gravel, grass, dirt, sand, water */
		{ 1.00f, 0.55f, 0.45f, 0.58f, 0.36f, 0.40f }, /* road */
		{ 1.12f, 0.50f, 0.40f, 0.52f, 0.32f, 0.36f }, /* sport */
		{ 1.24f, 0.44f, 0.34f, 0.46f, 0.27f, 0.30f }, /* semi-slick */
		{ 1.36f, 0.36f, 0.28f, 0.38f, 0.22f, 0.22f }, /* slick */
		{ 0.94f, 0.80f, 0.62f, 0.86f, 0.58f, 0.52f }, /* rally */
		{ 0.84f, 0.76f, 0.76f, 0.82f, 0.72f, 0.58f }, /* off-road */
	};
	if ((unsigned)tire >= F3DS_TIRE_COUNT) tire = F3DS_TIRE_ROAD;
	if ((unsigned)surface >= F3DS_SURFACE_COUNT) surface = F3DS_SURFACE_ASPHALT;
	return grip[tire][surface];
}

const F3DSSurfaceInfo *surface_info(F3DSSurface surface)
{
	/* Loose surfaces need far more slip to give their force and keep it (or
	 * even push material) when sliding; wet grass gives up past its peak. */
	static const F3DSSurfaceInfo info[F3DS_SURFACE_COUNT] = {
		/* peak  slide rolling plough rough  bumps rut    ruts  dig   patch relax */
		{ 1.00f, 0.82f, 0.013f, 0.00f, 0.000f, 0.00f, 0.000f, 0.00f, 0.00f, 0.00f, 0.30f }, /* asphalt */
		/* gravel: small loose stones, shallow ruts */
		{ 2.10f, 0.96f, 0.036f, 0.17f, 0.007f, 1.40f, 0.022f, 0.30f, 0.05f, 0.12f, 0.70f },
		/* grass: tufts and lumps, slippery once past the peak */
		{ 1.70f, 0.66f, 0.065f, 0.04f, 0.017f, 0.55f, 0.008f, 0.22f, 0.02f, 0.16f, 0.60f },
		/* dirt: deep ruts */
		{ 1.75f, 0.88f, 0.042f, 0.09f, 0.009f, 0.80f, 0.045f, 0.26f, 0.05f, 0.10f, 0.60f },
		/* sand: soft waves, wheels dig in */
		{ 2.50f, 1.00f, 0.150f, 0.30f, 0.020f, 0.30f, 0.030f, 0.34f, 0.14f, 0.08f, 0.85f },
		/* water bed */
		{ 1.40f, 0.55f, 0.120f, 0.05f, 0.008f, 0.50f, 0.000f, 0.00f, 0.05f, 0.05f, 0.50f },
	};
	return &info[(unsigned)surface < F3DS_SURFACE_COUNT ? surface : 0];
}

const char *surface_name(F3DSSurface surface)
{
	static const char *names[F3DS_SURFACE_COUNT] = {
		"Asphalte", "Gravier", "Herbe", "Terre", "Sable", "Eau"
	};
	return names[(unsigned)surface < F3DS_SURFACE_COUNT ? surface : 0];
}

/* Slip angle (rad) at which each tire reaches peak lateral force. */
float tire_peak_slip(F3DSTireType tire)
{
	static const float peak[F3DS_TIRE_COUNT] = { 0.125f, 0.112f, 0.102f, 0.092f, 0.160f, 0.190f };
	if ((unsigned)tire >= F3DS_TIRE_COUNT) tire = F3DS_TIRE_ROAD;
	return peak[tire];
}

const char *tire_name(F3DSTireType tire)
{
	static const char *names[F3DS_TIRE_COUNT] = {
		"Route", "Sport", "Semi-slick", "Slick", "Rallye", "Tout-terrain"
	};
	return (unsigned)tire < F3DS_TIRE_COUNT ? names[tire] : "?";
}

static bool positive(float v) { return isfinite(v) && v > 0.0f; }
static bool non_negative(float v) { return isfinite(v) && v >= 0.0f; }
static bool unit(float v) { return isfinite(v) && v >= 0.0f && v <= 1.0f; }

float vehicle_toe(const F3DSVehicleState *s, int wheel)
{
	/* Wheels 0 and 2 are on the left and bend towards the left. */
	return (unsigned)wheel < F3DS_WHEELS ?
		((wheel & 1) ? -0.055f : 0.055f) * s->damage[wheel] : 0.0f;
}

float vehicle_camber(const F3DSVehicleState *s, int wheel)
{
	/* A bent corner leans outwards: the top of the left wheels goes left. */
	return (unsigned)wheel < F3DS_WHEELS ?
		((wheel & 1) ? -1.0f : 1.0f) * 0.16f * s->damage[wheel] : 0.0f;
}

bool vehicle_def_valid(const F3DSVehicleDef *d)
{
	if (!positive(d->mass) || !positive(d->wheelRadius) || !positive(d->wheelBase) ||
	    !positive(d->trackWidth) || !positive(d->cgHeight) || !positive(d->maxSteerAngle) ||
	    !positive(d->steerRate) ||
	    !non_negative(d->drag) || !non_negative(d->rollResist) ||
	    !non_negative(d->downforce) || !non_negative(d->lift) || !unit(d->aeroBalance) ||
	    !(d->weightFront > 0.1f && d->weightFront < 0.9f))
		return false;
	if (!non_negative(d->brakeForce) || !unit(d->brakeBiasFront) || !non_negative(d->handbrakeForce))
		return false;
	for (int a = 0; a < 2; ++a)
		if (!positive(d->rideHeight[a]) || !positive(d->springRate[a]) ||
		    !non_negative(d->damperCompression[a]) || !non_negative(d->damperRebound[a]) ||
		    !non_negative(d->antiRoll[a]))
			return false;
	if ((unsigned)d->tireType >= F3DS_TIRE_COUNT || !positive(d->tireGrip) ||
	    !non_negative(d->tireTrail))
		return false;
	if (!unit(d->frontTorqueShare) || !unit(d->diffFrontLock) || !unit(d->diffCenterLock) ||
	    !unit(d->diffRearLock) || !positive(d->finalDrive) || !positive(-d->gearRatioR) ||
	    !positive(d->drivetrainEff) || !non_negative(d->shiftTime) ||
	    d->gearCount < 1 || d->gearCount > F3DS_MAX_GEARS ||
	    (d->manualTransmission != 0 && d->manualTransmission != 1))
		return false;
	for (int i = 0; i < F3DS_MAX_GEARS; ++i)
		if (!positive(d->gearRatios[i])) return false;
	return positive(d->idleRpm) && isfinite(d->maxRpm) && d->maxRpm > d->idleRpm &&
		positive(d->torqueBase) && positive(d->torquePeakRpm) &&
		non_negative(d->turboBoostBar) &&
		(unsigned)d->inductionType < F3DS_INDUCTION_COUNT &&
		(d->antiLag == 0 || d->antiLag == 1) &&
		d->intakeLevel >= 0 && d->exhaustLevel >= 0 && d->camshaftLevel >= 0 &&
		d->injectorLevel >= 0 && d->pistonLevel >= 0 &&
		(unsigned)d->engineType < F3DS_ENGINE_COUNT &&
		(engine_is_electric(d->engineType) || (d->cylinders > 0 && positive(d->displacementLitres)));
}
