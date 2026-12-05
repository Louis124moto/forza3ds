#include "test.h"
#include "objmodel.h"
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* A box 1.8 x 1.2 x 4.2 m, long axis along model Z, with a glass strip, a head
 * lamp quad, a wheel quad and a pentagon, in Y up, forward +Z. */
static const char *BOX_OBJ =
	"# test car\n"
	"mtllib car.mtl\n"
	"v -0.9 0 -2.1\nv 0.9 0 -2.1\nv 0.9 0 2.1\nv -0.9 0 2.1\n"
	"v -0.9 1.2 -2.1\nv 0.9 1.2 -2.1\nv 0.9 1.2 2.1\nv -0.9 1.2 2.1\n"
	"vt 0 0\nvt 1 0\nvt 1 1\nvt 0 1\n"
	"usemtl Carrosserie_rouge\n"
	"f 1/1 2/2 3/3 4/4\n"        /* bottom */
	"f 5 8 7 6\n"                /* top */
	"f 1 5 6 2\n"                /* back */
	"f 4 3 7 8\n"                /* front */
	"usemtl glass_dark\n"
	"f 1 4 8 5\n"                /* side */
	"usemtl headlight\n"
	"f 2 6 7 3\n"                /* other side */
	"usemtl Wheel_front\n"
	"f -8 -7 -6 -5\n"            /* dropped */
	"usemtl pieces\n"
	"f 5 6 7 8 -4\n";            /* pentagon with a repeated corner */

static const char *BOX_MTL =
	"newmtl Carrosserie_rouge\nKd 0.8 0.1 0.1\n"
	"newmtl glass_dark\nKd 0.02 0.03 0.04\n"
	"newmtl headlight\nKd 1 1 0.9\n"
	"newmtl pieces\nKd 0.5 0.4 0.3\n";

static void test_classify(void)
{
	bool wheel;
	CHECK(objmodel_classify("Body_Paint", &wheel) == F3DS_OBJ_PAINT && !wheel);
	CHECK(objmodel_classify("pare-brise", &wheel) == F3DS_OBJ_GLASS);
	CHECK(objmodel_classify("Tail_Light", &wheel) == F3DS_OBJ_TAILS);
	CHECK(objmodel_classify("feu_arriere", &wheel) == F3DS_OBJ_TAILS);
	CHECK(objmodel_classify("Headlamp", &wheel) == F3DS_OBJ_HEADS);
	objmodel_classify("Tyre_FL", &wheel);
	CHECK(wheel);
	objmodel_classify("rim_chrome", &wheel);
	CHECK(wheel);
	CHECK(objmodel_classify("plastic_black", &wheel) == -1 && !wheel);
	CHECK(objmodel_classify("", &wheel) == -1);
}

static void test_config(void)
{
	F3DSObjConfig c;
	char err[F3DS_OBJ_ERR];
	objcfg_defaults(&c);
	CHECKF(objcfg_parse("# c\nid kei\nname Ma Kei  \nscale 0.01\nup z\nforward -x\n"
		"origin 1 2 3\nclearance 0.25\nwheel_front 0.7 1.3\nwheel_rear -0.72 -1.2\n"
		"wheel_radius 0.31\nwheel_width 0.2\nbox 0.9 0.7 2.1\nfuture_key 1 2\n", &c, err), "%s", err);
	CHECK(!strcmp(c.id, "kei") && !strcmp(c.name, "Ma Kei"));
	CHECK(fabsf(c.scale - 0.01f) < 1e-6f && c.up == 1 && c.forward == F3DS_OBJ_FWD_NX);
	CHECK(c.hasOrigin && c.origin[2] == 3.0f && c.hasWheels && c.hasBox);
	CHECK(fabsf(c.wheelRear[0] - 0.72f) < 1e-6f && c.wheelRear[1] == -1.2f);
	CHECK(fabsf(c.wheelHalfWidth - 0.1f) < 1e-6f);
	objcfg_defaults(&c);
	CHECK(!objcfg_parse("scale abc\n", &c, err) && strstr(err, "l.1"));
	CHECK(!objcfg_parse("up x\n", &c, err));
	CHECK(!objcfg_parse("wheel_radius 5\n", &c, err));
	CHECK(!objcfg_parse("origin 1 2\n", &c, err));
	CHECK(objcfg_parse("", &c, err));
}

