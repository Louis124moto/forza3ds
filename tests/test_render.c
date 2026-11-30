#include "test.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "canvas.h"
#include "scene.h"
#include "textures.h"

static F3DSVertex s_buffer[F3DS_MESH_CAPACITY];
static F3DSMeshes s_meshes;
static F3DSScene s_scene;
static F3DSApp s_app;
static F3DSStream s_stream;
static uint16_t s_farIndices[FAR_INDICES_MAX], s_farScratch[FAR_INDICES_MAX];

static bool inside(F3DSRange r) { return r.count % 3 == 0 && r.start + r.count <= s_meshes.count; }

static const F3DSDraw *find(F3DSMaterial material)
{
	for (int i = 0; i < s_scene.count; ++i)
		if (s_scene.draws[i].material == material)
			return &s_scene.draws[i];
	return NULL;
}

static bool contains(F3DSRange r)
{
	for (int i = 0; i < s_scene.count; ++i)
		if (s_scene.draws[i].buffer == F3DS_BUF_STATIC && s_scene.draws[i].range.start == r.start &&
		    s_scene.draws[i].range.count == r.count)
			return true;
	return false;
}

/* Screen position (-1..1, right and up) of a model point through a draw. */
static bool project(const C3D_Mtx *m, float x, float y, float z, float *right, float *up)
{
	const C3D_FVec v = FVec4_New(x, y, z, 1.0f);
	const C3D_FVec p = FVec4_New(FVec4_Dot(m->r[0], v), FVec4_Dot(m->r[1], v),
		FVec4_Dot(m->r[2], v), FVec4_Dot(m->r[3], v));
	if (p.w <= 0.0f) return false;
	*right = -p.y / p.w;
	*up = p.x / p.w;
	return true;
}

/* Every draw reads inside its buffer and has usable shader inputs. */
static void check_scene(void)
{
	CHECK(s_scene.count > 0 && s_scene.count <= F3DS_SCENE_MAX_DRAWS && s_scene.dropped == 0);
	uint32_t total = 0;
	int bad = 0;
	for (int i = 0; i < s_scene.count; ++i) {
		const F3DSDraw *d = &s_scene.draws[i];
		const uint32_t end = d->range.start + d->range.count;
		bool ok = d->range.count > 0 && d->range.count % 3 == 0 && d->material < F3DS_MAT_COUNT;
		if (d->buffer == F3DS_BUF_STATIC) {
			ok &= !(d->flags & F3DS_DRAW_INDEXED) && end <= s_meshes.count;
		} else if (d->buffer == F3DS_BUF_FAR) {
			ok &= (d->flags & F3DS_DRAW_INDEXED) && end <= FAR_INDICES_MAX;
		} else if (d->buffer == F3DS_BUF_FX) {
			ok &= !(d->flags & F3DS_DRAW_INDEXED) && end <= s_scene.fxCount &&
				s_scene.fxCount <= s_scene.fxCapacity;
		} else {
			const int slot = d->buffer - F3DS_BUF_SLOT;
			ok &= slot >= 0 && slot < STREAM_SLOTS && s_stream.slot[slot].ready;
			if (ok && (d->flags & F3DS_DRAW_INDEXED))
				ok = end <= (uint32_t)(s_stream.slot[slot].mesh.lod == SECTOR_LOD0 ?
					TERRAIN_INDICES(TERRAIN0_CELLS) : TERRAIN_INDICES(TERRAIN1_CELLS));
			else if (ok)
				ok = end <= s_stream.slot[slot].mesh.vertices;
		}
		for (int k = 0; k < 16; ++k) ok &= isfinite(d->mvp.m[k]) != 0;
		for (int k = 0; k < 3; ++k)
			ok &= isfinite(d->sunDir[k]) && isfinite(d->eye[k]) && isfinite(d->upDir[k]);
		for (int k = 0; k < 4; ++k) ok &= isfinite(d->tint[k]) && isfinite(d->uv[k]);
		bad += !ok;
		total += d->range.count;
	}
	CHECKF(bad == 0, "%d bad draws", bad);
	CHECK(total == s_scene.vertices);
	for (int m = 0; m < F3DS_MAT_COUNT; ++m)
		CHECK(isfinite(s_scene.light[m].sun[0]) && isfinite(s_scene.light[m].fog[0]));
}

