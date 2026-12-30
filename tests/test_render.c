#include "test.h"
#include "season.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "canvas.h"
#include "custom.h"
#include "scene.h"
#include "textures.h"

static F3DSVertex s_buffer[F3DS_MESH_TOTAL];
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
		} else if (d->buffer == F3DS_BUF_FLORA) {
			ok &= !(d->flags & F3DS_DRAW_INDEXED) && end <= F3DS_FLORA_MAX_VERTICES;
		} else {
			const int slot = d->buffer - F3DS_BUF_SLOT;
			ok &= slot >= 0 && slot < s_stream.slots0 + s_stream.slots1 && s_stream.slot[slot].ready;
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

static void imported_body(void);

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
			c->cockpitPaint, c->cockpitTrim, c->cockpitGlow, c->steering, c->parkedWheels, c->hull };
		for (unsigned r = 0; r < sizeof(parts) / sizeof(parts[0]); ++r)
			CHECKF(parts[r].count && inside(parts[r]), "car %d part %u", i, r);
		/* Decals: flat quads on the bodywork, within its box. */
		{
			const F3DSCarVisual *vz = catalog_visual(i);
			int stray = 0;
			for (int k = 1; k < F3DS_VINYL_COUNT; ++k) {
				CHECKF(c->vinyl[k].count && inside(c->vinyl[k]), "car %d vinyl %d", i, k);
				for (uint32_t q = 0; q < c->vinyl[k].count; ++q) {
					const F3DSVertex *p = &s_buffer[c->vinyl[k].start + q];
					stray += fabsf(p->x) > vz->halfWidth + 0.03f || fabsf(p->z) > vz->halfLength + 0.03f ||
						p->y < 0.0f || p->y > vz->roofY + 0.06f;
				}
			}
			CHECKF(stray == 0, "car %d: %d decal vertices outside", i, stray);
		}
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
	imported_body();
}

/* An imported body replaces the exterior of one car, in the room after the
 * fixed meshes, and goes away again. */
static void imported_body(void)
{
	char err[F3DS_OBJ_ERR];
	F3DSObjModel model;
	CHECKF(custom_load("models/demo/cars", "/tmp/f3ds-render-cache", "demo-coupe", &model, err), "%s", err);
	if (!model.count)
		return;
	const int car = 3;
	const F3DSMeshes stock = s_meshes;
	custom_activate(car, &model, NULL);
	const F3DSObjModel *models[F3DS_CAR_COUNT] = { NULL };
	models[car] = &model;
	CHECK(meshes_apply_customs(&s_meshes, s_buffer, F3DS_MESH_TOTAL, models));
	const F3DSCarMesh *c = &s_meshes.cars[car];
	CHECK(c->paint.start >= F3DS_MESH_CAPACITY && c->paint.count == model.part[F3DS_OBJ_PAINT].count);
	CHECK(c->trim.count == model.part[F3DS_OBJ_TRIM].count && c->heads.count && c->tails.count && c->glass.count);
	CHECK(c->parkedWheels.start >= F3DS_MESH_CAPACITY && c->parkedWheels.count > 0 &&
		c->parkedWheels.start + c->parkedWheels.count <= F3DS_MESH_TOTAL);
	CHECK(!memcmp(&s_buffer[c->paint.start], &model.verts[model.part[F3DS_OBJ_PAINT].start],
		sizeof(F3DSVertex)));
	/* The cockpit keeps its stock parts; the other cars are untouched. */
	CHECK(c->cockpitPaint.start == stock.cars[car].cockpitPaint.start);
	CHECK(!memcmp(&s_meshes.cars[0], &stock.cars[0], sizeof(F3DSCarMesh)));
	CHECK(fabsf(c->half[2] - 0.5f * (model.hi[2] - model.lo[2])) < 1e-4f);
	/* Parked wheels follow the placement of the body. */
	const F3DSWheelTune *tune = catalog_custom_wheels(car);
	CHECK(tune != NULL);
	float maxX = 0.0f;
	for (uint32_t i = 0; i < c->parkedWheels.count; ++i)
		maxX = fmaxf(maxX, fabsf(s_buffer[c->parkedWheels.start + i].x));
	CHECK(maxX > tune->x[0] && maxX < tune->x[0] + 0.3f);
	/* Not enough room: the car keeps its stock body and the call says so. */
	CHECK(!meshes_apply_customs(&s_meshes, s_buffer, F3DS_MESH_CAPACITY + 100, models));
	CHECK(!memcmp(&s_meshes.cars[car], &stock.cars[car], sizeof(F3DSCarMesh)));
	/* No models at all: everything is stock again. */
	const F3DSObjModel *none[F3DS_CAR_COUNT] = { NULL };
	CHECK(meshes_apply_customs(&s_meshes, s_buffer, F3DS_MESH_TOTAL, none));
	CHECK(!memcmp(s_meshes.cars, stock.cars, sizeof(stock.cars)));
	catalog_clear_custom(car);
	objmodel_free(&model);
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
		texture_paint((F3DSTextureId)id, F3DS_LOOK_CEL | F3DS_LOOK_INK, painted);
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
	CHECK(total < 4096u * 1024u);
}

/* Pure black opaque texels of the foliage atlas, and those on a cell side. */
/* The markings must survive the smallest copy of the road texture, which is
 * the one on screen far ahead. */
static void road_far(void)
{
	static uint8_t px[F3DS_TEX_MAX_PIXELS * 4], smaller[F3DS_TEX_MAX_PIXELS];
	const F3DSTextureInfo *t = texture_info(F3DS_TEX_ROAD);
	/* Few texels along the road (8 m a repeat), many across a column. */
	CHECK(t->width / 8 >= 128 && t->height <= 32);
	for (int look = 0; look < 2; ++look) {
		texture_paint(F3DS_TEX_ROAD, look ? F3DS_LOOK_CEL : 0u, px);
		int w = t->width, h = t->height;
		for (int level = 1; level < t->levels; ++level) {
			texture_downsample(px, w, h, smaller, false);
			w /= 2;
			h /= 2;
			memcpy(px, smaller, (size_t)(w * h * 4));
		}
		const int column = w / 8;
		for (int type = F3DS_ROAD_MAIN; type < F3DS_ROAD_STREET; ++type)
			for (int y = 0; y < h / 2; ++y) { /* where the dashes are painted */
				const uint8_t *row = &px[4 * (y * w + type * column)];
				const int asphalt = row[4 * (column / 3) + 2];
				int edge = 0, centre = 0;
				for (int i = 0; i < column; ++i) {
					const int red = row[4 * i];
					if (i < column / 6 && red > edge)
						edge = red;
					if (i >= column * 2 / 5 && i < column * 3 / 5 && red > centre)
						centre = red;
				}
				CHECKF(edge - asphalt > 70 && centre - asphalt > 70,
					"road %d row %d: asphalt %d edge %d centre %d", type, y, asphalt, edge, centre);
			}
	}
}

