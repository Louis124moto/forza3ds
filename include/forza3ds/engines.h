/* Forza3DS - kinds of engines: how they pull and how they sound.
 * Hardware independent. */
#ifndef F3DS_ENGINES_H
#define F3DS_ENGINES_H

#include "common.h"

typedef enum {
	F3DS_ENGINE_I4 = 0,
	F3DS_ENGINE_BOXER4,
	F3DS_ENGINE_I3,
	F3DS_ENGINE_V6,
	F3DS_ENGINE_I6,
	F3DS_ENGINE_V8,
	F3DS_ENGINE_V10,
	F3DS_ENGINE_V12,
	F3DS_ENGINE_ROTARY,
	F3DS_ENGINE_ELECTRIC,
	F3DS_ENGINE_DIESEL,
	F3DS_ENGINE_V2,
	F3DS_ENGINE_TWO_STROKE,
	F3DS_ENGINE_W16,
	F3DS_ENGINE_COUNT
} F3DSEngineType;

typedef struct {
	const char *name;
	/* Behaviour. */
	float idleTorque;  /* torque at idle, share of the peak, before the camshaft */
	float spread;      /* how long the torque holds past its peak */
	float response;    /* how quickly the revs rise and fall */
	float plateau;     /* electric: share of the top speed up to which the torque is flat; 0 otherwise */
	/* Sound: weights of the first five firing harmonics, then of the
	 * half orders, and the extras. All 1 or 0 for the plain four. */
	float harm[5];
	float sub;
	float uneven;      /* cross-plane thump */
	float beat;        /* two banks a little out of tune: the boxer grumble */
	float rasp;        /* noise at high revs */
	float pop;         /* crackles when lifting off */
	float whine;       /* electric motor tone */
	float clatter;     /* diesel knock */
	float pitch;       /* firing pulses per cylinder, relative to a four stroke */
	float cut;         /* muffler brightness */
} F3DSEngineKind;

/* Firing order of an engine: the crank angle of each combustion within the
 * four-stroke cycle (0..1 of 720 degrees) and the exhaust bank it blows into.
 * Returns the number of pulses (at most ENGINE_PULSES_MAX); an electric motor has none. */
#define ENGINE_PULSES_MAX 16
int engine_firing(int type, int cylinders, float angle[ENGINE_PULSES_MAX], uint8_t bank[ENGINE_PULSES_MAX]);

const F3DSEngineKind *engine_kind(int type);
const char *engine_name(int type);
bool engine_is_electric(int type);

#endif