static void test_build(void)
{
	F3DSObjConfig c;
	F3DSObjModel m;
	char err[F3DS_OBJ_ERR];
	objcfg_defaults(&c);
	CHECKF(objmodel_build(BOX_OBJ, BOX_MTL, &c, &m, err), "%s", err);
	/* 8 + 2 + 2 + 2 triangles; the wheel quad is dropped. */
	CHECKF(m.tris == 14 && m.dropped == 2, "tris %u dropped %u", m.tris, m.dropped);
	CHECK(m.count == m.tris * 3u);
	CHECK(m.part[F3DS_OBJ_PAINT].count == 24 && m.part[F3DS_OBJ_GLASS].count == 6 &&
		m.part[F3DS_OBJ_HEADS].count == 6 && m.part[F3DS_OBJ_TRIM].count == 6 &&
		m.part[F3DS_OBJ_TAILS].count == 0);
	uint32_t sum = 0;
	for (int i = 0; i < F3DS_OBJ_PARTS; ++i) {
		CHECK(m.part[i].start == sum);
		sum += m.part[i].count;
	}
	CHECK(sum == m.count);
	/* Centred, 18 cm above the ground. */
	CHECK(fabsf(m.lo[0] + 0.9f) < 1e-4f && fabsf(m.hi[0] - 0.9f) < 1e-4f);
	CHECK(fabsf(m.lo[1] - 0.18f) < 1e-4f && fabsf(m.hi[2] - 2.1f) < 1e-4f);
	/* Paint is white so the chosen colour tints it; trim keeps the MTL colour. */
	const F3DSVertex *pv = &m.verts[m.part[F3DS_OBJ_PAINT].start];
	CHECK(pv->r == 255 && pv->g == 255 && pv->b == 255);
	const F3DSVertex *tv = &m.verts[m.part[F3DS_OBJ_TRIM].start];
	CHECK(tv->r == 128 && tv->g == 102 && tv->b == 77);
	/* Every normal is a unit vector. */
	for (uint32_t i = 0; i < m.count; ++i) {
		const float x = m.verts[i].nx / 127.0f, y = m.verts[i].ny / 127.0f, z = m.verts[i].nz / 127.0f;
		CHECK(fabsf(sqrtf(x * x + y * y + z * z) - 1.0f) < 0.06f);
	}
	objmodel_free(&m);
	CHECK(m.verts == NULL && m.count == 0);

	/* Length wins over scale; forward -z turns the model round. */
	objcfg_defaults(&c);
	c.length = 8.4f;
	CHECKF(objmodel_build(BOX_OBJ, BOX_MTL, &c, &m, err), "%s", err);
	CHECK(fabsf(m.hi[2] - m.lo[2] - 8.4f) < 1e-3f);
	objmodel_free(&m);
	/* Z up: the 4.2 long axis is given as Y, so rotate the file. */
	objcfg_defaults(&c);
	c.up = 1;
	CHECK(!objmodel_build(BOX_OBJ, BOX_MTL, &c, &m, err));  /* the box is no longer car sized */
	CHECK(strstr(err, "hors limites"));

	/* Explicit origin and a lateral forward axis. */
	static const char *SIDE =
		"v -2.1 0 -0.9\nv 2.1 0 -0.9\nv 2.1 0 0.9\nv -2.1 0 0.9\n"
		"v -2.1 1.2 -0.9\nv 2.1 1.2 -0.9\nv 2.1 1.2 0.9\nv -2.1 1.2 0.9\n"
		"usemtl body\nf 1 2 3 4\nf 5 8 7 6\nf 1 5 6 2\nf 4 3 7 8\nf 1 4 8 5\nf 2 6 7 3\n";
	objcfg_defaults(&c);
	c.forward = F3DS_OBJ_FWD_PX;
	c.hasOrigin = true;
	c.origin[0] = 0.0f; c.origin[1] = 0.0f; c.origin[2] = 0.0f;
	CHECKF(objmodel_build(SIDE, NULL, &c, &m, err), "%s", err);
	CHECK(fabsf(m.hi[2] - 2.1f) < 1e-4f && fabsf(m.hi[0] - 0.9f) < 1e-4f && fabsf(m.lo[1]) < 1e-4f);
	/* No MTL: the name still picks the paint, white. */
	CHECK(m.part[F3DS_OBJ_PAINT].count == m.count);
	objmodel_free(&m);
}

static void test_errors(void)
{
	F3DSObjConfig c;
	F3DSObjModel m;
	char err[F3DS_OBJ_ERR];
	objcfg_defaults(&c);
	CHECK(!objmodel_build("v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 9\n", NULL, &c, &m, err) && strstr(err, "l.4"));
	CHECK(m.verts == NULL);
	CHECK(!objmodel_build("v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2\n", NULL, &c, &m, err) && strstr(err, "< 3"));
	CHECK(!objmodel_build("v 0 0 x\n", NULL, &c, &m, err) && strstr(err, "sommet"));
	CHECK(!objmodel_build("v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 0\n", NULL, &c, &m, err));
	CHECK(!objmodel_build("v 0 0 0\n", NULL, &c, &m, err) && strstr(err, "aucun"));
	CHECK(!objmodel_build("v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1/1 2 3\n", NULL, &c, &m, err));
	CHECK(!objmodel_build("v 0 0 0\nv 1e30 0 0\n", NULL, &c, &m, err));
	CHECK(!objmodel_build("v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3x\n", NULL, &c, &m, err));
	CHECK(!objmodel_build(BOX_OBJ, "newmtl a\nKd 1 x 0\n", &c, &m, err) && strstr(err, "MTL"));
	/* Too many triangles are refused, not truncated. */
	const size_t n = F3DS_OBJ_MAX_TRIS + 10;
	char *big = malloc(n * 16 + 128);
	strcpy(big, "v 0 0 0\nv 1 0 0\nv 0 1 0\n");
	for (size_t i = 0; i < n; ++i)
		strcat(big, "f 1 2 3\n");
	CHECK(!objmodel_build(big, NULL, &c, &m, err) && strstr(err, "trop de triangles"));
	free(big);
	/* Degenerate triangles are skipped. */
	CHECK(!objmodel_build("v 0 0 0\nv 1 0 0\nv 2 0 0\nf 1 2 3\n", NULL, &c, &m, err) && strstr(err, "aucun"));
}

