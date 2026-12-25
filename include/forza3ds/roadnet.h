/* Forza3DS - the road network of an island as a graph, and routes through it.
 *
 * Nodes are the places where stretches of road start or end (junctions and
 * dead ends); every stretch is an edge. Used by the traffic, which follows the
 * roads, and by the races, whose courses run from one place of the island to
 * another along real roads. Hardware independent. */
#ifndef F3DS_ROADNET_H
#define F3DS_ROADNET_H

#include "world.h"

#define NET_NODE_MAX (WORLD_ROAD_MAX * 2)
#define NET_ARM_MAX 8
/* Samples of a route: a 12 km island has about 100 km of road, a route rarely
 * uses more than a third of it. */
#define ROUTE_POINT_MAX 9000

/* Road types a route may use. */
#define NET_PAVED ((1u << F3DS_ROAD_MAIN) | (1u << F3DS_ROAD_SECONDARY) | (1u << F3DS_ROAD_STREET) | (1u << F3DS_ROAD_HIGHWAY))
#define NET_RACING (NET_PAVED | (1u << F3DS_ROAD_DIRT))

typedef struct {
	uint16_t road;
	uint8_t end;      /* 0: the road leaves from its first sample, 1: from its last */
	uint8_t reserved;
} F3DSNetArm;

typedef struct {
	float x, z;
	int arms;
	F3DSNetArm arm[NET_ARM_MAX];
} F3DSNetNode;

typedef struct {
	const F3DSWorld *world;
	F3DSNetNode *node;
	int nodeCount;
	uint16_t (*roadNode)[2];  /* node at each end of every road */
	float *roadLength;        /* m, along the samples */
	int roadCount;
} F3DSRoadNet;

/* One sample of a route. "dist" is the length of road from the start. */
typedef struct {
	float x, z, y, dist;
	uint8_t type, use, flags, reserved;
} F3DSRoutePoint;

typedef struct {
	F3DSRoutePoint *point;
	int count, capacity;
	float length;
} F3DSRoute;

/* Returns false when memory runs out. */
bool roadnet_build(F3DSRoadNet *net, const F3DSWorld *world);
void roadnet_free(F3DSRoadNet *net);

/* Road of a sample (the first sample of a segment), or -1. */
int roadnet_road_of_sample(const F3DSRoadNet *net, int sample);
/* Cost of driving a metre of each road type, relative to the best one: routes
 * prefer fast roads. */
float roadnet_cost(int type);

/* Quickest ways from a place on a road to every node, along the roads of
 * the allowed types (bit mask of F3DSRoadType). */
typedef struct {
	float *cost;      /* metres weighted by road type, INFINITY if out of reach */
	int32_t *arrive;  /* road * 2 + end it was left from; -1 - end when from the start road */
	int32_t *parent;  /* node it was reached from, -1 when from the start road */
	int startRoad, startSample;
	float startT;
	uint32_t types;
} F3DSRoadSearch;

bool roadsearch_init(F3DSRoadSearch *s, const F3DSRoadNet *net);
void roadsearch_free(F3DSRoadSearch *s);
/* Runs the search from a sample of the world. False when the sample is not on
 * an allowed road. */
bool roadsearch_run(F3DSRoadSearch *s, const F3DSRoadNet *net, int sample, float t, uint32_t types);
/* Cost of reaching a sample of the world, INFINITY when out of reach. */
float roadsearch_cost_to(const F3DSRoadSearch *s, const F3DSRoadNet *net, int sample, float t);
/* Builds the route found by the last run towards a sample of the world. */
bool roadsearch_route(const F3DSRoadSearch *s, const F3DSRoadNet *net, int sample, float t,
	F3DSRoute *out);

void route_init(F3DSRoute *r);
void route_free(F3DSRoute *r);
/* Index of the last point at or before a distance along the route. */
int route_index_at(const F3DSRoute *r, float dist);
/* Position, heading and surface height at a distance along the route. */
void route_at(const F3DSRoute *r, float dist, float *x, float *z, float *yaw);
/* Checks a route: no gap, no reversal, long enough. Returns the number of
 * problems found. */
int route_check(const F3DSRoute *r, float minLength);

#endif
