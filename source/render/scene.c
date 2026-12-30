#include "engines.h"
#include "bodydent.h"
#include "damage.h"
#include "scene.h"
#include "season.h"
#include "region.h"
#include <string.h>
#include "textures.h"

#define SPEED_DIAL_MAX_KMH 280.0f
/* The wind over the island, west-south-west. */
#define WIND_X 0.88f
#define WIND_Z 0.47f
/* The sky stays beyond the view distance. */
#define SKY_RADIUS_MIN 3100.0f
#define CLOUD_HEIGHT 600.0f
#define CLOUD_RADIUS 2600.0f
#define SEA_REPEATS 10.0f
/* A detailed mesh stays in use this far past its distance. */
#define LOD0_KEEP_MARGIN 60.0f

static const float WHITE[4] = { 1.0f, 1.0f, 1.0f, 1.0f };

typedef struct {
	F3DSScene *s;
	const F3DSMeshes *m;
	const F3DSStream *stream;
	const F3DSView *v;
	F3DSDaylight day;
	C3D_Mtx projView;
	FVec3 forward, right, up, light;
	float tanH, tanV, secH, secV, far, skyRadius;
	bool inTunnel;
} Ctx;

/* How far the tip of a plant one metre high leans now, m. */
static float wind_strength(const F3DSView *v)
{
	const float gust = 1.0f + 0.35f * sinf(v->time * 0.7f) + 0.2f * sinf(v->time * 1.9f);
	return (0.07f + 0.20f * clampf(v->rain, 0.0f, 1.0f) + 0.05f * clampf(v->cloud, 0.0f, 1.0f)) * gust;
}

/* ------------------------------------------------------------ draw list -- */

/* Model matrix helpers: positions are relative to the camera. */
static void place(C3D_Mtx *m, const Ctx *c, float x, float y, float z)
{
	Mtx_Identity(m);
	m->r[0].w = x - c->v->eye.x;
	m->r[1].w = y - c->v->eye.y;
	m->r[2].w = z - c->v->eye.z;
}

static void pose(C3D_Mtx *m, const Ctx *c, FVec3 pos, F3DSBasis b)
{
	place(m, c, pos.x, pos.y, pos.z);
	m->r[0].x = b.x.x; m->r[0].y = b.y.x; m->r[0].z = b.z.x;
	m->r[1].x = b.x.y; m->r[1].y = b.y.y; m->r[1].z = b.z.y;
	m->r[2].x = b.x.z; m->r[2].y = b.y.z; m->r[2].z = b.z.z;
}

/* Fills the shader inputs that depend on the model matrix. */
static void transform(const Ctx *c, F3DSDraw *d, const C3D_Mtx *model)
{
	Mtx_Multiply(&d->mvp, &c->projView, model);
	const float t[3] = { model->r[0].w, model->r[1].w, model->r[2].w };
	for (int i = 0; i < 3; ++i) {
		/* Column i of the model matrix: where the model axis points. */
		const FVec3 axis = i == 0 ? fvec3(model->r[0].x, model->r[1].x, model->r[2].x) :
			i == 1 ? fvec3(model->r[0].y, model->r[1].y, model->r[2].y) :
			fvec3(model->r[0].z, model->r[1].z, model->r[2].z);
		const float len2 = fmaxf(fvec3_dot(axis, axis), 1e-9f), inv = 1.0f / sqrtf(len2);
		d->sunDir[i] = fvec3_dot(axis, c->light) * inv;
		d->upDir[i] = axis.y * inv;
		d->sideDir[i] = fvec3_dot(axis, c->right) * inv;
		d->eye[i] = -(axis.x * t[0] + axis.y * t[1] + axis.z * t[2]) / len2;
	}
}

static F3DSDraw *add(Ctx *c, F3DSMaterial material, int buffer, F3DSRange range, const C3D_Mtx *model,
	const float tint[4], int flags)
{
	F3DSScene *s = c->s;
	if (!range.count)
		return NULL;
	if (s->count >= F3DS_SCENE_MAX_DRAWS) {
		++s->dropped;
		return NULL;
	}
	F3DSDraw *d = &s->draws[s->count++];
	d->material = (uint8_t)material;
	d->flags = (uint8_t)flags;
	d->buffer = (uint16_t)buffer;
	d->range = range;
	memcpy(d->tint, tint, sizeof(d->tint));
	d->uv[0] = d->uv[1] = 1.0f / F3DS_UV_ONE;
	d->uv[2] = d->uv[3] = 0.0f;
	memset(d->wind, 0, sizeof(d->wind));
	transform(c, d, model);
	s->vertices += range.count;
	return d;
}

static void add_static(Ctx *c, F3DSMaterial material, F3DSRange range, const C3D_Mtx *model,
	const float tint[4], int flags)
{
	add(c, material, F3DS_BUF_STATIC, range, model, tint, flags);
}

/* Is a sphere, given relative to the camera, inside the view? */
static bool visible(const Ctx *c, FVec3 p, float radius)
{
	const float z = fvec3_dot(p, c->forward);
	if (z + radius < 0.0f || z - radius > c->far)
		return false;
	if (fabsf(fvec3_dot(p, c->right)) - radius * c->secH > z * c->tanH)
		return false;
	return fabsf(fvec3_dot(p, c->up)) - radius * c->secV <= z * c->tanV;
}

/* ------------------------------------------------------------- lighting -- */

/* Sports bodies wear thin spokes, work vehicles plain steel wheels. */
static F3DSRange rim_mesh(const F3DSMeshes *m, int carId)
{
	const int style = carId >= 0 && carId < F3DS_CAR_COUNT ? catalog_visual(carId)->style : -1;
	switch (style) {
	case F3DS_BODY_SUPERCAR: case F3DS_BODY_GT: case F3DS_BODY_ROADSTER:
		return m->rimStyle[1];
	case F3DS_BODY_PICKUP: case F3DS_BODY_VAN: case F3DS_BODY_BUGGY: case F3DS_BODY_CLASSIC:
		return m->rimStyle[2];
	default:
		return m->rimStyle[0];
	}
}

static void set_light(F3DSMaterialLight *l, const float sun[3], const float ambient[3], float hemiUp,
	float hemiBase)
{
	memcpy(l->sun, sun, sizeof(l->sun));
	memcpy(l->ambient, ambient, sizeof(l->ambient));
	l->hemi[0] = hemiUp;
	l->hemi[1] = hemiBase;
}

static void lighting(Ctx *c)
{
	F3DSScene *s = c->s;
	const F3DSDaylight *d = &c->day;
	const bool garage = c->v->garageScene;
	static const float garageSun[3] = { 0.55f, 0.54f, 0.52f }, garageAmb[3] = { 0.55f, 0.57f, 0.62f };
	static const float black[3] = { 0.0f, 0.0f, 0.0f }, white[3] = { 1.0f, 1.0f, 1.0f };
	/* Facing the sun the haze catches its light: the horizon, the fog and the
	 * low sky turn warm together. */
	float horizon[3] = { d->horizon[0], d->horizon[1], d->horizon[2] };
	if (!garage && c->v->atmosphere >= 1 && d->sun.y > -0.05f) {
		FVec3 look = fvec3_sub(c->v->target, c->v->eye);
		look.y = 0.0f;
		const FVec3 toSun = fvec3(d->sun.x, 0.0f, d->sun.z);
		const float lens = fvec3_len(look) * fvec3_len(toSun);
		const float facing = lens > 1e-4f ? clampf(fvec3_dot(look, toSun) / lens, 0.0f, 1.0f) : 0.0f;
		const float k = facing * facing * facing * (0.30f + 0.55f * d->golden) *
			(c->v->atmosphere >= 2 ? 1.0f : 0.7f);
		for (int i = 0; i < 3; ++i)
			horizon[i] = clampf(horizon[i] + d->glow[i] * k * 0.55f, 0.0f, 1.0f);
	}
	/* The air of the region: its haze tints the horizon, and shortens or lengthens the view. */
	float regionView = 1.0f;
	if (!garage && c->v->world && c->v->world->regions) {
		const F3DSRegionStyle sty = region_style(c->v->world->regions, c->v->eye.x, c->v->eye.z);
		for (int i = 0; i < 3; ++i)
			horizon[i] = clampf(horizon[i] + sty.haze[i] * (0.4f + 0.6f * (1.0f - d->night)), 0.0f, 1.0f);
		regionView = sty.visibility;
	}
	/* Fog turns the horizon a pale grey, and the sky with it. */
	if (!garage && c->v->fog > 0.01f) {
		const float k = clampf(c->v->fog, 0.0f, 1.0f) * 0.75f;
		const float lum = 0.35f + 0.55f * fmaxf(d->ambient[0], fmaxf(d->ambient[1], d->ambient[2]));
		for (int i = 0; i < 3; ++i)
			horizon[i] = lerpf(horizon[i], clampf(lum, 0.0f, 0.85f), k);
	}
	float sky[3];
	for (int i = 0; i < 3; ++i)
		sky[i] = (!garage && c->v->fog > 0.01f ? lerpf(d->zenith[i], horizon[i], clampf(c->v->fog, 0.0f, 1.0f) * 0.8f) : d->zenith[i]) - horizon[i];

	/* Rain closes the horizon in. */
	const float reach = c->v->hazeReach > 0.1f ? c->v->hazeReach : 1.0f;
	const float fogK = garage ? 0.0f : clampf(c->v->fog, 0.0f, 1.0f);
	const float end = c->v->viewDistance * reach * (1.0f - 0.30f * c->v->rain) * (1.0f - 0.80f * fogK) * regionView,
		start = end * (c->v->hazeStart > 0.01f ? c->v->hazeStart : 0.30f) * (1.0f - 0.85f * fogK);
	for (int m = 0; m < F3DS_MAT_COUNT; ++m) {
		F3DSMaterialLight *l = &s->light[m];
		memset(l, 0, sizeof(*l));
		set_light(l, garage ? garageSun : d->sunColor, garage ? garageAmb : d->ambient, 0.22f, 0.78f);
		if (!garage) {
			l->fog[0] = 1.0f / (end - start);
			l->fog[1] = -start * l->fog[0];
		}
	}
	static const F3DSMaterial own[] = { F3DS_MAT_EMISSIVE, F3DS_MAT_STARS, F3DS_MAT_SPRITE, F3DS_MAT_CLOUDS,
		F3DS_MAT_SHADOW, F3DS_MAT_CAR_SHADOW, F3DS_MAT_BLOB, F3DS_MAT_GLOW, F3DS_MAT_MARK,
		F3DS_MAT_PARTICLE, F3DS_MAT_OUTLINE, F3DS_MAT_TUNNEL };
	for (unsigned i = 0; i < sizeof(own) / sizeof(own[0]); ++i)
		set_light(&s->light[own[i]], black, white, 0.0f, 1.0f);
	set_light(&s->light[F3DS_MAT_SKY], sky, horizon, 0.0f, 1.0f);
	static const F3DSMaterial unfogged[] = { F3DS_MAT_SKY, F3DS_MAT_STARS, F3DS_MAT_SPRITE, F3DS_MAT_CLOUDS,
		F3DS_MAT_TUNNEL };
	for (unsigned i = 0; i < sizeof(unfogged) / sizeof(unfogged[0]); ++i)
		s->light[unfogged[i]].fog[0] = s->light[unfogged[i]].fog[1] = 0.0f;

	static const struct { F3DSMaterial m; float k[3]; } shiny[] = {
		{ F3DS_MAT_PAINT, { 0.10f, 0.60f, 0.85f } }, { F3DS_MAT_GLASS, { 0.24f, 0.70f, 1.00f } },
		{ F3DS_MAT_RIM, { 0.30f, 0.45f, 0.60f } }, { F3DS_MAT_SEA, { 0.06f, 0.90f, 1.20f } },
		{ F3DS_MAT_WATER, { 0.06f, 0.90f, 1.20f } } };
	for (unsigned i = 0; i < sizeof(shiny) / sizeof(shiny[0]); ++i)
		memcpy(s->light[shiny[i].m].reflect, shiny[i].k, sizeof(shiny[i].k));

	static const float garageEnv[3] = { 0.78f, 0.80f, 0.86f };
	for (int i = 0; i < 3; ++i) {
		s->fogColor[i] = horizon[i];
		s->envTint[i] = garage ? garageEnv[i] : d->env[i];
	}
	/* Wet ground is darker. */
	if (!garage && c->v->wet > 0.01f) {
		static const struct { F3DSMaterial m; float k; } wetter[] = {
			{ F3DS_MAT_ROAD, 0.30f }, { F3DS_MAT_TERRAIN, 0.16f }, { F3DS_MAT_SOLID, 0.20f } };
		for (unsigned i = 0; i < sizeof(wetter) / sizeof(wetter[0]); ++i) {
			F3DSMaterialLight *l = &s->light[wetter[i].m];
			const float f = 1.0f - wetter[i].k * c->v->wet;
			for (int k = 0; k < 3; ++k) {
				l->sun[k] *= f;
				l->ambient[k] *= f;
			}
		}
	}
	/* A wet road mirrors the sky. */
	for (int i = 0; i < 3; ++i)
		s->sheen[i] = garage || c->inTunnel || !c->v->reflections ? 0.0f : s->envTint[i] * 0.26f * clampf(c->v->wet, 0.0f, 1.0f);
	/* Under a vault the car is lit by the lamps, not by the sky. */
	if (c->inTunnel) {
		static const float lamps[3] = { 0.34f, 0.28f, 0.18f }, bounce[3] = { 0.50f, 0.43f, 0.32f };
		static const F3DSMaterial car[] = { F3DS_MAT_PAINT, F3DS_MAT_GLASS, F3DS_MAT_RIM,
			F3DS_MAT_TRIM };
		for (unsigned i = 0; i < sizeof(car) / sizeof(car[0]); ++i)
			set_light(&s->light[car[i]], lamps, bounce, 0.22f, 0.78f);
		for (int i = 0; i < 3; ++i)
			s->envTint[i] = lamps[i] + bounce[i] * 0.5f;
	}
	/* A photo filter tints all the light, the sky and the haze. */
	if (c->v->graded) {
		for (int m = 0; m < F3DS_MAT_COUNT; ++m)
			for (int k = 0; k < 3; ++k) {
				s->light[m].sun[k] *= c->v->gradeSun[k];
				s->light[m].ambient[k] *= c->v->gradeAmb[k];
			}
		for (int k = 0; k < 3; ++k) {
			s->fogColor[k] *= c->v->gradeAmb[k];
			s->envTint[k] *= c->v->gradeAmb[k];
		}
	}
	s->windowGlow[0] = garage ? 0.0f : 0.95f * d->night;
	s->windowGlow[1] = garage ? 0.0f : 0.74f * d->night;
	s->windowGlow[2] = garage ? 0.0f : 0.38f * d->night;
	/* Long shadows at sunrise and sunset. */
	const float low = fmaxf(c->light.y, c->v->lightLevel >= 2 ? 0.28f : 0.45f);
	s->shadowOff[0] = -c->light.x / low;
	s->shadowOff[1] = -c->light.z / low;
}

