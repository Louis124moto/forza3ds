#include "test.h"
#include <stdlib.h>
#include <math.h>
#include <string.h>
#include "bodydent.h"
#include "catalog.h"
#include "effects.h"
#include "meshes.h"
#include "physics.h"

static F3DSVertex vertex(float x, float y, float z)
{
	F3DSVertex v;
	memset(&v, 0, sizeof(v));
	v.x = x;
	v.y = y;
	v.z = z;
	v.r = v.g = v.b = 200;
	return v;
}

static void dents(void)
{
	F3DSVehicleState s;
	memset(&s, 0, sizeof(s));
	dent_add(&s, 0.0f, 2.0f, 0.0f, -1.0f, 1.5f);
	CHECK(s.dentCount == 0 && dent_worst(&s) == 0.0f); /* a tap leaves no mark */
	dent_add(&s, 0.0f, 2.0f, 0.0f, -3.0f, 12.0f);
	CHECK(s.dentCount == 1);
	CHECK(fabsf(s.dent[0].nz + 1.0f) < 1e-4f && s.dent[0].depth > 0.1f && s.dent[0].depth <= 0.30f);
	const float first = s.dent[0].depth;
	dent_add(&s, 0.1f, 2.0f, 0.0f, -1.0f, 12.0f); /* same place: same patch, deeper */
	CHECK(s.dentCount == 1 && s.dent[0].depth > first && s.dent[0].depth <= 0.45f);
	for (int i = 0; i < 40; ++i)
		dent_add(&s, 0.5f * (float)(i % 9) - 2.0f, (float)(i % 5) - 4.0f, 1.0f, 0.0f, 20.0f);
	CHECK(s.dentCount == F3DS_DENTS);
	for (int i = 0; i < s.dentCount; ++i)
		CHECK(s.dent[i].depth > 0.0f && s.dent[i].depth <= 0.45f && s.dent[i].radius <= 1.4f);
	dent_add(&s, NAN, 0.0f, 1.0f, 0.0f, 20.0f);
	CHECK(s.dentCount == F3DS_DENTS);
}

static void patch(void)
{
	F3DSVehicleState s;
	memset(&s, 0, sizeof(s));
	/* A slow rub can leave a small patch even without one fast blow. */
	dent_add_patch(&s, 1.0f, -1.0f, 1.0f, 0.0f, 0.08f, 0.6f);
	CHECK(s.dentCount == 1 && fabsf(s.dent[0].depth - 0.08f) < 1e-5f);
	CHECK(fabsf(s.dent[0].nx - 1.0f) < 1e-4f && s.dent[0].nz == 0.0f);
	const float first = s.dent[0].depth;
	dent_add_patch(&s, 1.05f, -1.0f, 1.0f, 0.0f, 0.08f, 0.6f);
	CHECK(s.dentCount == 1 && s.dent[0].depth > first);
	dent_add_patch(&s, 1.0f, -1.0f, 1.0f, 0.0f, 0.0f, 0.6f);
	dent_add_patch(&s, NAN, 0.0f, 1.0f, 0.0f, 0.1f, 0.6f);
	dent_add_patch(&s, 0.0f, 0.0f, 0.0f, 0.0f, 0.1f, 0.6f);
	CHECK(s.dentCount == 1);
}

static void crumple(void)
{
	F3DSVertex src[3] = { vertex(0.0f, 0.5f, 2.0f), vertex(0.2f, 0.5f, 2.3f), vertex(0.0f, 0.5f, -2.0f) }, dst[3];
	F3DSDent d = { 0.0f, 2.0f, 0.0f, -1.0f, 0.3f, 1.0f };
	dent_apply(dst, src, 3, &d, 1);
	CHECK(dst[0].z < src[0].z - 0.1f); /* pushed in along the blow */
	CHECK(dst[0].r < src[0].r);        /* and scorched */
	CHECK(dst[2].x == src[2].x && dst[2].y == src[2].y && dst[2].z == src[2].z && dst[2].r == src[2].r);
	CHECK(dst[1].z < src[1].z);
	dent_apply(dst, src, 3, &d, 0);
	CHECK(dst[0].z == src[0].z);
}

static void room(void)
{
	/* The crumpled copy of any car body fits the room kept in the scene. */
	static F3DSMeshes m;
	F3DSVertex *buffer = malloc(F3DS_MESH_CAPACITY * sizeof(F3DSVertex));
	CHECK(buffer && meshes_build(&m, buffer, F3DS_MESH_CAPACITY));
	for (int i = 0; buffer && i < F3DS_CAR_COUNT; ++i) {
		const F3DSCarMesh *c = &m.cars[i];
		CHECK(c->paint.count + c->trim.count + c->glass.count + c->heads.count + c->tails.count <=
			F3DS_BODY_VERTICES);
	}
	free(buffer);
}

void test_bodydent(void)
{
	dents();
	patch();
	crumple();
	room();
}
