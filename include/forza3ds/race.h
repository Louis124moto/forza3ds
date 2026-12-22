/* Forza3DS - races between two places of the island, along its roads: the
 * courses, the grid and countdown, checkpoints, opponents driven by the same
 * physics as the player, ranking, time trials with the ghost of the best run
 * and personal records. Hardware independent. */
#ifndef F3DS_RACE_H
#define F3DS_RACE_H

#include "catalog.h"
#include "groundref.h"
#include "others.h"
#include "physics.h"
#include "roadnet.h"

#define COURSE_MAX 12
#define RACE_AI_MAX 5
#define RACE_CP_MAX 48
#define RACE_NEAR 24
#define GHOST_MAX 2400
#define GHOST_STEP 0.25f
#define RECORD_MAX 6
#define COUNTDOWN_SECONDS 4.0f   /* 3, 2, 1, then go */

typedef enum { RACE_MODE_RACE = 0, RACE_MODE_TRIAL, RACE_MODE_COUNT } F3DSRaceMode;
typedef enum { RACE_EASY = 0, RACE_MEDIUM, RACE_HARD, RACE_LEVEL_COUNT } F3DSRaceLevel;
typedef enum { RACE_IDLE = 0, RACE_COUNTDOWN, RACE_RUNNING, RACE_FINISHED } F3DSRaceState;

const char *race_level_name(int level);
const char *race_mode_name(int mode);

/* ---------------------------------------------------------------- courses -- */

/* The disciplines: between two places, a rally stage on dirt, a climb up to the
 * heights, a twisty road to slide on (scored in points). */
typedef enum { COURSE_ROAD = 0, COURSE_RALLY, COURSE_MOUNTAIN, COURSE_DRIFT, COURSE_KINDS } F3DSCourseKind;
const char *course_kind_name(int kind);

typedef struct {
	int kind;
	float startX, startZ, endX, endZ; /* where it starts and ends */
	char startName[24], endName[24];  /* the nearest places */
	int startSite, endSite;
	int startSample, endSample;    /* world samples of the two ends */
	float startT, endT;
	float length, straight;        /* m along the roads, and as the crow flies */
	uint32_t key;                  /* names the course in the records */
	char name[60];
} F3DSCourse;

typedef struct {
	F3DSCourse course[COURSE_MAX];
	int count;
} F3DSCourseList;

/* Courses of an island, always the same for the same island: from one named
 * place to another, along real roads, checked and replaced by others when a
 * route does not hold. Returns how many were found. */
int courses_build(F3DSCourseList *list, const F3DSWorld *world, const F3DSRoadNet *net);

/* A drift run is scored in points; a record keeps the lower of two numbers, so
 * it stores this base minus the score. */
#define DRIFT_RECORD_BASE 1000000.0f
static inline float drift_record_value(float score) { return DRIFT_RECORD_BASE - score; }
static inline float drift_score_from_record(float best) { return DRIFT_RECORD_BASE - best; }

/* Number of courses of a kind. */
int courses_of_kind(const F3DSCourseList *list, int kind);
/* Index in the list of the n-th course of a kind (0-based), or -1. */
int course_nth_of_kind(const F3DSCourseList *list, int kind, int n);

/* The car the player will race with, as set up: rivals are chosen by its performance
 * index. Without a call the stock car is used. */
void race_set_player_def(const F3DSVehicleDef *d);

/* ---------------------------------------------------------------- ranking -- */

#define RANK_RIVALS 5
#define RANK_MAX (RANK_RIVALS + 1)
typedef struct {
	char name[16];
	float time;           /* s */
	bool player;
} F3DSRankEntry;

/* The standing of the player's best time (<= 0: none yet) among the fixed
 * drivers of a course, who always drive it in the same times. Fills "out"
 * best first and returns how many entries; "rank" gets the player's place
 * (1-based) or 0 without a time. */
int course_ranking(const F3DSCourse *course, float playerBest, F3DSRankEntry out[RANK_MAX], int *rank);

/* ---------------------------------------------------------------- records -- */

typedef struct {
	uint32_t key;
	float best;                    /* s */
	int32_t car;
	int32_t ghostCount;
	float ghost[GHOST_MAX][3];     /* x, y, z every GHOST_STEP seconds */
} F3DSRecord;

typedef struct {
	int32_t count;
	F3DSRecord rec[RECORD_MAX];
} F3DSRecords;