/* ------------------------------------------------------------- lights -- */

/* Ground height under a lit patch, following hills and vault floors. */
static float lit_height(const Ctx *c, float x, float z)
{
	if (!c->v->world)
		return c->v->groundY + 0.12f;
	return world_height_at(c->v->world, x, z, c->v->groundY) + 0.12f;
}

/* A strip of light draped over the ground between two distances, "rows"
 * slices of three points. The edges taper through the texture. */
static F3DSRange light_strip(Ctx *c, F3DSBuilder *b, FVec3 origin, FVec3 dir, const float *reach,
	const float *half, int rows, float shift)
{
	const uint32_t start = b->count;
	const FVec3 side = fvec3(-dir.z, 0.0f, dir.x);
	FVec3 row[16][2];
	for (int r = 0; r < rows; ++r) {
		const float d = reach[r];
		const float bend = shift * d * d * 0.01f;
		for (int e = 0; e < 2; ++e) {
			const float lateral = (e ? 1.0f : -1.0f) * half[r] + bend;
			const float x = origin.x + dir.x * d + side.x * lateral, z = origin.z + dir.z * d + side.z * lateral;
			row[r][e] = fvec3(x - c->v->eye.x, lit_height(c, x, z) - c->v->eye.y, z - c->v->eye.z);
		}
	}
	for (int r = 0; r + 1 < rows; ++r) {
		const float v0 = 0.22f + 0.76f * (float)r / (float)(rows - 1), v1 = 0.22f + 0.76f * (float)(r + 1) / (float)(rows - 1);
		mb_quad_uv(b, row[r][0], row[r][1], row[r + 1][1], row[r + 1][0], 0.02f, v0, 0.48f, v1, fvec3(0.0f, 1.0f, 0.0f), (F3DSColor){ 1.0f, 1.0f, 1.0f });
	}
	return (F3DSRange){ start, b->count - start };
}

/* Headlights draped over the road, turning with the wheels, and the red glow
 * of the tail lights on the road behind. */
static void add_vehicle_lights(Ctx *c)
{
	const float dark = c->inTunnel ? fmaxf(c->day.night, 0.55f) : c->day.night;
	if (dark < 0.25f)
		return;
	const float wet = clampf(c->v->wet, 0.0f, 1.0f);
	const float lamp = 0.70f * dark * (1.0f + 0.45f * wet);
	if (c->v->lightLevel <= 0 || !c->v->state || c->v->garageScene || !c->s->fx ||
	    c->s->fxCount + F3DS_LIGHT_VERTICES > c->s->fxCapacity) {
		/* Flat patch of light in front of the car. */
		const float beam[4] = { 1.0f, 0.94f, 0.76f, lamp };
		C3D_Mtx model;
		pose(&model, c, fvec3(c->v->pos.x, c->v->groundY + 0.14f, c->v->pos.z),
			basis_from_up(c->v->yaw, c->v->groundNormal));
		add_static(c, F3DS_MAT_GLOW, c->m->beam, &model, beam, 0);
		return;
	}
	F3DSScene *s = c->s;
	F3DSBuilder b;
	mb_init(&b, s->fx, s->fxCapacity);
	b.count = s->fxCount;
	const F3DSVehicleState *st = c->v->state;
	const bool full = c->v->lightLevel >= 2;
	const float heading = c->v->yaw + clampf(st->steerAngle, -0.6f, 0.6f) * 0.45f;
	const FVec3 dir = yaw_forward(heading), back = yaw_forward(c->v->yaw + F3DS_PI);
	const float nose = c->v->def ? c->v->def->wheelBase * 0.5f + 0.8f : 2.4f;
	const FVec3 front = fvec3(c->v->pos.x + yaw_forward(c->v->yaw).x * nose, 0.0f,
		c->v->pos.z + yaw_forward(c->v->yaw).z * nose);
	/* The high beam reaches further where nothing is in the way. */
	const bool high = full && c->day.night > 0.8f && c->v->rain < 0.2f && !c->inTunnel;
	const float far = high ? 38.0f : 23.0f;
	const float reach[7] = { 0.5f, far * 0.10f, far * 0.22f, far * 0.38f, far * 0.56f, far * 0.78f, far };
	float half[7];
	for (int i = 0; i < 7; ++i)
		half[i] = 1.2f + 0.19f * reach[i] * (high ? 0.85f : 1.0f);
	const float beamLean = -st->steerAngle * 0.5f;
	const F3DSRange head = light_strip(c, &b, front, dir, reach, half, 7, beamLean);
	/* Tail lights: dim red all night, brighter with the brakes. */
	const float rearAt = c->v->def ? c->v->def->wheelBase * 0.5f + 0.9f : 2.3f;
	const FVec3 tail = fvec3(c->v->pos.x - yaw_forward(c->v->yaw).x * rearAt, 0.0f,
		c->v->pos.z - yaw_forward(c->v->yaw).z * rearAt);
	const float treach[3] = { 0.2f, 2.0f, 5.0f }, thalf[3] = { 0.9f, 1.4f, 2.0f };
	const F3DSRange rear = light_strip(c, &b, tail, back, treach, thalf, 3, 0.0f);
	s->fxCount = b.count;

	C3D_Mtx model;
	place(&model, c, c->v->eye.x, c->v->eye.y, c->v->eye.z);
	const float beam[4] = { 1.0f, 0.94f, 0.76f, lamp };
	if (head.count)
		add(c, F3DS_MAT_GLOW, F3DS_BUF_FX, head, &model, beam, 0);
	const float glow = (c->v->braking ? 0.50f : 0.14f) * dark;
	const float red[4] = { 1.0f, 0.10f, 0.05f, glow };
	if (rear.count && full)
		add(c, F3DS_MAT_GLOW, F3DS_BUF_FX, rear, &model, red, 0);
}


/* The next checkpoint: two posts and a banner over the road, in cyan, or
 * black and white for the finish. */
static void add_race_gate(Ctx *c)
{
	const F3DSView *v = c->v;
	F3DSScene *s = c->s;
	if (!v->raceGate || !s->fx || s->fxCount + F3DS_GATE_VERTICES > s->fxCapacity)
		return;
	const FVec3 rel = fvec3_sub(v->raceGatePos, v->eye);
	if (fvec3_len(rel) > 520.0f || !visible(c, fvec3(rel.x, rel.y + 3.0f, rel.z), v->raceGateHalf + 4.0f))
		return;
	F3DSBuilder b;
	mb_init(&b, s->fx, s->fxCapacity);
	b.count = s->fxCount;
	const FVec3 left = fvec3(cosf(v->raceGateYaw), 0.0f, -sinf(v->raceGateYaw));
	const FVec3 fwd = yaw_forward(v->raceGateYaw);
	const float half = v->raceGateHalf, top = 5.2f;
	const F3DSColor post = v->raceGateFinish ? (F3DSColor){ 1.0f, 1.0f, 1.0f } : (F3DSColor){ 0.10f, 0.85f, 0.95f };
	for (int side = -1; side <= 1; side += 2) {
		const FVec3 foot = fvec3_add(rel, fvec3_scale(left, half * (float)side));
		mb_beam(&b, foot, fvec3(foot.x, foot.y + top + 0.6f, foot.z), 0.22f, post);
	}
	const FVec3 a = fvec3_add(rel, fvec3_scale(left, half)), e = fvec3_sub(rel, fvec3_scale(left, half));
	const int rows = v->raceGateFinish ? 2 : 1;
	for (int r = 0; r < rows; ++r) {
		const float y0 = top + (float)r * 0.6f, y1 = y0 + 0.6f;
		const F3DSColor col = v->raceGateFinish ? (r ? (F3DSColor){ 0.05f, 0.05f, 0.05f } : (F3DSColor){ 1.0f, 1.0f, 1.0f }) : post;
		for (int face = 0; face < 2; ++face) {
			const FVec3 n = face ? fvec3_scale(fwd, -1.0f) : fwd;
			const FVec3 p0 = fvec3(a.x, a.y + y0, a.z), p1 = fvec3(e.x, e.y + y0, e.z);
			const FVec3 p2 = fvec3(e.x, e.y + y1, e.z), p3 = fvec3(a.x, a.y + y1, a.z);
			if (face)
				mb_quad(&b, p0, p1, p2, p3, n, col);
			else
				mb_quad(&b, p1, p0, p3, p2, n, col);
		}
	}
	const F3DSRange r = { s->fxCount, b.count - s->fxCount };
	s->fxCount = b.count;
	C3D_Mtx model;
	place(&model, c, v->eye.x, v->eye.y, v->eye.z);
	add(c, F3DS_MAT_EMISSIVE, F3DS_BUF_FX, r, &model, WHITE, 0);
}

/* The racing line: dashes on the road, green where the car is slow enough for
 * the bend ahead, yellow a little too fast, red far too fast. */
static void add_guide_line(Ctx *c)
{
	const F3DSView *v = c->v;
	F3DSScene *s = c->s;
	if (v->guideCount < 2 || !s->fx || s->fxCount + F3DS_GUIDE_VERTICES > s->fxCapacity)
		return;
	static const F3DSColor tone[3] = { { 0.10f, 0.95f, 0.35f }, { 1.0f, 0.80f, 0.08f }, { 1.0f, 0.16f, 0.10f } };
	F3DSBuilder b;
	mb_init(&b, s->fx, s->fxCapacity);
	b.count = s->fxCount;
	const uint32_t limit = s->fxCount + F3DS_GUIDE_VERTICES;
	for (int i = 0; i + 1 < v->guideCount && b.count + 6 <= limit; ++i) {
		const F3DSGuidePoint *a = &v->guide[i], *e = &v->guide[i + 1];
		const float dx = e->x - a->x, dz = e->z - a->z, len = hypotf(dx, dz);
		if (len < 0.5f)
			continue;
		const float fx = dx / len, fz = dz / len, half = 0.6f, dash = len * 0.7f;
		const float ya = a->hasY ? a->y + 0.16f : lit_height(c, a->x, a->z) + 0.04f;
		const float ye = e->hasY ? e->y + 0.16f : lit_height(c, e->x, e->z) + 0.04f;
		const float y1 = ya + (ye - ya) * 0.7f;
		const FVec3 p0 = fvec3(a->x - fz * half - v->eye.x, ya - v->eye.y, a->z + fx * half - v->eye.z);
		const FVec3 p1 = fvec3(a->x + fz * half - v->eye.x, ya - v->eye.y, a->z - fx * half - v->eye.z);
		const FVec3 p2 = fvec3(a->x + fx * dash + fz * half - v->eye.x, y1 - v->eye.y, a->z + fz * dash - fx * half - v->eye.z);
		const FVec3 p3 = fvec3(a->x + fx * dash - fz * half - v->eye.x, y1 - v->eye.y, a->z + fz * dash + fx * half - v->eye.z);
		if (fvec3_len(p0) > 260.0f)
			break;
		mb_quad(&b, p0, p1, p2, p3, fvec3(0.0f, 1.0f, 0.0f), tone[v->guideClass[i] > 2 ? 2 : v->guideClass[i]]);
	}
	const F3DSRange r = { s->fxCount, b.count - s->fxCount };
	s->fxCount = b.count;
	if (!r.count)
		return;
	C3D_Mtx model;
	place(&model, c, v->eye.x, v->eye.y, v->eye.z);
	add(c, F3DS_MAT_EMISSIVE, F3DS_BUF_FX, r, &model, WHITE, 0);
}

