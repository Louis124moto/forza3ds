#include "test.h"
#include <math.h>
#include <string.h>
#include "camera.h"
#include "core.h"

static void fixed_step(void)
{
	F3DSLoopState s;
	core_loop_init(&s, 1.0f / 60.0f, 6.0f / 60.0f);
	CHECK(core_loop_advance(&s, 1.0f / 120.0f) == 0);
	CHECK(fabsf(core_loop_alpha(&s) - 0.5f) < 0.01f);
	CHECK(core_loop_advance(&s, 1.0f / 120.0f) == 1);
	CHECK(core_loop_advance(&s, 1.0f) == 6); /* catch-up is capped */
	CHECK(s.accumulator < s.dt);
	CHECK(core_loop_advance(&s, -1.0f) == 0);
	CHECK(core_loop_advance(&s, NAN) == 0);
	/* 30 FPS on the real 59.83 Hz display: two steps every frame, no judder. */
	core_loop_init(&s, 1.0f / 60.0f, 6.0f / 60.0f);
	int steps = 0, irregular = 0;
	for (int i = 0; i < 300; ++i) {
		const int n = core_loop_advance(&s, 2.0f / 59.834f);
		steps += n;
		irregular += n != 2;
	}
	CHECKF(irregular < 6 && steps >= 600 && steps <= 606, "irregular=%d steps=%d", irregular, steps);
}

static F3DSRawInput raw_none(void)
{
	F3DSRawInput r;
	memset(&r, 0, sizeof(r));
	return r;
}

static void look_back_input(void)
{
	F3DSInputConfig cfg;
	input_config_defaults(&cfg);
	F3DSRawInput raw = raw_none();
	F3DSInputState in;
	raw.cstickY = -150;
	input_map(&in, &cfg, &raw);
	CHECK(in.lookBack == 1);
	raw.cstickY = 150;
	input_map(&in, &cfg, &raw);
	CHECK(in.lookBack == 0);
	raw.cstickY = -40;
	input_map(&in, &cfg, &raw);
	CHECK(in.lookBack == 0);
}

static void input_mapping(void)
{
	F3DSInputConfig cfg;
	input_config_defaults(&cfg);
	CHECK(input_config_valid(&cfg));
	F3DSInputState in;
	F3DSRawInput raw = raw_none();
	raw.circleX = (int)(150 * cfg.deadzone) - 1;
	input_map(&in, &cfg, &raw);
	CHECK(in.steer == 0.0f);
	float previous = 0.0f;
	for (int x = 20; x <= 150; x += 10) {
		raw.circleX = x;
		input_map(&in, &cfg, &raw);
		CHECK(in.steer > previous && in.steer <= 1.0f);
		const float right = in.steer;
		raw.circleX = -x;
		input_map(&in, &cfg, &raw);
		CHECK(fabsf(in.steer + right) < 1e-6f);
		previous = right;
	}
	raw.circleX = 75;
	cfg.steerSensitivity = 0.5f;
	input_map(&in, &cfg, &raw);
	const float low = in.steer;
	cfg.steerSensitivity = 2.0f;
	input_map(&in, &cfg, &raw);
	CHECK(in.steer > low * 3.0f);

	/* Rebinding swaps instead of duplicating. */
	input_config_defaults(&cfg);
	input_rebind(&cfg, F3DS_ACT_THROTTLE, KEY_B);
	CHECK(cfg.keys[F3DS_ACT_THROTTLE] == KEY_B && cfg.keys[F3DS_ACT_BRAKE] == KEY_A);
	CHECK(input_config_valid(&cfg));
	input_rebind(&cfg, F3DS_ACT_THROTTLE, KEY_START); /* reserved */
	CHECK(cfg.keys[F3DS_ACT_THROTTLE] == KEY_B);
	input_rebind(&cfg, F3DS_ACT_HANDBRAKE, KEY_ZR);
	raw = raw_none();
	raw.held = KEY_ZR | KEY_B;
	input_map(&in, &cfg, &raw);
	CHECK(in.handbrake && in.throttle == 1.0f && in.brake == 0.0f);
}

