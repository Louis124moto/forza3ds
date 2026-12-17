#include "stream.h"
#include <string.h>

/* Shading is rebuilt once the light has turned by about 8 and 15 degrees. */
#define SECTOR_SUN_COS 0.990f
#define FAR_SUN_COS 0.966f

float stream_sector_distance(const F3DSWorld *w, float x, float z, int sx, int sz)
{
	const float x0 = sx * WORLD_SECTOR - w->half, z0 = sz * WORLD_SECTOR - w->half;
	const float dx = fmaxf(fmaxf(x0 - x, x - x0 - WORLD_SECTOR), 0.0f);
	const float dz = fmaxf(fmaxf(z0 - z, z - z0 - WORLD_SECTOR), 0.0f);
	return hypotf(dx, dz);
}

void stream_fit(size_t bytes, int *slots0, int *slots1)
{
	int a = STREAM_SLOTS0_MIN, b = STREAM_SLOTS1_MIN;
	const size_t room = bytes / sizeof(F3DSVertex);
	/* First the proportions of the default distances up to what they need,
	 * then more of both for longer distances. */
	for (;;) {
		const bool full = a >= STREAM_SLOTS0_FULL && b >= STREAM_SLOTS1_FULL;
		const int top0 = full ? STREAM_SLOTS0_MAX : STREAM_SLOTS0_FULL;
		const int top1 = full ? STREAM_SLOTS1_MAX : STREAM_SLOTS1_FULL;
		const bool more0 = a < top0 && STREAM_VERTICES(a + 1, b) <= room;
		const bool more1 = b < top1 && STREAM_VERTICES(a, b + 1) <= room;
		if (!more0 && !more1)
			break;
		if (more0 && (!more1 || a * 4 < b))
			++a;
		else
			++b;
	}
	*slots0 = a;
	*slots1 = b;
}

void stream_init(F3DSStream *s, F3DSVertex *vertices, int slots0, int slots1, F3DSVertex *farVertices,
	uint16_t *farIndices, uint16_t *farScratch)
{
	memset(s, 0, sizeof(*s));
	s->season = -1;
	s->farSeason = -1;
	s->slots0 = slots0 < 1 ? 1 : slots0 > STREAM_SLOTS0_MAX ? STREAM_SLOTS0_MAX : slots0;
	s->slots1 = slots1 < 1 ? 1 : slots1 > STREAM_SLOTS1_MAX ? STREAM_SLOTS1_MAX : slots1;
	for (int i = 0; i < s->slots0 + s->slots1; ++i) {
		s->slot[i].data = vertices;
		vertices += i < s->slots0 ? SECTOR_LOD0_CAPACITY : SECTOR_LOD1_CAPACITY;
	}
	s->spare[SECTOR_LOD0] = vertices;
	s->spare[SECTOR_LOD1] = vertices + SECTOR_LOD0_CAPACITY;
	s->farData[0] = farVertices;
	s->farData[1] = farVertices + FAR_VERTICES_MAX;
	s->farIndices = farIndices;
	s->farScratch = farScratch;
}

void stream_reset(F3DSStream *s, const F3DSWorld *w)
{
	s->world = w;
	if (w)
		scenery_reset(&s->scenery, w, true);
	for (int i = 0; i < STREAM_SLOTS_MAX; ++i)
		s->slot[i].ready = false;
	s->farReady = false;
	s->builds = s->overflows = 0;
}

static int first_slot(const F3DSStream *s, int lod) { return lod == SECTOR_LOD0 ? 0 : s->slots0; }
static int slot_count(const F3DSStream *s, int lod) { return lod == SECTOR_LOD0 ? s->slots0 : s->slots1; }

const F3DSSlot *stream_find(const F3DSStream *s, int sx, int sz, int lod)
{
	const int first = first_slot(s, lod);
	for (int i = first; i < first + slot_count(s, lod); ++i)
		if (s->slot[i].ready && s->slot[i].mesh.sx == sx && s->slot[i].mesh.sz == sz)
			return &s->slot[i];
	return NULL;
}

const F3DSFarMesh *stream_far(const F3DSStream *s)
{
	return s->farReady ? &s->farMesh[s->farFront] : NULL;
}

static void sector_job(F3DSStream *s, F3DSJob *job, int sx, int sz, int lod, int slot, FVec3 sun)
{
	memset(job, 0, sizeof(*job));
	job->kind = STREAM_JOB_SECTOR;
	job->sx = sx;
	job->sz = sz;
	job->lod = lod;
	job->slot = slot;
	job->sun = sun;
	job->season = s->season;
	job->data = s->spare[lod];
}

/* The closest sector within "radius" that has no mesh yet and can get a slot:
 * a free one, or the one farthest away if it is farther than the newcomer. */
