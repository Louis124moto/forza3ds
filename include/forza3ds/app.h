/* Forza3DS - application state machine. Hardware independent: it consumes raw
 * input and elapsed time, and exposes what to draw, play and save. */
#ifndef F3DS_APP_H
#define F3DS_APP_H

#include "camera.h"
#include "core.h"
#include "effects.h"
#include "garage.h"
#include "mapimage.h"
#include "settings.h"
#include "weather.h"
#include "lightning.h"
#include "season.h"
#include "region.h"
#include "ambience.h"
#include "synth.h"
#include "physics.h"
#include "props.h"
#include "workshop.h"
#include "custom.h"
#include "roadnet.h"
#include "gps.h"
#include "lowerscreen.h"
#include "pacenotes.h"
#include "guideline.h"
#include "copilot.h"
#include "traffic.h"
#include "others.h"
#include "race.h"
#include "career.h"
#include "photo.h"

#define BOARD_ROWS 8
#define WRECK_MARKS 16
#define WRECK_MARK_RADIUS 300.0f

typedef enum {
	F3DS_SCREEN_MAIN = 0,
	F3DS_SCREEN_CARS,
	F3DS_SCREEN_WORKSHOP,
	F3DS_SCREEN_WORKSHOP_PAGE,
	F3DS_SCREEN_DRIVE,
	F3DS_SCREEN_PAUSE,
	F3DS_SCREEN_SETTINGS,
	F3DS_SCREEN_PROGRESSION,
	F3DS_SCREEN_TRAVEL,       /* pick a destination on the island */
	F3DS_SCREEN_ISLAND,       /* seed of the island */
	F3DS_SCREEN_AIDS,         /* ABS, traction and stability control */
	F3DS_SCREEN_RACE_MENU,    /* mode, course, opponents */
	F3DS_SCREEN_RACE_RESULT,
	F3DS_SCREEN_CONFIRM_QUIT,
	F3DS_SCREEN_MODELS,       /* imported 3D bodies of the selected car */
	F3DS_SCREEN_WHEELS,       /* wheel placement of an imported body */
	F3DS_SCREEN_CAREER,       /* Progression hub */
	F3DS_SCREEN_STARTER,      /* first car of a new career */
	F3DS_SCREEN_SHOP,         /* cars to buy */
	F3DS_SCREEN_CONFIRM_LEAVE, /* leaving a career with unsaved changes */
	F3DS_SCREEN_ENGINES,      /* engine swap */
	F3DS_SCREEN_DYNO,         /* power and torque curves */
	F3DS_SCREEN_BOARD,        /* courses near this garage and the standings */
	F3DS_SCREEN_PHOTO,        /* free camera and pictures saved to the SD card */
	F3DS_SCREEN_EVENTS        /* challenges, championships and the special race */
} F3DSScreen;

enum { MAIN_FREE = 0, MAIN_RACE, MAIN_ISLAND, MAIN_PROGRESSION, MAIN_SETTINGS, MAIN_QUIT, MAIN_COUNT };
enum { PROG_CONTINUE = 0, PROG_NEW, PROG_BACK, PROG_COUNT };
enum { CAREER_DRIVE = 0, CAREER_RACE, CAREER_BOARD, CAREER_EVENTS, CAREER_GARAGE, CAREER_SHOP, CAREER_REPAIR, CAREER_SAVE, CAREER_LEAVE,
	CAREER_COUNT };
/* Rows of the events screen: the day's challenges, the week's, the three cups, the special race. */
enum { EVROW_DAILY = 0, EVROW_WEEKLY = EVENT_DAILY, EVROW_CHAMP = EVENT_SLOTS, EVROW_SPECIAL = EVENT_SLOTS + EVENT_CHAMPS,
	EVROW_BACK, EVROW_COUNT };
