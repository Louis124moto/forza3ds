#include "camera.h"
#include <string.h>

#define ORBIT_RATE 2.4f      /* rad/s at full C-stick deflection */
#define STOPPED_SPEED 0.6f

void camera_init(F3DSCamera *cam)
{
	memset(cam, 0, sizeof(*cam));
	cam->mode = F3DS_CAM_CHASE;
	cam->chaseDistance = 7.5f;
	cam->chaseHeight = 2.8f;
	cam->recenterSpeed = 2.5f;
	cam->wasStopped = true;
	cam->eye = fvec3(0.0f, 5.0f, -10.0f);
	cam->up = fvec3(0.0f, 1.0f, 0.0f);
	cam->fov = F3DS_FOV_BASE;
}

void camera_update(F3DSCamera *cam, const F3DSCarVisual *car, FVec3 pos, FQuat orient, float speed,
	const F3DSInputState *in, float dt)
{
	const F3DSBasis body = quat_basis(orient);
	/* A rolling or flipping car must not whirl the chase view around. */
	if (body.y.y > 0.6f)
		cam->heading = atan2f(body.z.x, body.z.z);

	if (in->toggleView)
		cam->mode = cam->mode == F3DS_CAM_CHASE ? F3DS_CAM_COCKPIT : F3DS_CAM_CHASE;
	cam->chaseDistance = clampf(cam->chaseDistance + in->camDistance * 5.0f * dt, 3.0f, 20.0f);
	cam->chaseHeight = clampf(cam->chaseHeight + in->camHeight * 2.5f * dt, 1.0f, 12.0f);

	/* C-stick orbit. Recentring starts when the stick is released while
	 * driving, or when the car sets off again after a stop; a stationary car
	 * keeps the chosen angle for inspection. */
	const bool stopped = fabsf(speed) < STOPPED_SPEED;
	const bool restarting = cam->wasStopped && !stopped;
	cam->wasStopped = stopped;
	if (fabsf(in->orbit) > 0.02f) {
		cam->orbitYaw = wrap_angle(cam->orbitYaw - in->orbit * ORBIT_RATE * dt);
		cam->recentering = !stopped;
	} else {
		if (!stopped || restarting)
			cam->recentering = true;
		if (cam->recentering) {
			cam->orbitYaw -= cam->orbitYaw * clampf(cam->recenterSpeed * dt, 0.0f, 1.0f);
			if (fabsf(cam->orbitYaw) < 0.002f) {
				cam->orbitYaw = 0.0f;
				cam->recentering = false;
			}
		}
	}

	if (cam->mode == F3DS_CAM_CHASE) {
		const float yaw = cam->heading;
		const FVec3 f = yaw_forward(yaw);
		const float a = yaw + F3DS_PI + cam->orbitYaw;
		cam->eye = fvec3(pos.x + sinf(a) * cam->chaseDistance, pos.y + cam->chaseHeight,
			pos.z + cosf(a) * cam->chaseDistance);
		const float ahead = 2.5f * cosf(cam->orbitYaw);
		cam->target = fvec3(pos.x + f.x * ahead, pos.y + 0.9f, pos.z + f.z * ahead);
		cam->up = fvec3(0.0f, 1.0f, 0.0f);
	} else {
		/* Cockpit: fixed at the driver's eyes, moving with the body. */
		const FVec3 seat = fvec3(car->seatX, car->eyeY, car->eyeZ);
		cam->eye = fvec3_add(pos, basis_to_world(&body, seat));
		cam->target = fvec3_add(pos, basis_to_world(&body,
			fvec3_add(seat, fvec3(0.0f, -1.1f, 10.0f))));
		cam->up = body.y;
	}
}

/* A wandering value in -1..1: no two shakes repeat soon. */
static float wander(float t, float seed)
{
	return 0.5f * sinf(t * 31.3f + seed) + 0.3f * sinf(t * 53.7f + seed * 2.1f + 1.3f) +
		0.2f * sinf(t * 89.1f + seed * 0.7f + 4.1f);
}

