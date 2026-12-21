/* Forza3DS - sun, moon and sky for an hour of the day. Hardware independent. */
#ifndef F3DS_DAYLIGHT_H
#define F3DS_DAYLIGHT_H

#include "common.h"

typedef struct {
	FVec3 light;        /* towards whatever lights the scene: sun, or moon */
	FVec3 sun, moon;    /* directions of the two discs */
	float sunColor[3];  /* direct light */
	float ambient[3];
	float zenith[3], horizon[3];
	float env[3];       /* tint of the reflections */
	float night;        /* 0 day .. 1 night: lamps and windows */
	float shadow;       /* opacity of cast shadows */
	float golden;       /* 0..1: how close the sun is to the golden hour */
	float glow[3];      /* colour of the light scattered around the sun */
	float shade[3];     /* colour of cast shadows: the sky seen from the shade */
} F3DSDaylight;

/* "hour" is wrapped to 0..24. The sun rises in the east (-X), culminates
 * towards the south (-Z) and sets in the west. */
void daylight_compute(float hour, F3DSDaylight *out);

/* Overcast sky: greyer and darker sky, weaker sun and shadows. cloud and rain
 * are 0..1; both 0 leaves the clear sky untouched. */
void daylight_weather(F3DSDaylight *d, float cloud, float rain);
/* A flash of lightning lights the whole sky and the scene for a moment, 0..1. */
void daylight_flash(F3DSDaylight *d, float flash);

#endif