static void inked(const uint8_t *px, int *lines, int *sides)
{
	const F3DSTextureInfo *t = texture_info(F3DS_TEX_FOLIAGE);
	const int cell = t->width / F3DS_LEAF_COLUMNS;
	*lines = *sides = 0;
	for (int i = 0; i < t->width * t->height; ++i) {
		const uint8_t *p = &px[4 * i];
		if (p[0] != 8 || p[1] != 8 || p[2] != 8 || p[3] != 255)
			continue;
		++*lines;
		*sides += i % t->width % cell == 0 || i % t->width % cell == cell - 1;
	}
}

static void cel_look(void)
{
	static uint8_t a[F3DS_TEX_MAX_PIXELS * 4], b[F3DS_TEX_MAX_PIXELS * 4];
	/* Every texture paints in every look; the ground gets calmer. */
	const F3DSTextureInfo *g = texture_info(F3DS_TEX_GROUND);
	double grain[2] = { 0.0, 0.0 };
	for (int pass = 0; pass < 2; ++pass) {
		texture_paint(F3DS_TEX_GROUND, pass ? F3DS_LOOK_CEL : 0u, a);
		for (int y = 0; y < g->height; ++y)
			for (int x = 1; x < g->width; ++x)
				grain[pass] += abs(a[4 * (y * g->width + x) + 1] - a[4 * (y * g->width + x - 1) + 1]);
	}
	CHECKF(grain[1] < 0.35 * grain[0], "grain %.0f against %.0f", grain[1], grain[0]);

	int lines, sides;
	texture_paint(F3DS_TEX_FOLIAGE, F3DS_LOOK_CEL | F3DS_LOOK_INK, a);
	inked(a, &lines, &sides);
	CHECKF(lines > 2000 && sides == 0, "%d inked, %d on cell sides", lines, sides);
	texture_paint(F3DS_TEX_FOLIAGE, F3DS_LOOK_CEL, b);
	inked(b, &lines, &sides);
	CHECKF(lines == 0, "%d inked without outlines", lines);

	/* Three flat bands of light, brighter towards the sun, and the same fog. */
	const F3DSTextureInfo *f = texture_info(F3DS_TEX_FOG);
	CHECK(f->format == F3DS_FMT_RGBA8);
	const float sun[3] = { 0.8f, 0.75f, 0.65f }, ambient[3] = { 0.45f, 0.5f, 0.6f };
	texture_paint_light(sun, ambient, a);
	texture_paint(F3DS_TEX_FOG, 0u, b);
	int steps = 0, wrong = 0;
	for (int y = 0; y < f->height; ++y)
		for (int x = 0; x < f->width; ++x) {
			const int at = 4 * (y * f->width + x);
			wrong += a[at + 3] != b[at + 3] || a[at] != a[4 * y * f->width];
			if (x == 0 && y > 0) {
				wrong += a[at] < a[at - 4 * f->width];
				steps += a[at] != a[at - 4 * f->width];
			}
		}
	CHECKF(wrong == 0 && steps == 2, "%d wrong, %d steps", wrong, steps);
	const int top = 4 * (f->height - 1) * f->width;
	CHECK(abs(a[top] - (int)((0.45f * 0.97f + 0.8f * 0.96f) * 127.5f)) <= 2);

	/* RGBA8 as the PICA200 reads it. */
	uint8_t one[64 * 4] = { 0 }, out[64 * 4];
	one[0] = 1; one[1] = 2; one[2] = 3; one[3] = 4;
	CHECK(texture_encode(one, 8, 8, F3DS_FMT_RGBA8, out) == 256);
	int found = 0;
	for (int i = 0; i < 64; ++i)
		found += out[4 * i] == 4 && out[4 * i + 1] == 3 && out[4 * i + 2] == 2 && out[4 * i + 3] == 1;
	CHECK(found == 1);
}


/* Vertices of the solid and building parts of a sector holding only the given props. */
static uint32_t part_vertices(const F3DSWorld *w, const F3DSSector *props, int sx, int sz, int lod, int part)
{
	static F3DSVertex out[SECTOR_LOD0_CAPACITY];
	F3DSSectorMesh m;
	const FVec3 sun = fvec3_normalize(fvec3(0.5f, 0.6f, -0.4f));
	const uint32_t capacity = lod == SECTOR_LOD0 ? SECTOR_LOD0_CAPACITY : SECTOR_LOD1_CAPACITY;
	CHECK(sector_mesh_build(w, props, sx, sz, lod, sun, out, capacity, &m));
	uint32_t n = 0;
	for (int q = 0; q < SECTOR_QUADS; ++q)
		n += m.quad[q].part[part].count;
	return n;
}