static void camera(void)
{
	F3DSCamera cam;
	camera_init(&cam);
	const F3DSCarVisual *car = catalog_visual(0);
	F3DSInputState in;
	memset(&in, 0, sizeof(in));
	const FVec3 pos = fvec3(10.0f, 0.0f, 20.0f);
	camera_update(&cam, car, pos, quat_yaw(0.0f), 0.0f, &in, 0.016f);
	CHECK(fabsf(cam.eye.x - 10.0f) < 1e-3f && cam.eye.z < 20.0f - 7.0f);
	CHECK(fabsf(cam.eye.y - cam.chaseHeight) < 1e-3f);

	/* Orbit while stopped is kept: the player can look around the car. */
	in.orbit = 1.0f;
	for (int i = 0; i < 30; ++i) camera_update(&cam, car, pos, quat_yaw(0.0f), 0.0f, &in, 0.016f);
	const float angle = cam.orbitYaw;
	CHECK(fabsf(angle) > 0.8f);
	CHECKF(cam.eye.x > pos.x + 1.0f || cam.eye.x < pos.x - 1.0f, "eye.x=%f", cam.eye.x);
	CHECK(fabsf(cam.eye.y - cam.chaseHeight) < 1e-3f); /* horizontal only */
	in.orbit = 0.0f;
	for (int i = 0; i < 120; ++i) camera_update(&cam, car, pos, quat_yaw(0.0f), 0.0f, &in, 0.016f);
	CHECK(fabsf(cam.orbitYaw - angle) < 1e-5f);
	/* Setting off recentres. */
	for (int i = 0; i < 200; ++i) camera_update(&cam, car, pos, quat_yaw(0.0f), 5.0f, &in, 0.016f);
	CHECK(fabsf(cam.orbitYaw) < 0.01f);
	/* Releasing the stick while driving recentres. */
	in.orbit = -1.0f;
	for (int i = 0; i < 30; ++i) camera_update(&cam, car, pos, quat_yaw(0.0f), 20.0f, &in, 0.016f);
	CHECK(fabsf(cam.orbitYaw) > 0.8f);
	in.orbit = 0.0f;
	for (int i = 0; i < 200; ++i) camera_update(&cam, car, pos, quat_yaw(0.0f), 20.0f, &in, 0.016f);
	CHECK(fabsf(cam.orbitYaw) < 0.01f);
	/* A full turn stays wrapped. */
	in.orbit = 1.0f;
	for (int i = 0; i < 1000; ++i) camera_update(&cam, car, pos, quat_yaw(0.0f), 0.0f, &in, 0.016f);
	CHECK(fabsf(cam.orbitYaw) <= F3DS_PI + 1e-4f);

	/* Distance and height are adjustable and bounded. */
	memset(&in, 0, sizeof(in));
	in.camDistance = 1;
	in.camHeight = -1;
	for (int i = 0; i < 1000; ++i) camera_update(&cam, car, pos, quat_yaw(0.0f), 0.0f, &in, 0.016f);
	CHECK(cam.chaseDistance == 20.0f && cam.chaseHeight == 1.0f);

	/* Cockpit: right-hand drive eye, independent of the orbit settings. */
	memset(&in, 0, sizeof(in));
	in.toggleView = 1;
	camera_update(&cam, car, pos, quat_yaw(0.0f), 0.0f, &in, 0.016f);
	CHECK(cam.mode == F3DS_CAM_COCKPIT);
	CHECK(fabsf(cam.eye.x - (pos.x + car->seatX)) < 1e-4f);
	CHECK(fabsf(cam.eye.y - car->eyeY) < 1e-4f);
	CHECK(fabsf(cam.eye.z - (pos.z + car->eyeZ)) < 1e-4f);
	CHECK(cam.target.z > cam.eye.z);
}

