/* Forza3DS - controls, camera, display and audio settings (saved
 * automatically; never part of the progression save). */
#ifndef F3DS_SETTINGS_H
#define F3DS_SETTINGS_H

#include "input.h"

enum { F3DS_SIM_PERFORMANCE = 0, F3DS_SIM_PRECISE = 1 };
enum { F3DS_DRAW_NEAR = 0, F3DS_DRAW_MEDIUM, F3DS_DRAW_FAR, F3DS_DRAW_COUNT };
/* Time of day: a running cycle or a fixed hour. */
enum { F3DS_TIME_CYCLE = 0, F3DS_TIME_MORNING, F3DS_TIME_NOON, F3DS_TIME_EVENING, F3DS_TIME_NIGHT,
	F3DS_TIME_COUNT };

#define F3DS_SEED_MAX 9999
#define F3DS_DAY_SECONDS 720.0f  /* length of a full day in the cycle */

typedef struct {
	F3DSInputConfig input;
	float chaseDistance, chaseHeight, recenterSpeed;
	int32_t cameraMode;
	int32_t fpsLimit;      /* 30 or 60 */
	int32_t showHud, showFps;
	int32_t simProfile;
	int32_t abs, tcs;
	int32_t drawDistance, shadows;
	float engineVolume, ambienceVolume;
	/* Added in version 4: keep new fields at the end. */
	int32_t worldSeed;     /* 1..F3DS_SEED_MAX */
	int32_t timeMode;
	/* Added in version 5. */
	int32_t esc;           /* stability control, engine torque only */
} F3DSSettings;

/* The driving aids, each switched on its own. */
enum { F3DS_AID_ABS = 0, F3DS_AID_TCS, F3DS_AID_ESC, F3DS_AID_COUNT };

void settings_defaults(F3DSSettings *s);
bool settings_valid(const F3DSSettings *s);
/* Loads the current format, or migrates a version 4, 3 or 2 file. */
bool settings_load(F3DSSettings *s, const char *path);
bool settings_save(const F3DSSettings *s, const char *path);
float settings_sim_dt(const F3DSSettings *s);
/* The hour of a fixed time mode; the starting hour of the cycle. */
float settings_hour(int timeMode);

int settings_item_count(void);
void settings_item_text(const F3DSSettings *s, int item, char *out, int size);
/* Returns true when the item is an input binding; *action receives it. */
bool settings_item_binding(int item, F3DSAction *action);
bool settings_adjust(F3DSSettings *s, int item, int dir);
/* The entry that opens the driving aids menu. */
bool settings_item_aids(int item);

void settings_aid_text(const F3DSSettings *s, int aid, char *out, int size);
/* One line on what the aid does. */
const char *settings_aid_help(int aid);
bool settings_aid_toggle(F3DSSettings *s, int aid);

#endif