static void test_concave(void)
{
	/* An L shaped hexagon must be covered by 4 triangles of the right area. */
	F3DSObjConfig c;
	F3DSObjModel m;
	char err[F3DS_OBJ_ERR];
	objcfg_defaults(&c);
	c.hasOrigin = true;
	/* Wide enough walls to pass the size test. */
	const char *obj =
		"v 0 0 0\nv 4 0 0\nv 4 0 1\nv 1 0 1\nv 1 0 4\nv 0 0 4\n"
		"v 0 1 0\nv 4 1 0\nv 4 1 1\nv 1 1 1\nv 1 1 4\nv 0 1 4\n"
		"usemtl body\nf 6 5 4 3 2 1\nf 1 2 8 7\nf 2 3 9 8\nf 3 4 10 9\nf 4 5 11 10\nf 5 6 12 11\nf 6 1 7 12\n";
	CHECKF(objmodel_build(obj, NULL, &c, &m, err), "%s", err);
	double area = 0;
	for (uint32_t i = 0; i < m.count; i += 3) {
		if (fabsf(m.verts[i].y) > 1e-4f || fabsf(m.verts[i + 1].y) > 1e-4f || fabsf(m.verts[i + 2].y) > 1e-4f)
			continue;
		const float ax = m.verts[i + 1].x - m.verts[i].x, az = m.verts[i + 1].z - m.verts[i].z;
		const float bx = m.verts[i + 2].x - m.verts[i].x, bz = m.verts[i + 2].z - m.verts[i].z;
		area += 0.5 * fabsf(ax * bz - az * bx);
	}
	CHECKF(fabs(area - 7.0) < 1e-3, "area %f", area);
	objmodel_free(&m);
}

static void test_cache(const char *dir)
{
	F3DSObjConfig c;
	F3DSObjModel m, r;
	char err[F3DS_OBJ_ERR], path[256];
	snprintf(path, sizeof(path), "%s/model.f3om", dir);
	objcfg_defaults(&c);
	CHECKF(objmodel_build(BOX_OBJ, BOX_MTL, &c, &m, err), "%s", err);
	const uint32_t stamp = objmodel_stamp(BOX_OBJ, strlen(BOX_OBJ), BOX_MTL, strlen(BOX_MTL), "", 0);
	CHECK(stamp != objmodel_stamp(BOX_OBJ, strlen(BOX_OBJ), BOX_MTL, strlen(BOX_MTL), "scale 2", 7));
	CHECK(stamp != objmodel_stamp(BOX_OBJ, strlen(BOX_OBJ), NULL, 0, "", 0));
	CHECK(objmodel_cache_write(path, stamp, &m));
	CHECK(objmodel_cache_read(path, stamp, &r));
	CHECK(r.count == m.count && r.tris == m.tris && r.dropped == m.dropped &&
		!memcmp(r.verts, m.verts, sizeof(F3DSVertex) * m.count) &&
		!memcmp(r.part, m.part, sizeof(m.part)) && !memcmp(r.lo, m.lo, sizeof(m.lo)));
	objmodel_free(&r);
	CHECK(!objmodel_cache_read(path, stamp + 1, &r));        /* sources changed */
	CHECK(!objmodel_cache_read("/nonexistent/x", stamp, &r));
	/* A flipped byte anywhere is caught. */
	FILE *f = fopen(path, "r+b");
	CHECK(f != NULL);
	fseek(f, -40, SEEK_END);
	fputc(0x7F, f);
	fclose(f);
	CHECK(!objmodel_cache_read(path, stamp, &r));
	/* A truncated file too. */
	CHECK(objmodel_cache_write(path, stamp, &m));
	f = fopen(path, "r+b");
	fseek(f, 0, SEEK_END);
	const long size = ftell(f);
	fclose(f);
	CHECK(truncate(path, size - 100) == 0);
	CHECK(!objmodel_cache_read(path, stamp, &r));
	objmodel_free(&m);
}

void test_objmodel(const char *dir)
{
	test_classify();
	test_config();
	test_build();
	test_errors();
	test_concave();
	test_cache(dir);
}