/* ----------------------------------------------------------------- cars -- */

static void tint3(float out[4], const float rgb[3])
{
	out[0] = rgb[0];
	out[1] = rgb[1];
	out[2] = rgb[2];
	out[3] = 1.0f;
}

/* The body, lifted and raked by the ride height. */
static void body_matrix(const Ctx *c, const C3D_Mtx *base, C3D_Mtx *body)
{
	const F3DSView *v = c->v;
	const F3DSCarVisual *vis = catalog_visual(v->carId);
	F3DSVehicleDef stock;
	catalog_def(v->carId, &stock);
	const float front = v->def->rideHeight[0] - stock.rideHeight[0];
	const float rear = v->def->rideHeight[1] - stock.rideHeight[1];
	const float lift = clampf(0.5f * (front + rear), -(vis->floorY - 0.10f), 0.8f);
	const float rake = clampf(atan2f(front - rear, v->def->wheelBase), -0.2f, 0.2f);
	const float pivot = v->def->cgHeight;
	Mtx_Copy(body, base);
	Mtx_Translate(body, 0.0f, lift + pivot, 0.0f, true);
	Mtx_RotateX(body, -rake, true);
	Mtx_Translate(body, 0.0f, -pivot, 0.0f, true);
}

static void wheel_matrix(const Ctx *c, const C3D_Mtx *base, int axle, int side, C3D_Mtx *model)
{
	const F3DSView *v = c->v;
	F3DSWheelSpot spot;
	catalog_wheel(v->carId, v->def, axle, &spot);
	const F3DSVehicleState *st = v->state;
	const int wheel = axle * 2 + (side < 0 ? 1 : 0);
	Mtx_Copy(model, base);
	Mtx_Translate(model, side * spot.x,
		spot.radius + clampf(st->compression[wheel], -0.35f, 0.15f), spot.z, true);
	/* Steering, and the tilt of a corner bent by a hard landing: the same
	 * lean the tire feels in the contact patch. */
	Mtx_RotateY(model, (axle == 0 ? st->steerAngle : 0.0f) + vehicle_toe(st, wheel) * 2.0f, true);
	Mtx_RotateZ(model, vehicle_camber(st, wheel), true);
	Mtx_RotateX(model, st->wheelRot[wheel], true);
	Mtx_Scale(model, spot.halfWidth, spot.radius, spot.radius);
}

static const F3DSCarMesh *car_mesh(const Ctx *c, int id)
{
	return &c->m->cars[(unsigned)id < F3DS_CAR_COUNT ? id : 0];
}

static const float INK_BLACK[4] = { 0.0f, 0.0f, 0.0f, 1.0f };

/* Thickness of a car's outline: about a pixel and a half at any distance. */
static float ink_width(const Ctx *c, FVec3 at)
{
	return clampf(fvec3_len(fvec3_sub(at, c->v->eye)) * 0.0055f, 0.018f, 0.12f);
}

/* The body again, grown about its centre and seen from inside. */
static void add_body_outline(Ctx *c, const F3DSCarMesh *cm, const C3D_Mtx *body, float width, int flags)
{
	C3D_Mtx model;
	Mtx_Copy(&model, body);
	Mtx_Translate(&model, cm->centre[0], cm->centre[1], cm->centre[2], true);
	Mtx_Scale(&model, 1.0f + width / cm->half[0], 1.0f + width / cm->half[1], 1.0f + width / cm->half[2]);
	Mtx_Translate(&model, -cm->centre[0], -cm->centre[1], -cm->centre[2], true);
	add_static(c, F3DS_MAT_OUTLINE, cm->paint, &model, INK_BLACK, flags);
	add_static(c, F3DS_MAT_OUTLINE, cm->trim, &model, INK_BLACK, flags);
	add_static(c, F3DS_MAT_OUTLINE, cm->glass, &model, INK_BLACK, flags);
}

/* A part of the body, crumpled around the dents when there are any. */
static void add_bodywork(Ctx *c, F3DSMaterial material, F3DSRange range, const C3D_Mtx *body,
	const float tint[4], int flags, int dents)
{
	F3DSScene *s = c->s;
	if (dents > 0 && s->fx && range.count > 0 && s->fxCount + range.count <= s->fxCapacity) {
		const F3DSRange copy = { s->fxCount, range.count };
		dent_apply(s->fx + copy.start, c->m->data + range.start, range.count, c->v->state->dent, dents);
		s->fxCount += range.count;
		add(c, material, F3DS_BUF_FX, copy, body, tint, flags);
		return;
	}
	add_static(c, material, range, body, tint, flags);
}

/* The finish of the paint: matte is lit and dull, metallic is darker and mirrors the sky, pearl is
 * lighter with a cool and warm sheen. Returns the material to draw the bodywork with. */
static F3DSMaterial finish_paint(int paint, float rgb[3])
{
	switch (paint_finish(paint)) {
	case 1:
		for (int i = 0; i < 3; ++i)
			rgb[i] *= 0.90f;
		return F3DS_MAT_TRIM;
	case 2:
		for (int i = 0; i < 3; ++i)
			rgb[i] *= 0.70f;
		return F3DS_MAT_PAINT;
	case 3:
		rgb[0] = fminf(rgb[0] * 0.88f + 0.10f, 1.0f);
		rgb[1] = fminf(rgb[1] * 0.86f + 0.07f, 1.0f);
		rgb[2] = fminf(rgb[2] * 0.92f + 0.13f, 1.0f);
		return F3DS_MAT_PAINT;
	default:
		return F3DS_MAT_PAINT;
	}
}

static void kit_box(Ctx *c, const C3D_Mtx *body, float cx, float cy, float cz, float hx, float hy, float hz,
	F3DSMaterial material, const float tint[4], int flags)
{
	C3D_Mtx model;
	Mtx_Copy(&model, body);
	Mtx_Translate(&model, cx, cy, cz, true);
	Mtx_Scale(&model, hx, hy, hz);
	add_static(c, material, c->m->box, &model, tint, flags);
}

/* The body kit of a level, drawn as boxes scaled onto the car: a splitter and a duck tail, then skirts, a
 * diffuser and a wing, then canards, a vent and a second wing element. */
static void add_bodykit(Ctx *c, const F3DSCarVisual *vis, const F3DSVehicleDef *def, int level, const C3D_Mtx *body,
	const float paint[4], int flags)
{
	if (level <= 0 || !c->m->box.count)
		return;
	static const float carbon[4] = { 0.06f, 0.06f, 0.07f, 1.0f };
	const float w = vis->halfWidth, l = vis->halfLength, f = vis->floorY;
	const float tailTop = vis->beltY - vis->tailDrop, hoodTop = vis->beltY - vis->noseDrop;
	const float axle = def ? def->wheelBase * 0.5f : l * 0.6f;
	const F3DSMaterial dark = F3DS_MAT_TRIM, painted = F3DS_MAT_PAINT;
	kit_box(c, body, 0.0f, f + 0.03f, l - 0.02f, w * 0.93f, 0.025f, 0.20f, dark, carbon, flags);
	if (level == 1) {
		kit_box(c, body, 0.0f, tailTop + 0.05f, -l + 0.22f, w * 0.78f, 0.022f, 0.12f, painted, paint, flags);
		return;
	}
	const float skirt = fmaxf(axle - (def ? def->wheelRadius : 0.33f) - 0.22f, 0.3f);
	for (int s = -1; s <= 1; s += 2) {
		const float x = (float)s;
		kit_box(c, body, x * (w + 0.025f), f + 0.08f, 0.0f, 0.03f, 0.06f, skirt, dark, carbon, flags);
		kit_box(c, body, x * w * 0.45f, f + 0.09f, -l + 0.05f, 0.015f, 0.07f, 0.16f, dark, carbon, flags);
		kit_box(c, body, x * w * 0.45f, tailTop + 0.18f, -l + 0.30f, 0.02f, 0.18f, 0.05f, dark, carbon, flags);
		kit_box(c, body, x * w * 0.92f, tailTop + 0.34f, -l + 0.28f, 0.012f, 0.10f, 0.19f, painted, paint, flags);
	}
	kit_box(c, body, 0.0f, f + 0.09f, -l + 0.05f, 0.015f, 0.07f, 0.16f, dark, carbon, flags);
	kit_box(c, body, 0.0f, tailTop + 0.36f, -l + 0.28f, w * 0.90f, 0.018f, 0.15f, painted, paint, flags);
	if (level == 2)
		return;
	kit_box(c, body, 0.0f, f + 0.02f, l + 0.05f, w * 1.0f, 0.015f, 0.26f, dark, carbon, flags);
	for (int s = -1; s <= 1; s += 2)
		kit_box(c, body, (float)s * w * 0.88f, f + 0.20f, l - 0.10f, 0.12f, 0.012f, 0.06f, dark, carbon, flags);
	kit_box(c, body, 0.0f, hoodTop + 0.012f, lerpf(vis->cabinFront, l, 0.5f), w * 0.28f, 0.012f, 0.22f, dark, carbon, flags);
	kit_box(c, body, 0.0f, tailTop + 0.47f, -l + 0.30f, w * 0.90f, 0.014f, 0.10f, painted, paint, flags);
	if (!catalog_open_top(vis))
		kit_box(c, body, 0.0f, vis->roofY + 0.045f, vis->roofFront - 0.5f, 0.12f, 0.04f, 0.20f, dark, carbon, flags);
}


/* What the tuning shows on the car, drawn from the definition against the stock one so that it
 * follows the shape of each car: exhaust tips, a bonnet scoop, a blower, an intercooler grille,
 * a wing and a splitter, carbon panels on a lighter car. */
static void add_tuning_parts(Ctx *c, const F3DSCarVisual *vis, const F3DSVehicleDef *d, int stockId, int bodykit,
	const C3D_Mtx *body, const float paint[4], int flags)
{
	if (!d || !c->m->box.count)
		return;
	F3DSVehicleDef stock;
	catalog_def(stockId, &stock);
	static const float carbon[4] = { 0.05f, 0.05f, 0.06f, 1.0f };
	static const float metal[4] = { 0.74f, 0.76f, 0.80f, 1.0f };
	const float w = vis->halfWidth, l = vis->halfLength, f = vis->floorY;
	const float tailTop = vis->beltY - vis->tailDrop, hoodTop = vis->beltY - vis->noseDrop;
	const float hoodLen = l - vis->cabinFront;
	const float hoodMid = lerpf(vis->cabinFront, l, 0.5f);
	const F3DSMaterial dark = F3DS_MAT_TRIM, painted = F3DS_MAT_PAINT;
	const bool electric = engine_is_electric(d->engineType);

	/* Exhaust: one small tip, a pair, then four fat ones. */
	const int ex = electric ? 0 : d->exhaustLevel;
	if (ex > 0) {
		const float r = 0.030f + 0.009f * (float)(ex < 8 ? ex : 8) + (d->inductionType != F3DS_INDUCTION_NONE ? 0.008f : 0.0f);
		const float y = f + 0.15f + r;
		const int tips = ex <= 2 ? 1 : ex <= 5 ? 2 : 4;
		for (int i = 0; i < tips; ++i) {
			float x;
			if (tips == 1) x = w * 0.55f;
			else if (tips == 2) x = (i ? -1.0f : 1.0f) * w * 0.55f;
			else x = (i & 1 ? -1.0f : 1.0f) * w * (i < 2 ? 0.40f : 0.68f);
			kit_box(c, body, x, y, -l - 0.03f, r, r, 0.07f, dark, metal, flags);
			kit_box(c, body, x, y, -l - 0.10f, r * 0.62f, r * 0.62f, 0.02f, dark, carbon, flags);
		}
	}
	/* Intake: the bigger the part, the bigger the scoop on the bonnet. */
	if (hoodLen > 0.5f && d->intakeLevel > 0) {
		const float k = (float)(d->intakeLevel < 6 ? d->intakeLevel : 6);
		const float hx = w * (0.09f + 0.030f * k), hy = 0.020f + 0.008f * k, hz = 0.12f + 0.020f * k;
		const float z = hoodMid - 0.02f;
		kit_box(c, body, 0.0f, hoodTop + 0.012f + hy, z, hx, hy, hz, painted, paint, flags);
		kit_box(c, body, 0.0f, hoodTop + 0.012f + hy, z + hz, hx * 0.88f, hy * 0.78f, 0.018f, dark, carbon, flags);
	}
	/* Forced induction: a blower rises through the bonnet; turbos breathe through a bigger grille. */
	if (hoodLen > 0.5f && d->inductionType == F3DS_INDUCTION_SUPERCHARGER) {
		kit_box(c, body, 0.0f, hoodTop + 0.075f, hoodMid + 0.06f, w * 0.24f, 0.065f, 0.24f, painted, paint, flags);
		kit_box(c, body, 0.0f, hoodTop + 0.075f, hoodMid + 0.30f, w * 0.20f, 0.045f, 0.02f, dark, carbon, flags);
	} else if (d->inductionType != F3DS_INDUCTION_NONE) {
		const float span = d->inductionType == F3DS_INDUCTION_TURBO ? 0.46f : 0.60f;
		kit_box(c, body, 0.0f, f + 0.25f, l - 0.02f, w * span, 0.075f, 0.03f, dark, carbon, flags);
		if (hoodLen > 0.5f && d->inductionType != F3DS_INDUCTION_TURBO)
			for (int s = -1; s <= 1; s += 2)
				kit_box(c, body, (float)s * w * 0.50f, hoodTop + 0.016f, lerpf(vis->cabinFront, l, 0.62f), 0.07f, 0.010f, 0.17f, dark, carbon, flags);
	}
	/* Aero: a wing and a splitter grow with the downforce added to the car. */
	const float added = d->downforce - stock.downforce;
	if (added > 0.06f) {
		const float k = clampf(added / 0.8f, 0.0f, 1.0f);
		if (bodykit < 2) {
			const float top = tailTop + 0.30f + 0.16f * k, chord = 0.07f + 0.07f * k;
			kit_box(c, body, 0.0f, top, -l + 0.26f, w * (0.72f + 0.20f * k), 0.014f, chord, painted, paint, flags);
			for (int s = -1; s <= 1; s += 2)
				kit_box(c, body, (float)s * w * 0.55f, (top + tailTop) * 0.5f, -l + 0.26f, 0.014f, (top - tailTop) * 0.5f, 0.045f, dark, carbon, flags);
		}
		if (added > 0.12f && bodykit < 1)
			kit_box(c, body, 0.0f, f + 0.025f, l + 0.02f, w * 0.96f, 0.012f, 0.12f + 0.10f * k, dark, carbon, flags);
	}
	/* A lighter car: carbon panels. */
	const float lighter = 1.0f - d->mass / fmaxf(stock.mass, 1.0f);
	if (lighter > 0.03f) {
		if (hoodLen > 0.5f)
			kit_box(c, body, 0.0f, hoodTop + 0.008f, hoodMid - 0.04f, w * 0.64f, 0.006f, hoodLen * 0.40f, dark, carbon, flags);
		if (lighter > 0.07f && !catalog_open_top(vis) && vis->roofFront > vis->roofRear)
			kit_box(c, body, 0.0f, vis->roofY + 0.006f, 0.5f * (vis->roofFront + vis->roofRear), w * 0.58f, 0.005f,
				(vis->roofFront - vis->roofRear) * 0.42f, dark, carbon, flags);
	}
}

