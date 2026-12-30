/* Forza3DS - controls, camera, display and audio settings (saved
 * automatically; never part of the progression save). */
#ifndef F3DS_SETTINGS_H
#define F3DS_SETTINGS_H

#include "input.h"
#include "world.h"

enum { F3DS_SIM_PERFORMANCE = 0, F3DS_SIM_PRECISE = 1 };
enum { F3DS_DRAW_NEAR = 0, F3DS_DRAW_MEDIUM, F3DS_DRAW_FAR, F3DS_DRAW_COUNT };
/* Time of day: a running cycle or a fixed hour. */
enum { F3DS_TIME_CYCLE = 0, F3DS_TIME_MORNING, F3DS_TIME_NOON, F3DS_TIME_EVENING, F3DS_TIME_NIGHT,
	F3DS_TIME_COUNT };

/* Graphics profiles. */
/* Weather: showers now and then, or always the same. */
enum { F3DS_WEATHER_AUTO = 0, F3DS_WEATHER_SUN, F3DS_WEATHER_RAIN, F3DS_WEATHER_FOG, F3DS_WEATHER_COUNT };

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
	int32_t drawDistance, shadows; /* drawDistance: older files only */
	float engineVolume, ambienceVolume;
	/* Added in version 4: keep new fields at the end. */
	int32_t worldSeed;     /* 1..F3DS_SEED_MAX */
	int32_t timeMode;
	/* Added in version 5. */
	int32_t esc;           /* stability control, engine torque only */
	/* Added in version 6. */
	int32_t lodNear;       /* detailed sectors up to this distance, m */
	int32_t lodMid;        /* simpler sectors up to this distance, m */
	int32_t viewDistance;  /* end of the fog, m */
	int32_t vegetation;    /* share of the plants that are drawn, % */
	int32_t islandKm;      /* side of the island, km */
	int32_t style;         /* F3DS_STYLE_* */
	int32_t outlines;      /* black outlines of the cel style */
	int32_t antiAlias;     /* F3DS_AA_* */
	/* Added in version 7. */
	int32_t weather;       /* F3DS_WEATHER_* */
	/* Added in version 8. */
	int32_t cameraEffects; /* 0 off, 1 normal, 2 strong: speed, bumps, weight shifts */
	/* Added in version 9. */
	int32_t haze;          /* 0 none, 1 light, 2 normal, 3 thick: atmosphere in the distance */
	int32_t reflections;   /* sky in wet roads and paint */
	/* Added in version 10. */
	int32_t bodyDamage;    /* crumpled bodywork after collisions */
	int32_t clouds;        /* 0 none, 1 one layer, 2 two layers */
	/* Added in version 11. */
	int32_t dynamicLight;  /* 0 off, 1 simple, 2 full: lamps and sun that follow the scene */
	/* Added in version 12. */
	int32_t traffic;       /* 0 none, 1 low, 2 normal: cars on the roads (not in races) */
	int32_t raceOpponents; /* 1..5 */
	int32_t raceLevel;     /* 0 easy, 1 medium, 2 hard */
	/* Added in version 13. */
	int32_t atmosphere;    /* 0 plain, 1 rich, 2 full: grading, sun glow, haze, god rays */
	/* Added in version 14: sound. engineVolume is the engine, ambienceVolume the
	 * nature, the city and the sea. */
	float masterVolume, tyreVolume, windVolume; /* 0..1 */
	int32_t soundView;     /* F3DS_SOUNDVIEW_*: where the listener sits */
	int32_t audioQuality;  /* 0 light, 1 full: layers of fine detail in the synthesis */
	/* Added in version 15. */
	int32_t textureSharpness; /* 0 soft, 1 normal, 2 sharp: which mipmap level the GPU picks */
	/* Added in version 16. */
	int32_t guidance;      /* 0 none, 1 racing line on the road, 2 line and checkpoint arrow */
	/* Added in version 17. */
	int32_t lightning;     /* 0 none, 1 flashes and thunder in heavy rain */
	/* Added in version 18. */
	int32_t treeDetail;    /* 0 solid trees by the road only, 1 every tree solid near, 2 richer models */
	/* Added in version 19. */
	int32_t grass;         /* 0 none, 1 normal, 2 dense, 3 very dense */
	/* Added in version 20. */
	int32_t shadowSoft;    /* 0 hard edge, 1 soft, 2 softer, 3 finest penumbra */
	/* Added in version 21. */
	int32_t postFx;        /* image effects: 0 none, 1 vignette, 2 stronger */
	/* Added in version 22: the sense of speed, each part on its own (0 off, 1 light, 2 normal, 3 strong). */
	int32_t speedFov;      /* the view opens with speed */
	int32_t speedLines;    /* streaks at the edges of the picture */
	int32_t speedShake;    /* vibration of the camera at speed */
	/* Added in version 23. */
	int32_t speedBlur;     /* radial blur of the picture at speed */
	/* Added in version 24. */
	int32_t bloom;         /* glow around the bright parts of the picture, 0 to 3 */
	/* Added in version 25. */
	int32_t carShine;      /* per-pixel glint and Fresnel on the cars, 0 to 3 */
	int32_t roadDetail;    /* asphalt grain, puddles and wet reflections, 0 to 3 */
	int32_t depthBlur;     /* soft focus of the far distance, 0 to 3 */
	int32_t colorGrade;    /* cinema grading of the picture, 0 to 3 */
	int32_t edgeSmooth;    /* smoothing of the finished picture, 0 none, 1 light, 2 strong */
	int32_t treeNear;      /* detailed trees up to this distance, m */
	int32_t treeMid;       /* simplified trees up to this distance, m; pictures beyond */
	int32_t hdTextures;    /* high definition ground and facades from the SD card */
	int32_t floraReach;    /* grass and flowers are drawn this far, m */
	int32_t animals;       /* grazing animals and flocks of birds */
} F3DSSettings;