static void geometry(void)
{
	CHECK(meshes_build(&s_meshes, s_buffer, F3DS_MESH_CAPACITY));
	printf("  fixed meshes: %u vertices (%u KiB of %u)\n", s_meshes.count,
		(unsigned)(s_meshes.count * sizeof(F3DSVertex) / 1024),
		(unsigned)(F3DS_MESH_CAPACITY * sizeof(F3DSVertex) / 1024));
	CHECK(s_meshes.count > 5000 && s_meshes.count <= F3DS_MESH_CAPACITY);
	const F3DSRange all[] = { s_meshes.sky, s_meshes.stars, s_meshes.sunDisc, s_meshes.glow,
		s_meshes.clouds, s_meshes.sea, s_meshes.garage, s_meshes.garageFloor, s_meshes.garageLamps,
		s_meshes.tyre, s_meshes.rim, s_meshes.needle, s_meshes.blob, s_meshes.beam };
	for (unsigned i = 0; i < sizeof(all) / sizeof(all[0]); ++i)
		CHECKF(all[i].count && inside(all[i]), "mesh %u", i);
	for (int i = 0; i < F3DS_CAR_COUNT; ++i) {
		const F3DSCarMesh *c = &s_meshes.cars[i];
		const F3DSRange parts[] = { c->paint, c->glass, c->trim, c->heads, c->tails,
			c->cockpitPaint, c->cockpitTrim, c->cockpitGlow, c->steering, c->parkedWheels };
		for (unsigned r = 0; r < sizeof(parts) / sizeof(parts[0]); ++r)
			CHECKF(parts[r].count && inside(parts[r]), "car %d part %u", i, r);
		/* Bodies stay within the collision footprint. */
		const F3DSCarVisual *v = catalog_visual(i);
		int outside = 0;
		for (int r = 0; r < 5; ++r)
			for (uint32_t k = 0; k < parts[r].count; ++k) {
				const F3DSVertex *p = &s_buffer[parts[r].start + k];
				if (fabsf(p->x) > v->halfWidth + 0.25f || fabsf(p->z) > v->halfLength + 0.2f ||
				    p->y < 0.0f || p->y > v->roofY + 0.35f)
					outside++;
			}
		CHECKF(outside == 0, "car %d: %d vertices", i, outside);
	}
	int broken = 0;
	for (uint32_t i = 0; i < s_meshes.count; ++i)
		if (!isfinite(s_buffer[i].x) || !isfinite(s_buffer[i].y) || !isfinite(s_buffer[i].z))
			broken++;
	CHECK(broken == 0);
	static F3DSMeshes small;
	static F3DSVertex tiny[1000];
	CHECK(!meshes_build(&small, tiny, 1000));
	CHECK(small.count <= 1000);
}

static void textures(void)
{
	static uint8_t painted[F3DS_TEX_MAX_PIXELS * 4], smaller[F3DS_TEX_MAX_PIXELS];
	static uint8_t encoded[F3DS_TEX_MAX_PIXELS * 2 + 16];
	size_t total = 0;
	for (int id = 0; id < F3DS_TEX_COUNT; ++id) {
		const F3DSTextureInfo *t = texture_info((F3DSTextureId)id);
		const int w = t->width, h = t->height;
		CHECKF(w >= 8 && h >= 8 && w * h <= F3DS_TEX_MAX_PIXELS && !(w & (w - 1)) && !(h & (h - 1)) &&
			t->levels >= 1 && (w >> (t->levels - 1)) >= 8 && (h >> (t->levels - 1)) >= 8,
			"texture %d", id);
		texture_paint((F3DSTextureId)id, painted);
		int lw = w, lh = h;
		for (int level = 0; level < t->levels; ++level) {
			memset(encoded, 0xA5, sizeof(encoded));
			const size_t bytes = texture_encode(painted, lw, lh, t->format, encoded);
			CHECKF(bytes == (size_t)(lw * lh * texture_bytes_per_pixel(t->format)) &&
				encoded[bytes] == 0xA5, "texture %d level %d", id, level);
			total += bytes;
			if (level + 1 < t->levels) {
				texture_downsample(painted, lw, lh, smaller, id == F3DS_TEX_FOLIAGE);
				lw /= 2;
				lh /= 2;
				memcpy(painted, smaller, (size_t)(lw * lh * 4));
			}
		}
	}
	printf("  textures: %u KiB\n", (unsigned)(total / 1024));
	CHECK(total < 1024u * 1024u);
}