static void camera_views(void)
{
	F3DSCamera cam;
	camera_init(&cam);
	F3DSInputState in;
	memset(&in, 0, sizeof(in));
	const FVec3 pos = fvec3(0.0f, 0.0f, 0.0f);
	/* One button cycles all four views and comes back to the chase. */
	const F3DSCameraMode order[4] = { F3DS_CAM_COCKPIT, F3DS_CAM_HOOD, F3DS_CAM_BUMPER, F3DS_CAM_CHASE };
	for (int i = 0; i < 4; ++i) {
		in.toggleView = 1;
		camera_update(&cam, catalog_visual(0), pos, quat_yaw(0.0f), 0.0f, &in, 0.016f);
		CHECK(cam.mode == order[i]);
		CHECK(camera_close_view(&cam) == (order[i] != F3DS_CAM_CHASE));
	}
	/* Every car: the bonnet is ahead of the driver, the bumper ahead of the bonnet and lower. */
	for (int id = 0; id < F3DS_CAR_COUNT; ++id) {
		const F3DSCarVisual *car = catalog_visual(id);
		F3DSCamera c;
		camera_init(&c);
		memset(&in, 0, sizeof(in));
		c.mode = F3DS_CAM_COCKPIT;
		camera_update(&c, car, pos, quat_yaw(0.0f), 0.0f, &in, 0.016f);
		const FVec3 s = c.eye;
		c.mode = F3DS_CAM_HOOD;
		camera_update(&c, car, pos, quat_yaw(0.0f), 0.0f, &in, 0.016f);
		const FVec3 h = c.eye;
		CHECKF(h.z > s.z && c.target.z > h.z, "car %d: bonnet %f seat %f", id, h.z, s.z);
		c.mode = F3DS_CAM_BUMPER;
		camera_update(&c, car, pos, quat_yaw(0.0f), 0.0f, &in, 0.016f);
		CHECKF(c.eye.z > h.z && c.eye.y < h.y, "car %d: bumper %f,%f bonnet %f,%f", id, c.eye.z, c.eye.y, h.z, h.y);
		CHECK(camera_base_fov(F3DS_CAM_BUMPER) > camera_base_fov(F3DS_CAM_HOOD) &&
			camera_base_fov(F3DS_CAM_HOOD) > camera_base_fov(F3DS_CAM_CHASE));
	}
	/* Looking behind: the view turns to the tail and comes back. */
	for (int mode = 0; mode < F3DS_CAM_MODES; ++mode) {
		F3DSCamera c;
		camera_init(&c);
		c.mode = (F3DSCameraMode)mode;
		memset(&in, 0, sizeof(in));
		in.lookBack = 1;
		for (int i = 0; i < 30; ++i)
			camera_update(&c, catalog_visual(0), pos, quat_yaw(0.0f), 20.0f, &in, 0.016f);
		CHECKF(c.target.z < c.eye.z - 1.0f, "mode %d looks ahead (%f %f)", mode, c.target.z, c.eye.z);
		in.lookBack = 0;
		for (int i = 0; i < 30; ++i)
			camera_update(&c, catalog_visual(0), pos, quat_yaw(0.0f), 20.0f, &in, 0.016f);
		CHECKF(c.target.z > c.eye.z - 4.0f || mode == F3DS_CAM_CHASE, "mode %d stays behind", mode);
		CHECK(c.lookBack == 0.0f);
	}
	/* The chase view leans towards the direction of travel in a slide, with a delay,
	 * and does not follow a car that goes backwards. */
	F3DSCamera c;
	camera_init(&c);
	memset(&in, 0, sizeof(in));
	camera_motion(&c, 0.0f, 20.0f);
	camera_update(&c, catalog_visual(0), pos, quat_yaw(0.0f), 20.0f, &in, 0.016f);
	CHECK(fabsf(c.heading) < 1e-4f);
	camera_motion(&c, 20.0f * sinf(0.6f), 20.0f * cosf(0.6f));
	camera_update(&c, catalog_visual(0), pos, quat_yaw(0.0f), 20.0f, &in, 0.016f);
	CHECK(c.heading > 0.0f && c.heading < 0.2f); /* delayed */
	for (int i = 0; i < 120; ++i)
		camera_update(&c, catalog_visual(0), pos, quat_yaw(0.0f), 20.0f, &in, 0.016f);
	CHECKF(fabsf(c.heading - 0.27f) < 0.03f, "heading %f", c.heading);
	camera_motion(&c, 0.0f, -20.0f);
	for (int i = 0; i < 200; ++i)
		camera_update(&c, catalog_visual(0), pos, quat_yaw(0.0f), 20.0f, &in, 0.016f);
	CHECK(fabsf(c.heading) < 0.02f);
	/* A paused preview (no time) snaps to where the car points. */
	camera_motion(&c, 20.0f * sinf(0.6f), 20.0f * cosf(0.6f));
	camera_update(&c, catalog_visual(0), pos, quat_yaw(1.0f), 20.0f, &in, 0.0f);
	CHECK(fabsf(c.heading - (1.0f + 0.45f * clampf(wrap_angle(0.6f - 1.0f), -0.9f, 0.9f))) < 1e-4f);
}

