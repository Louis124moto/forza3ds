#include "test.h"
#include "objmodel.h"
#include <stdlib.h>
#include <string.h>

/* An OBJ box with quads, wound outwards, in the given material. Vertex
 * numbering continues from "base" (the caller counts 8 per box). */
static int box(char *out, size_t cap, int base, const char *mat, float x0, float y0, float z0,
	float x1, float y1, float z1)
{
	char t[900];
	const int n = snprintf(t, sizeof(t),
		"usemtl %s\nv %g %g %g\nv %g %g %g\nv %g %g %g\nv %g %g %g\n"
		"v %g %g %g\nv %g %g %g\nv %g %g %g\nv %g %g %g\n"
		"f %d %d %d %d\nf %d %d %d %d\nf %d %d %d %d\nf %d %d %d %d\nf %d %d %d %d\nf %d %d %d %d\n",
		mat, x0, y0, z0, x1, y0, z0, x1, y0, z1, x0, y0, z1,
		x0, y1, z0, x1, y1, z0, x1, y1, z1, x0, y1, z1,
		base + 1, base + 4, base + 3, base + 2, /* bottom, down */
		base + 5, base + 6, base + 7, base + 8, /* top */
		base + 1, base + 2, base + 6, base + 5, /* -z */
		base + 3, base + 4, base + 8, base + 7, /* +z */
		base + 2, base + 3, base + 7, base + 6, /* +x */
		base + 4, base + 1, base + 5, base + 8); /* -x */
	if ((size_t)strlen(out) + (size_t)n >= cap)
		return base;
	strcat(out, t);
	return base + 8;
}

static const char MTL[] =
	"newmtl Carrosserie\nKd 0.8 0.1 0.1\n"
	"newmtl Vitres\nKd 0.9 0.9 0.9\n"
	"newmtl Phare_avant\nKd 1 1 1\n"
	"newmtl feu_arriere\nKd 0.2 0.2 0.2\n"
	"newmtl Bumper\nKd 0.3 0.35 0.4\n"
	"newmtl Wheel_rubber\nKd 0 0 0\n";

static char g_obj[8192];

/* A car-like set of boxes: 4 m long (along z), 1.8 m wide, 1.2 m high, model
 * origin at the corner of the bounds. */
static void make_car(void)
{
	g_obj[0] = '\0';
	int v = 0;
	v = box(g_obj, sizeof(g_obj), v, "Carrosserie", 0, 0.3f, 0, 1.8f, 0.9f, 4.0f);
	v = box(g_obj, sizeof(g_obj), v, "Vitres", 0.1f, 0.9f, 1.0f, 1.7f, 1.2f, 2.6f);
	v = box(g_obj, sizeof(g_obj), v, "Phare_avant", 0.1f, 0.5f, 3.95f, 0.5f, 0.6f, 4.0f);
	v = box(g_obj, sizeof(g_obj), v, "feu_arriere", 0.1f, 0.5f, 0.0f, 0.5f, 0.6f, 0.05f);
	v = box(g_obj, sizeof(g_obj), v, "Bumper", 0.0f, 0.3f, 3.9f, 1.8f, 0.45f, 4.0f);
	v = box(g_obj, sizeof(g_obj), v, "Wheel_rubber", -0.2f, 0.0f, 0.5f, 0.0f, 0.6f, 1.1f);
	(void)v;
}

static bool build(const char *obj, const char *mtl, const char *cfgText, F3DSObjModel *m, char *err)
{
	F3DSObjConfig cfg;
	if (!objcfg_parse(cfgText, &cfg, err))
		return false;
	return objmodel_build(obj, mtl, &cfg, m, err);
}

static void test_classify(void)
{
	bool w;
	CHECK(objmodel_classify("Carrosserie", &w) == F3DS_OBJ_PAINT && !w);
	CHECK(objmodel_classify("Body_paint", &w) == F3DS_OBJ_PAINT);
	CHECK(objmodel_classify("Vitres", &w) == F3DS_OBJ_GLASS);
	CHECK(objmodel_classify("Phare_avant", &w) == F3DS_OBJ_HEADS);
	CHECK(objmodel_classify("tail_light", &w) == F3DS_OBJ_TAILS);
	CHECK(objmodel_classify("Trim_black", &w) == -1 && !w);
	CHECK(objmodel_classify("primer", &w) == -1 && !w);
	CHECK(objmodel_classify("Rim", &w) && w);
	CHECK(objmodel_classify("rims", &w) && w);
	CHECK(objmodel_classify("Tire_front", &w) && w);
	CHECK(objmodel_classify("roue_ag", &w) && w);
}