/* Ground detail around the car: every sector, both levels, several islands. */
static void sectors(const F3DSWorld *w)
{
	static F3DSSector props;
	static F3DSVertex out[SECTOR_LOD0_CAPACITY];
	static uint16_t pattern[TERRAIN_INDICES(TERRAIN0_CELLS)];
	for (int lod = 0; lod < SECTOR_LODS; ++lod) {
		const int n = lod == SECTOR_LOD0 ? TERRAIN0_CELLS : TERRAIN1_CELLS;
		F3DSRange quads[SECTOR_QUADS];
		sector_terrain_indices(lod, pattern, quads);
		uint32_t covered = 0;
		int bad = 0;
		for (int q = 0; q < SECTOR_QUADS; ++q) {
			CHECK(quads[q].start == covered);
			covered += quads[q].count;
		}
		CHECK(covered == (uint32_t)TERRAIN_INDICES(n));
		for (uint32_t i = 0; i < covered; ++i)
			bad += pattern[i] >= TERRAIN_VERTICES(n);
		CHECK(bad == 0);
	}
	const FVec3 sun = fvec3_normalize(fvec3(0.5f, 0.6f, -0.4f));
	uint32_t most[SECTOR_LODS] = { 0 };
	int failed = 0, invalid = 0;
	for (int sz = 0; sz < w->sectors; ++sz)
		for (int sx = 0; sx < w->sectors; ++sx) {
			props_build(w, sx, sz, &props);
			for (int lod = 0; lod < SECTOR_LODS; ++lod) {
				F3DSSectorMesh m;
				const uint32_t capacity = lod == SECTOR_LOD0 ? SECTOR_LOD0_CAPACITY : SECTOR_LOD1_CAPACITY;
				failed += !sector_mesh_build(w, &props, sx, sz, lod, sun, out, capacity, &m);
				if (m.vertices > most[lod]) most[lod] = m.vertices;
				invalid += m.vertices < (uint32_t)TERRAIN_VERTICES(TERRAIN1_CELLS) || m.vertices > capacity;
				for (int q = 0; q < SECTOR_QUADS; ++q)
					for (int p = 0; p < SPART_COUNT; ++p) {
						const F3DSRange r = m.quad[q].part[p];
						invalid += r.count % 3 || r.start + r.count > m.vertices;
					}
				for (uint32_t i = 0; i < m.vertices; ++i)
					invalid += !isfinite(out[i].x) || !isfinite(out[i].y) || !isfinite(out[i].z) ||
						out[i].x < -40.0f || out[i].x > WORLD_SECTOR + 40.0f ||
						out[i].z < -40.0f || out[i].z > WORLD_SECTOR + 40.0f;
			}
		}
	printf("  seed %u sectors: at most %u / %u vertices\n", w->seed, most[0], most[1]);
	CHECKF(failed == 0, "%d sectors do not fit", failed);
	CHECKF(invalid == 0, "%d invalid values", invalid);
	/* A buffer too small is reported, never overrun. */
	F3DSSectorMesh m;
	static F3DSVertex tiny[TERRAIN_VERTICES(TERRAIN0_CELLS) + 30];
	props_build(w, w->sectors / 2, w->sectors / 2, &props);
	CHECK(!sector_mesh_build(w, &props, w->sectors / 2, w->sectors / 2, SECTOR_LOD0, sun, tiny,
		TERRAIN_VERTICES(TERRAIN0_CELLS) + 30, &m));
	CHECK(m.vertices <= TERRAIN_VERTICES(TERRAIN0_CELLS) + 30);

	static F3DSVertex far[FAR_VERTICES_MAX];
	static F3DSFarMesh fm;
	far_mesh_build(w, sun, far, s_farIndices, &fm);
	invalid = 0;
	uint32_t used = 0;
	for (int s = 0; s < w->sectors * w->sectors; ++s) {
		const F3DSRange r = fm.sector[s];
		if (!r.count) continue;
		invalid += r.count % 3 || r.start + r.count > FAR_INDICES_MAX;
		for (uint32_t i = 0; i < r.count; ++i)
			invalid += s_farIndices[r.start + i] >= FAR_VERTICES_MAX;
		used += r.count;
	}
	CHECK(invalid == 0 && used > 1000);
}

