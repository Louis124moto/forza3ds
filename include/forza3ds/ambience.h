/* Forza3DS - the sounds around the car: nature recordings placed to the left
 * and right, the hum of a town, rain, and the echo of tunnels and garages.
 * Hardware independent: mixes the car (mono) with the surroundings and writes
 * interleaved stereo signed 16-bit samples. */
#ifndef F3DS_AMBIENCE_H
#define F3DS_AMBIENCE_H

#include "common.h"

#define F3DS_AMB_RATE 22050.0f

typedef enum { F3DS_AMB_BIRDS = 0, F3DS_AMB_CRICKETS, F3DS_AMB_WAVES, F3DS_AMB_STREAM,
	F3DS_AMB_LOOPS } F3DSAmbLoop;

typedef enum { F3DS_REVERB_OPEN = 0, F3DS_REVERB_CITY, F3DS_REVERB_GARAGE, F3DS_REVERB_TUNNEL,
	F3DS_REVERB_COUNT } F3DSReverb;

/* What the world says about the listener's surroundings. */
typedef struct {
	bool active;        /* false fades everything out (pause, menus) */
	float forest;       /* 0..1 how wooded */
	float city;         /* 0..1 how built up */
	float sea, seaPan;  /* 0..1 closeness; -1 left .. +1 right of the car */
	float stream, streamPan;
	float night;        /* 0 day .. 1 night */
	float rain;         /* 0..1 */
	float thunder;      /* 0..1 rumble of a storm far or near */
	float speed;        /* m/s: the car covers the quiet sounds */
	float engine;       /* 0..1 how loud the engine is: it has priority */
	int reverb;         /* F3DSReverb */
	int cockpit;        /* heard from inside: duller */
	float volume;       /* 0..1, the nature volume of the settings */
	float rainVolume;   /* 0..1, the wind and rain volume of the settings */
} F3DSAmbienceParams;

#define F3DS_REVERB_COMBS 4
#define F3DS_REVERB_COMB_MAX 1700
#define F3DS_REVERB_ALLPASS 2
#define F3DS_REVERB_ALLPASS_MAX 400

typedef struct {
	float buf[F3DS_REVERB_COMBS][F3DS_REVERB_COMB_MAX];
	float damp[F3DS_REVERB_COMBS];
	float all[F3DS_REVERB_ALLPASS][F3DS_REVERB_ALLPASS_MAX];
	int combPos[F3DS_REVERB_COMBS], allPos[F3DS_REVERB_ALLPASS];
} F3DSReverbLine;

typedef struct {
	const uint8_t *loop[F3DS_AMB_LOOPS];   /* mu-law bytes, NULL if missing */
	uint32_t length[F3DS_AMB_LOOPS];
	uint32_t pos[F3DS_AMB_LOOPS];
	float gain[F3DS_AMB_LOOPS], pan[F3DS_AMB_LOOPS];
	float master, hum, humSlow, humPhase, humPhase2;
	float city[2], rainLow[2], rainHigh[2], rainGate[2], dull[2];
	float thunderLow[2], thunderRumble[2], thunderGate;
	float wet, feedback, dampness, tunnelCover;
	F3DSReverbLine line[2];     /* left and right */
	uint32_t rng;
} F3DSAmbience;

void ambience_init(F3DSAmbience *a);
/* Registers a recording in the "MUL1" format of data/amb_*.bin (a header with
 * the rate and the number of samples, then G.711 mu-law bytes). False when it
 * is malformed; the loop then stays silent. The data must outlive "a". */
bool ambience_set_loop(F3DSAmbience *a, F3DSAmbLoop which, const uint8_t *file, size_t size);
/* Decodes one G.711 mu-law byte. */
int16_t ambience_mulaw(uint8_t byte);
/* "car" holds count mono samples of the engine and the tires (may be NULL for
 * silence); "out" receives count stereo frames. */
void ambience_render(F3DSAmbience *a, const F3DSAmbienceParams *p, const int16_t *car, int16_t *out,
	int count);

#endif
