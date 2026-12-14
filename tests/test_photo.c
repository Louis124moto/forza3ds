#include "test.h"
#include <math.h>
#include <stdlib.h>
#include "photo.h"
#include "camera.h"
#include <string.h>

#define CHECK_NEAR(a, b, tol) CHECK(fabsf((a) - (b)) <= (tol))

static F3DSRawInput raw_idle(void) { F3DSRawInput r; memset(&r, 0, sizeof(r)); return r; }

static void camera(void)
{
	F3DSPhoto p;
	photo_begin(&p, fvec3(0, 5, 0), fvec3(0, 5, 10), 12.0f, 2, F3DS_FOV_BASE);
	CHECK_NEAR(p.yaw, 0.0f, 1e-4f);
	CHECK_NEAR(p.pitch, 0.0f, 1e-4f);
	const FVec3 t = photo_target(&p);
	CHECK_NEAR(t.z, 1.0f, 1e-4f);
	F3DSRawInput r = raw_idle();
	r.circleY = 150;
	photo_move(&p, &r, 1.0f);
	CHECK(p.eye.z > 6.0f && p.eye.z < 8.0f);      /* normal pace, 7 m/s */
	/* Y held: the pad looks instead of walking. */
	const float z = p.eye.z;
	r.held = KEY_Y;
	r.circleX = 150;
	r.circleY = 0;
	photo_move(&p, &r, 0.5f);
	CHECK(fabsf(p.yaw) > 0.1f);
	CHECK_NEAR(p.eye.z, z, 1e-4f);
	/* X held: up. */
	r = raw_idle();
	r.held = KEY_X;
	r.circleY = 150;
	const float y = p.eye.y;
	photo_move(&p, &r, 1.0f);
	CHECK(p.eye.y > y + 5.0f);
	/* Zoom stays inside the lens range. */
	r = raw_idle();
	r.held = KEY_R;
	for (int i = 0; i < 400; ++i) photo_move(&p, &r, 0.1f);
	CHECK_NEAR(p.fov, F3DS_PHOTO_FOV_MIN, 1e-4f);
	r.held = KEY_L;
	for (int i = 0; i < 400; ++i) photo_move(&p, &r, 0.1f);
	CHECK_NEAR(p.fov, F3DS_PHOTO_FOV_MAX, 1e-4f);
	/* The pitch never flips the view over. */
	r = raw_idle();
	r.cstickY = 150;
	for (int i = 0; i < 200; ++i) photo_move(&p, &r, 0.1f);
	CHECK(p.pitch <= 1.45f + 1e-4f);
	/* Reach. */
	p.eye = fvec3(5000, 900, -5000);
	photo_limit(&p, fvec3(0, 10, 0));
	CHECK(hypotf(p.eye.x, p.eye.z) <= F3DS_PHOTO_RANGE + 0.01f);
	CHECK(p.eye.y <= 260.0f);
}

static void rows(void)
{
	F3DSPhoto p;
	photo_begin(&p, fvec3(0, 0, 0), fvec3(0, 0, 1), 23.9f, 2, F3DS_FOV_BASE);
	char text[64];
	for (int row = 0; row < F3DS_PHOTO_ROW_COUNT; ++row) {
		photo_row_text(&p, row, text, sizeof(text));
		CHECK(text[0] != '?' && strlen(text) < 30);
		CHECK(strlen(photo_row_help(row)) < 34);
		for (int d = -1; d <= 1; d += 2) {
			const bool acts = photo_adjust(&p, row, d);
			CHECK(acts == (row != F3DS_PHOTO_ROW_SHOOT && row != F3DS_PHOTO_ROW_BACK));
		}
	}
	/* The hour wraps around midnight. */
	p.hour = 23.9f;
	photo_adjust(&p, F3DS_PHOTO_ROW_HOUR, 1);
	CHECK(p.hour >= 0.0f && p.hour < 24.0f);
	for (int i = 0; i < 40; ++i) photo_adjust(&p, F3DS_PHOTO_ROW_STEER, 1);
	CHECK_NEAR(p.steer, 1.0f, 1e-4f);
	for (int i = 0; i < F3DS_PHOTO_FILTER_COUNT * 2; ++i) photo_adjust(&p, F3DS_PHOTO_ROW_FILTER, 1);
	CHECK(p.filter >= 0 && p.filter < F3DS_PHOTO_FILTER_COUNT);
}

