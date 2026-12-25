/* Forza3DS - vehicle dynamics and collisions. Deterministic, hardware-free. */
#ifndef F3DS_PHYSICS_H
#define F3DS_PHYSICS_H

#include "input.h"
#include "props.h"
#include "vehicle.h"

/* The ground as the car sees it. A NULL ground is endless flat asphalt. */
typedef struct {
	const void *ctx;
	float (*height)(const void *ctx, float x, float z);
	F3DSSurface (*surface)(const void *ctx, float x, float z);
	/* Water level above a point, far below the ground when dry. May be NULL. */
	float (*water)(const void *ctx, float x, float z);
	/* How wet the ground is, 0 dry .. 1 soaked: rain takes grip away. */
	float wet;
	/* The wind over the ground, m/s in world axes (0 without). */
	float windX, windZ;
} F3DSGround;

/* Largest road wheel angle the controls ask for at a speed (m/s). Depends on
 * nothing else: it is a steering ratio, not a driving aid. */
float physics_steering_lock(const F3DSVehicleDef *def, float speed);
/* Height of the small irregularities (bumps, ruts) of a surface at a point. */
float physics_surface_relief(F3DSSurface surface, float x, float z);

/* Rest the car on the ground at (pos.x, pos.z), facing yaw. */
void physics_place(const F3DSVehicleDef *def, F3DSVehicleState *car, const F3DSGround *ground,
	FVec3 pos, float yaw);
/* Give the car (and its wheels) a speed along its own forward axis. */
void physics_set_speed(const F3DSVehicleDef *def, F3DSVehicleState *car, float speed);
/* Advance the rigid body: suspension, tires, drivetrain, flight, bodywork
 * touching the ground and water. Obstacles are handled by collision_resolve. */
void physics_step(const F3DSVehicleDef *def, F3DSVehicleState *car, const F3DSInputState *in,
	const F3DSGround *ground, float dt);

/* Push the car out of upright obstacles, at the pose it has now. The frame
 * dt is how long it spent pressed into them, which is what a rubbing
 * contact works with. Returns true on contact; the _hit variants also
 * describe the strongest contact of the pass, for the caller that has to
 * give the other car its share. */
bool collision_resolve(const F3DSVehicleDef *def, F3DSVehicleState *car,
	const F3DSCollider *colliders, int count, float dt);
bool collision_resolve_hit(const F3DSVehicleDef *def, F3DSVehicleState *car,
	const F3DSCollider *colliders, int count, float dt, F3DSHit *out);
/* Same, testing the path travelled from "from" to the current pose: a fast
 * car cannot step over an obstacle between two steps, and stops at the first
 * obstacle it meets on the way. */
bool collision_resolve_swept(const F3DSVehicleDef *def, F3DSVehicleState *car,
	const F3DSCollider *colliders, int count, FVec3 from, float dt);
/* The same against another car: the two share one impulse and each turns
 * about its own centre of mass, so the one that was hit is thrown and marked
 * like the one that drove into it. */
bool collision_resolve_pair(const F3DSVehicleDef *def, F3DSVehicleState *car,
	const F3DSCollider *colliders, int count, float dt,
	const F3DSVehicleDef *otherDef, F3DSVehicleState *other, F3DSHit *out);

/* What a blow leaves on the car that was hit rather than the one that drove:
 * the bodywork crumples and the corner nearest the contact bends. */
void collision_injure(const F3DSVehicleDef *def, F3DSVehicleState *car, const F3DSHit *hit);

/* Position of the centre of gravity in the body frame. */
FVec3 physics_centre(const F3DSVehicleDef *def, const F3DSVehicleState *car);
/* Moments of inertia about the body x (pitch), y (yaw) and z (roll) axes. */
FVec3 physics_inertia(const F3DSVehicleDef *def);

#endif
