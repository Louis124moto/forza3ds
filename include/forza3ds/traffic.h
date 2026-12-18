/* Forza3DS - cars of the road traffic. They follow the roads of the island on
 * the left, slow down for bends, stop behind whatever blocks their lane (the
 * player, another car, an obstacle) and can be bumped. Hardware independent. */
#ifndef F3DS_TRAFFIC_H
#define F3DS_TRAFFIC_H

#include "others.h"
#include "rng.h"
#include "physics.h"
#include "roadnet.h"

#define TRAFFIC_MAX 16
#define TRAFFIC_NEAR 90.0f      /* cars are not made closer to the player */
#define TRAFFIC_FAR 330.0f      /* cars further away are removed */

typedef enum { F3DS_TRAFFIC_NONE = 0, F3DS_TRAFFIC_LOW, F3DS_TRAFFIC_NORMAL, F3DS_TRAFFIC_LEVELS } F3DSTrafficLevel;

/* How many cars each setting keeps around the player. */
int traffic_target(int level);
const char *traffic_level_name(int level);

typedef struct {
	bool active;
	int road, dir;          /* dir +1 goes towards the last sample */
	float u;                /* position along the road, in samples */
	float speed, cruise;    /* m/s */
	float lane, laneAim;    /* offset to the left of the centre line, m */
	float stun;             /* s left standing after a collision */
	float shoveX, shoveZ, offX, offZ;
	float blockGap;         /* distance to an obstacle of the scenery ahead */
	float stuck;
	int car, paint;
	bool braking;
	float wheelRot;
	/* Driver: car following (IDM) and overtaking habits. */
	float accel, comfort, gapTime, patience;
	int passing;            /* 0 no, 1 pulling out and alongside */
	float passTime, evade;  /* s spent overtaking; sideways dodge of an oncoming car, m */
	bool leave;             /* reached a dead end: leaves the island once nobody watches */
	float accelNow;         /* last acceleration, m/s^2 (negative when braking) */
	/* Pose, refreshed by traffic_pose(). */
	float x, y, z, yaw, tx, tz;
	FQuat orient;
} F3DSTrafficCar;

typedef struct {
	const F3DSWorld *world;
	const F3DSRoadNet *net;
	F3DSTrafficCar car[TRAFFIC_MAX];
	int level;
	uint32_t seed;
	F3DSRng rng;
	float spawnTimer;
	int tick;
} F3DSTraffic;

/* What traffic needs to know about the player's car. */
typedef struct {
	float x, z, vx, vz, yaw;
	float halfWidth, halfLength;
} F3DSTrafficPlayer;

void traffic_init(F3DSTraffic *t, const F3DSWorld *world, const F3DSRoadNet *net, uint32_t seed);
void traffic_set_level(F3DSTraffic *t, int level);
void traffic_clear(F3DSTraffic *t);
int traffic_count(const F3DSTraffic *t);
/* One fixed step. "scenery" may be NULL. */
void traffic_step(F3DSTraffic *t, const F3DSTrafficPlayer *player, F3DSScenery *scenery, float dt);
/* Heights and orientations, once per frame. */
void traffic_pose(F3DSTraffic *t);
/* Pushes the player out of the traffic cars (shared momentum). */
bool traffic_collide(F3DSTraffic *t, const F3DSVehicleDef *def, F3DSVehicleState *car,
	float dt);
/* Cars for the renderer. */
int traffic_others(const F3DSTraffic *t, F3DSOtherCar *out, int max);

#endif