static void looks(void)
{
	float sun[3], amb[3];
	photo_filter_light(F3DS_PHOTO_FILTER_NONE, sun, amb);
	CHECK(sun[0] == 1.0f && amb[2] == 1.0f);
	photo_filter_light(F3DS_PHOTO_FILTER_WARM, sun, amb);
	CHECK(sun[0] > sun[2]);
	photo_filter_light(F3DS_PHOTO_FILTER_COOL, sun, amb);
	CHECK(sun[2] > sun[0]);
	for (int f = 0; f < F3DS_PHOTO_FILTER_COUNT; ++f) {
		photo_filter_light(f, sun, amb);
		for (int k = 0; k < 3; ++k) CHECK(sun[k] > 0.3f && sun[k] < 1.5f && amb[k] > 0.3f && amb[k] < 1.5f);
	}
	CHECK(photo_frame_bars(F3DS_PHOTO_FRAME_NONE) == 0.0f);
	CHECK(photo_frame_bars(F3DS_PHOTO_FRAME_CINEMA) > photo_frame_bars(F3DS_PHOTO_FRAME_WIDE));
}

static void bmp(void)
{
	const size_t n = (size_t)F3DS_PHOTO_SHOT_W * F3DS_PHOTO_SHOT_H * 3u;
	uint8_t *fb = malloc(n);
	for (int x = 0; x < F3DS_PHOTO_SHOT_W; ++x)
		for (int y = 0; y < F3DS_PHOTO_SHOT_H; ++y) {
			uint8_t *px = fb + ((size_t)x * F3DS_PHOTO_SHOT_H + (size_t)(F3DS_PHOTO_SHOT_H - 1 - y)) * 3u;
			px[0] = (uint8_t)x; px[1] = (uint8_t)y; px[2] = 7;
		}
	const char *path = "/tmp/f3ds_photo_test.bmp";
	FILE *f = fopen(path, "wb");
	CHECK(f && photo_write_bmp(f, fb));
	fclose(f);
	f = fopen(path, "rb");
	uint8_t head[54];
	CHECK(fread(head, 54, 1, f) == 1);
	CHECK(head[0] == 'B' && head[1] == 'M' && head[18] == (F3DS_PHOTO_SHOT_W & 255) && head[22] == F3DS_PHOTO_SHOT_H);
	CHECK(head[28] == 24);
	fseek(f, 0, SEEK_END);
	CHECK(ftell(f) == (long)(54 + n));
	/* First stored row is the bottom row of the picture (y = 239): its first pixel is x = 0. */
	fseek(f, 54, SEEK_SET);
	uint8_t px[3];
	CHECK(fread(px, 3, 1, f) == 1);
	CHECK(px[0] == 0 && px[1] == F3DS_PHOTO_SHOT_H - 1 && px[2] == 7);
	/* Last pixel: top row, rightmost column. */
	fseek(f, -3, SEEK_END);
	CHECK(fread(px, 3, 1, f) == 1);
	CHECK(px[0] == (uint8_t)(F3DS_PHOTO_SHOT_W - 1) && px[1] == 0);
	fclose(f);
	char out[128];
	CHECK(photo_next_path("/tmp/f3ds_no_such_dir", out, sizeof(out)) && strstr(out, "photo_0001.bmp"));
	remove(path);
	free(fb);
}

void test_photo(void)
{
	camera();
	rows();
	looks();
	bmp();
}