/* Builds until nothing is left to do. */
static int settle(float x, float z, int distance, FVec3 sun)
{
	F3DSJob job;
	int jobs = 0;
	while (jobs < 300 && stream_plan(&s_stream, x, z, distance, sun, &job)) {
		stream_build(&s_stream, &job);
		stream_commit(&s_stream, &job);
		++jobs;
	}
	CHECK(jobs < 300);
	return jobs;
}

/* Every sector in range has its level, whatever the way the camera came. */
static void covered(float x, float z, int distance)
{
	const F3DSWorld *w = &s_app.world;
	int missing = 0;
	for (int sz = 0; sz < w->sectors; ++sz)
		for (int sx = 0; sx < w->sectors; ++sx) {
			const float d = stream_sector_distance(w, x, z, sx, sz);
			if (d <= STREAM_NEAR)
				missing += !stream_find(&s_stream, sx, sz, SECTOR_LOD0);
			if (d <= stream_mid_radius(distance))
				missing += !stream_find(&s_stream, sx, sz, SECTOR_LOD1);
		}
	CHECKF(missing == 0, "%d sectors missing at %.0f %.0f", missing, x, z);
	CHECK(stream_far(&s_stream) != NULL);
}

static void streaming(const F3DSWorld *w)
{
	const FVec3 noon = fvec3_normalize(fvec3(0.1f, 0.9f, -0.4f));
	const FVec3 evening = fvec3_normalize(fvec3(0.9f, 0.3f, -0.3f));
	stream_reset(&s_stream, NULL);
	F3DSJob job;
	CHECK(!stream_plan(&s_stream, 0.0f, 0.0f, 1, noon, &job));
	stream_reset(&s_stream, w);
	CHECK(stream_plan(&s_stream, w->spawnX, w->spawnZ, 1, noon, &job));
	/* The ground under the car comes first. */
	CHECK(job.kind == STREAM_JOB_SECTOR && job.lod == SECTOR_LOD0 &&
		stream_sector_distance(w, w->spawnX, w->spawnZ, job.sx, job.sz) == 0.0f);
	for (int d = 0; d < F3DS_DRAW_COUNT; ++d) {
		stream_reset(&s_stream, w);
		settle(w->spawnX, w->spawnZ, d, noon);
		covered(w->spawnX, w->spawnZ, d);
		CHECK(settle(w->spawnX, w->spawnZ, d, noon) == 0);
		/* Corners are the worst case for the number of slots. */
		for (int k = 0; k < 40; ++k) {
			const float x = -3000.0f + k * 151.0f + (k % 3) * 0.5f, z = (k % 5) * 256.0f - 512.0f;
			settle(x, z, d, noon);
			covered(x, z, d);
		}
		settle(-w->half + 1.0f, -w->half + 1.0f, d, noon);
		covered(-w->half + 1.0f, -w->half + 1.0f, d);
	}
	/* A meaningful turn of the light rebuilds what is near, once. */
	settle(w->spawnX, w->spawnZ, 1, noon);
	CHECK(settle(w->spawnX, w->spawnZ, 1, evening) > 5);
	CHECK(settle(w->spawnX, w->spawnZ, 1, evening) == 0);
	CHECK(s_stream.overflows == 0);
}

