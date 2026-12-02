/* Forza3DS - rain and clouds. Deterministic from the island seed and the time
 * spent driving, hardware independent. */
#ifndef F3DS_WEATHER_H
#define F3DS_WEATHER_H

#include "common.h"

typedef struct {
	float clock;   /* seconds since the weather started */
	float rain;    /* 0 none .. 1 downpour: what falls now */
	float cloud;   /* 0 clear .. 1 overcast */
	float wet;     /* 0 dry .. 1 soaked: the ground, which lags the rain */
} F3DSWeather;

/* Length of one weather slot in the automatic mode, s. */
#define F3DS_WEATHER_SLOT 240.0f

/* Clear and dry (the automatic mode always starts that way). */
void weather_reset(F3DSWeather *w);
/* Moves on by dt. mode is a F3DS_WEATHER_* of the settings. */
void weather_update(F3DSWeather *w, int mode, uint32_t seed, float dt);
/* What the automatic mode wants at a time: rain 0..1 and cloud 0..1. */
void weather_schedule(uint32_t seed, float clock, float *rain, float *cloud);

#endif