enum { RACEMENU_MODE = 0, RACEMENU_KIND, RACEMENU_COURSE, RACEMENU_OPPONENTS, RACEMENU_LEVEL, RACEMENU_START, RACEMENU_BACK, RACEMENU_COUNT };
enum { ISLAND_SEED = 0, ISLAND_SIZE, ISLAND_RANDOM, ISLAND_GENERATE, ISLAND_BACK, ISLAND_COUNT };
enum {
	HOME_ENGINE = 0, HOME_GEARBOX, HOME_DIFF, HOME_SUSPENSION, HOME_TIRES, HOME_KITS, HOME_LOOK, HOME_SWAP, HOME_DYNO,
	HOME_DRIVE, HOME_SAVE, HOME_RESTORE, HOME_MODEL, HOME_CARS, HOME_COUNT
};
enum {
	PAUSE_RESUME = 0, PAUSE_RESET, PAUSE_TRAVEL, PAUSE_MAP, PAUSE_PHOTO, PAUSE_SETTINGS, PAUSE_AIDS, PAUSE_WORKSHOP, PAUSE_CARS,
	PAUSE_MAIN, PAUSE_TOW, PAUSE_COUNT /* PAUSE_TOW: Progression only, out of fuel; listed before PAUSE_MAIN */
};

typedef struct {
	F3DSScreen screen;
	F3DSScreen settingsReturn;
	F3DSScreen aidsReturn;     /* the pause menu or the settings */
	bool brakeLatch;           /* B left the menus: ignore the brake until released */
	int selected;
	int homeSelected;
	F3DSWorkshopPage page;
	int settingsPage;          /* page of the settings, -1 for the list of pages */
	int rebindAction;          /* -1 when not waiting for a key */
	bool mapVisible;
	F3DSLowerScreen lower;     /* pages of the lower screen while driving */
	F3DSPaceNote notes[PACE_MAX]; /* the bends ahead on the route in use */
	int noteCount;
	int noteSource;            /* 0 none, 1 race, 2 navigation, 3 the road ahead */
	float noteTimer;
	float tripTime, tripDist, tripTop;
	F3DSCopilot copilot;
	int voiceWords[SPEECH_UTTERANCE_MAX], voiceCount; /* a call waiting for the speaker */ /* since the island was entered: s, m, m/s */
	F3DSPhoto photo;           /* photo mode */
	F3DSVehicleState photoCar; /* the car as posed for the picture */
	bool photoPanel;           /* the panel is shown on the lower screen */
	bool photoShoot;           /* a picture is to be taken after this frame */
	char photoDir[128];

	F3DSSettings settings;
	F3DSGarage garage;
	bool settingsDirty;
	bool garageDirty;
	char settingsPath[128];
	char garagePath[128];
	char message[96];
	float messageTime;

	F3DSWorld world;
	F3DSScenery scenery;       /* obstacles around the car */
	F3DSMapImages map;
	bool worldReady;
	volatile int loadPercent;  /* 0..99 while the island loads in the background, -1 otherwise */
	F3DSRoadNet net;           /* roads as a graph, for traffic and races */
	bool netReady;
	F3DSGps gps;               /* route to the destination picked on the map */
	bool gpsReady;
	F3DSRegions regions;       /* named regions of the island */
	int regionNow;             /* the one the car is in, -1 before the first look */
	float regionBanner;        /* s left to show its name */
	float mapCursorX, mapCursorZ; /* picked place while the map has the input */
	F3DSTraffic traffic;
	F3DSOtherCar others[OTHERS_MAX]; /* traffic, opponents and ghost, as drawn */
	int otherCount;
	F3DSCourseList courses;    /* of the island in play */
	F3DSRace race;
	F3DSRecords records;       /* personal bests and their ghosts */
	char recordsPath[128];
	/* Progression mode: its own garage, island, money and save. */
	F3DSCareer career;
	F3DSGarage freeGarage;     /* the Free garage, put aside while a career is on */
	char careerPath[128];
	char worldCachePath[128];   /* the last island made, kept on the SD card */
	bool careerDirty;          /* changes since the last manual save */
	bool careerSave;           /* a save file exists */
	int starter[3];
	int previewBack;           /* the car to return to after a preview (starter, shop) */
	bool freeDirty;            /* the Free garage was unsaved when a career began */
	int raceReward;            /* paid for the race that just ended */
	bool rewardPaid;
	/* A race started from the events: 0 none, 1 a round of a cup, 2 the special race. */
	int eventRace, eventTier, eventOpponents, eventLevel;
	F3DSSpecial special;       /* the special race of the week, drawn when the events open */
	float eventHour;           /* the hour held during a special race, -1 none */
	int eventWeather;          /* weather held during a special race, -1 none */
	char eventNote[48];        /* what the race did for the events, shown with the result */
	int wreckTick;
	int garageAt;              /* the garage of the career the car is in or leaves from, -1 none */
	bool garageLatch;          /* just left it: driving past does not go in again */
	F3DSScreen leaveReturn;    /* where B goes from the leave prompt */
	/* Abandoned cars within reach of the map: only where they are, not what
	 * they are. */
	float wreckMark[WRECK_MARKS][2];
	int wreckMarkCount;
	float wreckMarkAt[2];      /* where the list was made */
	bool wreckMarkStale;
	bool fuelWarned;           /* the low-fuel notice has been shown */
	bool refuelling;           /* standing at a pump and pouring */
	int refuelPaid;            /* yen of the present stop */
	bool recordsDirty;
	int raceMode, courseChoice;
	/* Imported bodies (OBJ packages on the SD card), one per catalogue car. */
	char customRoot[128], customCache[128], customPath[128];
	F3DSCustomSet custom;
	F3DSObjModel models[F3DS_CAR_COUNT];
	const F3DSObjModel *modelView[F3DS_CAR_COUNT]; /* NULL = stock body */
	uint32_t modelRevision;    /* bumps when the renderer must rebuild bodies */
	F3DSCustomEntry modelList[F3DS_CUSTOM_LIST];
	int modelCount, modelTried;
	F3DSWheelTune wheelBackup;
	F3DSCustomSlot modelBackup; /* what to return to when a menu is cancelled */
	char modelError[F3DS_OBJ_ERR];
	bool loadPending;          /* the host must call app_load_world() */
	uint32_t worldRevision;    /* bumps when the island or its plants change */
	/* The island as the car meets it: "y" tells a tunnel from the hill over
	 * it. */
	struct { const F3DSWorld *world; float y; } ground;
	int seedChoice;            /* edited on the island screen */
	int sizeChoice;            /* its width in km, edited there too */
	bool treeAssets;           /* the platform has the tree models */
	bool sizeReduced;          /* the last load had to make a smaller island */
	float hour;                /* time of day, 0..24 */
	F3DSWeather weather;
	F3DSLightning lightning;
	F3DSSeasonLook season; /* the look of the calendar's season (neutral without a career) */
	F3DSAmbienceParams around; /* the surroundings, surveyed now and then */
	int aroundTicks;
	float time;                /* seconds since start, for animations */
	F3DSVehicleState car;
	FVec3 prevPos;
	float prevYaw;
	FQuat prevOrient;
	F3DSCamera camera;
	F3DSEffects effects;       /* dust, smoke and tire tracks */
	F3DSLoopState loop;
	F3DSInputState input;
	int pendingGearUp, pendingGearDown;
	float inspectAngle;

	bool quit;
	uint32_t uiRevision;       /* bumps when the lower screen must be redrawn */
} F3DSApp;