static bool plan_missing(F3DSStream *s, float x, float z, int lod, float radius, FVec3 sun, F3DSJob *job)
{
	const F3DSWorld *w = s->world;
	const int cx = (int)((x + w->half) / WORLD_SECTOR), cz = (int)((z + w->half) / WORLD_SECTOR);
	const int reach = (int)(radius / WORLD_SECTOR) + 1;
	int bx = -1, bz = -1;
	float best = 1e9f;
	for (int sz = cz - reach; sz <= cz + reach; ++sz)
		for (int sx = cx - reach; sx <= cx + reach; ++sx) {
			if (sx < 0 || sz < 0 || sx >= w->sectors || sz >= w->sectors)
				continue;
			const float edge = stream_sector_distance(w, x, z, sx, sz);
			if (edge > radius || stream_find(s, sx, sz, lod))
				continue;
			/* The centre breaks ties between touching sectors. */
			const float centre = hypotf((sx + 0.5f) * WORLD_SECTOR - w->half - x,
				(sz + 0.5f) * WORLD_SECTOR - w->half - z);
			const float score = edge + centre * 0.01f;
			if (score < best) {
				best = score;
				bx = sx;
				bz = sz;
			}
		}
	if (bx < 0)
		return false;
	int target = -1;
	float farthest = stream_sector_distance(w, x, z, bx, bz) + 1.0f;
	const int first = first_slot(s, lod);
	for (int i = first; i < first + slot_count(s, lod); ++i) {
		if (!s->slot[i].ready) {
			target = i;
			break;
		}
		const float d = stream_sector_distance(s->world, x, z, s->slot[i].mesh.sx, s->slot[i].mesh.sz);
		if (d > farthest) {
			farthest = d;
			target = i;
		}
	}
	if (target < 0)
		return false;
	sector_job(s, job, bx, bz, lod, target, sun);
	return true;
}

/* The closest mesh whose shading no longer matches the light. */
static bool plan_stale(F3DSStream *s, float x, float z, int lod, float radius, FVec3 sun, F3DSJob *job)
{
	int target = -1;
	float best = radius;
	const int first = first_slot(s, lod);
	for (int i = first; i < first + slot_count(s, lod); ++i) {
		const F3DSSlot *slot = &s->slot[i];
		if (!slot->ready || (fvec3_dot(slot->sun, sun) >= SECTOR_SUN_COS && slot->season == s->season))
			continue;
		const float d = stream_sector_distance(s->world, x, z, slot->mesh.sx, slot->mesh.sz);
		if (d <= best) {
			best = d;
			target = i;
		}
	}
	if (target < 0)
		return false;
	sector_job(s, job, s->slot[target].mesh.sx, s->slot[target].mesh.sz, lod, target, sun);
	return true;
}

static void far_job(F3DSStream *s, FVec3 sun, F3DSJob *job)
{
	memset(job, 0, sizeof(*job));
	job->kind = STREAM_JOB_FAR;
	job->sun = sun;
	job->season = s->season;
	job->slot = s->farReady ? 1 - s->farFront : 0;
	job->data = s->farData[job->slot];
	/* The indices only depend on the relief: keep the ones in use. */
	job->indices = s->farReady ? s->farScratch : s->farIndices;
}

bool stream_plan(F3DSStream *s, float x, float z, float near, float mid, FVec3 sun, F3DSJob *job)
{
	if (!s->world)
		return false;
	mid = fmaxf(mid, near);
	if (plan_missing(s, x, z, SECTOR_LOD0, near, sun, job) ||
	    plan_missing(s, x, z, SECTOR_LOD1, mid, sun, job))
		return true;
	if (!s->farReady) {
		far_job(s, sun, job);
		return true;
	}
	if (plan_stale(s, x, z, SECTOR_LOD0, near, sun, job) ||
	    plan_stale(s, x, z, SECTOR_LOD1, mid, sun, job))
		return true;
	if (fvec3_dot(s->farSun, sun) < FAR_SUN_COS || s->farSeason != s->season) {
		far_job(s, sun, job);
		return true;
	}
	return false;
}

void stream_build(F3DSStream *s, F3DSJob *job)
{
	if (job->kind == STREAM_JOB_FAR) {
		far_mesh_build_season(s->world, job->sun, job->season, job->data, job->indices, &s->farMesh[job->slot]);
		job->complete = true;
		return;
	}
	const F3DSSector *props = scenery_sector(&s->scenery, job->sx, job->sz);
	const uint32_t capacity = job->lod == SECTOR_LOD0 ? SECTOR_LOD0_CAPACITY : SECTOR_LOD1_CAPACITY;
	job->complete = sector_mesh_build_season(s->world, props, job->sx, job->sz, job->lod, job->sun, job->season,
		job->data, capacity, &job->mesh);
}

void stream_commit(F3DSStream *s, const F3DSJob *job)
{
	++s->builds;
	if (!job->complete)
		++s->overflows; /* drawn truncated rather than not at all */
	if (job->kind == STREAM_JOB_FAR) {
		s->farFront = job->slot;
		s->farReady = true;
		s->farSun = job->sun;
		s->farSeason = job->season;
		return;
	}
	F3DSSlot *slot = &s->slot[job->slot];
	s->spare[job->lod] = slot->data;
	slot->data = job->data;
	slot->mesh = job->mesh;
	slot->sun = job->sun;
	slot->season = job->season;
	slot->ready = true;
}