/* "flags" mirrors the whole car for the workshop floor. */
static void add_car(Ctx *c, int flags)
{
	const F3DSView *v = c->v;
	const F3DSCarVisual *vis = catalog_visual(v->carId);
	const F3DSCarMesh *cm = car_mesh(c, v->carId);
	float rgb[3], paint[4], rim[4];
	catalog_paint_color(v->paint, rgb);
	const F3DSMaterial bodyMaterial = finish_paint(v->paint, rgb);
	tint3(paint, rgb);
	catalog_rim_color(v->rim, rgb);
	tint3(rim, rgb);
	const float night = v->garageScene ? 0.0f : c->day.night;
	const float lampsOn = night > 0.3f ? 1.0f : 0.78f;
	const F3DSVehicleState *hurt = v->showDamage && v->state && !v->garageScene ? v->state : NULL;
	const float headOk = hurt ? damage_headlights(hurt) : 1.0f, tailOk = hurt ? damage_taillights(hurt) : 1.0f;
	/* A broken lamp is dark glass, not a light. */
	const float headLevel = lampsOn * (0.06f + 0.94f * headOk);
	const float heads[4] = { headLevel, headLevel, headLevel, 1.0f };
	const float rearLevel = v->braking ? 1.0f : night > 0.3f ? 0.75f : 0.45f;
	const float tailLevel = rearLevel * (0.06f + 0.94f * tailOk);
	const float tails[4] = { tailLevel, tailLevel, tailLevel, 1.0f };
	/* Cracked glass turns milky. */
	const float crack = hurt ? damage_glass(hurt) : 0.0f;
	float cracked[4];
	for (int i = 0; i < 3; ++i)
		cracked[i] = 1.0f + 0.9f * crack; /* brighter than the clear glass */
	cracked[3] = 1.0f;


	/* Wheels and body share the rigid body's position and orientation. */
	C3D_Mtx base;
	pose(&base, c, v->pos, quat_basis(v->orient));
	if (flags & F3DS_DRAW_MIRRORED) {
		/* Reflected in the floor plane y = 0. */
		C3D_Mtx mirror, copy;
		Mtx_Identity(&mirror);
		mirror.r[1].y = -1.0f;
		mirror.r[1].w = -2.0f * v->eye.y;
		Mtx_Copy(&copy, &base);
		Mtx_Multiply(&base, &mirror, &copy);
	}

	if (v->cockpit) {
		/* Rigidly attached to the fixed cockpit camera. */
		add_static(c, F3DS_MAT_PAINT, cm->cockpitPaint, &base, paint, flags);
		add_static(c, F3DS_MAT_TRIM, cm->cockpitTrim, &base, WHITE, flags);
		add_static(c, F3DS_MAT_EMISSIVE, cm->cockpitGlow, &base, WHITE, flags);

		const float wheelTurn = v->def->maxSteerAngle > 0.01f ?
			clampf(v->state->steerAngle / v->def->maxSteerAngle, -1.0f, 1.0f) * 2.1f : 0.0f;
		C3D_Mtx model;
		Mtx_Copy(&model, &base);
		Mtx_Translate(&model, vis->seatX, vis->eyeY + F3DS_STEERING_Y, vis->eyeZ + F3DS_STEERING_Z, true);
		Mtx_RotateX(&model, F3DS_STEERING_TILT, true);
		Mtx_RotateZ(&model, -wheelTurn, true); /* left turn is anticlockwise */
		add_static(c, F3DS_MAT_TRIM, cm->steering, &model, WHITE, flags);

		const float value[2] = {
			clampf(fabsf(v->state->speed) * 3.6f / SPEED_DIAL_MAX_KMH, 0.0f, 1.0f),
			clampf(v->state->rpm / fmaxf(v->def->maxRpm * 1.02f, 1.0f), 0.0f, 1.0f)
		};
		for (int dial = 0; dial < 2; ++dial) {
			Mtx_Copy(&model, &base);
			Mtx_Translate(&model, vis->seatX + (dial ? -F3DS_DIAL_OFFSET_X : F3DS_DIAL_OFFSET_X),
				vis->eyeY + F3DS_DIAL_Y, vis->eyeZ + F3DS_DIAL_Z, true);
			Mtx_RotateZ(&model, -0.75f * F3DS_PI + 1.5f * F3DS_PI * value[dial], true);
			Mtx_Scale(&model, F3DS_DIAL_RADIUS * 0.82f, F3DS_DIAL_RADIUS * 0.82f, 1.0f);
			add_static(c, F3DS_MAT_EMISSIVE, c->m->needle, &model, WHITE, flags);
		}
		return;
	}

	C3D_Mtx body;
	body_matrix(c, &base, &body);
	const int dents = v->showDamage && v->state && !v->garageScene ? v->state->dentCount : 0;
	add_bodywork(c, bodyMaterial, cm->paint, &body, paint, flags, dents);
	if (paint_vinyl(v->paint) > 0 && paint_vinyl(v->paint) < F3DS_VINYL_COUNT) {
		float vrgb[3], vtint[4];
		look_vinyl_color(paint_vinyl_color(v->paint), vrgb);
		tint3(vtint, vrgb);
		add_static(c, F3DS_MAT_TRIM, cm->vinyl[paint_vinyl(v->paint)], &body, vtint, flags);
	}
	add_bodykit(c, vis, v->def, paint_bodykit(v->paint), &body, paint, flags);
	add_tuning_parts(c, vis, v->def, v->carId, paint_bodykit(v->paint), &body, paint, flags);
	add_bodywork(c, F3DS_MAT_TRIM, cm->trim, &body, WHITE, flags, dents);
	add_bodywork(c, F3DS_MAT_GLASS, cm->glass, &body, crack > 0.0f ? cracked : WHITE, flags, dents);
	add_bodywork(c, F3DS_MAT_EMISSIVE, cm->heads, &body, heads, flags, dents);
	add_bodywork(c, F3DS_MAT_EMISSIVE, cm->tails, &body, tails, flags, dents);

	const float width = v->outlines ? ink_width(c, v->pos) : 0.0f;
	for (int axle = 0; axle < 2; ++axle)
		for (int side = -1; side <= 1; side += 2) {
			C3D_Mtx model;
			wheel_matrix(c, &base, axle, side, &model);
			add_static(c, F3DS_MAT_TRIM, c->m->tyre, &model, WHITE, flags);
			add_static(c, F3DS_MAT_RIM, rim_mesh(c->m, v->carId), &model, rim, flags);
			if (v->outlines) {
				/* The tyre's unit axes are scaled to its size. */
				F3DSWheelSpot spot;
				catalog_wheel(v->carId, v->def, axle, &spot);
				Mtx_Scale(&model, 1.0f + width / fmaxf(spot.halfWidth, 0.05f),
					1.0f + width / fmaxf(spot.radius, 0.1f),
					1.0f + width / fmaxf(spot.radius, 0.1f));
				add_static(c, F3DS_MAT_OUTLINE, c->m->tyre, &model, INK_BLACK, flags);
			}
		}
	if (v->outlines)
		add_body_outline(c, cm, &body, width, flags);
}

/* Matrix that flattens the model onto the ground plane (normal "n", through "at")
 * along the light direction "l" (towards the sun). */
static void shadow_flat(const Ctx *c, FVec3 n, FVec3 l, FVec3 at, C3D_Mtx *flat)
{
	const float facing = fvec3_dot(n, l);
	const FVec3 g = fvec3_sub(at, c->v->eye);
	const float k = fvec3_dot(n, g) / facing;
	Mtx_Identity(flat);
	flat->r[0].x = 1.0f - l.x * n.x / facing; flat->r[0].y = -l.x * n.y / facing; flat->r[0].z = -l.x * n.z / facing;
	flat->r[1].x = -l.y * n.x / facing; flat->r[1].y = 1.0f - l.y * n.y / facing; flat->r[1].z = -l.y * n.z / facing;
	flat->r[2].x = -l.z * n.x / facing; flat->r[2].y = -l.z * n.y / facing; flat->r[2].z = 1.0f - l.z * n.z / facing;
	flat->r[0].w = l.x * k;
	flat->r[1].w = l.y * k;
	flat->r[2].w = l.z * k;
}

/* Soft edge of a cast shadow: the same silhouette seen from a sun that is a little
 * to either side, drawn after the core with less and less opacity. The shadow draws
 * once per pixel (stencil), so only the fringe outside the core shows. */
static void shadow_penumbra(Ctx *c, FVec3 n, FVec3 at, const C3D_Mtx *body, F3DSRange paint, const float tint[4])
{
	/* Rings of the soft edge by level: the finest is eight directions on three
	 * rings, each ring fainter and wider than the one inside it. */
	static const float spread[4][3] = { { 0, 0, 0 }, { 0.10f, 0, 0 }, { 0.07f, 0.16f, 0 }, { 0.04f, 0.09f, 0.17f } };
	static const float strength[4][3] = { { 0, 0, 0 }, { 0.45f, 0, 0 }, { 0.55f, 0.28f, 0 }, { 0.62f, 0.40f, 0.20f } };
	const int level = c->v->shadowSoft < 3 ? c->v->shadowSoft : 3;
	const int rings = level == 0 ? 0 : level == 1 ? 1 : level == 2 ? 2 : 3, dirs = level == 3 ? 8 : 4;
	const FVec3 l = c->light;
	/* Horizontal axes across and along the light. */
	FVec3 across = fvec3_cross(fvec3(0.0f, 1.0f, 0.0f), l);
	if (!rings || fvec3_len(across) < 0.05f)
		return;
	across = fvec3_normalize(across);
	const FVec3 along = fvec3_normalize(fvec3_cross(across, fvec3(0.0f, 1.0f, 0.0f)));
	for (int ring = 0; ring < rings; ++ring)
		for (int k = 0; k < dirs; ++k) {
			const float sign = (k & 1) ? -1.0f : 1.0f;
			FVec3 dir = k < 2 ? across : along;
			if (k >= 4)
				dir = fvec3_normalize(fvec3_add(across, fvec3_scale(along, (k & 2) ? -1.0f : 1.0f)));
			const FVec3 lj = fvec3_normalize(fvec3_add(l, fvec3_scale(dir, sign * spread[level][ring])));
			if (fvec3_dot(n, lj) < 0.15f)
				continue;
			C3D_Mtx flat, projected;
			shadow_flat(c, n, lj, at, &flat);
			Mtx_Multiply(&projected, &flat, body);
			const float soft[4] = { tint[0], tint[1], tint[2], tint[3] * strength[level][ring] };
			add_static(c, F3DS_MAT_CAR_SHADOW, paint, &projected, soft, 0);
		}
}