/* What the top screen shows this frame. */
typedef struct {
	bool garageScene;
	bool cockpit;
	bool closeView;            /* eyes on the car: near clip plane close */
	float speedLines;          /* 0..1 streaks at the edges at speed */
	FVec3 pos;                 /* interpolated car pose */
	float yaw;
	FQuat orient;              /* interpolated body orientation */
	float groundY;             /* ground under the car */
	FVec3 groundNormal;
	FVec3 eye, target, up;
	int carId, paint, rim;
	const F3DSVehicleDef *def;
	const F3DSVehicleState *state;
	int shadows;
	float textureBias;                /* mipmap bias of the textures */
	float lodNear, lodMid, viewDistance; /* m */
	float treeNear, treeMid;             /* reach of the detailed and simplified trees, m */
	int grass;                           /* density of the grass patches, 0 none to 3 */
	float grassReach;                    /* m */
	bool animals;
	float fov;                        /* vertical field of view, rad */
	float hazeStart, hazeReach;       /* share of the view distance */
	bool reflections;
	uint8_t postFx;      /* image effects: 0 none, 1 vignette, 2 stronger */
	bool speedBlurOn;    /* the blur is allowed (the setting is not "none") */
	float speedBlur;     /* 0..1 how strongly the picture is blurred now */
	float bloom;         /* 0 off, else the strength of the glow around bright parts */
	float carShine;      /* 0 per vertex, else the strength of the per-pixel glint */
	float roadDetail;    /* 0 plain road, else per-pixel grain, puddles and glints */
	float depthBlur;     /* 0 off, else how soft the far distance is */
	float colorGrade;    /* 0 off, else the strength of the cinema grading */
	uint8_t edgeSmooth;
	uint8_t hdTextures;
	int8_t regionKind;                   /* region under the car, -1 none */  /* smoothing of the finished picture, 0 to 2 */
	uint8_t shadowSoft;  /* rings of the soft shadow edge, 0 to 3 */
	bool showDamage;                  /* crumpled bodywork */
	int clouds;                       /* 0..2 layers */
	int lightLevel;                   /* dynamic light: 0 off, 1 simple, 2 full */
	int atmosphere;                   /* 0 plain, 1 rich, 2 full */
	float hour, time;
	float rain, cloud, wet, fog; /* weather: 0..1 each */
	float flash;                 /* lightning: brightness of the sky now, 0..1 */
	bool braking;
	const F3DSObjModel *const *customModels; /* F3DS_CAR_COUNT entries */
	uint32_t customRevision;
	const F3DSWorld *world;    /* NULL until an island is loaded */
	const F3DSOtherCar *others;
	int otherCount;
	/* Race overlay on the top screen. */
	bool raceShown;
	int raceCountdown;                /* 3, 2, 1, 0 = go, -1 none */
	float raceTime;
	int racePlace, raceCars;
	/* The next checkpoint, drawn as a gate over the road. */
	bool raceGate, raceGateFinish;
	FVec3 raceGatePos;
	float raceGateYaw, raceGateHalf;
	/* The racing line painted on the road, with a colour class per point. */
	int guideCount;
	F3DSGuidePoint guide[GUIDE_MAX];
	uint8_t guideClass[GUIDE_MAX];
	uint32_t worldRevision;
	const F3DSEffects *effects;
	/* Cel shading and its black outlines. */
	bool cel, outlines;
	uint8_t antiAlias; /* F3DS_AA_* */
	/* Photo mode: black bars (share of the height, each) and a tint of the light. */
	float bars;
	bool graded;
	float gradeSun[3], gradeAmb[3];
	/* The season of the calendar (stage -1: none). */
	F3DSSeasonLook season;
} F3DSView;