void records_clear(F3DSRecords *r);
const F3DSRecord *records_find(const F3DSRecords *r, uint32_t key);
/* Keeps a time when it is the best of its course. Returns true when it is. */
bool records_offer(F3DSRecords *r, uint32_t key, float time, int car, const float (*ghost)[3], int ghostCount);
bool records_load(F3DSRecords *r, const char *path);
bool records_save(const F3DSRecords *r, const char *path);

/* ------------------------------------------------------------------- race -- */

typedef struct {
	int carId, paint;
	F3DSVehicleDef def;
	F3DSVehicleState car;
	F3DSInputState in;
	F3DSGroundRef ref;
	float *limit;           /* speed the bends allow at each route point, m/s */
	int index;
	float progress;         /* m along the route */
	float finishTime;       /* < 0 while racing */
	float lateral;          /* where it keeps to on the road, m (left positive) */
	float stuck, away;
	/* Behaviour among other cars: where it moves to (m beside its line), the
	 * speed it will not exceed because of a car ahead, and a mistake in progress. */
	float lane, laneAim, cap;
	float mistake, mistakeIn;
	int mood;               /* 0 following its line, 1 overtaking, 2 defending, 3 recovering */
	F3DSCollider near[RACE_NEAR];
	int nearCount;
	FVec3 prevPos;
	FQuat prevOrient;
} F3DSRacer;

typedef struct {
	bool active;
	F3DSRaceState state;
	int mode, level;
	F3DSCourse course;
	const F3DSWorld *world;
	F3DSRoute route;
	float startLine;        /* distance of the start line along the route */
	float cpDist[RACE_CP_MAX];
	int cpCount;            /* the last one is the finish */
	int cpNext;
	float countdown;        /* s before the start */
	float time;             /* s since the start */
	float lastSplit;        /* time at the last checkpoint */
	float splitShown;       /* s left to show it */

	F3DSRacer racer[RACE_AI_MAX];
	int racerCount;

	/* The player. */
	int playerCar;
	int playerIndex;
	float playerProgress;
	float playerAway;       /* s spent away from the route */
	float finishTime;       /* < 0 until the finish */
	int place;              /* 1.. */
	bool newRecord;
	float bestBefore;       /* record when the race began, < 0 if none */

	/* Ghosts. */
	float ghost[GHOST_MAX][3];
	int ghostCount;
	float ghostClock;
	const F3DSRecord *best; /* the run to chase (time trial), may be NULL */
	F3DSRecord bestCopy;

	uint32_t tick;
	float finishedFor;      /* s since the player finished */

	/* Drift runs: points, the multiplier of the chain and how long it has lasted. */
	float driftScore, driftCombo, driftChain, driftLast;
	bool drifting;
} F3DSRace;

void race_init(F3DSRace *r);
/* Opponents are made for the race mode only. Returns false when no route
 * could be made (memory). "records" may be NULL. */
bool race_start(F3DSRace *r, const F3DSWorld *world, const F3DSRoadNet *net, const F3DSCourse *course,
	int mode, int opponents, int level, int playerCar, const F3DSRecords *records, const F3DSGroundRef *ref,
	float wet);
void race_stop(F3DSRace *r);
/* Where the player starts: position and heading. */
void race_player_start(const F3DSRace *r, float *x, float *z, float *yaw);
/* Where a player who left the route is put back. */
void race_player_reset(const F3DSRace *r, float *x, float *z, float *yaw);
/* The input the player may give: frozen during the countdown. */
void race_player_input(const F3DSRace *r, F3DSInputState *in);
/* Slipstream (0..1) of a car among the racers and the player: skip is the
 * racer's own index, or -1 for the player. */
float race_draft(const F3DSRace *r, const F3DSVehicleState *player, const F3DSVehicleState *self, int skip);
/* One step. The player's own step has been taken by the caller. Scenery may be
 * NULL. Records are updated when the player finishes. */
void race_update(F3DSRace *r, F3DSScenery *scenery, const F3DSVehicleDef *playerDef, F3DSVehicleState *player,
	F3DSRecords *records, float wet, float dt);
/* Cars to draw: opponents and the ghost. "alpha" is the share of the last step. */
int race_others(const F3DSRace *r, F3DSOtherCar *out, int max, float alpha);
/* Final order, with estimated times for those still on the road. */
typedef struct { int car; bool player, finished; float time; } F3DSStanding;
int race_standings(const F3DSRace *r, F3DSStanding out[RACE_AI_MAX + 1]);
/* Distance the player still has to go, m. */
float race_remaining(const F3DSRace *r);
const char *race_place_suffix(int place);

#endif