/* The 3D models of the scenery: boulders, lamps, poles, signs, vending machines, building relief. */
static void models(const F3DSWorld *w)
{
	static F3DSSector props;
	const int sx = w->sectors / 2, sz = w->sectors / 2;
	const float x = sx * WORLD_SECTOR - w->half + WORLD_SECTOR * 0.3f, z = sz * WORLD_SECTOR - w->half + WORLD_SECTOR * 0.3f;
	const float y = world_terrain_height(w, x, z);
	memset(&props, 0, sizeof(props));
	const uint32_t base = part_vertices(w, &props, sx, sz, SECTOR_LOD0, SPART_SOLID);
	uint32_t counts[3][8];
	static const struct { int kind, variant; float scale; } shape[8] = {
		{ F3DS_PROP_LAMP, 0, 1.0f }, { F3DS_PROP_POLE, 0, 1.0f }, { F3DS_PROP_SIGN, 0, 1.0f },
		{ F3DS_PROP_SIGN, 1, 1.0f }, { F3DS_PROP_SIGN, 2, 1.0f }, { F3DS_PROP_SIGN, 3, 1.0f },
		{ F3DS_PROP_VENDING, 1, 1.0f }, { F3DS_PROP_ROCK, 1, 2.6f } };
	for (int k = 0; k < 8; ++k) {
		memset(&props, 0, sizeof(props));
		props.sx = sx;
		props.sz = sz;
		props.propCount = 1;
		props.props[0] = (F3DSProp){ x, y, z, 0.7f, shape[k].scale, (uint8_t)shape[k].kind, (uint8_t)shape[k].variant, 0 };
		counts[0][k] = part_vertices(w, &props, sx, sz, SECTOR_LOD0, SPART_SOLID) - base;
		counts[1][k] = part_vertices(w, &props, sx, sz, SECTOR_LOD1, SPART_SOLID);
	}
	printf("  models: lamp %u pole %u signs %u %u %u %u vending %u rock %u vertices\n", counts[0][0], counts[0][1],
		counts[0][2], counts[0][3], counts[0][4], counts[0][5], counts[0][6], counts[0][7]);
	CHECK(counts[0][0] >= 200 && counts[0][0] <= 600);   /* lamp: base, shaft, bent arm, lantern */
	CHECK(counts[0][1] >= 200 && counts[0][1] <= 600);   /* pole: arms, insulators */
	for (int k = 2; k <= 5; ++k)
		CHECKF(counts[0][k] >= 40 && counts[0][k] <= 400, "sign %d: %u", k - 2, counts[0][k]);
	CHECK(counts[0][6] >= 100 && counts[0][6] <= 300);   /* vending machine */
	CHECK(counts[0][7] >= 250 && counts[0][7] <= 1200);  /* a big boulder with satellites and a second tier */
	/* Small things are only modelled up close. */
	CHECK(counts[1][0] == 0 && counts[1][1] == 0 && counts[1][2] == 0 && counts[1][6] == 0);
	/* Every model is built twice the same: the sector does not depend on the number of builds. */
	memset(&props, 0, sizeof(props));
	props.sx = sx;
	props.sz = sz;
	props.propCount = 1;
	props.props[0] = (F3DSProp){ x, y, z, 0.7f, 2.6f, F3DS_PROP_ROCK, 1, 0 };
	CHECK(part_vertices(w, &props, sx, sz, SECTOR_LOD0, SPART_SOLID) == part_vertices(w, &props, sx, sz, SECTOR_LOD0, SPART_SOLID));
	/* Towns: the buildings carry doors, awnings, balconies and rooftops. */
	static F3DSSector town;
	const int tx = (int)((w->sites[0].x + w->half) / WORLD_SECTOR), tz = (int)((w->sites[0].z + w->half) / WORLD_SECTOR);
	props_build(w, tx, tz, &town);
	const int cell = tz * w->sectors + tx;
	const int buildings = w->sectorBuildings[cell + 1] - w->sectorBuildings[cell];
	const uint32_t detailed = part_vertices(w, &town, tx, tz, SECTOR_LOD0, SPART_BUILDING);
	const uint32_t simple = part_vertices(w, &town, tx, tz, SECTOR_LOD1, SPART_BUILDING);
	printf("  town sector: %d buildings, %u vertices up close, %u far\n", buildings, detailed, simple);
	CHECK(buildings > 3 && detailed > simple * 2);
}

/* Ground detail around the car: every sector, both levels, several islands. */
/* Leaves and roofs carry the colours of the season: autumn is redder than spring, winter whiter. */
static void season_baked(const F3DSWorld *w)
{
	static F3DSSector props;
	static F3DSVertex out[SECTOR_LOD0_CAPACITY];
	const FVec3 sun = fvec3_normalize(fvec3(0.5f, 0.6f, -0.4f));
	double red[3] = { 0, 0, 0 }, green[3] = { 0, 0, 0 }, roof[3] = { 0, 0, 0 };
	uint32_t solid[3] = { 0, 0, 0 };
	const int stages[3] = { season_stage(0, 0.5f), season_stage(2, 0.5f), season_stage(3, 0.5f) }; /* spring, autumn, winter */
	int seen = 0;
	for (int sz = 0; sz < w->sectors && seen < 12; ++sz)
		for (int sx = 0; sx < w->sectors && seen < 12; ++sx) {
			props_build(w, sx, sz, &props);
			uint32_t counts[3] = { 0, 0, 0 };
			for (int k = 0; k < 3; ++k) {
				F3DSSectorMesh m;
				CHECK(sector_mesh_build_season(w, &props, sx, sz, SECTOR_LOD0, sun, stages[k], out, SECTOR_LOD0_CAPACITY, &m));
				for (int q = 0; q < SECTOR_QUADS; ++q) {
					const F3DSRange f = m.quad[q].part[SPART_FOLIAGE], b = m.quad[q].part[SPART_BUILDING];
					for (uint32_t i = f.start; i < f.start + f.count; ++i) {
						red[k] += out[i].r;
						green[k] += out[i].g;
						++counts[k];
					}
					solid[k] += m.quad[q].part[SPART_SOLID].count;
					for (uint32_t i = b.start; i < b.start + b.count; ++i)
						roof[k] += out[i].r + out[i].g + out[i].b;
				}
			}
			CHECK(counts[0] == counts[1]); /* only the colours change (bare trees free a few vertices) */
			seen += counts[0] > 0;
		}
	CHECK(red[1] / fmax(green[1], 1.0) > red[0] / fmax(green[0], 1.0) * 1.8); /* russet leaves */
	CHECK(roof[2] >= roof[0]);
	CHECK(solid[2] <= solid[0] && solid[1] == solid[0]); /* bare trees take fewer vertices; autumn keeps its leaves */
	/* No stage: the plain build, byte for byte. */
	F3DSSectorMesh a, b;
	static F3DSVertex other[SECTOR_LOD0_CAPACITY];
	props_build(w, w->sectors / 2, w->sectors / 2, &props);
	CHECK(sector_mesh_build(w, &props, w->sectors / 2, w->sectors / 2, SECTOR_LOD0, sun, out, SECTOR_LOD0_CAPACITY, &a));
	CHECK(sector_mesh_build_season(w, &props, w->sectors / 2, w->sectors / 2, SECTOR_LOD0, sun, -1, other, SECTOR_LOD0_CAPACITY, &b));
	CHECK(a.vertices == b.vertices && memcmp(out, other, a.vertices * sizeof(F3DSVertex)) == 0);
}

