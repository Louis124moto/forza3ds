#ifndef F3DS_CAMERA_H
#define F3DS_CAMERA_H

#include "catalog.h"
#include "input.h"
#include "vehicle.h"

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
	/* Feel: all of it follows from what the car does. */
	float fov;           /* vertical field of view, rad */
	float clock;         /* s, drives the shake */
	float kick;          /* m: shake left by a landing or a collision, fades */
	float rough;         /* m: shake of the ground under the wheels */
	float lastImpact;
	bool wasAirborne;
	float lean;          /* 0..1 how hard the car is pushed sideways, smoothed */
} F3DSCamera;

#define F3DS_FOV_BASE (60.0f * F3DS_PI / 180.0f)

void camera_init(F3DSCamera *cam);
/* pos/orient: pose being rendered; speed: absolute car speed in m/s. */
void camera_update(F3DSCamera *cam, const F3DSCarVisual *car, FVec3 pos, FQuat orient, float speed,
	const F3DSInputState *in, float dt);
/* Speed, bumps, landings, collisions and the weight shifting of the car move
 * the view. Call right after camera_update(). "strength" 0 leaves the view as
 * it is (field of view included); 1 is the full effect. */
void camera_feel(F3DSCamera *cam, const F3DSVehicleState *s, float strength, float dt);

#endif