static void scenes(void)
{
	F3DSView v;
	/* Garage. */
	app_view(&s_app, &v);
	CHECK(v.garageScene);
	scene_build(&s_scene, &s_meshes, NULL, &v);
	check_scene();
	CHECK(contains(s_meshes.garage) && contains(s_meshes.garageFloor) && !contains(s_meshes.sea) &&
		!contains(s_meshes.sky));
	int mirrored = 0;
	for (int i = 0; i < s_scene.count; ++i)
		mirrored += (s_scene.draws[i].flags & F3DS_DRAW_MIRRORED) != 0;
	CHECK(mirrored >= 8);

	s_app.screen = F3DS_SCREEN_DRIVE;
	uint32_t worst[F3DS_DRAW_COUNT] = { 0 };
	int draws[F3DS_DRAW_COUNT] = { 0 };
	static const float hours[] = { 8.0f, 13.0f, 18.7f, 0.5f };
	const F3DSWorld *w = &s_app.world;
	for (int site = 0; site < w->siteCount; ++site) {
		const F3DSSite *p = &w->sites[site];
		s_app.car.pos = s_app.prevPos = fvec3(p->roadX, world_height(w, p->roadX, p->roadZ), p->roadZ);
		s_app.car.yaw = s_app.prevYaw = p->roadYaw;
		s_app.car.orient = s_app.prevOrient = quat_yaw(p->roadYaw);
		s_app.hour = hours[site % 4];
		for (int d = 0; d < F3DS_DRAW_COUNT; ++d) {
			s_app.settings.drawDistance = d;
			s_app.camera.mode = F3DS_CAM_CHASE;
			F3DSInputState still;
			memset(&still, 0, sizeof(still));
			camera_update(&s_app.camera, catalog_visual(s_app.garage.selected), s_app.car.pos,
				quat_yaw(p->roadYaw), 0.0f, &still, 0.0f);
			app_view(&s_app, &v);
			F3DSDaylight day;
			daylight_compute(v.hour, &day);
			stream_reset(&s_stream, w);
			settle(v.eye.x, v.eye.z, d, day.light);
			scene_build(&s_scene, &s_meshes, &s_stream, &v);
			check_scene();
			if (s_scene.vertices > worst[d]) worst[d] = s_scene.vertices;
			if (s_scene.count > draws[d]) draws[d] = s_scene.count;
			CHECK(find(F3DS_MAT_TERRAIN) && find(F3DS_MAT_ROAD) && find(F3DS_MAT_SEA) &&
				find(F3DS_MAT_SKY));
			CHECK((find(F3DS_MAT_STARS) != NULL) == (day.night > 0.05f));
			CHECK(find(F3DS_MAT_CAR_SHADOW) == NULL || day.shadow >= 0.02f);
			CHECK(find(F3DS_MAT_BLOB) != NULL);
			/* The car is centred; its right side shows on the right. */
			const F3DSDraw *body = find(F3DS_MAT_PAINT);
			CHECK(body != NULL);
			if (!body) continue;
			float sx = 9, sy = 9, rx = 9, ry = 9;
			CHECK(project(&body->mvp, 0.0f, 0.6f, 0.0f, &sx, &sy));
			CHECKF(fabsf(sx) < 0.05f && fabsf(sy) < 0.7f, "%f %f", sx, sy);
			CHECK(project(&body->mvp, -2.0f, 0.6f, 0.0f, &rx, &ry));
			CHECK(rx > sx + 0.05f);
		}
	}
	for (int d = 0; d < F3DS_DRAW_COUNT; ++d)
		printf("  worst frame, draw distance %d: %u vertices in %d draws\n", d, worst[d], draws[d]);
	CHECK(worst[0] <= worst[1] && worst[1] <= worst[2]);
	CHECK(worst[2] < 200000);

	/* Shadows by day, lamps and head lights by night, brake lights. */
	const F3DSSite *town = &w->sites[0];
	s_app.car.pos = s_app.prevPos = fvec3(town->roadX, world_height(w, town->roadX, town->roadZ),
		town->roadZ);
	s_app.hour = 9.0f;
	app_view(&s_app, &v);
	v.eye = fvec3_add(v.pos, fvec3(0.0f, 3.0f, -7.0f));
	v.target = fvec3_add(v.pos, fvec3(0.0f, 1.0f, 0.0f));
	F3DSDaylight day;
	daylight_compute(v.hour, &day);
	stream_reset(&s_stream, w);
	settle(v.eye.x, v.eye.z, 1, day.light);
	scene_build(&s_scene, &s_meshes, &s_stream, &v);
	CHECK(find(F3DS_MAT_SHADOW) && find(F3DS_MAT_CAR_SHADOW) && find(F3DS_MAT_BUILDING));
	CHECK(!find(F3DS_MAT_GLOW) && !find(F3DS_MAT_STARS) && s_scene.windowGlow[0] == 0.0f);
	const F3DSCarMesh *car = &s_meshes.cars[s_app.garage.selected];
	float dim = 0.0f, lit = 0.0f;
	for (int pass = 0; pass < 2; ++pass) {
		v.braking = pass;
		scene_build(&s_scene, &s_meshes, &s_stream, &v);
		for (int i = 0; i < s_scene.count; ++i)
			if (s_scene.draws[i].buffer == F3DS_BUF_STATIC && s_scene.draws[i].range.start == car->tails.start)
				*(pass ? &lit : &dim) = s_scene.draws[i].tint[0];
	}
	CHECK(lit > dim && dim > 0.0f);
	v.shadows = 0;
	scene_build(&s_scene, &s_meshes, &s_stream, &v);
	CHECK(!find(F3DS_MAT_SHADOW) && !find(F3DS_MAT_CAR_SHADOW));
	v.shadows = 1;
	v.hour = 23.5f;
	scene_build(&s_scene, &s_meshes, &s_stream, &v);
	CHECK(find(F3DS_MAT_GLOW) && find(F3DS_MAT_STARS) && contains(s_meshes.beam) &&
		s_scene.windowGlow[0] > 0.5f);

	/* Tracks and clouds are drawn from the room the renderer supplies. */
	static F3DSEffects fx;
	static F3DSVertex room[F3DS_FX_VERTICES];
	effects_reset(&fx, 3);
	fx.markCount = fx.nextMark = 1;
	for (int k = 0; k < 4; ++k)
		fx.mark[0].corner[k] = fvec3(v.pos.x + (k == 1 || k == 2), v.pos.y, v.pos.z + (k >= 2));
	fx.mark[0].alpha[0] = fx.mark[0].alpha[1] = 0.5f;
	fx.mark[0].surface = F3DS_SURFACE_DIRT;
	fx.particle[0] = (F3DSParticle){ .pos = v.pos, .age = 0.2f, .life = 1.0f, .size = 0.5f,
		.alpha = 0.5f, .colour = { 0.5f, 0.4f, 0.3f } };
	v.effects = &fx;
	scene_build(&s_scene, &s_meshes, &s_stream, &v);
	check_scene();
	CHECK(!find(F3DS_MAT_MARK) && !find(F3DS_MAT_PARTICLE)); /* no room given */
	s_scene.fx = room;
	s_scene.fxCapacity = F3DS_FX_VERTICES;
	scene_build(&s_scene, &s_meshes, &s_stream, &v);
	check_scene();
	const F3DSDraw *mark = find(F3DS_MAT_MARK), *cloud = find(F3DS_MAT_PARTICLE);
	CHECK(mark && cloud && s_scene.fxCount == 12);
	if (mark && cloud) {
		CHECK(mark < cloud && mark->range.count == 6 && cloud->range.start == 6);
		/* Night darkens them. */
		CHECK(cloud->tint[0] > 0.0f && cloud->tint[0] < 0.6f);
		float sx, sy;
		const F3DSVertex *q = &room[cloud->range.start];
		CHECK(project(&cloud->mvp, q->x, q->y, q->z, &sx, &sy));
		CHECK(fabsf(sx) < 1.0f && fabsf(sy) < 1.0f);
	}
	s_scene.fx = NULL;
	s_scene.fxCapacity = s_scene.fxCount = 0;

	s_app.camera.mode = F3DS_CAM_COCKPIT;
	F3DSInputState still;
	memset(&still, 0, sizeof(still));
	camera_update(&s_app.camera, catalog_visual(s_app.garage.selected), s_app.car.pos, s_app.car.orient,
		0.0f, &still, 0.0f);
	app_view(&s_app, &v);
	scene_build(&s_scene, &s_meshes, &s_stream, &v);
	check_scene();
	CHECK(contains(car->steering) && contains(car->cockpitTrim) && !contains(car->trim));
	/* Both needles are on screen. */
	int needles = 0;
	for (int k = 0; k < s_scene.count; ++k) {
		if (s_scene.draws[k].buffer != F3DS_BUF_STATIC ||
		    s_scene.draws[k].range.start != s_meshes.needle.start) continue;
		float sx, sy;
		CHECK(project(&s_scene.draws[k].mvp, 0.0f, 0.0f, 0.0f, &sx, &sy));
		CHECKF(fabsf(sx) < 1.0f && fabsf(sy) < 1.0f, "needle at %f %f", sx, sy);
		needles++;
	}
	CHECK(needles == 2);
}