static void add_car_shadows(Ctx *c)
{
	const F3DSView *v = c->v;
	if (!v->shadows)
		return;
	const F3DSCarVisual *vis = catalog_visual(v->carId);
	const F3DSCarMesh *cm = car_mesh(c, v->carId);
	const float ground = v->garageScene ? 0.0f : v->groundY;
	const FVec3 n = v->garageScene ? fvec3(0.0f, 1.0f, 0.0f) : v->groundNormal;

	/* Contact shadow, shrinking and fading as the car rises: a wide faint one under
	 * a tighter, darker one, like light blocked between the floor and the underbody. */
	const float height = fmaxf(v->pos.y - ground, 0.0f);
	const float size = clampf(1.0f - height * 0.06f, 0.35f, 1.0f);
	const float wide[4] = { 0.0f, 0.0f, 0.0f, 0.34f * size };
	const float tight[4] = { 0.0f, 0.0f, 0.0f, 0.42f * size };
	C3D_Mtx model;
	pose(&model, c, fvec3(v->pos.x, ground + 0.07f, v->pos.z), basis_from_up(v->yaw, n));
	Mtx_Scale(&model, (vis->halfWidth + 0.55f) * size, 1.0f, (vis->halfLength + 0.50f) * size);
	add_static(c, F3DS_MAT_BLOB, c->m->blob, &model, wide, 0);
	pose(&model, c, fvec3(v->pos.x, ground + 0.075f, v->pos.z), basis_from_up(v->yaw, n));
	Mtx_Scale(&model, (vis->halfWidth + 0.15f) * size, 1.0f, (vis->halfLength + 0.10f) * size);
	add_static(c, F3DS_MAT_BLOB, c->m->blob, &model, tight, 0);

	/* The silhouette cast by the sun on the ground plane. */
	const float facing = fvec3_dot(n, c->light);
	if (v->garageScene || v->cockpit || c->inTunnel || c->day.shadow < 0.02f || facing < 0.2f)
		return;
	const FVec3 groundPoint = fvec3(v->pos.x, ground + 0.09f, v->pos.z);
	C3D_Mtx flat, base, body;
	shadow_flat(c, n, c->light, groundPoint, &flat);
	pose(&base, c, v->pos, quat_basis(v->orient));
	body_matrix(c, &base, &body);
	const float cool = v->atmosphere >= 1 ? 0.5f : 0.0f;
	const float tint[4] = { c->day.shade[0] * cool, c->day.shade[1] * cool, c->day.shade[2] * cool, c->day.shadow };
	C3D_Mtx projected;
	Mtx_Multiply(&projected, &flat, &body);
	add_static(c, F3DS_MAT_CAR_SHADOW, cm->hull, &projected, tint, 0);
	for (int axle = 0; axle < 2; ++axle)
		for (int side = -1; side <= 1; side += 2) {
			C3D_Mtx wheel;
			wheel_matrix(c, &base, axle, side, &wheel);
			Mtx_Multiply(&projected, &flat, &wheel);
			add_static(c, F3DS_MAT_CAR_SHADOW, c->m->tyre, &projected, tint, 0);
		}
	shadow_penumbra(c, n, groundPoint, &body, cm->hull, tint);
}

/* ------------------------------------------------------------------ sky -- */

/* A unit square facing the camera at the given direction. */
static void celestial(Ctx *c, FVec3 dir, float radius, F3DSRange range, const float tint[4])
{
	const FVec3 z = fvec3_normalize(dir);
	const FVec3 x = fvec3_normalize(fvec3_cross(fabsf(z.y) > 0.99f ? fvec3(0, 0, 1) : fvec3(0, 1, 0), z));
	const F3DSBasis b = { fvec3_scale(x, radius), fvec3_scale(fvec3_cross(z, x), radius), z };
	C3D_Mtx model;
	pose(&model, c, fvec3_add(c->v->eye, fvec3_scale(z, c->skyRadius * 0.9f)), b);
	add_static(c, F3DS_MAT_SPRITE, range, &model, tint, 0);
}

/* A soft streak of light starting at the sun: "angle" turns it about the
 * line of sight, "length" and "width" are in sky radii. */
static void celestial_ray(Ctx *c, FVec3 dir, float angle, float length, float width, const float tint[4])
{
	const FVec3 z = fvec3_normalize(dir);
	const FVec3 x = fvec3_normalize(fvec3_cross(fabsf(z.y) > 0.99f ? fvec3(0, 0, 1) : fvec3(0, 1, 0), z));
	const FVec3 y = fvec3_cross(z, x);
	const float ca = cosf(angle), sa = sinf(angle);
	const FVec3 ex = fvec3_add(fvec3_scale(x, ca), fvec3_scale(y, sa));
	const FVec3 ey = fvec3_sub(fvec3_scale(y, ca), fvec3_scale(x, sa));
	const float r = c->skyRadius;
	const F3DSBasis b = { fvec3_scale(ex, r * width), fvec3_scale(ey, r * length), z };
	C3D_Mtx model;
	pose(&model, c, fvec3_add(fvec3_add(c->v->eye, fvec3_scale(z, r * 0.9f)), fvec3_scale(ey, r * length * 0.9f)), b);
	add_static(c, F3DS_MAT_SPRITE, c->m->glow, &model, tint, 0);
}

/* Light shafts and lens flare around a low sun, as additive sprites. */
static void add_sun_effects(Ctx *c)
{
	const F3DSView *v = c->v;
	const F3DSDaylight *d = &c->day;
	if (v->atmosphere < 1 || v->garageScene || c->inTunnel || d->sun.y < 0.0f)
		return;
	const float clear = 1.0f - v->cloud * 0.85f - v->rain * 0.4f;
	if (clear <= 0.05f)
		return;
	/* A wide veil of scattered light around the sun, strongest when it is low. */
	const float veil = clear * (0.20f + 0.34f * d->golden);
	const float warm[4] = { d->glow[0], d->glow[1], d->glow[2], veil };
	celestial(c, d->sun, c->skyRadius * (0.62f + 0.35f * d->golden), c->m->glow, warm);
	if (v->atmosphere < 2)
		return;

	/* Is the sun in front of the camera? */
	FVec3 look = fvec3_normalize(fvec3_sub(v->target, v->eye));
	const float facing = fvec3_dot(look, d->sun);
	if (facing < 0.25f)
		return;
	const float seen = smoothstepf((facing - 0.25f) / 0.5f);
	/* Streaks fan out from the sun, turning slowly with the camera's roll. */
	const float shaft = clear * seen * (0.10f + 0.22f * d->golden);
	for (int i = 0; i < 7; ++i) {
		const float angle = (float)i * (F3DS_PI / 7.0f) + 0.35f * sinf((float)i * 2.3f);
		const float len = 0.32f + 0.18f * (float)((i * 5) % 7) / 6.0f;
		const float ray[4] = { d->glow[0], d->glow[1], d->glow[2], shaft * (0.55f + 0.45f * sinf((float)i * 1.7f + 1.0f)) };
		celestial_ray(c, d->sun, angle, len, 0.035f, ray);
		celestial_ray(c, d->sun, angle + F3DS_PI, len, 0.035f, ray);
	}
	/* Lens flare: ghosts on the line from the sun through the middle of the picture. */
	const float flare = clear * seen * 0.10f * (0.5f + d->golden);
	static const float pos[3] = { 0.30f, 0.58f, 0.85f };
	static const float size[3] = { 0.035f, 0.055f, 0.03f };
	static const float tintRGB[3][3] = { { 1.0f, 0.75f, 0.4f }, { 0.5f, 0.9f, 1.0f }, { 1.0f, 0.5f, 0.6f } };
	for (int i = 0; i < 3; ++i) {
		const FVec3 g = fvec3_normalize(fvec3_add(fvec3_scale(d->sun, 1.0f - pos[i]), fvec3_scale(look, pos[i])));
		const float col[4] = { tintRGB[i][0], tintRGB[i][1], tintRGB[i][2], flare };
		celestial(c, g, c->skyRadius * size[i], c->m->glow, col);
	}
}

static void add_sky(Ctx *c)
{
	const F3DSDaylight *d = &c->day;
	C3D_Mtx model;
	place(&model, c, c->v->eye.x, c->v->eye.y, c->v->eye.z);
	Mtx_Scale(&model, c->skyRadius, c->skyRadius, c->skyRadius);
	F3DSDraw *dome = add(c, F3DS_MAT_SKY, F3DS_BUF_STATIC, c->m->sky, &model, WHITE, 0);
	if (dome) {
		/* The colour gradient is a "light" from straight above. */
		dome->sunDir[0] = 0.0f;
		dome->sunDir[1] = 1.0f;
		dome->sunDir[2] = 0.0f;
	}
	if (d->night > 0.05f) {
		const float stars[4] = { 1.0f, 1.0f, 1.0f, d->night * (1.0f - c->v->cloud) };
		add_static(c, F3DS_MAT_STARS, c->m->stars, &model, stars, 0);
	}
	if (d->sun.y > -0.08f) {
		const float halo[4] = { clampf(d->sunColor[0] + 0.2f, 0, 1), clampf(d->sunColor[1] + 0.1f, 0, 1),
			clampf(d->sunColor[2], 0, 1), 0.40f * (1.0f - c->v->cloud) };
		const float disc[4] = { 1.0f, clampf(d->sunColor[1] + 0.3f, 0, 1), clampf(d->sunColor[2] + 0.2f, 0, 1),
			1.0f - 0.95f * c->v->cloud };
		/* A low sun blooms wider. */
		const float bloom = c->v->lightLevel >= 2 ? 1.0f + 0.9f * clampf(1.0f - d->sun.y / 0.35f, 0.0f, 1.0f) : 1.0f;
		celestial(c, d->sun, c->skyRadius * 0.22f * bloom, c->m->glow, halo);
		celestial(c, d->sun, c->skyRadius * 0.065f, c->m->sunDisc, disc);
		add_sun_effects(c);
	}
	if (d->night > 0.05f && d->moon.y > -0.05f) {
		const float moon[4] = { 0.78f, 0.84f, 0.98f, d->night * 0.9f * (1.0f - c->v->cloud) };
		celestial(c, d->moon, c->skyRadius * 0.038f, c->m->sunDisc, moon);
	}

	/* Low clouds, and a thinner, higher sheet moving the other way. */
	const int layers = c->v->clouds < 0 ? 0 : c->v->clouds > 2 ? 2 : c->v->clouds;
	for (int layer = 0; layer < layers; ++layer) {
		const float high = layer == 1 ? 1.9f : 1.0f;
		place(&model, c, c->v->eye.x, c->v->eye.y + CLOUD_HEIGHT * high, c->v->eye.z);
		Mtx_Scale(&model, CLOUD_RADIUS * high, 1.0f, CLOUD_RADIUS * high);
		const float cloud[4] = {
			clampf(d->horizon[0] * 0.45f + d->sunColor[0] * 0.55f + d->ambient[0] * 0.2f, 0, 1),
			clampf(d->horizon[1] * 0.45f + d->sunColor[1] * 0.55f + d->ambient[1] * 0.2f, 0, 1),
			clampf(d->horizon[2] * 0.45f + d->sunColor[2] * 0.55f + d->ambient[2] * 0.2f, 0, 1),
			(0.90f - 0.50f * d->night) * (layer == 1 ? 0.55f : 1.0f) };
		F3DSDraw *clouds = add(c, F3DS_MAT_CLOUDS, F3DS_BUF_STATIC, c->m->clouds, &model, cloud, 0);
		if (clouds) {
			/* The layer drifts and stays fixed over the ground. */
			const float perMetre = (layer == 1 ? 1.5f : 2.4f) / (CLOUD_RADIUS * high);
			const float way = layer == 1 ? -1.0f : 1.0f;
			if (layer == 1) {
				clouds->uv[0] *= 0.62f;
				clouds->uv[1] *= 0.62f;
			}
			clouds->uv[2] = fmodf(c->v->eye.x * perMetre + way * c->v->time * 0.004f, 1.0f);
			clouds->uv[3] = fmodf(c->v->eye.z * perMetre + way * c->v->time * 0.0015f, 1.0f);
		}
	}
}

/* --------------------------------------------------------------- island -- */

typedef struct {
	const F3DSSlot *slot;
	int index;
	float distance;
	uint8_t quads;      /* visible quadrants */
	uint8_t shadows;    /* quadrants close enough for shadows */
	uint8_t outlines;   /* quadrants close enough for outlines */
} Shown;

#define SHOWN_MAX STREAM_SLOTS_MAX

static void sector_model(const Ctx *c, const F3DSSectorMesh *m, C3D_Mtx *model)
{
	place(model, c, m->ox, 0.0f, m->oz);
}

