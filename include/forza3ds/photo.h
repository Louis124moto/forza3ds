/* Forza3DS - photo mode: a free camera, the look of the picture, the pose of
 * the car, and the file the picture is saved to. Hardware independent. */
#ifndef F3DS_PHOTO_H
#define F3DS_PHOTO_H

#include <stdio.h>
#include "common.h"
#include "input.h"

enum { F3DS_PHOTO_WEATHER_NOW = 0, F3DS_PHOTO_WEATHER_SUN, F3DS_PHOTO_WEATHER_RAIN, F3DS_PHOTO_WEATHER_FOG,
	F3DS_PHOTO_WEATHER_COUNT };
enum { F3DS_PHOTO_FILTER_NONE = 0, F3DS_PHOTO_FILTER_WARM, F3DS_PHOTO_FILTER_COOL, F3DS_PHOTO_FILTER_DRAMA,
	F3DS_PHOTO_FILTER_SOFT, F3DS_PHOTO_FILTER_VINTAGE, F3DS_PHOTO_FILTER_NIGHT, F3DS_PHOTO_FILTER_COUNT };
enum { F3DS_PHOTO_FRAME_NONE = 0, F3DS_PHOTO_FRAME_WIDE, F3DS_PHOTO_FRAME_CINEMA, F3DS_PHOTO_FRAME_COUNT };
enum { F3DS_PHOTO_SPEED_SLOW = 0, F3DS_PHOTO_SPEED_NORMAL, F3DS_PHOTO_SPEED_FAST, F3DS_PHOTO_SPEED_COUNT };

/* The rows of the panel on the lower screen. */
enum {
	F3DS_PHOTO_ROW_SHOOT = 0, F3DS_PHOTO_ROW_HOUR, F3DS_PHOTO_ROW_WEATHER, F3DS_PHOTO_ROW_HAZE,
	F3DS_PHOTO_ROW_FILTER, F3DS_PHOTO_ROW_FRAME, F3DS_PHOTO_ROW_STEER,
	F3DS_PHOTO_ROW_BRAKE, F3DS_PHOTO_ROW_SPEED, F3DS_PHOTO_ROW_BACK, F3DS_PHOTO_ROW_COUNT
};

#define F3DS_PHOTO_FOV_MIN (18.0f * F3DS_PI / 180.0f)
#define F3DS_PHOTO_FOV_MAX (95.0f * F3DS_PI / 180.0f)
#define F3DS_PHOTO_RANGE 400.0f   /* how far the camera may go from the car, m */
#define F3DS_PHOTO_SHOT_W 400
#define F3DS_PHOTO_SHOT_H 240

typedef struct {
	FVec3 eye;
	float yaw, pitch;           /* the way it looks; yaw 0 looks along +z, as the cars do */
	float fov;                  /* vertical, rad */
	int speed;                  /* F3DS_PHOTO_SPEED_* */
	float hour;
	int weather, haze, filter, frame;
	float steer;                /* -1..1 of the full lock */
	int brake;                  /* brake lights lit */
	int shots;                  /* pictures taken since the mode opened */
} F3DSPhoto;

/* Starts at a camera pose, with the time and haze the game had. */
void photo_begin(F3DSPhoto *p, FVec3 eye, FVec3 target, float hour, int haze, float fov);
FVec3 photo_target(const F3DSPhoto *p);
/* Moves the camera. The circle pad walks; with Y held it looks around, with X
 * held it climbs and descends; the C-stick always looks; L and R zoom. */
void photo_move(F3DSPhoto *p, const F3DSRawInput *raw, float dt);
/* Keeps the camera within reach of "centre". */
void photo_limit(F3DSPhoto *p, FVec3 centre);

void photo_row_text(const F3DSPhoto *p, int row, char *out, int size);
/* Changes a row by dir (-1, +1). Returns false for rows that are actions. */
bool photo_adjust(F3DSPhoto *p, int row, int dir);
const char *photo_row_help(int row);

/* The light of a filter: multipliers of the sun and of the ambient light. */
void photo_filter_light(int filter, float sun[3], float ambient[3]);
/* Share of the picture height that a frame hides at the top and at the bottom. */
float photo_frame_bars(int frame);

/* The first photo_NNNN.bmp not yet in "dir". */
bool photo_next_path(const char *dir, char *out, int size);
/* Writes a picture read from the top screen, laid out as the console keeps
 * it: 240 pixels per column, 400 columns, bottom to top, blue first. */
bool photo_write_bmp(FILE *f, const uint8_t *framebuffer);

#endif
