#include "camera.h"
#include <string.h>

#define ORBIT_RATE 2.4f      /* rad/s at full C-stick deflection */
#define STOPPED_SPEED 0.6f

static FVec3 fvec3_lerp(FVec3 a, FVec3 b, float k)
{
	return fvec3(lerpf(a.x, b.x, k), lerpf(a.y, b.y, k), lerpf(a.z, b.z, k));
}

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
	cam->fovScale = cam->shakeScale = 1.0f;
	cam->cineKind = F3DS_CINE_NONE;
}

float camera_base_fov(F3DSCameraMode mode)
{
	static const float deg[F3DS_CAM_MODES] = { 60.0f, 60.0f, 66.0f, 70.0f };
	if ((unsigned)mode >= F3DS_CAM_MODES)
		mode = F3DS_CAM_CHASE;
	return deg[mode] * F3DS_PI / 180.0f;
}

bool camera_close_view(const F3DSCamera *cam)
{
	return cam->mode != F3DS_CAM_CHASE && cam->cineBlend < 0.5f;
}

float camera_view_fov(const F3DSCamera *cam)
{
	/* A finish camera is a long lens: it brings the car closer. */
	return cam->fov * (1.0f - 0.30f * cam->cineBlend * (cam->cineKind == F3DS_CINE_FINISH ? 1.0f : 0.0f));
}

void camera_motion(F3DSCamera *cam, float vx, float vz)
{
	cam->velSpeed = sqrtf(vx * vx + vz * vz);
	if (cam->velSpeed > 0.1f)
		cam->velYaw = atan2f(vx, vz);
}

void camera_update(F3DSCamera *cam, const F3DSCarVisual *car, FVec3 pos, FQuat orient, float speed,
	const F3DSInputState *in, float dt)
{
	const F3DSBasis body = quat_basis(orient);
	/* A rolling or flipping car must not whirl the chase view around. The view
	 * leans towards the direction of travel when the car slides, so a drift is
	 * seen from the side, and it follows with a little delay. */
	if (body.y.y > 0.6f) {
		const float bodyYaw = atan2f(body.z.x, body.z.z);
		float want = bodyYaw;
		const FVec3 fwd = yaw_forward(bodyYaw);
		const float along = fwd.x * sinf(cam->velYaw) + fwd.z * cosf(cam->velYaw);
		if (cam->velSpeed > 4.0f && along > 0.0f) {
			const float slide = clampf(wrap_angle(cam->velYaw - bodyYaw), -0.9f, 0.9f);
			want = bodyYaw + 0.45f * slide * clampf((cam->velSpeed - 4.0f) / 8.0f, 0.0f, 1.0f);
		}
		if (!cam->headingReady || !(dt > 0.0f)) {
			cam->heading = want;
			cam->headingReady = true;
		} else {
			cam->heading = wrap_angle(cam->heading + wrap_angle(want - cam->heading) *
				(1.0f - expf(-9.0f * dt)));
		}
	}

	if (in->toggleView)
		cam->mode = (F3DSCameraMode)(((int)cam->mode + 1) % F3DS_CAM_MODES);
	if ((unsigned)cam->mode >= F3DS_CAM_MODES)
		cam->mode = F3DS_CAM_CHASE;
	/* Looking behind: the view turns quickly and comes back as quickly. */
	cam->lookBack = in->lookBack ? fminf(cam->lookBack + 7.0f * dt, 1.0f) : fmaxf(cam->lookBack - 7.0f * dt, 0.0f);
	if (!(dt > 0.0f))
		cam->lookBack = in->lookBack ? 1.0f : 0.0f;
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
		/* Eyes on the car: the driver's seat, the bonnet or the bumper. */
		FVec3 seat, ahead;
		if (cam->mode == F3DS_CAM_HOOD) {
			seat = fvec3(0.0f, car->beltY + 0.42f, car->cabinFront + 0.15f);
			ahead = fvec3(0.0f, -1.0f, 10.0f);
		} else if (cam->mode == F3DS_CAM_BUMPER) {
			seat = fvec3(0.0f, car->floorY + 0.42f, car->halfLength - 0.05f);
			ahead = fvec3(0.0f, -0.25f, 12.0f);
		} else {
			seat = fvec3(car->seatX, car->eyeY, car->eyeZ);
			ahead = fvec3(0.0f, -1.1f, 10.0f);
		}
		cam->eye = fvec3_add(pos, basis_to_world(&body, seat));
		cam->target = fvec3_add(pos, basis_to_world(&body, fvec3_add(seat, ahead)));
		cam->up = body.y;
	}
	if (cam->lookBack > 0.0f) {
		/* A look behind is taken from the roof, or from the tail for the bumper view. */
		FVec3 seat = fvec3(0.0f, car->roofY + 0.2f, car->roofRear);
		if (cam->mode == F3DS_CAM_BUMPER)
			seat = fvec3(0.0f, car->floorY + 0.55f, -car->halfLength + 0.05f);
		else if (cam->mode == F3DS_CAM_COCKPIT)
			seat = fvec3(car->seatX, car->eyeY, car->eyeZ);
		const FVec3 eye = fvec3_add(pos, basis_to_world(&body, seat));
		const FVec3 back = fvec3_add(pos, basis_to_world(&body, fvec3_add(seat, fvec3(0.0f, -0.9f, -12.0f))));
		const float k = smoothstepf(cam->lookBack);
		cam->eye = fvec3_lerp(cam->eye, eye, k);
		cam->target = fvec3_lerp(cam->target, back, k);
		cam->up = fvec3_normalize(fvec3_lerp(cam->up, body.y, k));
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
	const float baseFov = camera_base_fov(cam->mode);
	if (!(dt > 0.0f) || !s) {
		cam->fov = baseFov;
		return;
	}
	if (fx <= 0.0f) {
		cam->fov = baseFov;
		cam->kick = cam->rough = 0.0f;
		cam->wasAirborne = s->airborne;
		return;
	}
	cam->clock += dt;
	const float speed = fabsf(s->speed);
	const float fast = clampf(speed / 60.0f, 0.0f, 1.2f);

	/* The world rushes: the field of view opens with speed. */
	const float wide = fast * fast * (3.0f - 2.0f * fminf(fast, 1.0f));
	/* A real lens does not zoom: the sense of speed is a few degrees of peripheral stretch. */
	cam->fov = approachf(cam->fov, baseFov + fx * 0.10f * cam->fovScale * fminf(wide, 1.0f), 0.8f * dt);

	/* Ground roughness under the wheels, felt more the faster the car goes. */
	float bumps = 0.0f;
	int touching = 0;
	for (int i = 0; i < F3DS_WHEELS; ++i)
		if (s->wheelContact[i]) {
			bumps += surface_info((F3DSSurface)s->wheelSurface[i])->roughness;
			++touching;
		}
	bumps = touching ? bumps / (float)touching : 0.0f;
	const float rough = (bumps * 0.55f * clampf(speed / 20.0f, 0.0f, 1.5f) + 0.0024f * cam->shakeScale * fast * fast) * fx;
	cam->rough = approachf(cam->rough, rough, 6.0f * dt);

	/* Landings and collisions leave a kick that dies away. */
	if (cam->wasAirborne && !s->airborne)
		cam->kick = fmaxf(cam->kick, clampf(0.05f + 0.12f * s->airTime, 0.0f, 0.30f) * fx);
	cam->wasAirborne = s->airborne;
	if (s->impact > 1.0f && s->impact != cam->lastImpact)
		cam->kick = fmaxf(cam->kick, clampf(s->impact * 0.025f, 0.0f, 0.35f) * fx);
	cam->lastImpact = s->impact;
	cam->kick *= expf(-5.5f * dt);

	/* Sideways push, smoothed: used for the look into the bend. */
	cam->lean = approachf(cam->lean, clampf(s->accelLat / 12.0f, -1.0f, 1.0f), 4.0f * dt);

	const bool cockpit = cam->mode != F3DS_CAM_CHASE;
	/* The bonnet and bumper ride the body: less of the head's movement there. */
	const float headK = cam->mode == F3DS_CAM_COCKPIT ? 1.0f : 0.55f;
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
		const float back = clampf(s->accelLong * 0.0028f, -0.10f, 0.10f) * headK;
		const float side = clampf(s->accelLat * 0.0035f, -0.12f, 0.12f) * headK;
		const F3DSBasis body = quat_basis(s->orient);
		cam->eye = fvec3_add(cam->eye, fvec3_add(fvec3_scale(body.z, -back), fvec3_scale(body.x, -side)));
		/* The eyes look into the bend. */
		const float into = clampf(s->yawRate * 0.6f, -1.2f, 1.2f) * fx;
		cam->target = fvec3_add(cam->target, fvec3_scale(body.x, into));
	} else {
		/* Chase view: the camera drops back with speed and looks into bends. */
		const FVec3 behind = fvec3_normalize(fvec3(look.x, 0.0f, look.z));
		cam->eye = fvec3_sub(cam->eye, fvec3_scale(behind, fx * 0.5f * wide));
		const float into = clampf(s->yawRate * 0.7f, -1.4f, 1.4f) * fx;
		cam->target = fvec3_sub(cam->target, fvec3_scale(right, into));
	}
}