static void test_config(void)
{
	F3DSObjConfig c;
	char err[F3DS_OBJ_ERR];
	CHECK(objcfg_parse("", &c, err) && c.scale == 1.0f && c.clearance == 0.18f);
	CHECK(objcfg_parse("# comment\nid mon_auto\nname Ma Super Auto\nscale 0.01 # cm\nup z\nforward -x\n"
		"origin 1 2 3\nclearance 0.25\nwheel_front 0.8 1.3\nwheel_rear 0.82 -1.2\nwheel_radius 0.33\n"
		"wheel_width 0.12\nbox 0.9 0.7 2.1\n", &c, err));
	CHECK(!strcmp(c.id, "mon_auto") && !strcmp(c.name, "Ma Super Auto"));
	CHECK(c.scale == 0.01f && c.up == 1 && c.forward == F3DS_OBJ_FWD_NX && c.hasOrigin && c.origin[2] == 3.0f);
	CHECK(c.hasWheels && c.wheelFront[1] == 1.3f && c.wheelRear[1] == -1.2f && c.hasBox && c.wheelRadius == 0.33f);
	CHECK(!objcfg_parse("scale abc\n", &c, err) && strstr(err, "ligne 1"));
	CHECK(!objcfg_parse("scale 1\nbogus 1\n", &c, err) && strstr(err, "ligne 2"));
	CHECK(!objcfg_parse("scale 1 2\n", &c, err));
	CHECK(!objcfg_parse("scale 0\n", &c, err));
	CHECK(!objcfg_parse("up w\n", &c, err));
	CHECK(!objcfg_parse("id a/b\n", &c, err));
	CHECK(!objcfg_parse("wheel_front 0.8 -1\n", &c, err));        /* front axle ahead */
	CHECK(!objcfg_parse("wheel_front 0.8 1.2\n", &c, err));        /* rear missing */
	CHECK(!objcfg_parse("wheel_radius 3\n", &c, err));
	CHECK(!objcfg_parse("scale nan\n", &c, err));
}

