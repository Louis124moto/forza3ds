/* Forza3DS - procedural engine, tire, surface and wind synthesis.
 * Hardware independent: renders signed 16-bit mono samples. */
#ifndef F3DS_SYNTH_H
#define F3DS_SYNTH_H

#include "common.h"
#include "enginebank.h"
#include "vehicle.h"

typedef struct {
	bool active;             /* false renders silence */
	float rpm, idleRpm, maxRpm;
	float load;              /* 0..1 */
	float boost;             /* bar */
	int induction;           /* F3DSInductionType */
	int antiLag;             /* 0/1 */
	int cylinders;
	int engineType;          /* F3DSEngineType */
	float displacementLitres;
	int intake, exhaust, camshaft, injectors, pistons;
	int cockpit;             /* muffled, heard from inside */
	float speed;             /* m/s */
	float slip;              /* 0..1 tire squeal */
	float impact;            /* collision strength, m/s */
	int surface;             /* F3DSSurface */
	int grounded;
	float wet;               /* 0..1 how wet the ground is */
	int gear;                /* 0 reverse, 1.. forward */
	float compression;       /* m, deepest corner of the suspension */
	float engineVolume, tyreVolume, windVolume; /* 0..1: engine, tyres/road/gearbox, wind */
	int lite;                /* 1 drops the fine layers of the synthesis to save CPU */
	/* Sampled engine, when one is loaded: its loops replace the synthesised
	 * engine voice. NULL keeps the synthesiser. */
	const F3DSEngineBank *bank;
} F3DSSynthParams;

typedef struct {
	float crank;             /* position in the four-stroke cycle, 0..1 */
	float exc[2];            /* pressure of the last combustions, per exhaust bank */
	float pipe[2][2];        /* exhaust resonators */
	float intakeExc, intakeRes[2];
	float tick, knock, bang;
	float whinePhase, whine, susp, prevCompression;
	float phase, subPhase, lopePhase, turboPhase, squealPhase, beatPhase, crackle;
	float rpm, load, boost, wind, squeal, roll, scrub, thump, blowoff;
	float splash, lpSplash;  /* spray and the hiss of a wet skid */
	float lpEngine, lpEngine2, lpWind, lpRoll, hpPrev, lpOut;
	float bankPhase[F3DS_BANK_BANDS * F3DS_BANK_LAYERS]; /* sampled engine: loop positions */
	uint32_t rng;
	/* Realism details: limiter, shifts, drone, seams, chirp, squeal wobble. */
	float lpRain, lpRough, lpBody, lpSub, lpPop, popWait;
	float limiter, limTimer, shiftDuck, drone[2], dronePhase, mech, lpMech;
	float seam, seamDist, tread, treadPhase, flutterPhase, chirp, chirpPhase;
	float squealWobble, lpWob, squealNoise, lpSq;
	int lastGear, seamArm;
	bool primed;
} F3DSSynth;

void synth_init(F3DSSynth *s);
/* Fills sound parameters derived from a car definition and its state. */
void synth_params_from_car(F3DSSynthParams *p, const F3DSVehicleDef *d, const F3DSVehicleState *car);
float synth_firing_hz(const F3DSSynthParams *p, float rpm);
void synth_render(F3DSSynth *s, const F3DSSynthParams *p, int16_t *out, int count, float sampleRate);

#endif