/* Solid trees: with the setting on, the forest trees come as volumes too, within the room of the buffer. */
static void tree_detail(F3DSWorld *w)
{
	static F3DSSector props;
	static F3DSVertex out[SECTOR_LOD0_CAPACITY];
	const FVec3 sun = fvec3_normalize(fvec3(0.5f, 0.6f, -0.4f));
	const uint8_t before = w->treeDetail;
	uint64_t total[3] = { 0 };
	uint32_t most[3] = { 0 };
	int failed = 0;
	for (int detail = 0; detail < 3; ++detail) {
		w->treeDetail = (uint8_t)detail;
		for (int sz = 0; sz < w->sectors; ++sz)
			for (int sx = 0; sx < w->sectors; ++sx) {
				props_build(w, sx, sz, &props);
				F3DSSectorMesh m;
				failed += !sector_mesh_build(w, &props, sx, sz, SECTOR_LOD0, sun, out, SECTOR_LOD0_CAPACITY, &m);
				CHECK(m.vertices <= SECTOR_LOD0_CAPACITY);
				total[detail] += m.vertices;
				if (m.vertices > most[detail])
					most[detail] = m.vertices;
			}
	}
	w->treeDetail = before;
	/* Grass: tufts of solid blades where the trees left room, never past the buffer. */
	const uint8_t grassBefore = w->grass;
	uint64_t grass[3] = { 0 };
	/* The grass baked into the sectors: the cel look. */
	const uint8_t flora = w->floraModels;
	w->floraModels = 0;
	for (int level = 0; level < 3; ++level) {
		w->grass = (uint8_t)level;
		for (int sz = 0; sz < w->sectors; ++sz)
			for (int sx = 0; sx < w->sectors; ++sx) {
				props_build(w, sx, sz, &props);
				F3DSSectorMesh m;
				failed += !sector_mesh_build(w, &props, sx, sz, SECTOR_LOD0, sun, out, SECTOR_LOD0_CAPACITY, &m);
				CHECK(m.vertices <= SECTOR_LOD0_CAPACITY && m.vertices % 3 == 0);
				grass[level] += m.vertices;
				if (level == 0 || level == 1)
					for (uint32_t v = 0; v < m.vertices; ++v)
						CHECK(isfinite(out[v].x) && isfinite(out[v].y) && isfinite(out[v].z));
			}
	}
	w->grass = grassBefore;
	w->floraModels = flora;
	printf("  grass: sector vertices %llu / %llu / %llu\n", (unsigned long long)grass[0],
		(unsigned long long)grass[1], (unsigned long long)grass[2]);
	CHECK(grass[1] > grass[0] && grass[2] > grass[1]);
	printf("  tree detail: sector vertices %llu / %llu / %llu, most %u / %u / %u\n", (unsigned long long)total[0],
		(unsigned long long)total[1], (unsigned long long)total[2], most[0], most[1], most[2]);
	CHECK(failed == 0);
	CHECK(total[1] > total[0]);   /* the forest trees became volumes */
}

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
	int outlined = 0, unwanted = 0, inked = 0, inkLod1 = 0;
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
						if (p == SPART_INK) {
							if (lod == SECTOR_LOD0) inked += r.count > 0; else inkLod1 += r.count > 0;
							if (r.count) invalid += r.start < m.quad[q].part[SPART_FOLIAGE].start + m.quad[q].part[SPART_FOLIAGE].count;
						}
						/* Hulls only around the buildings of the detailed level. */
						if (p == SPART_OUTLINE && r.count) {
							outlined++;
							unwanted += lod != SECTOR_LOD0 || !m.quad[q].part[SPART_BUILDING].count;
						}
					}
				for (uint32_t i = 0; i < m.vertices; ++i)
					invalid += !isfinite(out[i].x) || !isfinite(out[i].y) || !isfinite(out[i].z) ||
						out[i].x < -40.0f || out[i].x > WORLD_SECTOR + 40.0f ||
						out[i].z < -40.0f || out[i].z > WORLD_SECTOR + 40.0f;
			}
		}
	/* Solid trees get a black shell, after the foliage, only in the detailed level. */
	CHECK(inked > 0 && inkLod1 == 0);
	printf("  seed %u sectors: at most %u / %u vertices\n", w->seed, most[0], most[1]);
	CHECKF(failed == 0, "%d sectors do not fit", failed);
	CHECKF(invalid == 0, "%d invalid values", invalid);
	CHECKF(outlined > 20 && unwanted == 0, "%d outlined, %d unwanted", outlined, unwanted);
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
	/* In winter the tree tops of the far mesh are not the summer green. */
	static F3DSVertex winter[FAR_VERTICES_MAX];
	static F3DSFarMesh fw;
	static uint16_t winterIndices[FAR_INDICES_MAX];
	far_mesh_build_season(w, sun, season_stage(3, 0.5f), winter, winterIndices, &fw);
	uint32_t differ = 0, count = 0;
	for (int s = 0; s < w->sectors * w->sectors; ++s)
		for (uint32_t i = 0; i < fm.sector[s].count; ++i) {
			const uint16_t k = s_farIndices[fm.sector[s].start + i];
			differ += far[k].r != winter[k].r || far[k].g != winter[k].g || far[k].b != winter[k].b;
			++count;
		}
	CHECK(differ > 100 && count == used);
}

/* Builds until nothing is left to do. */
static int settle(float x, float z, float near, float mid, FVec3 sun)
{
	F3DSJob job;
	int jobs = 0;
	while (jobs < 300 && stream_plan(&s_stream, x, z, near, mid, sun, &job)) {
		stream_build(&s_stream, &job);
		stream_commit(&s_stream, &job);
		++jobs;
	}
	CHECK(jobs < 300);
	return jobs;
}