/* Adds one part of every shown sector, merging neighbouring ranges. */
static void add_part(Ctx *c, const Shown *shown, int count, int part, F3DSMaterial material,
	const float tint[4])
{
	for (int i = 0; i < count; ++i) {
		const F3DSSectorMesh *m = &shown[i].slot->mesh;
		const uint8_t mask = part == SPART_SHADOW ? shown[i].shadows :
			(part == SPART_OUTLINE || part == SPART_INK) ? shown[i].outlines : shown[i].quads;
		if (!mask)
			continue;
		C3D_Mtx model;
		sector_model(c, m, &model);
		F3DSRange list[SECTOR_QUADS + SECTOR_HOLES_MAX + 1];
		int pieces = 0;
		for (int q = 0, h = 0; q < SECTOR_QUADS; ++q) {
			if (!(mask >> q & 1))
				continue;
			F3DSRange r = part < 0 ? m->quad[q].terrain : m->quad[q].part[part];
			if (part < 0) {
				/* The shared terrain pattern, around the holes. */
				const uint32_t end = r.start + r.count;
				for (; h < m->holeCount && m->hole[h] < end; ++h) {
					if (m->hole[h] < r.start)
						continue;
					if (m->hole[h] > r.start)
						list[pieces++] = (F3DSRange){ r.start, m->hole[h] - r.start };
					r.start = m->hole[h] + 6u;
				}
				r.count = end - r.start;
			}
			if (r.count)
				list[pieces++] = r;
		}
		F3DSRange run = { 0, 0 };
		for (int k = 0; k <= pieces; ++k) {
			const F3DSRange r = k < pieces ? list[k] : (F3DSRange){ 0, 0 };
			if (r.count && run.count && run.start + run.count == r.start) {
				run.count += r.count;
				continue;
			}
			if (run.count) {
				F3DSDraw *d = add(c, material, F3DS_BUF_SLOT + shown[i].index, run, &model, tint,
					part < 0 ? F3DS_DRAW_INDEXED : 0);
				if (d && part == SPART_WATER) {
					/* Ripples drifting across the surface. */
					d->uv[0] = d->uv[1] = SEA_REPEATS / F3DS_UV_ONE;
					d->uv[2] = fmodf(c->v->time * 0.021f, 1.0f);
					d->uv[3] = fmodf(c->v->time * 0.013f, 1.0f);
				}
			}
			run = r;
		}
	}
}

static int choose_sectors(Ctx *c, Shown *shown, uint8_t covered[WORLD_SECTORS_MAX * WORLD_SECTORS_MAX])
{
	const F3DSStream *stream = c->stream;
	const F3DSView *v = c->v;
	const float keep = v->lodNear + LOD0_KEEP_MARGIN;
	const float mid = fmaxf(v->lodMid, v->lodNear) + 120.0f;
	int count = 0;
	memset(covered, 0, WORLD_SECTORS_MAX * WORLD_SECTORS_MAX);
	for (int i = 0; i < stream->slots0 + stream->slots1; ++i) {
		const F3DSSlot *slot = &stream->slot[i];
		if (!slot->ready)
			continue;
		const F3DSSectorMesh *m = &slot->mesh;
		const float distance = stream_sector_distance(stream->world, v->eye.x, v->eye.z, m->sx, m->sz);
		const F3DSSlot *other = stream_find(stream, m->sx, m->sz,
			m->lod == SECTOR_LOD0 ? SECTOR_LOD1 : SECTOR_LOD0);
		/* Which of the two levels represents this sector? */
		if (m->lod == SECTOR_LOD0) {
			if (distance > keep && (other || distance > mid))
				continue;
		} else {
			if ((other && distance <= keep) || distance > mid)
				continue;
		}
		covered[m->sz * stream->world->sectors + m->sx] = 1;
		Shown s = { slot, i, distance, 0, 0, 0 };
		for (int q = 0; q < SECTOR_QUADS; ++q) {
			const F3DSQuad *quad = &m->quad[q];
			const FVec3 p = fvec3_sub(fvec3(m->ox + quad->cx, quad->cy, m->oz + quad->cz), v->eye);
			if (visible(c, p, quad->radius)) {
				s.quads |= (uint8_t)(1u << q);
				if (m->lod == SECTOR_LOD0 && fvec3_len(p) - quad->radius < F3DS_OUTLINE_RANGE)
					s.outlines |= (uint8_t)(1u << q);
			}
			/* Shadows may reach into view from just outside it. */
			if (m->lod == SECTOR_LOD0 && fvec3_len(p) - quad->radius < F3DS_SHADOW_RANGE &&
			    visible(c, p, quad->radius + 25.0f))
				s.shadows |= (uint8_t)(1u << q);
		}
		if (!s.quads && !s.shadows)
			continue;
		/* Near sectors first: they hide the most. */
		int at = count++;
		while (at > 0 && shown[at - 1].distance > distance) {
			shown[at] = shown[at - 1];
			--at;
		}
		shown[at] = s;
	}
	return count;
}

