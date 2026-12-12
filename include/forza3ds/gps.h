/* Forza3DS - navigation: a route over the road network to a place chosen on the
 * map, followed while driving. Hardware independent. */
#ifndef F3DS_GPS_H
#define F3DS_GPS_H

#include "roadnet.h"

/* A destination further than this from every road is refused. */
#define GPS_SNAP 140.0f
/* Further than this from the route the car is off it. */
#define GPS_OFF_ROUTE 45.0f
/* Arrived when this close, along the route. */
#define GPS_ARRIVE 30.0f
/* How far ahead a turn is looked for. */
#define GPS_LOOKAHEAD 900.0f

enum { GPS_STRAIGHT = 0, GPS_LEFT, GPS_RIGHT, GPS_ARRIVED };
enum { GPS_OK = 0, GPS_NO_ROAD, GPS_NO_START, GPS_UNREACHABLE, GPS_NO_MEMORY };

typedef struct {
	bool active;
	bool ready;                /* search buffers allocated */
	F3DSRoute route;
	F3DSRoadSearch search;
	float destX, destZ;        /* the destination, snapped onto its road */
	int endSample;
	float endT;
	int cursor;                /* last route point the car was near */
	float progress;            /* m of route behind the car */
	float remaining;           /* m of route left */
	float toTurn;              /* m to the next turn (or to the end) */
	int turn;                  /* GPS_STRAIGHT, GPS_LEFT, GPS_RIGHT, GPS_ARRIVED */
	float offTime;             /* s spent away from the route */
	float retry;               /* s before another search may be tried */
	int reroutes;
	bool lost;                 /* away from the route with no way back found yet */
} F3DSGps;

bool gps_init(F3DSGps *g, const F3DSRoadNet *net);
void gps_free(F3DSGps *g);
void gps_clear(F3DSGps *g);
/* Sets the destination to the road nearest to (x, z) and searches from the car.
 * Returns GPS_OK or the reason it failed (the previous route is then kept). */
int gps_set_destination(F3DSGps *g, const F3DSRoadNet *net, float x, float z, float carX, float carZ);
/* Follows the car: progress, distances, next turn, new search when it left the
 * route. Does nothing when not active. */
void gps_update(F3DSGps *g, const F3DSRoadNet *net, float carX, float carZ, float dt);
/* Point of the route "ahead" metres in front of the car, for drawing. */
bool gps_point_ahead(const F3DSGps *g, float ahead, float *x, float *z);

#endif
