/* Forza3DS - the look and the weather of the four seasons. Follows the game
 * calendar (events.h); hardware independent and deterministic. */
#ifndef F3DS_SEASON_H
#define F3DS_SEASON_H

#include "common.h"
#include "daylight.h"

/* Seasons are 0 spring, 1 summer, 2 autumn, 3 winter (F3DSSeason). The baked
 * colours (leaves, roofs) change in this many steps per season, so that the
 * sector meshes are rebuilt only now and then. */
#define SEASON_STAGES_PER_SEASON 6
#define SEASON_STAGES (4 * SEASON_STAGES_PER_SEASON)

typedef struct {
	int stage;          /* -1 neutral (no calendar), else 0..SEASON_STAGES-1 */
	float foliage[3];   /* multiplier on leaf colours (baked) */
	float roof[3];      /* multiplier on roof colours (baked) */
	float ground[3];    /* multiplier on the terrain, drawn per frame */
	float sun[3];       /* multiplier on the direct light */
	float ambient[3];   /* multiplier on the ambient light */
	float zenith[3];    /* multipliers on the sky */
	float horizon[3];
	float snow;         /* 0..1 snow on the ground */
	float leafless;     /* 0..1 broadleaf trees without leaves (baked) */
	float blossom;      /* 0..1 cherry trees in flower (baked) */
	float cold;         /* 0..1 how cold: rain falls as snow above 0.6 */
	float grip;         /* 0..1 how slippery the ground is, added to wet */
	float showerK, strengthK, fogK; /* climate: how often, how hard, how foggy */
	float cloudBase;    /* added to the clouds, 0..1 */
	bool snowfall;      /* precipitation is snow */
} F3DSSeasonLook;

/* No season: every multiplier 1, nothing added. */
void season_neutral(F3DSSeasonLook *out);
/* The look at a point of the year: season 0..3 and progress 0..1 inside it.
 * Smooth over the whole year (the keyframes sit in the middle of the seasons). */
void season_look(int season, float progress, F3DSSeasonLook *out);
/* The same for a baked stage; only the stage-dependent colours are final. */
void season_look_stage(int stage, F3DSSeasonLook *out);
/* The baked stage of a point of the year. */
int season_stage(int season, float progress);
/* True when a look came from the calendar (a zeroed struct is not one). */
bool season_active(const F3DSSeasonLook *look);
/* Applies the light of the season to a sky already computed for the hour. */
void season_apply_daylight(const F3DSSeasonLook *look, F3DSDaylight *d);
/* How slippery the ground is for the physics: wet plus the grip lost to snow. */
float season_slick(const F3DSSeasonLook *look, float wet);

#endif