void camera_cinematic(F3DSCamera *cam, F3DSCineKind kind, FVec3 pos, float yaw, float t,
	float length, float dt)
{
	if (kind != F3DS_CINE_NONE && kind != cam->cineKind) {
		cam->cineKind = kind;
		cam->cineFixed = false;
	}
	const float want = kind == F3DS_CINE_NONE ? 0.0f : 1.0f;
	const float rate = kind == F3DS_CINE_NONE ? 1.6f : 3.0f;
	if (dt > 0.0f)
		cam->cineBlend = approachf(cam->cineBlend, want, rate * dt);
	else
		cam->cineBlend = want;
	if (cam->cineBlend <= 0.0f) {
		cam->cineKind = F3DS_CINE_NONE;
		return;
	}
	const FVec3 look = fvec3_add(pos, fvec3(0.0f, 0.6f, 0.0f));
	FVec3 eye;
	if (cam->cineKind == F3DS_CINE_START) {
		/* Round the nose and along the side to the back of the car. */
		const float p = smoothstepf(clampf(t / fmaxf(length, 0.1f), 0.0f, 1.0f));
		const float a = yaw + F3DS_PI * (0.25f + 0.75f * p);
		const float dist = lerpf(5.2f, cam->chaseDistance, p);
		eye = fvec3(pos.x + sinf(a) * dist, pos.y + lerpf(0.7f, cam->chaseHeight, p), pos.z + cosf(a) * dist);
	} else {
		/* A camera on the verge ahead, which stays where the car crossed the line. */
		if (!cam->cineFixed) {
			const FVec3 f = yaw_forward(yaw);
			cam->cineEye = fvec3(pos.x + f.x * 16.0f + f.z * 5.5f, pos.y + 1.2f, pos.z + f.z * 16.0f - f.x * 5.5f);
			cam->cineFixed = true;
		}
		eye = cam->cineEye;
	}
	const float k = smoothstepf(cam->cineBlend);
	cam->eye = fvec3_lerp(cam->eye, eye, k);
	cam->target = fvec3_lerp(cam->target, look, k);
	cam->up = fvec3_normalize(fvec3_lerp(cam->up, fvec3(0.0f, 1.0f, 0.0f), k));
}