/* The cars of the list on the cars screen: every car in Free mode, the ones
 * owned in a career. Returns the count. */
int app_car_rows(const F3DSApp *app, int out[F3DS_CAR_COUNT]);
/* Cars the shop sells (those not owned). */
int app_shop_rows(const F3DSApp *app, int out[F3DS_CAR_COUNT]);
/* Rows of the pause menu: the last two exist in Progression only. */
/* The actions of the pause menu, in order (PAUSE_*); returns how many. */
int app_pause_rows(const F3DSApp *app, int out[PAUSE_COUNT]);
/* The courses of the board of the garage the player is in: the closest starts first;
 * returns how many (at most BOARD_ROWS), as indices of app->courses. */
int app_board_rows(const F3DSApp *app, int out[BOARD_ROWS]);
int app_pause_count(const F3DSApp *app);

/* dataDir is the folder holding settings.bin and saves/. The island is not
 * built yet: call app_load_world() next. */
void app_init(F3DSApp *app, const char *dataDir);
/* Builds the island of the saved seed and size (and again whenever loadPending
 * is set). Nothing may be using the previous island. When memory runs short the
 * size is reduced; false when even the smallest island does not fit. */
bool app_load_world(F3DSApp *app, F3DSProgress progress, void *user);
void app_free(F3DSApp *app);
/* The island as seen by the physics. */
void app_ground(const F3DSApp *app, F3DSGround *out);
void app_update(F3DSApp *app, const F3DSRawInput *raw, float elapsed);
/* Lid closed or HOME pressed: pause and wait for an explicit resume. */
void app_suspend(F3DSApp *app);
/* Saves controls, camera and graphics settings. Never saves the garage. */
void app_shutdown(F3DSApp *app);
void app_view(const F3DSApp *app, F3DSView *view);
bool app_audio_paused(const F3DSApp *app);
/* Photo mode: when a picture is asked for, gives the file to write and clears
 * the request. The host saves the top screen there, then calls app_photo_done(). */
bool app_photo_request(F3DSApp *app, char *path, int size);
void app_photo_done(F3DSApp *app, bool ok);
void app_audio_params(F3DSApp *app, F3DSSynthParams *p);
/* What is heard around the car; call after app_audio_params(). */
/* A call of the co-driver waiting to be said: its words and the volume, once. */
bool app_audio_voice(F3DSApp *app, int *words, int *count, float *volume);
void app_audio_ambience(F3DSApp *app, const F3DSSynthParams *car, F3DSAmbienceParams *out);

#endif