static void camera_race_shots(void)
{
	F3DSCamera cam;
	camera_init(&cam);
	F3DSInputState in;
	memset(&in, 0, sizeof(in));
	const FVec3 pos = fvec3(5.0f, 0.0f, 5.0f);
	const F3DSCarVisual *car = catalog_visual(0);
	camera_update(&cam, car, pos, quat_yaw(0.0f), 0.0f, &in, 0.016f);
	const FVec3 driver = cam.eye;
	/* The start camera begins round the nose and ends behind the car. */
	camera_cinematic(&cam, F3DS_CINE_START, pos, 0.0f, 0.0f, 3.7f, 0.016f);
	for (int i = 0; i < 60; ++i) {
		camera_update(&cam, car, pos, quat_yaw(0.0f), 0.0f, &in, 0.016f);
		camera_cinematic(&cam, F3DS_CINE_START, pos, 0.0f, 0.0f, 3.7f, 0.016f);
	}
	CHECKF(cam.cineBlend > 0.99f && cam.eye.z > pos.z + 2.0f, "start shot eye z %f", cam.eye.z);
	CHECK(!camera_close_view(&cam) || cam.mode == F3DS_CAM_CHASE);
	for (int i = 0; i < 60; ++i) {
		camera_update(&cam, car, pos, quat_yaw(0.0f), 0.0f, &in, 0.016f);
		camera_cinematic(&cam, F3DS_CINE_START, pos, 0.0f, 3.7f, 3.7f, 0.016f);
	}
	CHECK(cam.eye.z < pos.z - 4.0f);
	/* Then it hands the view back to the driver. */
	for (int i = 0; i < 200; ++i) {
		camera_update(&cam, car, pos, quat_yaw(0.0f), 0.0f, &in, 0.016f);
		camera_cinematic(&cam, F3DS_CINE_NONE, pos, 0.0f, 0.0f, 3.7f, 0.016f);
	}
	CHECK(cam.cineBlend == 0.0f && fvec3_len(fvec3_sub(cam.eye, driver)) < 0.05f);
	CHECK(fabsf(camera_view_fov(&cam) - cam.fov) < 1e-6f);
	/* The finish camera waits ahead on the verge and stays put while the car moves on. */
	for (int i = 0; i < 60; ++i) {
		camera_update(&cam, car, pos, quat_yaw(0.0f), 0.0f, &in, 0.016f);
		camera_cinematic(&cam, F3DS_CINE_FINISH, pos, 0.0f, 0.5f, 3.7f, 0.016f);
	}
	const FVec3 placed = cam.eye;
	CHECK(placed.z > pos.z + 10.0f && camera_view_fov(&cam) < cam.fov);
	const FVec3 later = fvec3(5.0f, 0.0f, 12.0f);
	camera_update(&cam, car, later, quat_yaw(0.0f), 20.0f, &in, 0.016f);
	camera_cinematic(&cam, F3DS_CINE_FINISH, later, 0.0f, 1.5f, 3.7f, 0.016f);
	CHECK(fvec3_len(fvec3_sub(cam.eye, placed)) < 0.5f);
	/* No time: the shot is where it should be at once. */
	camera_cinematic(&cam, F3DS_CINE_NONE, later, 0.0f, 0.0f, 3.7f, 0.0f);
	CHECK(cam.cineBlend == 0.0f);
}

void test_core_input_camera(void)
{
	look_back_input();
	camera_views();
	camera_race_shots();
	fixed_step();
	input_mapping();
	camera();
}