static void add_far(Ctx *c, const uint8_t covered[WORLD_SECTORS_MAX * WORLD_SECTORS_MAX])
{
	float ground[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
	if (season_active(&c->v->season))
		memcpy(ground, c->v->season.ground, 3 * sizeof(float));
	const F3DSFarMesh *far = stream_far(c->stream);
	if (!far)
		return;
	const F3DSWorld *w = c->stream->world;
	const int sectors = w->sectors * w->sectors;
	C3D_Mtx model;
	place(&model, c, 0.0f, 0.0f, 0.0f);
	F3DSRange run = { 0, 0 };
	const float limit = c->far;
	for (int s = 0; s <= sectors; ++s) {
		F3DSRange r = { 0, 0 };
		if (s < sectors && !covered[s] && far->sector[s].count) {
			const int sx = s % w->sectors, sz = s / w->sectors;
			const FVec3 p = fvec3_sub(fvec3((sx + 0.5f) * WORLD_SECTOR - w->half, far->cy[s],
				(sz + 0.5f) * WORLD_SECTOR - w->half), c->v->eye);
			if (stream_sector_distance(w, c->v->eye.x, c->v->eye.z, sx, sz) < limit &&
			    visible(c, p, far->radius[s]))
				r = far->sector[s];
		}
		if (r.count && run.count && run.start + run.count == r.start) {
			run.count += r.count;
			continue;
		}
		if (run.count)
			add(c, F3DS_MAT_TERRAIN, F3DS_BUF_FAR, run, &model, ground, F3DS_DRAW_INDEXED);
		run = r;
	}
}

static void add_parked(Ctx *c, const Shown *shown, int count)
{
	int drawn = 0;
	for (int i = 0; i < count; ++i) {
		const F3DSSectorMesh *m = &shown[i].slot->mesh;
		for (int k = 0; k < m->parkedCount && drawn < F3DS_PARKED_DRAWN; ++k) {
			const F3DSParked *p = &m->parked[k];
			const FVec3 rel = fvec3_sub(fvec3(p->x, p->y + 0.8f, p->z), c->v->eye);
			if (fvec3_len(rel) > F3DS_PARKED_RANGE || !visible(c, rel, 3.2f))
				continue;
			const F3DSCarMesh *cm = car_mesh(c, p->car);
			float rgb[3], paint[4];
			catalog_paint_color(p->paint, rgb);
			if (p->wreck) { /* rust and dust over the old paint */
				rgb[0] = rgb[0] * 0.35f + 0.38f * 0.65f;
				rgb[1] = rgb[1] * 0.35f + 0.24f * 0.65f;
				rgb[2] = rgb[2] * 0.35f + 0.15f * 0.65f;
			}
			tint3(paint, rgb);
			C3D_Mtx model;
			place(&model, c, p->x, p->y - (p->wreck ? 0.05f : 0.0f), p->z);
			Mtx_RotateY(&model, p->yaw, true);
			if (p->wreck)
				Mtx_RotateZ(&model, 0.045f, true);
			add_static(c, F3DS_MAT_PAINT, cm->paint, &model, paint, 0);
			add_static(c, F3DS_MAT_TRIM, cm->trim, &model, WHITE, 0);
			add_static(c, F3DS_MAT_GLASS, cm->glass, &model, WHITE, 0);
			add_static(c, F3DS_MAT_TRIM, cm->parkedWheels, &model, WHITE, 0);
			if (c->v->outlines && fvec3_len(rel) < F3DS_PARKED_OUTLINE_RANGE)
				add_body_outline(c, cm, &model, ink_width(c, fvec3(p->x, p->y, p->z)), 0);
			++drawn;
		}
	}
}


#define OTHERS_RANGE 220.0f
#define OTHERS_DETAIL 75.0f
#define OTHERS_SHADOW 70.0f

/* Traffic, opponents and the ghost: whole cars at their own pose. */
static void add_others(Ctx *c)
{
	const F3DSView *v = c->v;
	for (int i = 0; i < v->otherCount && i < OTHERS_MAX; ++i) {
		const F3DSOtherCar *o = &v->others[i];
		const FVec3 at = fvec3(o->pos.x, o->pos.y + road_deck_lift(0), o->pos.z);
		const FVec3 rel = fvec3_sub(fvec3(at.x, at.y + 0.8f, at.z), v->eye);
		const float dist = fvec3_len(rel);
		if (dist > OTHERS_RANGE || !visible(c, rel, 3.2f))
			continue;
		const int id = (unsigned)o->car < F3DS_CAR_COUNT ? o->car : 0;
		const F3DSCarVisual *vis = catalog_visual(id);
		const F3DSCarMesh *cm = car_mesh(c, id);
		F3DSVehicleDef def;
		catalog_def(id, &def);
		float rgb[3], paint[4], rim[4];
		catalog_paint_color(o->paint, rgb);
		const F3DSMaterial bodyMaterial = o->ghost ? F3DS_MAT_PAINT : finish_paint(o->paint, rgb);
		if (o->ghost) {
			rgb[0] = 0.75f; rgb[1] = 0.92f; rgb[2] = 1.0f;
		}
		tint3(paint, rgb);
		catalog_rim_color(o->rim, rgb);
		tint3(rim, rgb);
		const float night = c->day.night;
		const float lamps = night > 0.3f ? 1.0f : 0.5f;
		const float heads[4] = { lamps, lamps, lamps, 1.0f };
		const float rear = o->braking ? 1.0f : night > 0.3f ? 0.7f : 0.4f;
		const float tails[4] = { rear, rear, rear, 1.0f };
		C3D_Mtx base;
		pose(&base, c, at, quat_basis(o->orient));
		add_static(c, bodyMaterial, cm->paint, &base, paint, 0);
		if (!o->ghost && dist < OTHERS_DETAIL) {
			if (paint_vinyl(o->paint) > 0 && paint_vinyl(o->paint) < F3DS_VINYL_COUNT) {
				float vrgb[3], vtint[4];
				look_vinyl_color(paint_vinyl_color(o->paint), vrgb);
				tint3(vtint, vrgb);
				add_static(c, F3DS_MAT_TRIM, cm->vinyl[paint_vinyl(o->paint)], &base, vtint, 0);
			}
			add_bodykit(c, vis, &def, paint_bodykit(o->paint), &base, paint, 0);
		}
		add_static(c, F3DS_MAT_TRIM, cm->trim, &base, WHITE, 0);
		add_static(c, F3DS_MAT_GLASS, cm->glass, &base, WHITE, 0);
		add_static(c, F3DS_MAT_EMISSIVE, cm->heads, &base, heads, 0);
		add_static(c, F3DS_MAT_EMISSIVE, cm->tails, &base, tails, 0);
		const float width = v->outlines && dist < OTHERS_DETAIL ? ink_width(c, at) : 0.0f;
		for (int axle = 0; axle < 2; ++axle)
			for (int side = -1; side <= 1; side += 2) {
				C3D_Mtx model;
				Mtx_Copy(&model, &base);
				F3DSWheelSpot spot;
				catalog_wheel(id, &def, axle, &spot);
				Mtx_Translate(&model, side * spot.x, spot.radius, spot.z, true);
				if (axle == 0)
					Mtx_RotateY(&model, o->steer, true);
				Mtx_RotateX(&model, o->wheelRot, true);
				Mtx_Scale(&model, spot.halfWidth, spot.radius, spot.radius);
				add_static(c, F3DS_MAT_TRIM, c->m->tyre, &model, WHITE, 0);
				if (dist < OTHERS_DETAIL)
					add_static(c, F3DS_MAT_RIM, rim_mesh(c->m, id), &model, rim, 0);
			}
		if (width > 0.0f)
			add_body_outline(c, cm, &base, width, 0);
		if (v->shadows && dist < 120.0f) {
			const F3DSBasis ob = quat_basis(o->orient);
			const float wide[4] = { 0.0f, 0.0f, 0.0f, 0.32f };
			const float tight[4] = { 0.0f, 0.0f, 0.0f, 0.40f };
			C3D_Mtx shade;
			pose(&shade, c, fvec3(at.x, at.y + 0.07f, at.z), basis_from_up(atan2f(ob.z.x, ob.z.z), ob.y));
			Mtx_Scale(&shade, vis->halfWidth + 0.55f, 1.0f, vis->halfLength + 0.50f);
			add_static(c, F3DS_MAT_BLOB, c->m->blob, &shade, wide, 0);
			pose(&shade, c, fvec3(at.x, at.y + 0.075f, at.z), basis_from_up(atan2f(ob.z.x, ob.z.z), ob.y));
			Mtx_Scale(&shade, vis->halfWidth + 0.15f, 1.0f, vis->halfLength + 0.10f);
			add_static(c, F3DS_MAT_BLOB, c->m->blob, &shade, tight, 0);
			/* The nearest cars also throw the sun's shadow, with a soft edge. */
			const FVec3 n = ob.y;
			if (dist < OTHERS_SHADOW && !o->ghost && !c->inTunnel && c->day.shadow >= 0.02f &&
			    fvec3_dot(n, c->light) >= 0.2f) {
				C3D_Mtx flat, projected;
				const FVec3 gp = fvec3(at.x, at.y + 0.09f, at.z);
				shadow_flat(c, n, c->light, gp, &flat);
				Mtx_Multiply(&projected, &flat, &base);
				const float cool = v->atmosphere >= 1 ? 0.5f : 0.0f;
				const float stint[4] = { c->day.shade[0] * cool, c->day.shade[1] * cool, c->day.shade[2] * cool,
					c->day.shadow };
				add_static(c, F3DS_MAT_CAR_SHADOW, cm->hull, &projected, stint, 0);
				if (dist < OTHERS_SHADOW * 0.5f)
					shadow_penumbra(c, n, gp, &base, cm->hull, stint);
			}
		}
	}
}

/* Tire tracks or particles, rebuilt in the vertex room of the scene. */
static void add_effects(Ctx *c, F3DSMaterial material)
{
	F3DSScene *s = c->s;
	const F3DSEffects *fx = c->v->effects;
	if (!fx || !s->fx || s->fxCount >= s->fxCapacity)
		return;
	F3DSBuilder b;
	mb_init(&b, s->fx, s->fxCapacity);
	b.count = s->fxCount;
	F3DSRange r = material == F3DS_MAT_MARK ? effects_mesh_marks(fx, &b, c->v->eye) :
		effects_mesh_particles(fx, &b, c->v->eye, c->right, c->up);
	/* Rain falls in the open only, and is drawn with the particles. */
	if (material == F3DS_MAT_PARTICLE && c->v->rain > 0.03f && !c->inTunnel && !c->v->garageScene) {
		const F3DSRange rain = (season_active(&c->v->season) && c->v->season.snowfall) ? effects_mesh_snow(&b, c->v->eye, c->right, c->v->time, c->v->rain) :
			effects_mesh_rain(&b, c->v->eye, c->right, c->v->time, c->v->rain);
		r.count += rain.count;
	}
	/* Speed lines at the edges of the view, in the open. */
	if (material == F3DS_MAT_PARTICLE && c->v->speedLines > 0.02f && !c->v->garageScene) {
		const FVec3 forward = fvec3_normalize(fvec3_sub(c->v->target, c->v->eye));
		const F3DSRange lines = effects_mesh_speedlines(&b, c->v->eye, forward, c->right, c->up,
			tanf(0.5f * c->v->fov), c->v->time, c->v->speedLines);
		r.count += lines.count;
	}
	/* Cinematic vignette, in the open and in the cockpit alike. */
	if (material == F3DS_MAT_PARTICLE && c->v->postFx > 0 && !c->v->garageScene) {
		const FVec3 forward = fvec3_normalize(fvec3_sub(c->v->target, c->v->eye));
		const F3DSRange vig = effects_mesh_vignette(&b, forward, c->right, c->up, tanf(0.5f * c->v->fov),
			400.0f / 240.0f, 0.55f * (float)c->v->postFx);
		r.count += vig.count;
	}
	s->fxCount = b.count;
	/* Both take the colour of the light of the hour. */
	float tint[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
	for (int i = 0; i < 3; ++i)
		tint[i] = clampf(c->day.ambient[i] + 0.6f * c->day.sunColor[i], 0.0f, 1.0f);
	/* Positions are already relative to the camera. */
	C3D_Mtx model;
	place(&model, c, c->v->eye.x, c->v->eye.y, c->v->eye.z);
	add(c, material, F3DS_BUF_FX, r, &model, tint, 0);
}

/* ---- trees drawn one by one: models close by, pictures further on. ---- */

#define TREE_BINS 256
#define TREE_BIN 2.0f

typedef void (*TreeVisit)(Ctx *c, const F3DSSectorMesh *m, const F3DSVertex *record, float distance, void *data);

/* Every listed tree of the shown quadrants that is in view. */
static void for_trees(Ctx *c, const Shown *shown, int count, TreeVisit visit, void *data)
{
	for (int i = 0; i < count; ++i) {
		const F3DSSectorMesh *m = &shown[i].slot->mesh;
		for (int q = 0; q < SECTOR_QUADS; ++q) {
			if (!(shown[i].quads >> q & 1))
				continue;
			const F3DSRange r = m->quad[q].part[SPART_TREES];
			for (uint32_t k = r.start; k < r.start + r.count; ++k) {
				const F3DSVertex *t = &shown[i].slot->data[k];
				const FVec3 p = fvec3_sub(fvec3(m->ox + t->x, t->y + t->v * 0.0005f, m->oz + t->z), c->v->eye);
				if (!visible(c, p, t->v * 0.0006f + t->u * 0.0006f))
					continue;
				visit(c, m, t, sqrtf(p.x * p.x + p.z * p.z), data);
			}
		}
	}
}

static void count_tree(Ctx *c, const F3DSSectorMesh *m, const F3DSVertex *t, float distance, void *data)
{
	(void)c;
	(void)m;
	(void)t;
	const int bin = (int)(distance / TREE_BIN);
	((uint32_t *)data)[bin < TREE_BINS ? bin : TREE_BINS - 1]++;
}

/* The distance within which at most "most" trees stand. */
static float tree_reach(const uint32_t bins[TREE_BINS], uint32_t most, float wanted)
{
	uint32_t n = 0;
	for (int i = 0; i < TREE_BINS && i * TREE_BIN < wanted; ++i) {
		n += bins[i];
		if (n > most)
			return i * TREE_BIN;
	}
	return wanted;
}

typedef struct { float near, mid, sun; } TreeDraw;

static void model_tree(Ctx *c, const F3DSSectorMesh *m, const F3DSVertex *t, int level, float shown)
{
	float width, height, yaw, tint3[3];
	int kind;
	trees_unpack(t, &width, &height, &yaw, &kind, tint3);
	C3D_Mtx model;
	place(&model, c, m->ox + t->x, t->y, m->oz + t->z);
	const float co = cosf(yaw), si = sinf(yaw);
	model.r[0].x = co * width;
	model.r[0].z = si * width;
	model.r[1].y = height;
	model.r[2].x = -si * width;
	model.r[2].z = co * width;
	const float tint[4] = { tint3[0], tint3[1], tint3[2], trees_dissolve(shown) };
	F3DSDraw *d = add(c, F3DS_MAT_TREE, F3DS_BUF_TREES, c->s->trees->model[kind][level], &model, tint, 0);
	if (d) {
		/* The wind turned into the model's axes; its x and z are in crown widths. */
		const float amp = 0.8f * wind_strength(c->v) / fmaxf(width, 0.5f);
		d->wind[0] = amp * (co * WIND_X - si * WIND_Z);
		d->wind[1] = amp * (si * WIND_X + co * WIND_Z);
		d->wind[2] = fmodf(c->v->time * 0.45f + (m->ox + t->x + m->oz + t->z) * 0.07f, 1.0f);
		d->wind[3] = 0.11f * width;
	}
}

static void draw_tree(Ctx *c, const F3DSSectorMesh *m, const F3DSVertex *t, float distance, void *data)
{
	const TreeDraw *d = data;
	const float f = F3DS_TREE_FADE;
	/* Each level dissolves in over the same stretch the one before dissolves out. */
	const float nearShown = (d->near + f - distance) / (2.0f * f);
	const float midShown = fminf((distance - (d->near - f)) / (2.0f * f), (d->mid + f - distance) / (2.0f * f));
	if (nearShown > 0.0f && c->s->treesNear < 2 * F3DS_TREES_NEAR_MAX) {
		model_tree(c, m, t, 0, nearShown);
		++c->s->treesNear;
	}
	if (midShown > 0.0f && c->s->treesMid < F3DS_TREES_MID_MAX + 2 * F3DS_TREES_NEAR_MAX) {
		model_tree(c, m, t, 1, midShown);
		++c->s->treesMid;
	}
}

static void picture_tree(Ctx *c, const F3DSSectorMesh *m, const F3DSVertex *t, float distance, void *data)
{
	const TreeDraw *d = data;
	const float shown = (distance - (d->mid - F3DS_TREE_FADE)) / (2.0f * F3DS_TREE_FADE);
	F3DSScene *s = c->s;
	if (shown <= 0.0f || s->treesFar >= F3DS_TREES_FAR_MAX || s->fxCount + 6u > s->fxCapacity)
		return;
	float width, height, yaw, tint[3];
	int kind;
	trees_unpack(t, &width, &height, &yaw, &kind, tint);
	const float fx = c->forward.x, fz = c->forward.z, len = fmaxf(hypotf(fx, fz), 1e-3f);
	const float hx = fx / len, hz = fz / len;
	/* Lit as a crown seen from here: half up, half towards the camera. */
	trees_picture(s->fx + s->fxCount, m->ox + t->x - c->v->eye.x, t->y - c->v->eye.y, m->oz + t->z - c->v->eye.z,
		width, height, kind, -hz, hx, -hx * 0.45f, 0.89f, -hz * 0.45f, tint, shown);
	s->fxCount += 6u;
	++s->treesFar;
}

static void add_trees(Ctx *c, const Shown *shown, int count)
{
	F3DSScene *s = c->s;
	s->treesNear = s->treesMid = s->treesFar = 0;
	if (!s->trees || !count)
		return;
	uint32_t bins[TREE_BINS] = { 0 };
	for_trees(c, shown, count, count_tree, bins);
	TreeDraw d;
	d.near = tree_reach(bins, F3DS_TREES_NEAR_MAX, c->v->treeNear);
	d.mid = fmaxf(tree_reach(bins, F3DS_TREES_NEAR_MAX + F3DS_TREES_MID_MAX, c->v->treeMid), d.near);
	for_trees(c, shown, count, draw_tree, &d);
	if (!s->fx)
		return;
	const uint32_t start = s->fxCount;
	for_trees(c, shown, count, picture_tree, &d);
	const F3DSRange r = { start, s->fxCount - start };
	if (r.count) {
		C3D_Mtx model;
		place(&model, c, c->v->eye.x, c->v->eye.y, c->v->eye.z);
		add(c, F3DS_MAT_TREE, F3DS_BUF_FX, r, &model, WHITE, 0);
	}
}

/* One patch of ground, stood on the plane of its cell and turned by quarter turns. */
static void flora_patch(Ctx *c, const F3DSFloraCell *cell, const float tint[4], float reach)
{
	const float x = ((float)cell->cx + 0.5f) * F3DS_FLORA_PATCH, z = ((float)cell->cz + 0.5f) * F3DS_FLORA_PATCH;
	const FVec3 p = fvec3_sub(fvec3(x, cell->y + 0.5f, z), c->v->eye);
	const float d = hypotf(p.x, p.z);
	if (d > reach || !visible(c, p, F3DS_FLORA_PATCH))
		return;
	/* The edge of the reach grows out of the ground instead of popping up. */
	const float grown = clampf((reach - d) / 7.0f, 0.05f, 1.0f);
	const float co = (cell->turn & 1) ? 0.0f : (cell->turn & 2) ? -1.0f : 1.0f;
	const float si = !(cell->turn & 1) ? 0.0f : (cell->turn & 2) ? -1.0f : 1.0f;
	C3D_Mtx model;
	place(&model, c, x, cell->y, z);
	model.r[0].x = co;
	model.r[0].z = si;
	model.r[2].x = -si;
	model.r[2].z = co;
	model.r[1].x = cell->slopeX * co - cell->slopeZ * si;
	model.r[1].y = grown;
	model.r[1].z = cell->slopeX * si + cell->slopeZ * co;
	const float t[4] = { tint[0] * cell->tint[0] * 0.01f, tint[1] * cell->tint[1] * 0.01f,
		tint[2] * cell->tint[2] * 0.01f, 1.0f };
	const int level = d < F3DS_FLORA_NEAR ? 0 : 1;
	F3DSRange r = c->s->flora->lib.patch[cell->type][level];
	const float share = c->v->grass >= 3 ? 1.0f : c->v->grass == 2 ? 0.7f : 0.45f;
	r.count = (uint32_t)((float)r.count * share / 12.0f) * 12u;
	F3DSDraw *draw = add(c, F3DS_MAT_FLORA, F3DS_BUF_FLORA, r, &model, t, 0);
	if (!draw)
		return;
	const float amp = wind_strength(c->v);
	draw->wind[0] = amp * (co * WIND_X - si * WIND_Z);
	draw->wind[1] = amp * (si * WIND_X + co * WIND_Z);
	draw->wind[2] = fmodf(c->v->time * 0.8f + (x + z) * 0.11f, 1.0f);
	draw->wind[3] = 0.23f;
	++c->s->floraPatches;
}

static void add_herds(Ctx *c, float dt)
{
	F3DSFlora *f = c->s->flora;
	const F3DSWorld *w = c->v->world;
	const int cx = (int)floorf(c->v->eye.x / F3DS_ANIMAL_CELL), cz = (int)floorf(c->v->eye.z / F3DS_ANIMAL_CELL);
	const float speed = c->v->state ? c->v->state->speed : 0.0f;
	for (int j = -2; j <= 2; ++j)
		for (int i = -2; i <= 2; ++i) {
			F3DSHerd *h = flora_herd(f, w, cx + i, cz + j);
			flora_scare(h, w, c->v->pos.x, c->v->pos.z, speed, dt);
			for (int k = 0; k < h->count; ++k) {
				const F3DSAnimal *a = &h->animal[k];
				const bool running = a->panic > 0.0f;
				float y = world_terrain_height(w, a->x, a->z);
				const FVec3 p = fvec3_sub(fvec3(a->x, y + 0.8f, a->z), c->v->eye);
				if (hypotf(p.x, p.z) > 110.0f || !visible(c, p, 2.0f))
					continue;
				if (running)
					y += 0.16f * fabsf(sinf(c->v->time * 11.0f + (float)k));
				/* Standing and looking around now and then, else grazing. */
				const bool graze = !running && ((int)(c->v->time * 0.17f) + k + cx + i) % 3 != 0;
				C3D_Mtx model;
				place(&model, c, a->x, y, a->z);
				const float co = cosf(a->yaw), si = sinf(a->yaw);
				model.r[0].x = co;
				model.r[0].z = si;
				model.r[2].x = -si;
				model.r[2].z = co;
				add(c, F3DS_MAT_FLORA, F3DS_BUF_FLORA, f->lib.animal[h->kind][graze], &model, WHITE, 0);
				++c->s->floraAnimals;
			}
		}
}

/* Two flocks in V formation, each circling its own place near the camera. */
static void add_birds(Ctx *c)
{
	if (c->day.night > 0.6f || c->v->rain > 0.4f)
		return;
	F3DSFlora *f = c->s->flora;
	const float size = 260.0f;
	const int cx = (int)floorf(c->v->eye.x / size), cz = (int)floorf(c->v->eye.z / size);
	for (int flock = 0; flock < 2; ++flock) {
		const uint32_t h = (uint32_t)(cx + flock) * 73856093u ^ (uint32_t)(cz - flock) * 19349663u;
		const float ax = ((float)(cx + flock) + 0.5f) * size, az = ((float)cz + 0.2f + 0.6f * (float)flock) * size;
		const float turn = c->v->time * 0.16f + (float)(h % 628u) * 0.01f, radius = 55.0f;
		const float x = ax + cosf(turn) * radius, z = az + sinf(turn) * radius;
		const float y = world_terrain_height(c->v->world, ax, az) + 24.0f + (float)(h % 17u);
		/* Flying along the circle. */
		const float hx = -sinf(turn), hz = cosf(turn);
		for (int i = 0; i < 7; ++i) {
			const float back = (float)((i + 1) / 2) * 1.6f, side = (i & 1 ? 1.0f : -1.0f) * back * 0.8f;
			const float bx = x - hx * back - hz * side, bz = z - hz * back + hx * side;
			const float by = y + 0.5f * sinf(c->v->time * 1.3f + (float)i);
			if (!visible(c, fvec3_sub(fvec3(bx, by, bz), c->v->eye), 1.5f))
				continue;
			C3D_Mtx model;
			place(&model, c, bx, by, bz);
			model.r[0].x = hz;
			model.r[0].z = hx;
			model.r[2].x = -hx;
			model.r[2].z = hz;
			const int pose = (int)(c->v->time * 14.0f + (float)i * 1.7f) % F3DS_BIRD_POSES;
			add(c, F3DS_MAT_FLORA, F3DS_BUF_FLORA, f->lib.bird[pose], &model, WHITE, 0);
			++c->s->floraAnimals;
		}
	}
}

static void add_flora(Ctx *c)
{
	F3DSScene *s = c->s;
	s->floraPatches = s->floraAnimals = 0;
	F3DSFlora *f = s->flora;
	const F3DSWorld *w = c->v->world;
	if (!f || !w || c->v->cel || c->inTunnel)
		return;
	const bool fresh = f->worldRevision != c->v->worldRevision;
	if (fresh) {
		flora_reset(f);
		f->worldRevision = c->v->worldRevision;
	}
	const float dt = clampf(c->v->time - f->time, 0.0f, 0.1f);
	f->time = c->v->time;
	if (c->v->grass > 0) {
		float tint[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
		float snow = 0.0f;
		if (season_active(&c->v->season)) {
			memcpy(tint, c->v->season.foliage, 3 * sizeof(float));
			snow = c->v->season.snow;
		}
		if (snow > 0.35f) {
			tint[0] = 1.45f;
			tint[1] = 1.3f;
			tint[2] = 2.2f;
		}
		const float reach = c->v->grassReach;
		const int n = (int)ceilf(reach / F3DS_FLORA_PATCH);
		const int cx = (int)floorf(c->v->eye.x / F3DS_FLORA_PATCH), cz = (int)floorf(c->v->eye.z / F3DS_FLORA_PATCH);
		f->budget = fresh ? F3DS_FLORA_CACHE * F3DS_FLORA_CACHE : 120;
		/* From the camera outwards, so that the budget goes to the nearest first. */
		for (int ring = 0; ring <= n; ++ring)
			for (int j = -ring; j <= ring; ++j)
				for (int i = -ring; i <= ring; i += (j == -ring || j == ring || !ring) ? 1 : 2 * ring) {
					const F3DSFloraCell *cell = flora_cell(f, w, cx + i, cz + j);
					if (!cell || cell->type == F3DS_FLORA_NONE)
						continue;
					if (snow > 0.35f && cell->type >= F3DS_FLORA_DAISY && cell->type <= F3DS_FLORA_LAVENDER)
						continue;
					flora_patch(c, cell, tint, reach);
				}
	}
	if (c->v->animals) {
		add_herds(c, dt);
		add_birds(c);
	}
}

static void add_island(Ctx *c)
{
	static uint8_t covered[WORLD_SECTORS_MAX * WORLD_SECTORS_MAX];
	Shown shown[SHOWN_MAX];
	int count = 0;
	if (c->stream) {
		count = choose_sectors(c, shown, covered);
		add_parked(c, shown, count);
		float ground[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
		if (season_active(&c->v->season))
			memcpy(ground, c->v->season.ground, 3 * sizeof(float));
		add_part(c, shown, count, -1, F3DS_MAT_TERRAIN, ground);
		add_part(c, shown, count, SPART_GROUND, F3DS_MAT_TERRAIN, ground);
		add_part(c, shown, count, SPART_TUNNEL, F3DS_MAT_TUNNEL, WHITE);
		/* Snow settles on the roads too, but the ploughs keep them darker than the fields. */
		float roadTint[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
		if (season_active(&c->v->season))
			for (int k = 0; k < 3; ++k)
				roadTint[k] = 1.0f + 0.6f * c->v->season.snow * fmaxf(c->v->season.ground[k] - 1.0f, 0.3f);
		add_part(c, shown, count, SPART_ROAD, F3DS_MAT_ROAD, roadTint);
		add_part(c, shown, count, SPART_BUILDING, F3DS_MAT_BUILDING, WHITE);
		if (c->v->outlines)
			add_part(c, shown, count, SPART_OUTLINE, F3DS_MAT_OUTLINE, INK_BLACK);
		add_part(c, shown, count, SPART_SOLID, F3DS_MAT_SOLID, WHITE);
		add_part(c, shown, count, SPART_FOLIAGE, F3DS_MAT_FOLIAGE, WHITE);
		add_trees(c, shown, count);
		if (c->v->outlines)
			add_part(c, shown, count, SPART_INK, F3DS_MAT_OUTLINE, INK_BLACK);
		add_far(c, covered);
	}
	add_flora(c);

	/* The sea follows the camera in whole ripples so that it does not swim. */
	const float ripple = F3DS_SEA_TILE / SEA_REPEATS;
	C3D_Mtx model;
	place(&model, c, floorf(c->v->eye.x / ripple) * ripple, 0.0f, floorf(c->v->eye.z / ripple) * ripple);
	F3DSDraw *sea = add(c, F3DS_MAT_SEA, F3DS_BUF_STATIC, c->m->sea, &model, WHITE, 0);
	if (sea) {
		sea->uv[0] = sea->uv[1] = SEA_REPEATS / F3DS_UV_ONE;
		sea->uv[2] = fmodf(c->v->time * 0.021f, 1.0f);
		sea->uv[3] = fmodf(c->v->time * 0.013f, 1.0f);
	}

	add_sky(c);

	if (c->v->shadows && c->day.shadow > 0.01f) {
		const float cool = c->v->atmosphere >= 1 ? 0.6f : 0.0f;
		const float tint[4] = { 0.02f + c->day.shade[0] * cool, 0.03f + c->day.shade[1] * cool,
			0.08f + c->day.shade[2] * cool * 1.2f, c->day.shadow };
		add_part(c, shown, count, SPART_SHADOW, F3DS_MAT_SHADOW, tint);
	}
	add_effects(c, F3DS_MAT_MARK);
	add_others(c);
	add_race_gate(c);
	add_guide_line(c);
	add_car_shadows(c);
	add_part(c, shown, count, SPART_WATER, F3DS_MAT_WATER, WHITE);
	if (c->day.night > 0.05f) {
		const float glow[4] = { 1.0f, 1.0f, 1.0f, 0.75f * c->day.night };
		add_part(c, shown, count, SPART_GLOW, F3DS_MAT_GLOW, glow);
		if (c->v->roadDetail > 0.0f && c->v->wet > 0.15f) {
			const float streak[4] = { 1.0f, 1.0f, 1.0f, 0.55f * c->day.night *
				clampf(c->v->wet, 0.0f, 1.0f) * clampf(c->v->roadDetail, 0.0f, 1.0f) };
			add_part(c, shown, count, SPART_WETGLOW, F3DS_MAT_GLOW, streak);
		}
	}
	add_vehicle_lights(c);
	add_effects(c, F3DS_MAT_PARTICLE);
}

static void add_workshop(Ctx *c)
{
	C3D_Mtx model;
	place(&model, c, 0.0f, 0.0f, 0.0f);
	add_car(c, F3DS_DRAW_MIRRORED);
	add_static(c, F3DS_MAT_TRIM, c->m->garage, &model, WHITE, 0);
	add_static(c, F3DS_MAT_EMISSIVE, c->m->garageLamps, &model, WHITE, 0);
	add_static(c, F3DS_MAT_FLOOR, c->m->garageFloor, &model, WHITE, 0);
	add_car_shadows(c);
}

void scene_build(F3DSScene *s, const F3DSMeshes *m, const F3DSStream *stream, const F3DSView *v)
{
	Ctx c = { .s = s, .m = m, .stream = stream, .v = v };
	s->count = s->dropped = 0;
	s->vertices = 0;
	s->fxCount = 0;
	daylight_compute(v->hour, &c.day);
	if (!v->garageScene)
		daylight_weather(&c.day, fmaxf(v->cloud, 0.6f * v->fog), v->rain);
	if (!v->garageScene)
		daylight_flash(&c.day, v->flash);
	if (!v->garageScene)
		season_apply_daylight(&v->season, &c.day);
	c.light = v->garageScene ? fvec3_normalize(fvec3(0.35f, 0.82f, 0.45f)) : c.day.light;

	c.forward = fvec3_normalize(fvec3_sub(v->target, v->eye));
	c.right = fvec3_normalize(fvec3_cross(c.forward, v->up));
	c.up = fvec3_cross(c.right, c.forward);
	const float fov = v->fov > 0.2f && v->fov < 2.0f ? v->fov : F3DS_FOV_Y;
	c.tanV = tanf(fov * 0.5f);
	c.tanH = c.tanV * 400.0f / 240.0f;
	c.secV = sqrtf(1.0f + c.tanV * c.tanV);
	c.secH = sqrtf(1.0f + c.tanH * c.tanH);
	c.far = v->viewDistance;
	c.skyRadius = fmaxf(SKY_RADIUS_MIN, v->viewDistance + 300.0f);

	C3D_Mtx projection, view;
	Mtx_PerspTilt(&projection, fov, 400.0f / 240.0f,
		(v->cockpit || v->closeView) ? F3DS_NEAR_COCKPIT : F3DS_NEAR_CHASE, c.skyRadius + 300.0f, false);
	const FVec3 look = fvec3_sub(v->target, v->eye);
	Mtx_LookAt(&view, FVec3_New(0.0f, 0.0f, 0.0f), FVec3_New(look.x, look.y, look.z),
		FVec3_New(v->up.x, v->up.y, v->up.z), false);
	Mtx_Multiply(&c.projView, &projection, &view);

	c.inTunnel = !v->garageScene && v->world &&
		world_tunnel_at(v->world, v->pos.x, v->pos.z, v->pos.y + 0.6f, NULL, NULL) >= 0;
	lighting(&c);
	if (v->garageScene) {
		s->clearColor = 0x20262EFF;
	} else {
		const uint32_t r = (uint32_t)(clampf(c.day.horizon[0], 0, 1) * 255.0f);
		const uint32_t g = (uint32_t)(clampf(c.day.horizon[1], 0, 1) * 255.0f);
		const uint32_t b = (uint32_t)(clampf(c.day.horizon[2], 0, 1) * 255.0f);
		s->clearColor = r << 24 | g << 16 | b << 8 | 0xFFu;
		if (v->graded) {
			const uint32_t gr = (uint32_t)(clampf(c.day.horizon[0] * v->gradeAmb[0], 0, 1) * 255.0f);
			const uint32_t gg = (uint32_t)(clampf(c.day.horizon[1] * v->gradeAmb[1], 0, 1) * 255.0f);
			const uint32_t gb = (uint32_t)(clampf(c.day.horizon[2] * v->gradeAmb[2], 0, 1) * 255.0f);
			s->clearColor = gr << 24 | gg << 16 | gb << 8 | 0xFFu;
		}
	}

	/* The car goes first: it hides the most expensive pixels. */
	add_car(&c, 0);
	if (v->garageScene)
		add_workshop(&c);
	else
		add_island(&c);
}
