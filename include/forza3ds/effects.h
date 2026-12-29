/* Forza3DS - what the tires leave behind: dust, smoke, thrown stones and
 * grass, water spray and skid marks. Driven by the simulation state only,
 * deterministic and hardware independent. */
#ifndef F3DS_EFFECTS_H
#define F3DS_EFFECTS_H

#include "trees.h"
#include "meshbuild.h"
#include "physics.h"
#include "rng.h"

#define F3DS_FX_PARTICLES 128
#define F3DS_FX_MARKS 256
/* Vertices needed to draw everything at once. */
#define F3DS_RAIN_DROPS 110
/* Streaks of the speed lines at the edges of the view. */
#define F3DS_SPEED_LINES 36
/* Dark soft blobs laid round the edge of the view: the vignette. */
#define F3DS_VIGNETTE_BLOBS 28
/* Room for the crumpled copy of the player's bodywork. */
#define F3DS_BODY_VERTICES 6000
/* Light cast on the ground: headlights and tail lights. */
#define F3DS_LIGHT_VERTICES 400
#define F3DS_GATE_VERTICES 160
#define F3DS_GUIDE_VERTICES 300
/* Bits of bodywork torn off by a hard blow: little boxes that tumble and lie on the road. */
#define F3DS_DEBRIS 10
#define F3DS_DEBRIS_VERTICES (F3DS_DEBRIS * 36)
#define F3DS_FX_VERTICES ((F3DS_FX_PARTICLES + F3DS_FX_MARKS + F3DS_RAIN_DROPS + F3DS_SPEED_LINES + F3DS_VIGNETTE_BLOBS) * 6 + F3DS_BODY_VERTICES + F3DS_LIGHT_VERTICES + F3DS_GATE_VERTICES + F3DS_GUIDE_VERTICES + F3DS_DEBRIS_VERTICES + 6 * F3DS_TREES_FAR_MAX)
#define F3DS_FX_PARTICLE_RANGE 90.0f
#define F3DS_FX_MARK_RANGE 130.0f

typedef enum {
	F3DS_FX_DUST = 0,
	F3DS_FX_SMOKE,
	F3DS_FX_CHIP,   /* stones, clods and blades of grass */
	F3DS_FX_SPRAY
} F3DSParticleKind;

typedef struct {
	FVec3 pos, vel;
	float age, life;      /* s; a particle with age >= life is free */
	float size, grow;     /* half width, m and m/s */
	float floor;          /* ground height where it was born */
	float alpha;
	F3DSColor colour;
	uint8_t kind;
} F3DSParticle;

/* One stretch of the track of a tire: left and right edge at its start, then
 * right and left edge at its end. */
typedef struct {
	FVec3 pos, vel;
	float yaw, pitch, roll;       /* orientation, rad */
	float wYaw, wPitch, wRoll;    /* spin, rad/s */
	float hx, hy, hz;             /* half sizes, m */
	float age, life;              /* s; age >= life is free */
	float floor;                  /* ground height under it */
	bool rest;
	F3DSColor colour;
} F3DSDebris;

typedef struct {
	FVec3 corner[4];
	float alpha[2];       /* start, end */
	uint8_t surface;
} F3DSMark;

typedef struct {
	FVec3 centre, left, right;
	float alpha;
	uint8_t surface;
	bool laid;
} F3DSTrail;

typedef struct {
	F3DSParticle particle[F3DS_FX_PARTICLES];
	F3DSMark mark[F3DS_FX_MARKS];
	int nextParticle, nextMark, markCount;
	F3DSDebris debris[F3DS_DEBRIS];
	int nextDebris;
	F3DSTrail trail[F3DS_WHEELS];
	float pending[F3DS_WHEELS][2];  /* fractions of a cloud and of a chip */
	float engineSmoke;              /* fraction of a puff from a hurt engine */
	float air[F3DS_WHEELS];         /* wheelAir at the previous update */
	F3DSRng rng;
} F3DSEffects;

/* Clears everything, as after a change of place. */
void effects_reset(F3DSEffects *fx, uint32_t seed);
/* Advances the particles by dt and emits what the tires of the car produce.
 * "floor" supplies the height of the ground as it is drawn. */
void effects_update(F3DSEffects *fx, const F3DSVehicleDef *def, const F3DSVehicleState *car,
	const F3DSGround *floor, float dt);
/* Falling streaks around the eye, fixed in the world; "intensity" 0..1 sets
 * how many. Drawn with the particle material. */
F3DSRange effects_mesh_rain(F3DSBuilder *b, FVec3 eye, FVec3 right, float time, float intensity);
/* Speed lines: bright streaks along the view at its edges, rushing past the
 * eye; "intensity" 0..1 sets how many and how long. "forward" is the view
 * direction, "tanHalf" the tangent of half its vertical field. */
/* Darkened corners and edges: strength 0..1, drawn just in front of the eye. */
F3DSRange effects_mesh_vignette(F3DSBuilder *b, FVec3 forward, FVec3 right, FVec3 up, float tanHalf, float aspect,
	float strength);
F3DSRange effects_mesh_speedlines(F3DSBuilder *b, FVec3 eye, FVec3 forward, FVec3 right, FVec3 up,
	float tanHalf, float time, float intensity);
/* Snowflakes: the same box of air, bigger and white, falling slowly and drifting. */
F3DSRange effects_mesh_snow(F3DSBuilder *b, FVec3 eye, FVec3 right, float time, float intensity);
int effects_particle_count(const F3DSEffects *fx);
/* Pieces of bodywork lying about or tumbling. */
int effects_debris_count(const F3DSEffects *fx);

/* Append the visible geometry, positioned relative to the eye. Texture
 * coordinates address the soft disc of the sprite atlas. */
F3DSRange effects_mesh_marks(const F3DSEffects *fx, F3DSBuilder *b, FVec3 eye);
F3DSRange effects_mesh_particles(const F3DSEffects *fx, F3DSBuilder *b, FVec3 eye, FVec3 right,
	FVec3 up);

#endif