/* Every sector in range has its level, whatever the way the camera came. */
static const float presetNear[3] = { 130.0f, 130.0f, 130.0f };
static const float presetMid[3] = { 300.0f, 450.0f, 620.0f };
static const float presetView[3] = { 1400.0f, 2200.0f, 3000.0f };

static void covered(float x, float z, float near, float mid)
{
	const F3DSWorld *w = &s_app.world;
	int missing = 0;
	for (int sz = 0; sz < w->sectors; ++sz)
		for (int sx = 0; sx < w->sectors; ++sx) {
			const float d = stream_sector_distance(w, x, z, sx, sz);
			if (d <= near)
				missing += !stream_find(&s_stream, sx, sz, SECTOR_LOD0);
			if (d <= mid)
				missing += !stream_find(&s_stream, sx, sz, SECTOR_LOD1);
		}
	CHECKF(missing == 0, "%d sectors missing at %.0f %.0f", missing, x, z);
	CHECK(stream_far(&s_stream) != NULL);
}

/* The nearest sectors of each level are the ones kept when slots run out. */
static void nearest_kept(float x, float z, float radius, int lod)
{
	const F3DSWorld *w = &s_app.world;
	float worst = 0.0f, closest = 1e9f;
	int missing = 0;
	for (int sz = 0; sz < w->sectors; ++sz)
		for (int sx = 0; sx < w->sectors; ++sx) {
			const float d = stream_sector_distance(w, x, z, sx, sz);
			if (d > radius)
				continue;
			if (stream_find(&s_stream, sx, sz, lod)) {
				worst = fmaxf(worst, d);
			} else {
				closest = fminf(closest, d);
				++missing;
			}
		}
	CHECK(missing > 0);
	CHECKF(closest + 1.5f >= worst, "kept one at %.0f, left one at %.0f", worst, closest);
}

static void slots(void)
{
	int a, b;
	stream_fit(0, &a, &b);
	CHECK(a == STREAM_SLOTS0_MIN && b == STREAM_SLOTS1_MIN);
	stream_fit(STREAM_VERTICES(STREAM_SLOTS0_FULL, STREAM_SLOTS1_FULL) * sizeof(F3DSVertex), &a, &b);
	CHECKF(a == STREAM_SLOTS0_FULL && b == STREAM_SLOTS1_FULL, "%d %d", a, b);
	stream_fit((size_t)256 << 20, &a, &b);
	CHECK(a == STREAM_SLOTS0_MAX && b == STREAM_SLOTS1_MAX);
	int last0 = 0, last1 = 0, over = 0, shrank = 0;
	for (size_t mb = 6; mb <= 48; ++mb) {
		stream_fit(mb << 20, &a, &b);
		over += STREAM_VERTICES(a, b) * sizeof(F3DSVertex) > (mb << 20) &&
			(a > STREAM_SLOTS0_MIN || b > STREAM_SLOTS1_MIN);
		shrank += a < last0 || b < last1;
		last0 = a;
		last1 = b;
	}
	CHECK(over == 0 && shrank == 0);
}

static void streaming(const F3DSWorld *w)
{
	const FVec3 noon = fvec3_normalize(fvec3(0.1f, 0.9f, -0.4f));
	const FVec3 evening = fvec3_normalize(fvec3(0.9f, 0.3f, -0.3f));
	slots();
	stream_reset(&s_stream, NULL);
	F3DSJob job;
	CHECK(!stream_plan(&s_stream, 0.0f, 0.0f, 130.0f, 450.0f, noon, &job));
	stream_reset(&s_stream, w);
	CHECK(stream_plan(&s_stream, w->spawnX, w->spawnZ, 130.0f, 450.0f, noon, &job));
	/* The ground under the car comes first. */
	CHECK(job.kind == STREAM_JOB_SECTOR && job.lod == SECTOR_LOD0 &&
		stream_sector_distance(w, w->spawnX, w->spawnZ, job.sx, job.sz) == 0.0f);
	for (int d = 0; d < 3; ++d) {
		const float near = presetNear[d], mid = presetMid[d];
		stream_reset(&s_stream, w);
		settle(w->spawnX, w->spawnZ, near, mid, noon);
		covered(w->spawnX, w->spawnZ, near, mid);
		CHECK(settle(w->spawnX, w->spawnZ, near, mid, noon) == 0);
		/* Corners are the worst case for the number of slots. */
		for (int k = 0; k < 40; ++k) {
			const float x = -3000.0f + k * 151.0f + (k % 3) * 0.5f, z = (k % 5) * 256.0f - 512.0f;
			settle(x, z, near, mid, noon);
			covered(x, z, near, mid);
		}
		settle(-w->half + 1.0f, -w->half + 1.0f, near, mid, noon);
		covered(-w->half + 1.0f, -w->half + 1.0f, near, mid);
	}
	/* A new season stage rebuilds what is built, nearest first, and nothing else. */
	stream_reset(&s_stream, w);
	CHECK(s_stream.season == -1);
	settle(w->spawnX, w->spawnZ, 130.0f, 300.0f, noon);
	const int built = s_stream.builds > 0;
	CHECK(built && settle(w->spawnX, w->spawnZ, 130.0f, 300.0f, noon) == 0);
	s_stream.season = 7;
	const int redone = settle(w->spawnX, w->spawnZ, 130.0f, 300.0f, noon);
	CHECK(redone > 0);
	for (int i = 0; i < s_stream.slots0 + s_stream.slots1; ++i)
		CHECK(!s_stream.slot[i].ready || s_stream.slot[i].season == 7);
	CHECK(settle(w->spawnX, w->spawnZ, 130.0f, 300.0f, noon) == 0);
	s_stream.season = -1;
	/* The longest distances: more than the slots can hold. */
	stream_reset(&s_stream, w);
	for (int k = 0; k < 12; ++k) {
		const float x = -900.0f + k * 163.0f, z = 100.0f - k * 31.0f;
		settle(x, z, F3DS_LOD_NEAR_MAX, F3DS_LOD_MID_MAX, noon);
		nearest_kept(x, z, F3DS_LOD_MID_MAX, SECTOR_LOD1);
		CHECK(settle(x, z, F3DS_LOD_NEAR_MAX, F3DS_LOD_MID_MAX, noon) == 0);
	}
	/* A detailed distance beyond the simple one is still covered. */
	stream_reset(&s_stream, w);
	settle(w->spawnX, w->spawnZ, 200.0f, 150.0f, noon);
	covered(w->spawnX, w->spawnZ, 200.0f, 200.0f);
	/* A meaningful turn of the light rebuilds what is near, once. */
	settle(w->spawnX, w->spawnZ, 130.0f, 450.0f, noon);
	CHECK(settle(w->spawnX, w->spawnZ, 130.0f, 450.0f, evening) > 5);
	CHECK(settle(w->spawnX, w->spawnZ, 130.0f, 450.0f, evening) == 0);
	CHECK(s_stream.overflows == 0);
}