/* What is drawn: the deck over each road, the terrain elsewhere. */
static void drawn_ground(const F3DSWorld *w)
{
	int sunk = 0, checked = 0, far = 0;
	for (int s = 0; s + 1 < w->sampleCount; s += 7) {
		const F3DSRoadSample *p = &w->samples[s];
		if (p->flags & F3DS_SAMPLE_LAST) continue;
		const float lift = world_deck_lift(w, p->x, p->z);
		sunk += !(lift >= 0.085f && lift <= 0.15f) ||
			world_visual_height(w, p->x, p->z) < world_height(w, p->x, p->z) + 0.085f;
		checked++;
	}
	CHECKF(checked > 100 && sunk == 0, "%d of %d road points", sunk, checked);
	for (float x = -3000.0f; x < 3000.0f; x += 97.0f) {
		F3DSRoadHit hit;
		const float z = x * 0.37f;
		if (world_road_nearest(w, x, z, 12.0f, &hit) || world_ramp_height(w, x, z) >= 0.0f) continue;
		far++;
		CHECK(world_deck_lift(w, x, z) == 0.0f &&
			world_visual_height(w, x, z) == world_terrain_height(w, x, z));
	}
	CHECK(far > 20);
}

static void canvas(void)
{
	static uint16_t guard[CANVAS_PIXELS + 512];
	static uint8_t font[256 * 8];
	memset(font, 0xFF, sizeof(font));
	for (int i = 0; i < CANVAS_PIXELS + 512; ++i) guard[i] = 0xBEEF;
	F3DSCanvas c = { guard + 256, font, 0 };
	canvas_fill(&c, -50, -50, 500, 400, 1);
	canvas_line(&c, -900, -900, 900, 900, 5, 2);
	canvas_line(&c, 0, 0, INFINITY, 0, 1, 2);
	canvas_line(&c, NAN, 0, 1, 0, 1, 2);
	canvas_disc(&c, 0, 239, 30, 3);
	canvas_text(&c, 310, 236, 4, 4, "bord");
	CHECK(c.clipped > 0);
	int damaged = 0;
	for (int i = 0; i < 256; ++i)
		if (guard[i] != 0xBEEF || guard[CANVAS_PIXELS + 256 + i] != 0xBEEF) damaged++;
	CHECK(damaged == 0);
	CHECK(canvas_text_width("Réglage", 1) == 56);
}

void test_render(void)
{
	char dir[] = "/tmp/f3ds-render-XXXXXX";
	if (!mkdtemp(dir)) { CHECK(false); return; }
	app_init(&s_app, dir);
	CHECK(app_load_world(&s_app, NULL, NULL));
	F3DSVertex *vertices = malloc(sizeof(F3DSVertex) * STREAM_VERTICES);
	F3DSVertex *far = malloc(sizeof(F3DSVertex) * FAR_VERTICES_MAX * 2);
	CHECK(vertices && far);
	if (vertices && far && s_app.worldReady) {
		printf("  streamed geometry: %u KiB, far mesh %u KiB\n",
			(unsigned)(sizeof(F3DSVertex) * STREAM_VERTICES / 1024),
			(unsigned)(sizeof(F3DSVertex) * FAR_VERTICES_MAX * 2 / 1024));
		geometry();
		textures();
		sectors(&s_app.world);
		stream_init(&s_stream, vertices, far, s_farIndices, s_farScratch);
		streaming(&s_app.world);
		scenes();
		drawn_ground(&s_app.world);
		canvas();
	}
	free(vertices);
	free(far);
	app_free(&s_app);
}
