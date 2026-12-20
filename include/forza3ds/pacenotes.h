/* Forza3DS - pace notes: the bends of a route ahead of the car, graded like a
 * rally co-driver does (1 = hairpin ... 6 = nearly straight). Hardware
 * independent. */
#ifndef F3DS_PACENOTES_H
#define F3DS_PACENOTES_H

#include "roadnet.h"

#define PACE_MAX 8

enum { PACE_LEFT = 0, PACE_RIGHT = 1 };
enum {
	PACE_TIGHTENS = 1 << 0,   /* the bend closes in on its way */
	PACE_OPENS = 1 << 1,      /* it opens up */
	PACE_LONG = 1 << 2,       /* more than 80 m of bend */
	PACE_CHICANE = 1 << 3,    /* followed at once by the other way */
	PACE_CUT = 1 << 4         /* a bend taken wide is fine: very open */
};

typedef struct {
	uint8_t dir;      /* PACE_LEFT or PACE_RIGHT */
	uint8_t grade;    /* 1 (hairpin) .. 6 */
	uint8_t flags;
	float dist;       /* m from the car to the start of the bend */
	float length;     /* m of bend */
	float radius;     /* m, tightest part */
	float angle;      /* degrees turned */
} F3DSPaceNote;

/* Grade (1..6) of a bend of the given radius. */
int pace_grade(float radius);
/* A comfortable speed (m/s) through a bend of that radius, for the guidance
 * line and the calls: tight bends are taken slowly. */
float pace_speed(float radius);
/* Notes for the bends in the next "horizon" metres of a route, the car being
 * "progress" m from its start. Returns how many were written (at most max),
 * nearest first. */
int pacenotes_scan(const F3DSRoutePoint *pts, int count, float progress, float horizon,
	F3DSPaceNote *out, int max);
/* "Gauche 4", "Droite épingle": the call of a note, without distance. */
void pace_text(const F3DSPaceNote *n, char *out, int size);

#endif
