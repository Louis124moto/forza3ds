#include "terrain.h"

void terrain_init(F3DSTerrain *t, const F3DSTrack *track)
{
	t->rampCount = 0;
	t->slickCount = 0;

	/* Two drivable rises placed along the island road. */
	const int rampIdx[2] = { 24, 64 };
	for (int i = 0; i < 2; i++) {
		const int idx = rampIdx[i];
		F3DSTerrainRamp *r = &t->ramps[t->rampCount++];
		r->origin = track->pts[idx];
		r->fwd = track->fwd[idx];
		r->right = track->right[idx];
		r->length = 14.0f;
		r->width = TRACK_HALF_WIDTH * 1.4f;
		r->height = i == 0 ? 2.4f : 1.7f;
	}

	/* Gravel patches across the road. */
	const int slickIdx[3] = { 12, 44, 84 };
	for (int i = 0; i < 3; i++) {
		const int idx = slickIdx[i];
		F3DSTerrainSlick *s = &t->slicks[t->slickCount++];
		s->x = track->pts[idx].x;
		s->z = track->pts[idx].z;
		s->radius = 9.0f + 3.0f * (float)i;
	}
}

float terrain_height(const F3DSTerrain *t, float x, float z)
{
	if (!t)
		return 0.0f;
	for (int i = 0; i < t->rampCount; i++) {
		const F3DSTerrainRamp *r = &t->ramps[i];
		const float dx = x - r->origin.x;
		const float dz = z - r->origin.z;
		const float u = dx * r->fwd.x + dz * r->fwd.z;
		const float v = dx * r->right.x + dz * r->right.z;
		if (u >= 0.0f && u <= r->length && fabsf(v) <= r->width * 0.5f)
			return r->height * (u / r->length);
	}
	return 0.0f;
}

F3DSSurface terrain_surface(const F3DSTerrain *t, const F3DSTrack *track, float x, float z)
{
	if (t) {
		for (int i = 0; i < t->slickCount; i++) {
			const F3DSTerrainSlick *s = &t->slicks[i];
			const float dx = x - s->x;
			const float dz = z - s->z;
			if (dx * dx + dz * dz <= s->radius * s->radius)
				return F3DS_SURFACE_GRAVEL;
		}
	}
	if (track && track_nearest(track, fvec3(x, 0.0f, z), NULL, NULL) > TRACK_HALF_WIDTH)
		return F3DS_SURFACE_GRASS;
	return F3DS_SURFACE_ASPHALT;
}

static float map_height(const void *ctx, float x, float z)
{
	return terrain_height(((const F3DSDemoMap *)ctx)->terrain, x, z);
}

static F3DSSurface map_surface(const void *ctx, float x, float z)
{
	const F3DSDemoMap *map = ctx;
	return terrain_surface(map->terrain, map->track, x, z);
}

void demo_map_ground(const F3DSDemoMap *map, F3DSGround *out)
{
	out->ctx = map;
	out->height = map_height;
	out->surface = map_surface;
	out->water = NULL;
}

#define NEAR_MAX 48

static void add(F3DSCollider *out, int *n, float x, float z, float hx, float hz, float yaw,
	float height, F3DSColliderShape shape)
{
	if (*n >= NEAR_MAX)
		return;
	const F3DSCollider c = { x, z, hx, hz, yaw, 0.0f, height, (uint8_t)shape };
	out[(*n)++] = c;
}

static int nearby(const F3DSDemoMap *map, float x, float z, F3DSCollider *out)
{
	const F3DSTrack *t = map->track;
	int n = 0;
	for (int i = 0; t && i < t->wallCount; ++i) {
		const F3DSWall *w = &t->walls[i];
		const float cx = 0.5f * (w->a.x + w->b.x), cz = 0.5f * (w->a.z + w->b.z);
		const float sx = w->b.x - w->a.x, sz = w->b.z - w->a.z;
		const float half = 0.5f * sqrtf(sx * sx + sz * sz);
		if (fabsf(x - cx) < half + 8.0f && fabsf(z - cz) < half + 8.0f)
			add(out, &n, cx, cz, TRACK_WALL_HALF_THICKNESS, half, atan2f(sx, sz),
				TRACK_WALL_HEIGHT, F3DS_COLLIDER_BOX);
	}
	for (int i = 0; t && i < t->obstacleCount; ++i) {
		const F3DSObstacle *o = &t->obstacles[i];
		if (fabsf(x - o->center.x) < o->hx + 8.0f && fabsf(z - o->center.z) < o->hz + 8.0f)
			add(out, &n, o->center.x, o->center.z, o->hx, o->hz, 0.0f, o->height, F3DS_COLLIDER_BOX);
	}
	for (int i = 0; t && i < t->treeCount; ++i) {
		const F3DSTree *tree = &t->trees[i];
		if (fabsf(x - tree->x) < 8.0f && fabsf(z - tree->z) < 8.0f)
			add(out, &n, tree->x, tree->z, TRACK_TRUNK_RADIUS, 0.0f, 0.0f, tree->height,
				F3DS_COLLIDER_CIRCLE);
	}
	/* The sides and the high end of a ramp are walls. */
	for (int i = 0; map->terrain && i < map->terrain->rampCount; ++i) {
		const F3DSTerrainRamp *r = &map->terrain->ramps[i];
		if (fabsf(x - r->origin.x) > r->length + 12.0f || fabsf(z - r->origin.z) > r->length + 12.0f)
			continue;
		const float yaw = atan2f(r->fwd.x, r->fwd.z), half = r->width * 0.5f;
		for (int k = 1; k < 4; ++k) {
			const float along = (k + 0.5f) * r->length / 4.0f;
			const float top = r->height * (float)k / 4.0f - 0.1f;
			for (int side = -1; side <= 1; side += 2)
				add(out, &n, r->origin.x + r->fwd.x * along + r->right.x * half * side,
					r->origin.z + r->fwd.z * along + r->right.z * half * side,
					0.1f, r->length / 8.0f, yaw, top, F3DS_COLLIDER_BOX);
		}
		add(out, &n, r->origin.x + r->fwd.x * r->length, r->origin.z + r->fwd.z * r->length,
			half, 0.1f, yaw, r->height - 0.3f, F3DS_COLLIDER_BOX);
	}
	/* The coast: a wall just outside the nearest point of the shore. */
	const float radius = sqrtf(x * x + z * z);
	if (radius > 1.0f) {
		const float limit = track_coast_radius(x, z);
		if (radius > limit - 8.0f) {
			const float dx = x / radius, dz = z / radius;
			if (n >= NEAR_MAX)
				n = NEAR_MAX - 1;
			const F3DSCollider shore = { dx * (limit + 4.0f), dz * (limit + 4.0f), 4.0f, 20.0f,
				atan2f(-dz, dx), -50.0f, 200.0f, F3DS_COLLIDER_BOX };
			out[n++] = shore;
		}
	}
	return n;
}

void demo_map_step(const F3DSDemoMap *map, const F3DSVehicleDef *def, F3DSVehicleState *car,
	const F3DSInputState *in, float dt)
{
	F3DSGround ground;
	demo_map_ground(map, &ground);
	physics_step(def, car, in, &ground, dt);
	F3DSCollider near[NEAR_MAX];
	const int n = nearby(map, car->pos.x, car->pos.z, near);
	collision_resolve(def, car, near, n);
}