void camera_feel(F3DSCamera *cam, const F3DSVehicleState *s, float strength, float dt)
{
	const float fx = clampf(strength, 0.0f, 1.0f);
	if (!(dt > 0.0f) || !s) {
		cam->fov = F3DS_FOV_BASE;
		return;
	}
	if (fx <= 0.0f) {
		cam->fov = F3DS_FOV_BASE;
		cam->kick = cam->rough = 0.0f;
		cam->wasAirborne = s->airborne;
		return;
	}
	cam->clock += dt;
	const float speed = fabsf(s->speed);
	const float fast = clampf(speed / 60.0f, 0.0f, 1.2f);

	/* The world rushes: the field of view opens with speed. */
	const float wide = fast * fast * (3.0f - 2.0f * fminf(fast, 1.0f));
	cam->fov = approachf(cam->fov, F3DS_FOV_BASE + fx * 0.22f * fminf(wide, 1.0f), 1.5f * dt);

	/* Ground roughness under the wheels, felt more the faster the car goes. */
	float bumps = 0.0f;
	int touching = 0;
	for (int i = 0; i < F3DS_WHEELS; ++i)
		if (s->wheelContact[i]) {
			bumps += surface_info((F3DSSurface)s->wheelSurface[i])->roughness;
			++touching;
		}
	bumps = touching ? bumps / (float)touching : 0.0f;
	const float rough = (bumps * 0.9f * clampf(speed / 20.0f, 0.0f, 1.5f) + 0.0035f * fast * fast) * fx;
	cam->rough = approachf(cam->rough, rough, 6.0f * dt);

	/* Landings and collisions leave a kick that dies away. */
	if (cam->wasAirborne && !s->airborne)
		cam->kick = fmaxf(cam->kick, clampf(0.08f + 0.18f * s->airTime, 0.0f, 0.45f) * fx);
	cam->wasAirborne = s->airborne;
	if (s->impact > 1.0f && s->impact != cam->lastImpact)
		cam->kick = fmaxf(cam->kick, clampf(s->impact * 0.035f, 0.0f, 0.5f) * fx);
	cam->lastImpact = s->impact;
	cam->kick *= expf(-5.5f * dt);

	/* Sideways push, smoothed: used for the look into the bend. */
	cam->lean = approachf(cam->lean, clampf(s->accelLat / 12.0f, -1.0f, 1.0f), 4.0f * dt);

	const bool cockpit = cam->mode == F3DS_CAM_COCKPIT;
	const FVec3 look = fvec3_normalize(fvec3_sub(cam->target, cam->eye));
	FVec3 right = fvec3_cross(look, cam->up);
	right = fvec3_normalize(right);
	const FVec3 up = fvec3_cross(right, look);
	const float amp = (cam->rough + cam->kick) * (cockpit ? 0.7f : 1.0f);
	const float sx = wander(cam->clock, 0.0f) * amp, sy = wander(cam->clock, 2.7f) * amp -
		cam->kick * 0.5f;
	cam->eye = fvec3_add(cam->eye, fvec3_add(fvec3_scale(right, sx), fvec3_scale(up, sy)));
	const float roll = wander(cam->clock, 5.1f) * amp * 0.5f;
	cam->up = fvec3_normalize(fvec3_add(cam->up, fvec3_scale(right, roll)));

	if (cockpit) {
		/* The head is thrown by braking, acceleration and bends. */
		const float back = clampf(s->accelLong * 0.0028f, -0.10f, 0.10f);
		const float side = clampf(s->accelLat * 0.0035f, -0.12f, 0.12f);
		const F3DSBasis body = quat_basis(s->orient);
		cam->eye = fvec3_add(cam->eye, fvec3_add(fvec3_scale(body.z, -back), fvec3_scale(body.x, -side)));
		/* The eyes look into the bend. */
		const float into = clampf(s->yawRate * 1.1f, -2.5f, 2.5f) * fx;
		cam->target = fvec3_add(cam->target, fvec3_scale(body.x, into));
	} else {
		/* Chase view: the camera drops back with speed and looks into bends. */
		const FVec3 behind = fvec3_normalize(fvec3(look.x, 0.0f, look.z));
		cam->eye = fvec3_sub(cam->eye, fvec3_scale(behind, fx * 1.6f * wide));
		const float into = clampf(s->yawRate * 1.4f, -3.0f, 3.0f) * fx;
		cam->target = fvec3_sub(cam->target, fvec3_scale(right, into));
	}
}