/* Grass, herds and birds drawn around a car standing in the open. */
static void flora_scene(void)
{
	static F3DSFlora flora;
	static F3DSVertex models[F3DS_FLORA_MAX_VERTICES];
	CHECK(flora_build(&flora.lib, models, F3DS_FLORA_MAX_VERTICES));
	const F3DSWorld *w = &s_app.world;
	F3DSView v;
	app_view(&s_app, &v);
	v.garageScene = false;
	v.cel = false;
	v.grass = 3;
	v.grassReach = 36.0f;
	v.animals = true;
	v.world = w;
	int patches = 0, sparse = 0;
	uint32_t full = 0, thin = 0;
	for (int site = 0; site < w->siteCount && patches <= 10; ++site) {
		const F3DSSite *p = &w->sites[site];
		const float x = p->roadX, z = p->roadZ;
		v.pos = fvec3(x, world_height(w, x, z), z);
		v.eye = fvec3(x, v.pos.y + 3.0f, z - 8.0f);
		v.target = fvec3(x, v.pos.y, z + 10.0f);
		s_scene.flora = &flora;
		scene_build(&s_scene, &s_meshes, NULL, &v);
		check_scene();
		patches = s_scene.floraPatches;
		if (patches > 10) {
			for (int i = 0; i < s_scene.count; ++i)
				if (s_scene.draws[i].material == F3DS_MAT_FLORA) {
					full += s_scene.draws[i].range.count;
					CHECK(s_scene.draws[i].range.start + s_scene.draws[i].range.count <= flora.lib.count);
				}
			v.grass = 1;
			scene_build(&s_scene, &s_meshes, NULL, &v);
			sparse = s_scene.floraPatches;
			for (int i = 0; i < s_scene.count; ++i)
				if (s_scene.draws[i].material == F3DS_MAT_FLORA)
					thin += s_scene.draws[i].range.count;
		}
	}
	printf("  flora scene: %d patches, %u vertices (%u when thin)\n", patches, full, thin);
	CHECK(patches > 10 && sparse > 0 && thin < full && full < 90000);
	s_scene.flora = NULL;
}

