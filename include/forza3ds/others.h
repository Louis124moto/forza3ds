/* Forza3DS - the cars that are not the player's, as the renderer sees them:
 * traffic, race opponents and the ghost of a best run. */
#ifndef F3DS_OTHERS_H
#define F3DS_OTHERS_H

#include "common.h"

#define OTHERS_MAX 40

typedef struct {
	FVec3 pos;          /* on the ground under the middle of the wheelbase */
	FQuat orient;
	float steer;        /* road wheel angle, rad, positive = left */
	float wheelRot;     /* rolling angle of the wheels, rad */
	int car, paint, rim;
	bool braking;
	bool ghost;         /* drawn pale, not solid */
} F3DSOtherCar;

#endif
