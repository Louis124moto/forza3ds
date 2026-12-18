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

/* Delay lines of the exhaust and intake pipes, in samples of the internal rate. */
#define SYNTH_HEADER_MAX 640
#define SYNTH_MAIN_MAX 1792
#define SYNTH_INTAKE_MAX 768
#define SYNTH_CYL_MAX 16
#define SYNTH_BANKS 2

/* A resonant band-pass (state variable filter). */
typedef struct { float low, band; } F3DSBand;

typedef struct {
	/* Crankshaft and the pressure pulses of the cylinders. */
	float crank;                 /* position in the four-stroke cycle, 0..1 */
	float rpm, load, boost;      /* smoothed copies of the inputs */
	float exAge[SYNTH_CYL_MAX], exAmp[SYNTH_CYL_MAX];   /* exhaust pulse of each cylinder */
	float inAge[SYNTH_CYL_MAX], inAmp[SYNTH_CYL_MAX];   /* intake pulse of each cylinder */
	float popAge[4], popAmp[4];  /* late combustions in the exhaust: pops and bangs */
	float popWait, burble;
	/* Pipes. */
	float hbuf[SYNTH_BANKS][SYNTH_HEADER_MAX], hlp[SYNTH_BANKS];
	int hpos[SYNTH_BANKS];
	float mbuf[SYNTH_MAIN_MAX], mlp, muf[3], dcIn, dcOut, tilt;
	int mpos;
	float ibuf[SYNTH_INTAKE_MAX], ilp, iband[2];
	int ipos;
	float block[2];              /* the engine block rings at every combustion */
	float lpEngine[2], lpCabin[3];
	/* Mechanics and driveline. */
	float tick, knock, clunk, shiftDuck, wander, lpWander, ripplePhase, lopePhase;
	float whinePhase, whine, gearPhase, lpMech, lpBang;
	float limTimer;
	int lastGear;
	/* Forced induction. */
	float turbo, turboPhase, turboPhase2, blow, blowFlutter, chirp, rush, blade[2];
	float scPhase, motorPhase, inverter, regen;
	/* Tyres, wind, impacts. */
	float roll, scrub, wind, squeal, splash, gust, lpGust, lpWind;
	float squealPhase, squealSlip, squealGrip, treadPhase, seam, seamDist, susp, thump, prevCompression;
	F3DSBand rollBand[2], windBand, squealBand[3], stoneBand, crunchBand[3], sprayBand;
	float lpRoll, lpRain, lpSpray, lpThump, thumpPhase;
	float bankPhase[F3DS_BANK_BANDS * F3DS_BANK_LAYERS]; /* sampled engine: loop positions */
	float lpOut, lpDc;
	/* Counters the tests read. */
	unsigned pops, bangs, limiterCuts;
	uint32_t rng;
	int seamArm;
	bool primed;
} F3DSSynth;

void synth_init(F3DSSynth *s);
/* Fills sound parameters derived from a car definition and its state. */
void synth_params_from_car(F3DSSynthParams *p, const F3DSVehicleDef *d, const F3DSVehicleState *car);
float synth_firing_hz(const F3DSSynthParams *p, float rpm);
void synth_render(F3DSSynth *s, const F3DSSynthParams *p, int16_t *out, int count, float sampleRate);

#endif
