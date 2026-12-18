/* Forza3DS - instrument cluster of the lower screen: every car gets the dials
 * that suit its engine and body, in the colour of its paint. */
#ifndef F3DS_CLUSTER_H
#define F3DS_CLUSTER_H

#include "canvas.h"
#include "vehicle.h"

typedef enum {
	F3DS_CLUSTER_CLASSIC = 0, /* one round tachometer, speed in the middle */
	F3DS_CLUSTER_SPORT,       /* shift lights, big gear, for high revving engines */
	F3DS_CLUSTER_RETRO,       /* two round dials with needles */
	F3DS_CLUSTER_DIGITAL,     /* big digits and a segmented bar */
	F3DS_CLUSTER_EV,          /* motor load bar, no gears */
	F3DS_CLUSTER_RALLY,       /* tachometer with grip bars and boost */
	F3DS_CLUSTER_TRUCK,       /* torque band, economy zone */
	F3DS_CLUSTER_COUNT
} F3DSClusterStyle;

/* The style that fits a definition (engine, tyres, induction, revs). */
F3DSClusterStyle cluster_style(const F3DSVehicleDef *d);
const char *cluster_style_name(F3DSClusterStyle style);
/* A bright accent colour from a paint colour (RGB 0..1). */
uint16_t cluster_accent(const float rgb[3]);
/* Draws the dials in the area x 0..200, y 14..212. */
void cluster_draw(F3DSCanvas *c, F3DSClusterStyle style, uint16_t accent,
	const F3DSVehicleDef *d, const F3DSVehicleState *car);

#endif