enum { F3DS_SOUNDVIEW_AUTO = 0, F3DS_SOUNDVIEW_COCKPIT, F3DS_SOUNDVIEW_OUTSIDE, F3DS_SOUNDVIEW_COUNT };

/* The settings are shown in pages, one per theme. */
enum { F3DS_SPAGE_DRIVING = 0, F3DS_SPAGE_CONTROLS, F3DS_SPAGE_CAMERA, F3DS_SPAGE_GRAPHICS,
	F3DS_SPAGE_DISTANCE, F3DS_SPAGE_WORLD, F3DS_SPAGE_SOUND, F3DS_SPAGE_DISPLAY, F3DS_SPAGE_COUNT };
const char *settings_page_name(int page);
const char *settings_page_help(int page);
int settings_page_size(int page);
/* Item shown at a row of a page, or -1. */
int settings_page_item(int page, int row);
/* The row of an item in its page, or -1. */
int settings_item_row(int page, int item);
/* One line on what an item does. */
const char *settings_item_help(int item);

enum { F3DS_HAZE_COUNT = 4 };
enum { F3DS_TEXSHARP_COUNT = 3 };

/* Mipmap bias added to the textures: positive is softer and lighter on the memory bus. */
float settings_texture_bias(const F3DSSettings *s);

/* Share of the view distance where the haze starts, and how far it closes in. */
float settings_haze_start(const F3DSSettings *s);
float settings_haze_reach(const F3DSSettings *s);

enum { F3DS_STYLE_CEL = 0, F3DS_STYLE_REAL, F3DS_STYLE_COUNT };
enum { F3DS_AA_OFF = 0, F3DS_AA_X2, F3DS_AA_X4, F3DS_AA_COUNT };

#define F3DS_LOD_NEAR_MIN 60
#define F3DS_LOD_NEAR_MAX 400
#define F3DS_LOD_NEAR_STEP 10
#define F3DS_LOD_MID_MIN 150
#define F3DS_LOD_MID_MAX 1200
#define F3DS_LOD_MID_STEP 25
#define F3DS_VIEW_MIN 600
#define F3DS_VIEW_MAX 4500
#define F3DS_VIEW_STEP 100
#define F3DS_VEGETATION_MIN 25
#define F3DS_VEGETATION_STEP 5

/* The driving aids, each switched on its own. */
enum { F3DS_AID_ABS = 0, F3DS_AID_TCS, F3DS_AID_ESC, F3DS_AID_COUNT };

/* MAXIMUM: every distance and effect at its top, whatever the frame rate. */
enum { F3DS_PROFILE_QUALITY = 0, F3DS_PROFILE_PERFORMANCE, F3DS_PROFILE_MAXIMUM, F3DS_PROFILE_CUSTOM, F3DS_PROFILE_COUNT };

/* Graphics profiles: a preset of the display settings; "custom" is any other mix. */
int settings_profile(const F3DSSettings *s);
void settings_apply_profile(F3DSSettings *s, int profile);
/* Strength of the camera effects, 0..1. */
float settings_camera_strength(const F3DSSettings *s);
/* Scale of one part of the sense of speed: 0, 0.6, 1.0 or 1.5. */
float settings_speed_scale(int level);

void settings_defaults(F3DSSettings *s);
bool settings_valid(const F3DSSettings *s);
/* Loads the current format, or migrates a version 7, 6, 5, 4, 3 or 2 file. */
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
