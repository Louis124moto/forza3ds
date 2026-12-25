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
	float fog;     /* 0 clear air .. 1 thick mist: comes and goes over minutes */
	/* The climate of the season: how often showers come, how hard, how foggy. 1 = plain. */
	float showerK, strengthK, fogK, cloudBase;
} F3DSWeather;

/* Length of one weather slot in the automatic mode, s. */
#define F3DS_WEATHER_SLOT 240.0f

/* Clear and dry (the automatic mode always starts that way). */
void weather_reset(F3DSWeather *w);
/* Moves on by dt. mode is a F3DS_WEATHER_* of the settings. */
void weather_update(F3DSWeather *w, int mode, uint32_t seed, float dt);
/* What the automatic mode wants at a time: rain 0..1 and cloud 0..1. */
void weather_schedule(uint32_t seed, float clock, float *rain, float *cloud);
/* The same with the climate of a season. */
void weather_schedule_climate(uint32_t seed, float clock, float showerK, float strengthK, float *rain, float *cloud);
float weather_fog_schedule_climate(uint32_t seed, float clock, float fogK);
/* Sets the climate used by the automatic mode (clamped to sane values). */
void weather_set_climate(F3DSWeather *w, float showerK, float strengthK, float fogK, float cloudBase);

/* What the automatic mode wants for the fog at a time, 0..1: morning mist,
 * banks that last a few minutes. Never in the first slot. */
float weather_fog_schedule(uint32_t seed, float clock);
/* The wind at a time, m/s in world axes: a breeze that turns slowly, gusts, and
 * more of both when it rains. Deterministic from the seed and the weather clock. */
void weather_wind(const F3DSWeather *w, uint32_t seed, float *windX, float *windZ);

/* How far one sees, 1 clear .. 0.1 : fog and heavy rain shorten it. */
float weather_visibility(const F3DSWeather *w);

#endif
