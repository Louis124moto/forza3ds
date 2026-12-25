/* Forza3DS - vehicle mechanical definition and runtime state.
 * Visual data lives separately in catalog.h. */
#ifndef F3DS_VEHICLE_H
#define F3DS_VEHICLE_H

#include "common.h"

#define F3DS_MAX_GEARS 10

enum { F3DS_FRONT = 0, F3DS_REAR = 1 };

typedef enum {
	F3DS_TIRE_ROAD = 0,
	F3DS_TIRE_SPORT,
	F3DS_TIRE_SEMISLICK,
	F3DS_TIRE_SLICK,
	F3DS_TIRE_RALLY,
	F3DS_TIRE_OFFROAD,
	F3DS_TIRE_COUNT
} F3DSTireType;

typedef enum {
	F3DS_SURFACE_ASPHALT = 0,
	F3DS_SURFACE_GRAVEL,
	F3DS_SURFACE_GRASS,
	F3DS_SURFACE_DIRT,
	F3DS_SURFACE_SAND,
	F3DS_SURFACE_WATER,
	F3DS_SURFACE_COUNT
} F3DSSurface;

typedef enum {
	F3DS_INDUCTION_NONE = 0,   /* naturally aspirated */
	F3DS_INDUCTION_TURBO,     /* one turbocharger */
	F3DS_INDUCTION_TWIN,      /* two turbochargers, in parallel */
	F3DS_INDUCTION_SEQUENTIAL,/* a small turbo, then a big one */
	F3DS_INDUCTION_SUPERCHARGER,
	F3DS_INDUCTION_COUNT
} F3DSInductionType;

const char *induction_name(int type);

/* Physical definition (SI units). Everything below "tunable" can be changed in
 * the workshop and is read by the simulation on the very next step. */
typedef struct {
	/* Chassis. */
	float mass, weightFront, wheelRadius, wheelBase, trackWidth, cgHeight;
	float maxSteerAngle, steerRate;
	float drag, rollResist;
	float downforce;          /* N of load per (m/s)^2, pressed onto both axles */
	float aeroBalance;        /* 0..1 share of the downforce on the front axle */
	float lift;               /* N of lift per (m/s)^2: the body's own, taken off the downforce */

	/* Brakes (tunable). */
	float brakeForce, brakeBiasFront, handbrakeForce;

	/* Suspension per axle (tunable). */
	float rideHeight[2], springRate[2], damperCompression[2], damperRebound[2];
	float antiRoll[2];        /* bar stiffness as a share of the spring rate */

	/* Tires (tunable). */
	F3DSTireType tireType;
	float tireGrip;
	float tireTrail;          /* m, pneumatic trail of the tread at zero slip */

	/* Drivetrain (tunable). */
	float frontTorqueShare, diffFrontLock, diffCenterLock, diffRearLock;
	float finalDrive, gearRatioR, drivetrainEff, shiftTime;
	int gearCount;
	int manualTransmission;
	float gearRatios[F3DS_MAX_GEARS];

	/* Engine and replaceable parts (tunable). */
	float idleRpm, maxRpm, torqueBase, torquePeakRpm;
	float turboBoostBar;
	int inductionType;        /* F3DSInductionType */
	int antiLag;              /* 0/1: holds the boost off the throttle, with bangs */
	int intakeLevel, exhaustLevel, camshaftLevel, injectorLevel, pistonLevel;
	int cylinders;
	float displacementLitres;
	int engineType;           /* F3DSEngineType */
} F3DSVehicleDef;

/* Wheel order everywhere: front left, front right, rear left, rear right. */
#define F3DS_WHEELS 4

/* Runtime state. The rigid body is described by pos (ground-level point under
 * the middle of the wheelbase), the velocity of the centre of gravity, the
 * orientation and the angular velocity; the remaining fields derive from it. */
/* A crumpled patch of bodywork, in the body frame (+X left, +Z forward). The
 * metal moves along (nx, nz), the way the obstacle pushed it. */
#define F3DS_DENTS 6
typedef struct { float x, z, nx, nz, depth, radius; } F3DSDent;

/* The strongest contact of a collision pass: what the blow was and where, so
 * the caller can give the car that was hit its own share of the response. */
typedef struct {
	float speed;       /* closing speed, m/s */
	float slide;       /* tangential speed at the contact, m/s */
	float j;           /* normal impulse applied, kg m/s */
	float px, py, pz;  /* contact point, world */
	float nx, nz;      /* unit normal, out of the obstacle */
	uint8_t material;  /* F3DS_MATERIAL of what was met */
} F3DSHit;