static void test_build(void)
{
	char err[F3DS_OBJ_ERR];
	F3DSObjModel m;
	make_car();
	CHECKF(build(g_obj, MTL, "", &m, err), "%s", err);
	CHECK(m.tris == 5 * 12 && m.dropped == 12 && m.count == m.tris * 3);
	CHECK(m.part[F3DS_OBJ_PAINT].count == 36 && m.part[F3DS_OBJ_GLASS].count == 36);
	CHECK(m.part[F3DS_OBJ_HEADS].count == 36 && m.part[F3DS_OBJ_TAILS].count == 36);
	CHECK(m.part[F3DS_OBJ_TRIM].count == 36);
	uint32_t sum = 0, next = 0;
	for (int p = 0; p < F3DS_OBJ_PARTS; ++p) {
		CHECK(m.part[p].start == next);
		next += m.part[p].count;
		sum += m.part[p].count;
	}
	CHECK(sum == m.count);
	/* Centred on x and z, lowest point at the default clearance. */
	CHECK(fabsf(m.lo[0] + 0.9f) < 1e-4f && fabsf(m.hi[0] - 0.9f) < 1e-4f);
	CHECK(fabsf(m.lo[2] + 2.0f) < 1e-4f && fabsf(m.hi[2] - 2.0f) < 1e-4f);
	CHECK(fabsf(m.lo[1] - 0.18f) < 1e-4f);
	/* Paint stays white (it takes the body colour); trim keeps its Kd. */
	const F3DSVertex *pv = &m.verts[m.part[F3DS_OBJ_PAINT].start];
	CHECK(pv->r == 255 && pv->g == 255 && pv->b == 255 && pv->a == 255);
	const F3DSVertex *tv = &m.verts[m.part[F3DS_OBJ_TRIM].start];
	CHECK(abs(tv->r - 77) <= 1 && abs(tv->g - 89) <= 1 && abs(tv->b - 102) <= 1);
	const F3DSVertex *gv = &m.verts[m.part[F3DS_OBJ_GLASS].start];
	CHECK(gv->r < 90); /* a white glass is darkened */
	const F3DSVertex *rv = &m.verts[m.part[F3DS_OBJ_TAILS].start];
	CHECK(rv->r > 200 && rv->g < 40); /* grey tail lamps become red */
	/* Normals are unit-ish and every top face looks up. */
	bool up = false;
	for (uint32_t i = 0; i < m.count; ++i) {
		const float l = sqrtf((float)(m.verts[i].nx * m.verts[i].nx + m.verts[i].ny * m.verts[i].ny +
			m.verts[i].nz * m.verts[i].nz)) / 127.0f;
		CHECK(l > 0.85f && l < 1.1f);
		if (m.verts[i].ny > 100)
			up = true;
	}
	CHECK(up);
	objmodel_free(&m);

	/* length rescales the body to a given size. */
	CHECKF(build(g_obj, MTL, "length 8\n", &m, err), "%s", err);
	CHECK(fabsf(m.hi[2] - m.lo[2] - 8.0f) < 1e-3f && fabsf(m.hi[0] - m.lo[0] - 3.6f) < 1e-3f);
	CHECK(fabsf(m.cfg.scale - 2.0f) < 1e-4f);
	objmodel_free(&m);

	/* A 4 m long box with its length along +x, facing +x. */
	char sideways[1200] = "";
	box(sideways, sizeof(sideways), 0, "Carrosserie", 0, 0, 0, 4.0f, 1.0f, 1.8f);
	CHECKF(build(sideways, NULL, "forward +x\n", &m, err), "%s", err);
	CHECK(fabsf(m.hi[2] - m.lo[2] - 4.0f) < 1e-4f && fabsf(m.hi[0] - m.lo[0] - 1.8f) < 1e-4f);
	/* the front of the model (+x) is now +z: the vertex with the greatest z had x = 4 */
	objmodel_free(&m);
	CHECKF(build(sideways, NULL, "forward -x\n", &m, err), "%s", err);
	CHECK(fabsf(m.hi[2] - m.lo[2] - 4.0f) < 1e-4f);
	objmodel_free(&m);

	/* Z up: a box 1 m high along model z must be 1 m high. */
	char zup[1200] = "";
	box(zup, sizeof(zup), 0, "body", 0, 0, 0, 1.8f, 4.0f, 1.0f); /* x wide, y long, z tall */
	CHECKF(build(zup, NULL, "up z\nforward +z\n", &m, err), "%s", err);
	/* forward +z with up z: model y (long) becomes -z; the extent is 4 m on z, 1 m on y */
	CHECK(fabsf(m.hi[1] - m.lo[1] - 1.0f) < 1e-4f && fabsf(m.hi[2] - m.lo[2] - 4.0f) < 1e-4f);
	objmodel_free(&m);

	/* An explicit origin: model point (0.9, 0, 2) lands on the ground origin. */
	CHECKF(build(g_obj, MTL, "origin 0.9 0 2\n", &m, err), "%s", err);
	CHECK(fabsf(m.lo[0] + 0.9f) < 1e-4f && fabsf(m.lo[1] - 0.3f) < 1e-4f && fabsf(m.lo[2] + 2.0f) < 1e-4f);
	objmodel_free(&m);

	/* Inward winding is repaired: the top face still looks up. */
	char inward[1200] = "";
	box(inward, sizeof(inward), 0, "body", 0, 0, 0, 1.8f, 1.0f, 4.0f);
	for (char *f = strstr(inward, "\nf "); f; f = strstr(f + 1, "\nf ")) {
		int a, b, c, d;
		if (sscanf(f, "\nf %d %d %d %d", &a, &b, &c, &d) == 4) {
			char t[40];
			const int n = snprintf(t, sizeof(t), "\nf %d %d %d %d", d, c, b, a);
			memcpy(f, t, (size_t)n);
		}
	}
	CHECKF(build(inward, NULL, "", &m, err), "%s", err);
	int upCount = 0;
	for (uint32_t i = 0; i < m.count; ++i)
		upCount += m.verts[i].ny > 100;
	CHECK(upCount == 6);
	objmodel_free(&m);
}

static void test_polygons_and_indices(void)
{
	char err[F3DS_OBJ_ERR];
	F3DSObjModel m;
	/* A pentagon, a negative-index triangle, and texture/normal forms. */
	const char *obj =
		"v 0 0 0\nv 1 0 0\nv 1.5 0 1\nv 0.5 0 2\nv -0.5 0 1\n"
		"vt 0 0\nvt 1 0\nvt 1 1\nvn 0 1 0\n"
		"g Carrosserie\nf 5 4 3 2 1\nf -5/1/1 -3//1 -1\n"
		"v 4 0.5 4\nv 4 0.5 5\nv 5 0.5 4\nf -3 -2 -1\n"
		"v 0 1.0 -3\nv 2.5 1.0 -3\nv 2.5 1.0 -2.5\nf -3 -2 -1\n";
	F3DSObjConfig cfg;
	objcfg_defaults(&cfg);
	cfg.length = 0; cfg.scale = 1.0f;
	/* The model is far too small and flat for the size check. */
	CHECK(!objmodel_build(obj, NULL, &cfg, &m, err) && strstr(err, "hors limites"));
	/* Pad it to a plausible size with a big box, then count triangles. */
	char big[4000] = "";
	box(big, sizeof(big), 0, "Carrosserie", -2, 0, -3, 2, 1, 3);
	strcat(big, "v 0 0 0\nv 1 0 0\nv 1.5 0 1\nv 0.5 0 2\nv -0.5 0 1\nf 9 10 11 12 13\n");
	CHECKF(objmodel_build(big, NULL, &cfg, &m, err), "%s", err);
	CHECK(m.tris == 12 + 3); /* pentagon = 3 triangles */
	objmodel_free(&m);

	/* Errors carry the line. */
	CHECK(!objmodel_build("v 1 2\nf 1 1 1\n", NULL, &cfg, &m, err) && strstr(err, "ligne 1"));
	CHECK(!objmodel_build("v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 9\n", NULL, &cfg, &m, err) && strstr(err, "ligne 4"));
	CHECK(!objmodel_build("v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2\n", NULL, &cfg, &m, err) && strstr(err, "ligne 4"));
	CHECK(!objmodel_build("v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 x\n", NULL, &cfg, &m, err));
	CHECK(!objmodel_build("v 0 0 0\nf 1 1 1\n", NULL, &cfg, &m, err));
	CHECK(!objmodel_build("v 0 0 nan\n", NULL, &cfg, &m, err));
	CHECK(!objmodel_build("", NULL, &cfg, &m, err) && strstr(err, "aucune face"));
	/* Only wheels. */
	char wheels[1200] = "";
	box(wheels, sizeof(wheels), 0, "Wheel", 0, 0, 0, 1, 1, 1);
	CHECK(!objmodel_build(wheels, NULL, &cfg, &m, err) && strstr(err, "roues"));
}

