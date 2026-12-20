/* Forza3DS - the racing line painted on the road ahead: points of the route
 * with the speed that suits each one, and the colour that tells the driver
 * whether the car is too fast for it. Hardware independent. */
#ifndef F3DS_GUIDELINE_H
#define F3DS_GUIDELINE_H

#include "roadnet.h"

#define GUIDE_MAX 48
#define GUIDE_STEP 6.0f   /* m between the points of the line */

enum { GUIDE_GREEN = 0, GUIDE_YELLOW, GUIDE_RED };

typedef struct {
	float x, z, y;
	float speed;   /* m/s that suits this point, braking for what follows included */
	float dist;    /* m ahead of the car */
	bool hasY;     /* y comes from the route; otherwise the renderer asks the ground */
} F3DSGuidePoint;

/* Samples the route from "progress" m over "horizon" m. Returns the number of
 * points written (0 when the route is too short or not there). */
int guideline_build(const F3DSRoutePoint *pts, int count, float progress, float horizon,
	bool hasY, F3DSGuidePoint *out, int max);
/* Colour class of a car going "carSpeed" m/s on a point advised "speed" m/s. */
int guideline_class(float carSpeed, float speed);

#endif
