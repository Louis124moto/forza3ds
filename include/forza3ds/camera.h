#ifndef F3DS_CAMERA_H
#define F3DS_CAMERA_H

#include "catalog.h"
#include "input.h"
#include "vehicle.h"

/* One button cycles the views in this order: chase, cockpit, bonnet, bumper. */
typedef enum {
	F3DS_CAM_CHASE = 0,
	F3DS_CAM_COCKPIT = 1,
	F3DS_CAM_HOOD = 2,
	F3DS_CAM_BUMPER = 3,
	F3DS_CAM_MODES
} F3DSCameraMode;

/* The cameras of a race: the start line while the lights count down, and the
 * finish line once the car has crossed it. */
typedef enum {
	F3DS_CINE_NONE = 0,
	F3DS_CINE_START,
	F3DS_CINE_FINISH
} F3DSCineKind;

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
	float fovScale, shakeScale; /* the player's settings for the sense of speed */
	float lean;          /* 0..1 how hard the car is pushed sideways, smoothed */
	/* The chase view follows between the heading and the direction of travel. */
	bool headingReady;
	float velYaw, velSpeed;
	float lookBack;      /* 0..1 how far the view has turned to look behind */
	/* Race cameras. */
	float cineBlend;     /* 0 = the driver's view, 1 = fully the race camera */
	F3DSCineKind cineKind;
	bool cineFixed;      /* finish camera: its place is chosen once */
	FVec3 cineEye;
} F3DSCamera;

#define F3DS_FOV_BASE (60.0f * F3DS_PI / 180.0f)

/* Vertical field of view of a view at rest, rad. */
float camera_base_fov(F3DSCameraMode mode);
/* True when the eye is on the car (cockpit, bonnet, bumper) and the camera is not
 * in the middle of a race shot: the near plane is close and the body is not shadowed. */
bool camera_close_view(const F3DSCamera *cam);
/* Field of view to draw with: the race cameras narrow it. */
float camera_view_fov(const F3DSCamera *cam);

void camera_init(F3DSCamera *cam);
/* Ground velocity of the car, m/s: call before camera_update(). */
void camera_motion(F3DSCamera *cam, float vx, float vz);
/* A race camera: "t" is the time in seconds since it began, "length" how long
 * the start sweep lasts. kind NONE gives the view back to the driver. Call right
 * after camera_feel(); the view blends in and out by itself. */
void camera_cinematic(F3DSCamera *cam, F3DSCineKind kind, FVec3 pos, float yaw, float t,
	float length, float dt);
/* pos/orient: pose being rendered; speed: absolute car speed in m/s. */
void camera_update(F3DSCamera *cam, const F3DSCarVisual *car, FVec3 pos, FQuat orient, float speed,
	const F3DSInputState *in, float dt);
/* Speed, bumps, landings, collisions and the weight shifting of the car move
 * the view. Call right after camera_update(). "strength" 0 leaves the view as
 * it is (field of view included); 1 is the full effect. */
void camera_feel(F3DSCamera *cam, const F3DSVehicleState *s, float strength, float dt);

#endif