static void test_limits(void)
{
	char err[F3DS_OBJ_ERR];
	F3DSObjModel m;
	F3DSObjConfig cfg;
	objcfg_defaults(&cfg);
	/* Too many triangles. */
	const size_t cap = 600000;
	char *obj = malloc(cap);
	CHECK(obj != NULL);
	if (!obj)
		return;
	strcpy(obj, "v -2 0 -3\nv 2 0 -3\nv 2 1 3\nv -2 1 3\n");
	size_t n = strlen(obj);
	for (int i = 0; i < 4100 && n + 40 < cap; ++i)
		n += (size_t)snprintf(obj + n, cap - n, "f 1 2 3\n");
	CHECK(!objmodel_build(obj, NULL, &cfg, &m, err) && strstr(err, "trop de triangles"));
	/* Very long lines. */
	memset(obj, 'a', 500);
	strcpy(obj + 500, "\n");
	CHECK(!objmodel_build(obj, NULL, &cfg, &m, err) && strstr(err, "trop longue"));
	free(obj);
}

static void test_cache(const char *dir)
{
	char err[F3DS_OBJ_ERR], path[300];
	F3DSObjModel m, r;
	make_car();
	CHECKF(build(g_obj, MTL, "", &m, err), "%s", err);
	const uint32_t stamp = objmodel_stamp(g_obj, strlen(g_obj), MTL, strlen(MTL), "", 0);
	snprintf(path, sizeof(path), "%s/car.f3om", dir);
	CHECK(objmodel_cache_write(path, stamp, &m));
	CHECK(objmodel_cache_read(path, stamp, &r));
	CHECK(r.count == m.count && r.tris == m.tris && r.dropped == m.dropped);
	CHECK(!memcmp(r.verts, m.verts, (size_t)m.count * sizeof(F3DSVertex)));
	CHECK(!memcmp(r.part, m.part, sizeof(m.part)) && !memcmp(r.lo, m.lo, sizeof(m.lo)));
	objmodel_free(&r);
	/* A change of source or of converter invalidates it. */
	make_car();
	g_obj[2] = '1';
	CHECK(objmodel_stamp(g_obj, strlen(g_obj), MTL, strlen(MTL), "", 0) != stamp);
	CHECK(!objmodel_cache_read(path, stamp + 1, &r));
	CHECK(objmodel_stamp(g_obj, strlen(g_obj), MTL, strlen(MTL), "scale 2", 7) !=
		objmodel_stamp(g_obj, strlen(g_obj), MTL, strlen(MTL), "", 0));
	/* A damaged file is refused. */
	FILE *f = fopen(path, "r+b");
	CHECK(f != NULL);
	if (f) {
		fseek(f, -5, SEEK_END);
		fputc(0x55, f);
		fputc(0xAA, f);
		fclose(f);
	}
	CHECK(!objmodel_cache_read(path, stamp, &r));
	f = fopen(path, "wb");
	if (f) {
		fwrite("short", 1, 5, f);
		fclose(f);
	}
	CHECK(!objmodel_cache_read(path, stamp, &r));
	CHECK(!objmodel_cache_read("/nonexistent/x.f3om", stamp, &r));
	objmodel_free(&m);
}

void test_objmodel(const char *dir)
{
	test_classify();
	test_config();
	test_build();
	test_polygons_and_indices();
	test_limits();
	test_cache(dir);
}
