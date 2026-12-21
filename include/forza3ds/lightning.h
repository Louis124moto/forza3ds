/* Forza3DS - storm lightning: flashes of the sky and the thunder that reaches
 * the listener later, by the distance of the strike. Deterministic from a
 * seed, hardware independent. */
#ifndef F3DS_LIGHTNING_H
#define F3DS_LIGHTNING_H

#include "common.h"

#define F3DS_LIGHTNING_RAIN 0.55f   /* rain strength from which it storms */
#define F3DS_SOUND_SPEED 343.0f

typedef struct {
	uint32_t rng;
	float wait;        /* s until the next strike */
	float flashClock;  /* s since the strike, <0 = none */
	float flash;       /* 0..1 brightness of the sky now */
	float thunderIn;   /* s until the thunder arrives, <0 = none */
	float thunderAge;  /* s since the thunder began, <0 = none */
	float thunderPower;/* 0..1 loudness of that thunder */
	float distance;    /* m of the last strike */
} F3DSLightning;

void lightning_reset(F3DSLightning *l, uint32_t seed);
/* Advances by dt. "enabled" false (setting, tunnel, garage) lets what is under way die away. */
void lightning_update(F3DSLightning *l, float rain, bool enabled, float dt);
/* Rumble now, 0..1: the thunder's envelope. */
float lightning_thunder(const F3DSLightning *l);

#endif