static void scenes(void)
{
	F3DSView v;
	/* These checks are written for the cel look without image effects. */
	s_app.settings.style = F3DS_STYLE_CEL;
	s_app.settings.postFx = 0;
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
	/* Fitted parts show on the car: a fully tuned def draws more than the stock one. */
	{
		F3DSVehicleDef tuned = *v.def, stock;
		catalog_def(v.carId, &stock);
		tuned.intakeLevel = tuned.exhaustLevel = 3;
		tuned.downforce = stock.downforce + 0.6f;
		tuned.mass = stock.mass * 0.9f;
		const F3DSVehicleDef *keep = v.def;
		v.def = &stock;
		scene_build(&s_scene, &s_meshes, NULL, &v);
		const int base = s_scene.count;
		v.def = &tuned;
		scene_build(&s_scene, &s_meshes, NULL, &v);
		check_scene();
		CHECK(s_scene.count > base);
		v.def = keep;
		scene_build(&s_scene, &s_meshes, NULL, &v);
	}
	/* Cel shading is the default: the car and its reflection are outlined. */
	CHECK(v.cel && v.outlines && find(F3DS_MAT_OUTLINE));
	v.outlines = false;
	scene_build(&s_scene, &s_meshes, NULL, &v);
	CHECK(!find(F3DS_MAT_OUTLINE));

	s_app.screen = F3DS_SCREEN_DRIVE;
	uint32_t worst[4] = { 0 };
	int draws[4] = { 0 };
	static const float hours[] = { 8.0f, 13.0f, 18.7f, 0.5f };
	const F3DSWorld *w = &s_app.world;
	for (int site = 0; site < w->siteCount; ++site) {
		const F3DSSite *p = &w->sites[site];
		s_app.car.pos = s_app.prevPos = fvec3(p->roadX, world_height(w, p->roadX, p->roadZ), p->roadZ);
		s_app.car.yaw = s_app.prevYaw = p->roadYaw;
		s_app.car.orient = s_app.prevOrient = quat_yaw(p->roadYaw);
		s_app.hour = hours[site % 4];
		for (int d = 0; d < 4; ++d) {
			/* Short, medium, long, then everything at its largest. */
			s_app.settings.lodNear = d < 3 ? (int)presetNear[d] : F3DS_LOD_NEAR_MAX;
			s_app.settings.lodMid = d < 3 ? (int)presetMid[d] : F3DS_LOD_MID_MAX;
			s_app.settings.viewDistance = d < 3 ? (int)presetView[d] : F3DS_VIEW_MAX;
			s_app.camera.mode = F3DS_CAM_CHASE;
			F3DSInputState still;
			memset(&still, 0, sizeof(still));
			camera_update(&s_app.camera, catalog_visual(s_app.garage.selected), s_app.car.pos,
				quat_yaw(p->roadYaw), 0.0f, &still, 0.0f);
			app_view(&s_app, &v);
			F3DSDaylight day;
			daylight_compute(v.hour, &day);
			stream_reset(&s_stream, w);
			settle(v.eye.x, v.eye.z, v.lodNear, v.lodMid, day.light);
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
	for (int d = 0; d < 4; ++d)
		printf("  worst frame, distances %d: %u vertices in %d draws\n", d, worst[d], draws[d]);
	CHECK(worst[0] <= worst[1] && worst[1] <= worst[2] && worst[2] <= worst[3]);
	/* The default distances stay light for the GPU. */
	CHECK(worst[1] < 250000);
	CHECKF(draws[3] < F3DS_SCENE_MAX_DRAWS * 3 / 4, "%d", draws[3]);
	s_app.settings.lodNear = 130;
	s_app.settings.lodMid = 450;
	s_app.settings.viewDistance = 2200;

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
	settle(v.eye.x, v.eye.z, v.lodNear, v.lodMid, day.light);
	scene_build(&s_scene, &s_meshes, &s_stream, &v);
	CHECK(find(F3DS_MAT_SHADOW) && find(F3DS_MAT_CAR_SHADOW) && find(F3DS_MAT_BUILDING));
	CHECK(!find(F3DS_MAT_GLOW) && !find(F3DS_MAT_STARS) && s_scene.windowGlow[0] == 0.0f);
	/* Buildings and cars are outlined, or nothing is. */
	CHECK(find(F3DS_MAT_OUTLINE));
	int hulls = 0;
	for (int i = 0; i < s_scene.count; ++i)
		hulls += s_scene.draws[i].material == F3DS_MAT_OUTLINE && s_scene.draws[i].buffer >= F3DS_BUF_SLOT;
	CHECK(hulls > 0);
	v.outlines = false;
	scene_build(&s_scene, &s_meshes, &s_stream, &v);
	check_scene();
	CHECK(!find(F3DS_MAT_OUTLINE) && find(F3DS_MAT_BUILDING));
	v.outlines = true;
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

	/* A checkpoint gate and a few other cars are drawn when asked for. */
	int emissive = 0, paints = 0;
	for (int i = 0; i < s_scene.count; ++i) {
		emissive += s_scene.draws[i].material == F3DS_MAT_EMISSIVE && s_scene.draws[i].buffer == F3DS_BUF_FX;
		paints += s_scene.draws[i].material == F3DS_MAT_PAINT;
	}
	CHECK(emissive == 0);
	v.raceGate = true;
	v.raceGateFinish = false;
	v.raceGatePos = fvec3_add(v.pos, fvec3(0.0f, 0.0f, 25.0f));
	v.raceGateYaw = 0.0f;
	v.raceGateHalf = 6.0f;
	F3DSOtherCar others[2];
	memset(others, 0, sizeof(others));
	for (int k = 0; k < 2; ++k) {
		others[k].pos = fvec3_add(v.pos, fvec3(-3.0f + 6.0f * k, 0.0f, 18.0f + 6.0f * k));
		others[k].orient = quat_yaw(0.0f);
		others[k].car = k;
		others[k].paint = k + 1;
	}
	v.others = others;
	v.otherCount = 2;
	v.eye = fvec3_add(v.pos, fvec3(0.0f, 3.0f, -7.0f));
	static F3DSVertex gateRoom[F3DS_FX_VERTICES];
	s_scene.fx = gateRoom;
	s_scene.fxCapacity = F3DS_FX_VERTICES;
	scene_build(&s_scene, &s_meshes, &s_stream, &v);
	check_scene();
	int gates = 0, more = 0;
	for (int i = 0; i < s_scene.count; ++i) {
		gates += s_scene.draws[i].material == F3DS_MAT_EMISSIVE && s_scene.draws[i].buffer == F3DS_BUF_FX;
		more += s_scene.draws[i].material == F3DS_MAT_PAINT;
	}
	CHECK(gates >= 1);
	CHECKF(more >= paints + 2, "other cars: %d paint draws, was %d", more, paints);
	/* The look of the player's car: finish, decal and body kit add draws, all valid. */
	v.raceGate = false;
	v.otherCount = 0;
	s_scene.fx = NULL;
	s_scene.fxCapacity = s_scene.fxCount = 0;
	const int paint0 = v.paint;
	int plainDraws = 0;
	for (int level = 0; level < F3DS_BODYKIT_COUNT; ++level) {
		v.paint = paint_pack(paint_base(paint0), 0, level, 0, 0);
		scene_build(&s_scene, &s_meshes, &s_stream, &v);
		check_scene();
		if (level == 0)
			plainDraws = s_scene.count;
		else
			CHECKF(s_scene.count > plainDraws, "kit %d: %d draws, plain %d", level, s_scene.count, plainDraws);
	}
	for (int vinyl = 1; vinyl < F3DS_VINYL_COUNT; ++vinyl) {
		v.paint = paint_pack(paint_base(paint0), 2, 0, vinyl, 3);
		scene_build(&s_scene, &s_meshes, &s_stream, &v);
		check_scene();
		CHECK(s_scene.count == plainDraws + 1);
	}
	v.paint = paint_pack(paint_base(paint0), 1, 0, 0, 0); /* matte: the body goes through the plain material */
	scene_build(&s_scene, &s_meshes, &s_stream, &v);
	check_scene();
	CHECK(s_scene.count == plainDraws);
	v.paint = paint0;
	v.raceGate = false;
	v.otherCount = 0;
	s_scene.fx = NULL;
	s_scene.fxCapacity = s_scene.fxCount = 0;
	v.shadows = 0;
	scene_build(&s_scene, &s_meshes, &s_stream, &v);
	CHECK(!find(F3DS_MAT_SHADOW) && !find(F3DS_MAT_CAR_SHADOW));
	v.shadows = 1;
	v.hour = 23.5f;
	scene_build(&s_scene, &s_meshes, &s_stream, &v);
	CHECK(find(F3DS_MAT_GLOW) && find(F3DS_MAT_STARS) && contains(s_meshes.beam) &&
		s_scene.windowGlow[0] > 0.5f);

	const int lightLevel = v.lightLevel;
	v.lightLevel = 0; /* the flat beam keeps the count below simple */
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
	CHECKF(mark && cloud && s_scene.fxCount == 12, "fx %u", (unsigned)s_scene.fxCount);
	{
		/* The vignette adds its dark blobs, and nothing when it is off. */
		v.postFx = 1;
		scene_build(&s_scene, &s_meshes, &s_stream, &v);
		check_scene();
		CHECKF(s_scene.fxCount == 12 + 6 * F3DS_VIGNETTE_BLOBS, "fx %u", (unsigned)s_scene.fxCount);
		v.postFx = 0;
		scene_build(&s_scene, &s_meshes, &s_stream, &v);
		CHECK(s_scene.fxCount == 12);
	}
	{
		/* The full dynamic light drapes the headlights over the ground. */
		const uint32_t flat = s_scene.fxCount;
		(void)flat;
		v.lightLevel = lightLevel;
		v.state = &s_app.car;
		v.braking = true;
		scene_build(&s_scene, &s_meshes, &s_stream, &v);
		int glows = 0;
		for (int i = 0; i < s_scene.count; ++i)
			if (s_scene.draws[i].material == F3DS_MAT_GLOW && s_scene.draws[i].buffer == F3DS_BUF_FX) {
				++glows;
				CHECK(s_scene.draws[i].range.count % 6 == 0 && s_scene.draws[i].tint[3] > 0.0f);
			}
		CHECK(glows == 2 && s_scene.fxCount <= F3DS_FX_VERTICES);
		v.lightLevel = 1;
		scene_build(&s_scene, &s_meshes, &s_stream, &v);
		glows = 0;
		for (int i = 0; i < s_scene.count; ++i)
			if (s_scene.draws[i].material == F3DS_MAT_GLOW && s_scene.draws[i].buffer == F3DS_BUF_FX)
				++glows;
		CHECK(glows == 1);
		v.lightLevel = 0;
		v.braking = false;
		scene_build(&s_scene, &s_meshes, &s_stream, &v);
	}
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
		const float at = p->y + 0.5f;
		const float lift = world_deck_lift_at(w, p->x, p->z, at);
		sunk += !(lift >= 0.085f && lift <= 0.15f) ||
			world_visual_height_at(w, p->x, p->z, at) <
				world_height_at(w, p->x, p->z, at) + 0.085f;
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

/* Trees listed one by one: each at most once, inside the sector and its bounds. */
static void tree_records(F3DSWorld *w)
{
	static F3DSVertex out[SECTOR_LOD0_CAPACITY];
	static F3DSSector props;
	const FVec3 sun = fvec3_normalize(fvec3(0.5f, 0.6f, -0.4f));
	const uint8_t models = w->treeModels, detail = w->treeDetail;
	w->treeDetail = 2;
	uint32_t listed = 0, standing = 0, bad = 0;
	int failed = 0;
	for (int sz = 0; sz < w->sectors; ++sz)
		for (int sx = 0; sx < w->sectors; ++sx) {
			props_build(w, sx, sz, &props);
			for (int k = 0; k < props.propCount; ++k)
				standing += props.props[k].kind <= F3DS_PROP_BUSH || props.props[k].kind == F3DS_PROP_OAK;
			F3DSSectorMesh m;
			w->treeModels = 1;
			failed += !sector_mesh_build(w, &props, sx, sz, SECTOR_LOD0, sun, out, SECTOR_LOD0_CAPACITY, &m);
			for (int q = 0; q < SECTOR_QUADS; ++q) {
				const F3DSRange r = m.quad[q].part[SPART_TREES];
				listed += r.count;
				for (uint32_t i = r.start; i < r.start + r.count; ++i) {
					float tw, th, yaw, tint[3];
					int kind;
					trees_unpack(&out[i], &tw, &th, &yaw, &kind, tint);
					bad += tw < 0.2f || th < 0.2f || out[i].x < -40.0f || out[i].x > WORLD_SECTOR + 40.0f ||
						out[i].y + th > m.quad[q].cy + m.quad[q].radius + 0.1f;
				}
			}
		}
	w->treeModels = models;
	w->treeDetail = detail;
	printf("  trees one by one: %u listed of %u\n", listed, standing);
	CHECKF(failed == 0, "%d sectors with listed trees do not fit", failed);
	CHECKF(bad == 0, "%u bad records", bad);
	CHECK(listed > 100 && listed <= standing);
}

void test_flora(const F3DSWorld *w);

void test_render(void)
{
	char dir[512];
	snprintf(dir, sizeof dir, "%s/f3ds-render-XXXXXX", f3ds_test_tmp());
	if (!mkdtemp(dir)) { CHECK(false); return; }
	app_init(&s_app, dir);
	CHECK(app_load_world(&s_app, NULL, NULL));
	const size_t usual = STREAM_VERTICES(STREAM_SLOTS0_FULL, STREAM_SLOTS1_FULL);
	F3DSVertex *vertices = malloc(sizeof(F3DSVertex) * STREAM_VERTICES(STREAM_SLOTS0_MAX, STREAM_SLOTS1_MAX));
	F3DSVertex *far = malloc(sizeof(F3DSVertex) * FAR_VERTICES_MAX * 2);
	CHECK(vertices && far);
	if (vertices && far && s_app.worldReady) {
		printf("  streamed geometry: %u KiB, far mesh %u KiB\n",
			(unsigned)(sizeof(F3DSVertex) * usual / 1024),
			(unsigned)(sizeof(F3DSVertex) * FAR_VERTICES_MAX * 2 / 1024));
		geometry();
		textures();
		road_far();
		cel_look();
		sectors(&s_app.world);
		tree_detail(&s_app.world);
		tree_records(&s_app.world);
		test_flora(&s_app.world);
		models(&s_app.world);
		season_baked(&s_app.world);
		stream_init(&s_stream, vertices, STREAM_SLOTS0_FULL, STREAM_SLOTS1_FULL, far, s_farIndices,
			s_farScratch);
		streaming(&s_app.world);
		/* As on a console with plenty of memory: the most to draw. */
		stream_init(&s_stream, vertices, STREAM_SLOTS0_MAX, STREAM_SLOTS1_MAX, far, s_farIndices,
			s_farScratch);
		scenes();
		flora_scene();
		drawn_ground(&s_app.world);
		canvas();
	}
	free(vertices);
	free(far);
	app_free(&s_app);
}
