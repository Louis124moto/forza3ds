#ifndef F3DS_CAMERA_H
#define F3DS_CAMERA_H

#include "catalog.h"
#include "input.h"

typedef enum {
	F3DS_CAM_CHASE = 0,
	F3DS_CAM_COCKPIT = 1
} F3DSCameraMode;

typedef struct {
	F3DSCameraMode mode;
	float chaseDistance;
	float chaseHeight;
	float recenterSpeed;
	float orbitYaw;      /* horizontal orbit only: no free vertical movement */
	bool wasStopped;
	bool recentering;
	FVec3 eye;
	FVec3 target;
	FVec3 up;
	float heading;       /* car heading followed by the chase view */
} F3DSCamera;

void camera_init(F3DSCamera *cam);
/* pos/orient: pose being rendered; speed: absolute car speed in m/s. */
void camera_update(F3DSCamera *cam, const F3DSCarVisual *car, FVec3 pos, FQuat orient, float speed,
	const F3DSInputState *in, float dt);

#endif