typedef struct {
	int visualModelId;
	FVec3 pos;
	FQuat orient;
	FVec3 omega;               /* rad/s, body frame (x left, y up, z forward) */
	float yaw;                 /* heading, derived */
	float vx, vz, vy;          /* centre of gravity velocity, world */
	bool airborne;             /* no wheel touches the ground */
	float airTime;             /* s spent in the air */
	float yawRate;             /* rad/s about the world vertical */
	float steerAngle;          /* road wheel angle, rad, positive = left */
	int gear;                  /* 0 = reverse, 1..N forward */
	float rpm, engineLoad, throttle;
	float shiftTimer;
	float speed, lateralSpeed; /* body frame, m/s (lateral positive = left) */
	float boost;               /* current turbo pressure, bar */
	float pitch, roll;         /* rad; positive pitch = nose up, roll = right */
	float accelLong, accelLat; /* m/s^2, body frame */
	float wheelLoad[4];        /* N */
	float wheelOmega[4];       /* rad/s, positive rolls forwards */
	float wheelRot[4];         /* visual wheel rotation, rad */
	float compression[4];      /* m from the static ride position */
	float slipLat[4];          /* lagged tan(slip angle) */
	float slipAmount[4];       /* 0..1 how hard each tire slides or spins */
	uint8_t wheelSurface[4];   /* F3DSSurface */
	bool wheelContact[4];
	FVec3 contact[4];          /* ground point under each touching wheel */
	float slip[2];             /* 0..1 sliding amount per axle */
	float wheelSpin;           /* 0..1 driven wheels spinning */
	float wheelAngle;          /* mean front wheel rotation, rad */
	float tcsCut;              /* torque removed by traction control, 0..1 */
	float impact;              /* strength of the last collision, m/s */
	F3DSHit hit;               /* its strongest contact, cleared each step */
	float escCut;              /* torque removed by stability control, 0..1 */
	float dig[4];              /* 0..1 how far a spinning wheel has dug in */
	float damage[4];           /* 0..1 corner bent by hard landings */
	float tireTemp[4];         /* degrees C, tread */
	float brakeTemp[4];        /* degrees C, discs */
	float draft;               /* 0..1 slipstream, set by whoever knows the other cars */
	float engineTemp;          /* degrees C, coolant */
	float airSpeed;            /* m/s of the air against the body: speed and wind */
	float engineHealth;        /* 0.2..1, burnt by overheating */
	float tirePressure[4];     /* 0..1 of the working pressure; a puncture lets it go */
	float wheelAir[4];         /* s each wheel has been off the ground */
	float flipTimer;           /* s spent on the side or roof, nearly still */
	float submerged;           /* s spent too deep in water */
	float wet;                 /* 0..1 wetness of the ground it drives on */
	F3DSDent dent[F3DS_DENTS]; /* bodywork damage, until repaired */
	int dentCount;
	bool absActive, tcsActive, escActive, wheelsLocked, revLimited;
	F3DSSurface surface;
} F3DSVehicleState;

/* How a surface behaves under a tire, besides its grip. */
typedef struct {
	float peakScale;  /* slip needed to reach peak force, relative to asphalt */
	float slide;      /* force kept when sliding far past the peak */
	float rolling;    /* rolling resistance coefficient */
	float plough;     /* extra drag of loose material pushed by a sliding tire */
	float roughness;  /* bump amplitude, m */
	float bumpScale;  /* bumps per metre */
	float rut;        /* depth of the winding ruts, m */
	float rutScale;   /* how tightly the ruts wind, per metre */
	float dig;        /* extra rolling resistance of a wheel that has dug in */
	float patchiness; /* random grip variation, fraction */
	float relax;      /* distance for lateral force to build up, m */
} F3DSSurfaceInfo;

const F3DSSurfaceInfo *surface_info(F3DSSurface surface);

/* Reset the runtime state at a pose, engine idling in first gear. */
void vehicle_state_reset(F3DSVehicleState *s, const F3DSVehicleDef *d, FVec3 pos, float yaw);

/* Full-load crankshaft torque (Nm) at a given rpm with the given boost. */
float vehicle_torque_boosted(const F3DSVehicleDef *d, float rpm, float boostBar);
/* Steady-state full-load torque (turbo at its configured pressure). */
float vehicle_engine_torque(const F3DSVehicleDef *d, float rpm);
/* Peak power in kW over the rev range (steady state). */
float vehicle_peak_power_kw(const F3DSVehicleDef *d);
/* The curves of a dyno run from idle to the limiter, "points" samples (2..128):
 * rpm, torque (Nm) and power (kW). The indices of the peaks are returned. */
int vehicle_power_curve(const F3DSVehicleDef *d, int points, float *rpm, float *torque, float *kw,
	int *peakTorque, int *peakPower);

float tire_surface_grip(F3DSTireType tire, F3DSSurface surface);
/* Share of the grip kept on a surface that is wet (0 dry .. 1 soaked). */
float surface_wet_grip(F3DSSurface surface, float wet);
const char *surface_name(F3DSSurface surface);
float tire_peak_slip(F3DSTireType tire);
const char *tire_name(F3DSTireType tire);

/* Steering error of a bent wheel (rad, positive = left). */
float vehicle_toe(const F3DSVehicleState *s, int wheel);

/* Lean of a bent wheel's plane (rad, positive = top leaning left, outwards
 * on the left side): what the eye sees and the tire feels are the same. */
float vehicle_camber(const F3DSVehicleState *s, int wheel);

/* True when every field is finite and physically usable. */
bool vehicle_def_valid(const F3DSVehicleDef *d);

#endif
